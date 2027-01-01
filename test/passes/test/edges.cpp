// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Commits a graph that breaks an edge invariant (a cycle of control inputs; a COPY whose type is
 * not its input's) and prints whether the commit accepted it. The third pass commits a valid
 * edit as the control.
 */

#include "camel/core/context/context.h"
#include "camel/core/operator_names.h"
#include "camel/passes/test/edges.h"
#include "camel/facts/arrangeable.h"

#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/cycle.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/graph/graph_placement.h"
#include "camel/graph/graph_view.h"
#include "runtime/graph_build.h"

#include "camel/core/operator_table.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include <algorithm>
#include <array>
#include <exception>
#include <optional>
#include <span>
#include <vector>

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

namespace {

using namespace camel::runtime;

enum class Edit { Cycle, Type, Ok };

const Program *commitEdit(
    const camel::core::context::context_ptr_t &context, const Program *program, std::ostream &os,
    Edit edit) {
    if (program == nullptr || program->root() == nullptr) {
        return program;
    }
    RuntimeGraphDraftSession session(context, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    switch (edit) {
    case Edit::Cycle: {
        const gc_node_ref_t a = blankNode(transaction);
        const gc_node_ref_t b = blankNode(transaction);
        draft.setNormInputs(a, std::span<const gc_node_ref_t>(&b, 1));
        draft.setNormInputs(b, std::span<const gc_node_ref_t>(&a, 1));
        break;
    }
    case Edit::Type: {
        const gc_node_ref_t value = draft.materializeStaticValue(
            camel::core::rtdata::toSlot<float>(1.0f),
            camel::core::type::Type::Float32());
        const gc_node_ref_t copy =
            draft.addOperNode(camel::core::type::Type::Int32(), nullptr, camel::core::kCopyOperatorUri);
        draft.setNormInputs(copy, std::span<const gc_node_ref_t>(&value, 1));
        break;
    }
    case Edit::Ok: {
        // The session hands out one graph per graph it edits, and it stays where the session put
        // it: a pass binds that graph by reference and keeps it while it edits. An accessor that
        // made a new object per call would leave the pass writing into a graph the commit never
        // sees, and a value where a reference is expected is not a compile error at the call site.
        // The identity is what can be looked at here; the type is held by the static_assert in
        // draft_session.h. Nothing here names the graph's type: what the session hands out is
        // what a pass edits, and the test is about the one it hands out, not about its name.
        auto *first  = &session.edit(program->root());
        auto *second = &session.edit(program->root());
        blankNode(*first);
        auto *afterEdit = &session.edit(program->root());
        if (first == second && first == afterEdit) {
            os << "EDGES transaction stable\n";
        } else {
            os << "EDGES transaction moved: " << first << " " << second << " " << afterEdit << "\n";
        }
        blankNode(*first);
        break;
    }
    }
    try {
        const Program *next = session.commit();
        os << "EDGES accepted\n";
        return next;
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return program;
    }
}

} // namespace

const Function *EdgesCycleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    return passResultFunction(commitEdit(context_, program, os, Edit::Cycle));
}

const Function *EdgesTypeTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    return passResultFunction(commitEdit(context_, program, os, Edit::Type));
}

const Function *EdgesOkTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    return passResultFunction(commitEdit(context_, program, os, Edit::Ok));
}

// The order edge the design adds (docs/design/evaluation/evaluation.cn.md 2): it is not a port and not
// a control input, it survives the commit as an edge of the frozen graph, and the seal check
// refuses one whose user is a pure node (4.6).
const Function *EdgesOrderOkTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction          = session.edit(program->root());
    auto &draft                = transaction.edit();
    const gc_node_ref_t first  = anchorNode(transaction);
    const gc_node_ref_t second = anchorNode(transaction);
    const gc_node_ref_t third  = anchorNode(transaction);
    os << "ORDER wrote=" << (draft.appendOrderDependency(second, first) ? 1 : 0)
       << " twice=" << (draft.appendOrderDependency(second, first) ? 1 : 0) << "\n";
    os << "ORDER preds=" << draft.view().predecessors(second, camel::graph::EdgeKind::Order).size()
       << " users=" << draft.orderUsersOf(first).size() << "\n";
    // Two predecessors of one user, appended in the order that is not their numbering order: the
    // frozen graph writes one node's side edges by the predecessor's number, so what a dump of it
    // prints does not depend on the order a rewrite collected them in.
    os << "ORDER wrote_reversed=" << (draft.appendOrderDependency(third, second) ? 1 : 0)
       << (draft.appendOrderDependency(third, first) ? 1 : 0) << "\n";
    try {
        const Program *next = session.commit();
        const auto *root    = next->graph(rootId);
        os << "EDGES accepted\n";
        // The graph holds the edge in its own array, and the per-node reader (the one every
        // scheduler and pass uses) agrees with that array node for node.
        size_t seen    = 0;
        size_t ordered = 0;
        bool sorted    = true;
        for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
            const auto preds = root->view().predecessors(it.ref(), camel::graph::EdgeKind::Order);
            seen += preds.size();
            ordered += preds.empty() ? 0 : 1;
            for (size_t i = 1; i < preds.size(); ++i) {
                if (preds[i - 1] > preds[i]) {
                    sorted = false;
                }
            }
        }
        os << "ORDER frozen_agrees=" << (seen == root->orderEdgeCount() ? 1 : 0)
           << " some_node_ordered=" << (ordered != 0 ? 1 : 0)
           << " frozen_sorted=" << (sorted ? 1 : 0) << "\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

const Function *EdgesOrderPureTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    // A negative case must be built in the layer that owns the invariant. The seal check owns "no
    // order edge on a pure node" (docs/design/graph-model/model.cn.md 5.2) and it reads a finished
    // graph; the draft only writes the edges a rewrite asks for. Since the encoder drops an order
    // edge whose user takes no order (planDraftPayload), a bad graph built through a draft is never
    // written at all: the case would print "wrote=1" and then watch the commit accept a graph
    // without the edge. So the case builds the bad graph *here*, on the frozen records, and hands
    // it to the seal check. The draft's half is asserted to be "no longer produced" instead.
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction          = session.edit(program->root());
    auto &draft                = transaction.edit();
    const gc_node_ref_t anchor = anchorNode(transaction);
    // A constant is a pure node: nothing about it can be ordered.
    const gc_node_ref_t constant = draft.materializeStaticValue(
        camel::core::rtdata::toSlot<float>(1.0f),
        camel::core::type::Type::Float32());
    os << "ORDER wrote=" << (draft.appendOrderDependency(constant, anchor) ? 1 : 0) << "\n";
    // The encoder's own reading: the edge was asked for and the plan drops it, because the node it
    // would order takes no order -- so the graph the draft hands the commit does not have it.
    const GraphId rootId = program->root()->id();
    const Program *next  = session.commit();
    const auto *root     = next != nullptr ? next->graph(rootId) : nullptr;
    os << "ORDER frozen_edges=" << (root != nullptr ? root->orderEdgeCount() : 0) << "\n";

    // The bad graph itself: two pure nodes and an order edge on the user of them. It is written
    // straight into the frozen form the seal check reads, so nothing in the builder can drop it.
    GCGraphPayloadShape shape;
    shape.nodeCount      = 2;
    shape.orderEdgeCount = 1;
    shape.edgeCount      = 1;
    const auto sameType = camel::core::type::Type::Float32()->typeId();
    auto *bad           = GCGraphBuildAccess::create(
        context_->graphIds().allocate(),
        GCGraphDerivation{},
        createGraphDebugRecord("test$order_pure", "test$order_pure"),
        camel::core::type::FunctionType::create(),
        std::nullopt,
        std::span<camel::core::type::Type *const>{},
        nullptr,
        nullptr,
        kInvalidGraphId,
        std::span<const GCGraphRef>{},
        shape,
        [&](GCGraphPayloadArena &arena) {
            for (gc_node_ref_t ref = 0; ref < 2; ++ref) {
                GCNode node;
                node.kind        = GCNodeKind::Data;
                node.typeId      = sameType;
                arena.nodes[ref] = node;
            }
            // Node 0 is ordered after node 1: its input run holds that one predecessor, all of it
            // in the order group (the with and sync groups are empty), and node 1 has no inputs.
            arena.nodes[1].inBegin = 1;
            arena.nodes[2]         = GCNode{.inBegin = 1};
            arena.inputs[0]        = 1;
            arena.entryNode     = 0;
            arena.exitNode      = 1;
            arena.outputNode    = 0;
        },
        std::span<const slot_t>{});
    // The seal check's question about a node -- does it take an order? -- is a **fact** now
    // (`facts::nodeIsFreelyArrangeable`), and a fact is answered only for a graph some store holds:
    // for a frozen graph that is one the context was told about (`facts.cpp`, `storeHolding`). A
    // graph built here had been told to nobody, so the answer was "not freely arrangeable" and the
    // check accepted it. A rewrite's encoded graph is announced the same way before it is bound
    // (`draft_session.cpp`, `noteUnboundRuntimeGraph`); the bad graph is announced here too.
    context_->noteUnboundRuntimeGraph(bad);
    try {
        validateRuntimeGraphEdges(*program, bad);
        os << "EDGES accepted\n";
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
    }
    return passResultFunction(program);
}

const Function *EdgesOrderScheduleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction        = session.edit(program->root());
    auto &draft              = transaction.edit();
    const gc_node_ref_t exit = camel::passes::test::exitGateOf(transaction);
    if (exit == kInvalidNodeRef) {
        os << "ORDER no_exit=1\n";
        return passResultFunction(program);
    }
    // Three anchors: two the exit waits for, so both run and neither reaches the other, and one
    // nothing waits for, so it does not run at all.
    const gc_node_ref_t first  = anchorNode(transaction);
    const gc_node_ref_t second = anchorNode(transaction);
    const gc_node_ref_t never  = anchorNode(transaction);
    const gc_node_ref_t late   = anchorNode(transaction);
    (void)draft.appendWait(exit, first);
    (void)draft.appendWait(exit, second);
    (void)draft.appendWait(exit, late);
    // `second` orders `first` after it: the layout must put `second` first even though the exit
    // lists `first` first. `never` orders the exit after itself and must not enter the layout.
    const bool wroteOrdered = draft.appendOrderDependency(first, second);
    const bool wroteNever   = draft.appendOrderDependency(exit, never);
    os << "ORDER wrote=" << (wroteOrdered ? 1 : 0) << (wroteNever ? 1 : 0) << "\n";
    try {
        const Program *next = session.commit();
        const auto *root    = next->graph(rootId);
        os << "EDGES accepted\n";
        const auto heldPlan = root->execPlan();
        const auto &topo    = heldPlan->topo;
        const auto position = [&](gc_node_ref_t ref) {
            const auto found = std::ranges::find(topo, ref);
            return found == topo.end() ? topo.size() : static_cast<size_t>(found - topo.begin());
        };
        // The single order edge between two nodes the layout holds: did the order move `first`
        // behind `second`? (It is listed as the exit's first control input, so without the order
        // edge it comes first.)
        size_t orderedPairs  = 0;
        size_t orderedOk     = 0;
        size_t droppedAbsent = 0;
        for (gc_node_ref_t edgeUser = 0; edgeUser < root->nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred : root->view().predecessors(edgeUser, camel::graph::EdgeKind::Order)) {
                const bool userRuns = position(edgeUser) != topo.size();
                const bool predRuns = position(edgePred) != topo.size();
                if (userRuns && predRuns) {
                    ++orderedPairs;
                    orderedOk += position(edgePred) < position(edgeUser) ? 1 : 0;
                } else if (userRuns && !predRuns) {
                    ++droppedAbsent;
                }
            }
        }
        os << "ORDER ordered_pairs=" << orderedPairs << " obeyed=" << orderedOk << "\n";
        os << "ORDER unexecuted_pred_absent=" << droppedAbsent << "\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

namespace {

using namespace camel::runtime;

/// An anchor chain A -> B -> C of three nodes that may carry an order edge (an anchor of the tests
/// is not a pure node, docs/design/graph-model/model.cn.md 5.2), committed as part of the program.
struct OrderChain {
    gc_node_ref_t a = kInvalidNodeRef;
    gc_node_ref_t b = kInvalidNodeRef;
    gc_node_ref_t c = kInvalidNodeRef;
};

gc_node_ref_t chainAnchorNode(camel::runtime::GraphTransaction &transaction) {
    auto &draft                               = transaction.edit();
    const camel::runtime::gc_node_ref_t value = draft.materializeStaticValue(
        camel::core::rtdata::toSlot<float>(1.0f),
        camel::core::type::Type::Float32());
    const camel::runtime::gc_node_ref_t node =
        draft.addOperNode(camel::core::type::Type::Float32(), nullptr, camel::core::uri::Println);
    draft.setNormInputs(node, std::span<const camel::runtime::gc_node_ref_t>(&value, 1));
    // The anchor is a statement of the block it lands in, and it is written after what that block
    // already holds: it runs after them. A statement a draft appends without giving it that place
    // leaves two writes to one resource with no path between them, which the commit's order check
    // refuses (design principles 3.3) -- and the graph the front end builds has the same shape, so
    // an anchor that skipped this read like a program rather than like a test.
    const uint32_t block        = camel::runtime::controlRegionOf(draft, node);
    gc_node_ref_t previousBlock = kInvalidNodeRef;
    for (gc_node_ref_t id = 0; id < node; ++id) {
        if (!draft.alive(id) || camel::runtime::controlRegionOf(draft, id) != block) {
            continue;
        }
        // The block's last statement, not a value it computes: an order edge's two ends are
        // effects or nodes that may fault (docs/design/graph-model/model.cn.md 5.2), which is the same question the
        // front end's walk asks of the nodes it orders.
        if (!camel::facts::nodeIsFreelyArrangeable(draft, id)) {
            previousBlock = id;
        }
    }
    if (previousBlock != kInvalidNodeRef) {
        (void)draft.appendOrderDependency(node, previousBlock);
    }
    return node;
}

/// Writes the chain into the root graph and commits it. Returns the committed program, or null
/// when the program has no root.
const Program *writeOrderChain(
    const camel::core::context::context_ptr_t &context, const Program *program, GraphId &rootId,
    OrderChain &chain) {
    if (program == nullptr || program->root() == nullptr) {
        return nullptr;
    }
    rootId = program->root()->id();
    RuntimeGraphDraftSession session(context, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    chain.a           = anchorNode(transaction);
    chain.b           = anchorNode(transaction);
    chain.c           = anchorNode(transaction);
    draft.appendOrderDependency(chain.b, chain.a);
    draft.appendOrderDependency(chain.c, chain.b);
    return session.commit();
}

/// Prints the order edges of a committed graph as `pred>user`, in the order the graph holds them.
void printOrderEdges(const Program *program, GraphId rootId, std::ostream &os) {
    const auto *root = program->graph(rootId);
    os << "ORDER edges=" << (root != nullptr ? root->orderEdgeCount() : 0);
    if (root != nullptr) {
        for (gc_node_ref_t edgeUser = 0; edgeUser < root->nodeCount(); ++edgeUser) {
            for (const gc_node_ref_t edgePred : root->view().predecessors(edgeUser, camel::graph::EdgeKind::Order)) {
                os << ' ' << edgePred << '>' << edgeUser;
            }
        }
    }
    os << "\n";
}

} // namespace

// The orderings that pass through a removed node survive it: A -> B -> C becomes A -> C.
const Function *EdgesOrderSpliceTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    GraphId rootId;
    OrderChain chain;
    const Program *withChain = writeOrderChain(context_, program, rootId, chain);
    if (withChain == nullptr) {
        return passResultFunction(program);
    }
    printOrderEdges(withChain, rootId, os);
    // The same call a dead-code pass makes to drop a statement the graph no longer needs.
    RuntimeGraphDraftSession session(context_, withChain);
    session.edit(withChain->graph(rootId)).edit().eraseNode(chain.b);
    const Program *committed = nullptr;
    try {
        committed = session.commit();
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(withChain);
    }
    os << "EDGES accepted\n";
    printOrderEdges(committed, rootId, os);
    return passResultFunction(committed);
}

// A replacement takes the replaced node's order edges, both directions: A -> B -> C becomes
// A -> D -> C.
const Function *EdgesOrderReplaceTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    GraphId rootId;
    OrderChain chain;
    const Program *withChain = writeOrderChain(context_, program, rootId, chain);
    if (withChain == nullptr) {
        return passResultFunction(program);
    }
    printOrderEdges(withChain, rootId, os);
    RuntimeGraphDraftSession session(context_, withChain);
    auto &transaction               = session.edit(withChain->graph(rootId));
    auto &draft                     = transaction.edit();
    const gc_node_ref_t replacement = anchorNode(transaction);
    draft.takeStatementPlace(chain.b, replacement);
    draft.eraseNode(chain.b);
    const Program *committed = nullptr;
    try {
        committed = session.commit();
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(withChain);
    }
    os << "EDGES accepted replacer=" << replacement << "\n";
    printOrderEdges(committed, rootId, os);
    return passResultFunction(committed);
}

const Function *CommitIndependentTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    // Three sessions over one program. The first two edit the same graph (the root), the third
    // another one: every commit makes a program of its own, none of them refuses, and the program
    // they started from is as it was.
    GCGraph *other = nullptr;
    for (auto *graph : program->graphs()) {
        if (graph != program->root()) {
            other = graph;
            break;
        }
    }
    const GraphId rootId        = program->root()->id();
    const GCGraph *rootBefore   = program->graph(rootId);
    const size_t rootNodesStart = rootBefore->nodeCount();
    RuntimeGraphDraftSession first(context_, program);
    RuntimeGraphDraftSession second(context_, program);
    RuntimeGraphDraftSession third(context_, program);
    blankNode(first.edit(program->root()));
    blankNode(second.edit(program->root()));
    blankNode(second.edit(program->root()));
    if (other != nullptr) {
        third.edit(other).edit();
    }
    const Program *one = first.commit();
    const Program *two = second.commit();
    const Program *tre = other != nullptr ? third.commit() : nullptr;
    const bool distinct = one != two && one != program && two != program;
    const auto *rootOne = one->graph(rootId);
    const auto *rootTwo = two->graph(rootId);
    os << "INDEPENDENT distinct=" << (distinct ? 1 : 0)
       << " one_nodes=" << (rootOne->nodeCount() - rootNodesStart)
       << " two_nodes=" << (rootTwo->nodeCount() - rootNodesStart)
       << " start_untouched=" << (program->graph(rootId) == rootBefore &&
                                  rootBefore->nodeCount() == rootNodesStart ? 1 : 0)
       << " third_root_shared="
       << (tre != nullptr && tre->graph(rootId) == rootBefore ? 1 : 0) << "\n";
    return passResultFunction(two);
}

const Function *EdgesSyncForkTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    // One statement two statements follow: what the splice leaves behind when it cannot move a
    // statement to the end of the chain growing from it (docs/design/graph-model/model.cn.md 5.3).
    const gc_node_ref_t first         = chainAnchorNode(transaction);
    const gc_node_ref_t second        = chainAnchorNode(transaction);
    const gc_node_ref_t third         = chainAnchorNode(transaction);
    const gc_node_ref_t afterFirst[1] = {first};
    // Both statements record `first` as their chain predecessor: the draft takes the fork, and the
    // commit is where it is refused (docs/design/graph-model/model.cn.md 5.2).
    draft.setChainInputs(second, afterFirst);
    draft.setChainInputs(third, afterFirst);
    os << "SYNCFORK fork=" << first << ">" << second << ", " << first << ">" << third << "\n";
    try {
        const Program *next = session.commit();
        os << "EDGES accepted\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

const Function *EdgesSyncForkGateTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    // 5.3's other shape: the one chain end hands its value on, and a GATE does that for each block
    // that ends on it -- so two GATEs may follow one statement. It is an end of the chain, not a
    // continuation of it, and the seal check accepts it.
    const gc_node_ref_t tail = chainAnchorNode(transaction);
    for (float written : {2.0f, 3.0f}) {
        const gc_node_ref_t value = draft.materializeStaticValue(
            camel::core::rtdata::toSlot(written),
            camel::core::type::Type::Float32());
        const gc_node_ref_t gate = draft.addGateNode(camel::core::type::Type::Float32());
        draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
        const uint32_t block = draft.addRegion(GCRegionKind::Block, 0);
        draft.setNodeRegion(gate, block);
        draft.setRegionResult(block, gate);
        const gc_node_ref_t afterTail[1] = {tail};
        draft.setSyncInputs(gate, afterTail);
    }
    os << "SYNCFORKGATE tail=" << tail << "\n";
    try {
        const Program *next = session.commit();
        os << "EDGES accepted\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

const Function *EdgesSyncGateManyTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    // A statement of a chain follows one other statement: a second predecessor is a fork of the
    // chain, which the commit refuses (model 5.3). The draft takes the edges it is given -- a draft
    // is written node by node, and what is written may not be readable yet (resources.cn.md 7) --
    // so the refusal is read at the commit. The program still holds the graph it had before the
    // edit, and the commit below is tried on that graph alone.
    {
        RuntimeGraphDraftSession session(context_, program);
        auto &transaction           = session.edit(program->root());
        auto &draft                 = transaction.edit();
        const gc_node_ref_t first   = chainAnchorNode(transaction);
        const gc_node_ref_t second  = chainAnchorNode(transaction);
        const gc_node_ref_t third   = chainAnchorNode(transaction);
        const gc_node_ref_t both[2] = {first, second};
        bool statementRefused       = false;
        try {
            draft.setSyncInputs(third, both);
        } catch (const std::logic_error &) {
            statementRefused = true;
        }
        os << "SYNCMANY statement_two_preds_refused=" << (statementRefused ? 1 : 0) << "\n";
        os << "SYNCMANY statement_two_preds_taken="
           << draft.view().predecessors(third, camel::graph::EdgeKind::Sync).size() << "\n";
        try {
            (void)session.commit();
            os << "SYNCMANY fork_accepted\n";
        } catch (const std::exception &error) {
            os << "EDGES refused: " << error.what() << "\n";
        }
    }
    // The chain with one edge on `third` commits, and a GATE that ends its chain is where a block
    // or a region hands its value on, and it waits for both.
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction           = session.edit(program->root());
    auto &draft                 = transaction.edit();
    const gc_node_ref_t first   = chainAnchorNode(transaction);
    const gc_node_ref_t second  = chainAnchorNode(transaction);
    const gc_node_ref_t third   = chainAnchorNode(transaction);
    const gc_node_ref_t both[2] = {first, second};
    draft.setSyncPredecessor(third, second);
    const gc_node_ref_t value = draft.materializeStaticValue(
        camel::core::rtdata::toSlot(2.0f), camel::core::type::Type::Float32());
    const gc_node_ref_t gate = draft.addGateNode(camel::core::type::Type::Float32());
    draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
    const uint32_t block = draft.addRegion(GCRegionKind::Block, 0);
    draft.setNodeRegion(gate, block);
    draft.setRegionResult(block, gate);
    draft.setSyncInputs(gate, both);
    os << "SYNCMANY gate_preds=" << draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).size() << "\n";
    try {
        const Program *next = session.commit();
        const auto *root    = next->graph(rootId);
        size_t widest       = 0;
        for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
            if (root->node(it.ref())->kind == GCNodeKind::Gate) {
                widest = std::max(widest, root->view().predecessors(it.ref(), camel::graph::EdgeKind::Sync).size());
            }
        }
        os << "EDGES accepted\n";
        os << "SYNCMANY frozen_widest_gate=" << widest << "\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

// A statement that reads what the statement before it wrote has one sync edge that is both its
// place in the chain and its wait on that write. Erasing the statement before it hands the place to
// the follower and recomputes the wait on what the erased statement followed: the follower's one
// sync edge is both again, now from the earlier writer.
const Function *EdgesChainWaitDeleteTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction             = session.edit(program->root());
    auto &draft                   = transaction.edit();
    const gc_node_ref_t before    = chainAnchorNode(transaction);
    const gc_node_ref_t removed   = chainAnchorNode(transaction);
    const gc_node_ref_t reader    =
        draft.addOperNode(camel::core::type::Type::Bool(), nullptr, "io:has_input");
    const gc_node_ref_t after     = chainAnchorNode(transaction);
    draft.setChainInputs(removed, std::span<const gc_node_ref_t>(&before, 1));
    draft.setChainInputs(reader, std::span<const gc_node_ref_t>(&removed, 1));
    draft.setChainInputs(after, std::span<const gc_node_ref_t>(&reader, 1));
    const auto contains = [](const std::vector<gc_node_ref_t> &nodes, gc_node_ref_t node) {
        return std::find(nodes.begin(), nodes.end(), node) != nodes.end();
    };
    const std::vector<gc_node_ref_t> waitsBefore = draft.writeWaitsOf(reader);
    const bool placeBefore                       = draft.chainPrevOf(reader) == removed;
    const bool waitBefore                        = contains(waitsBefore, removed);
    draft.eraseNode(removed);
    const std::vector<gc_node_ref_t> waitsAfter = draft.writeWaitsOf(reader);
    const bool placeAfter                       = draft.chainPrevOf(reader) == before;
    const bool waitAfter                        = contains(waitsAfter, before);
    const auto predsAfter                       = draft.view().predecessors(reader, camel::graph::EdgeKind::Sync);
    os << "CHAINWAIT before_place=" << (placeBefore ? 1 : 0)
       << " before_wait=" << (waitBefore ? 1 : 0) << " after_place=" << (placeAfter ? 1 : 0)
       << " after_wait=" << (waitAfter ? 1 : 0) << " after_preds=" << predsAfter.size() << "\n";
    try {
        const std::vector<gc_node_ref_t> committedRefs = session.committedNodeRefs(program->root());
        const Program *next                            = session.commit();
        const auto *root                               = next->graph(rootId);
        const gc_node_ref_t beforeRef                  = committedRefs[before];
        const gc_node_ref_t readerRef                  = committedRefs[reader];
        const auto frozenPreds =
            root->view().predecessors(readerRef, camel::graph::EdgeKind::Sync);
        os << "EDGES accepted\n";
        os << "CHAINWAIT frozen_place=" << (root->view().chainPrevOf(readerRef) == beforeRef ? 1 : 0)
           << " frozen_preds=" << frozenPreds.size() << "\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

const Function *EdgesSyncGateTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction        = session.edit(program->root());
    auto &draft              = transaction.edit();
    const gc_node_ref_t tail = chainAnchorNode(transaction);
    // The value the GATE lets out, and the GATE itself: the chain's tail reaches the value through
    // the GATE (5.3).
    const gc_node_ref_t value = draft.materializeStaticValue(
        camel::core::rtdata::toSlot<float>(2.0f),
        camel::core::type::Type::Float32());
    const gc_node_ref_t gate = draft.addGateNode(camel::core::type::Type::Float32());
    draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
    const uint32_t block = draft.addRegion(GCRegionKind::Block, 0);
    draft.setNodeRegion(gate, block);
    draft.setRegionResult(block, gate);
    // The wait is the chain's tail, written as a sync edge (docs/design/graph-model/model.cn.md 5.3: a
    // GATE has one data port and one sync predecessor, and no control input at all).
    const bool wrote = draft.setSyncPredecessor(gate, tail);
    os << "SYNCGATE wrote=" << (wrote ? 1 : 0) << "\n";
    if (!wrote) {
        return passResultFunction(program);
    }
    try {
        const Program *next = session.commit();
        const auto *root    = next->graph(rootId);
        os << "EDGES accepted\n";
        // What the graph the commit made holds, counted over every node: the node refs a draft
        // hands out are the graph's own only until it is encoded.
        size_t syncEdges   = 0;
        size_t gates       = 0;
        size_t gatesWaited = 0;
        for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
            const auto preds = root->view().predecessors(it.ref(), camel::graph::EdgeKind::Sync);
            syncEdges += preds.size();
            if (root->node(it.ref())->kind != GCNodeKind::Gate) {
                continue;
            }
            ++gates;
            gatesWaited += preds.empty() ? 0 : 1;
        }
        os << "SYNCGATE frozen_sync_edges=" << syncEdges << " gates=" << gates
           << " gates_waiting_on_the_chain=" << gatesWaited
           << "\n";

        RuntimeGraphDraftSession handover(context_, next);
        auto &handoverTransaction = handover.edit(next->root());
        auto &chain               = handoverTransaction.edit();
        size_t gatesBefore        = 0;
        for (gc_node_ref_t id = 0; id < chain.nodeSlotCount(); ++id) {
            const DraftNodeHeader *header = chain.header(id);
            gatesBefore += header != nullptr && header->kind == GCNodeKind::Gate ? 1 : 0;
        }
        const gc_node_ref_t first  = chainAnchorNode(handoverTransaction);
        const gc_node_ref_t middle = chainAnchorNode(handoverTransaction);
        const gc_node_ref_t last   = chainAnchorNode(handoverTransaction);
        chain.setSyncPredecessor(middle, first);
        chain.setSyncPredecessor(last, middle);
        chain.appendOrderDependency(middle, first);
        const gc_node_ref_t shared = chain.materializeStaticValue(
            camel::core::rtdata::toSlot<float>(7.0f),
            camel::core::type::Type::Float32());
        const gc_node_ref_t plainReader =
            chain.addOperNode(camel::core::type::Type::Float32(), nullptr, camel::core::kCopyOperatorUri);
        chain.setNormInputs(plainReader, std::span<const gc_node_ref_t>(&shared, 1));
        chain.takeStatementPlace(middle, shared);
        chain.eraseNode(middle);
        const gc_node_ref_t orphan      = chainAnchorNode(handoverTransaction);
        const gc_node_ref_t orphanValue = chain.materializeStaticValue(
            camel::core::rtdata::toSlot<float>(8.0f),
            camel::core::type::Type::Float32());
        chain.takeStatementPlace(orphan, orphanValue);
        chain.eraseNode(orphan);

        const std::vector<gc_node_ref_t> committedRefs = handover.committedNodeRefs(next->root());
        const Program *committed                       = handover.commit();
        const auto *changed                            = committed->graph(rootId);
        const gc_node_ref_t firstRef                   = committedRefs[first];
        const gc_node_ref_t lastRef                    = committedRefs[last];
        const gc_node_ref_t sharedRef                  = committedRefs[shared];
        const gc_node_ref_t readerRef                  = committedRefs[plainReader];
        gc_node_ref_t chainGate                        = kInvalidNodeRef;
        size_t gatesAfter                              = 0;
        for (auto it = changed->nodes().begin(); it != changed->nodes().end(); ++it) {
            const GCNode *node = changed->node(it.ref());
            if (node->kind != GCNodeKind::Gate) {
                continue;
            }
            ++gatesAfter;
            const auto inputs = changed->normInputsOf(it.ref());
            if (inputs.size() == 1 && inputs.front() == sharedRef) {
                chainGate = it.ref();
            }
        }
        const bool predecessor = chainGate != kInvalidNodeRef &&
                                 changed->view().predecessors(chainGate, camel::graph::EdgeKind::Sync).size() == 1 &&
                                 changed->view().predecessors(chainGate, camel::graph::EdgeKind::Sync).front() == firstRef;
        const bool successor = chainGate != kInvalidNodeRef &&
                               changed->view().predecessors(lastRef, camel::graph::EdgeKind::Sync).size() == 1 &&
                               changed->view().predecessors(lastRef, camel::graph::EdgeKind::Sync).front() == chainGate;
        const auto readerInputs = changed->normInputsOf(readerRef);
        const bool sharedValueDirect =
            readerInputs.size() == 1 && readerInputs.front() == sharedRef;
        const bool orderOnGate = chainGate != kInvalidNodeRef &&
                                 changed->view().predecessors(chainGate, camel::graph::EdgeKind::Order).size() == 1 &&
                                 changed->view().predecessors(chainGate, camel::graph::EdgeKind::Order).front() == firstRef;
        const bool orderOnValue = !changed->view().predecessors(sharedRef, camel::graph::EdgeKind::Order).empty();
        os << "SYNCPLACE middle_gate=" << (chainGate != kInvalidNodeRef ? 1 : 0)
           << " predecessor=" << (predecessor ? 1 : 0) << " successor=" << (successor ? 1 : 0)
           << " gate_delta=" << (gatesAfter - gatesBefore)
           << " shared_value_direct=" << (sharedValueDirect ? 1 : 0)
           << " order_on_gate=" << (orderOnGate ? 1 : 0)
           << " order_on_value=" << (orderOnValue ? 1 : 0) << "\n";
        return passResultFunction(committed);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

// The shared judgement, on the side that has no back end to protect it: two statements that each
// follow the other is a cycle on sync edges (docs/design/evaluation/evaluation.cn.md section 2), and
// camel/runtime/cycle.h walks sync with the other four kinds, so both the draft's check and the
// freeze's walk must name it. The pass prints what the draft's side reports -- found, and whether
// the chain it returns holds both nodes -- and then what the commit does with the same graph.
const Function *EdgesSyncCycleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction             = session.edit(program->root());
    auto &draft                   = transaction.edit();
    const gc_node_ref_t a         = chainAnchorNode(transaction);
    const gc_node_ref_t b         = chainAnchorNode(transaction);
    const gc_node_ref_t afterA[1] = {a};
    const gc_node_ref_t afterB[1] = {b};
    draft.setSyncInputs(a, afterB);
    draft.setSyncInputs(b, afterA);
    DraftCycleEdges edges(draft);
    std::vector<gc_node_ref_t> path;
    const gc_node_ref_t closes = findInputCycle(edges, &path);
    bool hasA                  = false;
    bool hasB                  = false;
    for (gc_node_ref_t node : path) {
        hasA = hasA || node == a;
        hasB = hasB || node == b;
    }
    os << "SYNCCYCLE a=" << a << " b=" << b << " found=" << (closes == kInvalidNodeRef ? 0 : 1)
       << " on_cycle_a=" << (hasA ? 1 : 0) << " on_cycle_b=" << (hasB ? 1 : 0) << "\n";
    try {
        const Program *next = session.commit();
        os << "EDGES accepted\n";
        return passResultFunction(next);
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
}

namespace {

/// The graph the edge cases edit and the pair of statements they write the one sync edge between: a
/// user that is a statement of the body and waits on nothing yet, and a predecessor the user cannot
/// reach that no chain holds. So the edge fills one place of one chain, adds no node, removes none,
/// and closes no loop -- the whole difference between the graph before and after is that edge.
struct EdgePair {
    GCGraph *target    = nullptr;
    gc_node_ref_t user = kInvalidNodeRef;
    gc_node_ref_t pred = kInvalidNodeRef;
    size_t operators   = 0;
    size_t statements  = 0;
};

EdgePair findEdgePair(const Program *program) {
    EdgePair found;
    if (program == nullptr || program->root() == nullptr) {
        return found;
    }
    // A graph that is not the program's root, edited the way a pass over a function value edits it
    // (`graph.open` in modules/graph/txn.cpp roots the session at the function's graph and commits
    // detached): the shape the commit's delivery sits on.
    auto *target = program->root();
    for (GCGraph *ref : program->root()->refs()) {
        GCGraph *called = ref != nullptr && program->holds(*ref) ? ref : nullptr;
        if (called != nullptr && called != program->root()) {
            target = called;
            break;
        }
    }
    found.target = target;
    std::vector<gc_node_ref_t> statements;
    std::vector<gc_node_ref_t> sameRegion;
    gc_node_ref_t maxRef = 0;
    for (auto it = target->nodes().begin(); it != target->nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const GCNode *node      = target->node(ref);
        maxRef                  = std::max(maxRef, ref);
        // One region only: an edge that crosses an arm of a branch is a graph the seal refuses,
        // and the body is the one region every statement of it is in. The user must be a statement
        // a sync edge may end on: one that can fault or has an effect, not a pure operator; the
        // predecessor may be any node a chain may start with.
        if (node == nullptr || target->nodeRegion(ref) != 0) {
            continue;
        }
        sameRegion.push_back(ref);
        if (node->kind != GCNodeKind::Oper) {
            continue;
        }
        ++found.operators;
        if (camel::runtime::graph::is_chain_statement(*target, ref)) {
            statements.push_back(ref);
        }
    }
    found.statements = statements.size();
    // The statement of the body that waits on nothing yet: a chain is a run, so the edge goes into
    // a place that is free, and the graph has one sync edge more after the edit than before.
    for (const gc_node_ref_t ref : statements) {
        if (target->view().predecessors(ref, camel::graph::EdgeKind::Sync).empty()) {
            found.user = ref;
            break;
        }
    }
    if (found.user == kInvalidNodeRef) {
        return found;
    }
    // Nothing the user already reaches can become its predecessor: the edge would close a loop
    // (the seal refuses it), so the reach is walked first over every kind of user an edge has.
    const auto asList = [](const auto &refs) {
        return std::vector<gc_node_ref_t>(refs.begin(), refs.end());
    };
    std::vector<gc_node_ref_t> reach;
    std::vector<char> seen(static_cast<size_t>(maxRef) + 1, 0);
    reach.push_back(found.user);
    seen[found.user] = 1;
    for (size_t at = 0; at < reach.size(); ++at) {
        const gc_node_ref_t from = reach[at];
        for (const auto &users : {asList(target->view().users(from, camel::graph::PortGroup::Normal)),
                                  asList(target->view().users(from, camel::graph::PortGroup::Context)),
                                  target->view().successors(from, camel::graph::EdgeKind::Sync),
                                  target->view().successors(from, camel::graph::EdgeKind::Order)}) {
            for (const gc_node_ref_t next : users) {
                if (next < seen.size() && !seen[next]) {
                    seen[next] = 1;
                    reach.push_back(next);
                }
            }
        }
    }
    // A node the user does not reach, that waits on nothing and nothing waits on: it can start a
    // chain. A statement first, since a chain is a run of statements; a node that only computes a
    // value the user reads is upstream of it and closes no loop either.
    for (const gc_node_ref_t ref : statements) {
        if (found.pred == kInvalidNodeRef && ref != found.user && !seen[ref] &&
            target->view().successors(ref, camel::graph::EdgeKind::Sync).empty() &&
            target->view().predecessors(ref, camel::graph::EdgeKind::Sync).empty()) {
            found.pred = ref;
        }
    }
    for (const gc_node_ref_t ref : sameRegion) {
        if (found.pred != kInvalidNodeRef || ref == found.user || seen[ref] ||
            !target->view().successors(ref, camel::graph::EdgeKind::Sync).empty()) {
            continue;
        }
        const GCNode *node = target->node(ref);
        if (node != nullptr && !target->view().isBranchValue(ref) && node->kind != GCNodeKind::Func) {
            found.pred = ref;
        }
    }
    return found;
}

/// Every edge of `graph` as one line of text: the two data-port runs, the sync run and the order run, each edge as `kind:user>pred;`. Two graphs made by two runs of one edit are the
/// same graph, edge for edge, exactly when this line is the same; a digest would say that too and
/// say nothing about which edge differed, which is what a red reading has to show.
std::string spelledEdges(const GCGraph &graph) {
    std::string text;
    const auto add = [&text](const char *kind, gc_node_ref_t user, gc_node_ref_t pred) {
        text += kind;
        text += std::to_string(user);
        text += '>';
        text += std::to_string(pred);
        text += ';';
    };
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const GCNode *node      = graph.node(ref);
        if (node == nullptr || node->kind == GCNodeKind::Dead) {
            continue;
        }
        for (const gc_node_ref_t pred : graph.normInputsOf(ref)) {
            add("norm:", ref, pred);
        }
        for (const gc_node_ref_t pred : graph.withInputsOf(ref)) {
            add("with:", ref, pred);
        }
        for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Order)) {
            add("order:", ref, pred);
        }
        for (const gc_node_ref_t pred : graph.view().predecessors(ref, camel::graph::EdgeKind::Sync)) {
            add("sync:", ref, pred);
        }
    }
    return text.empty() ? std::string("none") : text;
}

} // namespace

// An edit whose only difference is one sync edge, and a session that changes nothing. What the
// commit delivers is the draft's own answer to whether it still is the graph it was decoded from;
// the order and sync edges are the graph's own arrays beside the node columns, not ports and not
// entries of a node, and a comparison that reads everything but those two arrays answered "the same
// graph" for an edit that wrote an edge -- which is what a commit would decide delivery by, and
// then release the copy it had encoded and hand back the graph the edit never reached. The edit
// here is written between two statements the graph already has, so no node is added, removed or
// changed and the edge is the whole difference; `reused` is the object identity of the graph, so a
// commit that threw the copy away shows as `reused=1` with the edge missing, and one that kept it
// as `reused=0` with the edge there.
const Function *EdgesEditOnlyTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const EdgePair pair = findEdgePair(program);
    os << "EDITONLY oper=" << pair.operators << " statements=" << pair.statements << "\n";
    if (pair.user == kInvalidNodeRef || pair.pred == kInvalidNodeRef) {
        os << "EDITONLY no_pair\n";
        return passResultFunction(program);
    }
    auto *target             = pair.target;
    const GraphId targetId   = target->id();
    const gc_node_ref_t user = pair.user;
    const gc_node_ref_t pred = pair.pred;
    os << "EDITONLY pair user=" << user << " pred=" << pred << "\n";

    const auto *base = target;
    {
        RuntimeGraphDraftSession session(context_, program, target);
        auto &transaction   = session.edit(target);
        auto &draft         = transaction.edit();
        const bool wrote    = draft.setSyncPredecessor(user, pred);
        const size_t before = base->syncEdgeCount();
        try {
            const Program *next = session.commit();
            const auto *after   = next->graph(targetId);
            const auto preds    = after->view().predecessors(user, camel::graph::EdgeKind::Sync);
            os << "EDITONLY sync wrote=" << (wrote ? 1 : 0) << " before=" << before
               << " after=" << after->syncEdgeCount() << " sync_in=" << preds.size()
               << " mine=" << ((preds.size() == 1 && preds[0] == pred) ? 1 : 0)
               << " reused=" << (after == base ? 1 : 0) << "\n";
            program = next;
            target  = next->graph(targetId);
        } catch (const std::exception &error) {
            os << "EDITONLY refused: " << error.what() << "\n";
            return passResultFunction(program);
        }
    }
    // Nothing at all: the graph must stay the one it was. The draft wrote nothing and the commit
    // found nothing to close in it, so the commit makes no version of it at all -- this is the
    // optimization the case above must not take away, and the draft's own record is what keeps it.
    {
        RuntimeGraphDraftSession session(context_, program, target);
        (void)session.edit(target);
        try {
            const Program *next = session.commit();
            os << "EDITONLY untouched reused=" << (next->graph(targetId) == target ? 1 : 0) << "\n";
            return passResultFunction(next);
        } catch (const std::exception &error) {
            os << "EDITONLY refused: " << error.what() << "\n";
            return passResultFunction(program);
        }
    }
}

// The same edit twice on one program, once alone and once beside a write nothing reads: the two
// graphs the commits make must be the same graph edge for edge. A commit whose answer depends on a
// write somewhere else in the transaction is not reproducible -- two programs that differ only in
// an unrelated write would commit to different graphs -- and the shape that was measured is the one
// where the unrelated write was what made the commit notice the edit at all (`by_cpp` green because
// something else happened to change, rather than because the edge was legal). The unrelated write
// here is a node nothing reads and nothing runs, so it adds no edge: the node count differs between
// the two runs and the four edge lists must not.
const Function *EdgesCommitDifferentialTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const EdgePair pair = findEdgePair(program);
    os << "DIFF oper=" << pair.operators << " statements=" << pair.statements << "\n";
    if (pair.user == kInvalidNodeRef || pair.pred == kInvalidNodeRef) {
        os << "DIFF no_pair\n";
        return passResultFunction(program);
    }
    auto *target             = pair.target;
    const GraphId targetId   = target->id();
    const gc_node_ref_t user = pair.user;
    const gc_node_ref_t pred = pair.pred;
    os << "DIFF pair user=" << user << " pred=" << pred << "\n";
    // One run of the edit. `unrelated` adds the write nothing reads; everything else is the same
    // session, the same draft and the same edge. The session makes a new program and installs
    // nothing, so both runs start from the program this pass was given.
    const auto run = [&](bool unrelated, std::string &error) -> std::string {
        RuntimeGraphDraftSession session(context_, program, target);
        auto &transaction = session.edit(target);
        auto &draft       = transaction.edit();
        if (!draft.setSyncPredecessor(user, pred)) {
            error = "the draft refused the one edge the case is about";
            return {};
        }
        if (unrelated) {
            // A node nothing reads and nothing runs: it changes the graph and it is no edge.
            blankNode(transaction);
        }
        try {
            const Program *next = session.commit();
            const auto *after   = next->graph(targetId);
            if (after == nullptr) {
                error = "the program the commit made does not hold the graph";
                return {};
            }
            return spelledEdges(*after);
        } catch (const std::exception &exception) {
            error = exception.what();
            return {};
        }
    };
    std::string error;
    const std::string alone = run(false, error);
    if (!error.empty()) {
        os << "DIFF refused: " << error << "\n";
        return passResultFunction(program);
    }
    const std::string withUnrelatedWrite = run(true, error);
    if (!error.empty()) {
        os << "DIFF refused: " << error << "\n";
        return passResultFunction(program);
    }
    // The two lines are what a red reading shows: the edge list of each committed graph, in full.
    os << "DIFF a " << alone << "\n";
    os << "DIFF b " << withUnrelatedWrite << "\n";
    os << "DIFF same=" << (alone == withUnrelatedWrite ? 1 : 0) << "\n";
    return passResultFunction(program);
}

// The commit's delivery check (camel/runtime/graph_build.h, `verifyDraftDelivery`). The first half
// commits the one-edge edit with the check on -- a Release build does not run it unless a test asks
// -- and prints that the commit was accepted. The second half hands the check a pair that
// disagrees: a draft that holds the edge, and the graph the commit made before it was written. That
// is the state an encoding that lost an edge leaves behind, and the check must name it: the graph,
// the kind of edge, the two nodes. It reports by throwing (never by an ASSERT, which `NDEBUG` makes
// nothing of), so a shipped build that runs it can still say what is wrong.
const Function *EdgesDeliveryCheckTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const EdgePair pair = findEdgePair(program);
    if (pair.user == kInvalidNodeRef || pair.pred == kInvalidNodeRef) {
        os << "DELIVERY no_pair\n";
        return passResultFunction(program);
    }
    auto *target           = pair.target;
    const GraphId targetId = target->id();
    os << "DELIVERY pair user=" << pair.user << " pred=" << pair.pred << "\n";
    setDraftDeliveryCheckEnabled(true);
    const Program *next = program;
    {
        RuntimeGraphDraftSession session(context_, program, target);
        auto &transaction = session.edit(target);
        auto &draft       = transaction.edit();
        if (!draft.setSyncPredecessor(pair.user, pair.pred)) {
            os << "DELIVERY no_pair\n";
            return passResultFunction(program);
        }
        try {
            next = session.commit();
            os << "DELIVERY commit checked=" << (draftDeliveryCheckEnabled() ? 1 : 0)
               << " accepted=" << (next->graph(targetId) != nullptr ? 1 : 0) << "\n";
        } catch (const std::exception &error) {
            os << "DELIVERY refused: " << error.what() << "\n";
            return passResultFunction(program);
        }
    }
    // The pair that disagrees: the same edit written into a draft of the graph the commit started
    // from, and that graph itself handed to the check as what the commit delivered. That is exactly the
    // state an encoding that lost the edge leaves -- the draft holds it, the graph does not -- and
    // nothing commits here.
    {
        RuntimeGraphDraftSession session(context_, program, target);
        auto &transaction = session.edit(target);
        auto &draft       = transaction.edit();
        if (!draft.setSyncPredecessor(pair.user, pair.pred)) {
            os << "DELIVERY no_second_pair\n";
            return passResultFunction(next);
        }
        try {
            verifyDraftDelivery(transaction, *target, target->name());
            os << "DELIVERY missed\n";
        } catch (const std::exception &error) {
            os << "DELIVERY refused: " << error.what() << "\n";
        }
    }
    return passResultFunction(next);
}

// One node read in every kind there is, and the two readings of its users. The draft keeps one
// list per edge kind as the pass writes each edge; the graph the commit makes keeps one table
// built from the input runs, whose sync and order groups hold the two edge kinds that are not
// ports. A pass asking what reads, waits on or is ordered by a node
// (camel/runtime/effect_liveness.h; `isUnanchoredPure` reads all six) must get the same answer
// from either side -- the graph had no accessor for five of those lists at all before this case
// existed -- so the sets are compared node for node, in the runtime refs the commit gives the
// draft's nodes (a draft's ids stop meaning anything once it is encoded).
const Function *EdgeUsersTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context_, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    // The one node all five kinds reach: a value port (twice, so the five counts are not all
    // equal), a context port, a control input, a place on a `sync` block's chain, and an order
    // edge that goes out of it.
    const gc_node_ref_t source = chainAnchorNode(transaction);
    for (size_t i = 0; i < 2; ++i) {
        const gc_node_ref_t reader =
            draft.addOperNode(camel::core::type::Type::Float32(), nullptr, camel::core::kCopyOperatorUri);
        draft.setNormInputs(reader, std::span<const gc_node_ref_t>(&source, 1));
    }
    const gc_node_ref_t wait     = source;
    const gc_node_ref_t constant = draft.materializeStaticValue(
        camel::core::rtdata::toSlot<float>(4.0f),
        camel::core::type::Type::Float32());
    // A GATE carries a value and nothing else; the node that reads the source as its context is an
    // operator.
    const gc_node_ref_t contextReader = draft.addOperNode(
        camel::core::type::Type::Float32(), nullptr, camel::core::kCopyOperatorUri);
    draft.setNormInputs(contextReader, std::span<const gc_node_ref_t>(&constant, 1));
    draft.setWithInputs(contextReader, std::span<const gc_node_ref_t>(&source, 1));
    // The graph's exit stands on a GATE that waits for the statement through a sync edge: the kind
    // the seal accepts on a gate, and a gate the commit keeps because the exit stands on it.
    const gc_node_ref_t contextual = camel::passes::test::exitGateOf(transaction);
    const gc_node_ref_t controller = anchorNode(transaction);
    (void)draft.appendOrderDependency(controller, source);
    const gc_node_ref_t follower = chainAnchorNode(transaction);
    if (!draft.setSyncPredecessor(follower, source)) {
        os << "EDGE_USERS wrote=0\n";
        return passResultFunction(program);
    }
    draft.appendInput(camel::runtime::DraftEdgeKind::Sync, contextual, wait);
    // An order edge out of `source`: it says it runs before `orderedAfter` when both run, and it
    // carries no value. Its user is an anchor (a conversion) because the seal refuses an order
    // edge on a node that takes no order.
    const gc_node_ref_t orderedAfter = anchorNode(transaction);
    if (!draft.appendOrderDependency(orderedAfter, source)) {
        os << "EDGE_USERS order=0\n";
        return passResultFunction(program);
    }
    // The runtime ref of every live node of the draft, read before the commit, which encodes the
    // drafts as they are now.
    const std::vector<gc_node_ref_t> committed = session.committedNodeRefs(program->root());
    const auto runtimeRefOf                    = [&](gc_node_ref_t id) {
        return id < committed.size() ? committed[id] : kInvalidNodeRef;
    };
    const auto ordered = [](std::vector<gc_node_ref_t> refs) {
        std::sort(refs.begin(), refs.end());
        refs.erase(std::unique(refs.begin(), refs.end()), refs.end());
        return refs;
    };
    const auto draftReading = [&](std::span<const gc_node_ref_t> users) {
        std::vector<gc_node_ref_t> refs;
        for (gc_node_ref_t user : users) {
            refs.push_back(runtimeRefOf(user));
        }
        return ordered(std::move(refs));
    };
    std::vector<std::array<std::vector<gc_node_ref_t>, 4>> draftUsers(committed.size());
    for (gc_node_ref_t id = 0; id < committed.size(); ++id) {
        if (committed[id] == kInvalidNodeRef) {
            continue;
        }
        std::array<std::vector<gc_node_ref_t>, 4> &sets = draftUsers[id];
        sets[0]                                         = draftReading(draft.normUsersOf(id));
        sets[1]                                         = draftReading(draft.withUsersOf(id));
        sets[2]                                         = draftReading(draft.syncUsersOf(id));
        sets[3]                                         = draftReading(draft.orderUsersOf(id));
    }
    const Program *next = nullptr;
    try {
        next = session.commit();
    } catch (const std::exception &error) {
        os << "EDGES refused: " << error.what() << "\n";
        return passResultFunction(program);
    }
    os << "EDGES accepted\n";
    const auto *root        = next->graph(rootId);
    size_t disagreeingNodes = 0;
    for (gc_node_ref_t id = 0; id < committed.size(); ++id) {
        const gc_node_ref_t ref = committed[id];
        if (ref == kInvalidNodeRef) {
            continue;
        }
        const auto asList = [](const auto &refs) {
            return std::vector<gc_node_ref_t>(refs.begin(), refs.end());
        };
        const std::array<std::vector<gc_node_ref_t>, 4> graphReading{
            asList(root->view().users(ref, camel::graph::PortGroup::Normal)),
            asList(root->view().users(ref, camel::graph::PortGroup::Context)),
            root->view().successors(ref, camel::graph::EdgeKind::Sync),
            root->view().successors(ref, camel::graph::EdgeKind::Order)};
        for (size_t kind = 0; kind < graphReading.size(); ++kind) {
            const std::vector<gc_node_ref_t> fromGraph(
                graphReading[kind].begin(),
                graphReading[kind].end());
            if (ordered(fromGraph) != draftUsers[id][kind]) {
                ++disagreeingNodes;
                break;
            }
        }
    }
    const gc_node_ref_t sourceRef = runtimeRefOf(source);
    os << "EDGE_USERS norm=" << root->view().users(sourceRef, camel::graph::PortGroup::Normal).size()
       << " with=" << root->view().users(sourceRef, camel::graph::PortGroup::Context).size()
       << " sync=" << root->view().successors(sourceRef, camel::graph::EdgeKind::Sync).size()
       << " order=" << root->view().successors(sourceRef, camel::graph::EdgeKind::Order).size()
       << " nodes=" << committed.size()
       << " disagree=" << disagreeingNodes << "\n";
    return passResultFunction(next);
}

const Function *EdgesChainCallsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    const auto calleeOf = [](const Program *in, std::string_view name) {
        for (const GCGraph *ref : in->root()->refs()) {
            const GCGraph *callee = ref != nullptr && in->holds(*ref) ? ref : nullptr;
            if (callee != nullptr && callee != in->root() && callee->name() == name) {
                return callee->id();
            }
        }
        return kInvalidGraphId;
    };
    // The type a direct call answers: what its callee's exit gives, which is the type the commit
    // checks the call's value against.
    const auto answerTypeOf = [](const Program *in, GraphId callee) -> camel::core::type::Type * {
        const GCGraph *graph = in->graph(callee);
        const GCNode *exit   = graph != nullptr ? graph->exitNode() : nullptr;
        return exit != nullptr ? exit->dataType() : camel::core::type::Type::Int32();
    };
    // The type a direct call's argument has: the first parameter the callee's entry reads, which is
    // the type the call's argument port is judged against.
    const auto argumentTypeOf = [](const Program *in, GraphId callee) -> camel::core::type::Type * {
        const GCGraph *graph = in->graph(callee);
        if (graph == nullptr || graph->normPorts().empty()) {
            return nullptr;
        }
        const GCNode *port = graph->node(graph->normPorts().front());
        return port != nullptr ? port->dataType() : nullptr;
    };
    // A call node the commit accepts passes one argument for each parameter the callee declares.
    const auto linkArgument = [](GraphTransaction &transaction,
                                 camel::core::type::Type *argumentType, gc_node_ref_t call) {
        if (argumentType == nullptr) {
            return;
        }
        auto &draft                   = transaction.edit();
        const gc_node_ref_t argument = draft.materializeStaticValue(
            camel::core::rtdata::toSlot<int64_t>(7),
            argumentType);
        const auto inputs = draft.normInputsOf(call);
        std::vector<gc_node_ref_t> arguments(inputs.begin(), inputs.end());
        arguments.push_back(argument);
        draft.setNormInputs(call, arguments);
    };
    constexpr std::string_view kLabels[] = {"free", "may_fail", "recursive"};
    // The three calls, added once and committed: what a reader that follows the callee answers
    // for a direct call, read on the frozen graph with the program its ids resolve in, on the same
    // graph's kind alone, and on the draft the graph decodes to.
    const Program *committed = program;
    {
        RuntimeGraphDraftSession session(context_, program);
        auto &transaction = session.edit(program->root());
        auto &draft       = transaction.edit();
        std::vector<gc_node_ref_t> added;
        for (const std::string_view label : kLabels) {
            const GraphId callee = calleeOf(program, label);
            if (callee == kInvalidGraphId) {
                added.push_back(kInvalidNodeRef);
                continue;
            }
            const gc_node_ref_t call = draft.addFuncNode(callee, answerTypeOf(program, callee));
            linkArgument(transaction, argumentTypeOf(program, callee), call);
            added.push_back(call);
        }
        try {
            // The runtime ref of every draft node, read before the commit, which encodes the
            // drafts as they are now.
            const std::vector<gc_node_ref_t> refs = session.committedNodeRefs(program->root());
            const Program *next                  = session.commit();
            committed                            = next;
            for (size_t at = 0; at < added.size(); ++at) {
                if (added[at] == kInvalidNodeRef) {
                    os << "CHAIN " << kLabels[at] << " no_callee\n";
                    continue;
                }
                const gc_node_ref_t call = refs[added[at]];
                os << "CHAIN " << kLabels[at] << " frozen="
                   << (camel::runtime::graph::is_chain_statement(
                           *committed->root(), call, committed)
                           ? 1
                           : 0)
                   << " kind="
                   << (camel::runtime::graph::is_chain_statement(*committed->root(), call, nullptr)
                           ? 1
                           : 0);
                RuntimeGraphDraftSession reading(context_, committed);
                auto &readingTransaction = reading.edit(committed->root());
                auto &readingDraft       = readingTransaction.edit();
                os << " draft=" << (isChainStatement(readingDraft, call) ? 1 : 0)
                   << " order=" << (carriesOrdering(readingDraft, call) ? 1 : 0) << "\n";
            }
        } catch (const std::exception &error) {
            os << "CHAIN commit refused: " << error.what() << "\n";
        }
    }
    // A sync edge on either side of one call: the call waits for a new statement, and a new
    // statement waits for the call. Each attempt is its own session from the program the calls
    // were read on, so a refusal cannot hide the next attempt.
    for (const std::string_view label : kLabels) {
        const GraphId callee = calleeOf(committed, label);
        if (callee == kInvalidGraphId) {
            continue;
        }
        for (const bool callWaits : {true, false}) {
            const char *side = callWaits ? " waits" : " starts";
            RuntimeGraphDraftSession session(context_, committed);
            auto &transaction = session.edit(committed->root());
            auto &draft       = transaction.edit();
            const gc_node_ref_t call =
                draft.addFuncNode(callee, answerTypeOf(committed, callee));
            linkArgument(transaction, argumentTypeOf(committed, callee), call);
            const gc_node_ref_t anchor = anchorNode(transaction);
            const bool wrote = callWaits ? draft.setSyncPredecessor(call, anchor)
                                         : draft.setSyncPredecessor(anchor, call);
            os << "CALLSYNC " << label << side << " wrote=" << (wrote ? 1 : 0) << "\n";
            if (!wrote) {
                continue;
            }
            try {
                (void)session.commit();
                os << "CALLSYNC " << label << side << " accepted\n";
            } catch (const std::exception &error) {
                std::string what = error.what();
                std::replace(what.begin(), what.end(), '\n', ' ');
                os << "CALLSYNC " << label << side << " refused: " << what << "\n";
            }
        }
    }
    return passResultFunction(committed);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(edgesCycleKernel, kEdgesCycleTestPass, camel::execute::makePass<EdgesCycleTestPass>());
CAMEL_PASS_KERNEL(edgesTypeKernel, kEdgesTypeTestPass, camel::execute::makePass<EdgesTypeTestPass>());
CAMEL_PASS_KERNEL(edgesOkKernel, kEdgesOkTestPass, camel::execute::makePass<EdgesOkTestPass>());
CAMEL_PASS_KERNEL(commitIndependentKernel, kCommitIndependentTestPass, camel::execute::makePass<CommitIndependentTestPass>());
CAMEL_PASS_KERNEL(edgesOrderOkKernel, kEdgesOrderOkTestPass, camel::execute::makePass<EdgesOrderOkTestPass>());
CAMEL_PASS_KERNEL(edgesOrderPureKernel, kEdgesOrderPureTestPass, camel::execute::makePass<EdgesOrderPureTestPass>());
CAMEL_PASS_KERNEL(edgesOrderScheduleKernel, kEdgesOrderScheduleTestPass, camel::execute::makePass<EdgesOrderScheduleTestPass>());
CAMEL_PASS_KERNEL(edgesOrderSpliceKernel, kEdgesOrderSpliceTestPass, camel::execute::makePass<EdgesOrderSpliceTestPass>());
CAMEL_PASS_KERNEL(edgesOrderReplaceKernel, kEdgesOrderReplaceTestPass, camel::execute::makePass<EdgesOrderReplaceTestPass>());
CAMEL_PASS_KERNEL(edgesSyncGateKernel, kEdgesSyncGateTestPass, camel::execute::makePass<EdgesSyncGateTestPass>());
CAMEL_PASS_KERNEL(edgesSyncForkKernel, kEdgesSyncForkTestPass, camel::execute::makePass<EdgesSyncForkTestPass>());
CAMEL_PASS_KERNEL(edgesSyncForkGateKernel, kEdgesSyncForkGateTestPass, camel::execute::makePass<EdgesSyncForkGateTestPass>());
CAMEL_PASS_KERNEL(edgesSyncGateManyKernel, kEdgesSyncGateManyTestPass, camel::execute::makePass<EdgesSyncGateManyTestPass>());
CAMEL_PASS_KERNEL(edgesChainWaitDeleteKernel, kEdgesChainWaitDeleteTestPass, camel::execute::makePass<EdgesChainWaitDeleteTestPass>());
CAMEL_PASS_KERNEL(edgesSyncCycleKernel, kEdgesSyncCycleTestPass, camel::execute::makePass<EdgesSyncCycleTestPass>());
CAMEL_PASS_KERNEL(edgesEditOnlyKernel, kEdgesEditOnlyTestPass, camel::execute::makePass<EdgesEditOnlyTestPass>());
CAMEL_PASS_KERNEL(edgesCommitDifferentialKernel, kEdgesCommitDiffTestPass, camel::execute::makePass<EdgesCommitDifferentialTestPass>());
CAMEL_PASS_KERNEL(edgesDeliveryCheckKernel, kEdgesDeliveryCheckTestPass, camel::execute::makePass<EdgesDeliveryCheckTestPass>());
CAMEL_PASS_KERNEL(edgesChainCallsKernel, kEdgesChainCallsTestPass, camel::execute::makePass<EdgesChainCallsTestPass>());
CAMEL_PASS_KERNEL(edgeUsersKernel, kEdgeUsersTestPass, camel::execute::makePass<EdgeUsersTestPass>());