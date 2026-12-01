// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <memory>
#include <span>
#include <vector>

#include "camel/core/context/frame.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/pass/runtime_sched.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"

#include <atomic>
#include <memory>
#include <unordered_map>

namespace ctx            = camel::core::context;
using runtime_data_idx_t = camel::runtime::gc_data_idx_t;

class NodeVMSchedPass : public RuntimeGraphSchedulePass {
    // Calls that may be open at once without being tail calls (camel/execute/limits.h).
    size_t maxRecursionDepth_;

    // Activations of call() on the native stack, the entry graph's included.
    size_t currRecursionDepth_ = 0;
    ctx::FramePool framePool_;
    // The programs whose graphs this run executes (a frozen graph names its callees by id).
    camel::execute::RunPrograms programs_;
    std::vector<runtime_data_idx_t> operIndices_;
    std::vector<slot_t> callArgScratch_;

    // The function each operator node of a graph version was resolved to, once it has run: this
    // pass's own table, keyed by the plan (a plan is an immutable fact of the graph and keeps no
    // table a back end writes in place). Kept for the run, so a node that runs again does not look
    // its operator up by URI again.
    //
    // The key is an address, and an address is not an identity. This table was keyed by the plan's
    // address alone, and the graph space handed that address to the next version's plan: a table
    // made for a version of seven node places answered for one of twenty, and the word read past
    // its end was called as an operator (mm.graph_space/graph_space.grad_in_a_loop, at any graph
    // budget small enough to reuse a version). Every entry therefore keeps the plan it belongs to,
    // weakly, and an entry whose plan is gone is dropped, never answered -- the rule the bytecode
    // engine already keeps its per-version state under (fvm/version_state.h). Do not drop that
    // field to make the key simpler: it is what makes an address safe to key on. A field added
    // here that belongs to the plan (a size, a name, an id) is read back under the same question
    // -- is this still the plan it was written for -- and the answer to that question is this
    // field.
    struct ResolvedOpers {
        std::weak_ptr<const camel::runtime::ExecPlan> plan;
        std::unique_ptr<std::atomic<operator_t>[]> table;
    };
    std::unordered_map<const camel::runtime::ExecPlan *, ResolvedOpers> resolvedOpers_;
    /// The operator table of `plan`, made on the first ask.
    std::atomic<operator_t> *resolvedOpersOf(const camel::runtime::ExecPlan &plan);

    // `program` is the program the graph belongs to, when the caller knows it (the callee of a
    // direct call is in the caller's program); looked up otherwise.
    slot_t call(
        camel::runtime::GCGraph *runtimeGraph, ctx::Frame *rootFrame,
        const camel::runtime::Program *program = nullptr);
    // Raises MaxRecursionDepthExceeded when one more non-tail call would exceed the limit, or
    // would not fit the native stack (every call() nests on it). It is checked in the caller,
    // before the call, so the diagnostic points at the call expression (as FastVM's does) and
    // not at the callee's definition. The activation of the entry graph is not a call of the
    // program and is not counted.
    void requireRecursionRoom(const camel::runtime::GCGraph *caller) const;
    // Tail-call frame management (see the comment above call() in nodevm.cpp).
    ctx::Frame *tailCallFrame(
        camel::runtime::GCGraph *target, ctx::Frame *rootFrame, ctx::Frame *source,
        ctx::Frame *&tailLow, ctx::Frame *&tailHigh, const camel::runtime::ExecPlan *layout,
        std::span<const runtime_data_idx_t> argSlots);
    void releaseTailFrames(ctx::Frame *&tailLow, ctx::Frame *&tailHigh);

  public:
    NodeVMSchedPass(const ctx::context_ptr_t &ctx);
    ~NodeVMSchedPass() override;

    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

    /// `apply`, from `entry` instead of the program's entry graph (nullptr: the same as `apply`).
    /// The entry of a program a program named is a sub-execution: it does not take the process exit
    /// code, since that is the entry `main`'s answer and this one is not it.
    const camel::runtime::Program *
    applyFrom(const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
              std::ostream &os) override;

    /// Runs `function`'s body with `arguments` for its ordinary parameters and `withArguments` for
    /// its `with` parameters, and returns its value. This is the entry point for calling a function
    /// *value*: what its body captured where it was written lives in the closure the value was made
    /// with (`function->tuple()`), which only the holder of the value knows, so a caller that holds
    /// the value has no way of leaving those captures empty. `callGraph` is the entry point below
    /// it, for the graph of a function whose value the caller does not hold -- a graph a context
    /// published for an instance, or the entry of a program -- and there the closure is the
    /// caller's to pass, and empty when the caller has none.
    slot_t callFunction(
        ::Function *function, std::span<const slot_t> arguments,
        std::span<const slot_t> withArguments = {});

    /// Runs `graph` of `program` once with `arguments` for its ordinary parameters, `withArguments`
    /// for its `with` parameters, `closure` for the values its body captured, and returns its
    /// value. For a function written in Camel that a native caller runs (a pass written in Camel,
    /// a rule's condition); `program` must stay alive and rooted for the call, and so must the
    /// arguments. A body that captured values reads them from the closure nodes of its graph, which
    /// only the caller can fill: a caller holding the function value passes `function->tuple()`
    /// (what the indirect calls of the graph runtime do), and a caller that passes no closure
    /// leaves them empty.
    slot_t callGraph(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        std::span<const slot_t> arguments, std::span<const slot_t> withArguments = {},
        std::span<const slot_t> closure = {});

  private:
    __attribute__((noinline)) slot_t evalNativeOperator(
        camel::runtime::GCGraph *graph, const camel::runtime::ExecNode &node,
        const camel::runtime::ExecPlan &plan, ctx::Frame &frame, operator_t op);
    /// Runs a marked operator (camel/core/operator_table.h), which calls the function values it
    /// receives. Kept out of line on purpose: call() recurses on the native stack once per Camel
    /// call, and these helpers run once per higher-order operator, so inlining them (with their
    /// locals) into call() would only enlarge every recursion level.
    __attribute__((noinline)) void evalMarkedOperator(
        camel::core::OperId oper, camel::runtime::GCGraph *graph,
        camel::runtime::gc_node_ref_t nodeRef, ctx::Frame &currFrame);
    __attribute__((noinline)) void evalMarkedOperator_map_arr(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame &currFrame);
    __attribute__((noinline)) void evalMarkedOperator_filter_arr(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame &currFrame);
    __attribute__((noinline)) void evalMarkedOperator_reduce_arr(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame &currFrame);
    __attribute__((noinline)) void evalMarkedOperator_foreach_arr(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame &currFrame);
    __attribute__((noinline)) void evalMarkedOperator_isolate(
        camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
        ctx::Frame &currFrame);
};
