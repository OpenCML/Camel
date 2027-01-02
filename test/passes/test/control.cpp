// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Draft-only topology tests: no synthetic operator payload is executed or encoded. */

#include <algorithm>
#include "camel/passes/test/control.h"
#include "camel/passes/test/anchor.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/func.h"
#include "../std/cxx/opt/generic/rewrite.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/opt/generic.h"
#include "camel/runtime/control.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_replace.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"

#include <cstring>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
using namespace camel::runtime;

gc_node_ref_t node(GraphTransaction &transaction, std::initializer_list<gc_node_ref_t> predecessors = {}) {
    auto &draft = transaction.edit();
    return draft.addNode(
        DraftNodeInit{
            .kind        = GCNodeKind::Oper,
            .orderInputs = std::span<const gc_node_ref_t>(predecessors.begin(), predecessors.size()),
        });
}
void check(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}
void chainAndBudget() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    const auto a = node(*owner), b = node(*owner, {a}), c = node(*owner, {b});
    const auto d = node(*owner, {a, c});
    check(!hasWaitPath(*owner, a, c, 0), "zero-budget query must be conservative");
    check(hasWaitPath(*owner, a, c), "a path of two order edges was not found");
    const std::vector<gc_node_ref_t> before{a, b, c};
    const auto frontier = waitFrontier(*owner, before);
    check(frontier.size() == 1 && frontier.front() == c, "rewrite frontier retained ancestors");
    check(!appendWait(*owner, a, d), "rewrite reinserted an implied edge");
    check(draft.view().predecessors(d, camel::graph::EdgeKind::Order).size() == 2, "an implied wait changed the order run");
}
void mandatoryDataPaths() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    const auto a = node(*owner), b = node(*owner);
    draft.setNormInputs(b, std::span<const gc_node_ref_t>(&a, 1));
    const auto e = node(*owner);
    draft.setNormInputs(e, std::span<const gc_node_ref_t>(&a, 1));
    check(!appendWait(*owner, a, e), "rewrite added a wait a direct data input already gives");
    const auto call = draft.addNode(
        DraftNodeInit{
            .kind       = GCNodeKind::Func,
            .normInputs = std::span<const gc_node_ref_t>(&a, 1),
        });
    check(
        appendWait(*owner, a, call),
        "argument ordering needed by an imminent inline was skipped");
    // The wait is written as the call's place on the chain when it has none and the statement it
    // waits for is free to be followed, and as an order edge otherwise.
    check(
        (draft.view().predecessors(call, camel::graph::EdgeKind::Order).size() == 1 && draft.view().predecessors(call, camel::graph::EdgeKind::Order).front() == a) ||
            (draft.view().predecessors(call, camel::graph::EdgeKind::Sync).size() == 1 && draft.view().predecessors(call, camel::graph::EdgeKind::Sync).front() == a),
        "a wait on a call was written as neither an order edge nor a chain place");
}
void waitsOnAGate() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    const auto a     = camel::passes::test::anchorNode(*owner);
    const auto value = node(*owner);
    const auto gate  = draft.addNode(
        DraftNodeInit{
            .kind       = GCNodeKind::Gate,
            .normInputs = std::span<const gc_node_ref_t>(&value, 1),
        });
    check(appendWait(*owner, a, gate), "a gate did not take a wait");
    // A gate waits through the sync edge: that is what keeps what it waits for used.
    check(
        draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).size() == 1 && draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).front() == a &&
            draft.view().predecessors(gate, camel::graph::EdgeKind::Order).empty(),
        "the wait of a gate is not a sync edge");
    const auto b = camel::passes::test::anchorNode(*owner);
    check(appendWait(*owner, b, gate), "a gate that ends its chain took one wait only");
    check(draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).size() == 2, "a gate that ends its chain waits for several nodes");
}
void branchBoundaries() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    GCPickBody body{.armCount = 1};
    std::vector<std::byte> bytes(sizeof(body));
    std::memcpy(bytes.data(), &body, sizeof(body));
    const auto branch = draft.addNode(
        DraftNodeInit{
            .kind    = GCNodeKind::Pick,
            .payload = bytes,
        });
    const auto inArm = node(*owner);
    // What waits on a PICK is in one of its arms: the arm is a region of the branch, and that
    // membership is the place, so there is no edge to write.
    check(!appendWait(*owner, branch, inArm), "a wait on a PICK was written as an edge");
    check(
        draft.view().predecessors(inArm, camel::graph::EdgeKind::Order).empty() && draft.view().predecessors(inArm, camel::graph::EdgeKind::Sync).empty(),
        "a node of an arm was ordered after its own branch");
}
/// A node with many readers: the readers are added and erased in an order unlike the order they
/// were added in, as dead code is after inlining. Each step costs the reader, not the readers
/// so far; the plan's time limit is what fails a quadratic implementation.
void manyReaders() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    const auto producer = node(*owner);
    constexpr size_t kReaders = 200000;
    std::vector<gc_node_ref_t> readers;
    readers.reserve(kReaders);
    for (size_t i = 0; i < kReaders; ++i) {
        const auto reader = node(*owner);
        draft.appendInput(DraftEdgeKind::Data, reader, producer);
        // Reading it twice does not make it two readers.
        if (i % 3 == 0) {
            draft.appendInput(DraftEdgeKind::Data, reader, producer);
        }
        readers.push_back(reader);
    }
    check(draft.normUsersOf(producer).size() == kReaders, "a reader was lost or counted twice");
    uint64_t state = 0x9E3779B97F4A7C15ull;
    for (size_t i = readers.size(); i > 1; --i) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        std::swap(readers[i - 1], readers[(state >> 33) % i]);
    }
    for (size_t i = 0; i < readers.size(); ++i) {
        if (i % 2 == 0) {
            draft.eraseNode(readers[i]);
        } else {
            while (draft.unlinkInput(DraftEdgeKind::Data, readers[i], producer)) {
            }
        }
        if (i % 50000 == 0) {
            check(
                draft.normUsersOf(producer).size() == kReaders - i - 1,
                "the readers do not add up");
        }
    }
    check(draft.normUsersOf(producer).empty(), "a reader was left behind");
}
/// The queries that ask what orders a node read the chain of a `sync` block. Its wait is the sync
/// edge the block wrote (docs/design/evaluation/evaluation.cn.md 2), so a gate whose only wait is
/// that edge still carries the program's order, and a walk that follows a node's orderings follows
/// the chain through a node that carries none. Both are what the generic rewrite pass asks before
/// it replaces a node (src/stdlib/std/cxx/opt/generic/rewrite.cpp, `carriesOrdering` and `orderedSources`).
void syncChainOrdering() {
    // A gate whose only wait is the chain's tail: one data port and one sync predecessor (5.3).
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto tail  = node(*owner);
        const auto value = node(*owner);
        const auto gate  = draft.addGateNode(camel::core::type::Type::Float32());
        draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
        check(draft.setSyncPredecessor(gate, tail), "a gate did not take the chain's tail");
        const auto reader = node(*owner);
        draft.setNormInputs(reader, std::span<const gc_node_ref_t>(&gate, 1));
        const auto sources = camel::runtime::orderedSources(*owner, reader);
        check(
            sources.size() == 1 && sources.front() == gate,
            "a gate that waits only on the sync chain does not carry the order");
    }
    // A node that carries no order of its own: the walk reaches what ordered it through the chain
    // it stands in.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto tail  = node(*owner);
        const auto value = node(*owner);
        const auto plain = draft.addOperNode(nullptr, nullptr, camel::core::kCopyOperatorUri);
        draft.setNormInputs(plain, std::span<const gc_node_ref_t>(&value, 1));
        check(draft.setSyncPredecessor(plain, tail), "a node did not take the chain's tail");
        const auto reader = node(*owner);
        draft.setNormInputs(reader, std::span<const gc_node_ref_t>(&plain, 1));
        const auto sources = camel::runtime::orderedSources(*owner, reader);
        check(
            std::ranges::find(sources, tail) != sources.end(),
            "the walk did not follow the sync chain");
    }
    // The order reduction reads the chain too: two order edges meet in one node and the chain
    // already orders one of the two ends before the other, so the edge that spells it says nothing
    // (docs/design/evaluation/evaluation.cn.md 7). Reading order edges alone, the pass finds nothing.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto head = node(*owner);
        const auto next = node(*owner);
        check(draft.setSyncPredecessor(next, head), "a node did not take a sync predecessor");
        const auto user             = node(*owner);
        const gc_node_ref_t ordered[] = {head, next};
        draft.setOrderInputs(user, ordered);
        check(reduceOrderDependencies(*owner) == 1, "the pass did not read the sync chain");
        check(
            draft.view().predecessors(user, camel::graph::EdgeKind::Order).size() == 1 && draft.view().predecessors(user, camel::graph::EdgeKind::Order).front() == next,
            "the pass dropped the order the chain does not give");
    }
    // The block above is what keeps the reduction from falling back to order edges alone, and the
    // way back is one line: move `walk(draft.syncUsersOf(from))` in src/kernel/runtime/control.cpp back
    // inside `if (readsEveryKind)` and this check fails with "the pass did not read the sync chain",
    // which turns `control.topology` and `control.test_pass_runs_when_named`
    // (test/plans/feat/opt/control.plan.toml) red -- 4 cases, 2 fail; restore the line and the plan
    // is 4 green. A check nobody has seen fail is a check nobody knows is load-bearing.
}
/// The two readings of one order reduction. A document is compared by the order a program holds,
/// so an ordering edge whose two ends a data path already orders says nothing and is dropped
/// (`reduceDocumentOrdering`, the canonical export). A graph a pass edits keeps it: the data path
/// there is a path the pass may still rewrite, so the edge is the conservative answer
/// (`reduceOrderDependencies`, `std::cxx::order`). Both readings are one walk with one criterion;
/// what differs is which edges order and which are candidates.
void documentOrdering() {
    // An `order` edge a data path covers: the document drops it, the pass keeps it.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto read = node(*owner), step = node(*owner);
        draft.setNormInputs(step, std::span<const gc_node_ref_t>(&read, 1));
        const auto write = node(*owner);
        draft.setNormInputs(write, std::span<const gc_node_ref_t>(&step, 1));
        draft.setOrderInputs(write, std::span<const gc_node_ref_t>(&read, 1));
        check(reduceOrderDependencies(*owner) == 0, "the pass dropped a single order edge");
        check(reduceDocumentOrdering(*owner) == 1, "a data path did not cover an order edge");
        check(draft.view().predecessors(write, camel::graph::EdgeKind::Order).empty(), "the covered order edge was kept");
    }
    // A recorded chain link is graph content: a data path that covers it does not make the link
    // redundant, so neither reading drops it.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto first = node(*owner), step = node(*owner);
        draft.setNormInputs(step, std::span<const gc_node_ref_t>(&first, 1));
        const auto next = node(*owner);
        draft.setNormInputs(next, std::span<const gc_node_ref_t>(&step, 1));
        check(draft.setSyncPredecessor(next, first), "a node did not take a sync predecessor");
        check(reduceOrderDependencies(*owner) == 0, "the pass touched a chain link");
        check(reduceDocumentOrdering(*owner) == 0, "a data path dropped a recorded chain link");
        check(
            draft.view().predecessors(next, camel::graph::EdgeKind::Sync).size() == 1,
            "the recorded chain link was dropped");
    }
    // A sync edge no node records is a wait; a data path that covers it orders the two ends, so the
    // document drops it and the pass never considers a sync edge.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto first = node(*owner), step = node(*owner);
        draft.setNormInputs(step, std::span<const gc_node_ref_t>(&first, 1));
        const auto next = node(*owner);
        draft.setNormInputs(next, std::span<const gc_node_ref_t>(&step, 1));
        draft.setSyncInputs(next, std::span<const gc_node_ref_t>(&first, 1));
        check(reduceOrderDependencies(*owner) == 0, "the pass touched a wait");
        check(reduceDocumentOrdering(*owner) == 1, "a data path did not cover a wait");
        check(draft.view().predecessors(next, camel::graph::EdgeKind::Sync).empty(), "the covered wait was kept");
    }
    // What nothing implies stays: a direct pair is one ordering, and the reduction needs a path of
    // at least two edges to drop one.
    {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto first = node(*owner), second = node(*owner, {first});
        check(reduceDocumentOrdering(*owner) == 0, "a direct pair was reduced away");
        check(draft.view().predecessors(second, camel::graph::EdgeKind::Order).size() == 1, "a direct pair lost its edge");
    }
}

/// An order edge whose only longer route runs through a released node. The reduction walks the
/// draft's successor lists, so a released node could still be a step in the route that proves the
/// direct edge redundant. The two readings stand side by side: a live path drops the direct edge,
/// and the same path with its middle node released leaves the edge where it is.
void deadNodeOrderEdge() {
    const auto edgeStands = [](bool releaseMiddle) {
        auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
        auto &draft = owner->edit();
        const auto first = node(*owner);
        const auto middle = node(*owner, {first});
        const auto last = node(*owner, {first, middle});
        if (releaseMiddle) {
            draft.eraseNode(middle);
        }
        reduceOrderDependencies(*owner);
        const std::vector<gc_node_ref_t> order =
            draft.view().predecessors(last, camel::graph::EdgeKind::Order);
        return std::find(order.begin(), order.end(), first) != order.end();
    };
    // A live path of two edges implies the direct edge, and dropping that edge is what the
    // reduction is for: this reading is the control for the one after it.
    check(!edgeStands(false), "a live path of two edges did not imply the direct edge");
    check(
        edgeStands(true),
        "an order edge was dropped when its only longer path ran through a released node");
}
/// The shape a dead gate leaves behind (1507): the statement written after the chain's tail (15)
/// is ordered after the statement that follows the gate (37). Removing the gate may not put 37
/// after 15 -- that would make the chain 15 -> 37 beside the order edge 37 -> 15 and close an
/// input cycle. It belongs between the tail and 15. DCE hands the gate's place over and drops it;
/// the old guard in the DCE pass kept the gate instead of choosing that place, and the placement
/// itself is what this checks.
void dceHandsPlaceBeforeChainFollower(const camel::core::context::context_ptr_t &context) {
    auto owner = camel::runtime::GraphTransaction::open(context->graphIds().allocate());
    auto &draft = owner->edit();
    const auto tail = draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
    const auto after = draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
    const auto follower =
        draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
    const auto gate = draft.addGateNode(camel::core::type::Type::Void());
    draft.setSyncPredecessor(gate, tail);
    draft.setSyncPredecessor(after, tail);
    draft.appendOrderDependency(after, follower);
    draft.setSyncPredecessor(follower, gate);
    draft.setExitNode(after);
    GCGraph *graph = draft.encode("test$dce_handover", "test$dce_handover");

    GCGraph *graphs[1] = {graph};
    const Program *program = makeProgram(*context, nullptr, std::span<GCGraph *const>(graphs, 1));
    // A graph the program holds reads its names in a table the program attaches; the dead-code pass
    // hands its result through `passResultFunction`, which reads that table of every graph.
    EnvTableSetBuilder tables;
    tables.addModule("test$graph");
    EnvEntryKey entry;
    entry.module        = "test$graph";
    entry.qualifiedName = graph->name();
    entry.signature     = "i64";
    entry.overload      = "0";
    tables.addEntry(entry, graph);
    EnvTableSet *set = tables.build();
    if (set == nullptr || set->all().empty()) {
        throw std::runtime_error("the handover graph's table could not be made");
    }
    ProgramEnvTables(*const_cast<Program *>(program)).setEnvTables(set, set->all().front());
    DeadCodePass dce(context, false);
    std::ostringstream sink;
    const Function *result = dce.apply(program, sink);
    if (result == nullptr) {
        throw std::runtime_error("DCE left no program for the handover graph: " + sink.str());
    }
    const camel::graph::GraphView &view = result->graph()->view();
    check(!view.contains(gate), "DCE kept a dead gate the chain has a place for");
    const auto hasPred = [&](gc_node_ref_t node, camel::graph::EdgeKind kind, gc_node_ref_t pred) {
        const std::vector<gc_node_ref_t> preds = view.predecessors(node, kind);
        return std::find(preds.begin(), preds.end(), pred) != preds.end();
    };
    check(hasPred(follower, camel::graph::EdgeKind::Sync, tail), "the gate's follower lost the tail it stood after");
    check(hasPred(after, camel::graph::EdgeKind::Sync, follower),
          "the chain did not hand the gate's place to the follower before the statement that waits for it");
    check(!hasPred(after, camel::graph::EdgeKind::Sync, tail),
          "the statement written after the tail still follows the tail over the follower");
    check(hasPred(after, camel::graph::EdgeKind::Order, follower),
          "the order that put the follower before the statement was dropped");
}
/// The same place handed over by a removal that does not go through DCE. `std::cxx::fold` removes
/// the nodes of a pruned branch through `pruneBranch`, which hands the branch's place to the arm's
/// chain tail (`handChainPlaceTo(join, armTail)`), and erases the branch through `eraseNode`.
/// That tail is the arm's last statement by construction and has no chain follower of its own;
/// `eraseNode` does not call `handEffectChainOver` (only the inline engine does), so the actual
/// fold path cannot build a tail that already has a follower. The selection it reaches is this
/// function with the same arguments, so the graph is built directly here: the tail 12 already has
/// the follower 15, the removed node's follower 37 is ordered before 15, and 37 has to be put
/// between 12 and 15 rather than appended after 15. The erase is the one a fold removal performs.
void foldHandsPlaceBeforeChainFollower() {
    auto owner = camel::runtime::GraphTransaction::open(static_cast<camel::runtime::GraphId>(1));
    auto &draft = owner->edit();
    const auto tail     = node(*owner);
    const auto fifteen  = node(*owner);
    const auto thirtySeven = node(*owner);
    const auto gone     = node(*owner);
    draft.setSyncPredecessor(fifteen, tail);
    draft.appendOrderDependency(fifteen, thirtySeven);
    draft.setSyncPredecessor(thirtySeven, gone);
    check(draft.handChainPlaceTo(gone, tail), "the fold handover found no place for the follower");
    draft.eraseNode(gone);
    check(draft.isChainFollowerOf(tail, thirtySeven), "the follower did not take the place after the tail");
    check(draft.isChainFollowerOf(thirtySeven, fifteen),
          "the statement ordered after the follower did not follow it");
    check(!draft.isChainFollowerOf(tail, fifteen),
          "the statement written after the tail still follows the tail over the follower");
}
} // namespace

const Function *ControlTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    chainAndBudget();
    mandatoryDataPaths();
    waitsOnAGate();
    branchBoundaries();
    manyReaders();
    syncChainOrdering();
    documentOrdering();
    deadNodeOrderEdge();
    dceHandsPlaceBeforeChainFollower(context_);
    foldHandsPlaceBeforeChainFollower();
    os << "CONTROL topology, budgets, branches, gate waits: PASS\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(controlKernel, kControlTestPass, camel::execute::makePass<ControlTestPass>());