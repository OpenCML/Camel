// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Recursion the cut does not enter, refused by name. A tail-recursive function is turned into a
 * loop when it is lifted (`tail_loop.h`), and the loop is what `split` cuts, so a lifted graph that
 * still calls itself, or calls a function that calls it back, is one the cut has no form for: the
 * refusal says which of the shapes it is and stands at the call that makes it recursive.
 */

#include "refusal_readings.h"
#include "split_internal.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/reachable.h"

namespace camel::transforms {

namespace {

/// The name a reader wrote: the lifted graphs are named after the function they lift, and the
/// sentence is about that function.
std::string sourceNameOf(std::string_view lifted) {
    constexpr std::string_view liftedPrefix = "jvp_of_";
    constexpr std::string_view movedSuffix  = "__first_with_as_param";
    if (lifted.starts_with(liftedPrefix)) {
        lifted.remove_prefix(liftedPrefix.size());
    }
    if (lifted.ends_with(movedSuffix)) {
        lifted.remove_suffix(movedSuffix.size());
    }
    return std::string(lifted);
}

/// The calls `graph` makes to the graph `target`, in node order, each read the way the function
/// value `origin` reads its names: `origin` is the value whose closure holds `graph`.
std::vector<gc_node_ref_t> callsTo(
    const rt::GCGraph &graph, GraphId target, const ::Function &origin,
    const camel::runtime::Program *owner) {
    std::vector<gc_node_ref_t> calls;
    for (const camel::graph::NodeRef ref : graph.view().nodes()) {
        if (graph.view().kindOf(ref) != camel::graph::NodeKind::Func) {
            continue;
        }
        const rt::GCGraph *callee = rt::calleeOf(origin, owner, graph, ref);
        if ((callee != nullptr ? callee->id() : graph.calleeIdOf(ref)) == target) {
            calls.push_back(ref);
        }
    }
    return calls;
}

/// The arms a node sits in, innermost first, as (the branch that owns the arm, which arm).
std::vector<std::pair<gc_node_ref_t, uint32_t>>
armsAround(const rt::GCGraph &graph, gc_node_ref_t ref) {
    std::vector<std::pair<gc_node_ref_t, uint32_t>> arms;
    for (uint32_t at = graph.nodeRegion(ref); at != 0;) {
        const rt::GCRegion *region = graph.region(at);
        if (region == nullptr) {
            break;
        }
        if (region->kind == rt::GCRegionKind::Arm) {
            arms.emplace_back(region->owner, region->index);
        }
        if (region->parent == at) {
            break;
        }
        at = region->parent;
    }
    return arms;
}

/// Two calls that never both run: they sit in different arms of one branch.
bool inDifferentArms(const rt::GCGraph &graph, gc_node_ref_t a, gc_node_ref_t b) {
    const auto armsOfA = armsAround(graph, a);
    const auto armsOfB = armsAround(graph, b);
    for (const auto &[branchA, armA] : armsOfA) {
        for (const auto &[branchB, armB] : armsOfB) {
            if (branchA == branchB && armA != armB) {
                return true;
            }
        }
    }
    return false;
}

/// Whether the call is the last thing the region it is in does: the value the region yields, read
/// through the gates that only order it, is the call itself.
bool isLastInItsRegion(const rt::GCGraph &graph, gc_node_ref_t call) {
    const uint32_t at          = graph.nodeRegion(call);
    const rt::GCRegion *region = graph.region(at);
    if (region == nullptr) {
        return false;
    }
    if (at == 0) {
        return valueBehindGates(graph, graph.exitNodeRef()) == call;
    }
    return region->kind == rt::GCRegionKind::Arm && region->result != rt::kInvalidNodeRef &&
           valueBehindGates(graph, region->result) == call;
}

/// Whether `from` reaches the graph `target` through its calls, each read the way the function
/// value `origin` reads its names.
bool reaches(
    const rt::GCGraph &from, GraphId target, const ::Function &origin,
    const camel::runtime::Program *owner) {
    std::unordered_set<GraphId> visited{from.id()};
    std::vector<const rt::GCGraph *> stack{&from};
    while (!stack.empty()) {
        const rt::GCGraph *at = stack.back();
        stack.pop_back();
        for (const camel::graph::NodeRef ref : at->view().nodes()) {
            if (at->view().kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            const rt::GCGraph *callee = rt::calleeOf(origin, owner, *at, ref);
            const GraphId calleeId    = callee != nullptr ? callee->id() : at->calleeIdOf(ref);
            if (calleeId == target) {
                return true;
            }
            if (callee != nullptr && visited.insert(calleeId).second) {
                stack.push_back(callee);
            }
        }
    }
    return false;
}

/// The function a call of the lifted graph `graph` means, as the user wrote it: the callee itself
/// for a call of an ordinary graph, the graph a lifted callee was lifted from. Names are read the
/// way the function value `origin` reads them.
GraphId meantCalleeOf(
    const rt::GCGraph &graph, gc_node_ref_t call, const ::Function &origin,
    const camel::runtime::Program *owner) {
    const rt::GCGraph *callee = rt::calleeOf(origin, owner, graph, call);
    const GraphId calleeId    = callee != nullptr ? callee->id() : graph.calleeIdOf(call);
    return callee != nullptr && rt::isValid(callee->lineage()) ? callee->lineage() : calleeId;
}

/// Where the user wrote the call `at` of `function`. A lifted graph is made by `jvp`, and the place
/// its nodes stand at is the lift's, not the source graph's; the call it lifted is the source's.
/// The graph was lifted from `function.lineage()`, whose call to the same function -- the k-th one
/// of that function, in node order, when it is called more than once -- is the one the reader
/// wrote. The source graph is one the value's closure reaches: the walk reads it, and no lookup
/// by id in a program answers for it. A graph that is not lifted answers its own.
camel::source::origin_id_t userOriginOf(
    const rt::GCGraph &function, gc_node_ref_t at, const ::Function &origin,
    camel::core::context::Context &ctx) {
    const auto own = static_cast<camel::source::origin_id_t>(function.nodeOrigin(at));
    if (!rt::isValid(function.lineage())) {
        return own;
    }
    const camel::runtime::Program *owner =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            *origin.graph(),
            origin.envTable());
    const rt::GCGraph *written = nullptr;
    for (const auto &[graph, home] : rt::reachableGraphTables(origin, owner)) {
        (void)home;
        if (graph != nullptr && graph->id() == function.lineage()) {
            written = graph;
            break;
        }
    }
    if (written == nullptr) {
        return own;
    }
    const GraphId meant = meantCalleeOf(function, at, origin, owner);
    size_t ordinal      = 0;
    for (const camel::graph::NodeRef ref : function.view().nodes()) {
        if (ref == at) {
            break;
        }
        if (function.view().kindOf(ref) == camel::graph::NodeKind::Func &&
            meantCalleeOf(function, ref, origin, owner) == meant) {
            ++ordinal;
        }
    }
    for (const camel::graph::NodeRef ref : written->view().nodes()) {
        if (written->view().kindOf(ref) == camel::graph::NodeKind::Func &&
            meantCalleeOf(*written, ref, origin, owner) == meant && ordinal-- == 0) {
            const auto origin = static_cast<camel::source::origin_id_t>(written->nodeOrigin(ref));
            return origin != camel::source::kInvalidOriginId ? origin : own;
        }
    }
    return own;
}

} // namespace

bool refuseRecursion(
    const rt::GCGraph &function, const ::Function &origin, std::ostream &os, SplitGraph &refusal,
    camel::core::context::Context &ctx) {
    const std::string name                     = std::string(function.name());
    const std::string source                   = sourceNameOf(name);
    const camel::runtime::Program *owner =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            *origin.graph(),
            origin.envTable());
    const std::vector<gc_node_ref_t> selfCalls = callsTo(function, function.id(), origin, owner);
    std::string construct;
    std::string sentence;
    gc_node_ref_t at = rt::kInvalidNodeRef;
    if (!selfCalls.empty()) {
        at = selfCalls.front();
        for (size_t i = 0; i < selfCalls.size() && construct.empty(); ++i) {
            for (size_t j = i + 1; j < selfCalls.size(); ++j) {
                if (!inDifferentArms(function, selfCalls[i], selfCalls[j])) {
                    at        = selfCalls[j];
                    construct = "a tree of recursive calls";
                    sentence  = "transforms: split cannot cut '" + source +
                                "': it calls itself more than once on one path";
                    break;
                }
            }
        }
        // A recursive call that is not the last thing its arm does is a call of a known graph, the
        // one being cut: its forward half is the forward half under construction and its linear
        // half is the pullback the call answers, a field of the arm's variant like the linear half
        // of any other call (`planBranch`).
        if (construct.empty() && isLastInItsRegion(function, at)) {
            construct = "a recursive call that was not rewritten into a loop";
            sentence  = "transforms: split cannot cut '" + source +
                        "': its recursive call in tail position was not rewritten into a loop";
        }
    } else {
        for (const camel::graph::NodeRef ref : function.view().nodes()) {
            if (function.view().kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            const rt::GCGraph *callee = rt::calleeOf(origin, owner, function, ref);
            if (callee != nullptr && reaches(*callee, function.id(), origin, owner)) {
                at        = ref;
                construct = "mutually recursive calls";
                sentence  = "transforms: split cannot cut '" + source + "': it and '" +
                            sourceNameOf(callee->name()) + "' call each other";
                break;
            }
        }
    }
    if (construct.empty()) {
        // A function that is not recursive itself but calls one that is: the recursion is the
        // callee's, and so is the refusal.
        for (const camel::graph::NodeRef ref : function.view().nodes()) {
            if (function.view().kindOf(ref) != camel::graph::NodeKind::Func) {
                continue;
            }
            const rt::GCGraph *callee = rt::calleeOf(origin, owner, function, ref);
            if (callee != nullptr && callee != &function &&
                reaches(*callee, callee->id(), origin, owner)) {
                return refuseRecursion(*callee, origin, os, refusal, ctx);
            }
        }
        return false;
    }
    refuseAt(refusal, function.view(), at, construct, sentence);
    refusal.stop.origin   = userOriginOf(function, at, origin, ctx);
    refusal.stop.sentence = sentence;
    os << "REINTERP split function=" << name
       << " skip=" << refusalCauseName(RefusalCause::Recursion) << " construct=" << construct
       << '\n';
    noteRefusal(RefusalReading("split", name, RefusalCause::Recursion).atConstruct(construct));
    return true;
}

} // namespace camel::transforms
