// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The walk of an effect summary, in one place so that more than one translation unit can run it:
 * the reader it asks, the reading of an operator's effect it starts each node from, and the walk
 * itself. `effects.cpp` keeps the public entry points and the summaries; a fact kind that computes
 * a summary brings its own reader here (camel/runtime/effects.h has the value and the questions it
 * answers). The two terms a LOOP adds itself are `camel/facts/loop_effect.h`'s `loopFormEffect`,
 * which `core.arrangeable` reads too.
 */

#pragma once

#include "camel/facts/facts.h"
#include "camel/facts/loop_effect.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"

#include "camel/core/loop_kind.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"

#include "graph/node_kind_table.h"

#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::runtime::effectwalk::detail {
/// What a higher-order operator's function slot amounts to, when its declaration takes the
/// accesses from there (design principles 3.3): the clauses of the function values
/// that arrive in the slots `functionSlots` names -- the rule a call through a value follows. The
/// conservative answer is the default, and it is what an absent or unreadable value gets: the walk
/// must never report "touches nothing" because it could not read something.
struct OperandClause {
    bool external        = true;
    bool writesVariables = true;
};

/// What a clause amounts to in the two answers this summary can speak: whether it reaches outside
/// the program, and whether a parameter it writes is program state. `pure` is a clause -- the one
/// that names nothing -- so it answers "no" to both; an absent clause (`Generic`, or a value the
/// walk cannot read) answers "yes" to both, because a clause nobody wrote is not an empty one.
inline OperandClause clauseReach(const std::optional<core::sem::ResourceSignature> &clause) {
    if (!clause.has_value()) {
        return OperandClause{};
    }
    OperandClause out;
    out.external        = clause->external;
    out.writesVariables = false;
    for (const auto &use : clause->params) {
        const bool writes = use.mode == core::sem::AccessMode::Write ||
                            use.mode == core::sem::AccessMode::ReadModifyWrite;
        if (writes && (use.cls == core::sem::ResourceClass::Variable ||
                       use.cls == core::sem::ResourceClass::Object)) {
            out.writesVariables = true;
        }
    }
    return out;
}

/// The half of its answer the operator states itself: an `externalEffect`, and an access whose
/// resource is outside the program (`sem::declaresOutside`). What it leaves out is the "may reach
/// outside" an operator answers when its accesses are a function operand's (`OperatorSemantics::
/// external`, `Record::external`): that half is the value's that arrives in the operand, and it is
/// read at the node. A node's effect is the union of the two halves (design principles 3.3), which
/// is what `effectSummaryOfOperator` below states.
///
/// The access list is asked where the operator states one; an operator that states only a word
/// (`OperatorTable::set`, which is how most of the standard library says `pure`) is read through
/// the traits that word produced, and an operator nobody declared reaches outside (design
/// principles 3.3). Only an itemized list can say "the accesses are my operand's", so the two
/// readings agree wherever they overlap.
inline bool declaresExternalAccess(
    const std::optional<camel::core::OperatorTraits> &traits,
    const core::sem::OperatorSemantics *facts) {
    if (facts == nullptr || !facts->resources) {
        return !traits || (!traits->pure && !traits->stateOnly);
    }
    return core::sem::declaresOutside(*facts->resources);
}

inline OperandClause functionSlotClause(const camel::graph::Graph &graph, gc_node_ref_t ref) {
    const auto &table       = camel::core::OperatorTable::instance();
    const core::OperId oper = graph.view().operatorOf(ref);
    const auto *facts       = table.semantics(oper);
    if (facts == nullptr || !facts->resources || facts->resources->functionSlots.empty()) {
        return OperandClause{};
    }
    // The operand lookup, the gates and the base are the runtime footprint's own reading
    // (`clauseOfOperand`), so this summary and the check it feeds cannot disagree.
    OperandClause out;
    out.external        = false;
    out.writesVariables = false;
    for (const camel::core::sem::ResourceBinding &slot : facts->resources->functionSlots) {
        const OperandClause part = clauseReach(clauseOfOperand(graph, ref, slot).clause);
        out.external             = out.external || part.external;
        out.writesVariables      = out.writesVariables || part.writesVariables;
    }
    return out;
}

/// The same reading for a call through a function value: the callee is `with` input 0, and its
/// clause is what the call reaches.
inline OperandClause callClause(const camel::graph::Graph &graph, gc_node_ref_t ref) {
    return clauseReach(clauseOfCall(graph, ref).clause);
}

/// Whether the operator node at `ref` may fault: the one reading of that question
/// (`runtime::nodeMayFault`), asked at the node so a conversion's pair of types is read the way
/// `core.arrangeable`'s fault term reads it. A caller with no node asks the declaration's half
/// (`!traits || traits->mayFault`), never a narrower answer.
inline bool
nodeMayFaultAt(const camel::graph::Graph &graph, gc_node_ref_t ref, camel::core::OperId oper) {
    const camel::graph::GraphView &view              = graph.view();
    const std::optional<camel::graph::NodeKind> kind = view.kindOfNode(ref);
    if (!kind) {
        return true;
    }
    const camel::core::type::Type *source = nullptr;
    if (shapeOfOperator(oper) == camel::ops::OperShape::Conversion) {
        const auto inputs = view.inputs(ref, camel::graph::PortGroup::Normal);
        if (inputs.size() == 1) {
            source = view.typeOf(inputs[0]);
        }
    }
    return nodeMayFault(camel::graph::storedKindOf(*kind), oper, view.typeOf(ref), source);
}

/// The one reading of an operator's effect, over whatever answers what it needs of the node: which
/// clause its function operand carries. `effectSummaryOfOperator` is the same reading over the
/// program's own graph; a fact kind computes it over a view by bringing a reader instead.
template <class Reader>
EffectSummary effectSummaryOfOperatorT(
    camel::core::OperId oper, const Reader &reader, const typename Reader::Graph *graph,
    gc_node_ref_t ref) {
    const auto &table = camel::core::OperatorTable::instance();
    const std::optional<camel::core::OperatorTraits> traits = table.find(oper);
    EffectSummary summary;
    if (graph == nullptr) {
        summary.mayFault |= !traits || traits->mayFault;
    } else {
        summary.mayFault |= nodeMayFaultAt(*graph, ref, oper);
    }
    // The half the declaration states: fixed, whatever the operands are (design principles 3.3).
    summary.external |= declaresExternalAccess(traits, table.semantics(oper));
    // What an operator writes is its resource declaration's (design principles 3.3).
    summary.writesVariables |= table.writesProgramState(oper);
    if (traits && traits->callsGraphs) {
        // It runs a function the program hands it, so the node's effect is also what that
        // function does: the clause of the function value that arrives in the operand the
        // declaration names (design principles 3.3). The two halves are united and neither one
        // replaces the other -- an operator declared to reach outside is external even when the
        // value it is handed is pure.
        summary.mayNotTerminate = true;
        if (graph == nullptr) {
            // No node to read the value off: the conservative answer for the half an operand
            // carries, because a clause the walk cannot read is not an empty one.
            summary.external = true;
        } else {
            const OperandClause clause = reader.operandClause(graph, ref);
            summary.external |= clause.external;
            summary.writesVariables |= clause.writesVariables;
        }
    }
    return summary;
}

/// The reader of the reading above when the caller has no program: the operand clause is the
/// operator table's and the node's, and nothing else is asked.
struct NodeOperandReader {
    using Graph = camel::graph::Graph;
    using Node  = gc_node_ref_t;
    OperandClause operandClause(const Graph *graph, gc_node_ref_t ref) const {
        return functionSlotClause(*graph, ref);
    }
};

/// The questions the walk asks of what it walks. A walk over a `Program` holds one of these, and
/// this is the only reader there is: every graph question the walk has goes through it, which is
/// what lets the same walk run over a read of a graph that is not the program's own (a fact kind's
/// `compute`, which reads through `GraphAccess` and reports what it read).
struct ProgramReader {
    using Graph = GCGraph;
    using Node  = gc_node_ref_t;
    // program-holder-exempt: borrow-or-foreign-type -- a walk over the program of the call that
    // made it; effects() holds it for the walk.
    const Program &program;

    uint32_t nodeCount(const Graph *graph) const { return graph->nodeCount(); }
    bool hasNode(const Graph *graph, gc_node_ref_t ref) const {
        return graph->node(ref) != nullptr;
    }
    GCNodeKind nodeKind(const Graph *graph, gc_node_ref_t ref) const {
        return graph->node(ref)->kind;
    }
    uint32_t nodeRegion(const Graph *graph, gc_node_ref_t ref) const {
        return graph->nodeRegion(ref);
    }
    /// The parent of `region`, or nothing when `region` is not a region of `graph`.
    std::optional<uint32_t> regionParent(const Graph *graph, uint32_t region) const {
        const auto *found = graph->region(region);
        if (found == nullptr) {
            return std::nullopt;
        }
        return found->parent;
    }
    camel::core::OperId operatorOf(const Graph *graph, gc_node_ref_t ref) const {
        return graph->nodeBodyAs<GCOperBody>(ref)->oper;
    }
    /// The one reading of an operator's effect at the node it runs at
    /// (`effectSummaryOfOperator`, which `core.operatorEffects` and a per-node reader ask as well),
    /// so this summary and those readers cannot disagree.
    EffectSummary operatorEffect(const Graph *graph, gc_node_ref_t ref) const {
        return effectSummaryOfOperatorT(operatorOf(graph, ref), *this, graph, ref);
    }
    /// What a higher-order operator's function operand amounts to at this node: the clause of the
    /// value that arrives in the operand the declaration names.
    OperandClause operandClause(const Graph *graph, gc_node_ref_t ref) const {
        return functionSlotClause(*graph, ref);
    }
    /// The graph a `Func` node stands for: the callee's body, which is a graph of the program.
    const GCGraph *calleeOf(const Graph &graph, gc_node_ref_t ref) const {
        return program.calleeOf(program.enclosingTable(graph), graph, ref);
    }
    OperandClause callClauseOf(const Graph &graph, gc_node_ref_t ref) const {
        return callClause(graph, ref);
    }
    /// A frozen graph is never a cache-hit placeholder: the program holds every body a hit left
    /// out (it loads them at the declarations' numbers before any reader asks).
    bool bodyAbsent(const Graph *) const { return false; }
    /// A frozen graph's own row is the body: no record answers for it.
    std::optional<camel::facts::RecordedEffectTerms> recordedEffects(const Graph *) const {
        return std::nullopt;
    }
    /// Whether running the graph as a call turns the faults that arise in it into error values: a
    /// `try` block's body (GraphExitBehavior). The walk that reads the nodes inside still reports
    /// their faults; the graph's summary is what its caller can see.
    bool faultsBecomeErrors(const Graph *graph) const {
        return graph->exitBehavior() == GraphExitBehavior::FaultsBecomeErrors;
    }
    /// The two bits a LOOP adds itself, for its form and its iteration space (`loopFormEffect`,
    /// `camel/facts/loop_effect.h`): a `while` may not end, and a `for` over a stream may fault
    /// and may not end.
    EffectSummary loopEffectOf(const Graph *graph, gc_node_ref_t ref) const {
        const camel::facts::LoopEffectTerms terms =
            camel::facts::loopFormEffect(graph->view(), ref);
        EffectSummary out;
        out.mayFault        = terms.mayFault;
        out.mayNotTerminate = terms.mayNotTerminate;
        return out;
    }
    /// The regions a LOOP owns and a round runs: its condition, its filter when the form has one,
    /// and its body.
    std::vector<uint32_t> loopRegionsOf(const Graph *graph, gc_node_ref_t ref) const {
        return graph->view().regionsOwnedBy(ref);
    }
};

/// What a graph or node the walk cannot read answers: not an empty summary (which would say no
/// effect, no fault and known to end), but the conservative one -- an unknown graph may reach
/// outside the program, write state, fault and run for ever. An absent graph is not a graph with
/// nothing in it.
inline EffectSummary unknownSummary() {
    EffectSummary out;
    out.external        = true;
    out.writesVariables = true;
    out.mayFault        = true;
    out.mayNotTerminate = true;
    return out;
}

/// The walk, over whatever answers those questions. Nothing here reaches a graph except through
/// `reader`, which is why the same walk is one statement whether it runs over the program or over a
/// read of it.
template <class Reader> struct EffectWalkT {
    Reader reader;
    std::unordered_map<const typename Reader::Graph *, EffectSummary> done;
    std::unordered_set<const typename Reader::Graph *> active;

    EffectSummary of(const typename Reader::Graph *graph) {
        if (graph == nullptr) {
            // A callee the walk cannot resolve is unknown, not a graph with no nodes.
            return unknownSummary();
        }
        if (reader.bodyAbsent(graph)) {
            // A cache hit's declaration placeholder whose body is not here answers from the record
            // the unit cache keeps (a unit's record) when the owner has one, and stays unknown
            // (conservative) when it has none: an absent graph is not a graph with nothing in it.
            if (const auto recorded = reader.recordedEffects(graph)) {
                EffectSummary out;
                out.external        = recorded->external;
                out.writesVariables = recorded->writesVariables;
                out.mayFault        = recorded->mayFault;
                out.mayNotTerminate = recorded->mayNotTerminate;
                return out;
            }
            return unknownSummary();
        }
        if (auto it = done.find(graph); it != done.end()) {
            return it->second;
        }
        if (!active.insert(graph).second) {
            // A graph that reaches itself: a recursion, which may not end. What it does
            // besides is what the walk that is under way collects.
            EffectSummary recursion;
            recursion.mayNotTerminate = true;
            return recursion;
        }
        EffectSummary summary = ofNodes(graph, 0);
        // Running a `try` block's graph turns the faults that arise in it into error values at its
        // exit, so its summary -- what its caller can see -- says it cannot fault. The nodes inside
        // still fault where they stand (`ofNode`), and the walk that reaches this graph through a
        // call reports what the call can see.
        if (reader.faultsBecomeErrors(graph)) {
            summary.mayFault = false;
        }
        active.erase(graph);
        done.emplace(graph, summary);
        return summary;
    }

    /// The nodes of `graph` that lie in `region` (0: all of them).
    EffectSummary ofNodes(const typename Reader::Graph *graph, uint32_t region) {
        EffectSummary summary;
        for (gc_node_ref_t ref = 0; ref < reader.nodeCount(graph); ++ref) {
            if (region != 0) {
                uint32_t at = reader.nodeRegion(graph, ref);
                while (at != 0 && at != region) {
                    const std::optional<uint32_t> parent = reader.regionParent(graph, at);
                    if (!parent.has_value()) {
                        break;
                    }
                    at = parent.value();
                }
                if (at != region) {
                    continue;
                }
            }
            if (!reader.hasNode(graph, ref)) {
                continue;
            }
            // Which reading applies is the kind's (`node_kind.h`, `EffectContribution`); the walk
            // keeps its own recursion: a callee is walked by this walk, so what it reaches is
            // remembered and a recursion is caught here.
            switch (kindFactsOf(reader.nodeKind(graph, ref)).effect) {
            case EffectContribution::Operator:
                summary |= reader.operatorEffect(graph, ref);
                break;
            case EffectContribution::Call: {
                // A call through a function value: its reach is the value's clause, read the same
                // way `Resolver::call` reads it for the footprint (design principles 3.3). `pure`
                // is the clause that names nothing, so a call through a pure value is not an
                // external effect. A reader that answers from no type at all calls every call
                // "external", `pure` included, which is what makes a pure call look like a write
                // nobody can name. A clause that writes a `var` (or an object changed in place)
                // writes state, the same `writesVariables` the footprint carries for it.
                const OperandClause clause = reader.callClauseOf(*graph, ref);
                summary.external |= clause.external;
                summary.writesVariables |= clause.writesVariables;
                summary.mayFault        = true;
                summary.mayNotTerminate = true;
                break;
            }
            case EffectContribution::Callee:
                summary |= of(reader.calleeOf(*graph, ref));
                break;
            case EffectContribution::Loop:
                // The condition, the filter and the body are regions of this graph, and the walk
                // visits their nodes: `ofNodes(graph, 0)` walks every node, and a region walk
                // visits the regions inside it, so what a round faults and whether a round may not
                // end is in this summary already. What the loop adds is its form and its iteration
                // space (`loopFormEffect`, the one reading the node's own answer takes too): a
                // `while` has no bound to read and may not end; a `for` over a stream may fault
                // and may not end; a `for` over an array or an interval ends with its sequence.
                summary |= reader.loopEffectOf(graph, ref);
                break;
            case EffectContribution::None:
                // `Each` lands here, and it needs no case of its own: its body (and its condition,
                // when a comprehension wrote one) are regions of this graph, and `ofNodes(graph,
                // 0)` walks every node of the graph -- the region filter applies only when a region
                // is asked for -- so what a round does is in this graph's own summary already. A
                // round's fault is the fault of the operators in its body, which the walk visits,
                // and the round count is the length of the iteration space, so it may not be "not
                // terminating" either. Marking it would say more than the graph does, and a summary
                // that over-approximates is what makes a later pass keep a statement alive for an
                // effect no round has. A `for` is read by the `Loop` case above, whose form and
                // space say what ends its rounds.
                break;
            }
        }
        return summary;
    }
};
} // namespace camel::runtime::effectwalk::detail

namespace camel::runtime::effectwalk {

/// The three entry points over whatever walks a graph in place of the program: the walk asks its
/// reader every question it has about a graph, and a reader that answers through `GraphAccess`
/// computes the same summary without the walk owning the program.
template <class Reader> EffectSummary ofGraph(Reader reader, const typename Reader::Graph *graph) {
    return detail::EffectWalkT<Reader>{std::move(reader)}.of(graph);
}

template <class Reader>
EffectSummary ofRegion(Reader reader, const typename Reader::Graph *graph, uint32_t region) {
    if (graph == nullptr) {
        return detail::unknownSummary();
    }
    if (region == 0) {
        return {};
    }
    detail::EffectWalkT<Reader> walk{std::move(reader)};
    walk.active.insert(graph);
    return walk.ofNodes(graph, region);
}

/// What the regions a LOOP owns say -- its condition, filter and body, each walked by `ofRegion`:
/// the summary of the nodes a round runs. `ofNode` asks this for the loop's own running; the
/// graph's and a region's summary read the very same nodes in their one walk instead.
template <class Reader>
EffectSummary ofLoopRegions(Reader reader, const typename Reader::Graph *graph, gc_node_ref_t ref) {
    EffectSummary summary;
    for (const uint32_t region : reader.loopRegionsOf(graph, ref)) {
        if (region != 0) {
            summary |= ofRegion(reader, graph, region);
        }
    }
    return summary;
}

template <class Reader>
EffectSummary ofNode(Reader reader, const typename Reader::Graph *graph, gc_node_ref_t ref) {
    EffectSummary summary;
    if (graph == nullptr || !reader.hasNode(graph, ref)) {
        // A missing graph or node is unknown, not an empty effect: the caller cannot conclude
        // from this answer that the node is pure, cannot fault or ends.
        return detail::unknownSummary();
    }
    switch (kindFactsOf(reader.nodeKind(graph, ref)).effect) {
    case EffectContribution::Operator:
        // The one reading of an operator's effect, at this node (`effectSummaryOfOperator`).
        summary |= reader.operatorEffect(graph, ref);
        break;
    case EffectContribution::Call: {
        // A call through a function value: its reach is the value's clause (design principles 3.3),
        // and nothing says what it runs may end or cannot fault. The clause's write of a `var` is
        // state the call writes, as it is for the graph's own summary.
        const detail::OperandClause clause = reader.callClauseOf(*graph, ref);
        summary.external |= clause.external;
        summary.writesVariables |= clause.writesVariables;
        summary.mayFault        = true;
        summary.mayNotTerminate = true;
        break;
    }
    case EffectContribution::Callee:
        return ofGraph(reader, reader.calleeOf(*graph, ref));
    case EffectContribution::Loop: {
        // The node's own running is its rounds (design principles 4.3,
        // evaluation/effect-facts): what a round faults and whether a round may not end (a call
        // through a value, a nested `while`) is what its condition, filter and body say, and the
        // form and the space add what ends the rounds and whether a pull may fault
        // (`loopFormEffect`, the same reading the graph's summary takes, with the regions asked
        // for as regions here rather than walked as nodes of the graph).
        const EffectSummary regions = ofLoopRegions(reader, graph, ref);
        const EffectSummary own     = reader.loopEffectOf(graph, ref);
        summary.mayFault            = regions.mayFault || own.mayFault;
        summary.mayNotTerminate     = regions.mayNotTerminate || own.mayNotTerminate;
        break;
    }
    case EffectContribution::None:
        // A value, a port, a gate, a branch: it computes (or hands on) a value, and what runs
        // inside a branch is a region of this graph rather than this node's own running. `Each` is
        // here for the same reason, and it is a region of this graph too (`EachBody`, and
        // `EachCond` when a comprehension wrote an `if`): what a round does is in this graph's own
        // summary, a round's fault is the fault of the operators in its body, and the round count
        // is bounded, so neither flag is set for it.
        break;
    }
    return summary;
}
} // namespace camel::runtime::effectwalk
