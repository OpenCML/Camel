// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/facts/chain_place.h"

#include "camel/core/oper_shape.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/oper_shape.h"
#include "graph/node_kind_table.h"

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace camel::facts {

namespace {

using camel::graph::NodeKind;
using camel::graph::NodeRef;
using camel::runtime::CarriesOrder;
using camel::runtime::GCNodeKind;
using camel::runtime::NodeBody;

/// The rule for a node's own kind, read from the kind table and the operator's record: no callee
/// is followed here. A direct call is answered by the walk below.
bool statementRule(const graph::GraphView &view, NodeRef node) {
    const GCNodeKind stored       = camel::graph::storedKindOf(view.kindOf(node));
    const bool standsForItsRegion = !view.regionsOwnedBy(node).empty();
    if (stored == GCNodeKind::Oper) {
        const camel::core::OperId oper = view.operatorOf(node);
        if (camel::ops::takesItsOperandAsItsType(camel::runtime::shapeOfOperator(oper))) {
            const auto inputs           = view.inputs(node, graph::PortGroup::Normal);
            const graph::NodeRef source = inputs.size() == 1 ? inputs[0] : graph::kNoNode;
            return camel::runtime::graph::is_chain_statement(
                stored,
                oper,
                view.typeOf(node),
                source != graph::kNoNode ? view.typeOf(source) : nullptr,
                standsForItsRegion);
        }
        return camel::runtime::graph::is_chain_statement(
            stored,
            oper,
            nullptr,
            nullptr,
            standsForItsRegion);
    }
    return camel::runtime::graph::is_chain_statement(
        stored,
        camel::core::kNoOper,
        nullptr,
        nullptr,
        standsForItsRegion);
}

/// The reader the shared chain walk (`graph_placement.h`, `ChainStatementWalk`) uses for both
/// representations: the body is a graph read through its view, and the callee is resolved by the
/// resolver the entry point supplies. The memo and recursion set live for one walk.
struct ChainPlaceReader {
    using Body = const graph::Graph *;
    using Node = graph::NodeRef;

    ChainCalleeOf resolve;
    RecordedFreeOf recorded;
    std::unordered_map<const graph::Graph *, bool> freelyArranged;
    std::unordered_set<const graph::Graph *> active;

    Body calleeOf(Body body, Node node) const { return resolve ? resolve(*body, node) : nullptr; }
    bool calleeIsReady(Body) const { return true; }
    bool calleeDeclaresEffect(Body callee) const {
        const camel::core::type::FunctionType *type = callee->view().funcType();
        return type != nullptr &&
               type->resources().mode == camel::core::sem::ResourceSignature::Mode::Concrete &&
               !type->resources().pure();
    }
    std::optional<bool> freelyArrangedOf(Body callee) const {
        if (recorded) {
            // The owner's record answers for a body the walk does not hold (a unit's record):
            // returned as the owner's answer; no record falls through to the body's own walk.
            if (const auto known = recorded(*callee)) {
                return known;
            }
        }
        const auto known = freelyArranged.find(callee);
        return known != freelyArranged.end() ? std::optional<bool>(known->second) : std::nullopt;
    }
    void setFreelyArranged(Body callee, bool free) { freelyArranged[callee] = free; }
    bool enterActive(Body callee) { return active.insert(callee).second; }
    void leaveActive(Body callee) { active.erase(callee); }
    std::vector<Node> bodyNodes(Body body) const {
        std::vector<Node> nodes;
        nodes.reserve(body->view().nodeSlotCount());
        for (Node ref = 0; ref < body->view().nodeSlotCount(); ++ref) {
            if (body->view().contains(ref)) {
                nodes.push_back(ref);
            }
        }
        return nodes;
    }
    GCNodeKind kindOf(Body body, Node node) const {
        return camel::graph::storedKindOf(body->view().kindOf(node));
    }
    bool operatorIsChain(Body body, Node node) const { return statementRule(body->view(), node); }
};

} // namespace

graph::RegionId statementRegionOf(const graph::GraphView &view, graph::NodeRef node) {
    graph::RegionId region = view.regionOf(node);
    while (region != graph::kNoRegion && region != 0 && region < view.regionCount() &&
           view.region(region).kind == graph::RegionKind::Inline) {
        region = view.region(region).parent;
    }
    return region == graph::kNoRegion ? 0 : region;
}

bool reachesBlockValue(
    const graph::GraphView &view, graph::NodeRef node,
    std::initializer_list<graph::NodeRef> bodyValues) {
    const auto isOwnBlockValue = [&](graph::NodeRef current) {
        const graph::RegionId actual = statementRegionOf(view, current);
        if (actual == 0 &&
            (view.exit() == current ||
             std::find(bodyValues.begin(), bodyValues.end(), current) != bodyValues.end())) {
            return true;
        }
        for (graph::RegionId r = 1; r < view.regionCount(); ++r) {
            const graph::RegionRecord record = view.region(r);
            if (record.result != current) {
                continue;
            }
            graph::RegionId block = r;
            while (block != 0 && block != graph::kNoRegion &&
                   view.region(block).kind == graph::RegionKind::Inline) {
                block = view.region(block).parent;
            }
            if (block == actual) {
                return true;
            }
        }
        return false;
    };
    std::vector<graph::NodeRef> work{node};
    std::unordered_set<graph::NodeRef> seen;
    while (!work.empty()) {
        const graph::NodeRef current = work.back();
        work.pop_back();
        if (!seen.insert(current).second || !view.contains(current)) {
            continue;
        }
        if (isOwnBlockValue(current)) {
            return true;
        }
        for (const graph::PortGroup group : {graph::PortGroup::Normal, graph::PortGroup::Context}) {
            for (graph::NodeRef user : view.users(current, group)) {
                work.push_back(user);
            }
        }
    }
    return false;
}

bool isOrphanedChainGate(const graph::GraphView &view, graph::NodeRef node) {
    return view.contains(node) && view.kindOf(node) == graph::NodeKind::Gate &&
           !view.predecessors(node, graph::EdgeKind::Sync).empty() &&
           view.successors(node, graph::EdgeKind::Sync).empty() && !reachesBlockValue(view, node);
}

bool standsForItsRegion(const graph::GraphView &view, graph::NodeRef node) {
    return !view.regionsOwnedBy(node).empty();
}

bool isChainStatement(
    const graph::Graph &graph, graph::NodeRef node, const ChainCalleeOf &callee,
    const RecordedFreeOf &recorded) {
    if (!graph.view().contains(node)) {
        return false;
    }
    const GCNodeKind stored = camel::graph::storedKindOf(graph.view().kindOf(node));
    if (camel::runtime::kindFactsOf(stored).carriesOrder == CarriesOrder::Callee) {
        // A direct call: follow the graph it names. A callee the resolver cannot see carries the
        // chain, the conservative reading.
        ChainPlaceReader reader;
        reader.resolve  = callee;
        reader.recorded = recorded;
        camel::runtime::ChainStatementWalk<ChainPlaceReader> walk(reader);
        return walk.directCallCarriesChain(&graph, node);
    }
    return statementRule(graph.view(), node);
}

bool graphIsFreelyArranged(
    const graph::Graph &graph, const ChainCalleeOf &callee, const RecordedFreeOf &recorded) {
    ChainPlaceReader reader;
    reader.resolve  = callee;
    reader.recorded = recorded;
    camel::runtime::ChainStatementWalk<ChainPlaceReader> walk(reader);
    return walk.calleeIsFreelyArranged(&graph);
}

bool isBlockValue(
    const graph::GraphView &view, graph::NodeRef node,
    std::initializer_list<graph::NodeRef> bodyValues) {
    if (view.exit() == node ||
        std::find(bodyValues.begin(), bodyValues.end(), node) != bodyValues.end()) {
        return true;
    }
    for (graph::RegionId region = 1; region < view.regionCount(); ++region) {
        const graph::RegionRecord record = view.region(region);
        // A region a rewrite removed is a tombstone in the stored graph and reads as the body's
        // kind here; its result is the node the region held before its removal, not a value now.
        if (record.kind != graph::RegionKind::Root && record.result == node) {
            return true;
        }
    }
    return false;
}

bool occupiesChainPlace(
    const graph::Graph &graph, graph::NodeRef node, const ChainCalleeOf &callee,
    const ChainWaitOf &wait) {
    if (!graph.view().contains(node)) {
        return false;
    }
    for (const graph::NodeRef user : graph.view().successors(node, graph::EdgeKind::Sync)) {
        // A successor that is a statement after this node is a place the chain goes on to, and a
        // GATE after it carries a block's value on. A successor that is a wait beside the chain is
        // not a statement after it (a read waiting on this node's write, or an effect of an inlined
        // body waiting on the statement before the call): the wait says the read must see the
        // write, not that the chain continues with the read.
        if (!wait || !wait(graph, node, user) ||
            graph.view().kindOf(user) == graph::NodeKind::Gate ||
            isChainStatement(graph, user, callee)) {
            return true;
        }
    }
    return graph.view().kindOf(node) != graph::NodeKind::Gate &&
           isChainStatement(graph, node, callee) &&
           !graph.view().predecessors(node, graph::EdgeKind::Sync).empty();
}

bool sameSyncBlock(const graph::GraphView &view, graph::NodeRef a, graph::NodeRef b) {
    return statementRegionOf(view, a) == statementRegionOf(view, b);
}

bool inlinedBodyWait(const graph::GraphView &view, graph::NodeRef pred, graph::NodeRef user) {
    // The inline region a node is code of: the nearest `Inline` region on its path to the root.
    // A node no splice moved into the block is code of the block itself.
    const auto inlineRegionOf = [&](graph::NodeRef node) {
        graph::RegionId region = view.regionOf(node);
        for (size_t steps = 0;
             region != graph::kNoRegion && region != 0 && region < view.regionCount();
             ++steps) {
            const graph::RegionRecord &record = view.region(region);
            if (record.kind == graph::RegionKind::Inline) {
                return region;
            }
            region = record.parent;
        }
        return graph::RegionId{0};
    };
    const graph::RegionId inlineRegion = inlineRegionOf(user);
    if (inlineRegion == 0) {
        return false;
    }
    for (graph::RegionId region = view.regionOf(pred);
         region != graph::kNoRegion && region != 0 && region < view.regionCount();) {
        if (region == inlineRegion) {
            return false;
        }
        region = view.region(region).parent;
    }
    // The wait the splice writes starts at the statement the call was written after -- the block's
    // chain -- and lands on the body's effects: the edge starts at a node that can start a sync
    // edge (`canStartSyncEdge`, src/kernel/runtime/graph_edges.cpp), in the block the body was
    // moved into. A value the block computes is no such node, and a pair of a computed value and
    // code an inline moved into the block is not that wait: what waits there is a read's own wait
    // on a write, judged by the resources, or the block's chain. The regions alone do not say a
    // wait; the node the edge starts at has to be one a wait may start at.
    if (!sameSyncBlock(view, pred, user)) {
        return false;
    }
    return statementRule(view, pred) || view.kindOf(pred) == graph::NodeKind::Gate ||
           view.predecessors(pred, graph::EdgeKind::Sync).empty();
}

bool hasDirectDataDependency(const graph::GraphView &view, graph::NodeRef lhs, graph::NodeRef rhs) {
    if (lhs == rhs || !view.contains(lhs) || !view.contains(rhs)) {
        return false;
    }
    const auto reads = [&](graph::NodeRef reader, graph::NodeRef written) {
        for (const graph::PortGroup group : {graph::PortGroup::Normal, graph::PortGroup::Context}) {
            const auto inputs = view.inputs(reader, group);
            if (std::find(inputs.begin(), inputs.end(), written) != inputs.end()) {
                return true;
            }
        }
        return false;
    };
    return reads(rhs, lhs) || reads(lhs, rhs);
}

bool dataPathReaches(const graph::GraphView &view, graph::NodeRef from, graph::NodeRef to) {
    if (from == to || !view.contains(from) || !view.contains(to)) {
        return false;
    }
    std::vector<graph::NodeRef> pending{to};
    std::unordered_set<graph::NodeRef> seen;
    while (!pending.empty()) {
        const graph::NodeRef id = pending.back();
        pending.pop_back();
        if (id == from) {
            return true;
        }
        if (!seen.insert(id).second) {
            continue;
        }
        for (const graph::PortGroup group : {graph::PortGroup::Normal, graph::PortGroup::Context}) {
            for (graph::NodeRef input : view.inputs(id, group)) {
                pending.push_back(input);
            }
        }
    }
    return false;
}

} // namespace camel::facts

namespace camel::runtime::graph {

bool is_chain_statement(
    GCNodeKind kind, camel::core::OperId oper, const camel::core::type::Type *castTarget,
    const camel::core::type::Type *castSource, bool standsForRegion) {
    // Which order a kind carries, asked once in the table: Never, Always, a kind that owns a region
    // (where the caller's standsForRegion is the answer), the operator, whose answer is its
    // record's and lives in the fact layer, and a direct call, whose answer is its callee's.
    switch (kindFactsOf(kind).carriesOrder) {
    case CarriesOrder::Always:
        // A GATE is where a sync block hands its value on and where the chain's wait reaches that
        // value (docs/design/graph-model/model.cn.md 5.3): the chain orders it though the gate
        // computes nothing. A CALL is one too: the graph it runs is not known here, and nothing
        // says it cannot fail.
        return true;
    case CarriesOrder::Callee:
        // A direct call: only a reader that holds the graph and the program can follow the callee
        // (`is_chain_statement` over the view, below). This kind-only answer is the conservative
        // one -- the same answer the table gave before the callee was followed -- and is not a
        // final answer for a reader that knows the callee.
        return true;
    case CarriesOrder::WithRegion:
        // A branch, a loop or an each is a statement when it carries something: it stands on the
        // outside for what runs inside it (docs/design/graph-model/model.cn.md 5.2). One that
        // carries nothing is a value the model lets a pass arrange freely. An each says its rounds
        // have no order among them, and that is no order *between rounds*: the repetition still
        // runs where the program wrote it, so a round's write is a statement of the graph, not a
        // value a pass may drop or move.
        return standsForRegion;
    case CarriesOrder::FactLayer: {
        // Two questions meet at an operator node, and the fact answers one of them: whether a pass
        // may move, merge or drop the call (`core.arrangeable`, design principles 3.4 -- pure, no
        // external effect, cannot fault, ends), and whether the call must run where the program
        // wrote it. The second is not the first's negation: an operator whose result may not be
        // computed ahead of time keeps its place even when it is pure and cannot fault, and the
        // table states that apart (`mayBeRecomputed`: a stated pure effect, foldable, not a macro,
        // known to end -- `operator_table.cpp`). A chain statement is either: a node an order edge
        // sits on, or a node a pass may not recompute. The second arm adds no node today -- every
        // un-recomputable operator of the tree is also un-arrangeable, because the eleven
        // unfoldable ones and the four macro ones all declare that they may fault -- so this line
        // answers as it did; it is here for the operator that is pure, cannot fault and still may
        // not be recomputed, which the fact alone would read as a value.
        // A passive observation carries no order: it is not a statement even though no pass may
        // recompute it, and the branch it stands in needs no chain because of it. Its run is
        // decided by the planner from what already runs, not by a root or a chain position.
        if (camel::core::OperatorTable::instance().isPassiveObservation(oper)) {
            return false;
        }
        return !camel::facts::operatorArrangeable(oper).all() ||
               !camel::core::OperatorTable::instance().mayBeRecomputed(oper);
    }
    case CarriesOrder::Never:
        // A Data and a Port: computed from what it reads, with nothing to fail and nothing to
        // order.
        return false;
    }
    return false;
}

} // namespace camel::runtime::graph