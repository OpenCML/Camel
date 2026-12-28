// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `jit::compile`: a call of a function whose graph carries `#jit` becomes `jit:exec` on that
// function's value. The edit is the same one `tiles::compile` makes for an outlined region -- a
// node written where a statement stood, its data inputs rewired, its place in the ordering kept --
// so it is made with `camel/runtime/graph_edit.h` and not with a second copy of that rule here.
//
// The `with` arguments the call bound follow the function value onto the operator's `with` list: a
// tagged function that takes a weight is still a tagged function, and the pass compiles every call
// of one rather than only the calls that bind nothing.

#include "src/stdlib/jit/src/compile_pass.h"
#include "src/stdlib/jit/src/jit_exec.h"

#include "camel/core/rtdata/func.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_edit.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace camel::jit {
namespace {

using namespace camel::runtime;

/// One call to replace, found before anything is rewritten: the graph it is in and the node.
struct Site {
    GraphId graph      = kInvalidGraphId;
    gc_node_ref_t call = kInvalidNodeRef;
};

class JitCompilePass final : public GraphIRPass {
  public:
    explicit JitCompilePass(const camel::core::context::context_ptr_t &context)
        : GraphIRPass(context) {}

    const Function *apply(const Program *program, std::ostream &) override {
        const std::vector<Site> sites = findCalls(program);
        if (sites.empty()) {
            return passResultFunction(program);
        }
        RuntimeGraphDraftSession session(context_, program);
        // One draft per graph, opened where the graph's first call is reached: a graph with no
        // `#jit` call is left exactly as it was, so a program whose `#jit` functions are never
        // called is the program the pass was given.
        for (size_t begin = 0; begin < sites.size();) {
            const GraphId id = sites[begin].graph;
            size_t end       = begin;
            while (end < sites.size() && sites[end].graph == id) {
                ++end;
            }
            GCGraph *graph = session.program()->graph(id);
            if (graph != nullptr) {
                replaceCalls(session, graph, &sites[begin], end - begin);
            }
            begin = end;
        }
        return passResultFunction(session.commit());
    }

  private:
    /// Every call, in every graph the program reaches from its root, whose callee carries `#jit`.
    static std::vector<Site> findCalls(const Program *program) {
        std::vector<Site> sites;
        std::vector<GraphId> open;
        std::unordered_set<uint32_t> seen;
        if (program->root() != nullptr) {
            open.push_back(program->root()->id());
        }
        while (!open.empty()) {
            const GraphId id = open.back();
            open.pop_back();
            if (!seen.insert(toValue(id)).second) {
                continue;
            }
            const GCGraph *graph = program->graph(id);
            if (graph == nullptr) {
                continue;
            }
            const EnvTable *table = program->enclosingTable(*graph);
            for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
                const GCNode *node = graph->node(ref);
                if (node == nullptr || node->kind != GCNodeKind::Func) {
                    continue;
                }
                const GCGraph *callee = program->calleeOf(table, *graph, ref);
                if (callee != nullptr && camel::core::tag::declaresJit(*callee)) {
                    sites.push_back(Site{id, ref});
                }
            }
            for (const GCGraph *dependency : graph->dependencies()) {
                if (dependency != nullptr) {
                    open.push_back(dependency->id());
                }
            }
        }
        return sites;
    }

    /// Writes `jit:exec` where each call of `sites` stood.
    static void replaceCalls(
        RuntimeGraphDraftSession &session, GCGraph *graph, const Site *sites, size_t count) {
        const GCGraph &before = *graph;
        auto &txn             = session.edit(graph);
        auto &draft           = txn.edit();
        const EnvTable *table = session.program()->enclosingTable(before);
        for (size_t i = 0; i < count; ++i) {
            const gc_node_ref_t call = sites[i].call;
            const GCNode *node       = before.node(call);
            if (node == nullptr || node->dataType() == nullptr || !draft.alive(call)) {
                continue;
            }
            GCGraph *callee = session.program()->calleeOf(table, before, call);
            if (callee == nullptr) {
                continue;
            }
            // A call written by name names its callee through the program's environment tables, not
            // in a value the graph already holds; the operator takes the function as its `with` 0,
            // so the pass writes that value here -- the way `tiles::compile` writes the constant of
            // the region it outlined -- and records the callee in the reference table (design 2.5),
            // because the commit's closure is read from it and would not reach the graph otherwise.
            const std::vector<gc_node_ref_t> arguments(
                draft.normInputsOf(call).begin(),
                draft.normInputsOf(call).end());
            // The values the call bound to its callee's `with` ports. A `with` parameter is the
            // ordinary way to write a function that is given something at the call site -- a weight
            // is a `with` parameter -- so a `#jit` function that takes one is a `#jit` function,
            // and skipping such a call would put the function back on the interpreter exactly where
            // the tag matters most. They follow the function on the operator's `with` list, in the
            // callee's port order, and the kernel passes them to the backend as the callee graph's
            // `with` arguments (`module.cpp`); the tag promises what it promises for every call of
            // a tagged function, not only for the calls that bind nothing.
            const std::vector<gc_node_ref_t> withArguments(
                draft.withInputsOf(call).begin(),
                draft.withInputsOf(call).end());
            static const camel::core::type::TupleType *noClosure =
                camel::core::type::TupleType::create();
            ::Function *fn = ::Function::create(
                callee,
                noClosure,
                camel::core::mm::autoSpace(),
                camel::runtime::holderTableOf(*session.program(), callee));
            const gc_node_ref_t function =
                draft.materializeStaticValue(camel::core::rtdata::toSlot(fn), callee->funcType());
            draft.addStaticGraphRef(callee->id());
            // The function value, then the call's `with` values: `jit:exec`'s `with` list is the
            // callee's `with` port list with the function itself in front, which is what the
            // declaration in `stdlib/jit.cml` says its `f` port holds and what the kernel reads.
            std::vector<gc_node_ref_t> withInputs;
            withInputs.reserve(1 + withArguments.size());
            withInputs.push_back(function);
            withInputs.insert(withInputs.end(), withArguments.begin(), withArguments.end());
            const uint32_t region    = draft.nodeRegion(call);
            const gc_node_ref_t exec = draft.addOperNode(
                node->dataType(),
                &jitExecKernel,
                "jit:exec",
                draft.allocateRuntimeSlot(node->dataType()));
            draft.setNodeRegion(exec, region);
            draft.setInsertRegion(region);
            draft.setNormInputs(exec, arguments);
            draft.setWithInputs(exec, withInputs);
            // The edges of the replacement: one rule, shared with `tiles::compile`
            // (docs/design/evaluation/evaluation.cn.md 7).
            runtime::moveStatementPlaceOnto(txn, std::span<const gc_node_ref_t>(&call, 1), exec);
            runtime::replaceValueUsesOnto(txn, call, exec);
            draft.eraseNode(call);
        }
    }
};

} // namespace

std::unique_ptr<GraphIRPass>
createJitCompilePass(const camel::core::context::context_ptr_t &context) {
    return std::make_unique<JitCompilePass>(context);
}

} // namespace camel::jit