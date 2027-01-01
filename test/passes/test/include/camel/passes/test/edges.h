// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only check of the edge invariants a commit enforces (cycle, types along edges). */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kEdgesCycleTestPass         = "test:edges_cycle";
inline constexpr const char *kEdgesTypeTestPass          = "test:edges_type";
inline constexpr const char *kEdgesOkTestPass            = "test:edges_ok";
inline constexpr const char *kCommitIndependentTestPass   = "test:commit_independent";
inline constexpr const char *kEdgesOrderOkTestPass       = "test:edges_order_ok";
inline constexpr const char *kEdgesOrderPureTestPass     = "test:edges_order_pure";
inline constexpr const char *kEdgesOrderScheduleTestPass = "test:edges_order_schedule";
inline constexpr const char *kEdgesOrderSpliceTestPass   = "test:edges_order_splice";
inline constexpr const char *kEdgesOrderReplaceTestPass  = "test:edges_order_replace";
inline constexpr const char *kEdgesSyncGateTestPass      = "test:edges_sync_gate";
inline constexpr const char *kEdgesSyncForkTestPass      = "test:edges_sync_fork";
inline constexpr const char *kEdgesSyncForkGateTestPass  = "test:edges_sync_fork_gate";
inline constexpr const char *kEdgesSyncGateManyTestPass  = "test:edges_sync_gate_many";
inline constexpr const char *kEdgesChainWaitDeleteTestPass = "test:edges_chain_wait_delete";
inline constexpr const char *kEdgesSyncCycleTestPass     = "test:edges_sync_cycle";
inline constexpr const char *kEdgeUsersTestPass          = "test:edge_users";
inline constexpr const char *kEdgesEditOnlyTestPass      = "test:edges_edit_only";
inline constexpr const char *kEdgesCommitDiffTestPass    = "test:edges_commit_differential";
inline constexpr const char *kEdgesDeliveryCheckTestPass = "test:edges_delivery_check";
inline constexpr const char *kEdgesChainCallsTestPass    = "test:edges_chain_calls";

// Each adds nodes to the root graph, commits, and prints "EDGES accepted" or
// "EDGES refused: <the commit's message>".
class EdgesCycleTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
class EdgesTypeTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
class EdgesOkTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// Three sessions on one program, two of them writing the same graph: each commit makes a program
// of its own and none is refused. A function value's program is its own, and an edit gives a new
// one; there is no program of the context for the commits to race for. Prints what each holds.
class CommitIndependentTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The order edge (docs/design/evaluation/evaluation.cn.md 2). The first writes a valid one between
// two anchor nodes, commits, and prints what the graph the commit made holds; the second writes
// one whose user is a pure node, which the seal check refuses.
class EdgesOrderOkTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
class EdgesOrderPureTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// What the schedulers make of an order edge: it orders two nodes that both run, and it does not
// make a node run. Two anchors are made live by giving the exit a control input of each, then one
// anchor is ordered after the other; a third anchor is ordered before the exit and stays out of
// the layout. Prints what the execution plan of the graph the commit made holds.
class EdgesOrderScheduleTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The orderings that pass through a node the graph loses (docs/design/evaluation/evaluation.cn.md 7):
// removing a node keeps A -> C of A -> B -> C, and replacing one hands A -> B and B -> C to the
// replacer as A -> D and D -> C. Both passes first write an anchor chain A -> B -> C, then remove
// or replace B through the same draft calls a pass makes, and print the order edges of the graph
// the commit produced.
class EdgesOrderSpliceTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
class EdgesOrderReplaceTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The GATE of a `sync` block (docs/design/graph-model/model.cn.md 5.3): one data port reading a value
// and one **sync predecessor**, which is the chain's tail, and no control input at all. The pass
// writes that shape, commits it, and prints what the graph the commit made holds: the commit must
// accept it, and it must keep the GATE rather than dissolve it into its input.
class EdgesSyncGateTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The other half of the same rule (docs/design/graph-model/model.cn.md 5.3): a block's statements are
// one chain, so one statement follows one other at most *and* one statement follows it. An inline
// splice that cannot put a statement in its place leaves two statements following one -- a chain
// that forks, which is no chain -- and no such graph may be frozen: the seal check names the
// statement the two follow. The first pass writes that fork and is refused; the second writes the
// case 5.3 allows -- one chain end handing its value on, which is a GATE per block that ends on it
// -- and is accepted, so the check is known to tell the two apart.
class EdgesSyncForkTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
class EdgesSyncForkGateTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
// A GATE that ends its chain waits for several nodes; a statement of the chain follows one.
class EdgesSyncGateManyTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// A chain link can also be a wait: a statement that reads what the statement before it wrote has
// one sync edge that is both its place in the chain and its wait on that write. The pass builds
// such a pair, erases the predecessor, and prints the chain place and the waits before and after:
// the follower takes the erased statement's place in the chain and its wait is recomputed on the
// statement the erased one followed. The edge is judged from the recorded place, not by guessing
// the chain from the shape of the sync edges.
class EdgesChainWaitDeleteTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// A cycle on sync edges: two statements that each follow the other. The draft's check and the
// freeze's walk are one function over one list of edge kinds (camel/runtime/cycle.h), and a sync
// edge is a real ordering, so this shape is a cycle both of them must name -- the pass prints what
// the draft's side reports and then what the commit does with it. A freeze that walked four kinds
// again would accept this graph, which is what this case is for.
class EdgesSyncCycleTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// An edit whose only difference is one sync edge, and a session that changes nothing. What the
// commit delivers is the draft's own answer to whether it still is the graph it was decoded from,
// never a comparison of the encoded copy with the old graph: the order and sync edges are the
// graph's own arrays beside the node columns, so a comparison that reads the columns, the ports and
// the regions but not those two arrays answered "the same graph" for an edit that wrote an edge,
// and the commit released the copy it had encoded and handed back the graph the edit never
// reached. The pass writes the edge between two statements the graph already has (no node is added,
// removed or changed), prints whether the edge is in the graph the commit made and whether the
// graph object is the one it was (`reused=1` is the copy thrown away), and then commits a session
// that changed nothing, which must keep the old version.
class EdgesEditOnlyTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The same edit twice, once alone and once beside a write nothing reads: two commits of one
// program, and the graphs they make must hold the same edges. A commit whose answer depends on a
// write somewhere else in the transaction is a commit that is not reproducible, and the shape this
// case was written for is the one where the unrelated write was what made the commit notice the
// edit at all. Prints the four edge lists of the graph each run made (`DIFF a ...`, `DIFF b ...`)
// and whether the two are the same; the unrelated write adds a node and no edge, so the lists are
// what must agree.
class EdgesCommitDifferentialTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The commit's delivery check (camel/runtime/graph_build.h, `verifyDraftDelivery`): the graph a
// commit made, read back against the draft it encoded, edge by edge. The first half commits with
// the check on and prints that the commit was accepted; the second hands the check a draft that
// holds one sync edge the graph does not -- the state an encoding that lost an edge leaves -- and
// prints the refusal, which names the graph, the edge and the node. It runs in a Release build
// because a test asked for it, which is the point: the check reports a value, it is not an ASSERT
// that a shipped build compiles out.
class EdgesDeliveryCheckTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// A direct call is a statement of its block by what its callee holds (node_kind.h,
// `CarriesOrder::Callee`): a callee that declares no effect and holds no chain statement in its
// body is a value a pass may arrange freely, and a call of it carries no order, while a callee
// that may fail or calls itself reads like a statement. The pass adds three direct calls to the
// root graph -- of a free function, of one that may fault (a division) and of one that calls
// itself -- and reads each on the frozen graph with the program its ids resolve in, on the same
// graph's kind alone, and on the draft it decodes. It then gives each call a sync edge on either
// side in its own session and prints whether the commit takes it: a free call may start a chain
// and may not end one, and the other two read as statements on both sides. A reader that stopped
// following the callee, or a seal that kept a call a chain statement by its kind, is red here.
class EdgesChainCallsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

// The users of a node, read on both sides of the freeze. A draft keeps one list per edge kind as a
// pass writes the edge; a frozen graph keeps one table built from its input runs, whose sync
// and order groups hold the two edge kinds that are not ports. A pass asking what
// reads, waits on or is ordered by a node (camel/runtime/effect_liveness.h; `isUnanchoredPure`
// reads all six kinds) must get the same answer from either side, so this pass builds one node
// read in all five kinds, commits, and prints the five sets of that node and how many nodes of the
// graph the two sides disagree about. The sets are compared in the runtime refs the commit gives
// the draft's nodes: a draft's ids stop meaning anything once it is encoded.
class EdgeUsersTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
