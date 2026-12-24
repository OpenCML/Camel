// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared runtime-facing GIR execution helpers.
 *
 * These routines capture graph traversal and frame binding rules that are
 * semantically identical across execution-oriented passes such as NodeVM and
 * std::macro. Policy differences such as side-effect admission, failure model,
 * and result materialization remain in the caller.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/mm.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::execute {

/**
 * The programs a back end runs graphs of: the one it was given and those of the function
 * values it meets (a function made in another program, such as a gradient the program built
 * while it ran). A frozen graph names the graphs it calls by id, and those ids mean the table
 * of one program: the one that carries the graph. A caller that has the function value passes
 * `function->program()` to call() and that is the answer (the value names its program, and
 * `graphOf` returns the version that program holds); `of` is what is left for a graph no value
 * names -- a root the run was handed -- and it answers with the program the run was given when
 * that program holds the version.
 *
 * `of` answers by **the most recently noted** program that holds the version, not the earliest:
 * see the loop's comment for why that is the order the bytecode engine's first compile of a version
 * needs, and for what the order decides when more than one program holds the same version.
 */
class RunPrograms {
  public:
    RunPrograms() = default;
    ~RunPrograms() { end(); }
    RunPrograms(const RunPrograms &)            = delete;
    RunPrograms &operator=(const RunPrograms &) = delete;

    /// Starts running `main` in `context`: the program is rooted, and so is every program a
    /// function value brings in (note), until end(); the context does not collect the graphs
    /// itself meanwhile (the collector of run-time values does, through the heap).
    void begin(camel::core::context::Context &context, const camel::runtime::Program *main);
    /// The same run, started at `entry` instead of the program's `root()`: a call of a function
    /// *value* starts at that function's graph (`NodeVMSchedPass::callFunction`), and what the run
    /// executes is that graph and the graphs it calls -- not every graph of the program.
    void beginAt(
        camel::core::context::Context &context, const camel::runtime::Program *main,
        const camel::runtime::GCGraph *entry);
    void end();
    const camel::runtime::Program *main() const { return main_; }

    /// Names the program of a run already open, for a pass that reads that run from inside it
    /// without opening a run of its own. The caller keeps the program rooted; this run owns
    /// nothing, so a pass that outlives the run cannot unroot it after the context is gone.
    void borrow(const camel::runtime::Program *main) {
        std::lock_guard lock(mutex_);
        main_ = main;
    }

    /// Borrows a run another pass opened for the same program: the calling pass is part of that
    /// run (its workers run inside it), so it must not open a second one, count itself in or out,
    /// or advance the epoch. It owns no context or graph hold; the opener keeps both rooted and
    /// leaves the run. `hasRunFor` answers true for this program, so nested calls inside the
    /// worker keep using the run it belongs to.
    void borrowRun(const camel::runtime::Program *main) {
        std::lock_guard lock(mutex_);
        main_   = main;
        active_ = true;
    }

    /// Whether `main` is already the program of the run that is open. A back end that runs one of
    /// the program's graphs from inside the run (an operator that asks the scheduler for a callee,
    /// as `#jit` does) nests its run in the one that is already open, and opening a second one
    /// costs a scan of every graph of the program and a root of it on each call.
    bool hasRunFor(const camel::runtime::Program *main) const {
        std::lock_guard lock(mutex_);
        return active_ && main_ != nullptr && main == main_;
    }

    /// The graph of `function`, whose function value is noted.
    template <typename Func> camel::runtime::GCGraph *graphOf(const Func *function) {
        note(function);
        return function->graph();
    }
    void note(const camel::runtime::Program *program);
    /// Notes the function value's program for the run. The value is what the run reaches; its
    /// program is noted because the graph ids of a run resolve through a program until the
    /// runtime reads the value's table directly.
    void note(const Function *function);
    /// The program that holds this version of `graph`. A pass that has the function value in
    /// hand must hand `function->program()` to call() instead: the value names the program it
    /// was made in, while this can only look for a program that holds the version -- and a
    /// version reached from a run-time table (the lambda a closure makes, a gradient) is held by
    /// more than one program, so "who holds it" is not the same question as "whose table are
    /// these ids read in". See the file comment.
    const camel::runtime::Program &of(const camel::runtime::GCGraph *graph) const {
        if (main_ != nullptr && main_->contains(graph)) {
            return *main_;
        }
        std::lock_guard lock(mutex_);
        // Newest first. This is asked about a version the bytecode engine is compiling for the
        // first time, and the program that made that version entered this run after the ones
        // already noted: a program noted earlier was noted before the version existed, so it
        // answers "no" and is skipped. Scanning from the back therefore answers on the first
        // entries while a scan from the front answered on the last ones -- and the list grows by
        // one program per version a program builds (measured on `graph_space_grad`: `of` cost 0.04
        // us per program scanned and 60% of a late compile once 4000 versions had been built).
        //
        // What the order decides: for a version held by several programs the answer is not unique,
        // and this header says so above. Newest-first answers the most recent holder, where the
        // earlier front-to-back order answered the earliest. Nothing in the question distinguishes
        // them; a caller that needs a particular one has the function value in hand
        // (`function->program()`), which is the documented way to ask.
        for (auto it = others_.rbegin(); it != others_.rend(); ++it) {
            const camel::runtime::Program *program = *it;
            // A program the collector freed since it was noted holds nothing that runs.
            if (camel::core::mm::graphSpace().isAllocated(
                    const_cast<camel::runtime::Program *>(program)) &&
                program->contains(graph)) {
                return *program;
            }
        }
        throw std::logic_error(
            "A graph being run belongs to none of the programs the back end knows.");
    }

  private:
    camel::core::context::Context *context_ = nullptr;
    bool active_                            = false;
    // program-holder-exempt: kept-by-another-root -- rootForRun pins it from begin() to end(),
    // which is exactly the life of this holder.
    const camel::runtime::Program *main_    = nullptr;
    // program-holder-exempt: kept-by-another-root -- the frames' function values hold these,
    // and a pin would keep every gradient a long loop builds (graph_space).
    mutable std::vector<const camel::runtime::Program *> others_;
    mutable std::mutex mutex_;
};

/// A run of `main` in `context`, ended when the scope is.
///
/// The scope a **back end** opens for the graph it is running. The other side of the same rule is
/// the holder's: a C++ frame that keeps a program and the value slots a call handed it must be
/// inside a run for as long as it keeps them (camel::runtime::ProgramRunScope), and a back end that
/// runs inside that frame nests its own run there. The run is a counter and the program roots are a
/// multiset (GCGraphManager::enterRun / leaveRun / rootForRun), so neither side has to know the
/// other's.
class RunScope {
  public:
    RunScope(
        RunPrograms &programs, camel::core::context::Context &context,
        const camel::runtime::Program *main)
        : programs_(programs) {
        programs_.begin(context, main);
    }
    /// A run that starts at `entry` rather than at the program's root: the caller states what this
    /// run executes, and only what it reaches along its call edges is checked.
    RunScope(
        RunPrograms &programs, camel::core::context::Context &context,
        const camel::runtime::Program *main, const camel::runtime::GCGraph *entry)
        : programs_(programs) {
        programs_.beginAt(context, main, entry);
    }
    ~RunScope() { programs_.end(); }
    RunScope(const RunScope &)            = delete;
    RunScope &operator=(const RunScope &) = delete;

  private:
    RunPrograms &programs_;
};

struct RuntimeBranchArmRegion {
    camel::runtime::gc_node_ref_t tailIndex = camel::runtime::kInvalidNodeRef;
    camel::runtime::gc_node_ref_t joinIndex = camel::runtime::kInvalidNodeRef;
    std::vector<camel::runtime::gc_node_ref_t> topoIndices;
    /// By entry of `topoIndices`: the topo position of that node in the arm's graph plan. An arm
    /// node that is a branch value is entered at its last position (the branch's merge), the one
    /// the plan names for it; its head is selected and its arm run before this list reaches it.
    std::vector<uint32_t> positions;
};

/// One node another must run after, with the edge kind that says so (docs/design/effects/
/// edges.cn.md 1: a data edge, a sync edge, an order edge; a control input is the chain wait a
/// GATE carries).
struct ExecutionPredecessor {
    camel::runtime::gc_node_ref_t node = camel::runtime::kInvalidNodeRef;
    enum class Kind : uint8_t {
        Control, // a control input (the chain wait a GATE carries)
        Data,    // a value port: one normal-role port, or a context (`with`) one
        Sync,    // the statement written before this one in the same block
        Order,   // an edge that only orders: both nodes run, the predecessor runs first
    } kind = Kind::Data;
    bool operator==(const ExecutionPredecessor &) const = default;
};

/// The nodes `ref` must run after, and nothing else: the one answer to "what does this node wait
/// for" (docs/design/effects/edges.cn.md 2: the order obeys all three edge kinds). In this order --
/// control inputs, normal-role data ports, context (`with`) ports, sync predecessors, order
/// predecessors -- which is the order `computeExecutionOrder` walks them in, so a back end that
/// reads this list lays a graph out exactly as that walk does.
///
/// A node is named once for every edge that reaches `ref` (a value read by two ports is named
/// twice); nothing is filtered. The refs are the stored ones, so a caller laying out only the
/// nodes that run skips the ones its own liveness does not hold -- an order edge orders two nodes
/// that both run and never makes either of them run.
///
/// This is the single implementation. The execution order below, the parallel scheduler's task
/// graph (`src/stdlib/std/prl`), and the storage-reuse proof of the plan
/// (`src/stdlib/std/exec/exec_plan.cpp`) all read it, so no pass keeps a list of its own. It reads
/// the graph and runs nothing, so a test may call it on its own.
std::vector<ExecutionPredecessor> executionPredecessorsOf(
    const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref);

/// Computes the order the live nodes of `graph` run in. Back ends do not call it: they read the
/// execution plan (camel/runtime/exec_plan.h), which calls it once per graph version.
std::vector<camel::runtime::gc_node_ref_t>
computeExecutionOrder(const camel::runtime::GCGraph *graph);
camel::runtime::gc_node_ref_t
resolveRuntimeForwardedValueRef(camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t ref);
bool runtimeNodeOutputsContain(
    const camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
    camel::runtime::gc_node_ref_t targetRef);
// True when nothing of the arm runs after `valueRef` before the arm ends at `armTailRef`: the
// tail reaches the value through forwarding GATEs that wait only on the value, on each other,
// or on nodes that do not themselves run after the value. A GATE on that path that waits on an
// effect ordered after the value (`let r = f(x); println(..); return r`, inlined into an arm)
// makes this false: the value is then not the last thing the arm does.
bool runtimeArmEndsWithValue(
    camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t armTailRef,
    camel::runtime::gc_node_ref_t valueRef);
// The values the branch whose value node is `tailBranchRef` can yield, seen through forwarding
// GATEs: the arm values of the branch and, recursively, of every branch among them (a nested
// branch in tail position). An arm whose value is not the last thing it does
// (runtimeArmEndsWithValue) contributes nothing.
std::vector<camel::runtime::gc_node_ref_t> collectRuntimeTailBranchArmValues(
    camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t tailBranchRef);
bool hasOnlyTrivialRuntimeTailSuffixAfter(
    const camel::runtime::GCGraph *graph, std::span<const camel::runtime::gc_node_ref_t> topoOrder,
    size_t anchorIndex);
/// The nodes of the arm `armIndex` of the PICK `pickIndex`: those of its region, in the order they
/// depend on one another (the region of the arm names them; see GCRegion).
RuntimeBranchArmRegion collectRuntimeBranchArmRegion(
    camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t pickIndex, size_t armIndex);
/// Where each arm of each PICK of `graph` starts in the execution order `topoOrder`, as a position
/// of that order: the first node of the arm region that runs something, the merge of the branch
/// when none does.
class BranchArmEntries {
  public:
    BranchArmEntries(
        const camel::runtime::GCGraph &graph,
        std::span<const camel::runtime::gc_node_ref_t> topoOrder);
    uint32_t entry(camel::runtime::gc_node_ref_t pick, size_t arm) const {
        return entries_.at(pick)[arm];
    }
    /// The last position of the arm in the order; the merge when the arm has none.
    uint32_t tail(camel::runtime::gc_node_ref_t pick, size_t arm) const {
        return tails_.at(pick)[arm];
    }

  private:
    std::unordered_map<camel::runtime::gc_node_ref_t, std::vector<uint32_t>> entries_;
    std::unordered_map<camel::runtime::gc_node_ref_t, std::vector<uint32_t>> tails_;
};
/// The branch of the PICK `pickRef` in `plan`; null when it is not in the plan. The caller passes
/// the plan it holds: the graph's fact slot may release a plan another worker published, while a
/// running scheduler's plan stays alive.
const camel::runtime::ExecBranch *
runtimeBranchOf(const camel::runtime::ExecPlan &plan, camel::runtime::gc_node_ref_t pickRef);
/// Runs the merge of a branch: copies the value of the arm the head chose into the slot of the
/// branch's value node `node`, and returns it (a null slot when the branch carries no value).
slot_t mergeRuntimeBranch(
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecBranch &branch,
    const camel::runtime::GCNode &node, camel::core::context::Frame &frame);
/// `parallelChains` is the executor's answer to the fork-shared question
/// (`applyRefEntriesAtPosition`), handed to the unselected arms' release rows: an executor that
/// runs this frame's fork groups' chains on other threads passes true, the others pass false.
size_t selectRuntimeBranchArm(
    camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t pickRef,
    camel::core::context::Frame *frame, bool parallelChains);
/// The same for a PICK of the execution plan, without looking anything up in the graph.
size_t selectRuntimeBranchArm(
    const camel::runtime::ExecPlan &plan, const camel::runtime::ExecNode &pick,
    camel::core::context::Frame *frame, bool parallelChains);
/// Takes the one reference a borrowed result needs at handback. A value the graph reads but does
/// not own and that carries a count is borrowed from its holder -- a closure capture or a trailing
/// `with` port (the plan's external values); when the graph hands that value to its caller as its
/// result, the caller needs a reference of its own, so this takes it once before the frame goes.
/// A value the graph produced, and a formal whose reference the graph transfers, already carry the
/// caller's reference and take none here. The rule is this function's one implementation; every
/// back end calls it at the graph's return. It reads the plan's `refBorrowedAt` fact and follows
/// the chosen branch arm when the returned value is a branch.
void retainBorrowedGraphReturn(
    camel::runtime::GCGraph *graph, camel::core::context::Frame *frame, slot_t result);
slot_t readRuntimeGraphReturn(camel::runtime::GCGraph *graph, camel::core::context::Frame *frame);


/// A slot table that lives as long as the process, one per distinct content: the bytecode a
/// construction compiles to keeps a pointer to it, so it must outlive the graph it was read from.
const std::vector<camel::runtime::gc_slot_idx_t> *
internFillSlots(std::span<const camel::runtime::gc_slot_idx_t> slots);

/// What a BIND compiled to bytecode keeps: the function the bound graph is a value of, which
/// does not change once the program is fixed.
struct BindTarget {
    const camel::runtime::Program *program          = nullptr;
    camel::runtime::GraphId graph                   = camel::runtime::kInvalidGraphId;
    const camel::core::type::TupleType *closureType = nullptr;
};

/// A bind target that lives as long as the process, one per distinct content: the bytecode a bind
/// compiles to keeps a pointer to it.
const BindTarget *internBindTarget(const BindTarget &target);

/// The function value of `target` with `values` in its closure, value k in closure slot k. When
/// `rootFrame` names a slot, the function is put there first, so the function and the closure it
/// holds stay reachable while the closure is filled. `rootSlot` 0 names no slot.
Function *makeBoundFunction(
    const BindTarget &target, std::span<const slot_t> values,
    camel::core::context::Frame *rootFrame = nullptr, camel::runtime::gc_data_idx_t rootSlot = 0);

void fillFrameForDirectInvoke(
    camel::core::context::Frame *from, camel::core::context::Frame *dest,
    camel::runtime::GCGraph *callerGraph, camel::runtime::gc_node_ref_t callNodeRef);

/// What one indirect call writes into its callee frame: target slot and value pairs, in the order
/// the target frame takes them. Reading the source frame into this first is what lets a tail call
/// release or reuse that frame before it writes the target one; a direct source-to-target pass
/// would alias its own arguments when both are the same frame.
struct StagedIndirectCall {
    std::vector<std::pair<camel::runtime::gc_data_idx_t, slot_t>> writes;
    /// The captures in `writes` were counted for the target frame before the source frame was
    /// released; the frame this fills owns them until it ends.
    bool ownsClosureCaptures = false;
};

/// Takes one reference for a closure capture the graph's plan marks borrowed (`refBorrowedAt`) and
/// that carries a count. Returns whether it took one. A tail call uses this for the captures its
/// target frame receives from the released caller's function value; the target frame gives them
/// back through `Frame::releaseHeldCounts`.
bool holdClosureCapture(
    const camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t port, slot_t value);

/// Reads the norm arguments, with arguments and closure tuple an indirect call hands its callee
/// from `from`, laid out for `targetGraph`, without writing any frame. `callerGraph` is the graph
/// that holds the CALL node `callNodeRef`. With `holdClosureCaptures`, the counted captures of the
/// closure tuple are also taken for the target frame before the caller can be released.
StagedIndirectCall stageIndirectCall(
    camel::core::context::Frame *from, camel::runtime::GCGraph *callerGraph,
    camel::runtime::gc_node_ref_t callNodeRef, camel::runtime::GCGraph *targetGraph,
    bool holdClosureCaptures = false);

/// Writes the pairs `stageIndirectCall` read into `dest`, which must be a frame of the staged
/// target graph. Safe when `dest` is the source frame the pairs were read from. When the staged
/// call holds its closure captures, `dest` becomes their owner.
void fillFrameFromStagedIndirectCall(
    camel::core::context::Frame *dest, const StagedIndirectCall &staged);

void fillFrameForIndirectCall(
    camel::core::context::Frame *from, camel::core::context::Frame *dest,
    camel::runtime::GCGraph *callerGraph, camel::runtime::gc_node_ref_t callNodeRef);

/**
 * Cuts the successors at each item down to the edges the other edges do not already imply, so that
 * a chain of the order is read as one chain even where the graph also states the edges its own path
 * implies. `next` holds the successors of each item, sorted and without repeats; the items are read
 * from the last to the first, so what an item reaches is known before a successor is asked whether
 * it is already reached. The reach of each item is one bit per item, which is why a caller bounds
 * the number of items it hands here.
 */
inline void reduceImpliedSuccessors(std::vector<std::vector<uint32_t>> &next) {
    const size_t n     = next.size();
    const size_t words = (n + 63) / 64;
    std::vector<uint64_t> reach(n * words, 0);
    for (size_t i = n; i-- > 0;) {
        uint64_t *mine = reach.data() + i * words;
        std::vector<uint32_t> kept;
        for (uint32_t succ : next[i]) {
            if ((mine[succ / 64] >> (succ % 64)) & 1U) {
                continue;
            }
            kept.push_back(succ);
            mine[succ / 64] |= uint64_t{1} << (succ % 64);
            const uint64_t *theirs = reach.data() + static_cast<size_t>(succ) * words;
            for (size_t w = 0; w < words; ++w) {
                mine[w] |= theirs[w];
            }
        }
        next[i] = std::move(kept);
    }
}

} // namespace camel::execute
