// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Native runtime GCGraph layout.
 *
 * Compile-time GIR remains a one-shot build artifact. Before execution starts,
 * the reachable compile graph closure is materialized into immutable runtime
 * graph objects. Runtime execution then consumes GCGraph directly.
 *
 * The frozen layout (docs/design/graph-model, section 4.1; migration step 3):
 * 1. A node is a fixed 28-byte record (GCNode) in one array; its NodeId (gc_node_ref_t) is its
 *    index in that array, from 0 to nodeCount() - 1. A sentinel record follows the last node.
 * 2. Each edge is stored once, as an entry of the input table: a node's inputs are one run of
 *    it, its Norm inputs, then its With inputs, then its Ctrl inputs; the record keeps the
 *    three starts and the next record's start ends the run.
 * 3. What a node of a kind carries beyond the record (the callee of a FUNC, the operator of an
 *    OPER, the positions of a FILL, ...) is in the payload area, in 8-byte words, at the word
 *    offset the record names.
 * 4. Users (the reverse direction) are not stored: GCGraph::uses() builds the index the first
 *    time anything asks for it and keeps it for the graph's lifetime.
 * 6. The source position of each node is a column parallel to the records (nodeOrigin): one
 *    32-bit origin id per node, 0 when the node has none. Beside it, only in a graph where some
 *    node has any, the numeric permissions the program granted with the standard permission
 *    tags: one mask per node (nodePermissions; design principles 7.5, docs/design/op-semantics
 *    6.3), and the attributes libraries attached to the nodes: one 32-bit interned set per node
 *    (nodeAttrs; camel/core/node_attrs.h, language reference 7.6).
 * 7. A graph refers to other graphs only through its reference table (refs(), design 3.7), by
 *    GraphId; the Program a graph is read in (program.h) says which version of each it means.
 *    A FUNC node names its callee by an index into it (GCFuncRef), and the graphs the function
 *    constants of the static area point to, the graphs written inside this one and the graphs
 *    it calls directly are entries of it, each marked with the roles it has (GCGraphRefRole).
 * 5. Hot-path data stays plain; cold debug metadata lives elsewhere (GCGraphDebugRecord).
 *
 * The node kinds (`GCNodeKind`, and the id and offset types) are declared in
 * `camel/runtime/node_kind.h`, and the placement questions a pass asks of a node (`nodeMayFault`,
 * `graph::is_chain_statement`, `castMayFault`, `shapesAreFixed`) in
 * `camel/runtime/graph_placement.h`: this file holds the graph's layout, those two hold what is
 * asked of a node, and a change to a question recompiles the TUs that ask it rather than every TU
 * that holds a graph.
 */

#pragma once

#include "camel/core/loop_kind.h"
#include "camel/core/oper_id.h"
#include "camel/core/operator.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/symbol.h"
#include "camel/core/type/intern.h"
#include "camel/graph/graph.h"
#include "camel/runtime/fact_slots.h"
#include "camel/runtime/frame_layout.h"
#include "camel/runtime/graph_id.h"
#include "camel/runtime/node_kind.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::core::type {
class FunctionType;
}

namespace camel::core::context {
class Context;
}

namespace camel::facts {
class Store;
}

namespace camel::runtime {

class Program;

} // namespace camel::runtime

namespace camel::compile::gir {
class Graph;
}

namespace camel::runtime {

/// What a validator may assume of a graph and what it must check (docs/design/graph-store 3.7,
/// 5.4). The checks that every state shares (references, branch arms, the types of the slots, the
/// types along the edges, no cycle of inputs) are not listed; this is what differs:
///  - Executable: every value has one writing and the graph has no cycle of inputs. The state a
///    back end runs.
///  - Tabled: some value has several writings (an equivalence table on the graph). Not
///    executable until an extraction picks one writing per value; acyclic at the level of nodes.
enum class GraphState : uint8_t { Executable, Tabled };

enum class GCReturnKind : uint8_t {
    None,
    Self,
    LastDataInput,
    LastCtrlInput,
};

enum class GCCallKind : uint8_t {
    Indirect = 0,
};

enum class GCAccsKind : uint8_t {
    TupleIndex = 0,
    StructKey  = 1,
};

enum class GCFillKind : uint8_t {
    Tuple           = 0,
    Array           = 1,
    Struct          = 2,
    FunctionClosure = 3,
};

/// The role of a data port (docs/design/effects/edges.cn.md 1.5): the ordinary argument of the
/// callee's signature, or the context (`with`) argument. The role is a property of the port, not a
/// second edge kind: there is one data edge kind, and each of its ports carries one of these.
enum class PortRole : uint8_t {
    Normal,
    Context,
};

enum GCNodeFlag : uint8_t {
    kGCNodeFlagMacro    = 1 << 0,
    kGCNodeFlagConstant = 1 << 1,
    /// The value this node makes is a **module's top-level value** (design principles 10.1): the
    /// program's static area holds it from the module's initialization to the program's end, so
    /// that every function capturing it can read it there. The plan gives the reference back when
    /// the program ends, not at the value's last use in the root graph (`exec_plan.cpp`,
    /// `keptByProgram`); the builder sets it where a name of the root graph's top level is bound
    /// (`builder_expr.cpp`, `topLevelValues_`). It is an ownership fact and not a scheduling one:
    /// the graph neither moves the value out of the slot the binding writes nor reads it there.
    kGCNodeFlagStaticHold = 1 << 2,
};

class GCGraph;

/// `isUnreadClosure` of a draft, read the way the other graph questions are asked of a frozen
/// graph.
bool isUnreadClosure(const GCGraph &graph, gc_node_ref_t ref);

/// The live set of a frozen graph, the same walk `liveNodesOf(const GraphDraft &)` runs (one
/// kernel, two faces): the nodes backward reachable from entry, exit, output, return, the norm and
/// `with` ports and the closure nodes the graph exports, over the norm, `with`, control and sync
/// inputs, with a loop's region ports and a branch's join. A node outside it can never be run or
/// read by the program, so a value it reads is read by nobody -- which is what lets a write whose
/// only reader is such a node be called dead (design principles 3.1, 9.7). Sorted by ref.
std::vector<gc_node_ref_t> liveNodesOf(const GCGraph &graph);

/// The JOIN that closes the branch `brch` (`kInvalidNodeRef` for a node that is not a branch). It
/// is the branch's other half -- the arm that is taken hands it the value -- and a walk that reads
/// only data, control and sync edges keeps the two together because the edge between them is read
/// through the payload.
gc_node_ref_t branchJoinOf(const GCGraph &graph, gc_node_ref_t brch);

/// The aggregate questions of `camel/runtime/draft.h`, asked of a frozen graph: how many members
/// the aggregate has (0 when it is not one), and whether its last member may be dropped -- no root
/// names it, nothing but the aggregate reads that member, and every reader of the aggregate reads a
/// member below the last, so nothing has to be renumbered.
uint32_t aggregateArity(const GCGraph &graph, gc_node_ref_t ref);

/// What may be said about an aggregate, and nothing more. Two values, both refusals: a member's
/// lifetime cannot be judged here, because a member is a frame slot the payload names
/// (`GCFillBody::slots` is a span of `gc_slot_idx_t`) and not one of the aggregate's ordinary
/// inputs
/// -- an aggregate with two members has one input. Guards on a root,
/// a member with readers, a reader of the last member, or droppable would all judge "member =
/// input", which that reading disproves; they would let the next reader believe this was covered.
enum class AggregateTailVerdict : uint8_t {
    NotAnAggregate,  // not an aggregate, or too few members to have a last one
    MappingMismatch, // the member count and the input count disagree: member i is not input i
};

/// The name of a verdict, for a caller that prints what it decided (`test::deadwrite`).
const char *aggregateTailVerdictName(AggregateTailVerdict verdict);

AggregateTailVerdict aggregateTailVerdict(const GCGraph &graph, gc_node_ref_t ref);

namespace graph {
/// The exit of the statement `ref` names: a branch's JOIN, or `ref` itself for every other kind.
gc_node_ref_t chain_exit(const GCGraph &graph, gc_node_ref_t ref);
/// Whether `ref` can hand a chain to the next statement, either as a statement or as the JOIN of a
/// structural statement. A JOIN gets no independent chain place of its own.
bool is_chain_exit(const GCGraph &graph, gc_node_ref_t ref);
} // namespace graph

/// Whether a node owns a control region of this graph, and so stands on the outside for what runs
/// inside it (`docs/design/effects/edges.cn.md` 4.6): a `BRCH` or a `LOOP` that carries an arm or a
/// part of a loop. Such a node computes nothing itself and still carries an order edge.
bool nodeStandsForItsRegion(const GCGraph &graph, gc_node_ref_t ref);

/// Whether an order edge ending on this node says nothing: the node may be arranged freely and does
/// not stand for its region. The seal check refuses such an edge, and every path that carries order
/// edges across a rewrite asks this same question before it writes one, so "written" and "refused"
/// cannot drift apart -- there is never an edge the writer knew the check would reject.
bool nodeTakesNoOrder(const GCGraph &graph, gc_node_ref_t ref);

/// Which of the two representations a graph is, asked by a reader that holds `const graph::Graph *`
/// and nothing else. The two answers differ where the question is about the graph's *lifetime*: a
/// frozen graph's content never changes, a draft's changes with every edit. It is the same
/// `dynamic_cast` `setFactSlotOf` uses to answer "a draft keeps no slots" (graph.cpp), and it is
/// here rather than in a reader's own file so that the two representations are told apart at one
/// place and no reader needs either type.
bool graphIsDraft(const camel::graph::Graph &graph);

/// The identity a graph has on its version line, for a reader that holds a graph and not its owner
/// (`facts::GraphAccess::identity`, camel/facts/facts.h): `GCGraph::id` for a frozen graph and
/// `GraphDraft::id` for a draft. Every version of a graph carries the id of the graph it is a
/// version of, and a graph a rewrite creates gets a new one, so two graphs that answer the same id
/// are one graph read twice -- which is what a stored fact may be keyed on, and a graph's address
/// is not. `kInvalidGraphId` for a graph the runtime does not hold.
GraphId graphIdentity(const camel::graph::Graph &graph);

/// The revision of a graph's content (`GCGraph::revision`, `GraphDraft::revision`), for a reader
/// that holds a graph and not its owner (`facts::GraphAccess::version`): the number a stored fact
/// is stamped with, so that a fact is stale when a graph it read moved. Equal revisions of one id
/// mean equal content. It moves whenever what the graph refers to may have changed -- for a draft,
/// a node added, erased or rewritten or a payload handed out for writing; for a frozen graph, a
/// commit that encoded a version of it. 0 for a graph the runtime does not hold.
uint64_t graphRevision(const camel::graph::Graph &graph);

/// The version of one node's own content (`GCGraph::nodeContentHash`: the hash of its record, of
/// the nodes it consumes and of its payload), for `facts::GraphAccess::nodeVersion` -- the number a
/// fact of a kind that reports its reads is checked against, so that it holds while every node it
/// read is unchanged although the graph's revision moved. A draft has no such number (its revision
/// is the draft's, and every edit moves it), so a fact about a draft stays on the conservative
/// rule; 0 for a graph the runtime does not hold.
uint64_t graphNodeVersion(const camel::graph::Graph &graph, gc_node_ref_t node);

/// Properties a graph has besides its nodes (GCGraph::flags).
enum GCGraphFlag : uint8_t {
    /// Bit 0 is retired.
    /// A graph's macro-ness is the declaration's fact -- `#macro`, read by tag::declaresMacro off
    /// the exit node (GCGraph::isMacro) -- so there is no flag and no writer. The number stays
    /// unused so that every other bit keeps the value it had.
    /// Some values of the graph have several writings (an equivalence table, writings.h). Such
    /// a graph is not in the executable state: it has no execution plan and no back end or
    /// exporter takes it; extraction brings it back.
    kGraphFlagHasWritings = 1 << 2,
    /// The graph is the semantic body of an `#impl` function (design principles 10.4): an
    /// ordinary call of the function runs its kernel operator instead, and a consumer that must
    /// see inside (autodiff, fusion, export, a rule) reads this graph. `Program::implBodies`
    /// lists the graphs that carry it.
    kGraphFlagImplBody = 1 << 3,
    /// A call of the graph may be *recomputed* on the backward pass instead of kept: the same
    /// values, with nothing of the body carried across a cut that can compute it again. `remat`
    /// sets
    /// the bit (`transforms:remat`, stdlib/signatures/transforms.cml) on a copy of the function's
    /// graph, so the body a program runs is unchanged; a step that cuts a graph in two reads it
    /// (`split`, modules/transforms/split.cpp) and keeps only what cannot be recomputed -- the
    /// parameters the call is given. It says nothing about the values: a call of a marked graph is
    /// the same call, so no number moves.
    kGraphFlagRecomputeBackward = 1 << 4,
};

/// kWritingDerived: congruence closure found the equivalence, it need not be stored.
inline constexpr uint8_t kWritingDerived = 1 << 0;

/// One equivalence between two nodes of a graph (docs/design/graph-store 3.1): they are writings
/// of one value. A graph keeps the log of them (writings.h derives the classes from it).
struct WritingUnion {
    gc_node_ref_t a = kInvalidNodeRef;
    gc_node_ref_t b = kInvalidNodeRef;
    /// The numeric permissions the equivalence needs (0: it holds bit for bit).
    camel::core::sem::PermissionMask perms = 0;
    uint8_t flags                          = 0;
    /// The rule that asserted it (0: none, congruence).
    uint16_t rule                               = 0;
    bool operator==(const WritingUnion &) const = default;
};
static_assert(std::is_trivially_copyable_v<WritingUnion>);

/// No payload: the value of GCNode::payload for a node that carries nothing beyond its record.
inline constexpr gc_off_t kNoPayload = static_cast<gc_off_t>(-1);

/// How many argument positions a FUNC node's tangent record holds (GCNode::tangentArgs): one bit
/// per position, so the record covers the first `kTangentArgumentBits` arguments of a call. A rule
/// whose right side calls a function with a tangent past that position is refused where it is
/// expanded (modules/transforms/rule_expand.cpp) rather than recorded as a call of values only.
inline constexpr size_t kTangentArgumentBits = sizeof(uint16_t) * 8;

/// One order edge of a graph (docs/design/effects/edges.cn.md section 1.5): `pred` runs before
/// `user` when both run, and nothing travels along it. Order edges are not data, so they are not
/// in a node's input port list, and they are not control inputs either: liveness does not follow
/// them. They live in their own array of the graph, sorted by user, so that the preds of a node
/// are one run of it. The same-resource order between two effects and the order between two
/// writes of one `var` are what a graph stores here.
struct GCGraphOrderEdge {
    gc_node_ref_t user                              = kInvalidNodeRef;
    gc_node_ref_t pred                              = kInvalidNodeRef;
    bool operator==(const GCGraphOrderEdge &) const = default;
};
static_assert(std::is_trivially_copyable_v<GCGraphOrderEdge>);

/// One sync edge of a graph (docs/design/effects/edges.cn.md section 1): `pred` is the statement
/// written before `user` in one `sync` block, and `pred` is therefore *used*: liveness follows a
/// sync edge backwards, as it follows a data port. A sync edge is not data, so it is not in a
/// node's input port list, and it is not an order edge either (an order edge carries no "used").
/// Like an order edge it lives in its own array of the graph, sorted by user, so that the sync
/// predecessors of a node are one run of it.
struct GCGraphSyncEdge {
    gc_node_ref_t user                             = kInvalidNodeRef;
    gc_node_ref_t pred                             = kInvalidNodeRef;
    bool operator==(const GCGraphSyncEdge &) const = default;
};
static_assert(std::is_trivially_copyable_v<GCGraphSyncEdge>);

/// One node of a frozen graph: a fixed 28-byte record (docs/design/graph-model, 4.1). Its inputs
/// and its payload are found through the graph (GCGraph::normInputsOf, nodeBodyAs).
struct GCNode {
    GCNodeKind kind = GCNodeKind::Data;
    uint8_t flags   = 0;
    /// Which of a FUNC node's arguments are tangents, as one bit per argument position: bit `i` is
    /// set when the call's i-th normal input is a tangent. What a rule's expansion recorded on the
    /// call it produced (`DraftNodeHeader::tangentArgs`, `addFuncNode's last argument`). The rule
    /// is the one source of which arguments are values and which are tangents, and a rule may write
    /// a tangent wherever its right side writes one -- `mul_tangent(x, w, dx, dw)` ends with its
    /// two, `index_into(dxs, i)` begins with one -- so the record is a set of positions and not a
    /// count of trailing ones. `transpose` reads the positions off the node rather than deriving
    /// them again. 0 for every other node, and for a call that is not a rule's tangent function.
    uint16_t tangentArgs    = 0;
    gc_slot_idx_t dataIndex = 0;
    /// The type of the node's value (camel/core/type/intern.h); kNoTypeId when it has none.
    camel::core::type::TypeId typeId = camel::core::type::kNoTypeId;
    /// Index in the input table of the first Norm, With and Ctrl input. The Ctrl inputs end
    /// where the next record's Norm inputs begin.
    gc_off_t inBegin   = 0;
    gc_off_t withBegin = 0;
    gc_off_t ctrlBegin = 0;
    /// Offset of the payload in the payload area, in 8-byte words; kNoPayload when none.
    gc_off_t payload = kNoPayload;

    /// The type of the node's value, nullptr when it has none.
    camel::core::type::Type *dataType() const {
        return typeId == camel::core::type::kNoTypeId
                   ? nullptr
                   : camel::core::type::TypeTable::instance().get(typeId);
    }

    constexpr bool hasFlag(uint8_t mask) const { return (flags & mask) != 0; }
    constexpr bool isMacro() const { return hasFlag(kGCNodeFlagMacro); }
    constexpr bool isConstant() const { return hasFlag(kGCNodeFlagConstant); }
    /// Whether the value this node makes is held by the program's static area (a module's top-level
    /// value): kGCNodeFlagStaticHold.
    constexpr bool isStaticHold() const { return hasFlag(kGCNodeFlagStaticHold); }
    constexpr bool hasPayload() const { return payload != kNoPayload; }
};
static_assert(sizeof(GCNode) == 28, "A frozen node record is 28 bytes.");
static_assert(std::is_trivially_copyable_v<GCNode>);

/// The unit the payload area is addressed in. Payload bodies hold pointers (the callee of a
/// FUNC, the implementation an OPER caches), so the unit is their alignment.
using gc_payload_word_t                   = uint64_t;
inline constexpr size_t kPayloadWordBytes = sizeof(gc_payload_word_t);

/// The roles of an entry of a graph's reference table (bit flags; one graph can have several).
enum GCGraphRefRole : uint8_t {
    kGraphRefCallee = 1 << 0, // called directly by a FUNC node (a dependency)
    kGraphRefNested = 1 << 1, // written inside this graph (a lambda, a branch arm)
    kGraphRefStatic = 1 << 2, // the graph of a function constant of the static area
    kGraphRefRule   = 1 << 3, // the graph a declaration tag of the graph names (a derivative rule)
    kGraphRefLiftedFrom = 1 << 4, // the graph a lift of this one took its body from (`jvp`)
};

/// "No graph" in a GCFuncRef or a GCLoopRef: a FUNC node that names no callee yet, the condition
/// of a For loop.
inline constexpr uint32_t kNoLoopGraph = UINT32_MAX;

/// Payload of a FUNC node: the index of the callee in the graph's reference table (a draft has
/// one too, GraphDraft::payloadGraphs), kNoLoopGraph for none yet.
struct GCFuncRef {
    uint32_t ref      = kNoLoopGraph;
    uint32_t reserved = 0;
};
static_assert(std::is_trivially_copyable_v<GCFuncRef>);

/// Payload of a LOOP node in a frozen graph: its form, how many values the loop collects into
/// arrays (its collection slots; 0 for a loop the source wrote, which has none), and where its
/// elements come from (camel::core::LoopIterableForm: an array, or the pair of the interval's two
/// bounds). A loop is its body *region* -- the condition and the body are two control regions of
/// the same graph, sharing the frame of the computation around them (design principles 3.10) -- so
/// the node names no graph at all.
struct GCLoopRef {
    camel::core::LoopKind kind                 = camel::core::LoopKind::While;
    camel::core::LoopIterableForm iterableForm = camel::core::LoopIterableForm::Array;
    uint16_t reserved1                         = 0;
    uint32_t collectionCount                   = 0;
};
static_assert(std::is_trivially_copyable_v<GCLoopRef>);
static_assert(sizeof(GCLoopRef) == 8, "A LOOP payload is one word.");

/// What a LOOP node is, as values: the payload's fields.
struct GCLoopBody {
    camel::core::LoopKind kind                 = camel::core::LoopKind::While;
    camel::core::LoopIterableForm iterableForm = camel::core::LoopIterableForm::Array;
    uint16_t reserved1                         = 0;
    uint32_t collectionCount                   = 0; // the typed collection slots (LoopView)
};
static_assert(std::is_trivially_copyable_v<GCLoopBody>);

/// How the rounds of an EACH node join into its value (the each-node cut). The design names four,
/// and they are the four names of the repetition: which result the node's value is. An associative
/// reduction is not among them: `reduce` is a LOOP.
enum class EachJoin : uint8_t {
    /// Position i of the value is round i's result (`map`, `[e for x in xs]`).
    Collect = 0,
    /// The results of the rounds whose condition holds, in the rounds' order -- the `if` of a
    /// comprehension (`[e for x in xs if c]`); `filter` is the case `e = x`. A round whose
    /// condition does not hold runs no body and contributes nothing.
    Keep = 1,
    /// The value is the first round's result that the condition keeps (`find`).
    First = 2,
    /// The value is whichever round finishes first (`race`).
    Fastest = 3,
};

/// The four words of an EACH's join, as the dumps and the plans write them: "collect", "keep",
/// "first", "fastest". One spelling for every reader of the payload, so a label, a document and a
/// text dump name the same join with the same word.
inline const char *eachJoinName(EachJoin join) {
    switch (join) {
    case EachJoin::Collect:
        return "collect";
    case EachJoin::Keep:
        return "keep";
    case EachJoin::First:
        return "first";
    case EachJoin::Fastest:
        return "fastest";
    }
    return "collect";
}

/// Whether an EACH's rounds stop as soon as one of them has kept a result. `First` and `Fastest`
/// both make the node's value one round's result rather than all of them, so the rounds after the
/// first kept one have nothing to add: "the first round that keeps a result ends the EACH".
///
/// Which of several rounds that finish together is that first one is the scheduler's question and
/// is not answered here: a sequential run has one order of rounds, and that is the order this rule
/// reads. The question "does this join stop?" is answered here, once, so a plan, an executor and a
/// reader of the payload all get the same answer.
inline bool eachJoinStopsWhenFound(EachJoin join) {
    return join == EachJoin::First || join == EachJoin::Fastest;
}

/// Payload of an EACH node in a frozen graph: how its rounds join. The iteration space is the
/// node's normal inputs and the body is its body *region* (GCRegionKind::EachBody), so the node
/// names no graph and the payload is one byte of meaning in a fixed-size record. The condition,
/// when\n/// the repetition has one, is a region of the same graph (GCRegionKind::EachCond).
struct GCEachRef {
    EachJoin join = EachJoin::Collect;
    /// The form of the iteration space, one byte: 0 when the rounds are the elements of an array,
    /// 1 when the space is a range, iterated by index -- the element of a round is computed from
    /// the range's two bounds and the round's number, and no array of it is ever built (design
    /// principles 4.2, "范围直接按下标迭代，不先转成数组"). Only 0 and 1 are ever written; the plan
    /// that runs the EACH is the one that reads it (std/exec/exec_plan.cpp), exactly as it reads a
    /// LOOP's form. The byte was `reserved0`: it carries a meaning now, and a later meaning of this
    /// record does not take this byte again.
    uint8_t spaceForm = 0;
    /// 1 when the rounds are declared to have no order among them (`unordered`): the write a round
    /// makes is then no conflict with the same write in another round, because nothing says which
    /// round is "before" which. It is the payload's word, not a property of the join: a `collect`
    /// over pure rounds and a `collect` whose rounds write a shared console differ here. The low
    /// byte of what the record kept as `reserved1`; the payload stays one word.
    uint8_t unordered  = 0;
    uint8_t reserved1  = 0;
    uint32_t reserved2 = 0;
};
static_assert(std::is_trivially_copyable_v<GCEachRef>);
static_assert(sizeof(GCEachRef) == 8, "An EACH payload is one word.");

/// What an EACH node is, as values: the payload's fields.
struct GCEachBody {
    EachJoin join = EachJoin::Collect;
    /// The form of the iteration space, as GCEachRef::spaceForm states it: 0 an array, 1 a range
    /// iterated by index.
    uint8_t spaceForm = 0;
    /// Whether the rounds are declared to have no order among them, as GCEachRef::unordered says.
    uint8_t unordered = 0;
};
static_assert(std::is_trivially_copyable_v<GCEachBody>);

struct GCCallBody {
    GCCallKind callKind = GCCallKind::Indirect;
    uint8_t reserved0   = 0;
    uint16_t reserved1  = 0;
    uint32_t reserved2  = 0;
};
static_assert(std::is_trivially_copyable_v<GCCallBody>);

// Payload of an ACCS node: which member of its input it takes. Fixed size: a struct field is
// named by its symbol (camel/core/symbol.h), not by characters stored in the node.
struct GCAccsBody {
    GCAccsKind accsKind = GCAccsKind::TupleIndex;
    uint8_t reserved0   = 0;
    uint16_t reserved1  = 0;
    // TupleIndex: the element index. StructKey: the SymId of the field name.
    uint32_t value = 0;

    /// The field name of a StructKey access; empty for a TupleIndex access. The view is owned
    /// by the symbol table and never invalidated.
    std::string_view key() const {
        return accsKind == GCAccsKind::StructKey ? camel::core::symbolText(value)
                                                 : std::string_view{};
    }
};
static_assert(std::is_trivially_copyable_v<GCAccsBody>);

struct GCFillBody {
    GCFillKind fillKind = GCFillKind::Tuple;
    uint8_t reserved0   = 0;
    uint16_t reserved1  = 0;
    uint32_t slotCount  = 0;

    std::span<const gc_slot_idx_t> slots() const {
        const auto *data = reinterpret_cast<const gc_slot_idx_t *>(
            reinterpret_cast<const std::byte *>(this) + sizeof(GCFillBody));
        return {data, slotCount};
    }
};
static_assert(std::is_trivially_copyable_v<GCFillBody>);

inline std::vector<std::byte> makeFillPayload(GCFillKind kind, std::span<const size_t> slots) {
    GCFillBody body{
        .fillKind  = kind,
        .reserved0 = 0,
        .reserved1 = 0,
        .slotCount = static_cast<uint32_t>(slots.size()),
    };
    std::vector<std::byte> bytes(sizeof(GCFillBody) + sizeof(gc_slot_idx_t) * slots.size());
    std::memcpy(bytes.data(), &body, sizeof(body));
    auto *encodedSlots = reinterpret_cast<gc_slot_idx_t *>(bytes.data() + sizeof(GCFillBody));
    for (size_t i = 0; i < slots.size(); ++i) {
        encodedSlots[i] = static_cast<gc_slot_idx_t>(slots[i]);
    }
    return bytes;
}

struct GCBrchBody {
    gc_node_ref_t join = kInvalidNodeRef;
    gc_cnt_t armCount  = 0;
};
static_assert(std::is_trivially_copyable_v<GCBrchBody>);

struct GCJoinBody {
    gc_node_ref_t brch = kInvalidNodeRef;
    gc_cnt_t armCount  = 0;
};
static_assert(std::is_trivially_copyable_v<GCJoinBody>);

// Payload of an OPER node. Fixed size: the operator is named by its index in the operator
// table (camel/core/operator_table.h), which holds the URI and the declared traits once per
// operator instead of once per node.
struct GCOperBody {
    // The implementation, when a scheduler has resolved it; nullptr until then. A cache of what
    // the executor manager answers for `oper`, not part of the node's identity.
    operator_t op            = nullptr;
    camel::core::OperId oper = camel::core::kNoOper;
    /// The signature of the overload this call took, as a type of the type table, and 0 when the
    /// caller recorded none. The compiler chose the overload while it built the call, and writes
    /// the instance here -- the declaration's signature with the type variables its arguments
    /// bound. A reader asks the call it already is whether its inputs still fit (`graph_edges`
    /// does, for an OPER node whose inputs an edit re-pointed); it does not choose again, because
    /// the choice is the compiler's (design principles 6.4: one rule, one place that reads it).
    camel::core::type::TypeId signature = camel::core::type::kNoTypeId;

    /// The URI of the operator. The view is owned by the symbol table and never invalidated;
    /// resolving it takes no lock. Defined in graph.cpp, where the operator table is.
    std::string_view uri() const;
    /// The signature the call took, or nullptr when the node carries none (an operator node a
    /// rewrite wrote without a declaration, or a graph loaded before the field existed). Defined in
    /// graph.cpp, where the type table is.
    const camel::core::type::FunctionType *chosenSignature() const;
};
static_assert(std::is_trivially_copyable_v<GCOperBody>);

/// The columns of up to kNodeChunkNodes consecutive nodes, in one block of the graph space. A
/// graph version is a directory of chunks; versions share the chunks they did not change
/// (shares counts the directories that hold one). NodeId `ref` is node `ref & (kNodeChunkNodes
/// - 1)` of chunk `ref >> kNodeChunkShift`. Offsets in a chunk's records (the input runs, the
/// payload) are offsets in that chunk's own arrays; node references everywhere are NodeIds of
/// the graph.
inline constexpr uint32_t kNodeChunkShift = 8;
inline constexpr uint32_t kNodeChunkNodes = 1u << kNodeChunkShift;

/// What a region is (docs/design/graph-store 3.3). A control region is executed, or not, as a
/// whole, with the node that owns it; an annotation region only records where nodes came from.
/// Region 0 is the function body; the table of a graph that has no other region is empty.
enum class GCRegionKind : uint8_t {
    Root     = 0,
    Arm      = 1,   // an arm of a BRCH node (owner), `index` the arm
    LoopCond = 2,   // the condition of a LOOP node (owner)
    LoopBody = 3,   // the body of a LOOP node (owner)
    Inline   = 4,   // the body of a function inlined here: inlineOf, called at callSite
    Block    = 5,   // a block that carries tags or a decorator
    EachBody = 6,   // the body of an EACH node (owner): one round of it
    EachCond = 7,   // the condition of an EACH node (owner): the `if` of a comprehension
    Dead     = 255, // the place of a region a rewrite removed (ids are not reused)
};

/// Whether a region is executed, or skipped, as a whole with the node that owns it: an arm of a
/// BRCH, a LOOP's condition or body, an EACH's condition or body. An annotation region (`Inline`,
/// `Block`) only records where nodes came from and is looked through; `Dead` is the place an id
/// keeps after its region is removed. This is the one reading of "control region" on the payload
/// side -- the validator, the payload encode and the draft's region dissolving ask it, so the
/// three cannot drift apart. The view layer spells the same five kinds in `camel::facts`'
/// `isControl` (src/kernel/facts/control_regions.cpp), which reads `graph::RegionKind`.
constexpr bool isControlRegionKind(GCRegionKind kind) {
    return kind == GCRegionKind::Arm || kind == GCRegionKind::LoopCond ||
           kind == GCRegionKind::LoopBody || kind == GCRegionKind::EachBody ||
           kind == GCRegionKind::EachCond;
}

/// Whether a node takes the regions it owns with it when it leaves the graph -- a BRCH's arms, a
/// LOOP's condition and body, an EACH's condition and body. `GraphDraft::eraseNode` dissolves them
/// through this, so a draft never keeps a control region whose owner is gone; the node kinds here
/// and the region kinds in `isControlRegionKind` are the two halves of the same rule.
constexpr bool ownsControlRegions(GCNodeKind kind) {
    return kind == GCNodeKind::Brch || kind == GCNodeKind::Loop || kind == GCNodeKind::Each;
}

struct GCRegion {
    GCRegionKind kind      = GCRegionKind::Root;
    uint8_t reserved0      = 0;
    uint16_t reserved1     = 0;
    uint32_t parent        = 0;               // the region it is in; 0 for the body
    gc_node_ref_t owner    = kInvalidNodeRef; // control regions: the BRCH, LOOP or EACH node
    uint32_t index         = 0;               // Arm: which arm
    gc_node_ref_t result   = kInvalidNodeRef; // the node whose value the region yields, if any
    uint32_t portBegin     = 0; // its form ports: regionPorts[portBegin ..< +portCount]
    uint32_t portCount     = 0;
    uint32_t origin        = 0;               // source origin (0: none)
    uint32_t attrs         = 0;               // the tag set of the region (camel/core/node_attrs.h)
    GraphId inlineOf       = kInvalidGraphId; // Inline: the function whose body this is
    gc_node_ref_t callSite = kInvalidNodeRef; // Inline: the call it replaced; Arm: the call of the
                                              // graph that is the arm, until it is inlined
    // The bytes between `callSite` and the pointer after it, named so that no byte of a region
    // is padding: a region is compared and hashed as the bytes it is (the content hash of a graph,
    // `RewriteMemo`), and four bytes the compiler left unwritten made equal regions differ.
    uint32_t reserved2 = 0;
    // The names and types of the form ports, in order, as the arguments of a function type (the
    // loop parts; null where the ports are unnamed).
    const ::camel::core::type::FunctionType *params = nullptr;
};
static_assert(std::is_trivially_copyable_v<GCRegion>);
static_assert(
    sizeof(GCRegion) == 56, "A frozen region record has no padding: it is hashed as bytes.");

struct GCNodeChunk {
    std::atomic<uint32_t> shares{1};
    uint32_t nodeCount        = 0;
    uint32_t edgeCount        = 0;
    uint32_t payloadWordCount = 0;
    uint32_t *origins         = nullptr; // nodeCount source origins (0: none)
    uint32_t *regions         = nullptr; // nodeCount regions of the nodes; null when all are 0
    camel::core::sem::PermissionMask *permissions = nullptr; // nodeCount numeric permissions
    uint32_t *attrs            = nullptr; // nodeCount attribute sets; null when all are 0
    gc_node_ref_t *edges       = nullptr; // edgeCount entries: the input runs of the nodes in order
    gc_payload_word_t *payload = nullptr; // payloadWordCount words

    /// The node records, which follow the header: nodeCount of them.
    GCNode *nodes() { return reinterpret_cast<GCNode *>(this + 1); }
    const GCNode *nodes() const { return reinterpret_cast<const GCNode *>(this + 1); }
};
static_assert(sizeof(GCNodeChunk) % alignof(GCNode) == 0);

struct GCGraphNativePayload {
    // The graph's own arrays are in its block, in the graph space (see GCGraphBuildAccess); the
    // chunks are blocks of their own, released with the last graph version that holds them.
    GCNodeChunk **chunks       = nullptr; // chunkCount chunks
    gc_cnt_t chunkCount        = 0;
    bool hasPermissions        = false;   // some node has numeric permissions
    bool hasAttrs              = false;   // some node has attributes
    bool hasRegions            = false;   // some node is in a region other than the body
    GCRegion *regionTable      = nullptr; // regionCount regions; region 0 is the body
    gc_cnt_t regionCount       = 0;       // 0 when the graph has no region but the body
    gc_node_ref_t *regionPorts = nullptr;
    gc_cnt_t regionPortCount   = 0;
    WritingUnion *writings     = nullptr; // writingCount equivalences; none: executable state
    gc_cnt_t writingCount      = 0;
    gc_node_ref_t *normPorts   = nullptr;
    gc_node_ref_t *withPorts   = nullptr;
    gc_node_ref_t *closure     = nullptr;
    // The order edges of the graph, sorted by (user, pred); null when the graph has none. Not in
    // the nodes' input runs: an order edge is not a port (GCGraph::orderPredsOf).
    GCGraphOrderEdge *orderEdges = nullptr;
    gc_cnt_t orderEdgeCount      = 0;
    // The sync edges of the graph, sorted by (user, pred); null when the graph has none. Not in
    // the nodes' input runs either (GCGraph::syncPredsOf).
    GCGraphSyncEdge *syncEdges = nullptr;
    gc_cnt_t syncEdgeCount     = 0;
    gc_cnt_t nodeCount         = 0;
    gc_cnt_t edgeCount         = 0;
    gc_cnt_t payloadWordCount  = 0;
    gc_cnt_t normPortCount     = 0;
    gc_cnt_t withPortCount     = 0;
    gc_cnt_t closureCount      = 0;
    gc_node_ref_t entryNode    = kInvalidNodeRef;
    gc_node_ref_t exitNode     = kInvalidNodeRef;
    gc_node_ref_t outputNode   = kInvalidNodeRef;
    gc_node_ref_t returnNode   = kInvalidNodeRef;
    GCReturnKind returnKind    = GCReturnKind::None;

    constexpr bool empty() const { return chunks == nullptr; }
};

/// The users of every node of one graph, by edge group, in node order (the reverse of the
/// input table). Built on demand by GCGraph::uses().
class GCUseIndex {
  public:
    explicit GCUseIndex(const class GCGraph &graph);

    std::span<const gc_node_ref_t> norm(gc_node_ref_t ref) const { return group(ref, 0); }
    std::span<const gc_node_ref_t> with(gc_node_ref_t ref) const { return group(ref, 1); }
    std::span<const gc_node_ref_t> ctrl(gc_node_ref_t ref) const { return group(ref, 2); }
    /// The users a sync edge names: the statements written after `ref` in its `sync` block
    /// (docs/design/effects/edges.cn.md 1.5). Kept beside the input runs' groups because a sync
    /// edge is not a port.
    std::span<const gc_node_ref_t> sync(gc_node_ref_t ref) const { return group(ref, 3); }
    /// The users an order edge names: the nodes `ref` must run before when both run, along an edge
    /// that carries no "used" (GCGraphOrderEdge). Also a side array, so also beside the port
    /// groups.
    std::span<const gc_node_ref_t> order(gc_node_ref_t ref) const { return group(ref, 4); }

  private:
    std::span<const gc_node_ref_t> group(gc_node_ref_t ref, size_t kind) const {
        const size_t at = static_cast<size_t>(ref) * kGroups + kind;
        return {users_.data() + begins_[at], begins_[at + 1] - begins_[at]};
    }

    static constexpr size_t kGroups = 5;
    std::vector<gc_node_ref_t> users_;
    std::vector<uint32_t> begins_; // kGroups per node, then the end
};

struct GCGraphDebugRecord;
struct GCGraphDerivation;
struct GCGraphBuildAccess;
class GCGraph;

/// What `GCGraph::staticFunctionGraphOf` answered: the graph a function constant names, or the
/// reason it named none. The reason is empty exactly when a graph was answered, so a caller cannot
/// read a graph and a reason at once.
struct GCStaticFunctionAnswer {
    GraphId graph           = kInvalidGraphId;
    std::string_view reason = {};

    bool hasGraph() const { return graph != kInvalidGraphId; }
    /// `graph=<id>`, or `none reason=<why>`.
    std::string describe() const;
};

// The frozen representation of a graph. `camel::graph::Graph` is the graph as a value (the name a
// callee and a fact anchor use, `kernel/graph/include/camel/graph/graph.h`): this class is one of
// the two representations that derive from it, so a `const Graph *` names a frozen graph without
// saying it is a `GCGraph`. The base adds no member and is not a second way to read a graph -- that
// is `GraphView` and its two adapters (`kernel/graph`); it is here so the identity has a type.
class GCGraph : public camel::core::rtdata::Object, public camel::graph::Graph {
  public:
    // These accessors expose cold compile/debug metadata only. Runtime passes
    // should derive execution semantics from the native payload instead.
    /// The graph's identity within its program, the same for every version of the graph
    /// (graph_id.h).
    GraphId id() const { return id_; }
    const std::string &mangledName() const;
    const std::string &name() const;
    /// Source origin (camel::source::origin_id_t) of node `ref`, 0 when unknown.
    uint64_t nodeOrigin(gc_node_ref_t ref) const;
    /// The source name of the value at node `ref` (`let x`, `var x`), empty when it has none
    /// (camel::core::kEmptySym). Cold debug data: it is not a column of the graph.
    std::string_view nodeName(gc_node_ref_t ref) const;
    /// The symbol of the source name of node `ref` (kEmptySym when it has none).
    camel::core::SymId nodeNameSym(gc_node_ref_t ref) const;
    /// True when some node of the graph has a source name.
    bool hasNodeNames() const;
    /// Numeric permissions (camel/core/operator_semantics.h, PermissionMask) the program granted
    /// to node `ref`, 0 when none; the graph has no permission column when no node has any.
    camel::core::sem::PermissionMask nodePermissions(gc_node_ref_t ref) const;
    /// True when some node of the graph has numeric permissions.
    bool hasNodePermissions() const { return nativePayload_.hasPermissions; }
    /// The attributes (camel/core/node_attrs.h, AttrSetId) of node `ref`, 0 when none; the
    /// graph has no attribute column when no node has any.
    uint32_t nodeAttrs(gc_node_ref_t ref) const;
    /// The number of regions; 0 for a graph with the body only. Region ids are 0 .. count - 1.
    gc_cnt_t regionCount() const { return nativePayload_.regionCount; }
    /// Region `id` (0 is the body); nullptr when the graph has no such region.
    const GCRegion *region(uint32_t id) const {
        return id < nativePayload_.regionCount ? nativePayload_.regionTable + id : nullptr;
    }
    /// The region node `ref` is in: the innermost; 0 for the body. A ref that names no node of
    /// this graph has no region, and 0 would say it is in the body -- a region the graph really
    /// has (the body's record exists even when the table holds nothing else), so the answer would
    /// be a membership the program does not have. Fail instead of naming the body.
    uint32_t nodeRegion(gc_node_ref_t ref) const {
        GUARD(
            containsNodeRef(ref),
            "Region of a node that is not in the graph: the ref is kInvalidNodeRef or past "
            "nodeCount(), and region 0 is the body, not the answer for a node that is not there.");
        const GCNodeChunk &c = chunkOf(ref);
        return c.regions ? c.regions[ref & (kNodeChunkNodes - 1)] : 0;
    }
    /// True when `ancestor` is `region` itself or a region `region` sits in, up to the body (0,
    /// which is every region's ancestor).
    bool isAncestorOf(uint32_t ancestor, uint32_t region) const {
        for (uint32_t at = region;;) {
            if (at == ancestor) {
                return true;
            }
            const GCRegion *one = this->region(at);
            if (one == nullptr || at == 0 || one->parent == at) {
                return false;
            }
            at = one->parent;
        }
    }
    /// True when the node `reader` may read the port `port` of the region `portRegion`. Two readers
    /// may: a node of a region `portRegion` contains -- the region itself and every region inside
    /// it -- and the node that owns the region (`region(portRegion)->owner`), but that one only the
    /// region's **exit** (`region.result`; a loop's condition region has one too).
    ///
    /// The owner's read is the rule's one exception and it is written on the port, not on the
    /// reader's identity or on the exit's node kind: a `LOOP`
    /// consumes its body's exit round by round, and a body written `do s` ends in the state port
    /// while one written `do s + 1` ends in an Oper -- the same thing to the loop, so a rule that
    /// told the two apart would be a special case. Any *other* port of the region is refused to the
    /// owner as well: it is a value that region produces, and it is not there when the owner looks
    /// at it.
    bool regionIsVisibleFrom(uint32_t portRegion, gc_node_ref_t port, gc_node_ref_t reader) const {
        if (isAncestorOf(portRegion, nodeRegion(reader))) {
            return true;
        }
        const GCRegion *one = region(portRegion);
        return one != nullptr && one->owner == reader && one->result == port;
    }
    /// The LoopCond or LoopBody region (`part`) of the LOOP node `ref`; 0 when it has none: a For
    /// loop has no condition, and a loop in graph form has no regions.
    uint32_t loopRegionOf(gc_node_ref_t ref, GCRegionKind part) const {
        for (uint32_t r = 1; r < nativePayload_.regionCount; ++r) {
            const GCRegion &region = nativePayload_.regionTable[r];
            if (region.kind == part && region.owner == ref) {
                return r;
            }
        }
        return 0;
    }
    /// The form ports of region `id`, in order.
    std::span<const gc_node_ref_t> regionPorts(uint32_t id) const {
        const GCRegion *r = region(id);
        return r ? std::span<const gc_node_ref_t>(
                       nativePayload_.regionPorts + r->portBegin,
                       r->portCount)
                 : std::span<const gc_node_ref_t>();
    }
    /// True when some node of the graph has attributes.
    bool hasNodeAttrs() const { return nativePayload_.hasAttrs; }
    /// The names of the values the function captures from where it was written, in the order
    /// it captured them (symbols of camel/core/symbol.h). Compile and debug metadata: what a
    /// capture is bound to at run time is the closure tuple and the with-inputs of a call.
    /// Not part of the function type (camel/core/type/composite/func.h).
    std::span<const camel::core::SymId> captureNames() const;
    camel::core::type::FunctionType *funcType() const;
    const camel::core::type::TupleType *runtimeDataType() const;
    const camel::core::type::TupleType *staticDataType() const;
    const camel::core::type::TupleType *closureType() const;
    bool hasFrameLayout() const;
    size_t frameSize() const;
    /// The frame's view of this graph, the record a frame holds instead of the graph
    /// (camel/runtime/frame_layout.h): the same two tuple types, the frame size, the static area
    /// and the graph's name, in one plain object the collector never moves. The record is made with
    /// the graph and freed with it.
    const FrameLayout *frameLayout() const { return frameLayout_; }
    bool isMacro() const;
    /// The semantic body of an `#impl` function (kGraphFlagImplBody): an ordinary call of the
    /// function is a call of its kernel operator, and this graph is what an expansion reads
    /// (design principles 10.4).
    bool isImplBody() const { return (flags_ & kGraphFlagImplBody) != 0; }
    /// A call of this graph may be recomputed on the backward pass instead of kept
    /// (kGraphFlagRecomputeBackward): `remat` set it on this graph, and `split` reads it to decide
    /// what crosses a cut. The body is the same code either way; only what a cut stores changes.
    bool recomputesOnBackward() const { return (flags_ & kGraphFlagRecomputeBackward) != 0; }
    /// The kernel the semantic body of an `#impl` function implements (design principles 10.4):
    /// the operator URI a direct call of the function is compiled to, empty for every other
    /// graph. A consumer that must see inside the function (autodiff, fusion, export, a rule)
    /// finds the body from the OPER at a call site through it, instead of the kernel's own
    /// derivative or lowering rule, which is execution and not meaning.
    const std::string &implKernelUri() const;
    /// The facts of the declaration this graph is (design principles 6.2): the interned attribute
    /// set the module keeps for it (`camel/core/node_attrs.h`), 0 for a graph that is not a
    /// declaration. A declaration fact stays on the declaration (no node carries one: `#vjp(rule)`
    /// names a graph and `attr::fateOf` records that it is not a node attribute), so this is what
    /// a pass reads it through — the function it was given, without the module that declares it.
    /// Cold metadata: it says nothing about the graph's content.
    uint32_t declarationFacts() const;
    /// The graph the declaration's tag named `tagName` (`jvp`, `vjp`, `transpose`; or the tag's
    /// qualified name) names as its rule. Empty when the declaration writes no such tag, writes it
    /// more than once, or the tag's argument names no function of the program. The one reader of
    /// "which rule does this declaration give": `graph::rule_of` and the transforms ask it.
    std::optional<GraphId> declaredRule(std::string_view tagName) const;
    /// The graph this one is written in, invalid for a root graph.
    GraphId outerGraphId() const { return outerGraphId_; }
    /// The graph's revision (graph facts, camel/runtime/facts.h): a process-wide number. A
    /// commit keeps it for a graph it did not change and gives a new one to a graph a pass edited
    /// into different content. It says nothing about the graphs this one refers to
    /// (closureRevision in reachable.h does). Equal revisions of one GraphId mean equal content.
    uint64_t revision() const { return revision_; }
    /// The function this graph is a type-only specialization of, or was derived from a
    /// specialization of (std::opt's recursion bound counts them): the first function in the
    /// chain that is not one itself. kInvalidGraphId for a graph that has no such ancestor.
    GraphId typeSpecializationRoot() const { return typeSpecializationRoot_; }
    /// GCGraphFlag bits.
    uint8_t flags() const { return flags_; }
    /// The executable state (graph store design 3.7): every value has exactly one writing.
    bool executable() const { return (flags_ & kGraphFlagHasWritings) == 0; }
    /// The equivalences between the nodes of the graph: empty in the executable state.
    std::span<const WritingUnion> writings() const {
        return {nativePayload_.writings, nativePayload_.writingCount};
    }
    bool isRoot() const;
    ::Tuple *staticArea() const { return staticArea_; }

    /// The reference table: every graph this one refers to, once each (see the file comment).
    /// Program::resolve turns it into graphs.
    std::span<const GraphId> refs() const { return {refs_, refCount_}; }
    /// The roles of entry `index` of the reference table (GCGraphRefRole bits).
    uint8_t refRoles(size_t index) const { return refRoles_[index]; }
    /// True when a function constant of the static area names a graph (kGraphRefStatic).
    bool hasStaticGraphRefs() const {
        for (gc_cnt_t i = 0; i < refCount_; ++i) {
            if (refRoles_[i] & kGraphRefStatic) {
                return true;
            }
        }
        return false;
    }
    /// The entries of the reference table with role `role`, in table order.
    std::vector<GraphId> refsWithRole(uint8_t role) const;
    /// The graphs called directly, written inside this one, referred to by a function
    /// constant, and named by a declaration tag of the graph (a derivative rule): views of the
    /// reference table by role.
    std::vector<GraphId> dependencies() const { return refsWithRole(kGraphRefCallee); }
    std::vector<GraphId> subGraphs() const { return refsWithRole(kGraphRefNested); }
    std::vector<GraphId> staticGraphRefs() const { return refsWithRole(kGraphRefStatic); }
    std::vector<GraphId> ruleGraphs() const { return refsWithRole(kGraphRefRule); }
    /// True when a declaration tag of this graph names a graph (`#vjp(rule)`, `#jvp(rule)`,
    /// `#transpose(rule)`): the fact `declaration_tags` reads in Camel, recorded as `kGraphRefRule`
    /// in the reference table (kGraphRefRule is built from those facts, graph.cpp). A pass that
    /// would move this graph's body into its caller asks this first: the rule is the derivative of
    /// *this function*, read through the function where it is called, and a body spliced into a
    /// caller leaves no call to read it through -- the caller would take the rule's answer as its
    /// own (docs/design-principles.cn.md, "内联保留来源"). Both inliners ask it, so they leave the
    /// same calls: `opt::inline` (`expandable` in stdlib/opt.cml) and `std::cxx::inline`
    /// (stdlib/std/cxx/opt/inline/engine.cpp).
    bool declaresRule() const {
        for (size_t r = 0; r < refs().size(); ++r) {
            if (refRoles(r) & kGraphRefRule) {
                return true;
            }
        }
        return false;
    }
    /// The graph this one was lifted from, and kInvalidGraphId for a graph that was not lifted.
    /// `jvp` writes it on every graph it builds from a primal, so a transform looking at a call of
    /// a lifted graph can reach the function the call meant without guessing from the name.
    GraphId liftedFrom() const {
        const auto refs = refsWithRole(kGraphRefLiftedFrom);
        return refs.empty() ? kInvalidGraphId : refs.front();
    }
    std::span<const slot_t> staticSlots() const;

    bool hasNodePayload() const;
    const GCGraphNativePayload *nodePayload() const;
    /// Number of node places: NodeIds are 0 .. nodeCount() - 1, and some of them may be Dead.
    gc_cnt_t nodeCount() const { return nativePayload_.nodeCount; }
    /// Number of nodes that are not Dead: how many node records the graph stores, which is what the
    /// encoder writes down. It is not the live set -- a node nothing can reach is still stored, and
    /// a node a sweep erased is not -- so a reader that asks whether the program can still see a
    /// value asks `camel::runtime::liveNodesOf`, never this.
    gc_cnt_t storedNodeCount() const;
    /// Number of edges (input table entries).
    gc_cnt_t edgeCount() const { return nativePayload_.edgeCount; }

    const GCNode *entryNode() const;
    gc_node_ref_t entryNodeRef() const;
    const GCNode *exitNode() const;
    gc_node_ref_t exitNodeRef() const;
    const GCNode *outputNode() const;
    gc_node_ref_t outputNodeRef() const;
    const GCNode *returnNode() const;
    gc_node_ref_t returnNodeRef() const;
    GCReturnKind returnKind() const;

    /// The record of node `ref`, nullptr when `ref` is not a node of this graph.
    const GCNode *node(gc_node_ref_t ref) const {
        return ref < nativePayload_.nodeCount ? chunkOf(ref).nodes() + (ref & (kNodeChunkNodes - 1))
                                              : nullptr;
    }
    bool containsNodeRef(gc_node_ref_t ref) const { return ref < nativePayload_.nodeCount; }
    /// The NodeId of a record of this graph, kInvalidNodeRef for any other pointer.
    gc_node_ref_t nodeRef(const GCNode *node) const;
    /// FUNC node `ref`: the callee (invalid when `ref` is not a FUNC node).
    GraphId calleeIdOf(gc_node_ref_t ref) const;
    /// The arguments of FUNC node `ref` that are tangents, one bit per argument position (bit `i`
    /// set when the i-th normal input is a tangent): the record a rule's expansion wrote when it
    /// produced the call (`GCNode::tangentArgs`), 0 when the node is not such a call.
    uint16_t callTangentArgsOf(gc_node_ref_t ref) const;
    /// Whether argument `index` of FUNC node `ref` is a tangent: bit `index` of
    /// `callTangentArgsOf(ref)`. The one entry a reader asks instead of counting a run of trailing
    /// arguments -- a rule writes a tangent where its right side writes it, and `index_into(dxs,
    /// i)` writes one first and a value last. False for a node that is not a FUNC node, and for an
    /// index past the record's `kTangentArgumentBits` positions (a call that long is refused where
    /// the rule is expanded).
    bool isTangentArgument(gc_node_ref_t ref, size_t index) const;
    /// The graph a function constant of the static area names, with the reason when it names none.
    ///
    /// `calleeIdOf` answers for a FUNC node -- a call written by name. A function value kept in a
    /// `let` or passed as an argument arrives as a DATA node holding a static function, and this is
    /// the one entry that turns such a value into a graph id. It refuses rather than guesses, and
    /// the reason says which check refused: a static slot is never read as an id. The node has to
    /// be a DATA node of function type (`not-a-data-node`, `no-static-slot`,
    /// `not-a-function-type`), its slot has to hold a function value that names a graph
    /// (`no-function-value`, `function-names-no-graph`), and that graph has to be one this graph
    /// records as a static reference (`not-a-static-reference`) -- a value whose graph is not in
    /// the reference table is a value from another program, and following it would run a graph this
    /// one does not call.
    GCStaticFunctionAnswer staticFunctionGraphOf(gc_node_ref_t ref) const;
    /// LOOP node `ref`: its form. The node must be a LOOP node.
    camel::core::LoopKind loopKindOf(gc_node_ref_t ref) const {
        return nodeBodyAs<GCLoopRef>(ref)->kind;
    }
    /// LOOP node `ref`: how many values it collects into arrays each round (0 for a loop the
    /// source wrote). The node must be a LOOP node.
    uint32_t loopCollectionCountOf(gc_node_ref_t ref) const {
        return nodeBodyAs<GCLoopRef>(ref)->collectionCount;
    }
    /// LOOP node `ref`: where its elements come from (camel::core::LoopIterableForm). The node
    /// must be a LOOP node.
    camel::core::LoopIterableForm loopIterableFormOf(gc_node_ref_t ref) const {
        return nodeBodyAs<GCLoopRef>(ref)->iterableForm;
    }
    /// EACH node `ref`: what it is -- how its rounds join. Its iteration space is its normal inputs
    /// and its body is the region of kind `GCRegionKind::EachBody` it owns.
    GCEachBody eachBodyOf(gc_node_ref_t ref) const {
        const GCEachRef *body = nodeBodyAs<GCEachRef>(ref);
        return GCEachBody{
            .join      = body->join,
            .spaceForm = body->spaceForm,
            .unordered = body->unordered};
    }
    /// The two bounds of the interval a loop iterates (LoopIterableForm::Interval), the first
    /// bound first: the pair of integers the front end built for `a..b`, whose components 0 and 1
    /// are the bounds (the FILL's Norm input is the static template of the pair). Nothing when
    /// `ref` is not such a pair. The interval's value in any other position is an `int[]`
    /// (design principles 4.2), not this pair.
    std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
    intervalBoundsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        if (n == nullptr || n->kind != GCNodeKind::Fill) {
            return std::nullopt;
        }
        const auto *fill = nodeBodyAs<GCFillBody>(ref);
        if (fill == nullptr || fill->slots().size() != 2) {
            return std::nullopt;
        }
        std::optional<gc_node_ref_t> from, to;
        size_t seen = 0;
        for (gc_node_ref_t input : withInputsOf(ref)) {
            const size_t component = fill->slots()[seen++];
            if (component == 0) {
                from = input;
            } else if (component == 1) {
                to = input;
            }
        }
        if (!from.has_value() || !to.has_value()) {
            return std::nullopt;
        }
        return std::pair{*from, *to};
    }
    /// The two integers of the interval pair `intervalBoundsOf` reads, when a pass wrote that pair
    /// as the constant holding the same two values instead of the FILL that builds it: the pair is
    /// the value, not the form, so a loop's bounds are read the same from either. The first bound
    /// first. Nothing when `ref` is not such a constant.
    std::optional<std::pair<int64_t, int64_t>> intervalPairValuesOf(gc_node_ref_t ref) const;
    gc_node_ref_t matchedJoinOutputOf(gc_node_ref_t ref) const;

    /// The payload of node `ref` as a `Body` (see the payload structs above). The node must
    /// have one: every node of the kinds FUNC, CALL, ACCS, FILL, BRCH, JOIN, OPER and LOOP does.
    template <typename Body> const Body *nodeBodyAs(gc_node_ref_t ref) const {
        static_assert(
            std::is_trivially_copyable_v<Body>,
            "GC node bodies must be trivially copyable.");
        const GCNode *n = node(ref);
        // A node without a payload names no body: `payload` is `kNoPayload`, so the offset below
        // would point at the bytes before the payload area and the read would return them as a
        // body -- a value nobody wrote. The guard below is that report in every build, and the
        // only one: a Debug-only assertion in front of it aborts with a wording of its own and
        // hides this message, which `test/plans/feat/runtime/invariants.plan.toml` pins word for
        // word (`node_body_of_a_node_without_one_is_refused`).
        GUARD(
            n != nullptr && n->hasPayload(),
            std::format(
                "node body read on a node that carries none: node {} of kind {} has no payload, so "
                "the record at that offset is not a body",
                static_cast<unsigned long long>(ref),
                static_cast<int>(n == nullptr ? -1 : static_cast<int>(n->kind))));
        return reinterpret_cast<const Body *>(chunkOf(ref).payload + n->payload);
    }
    /// The payload bytes of node `ref` (rounded up to whole words); empty when it has none.
    std::span<const std::byte> nodePayloadBytes(gc_node_ref_t ref) const;
    /**
     * The version of node `ref`, as a hash of what it is: its record (kind, flags, slot, type),
     * the nodes it consumes (Norm, then With, then Ctrl, in order) and its payload. Two versions
     * of a graph that carry the same node at the same place hash the same, whatever else of the
     * graph changed, and a node whose record moved to another chunk hashes the same as well (the
     * offsets it holds are read as counts). 0 for a ref that is not a node.
     *
     * This is what a node-level fact is stamped with (facts.h, Dependency::Node): a fact about a
     * node holds while the node does not change, though the graph's revision did. It is the
     * version a stored mark would say, without the 8 bytes per node of the whole graph space
     * (design graph-store 4.4).
     */
    uint64_t nodeContentHash(gc_node_ref_t ref) const;

    std::span<const gc_node_ref_t> normInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        return n ? inputRun(ref, n->inBegin, n->withBegin) : std::span<const gc_node_ref_t>();
    }
    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        return n ? inputRun(ref, n->withBegin, n->ctrlBegin) : std::span<const gc_node_ref_t>();
    }
    std::span<const gc_node_ref_t> ctrlInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        if (!n) {
            return {};
        }
        // The run ends where the next node's begins; the last node of a chunk ends at its end.
        const GCNodeChunk &chunk = chunkOf(ref);
        const gc_off_t end = (ref & (kNodeChunkNodes - 1)) + 1 < chunk.nodeCount ? (n + 1)->inBegin
                                                                                 : chunk.edgeCount;
        return inputRun(ref, n->ctrlBegin, end);
    }

    /// What the chain makes `ref` wait for, in either kind it is written in: the control inputs and
    /// the sync predecessors, a pair the two kinds both name counted once (control inputs first,
    /// then the sync ones not already named). A consumer asking "does this node wait for that one"
    /// reads this, so that the answer does not depend on which kind carries the wait
    /// (docs/design/effects/edges.cn.md 1, 1.5).
    std::vector<gc_node_ref_t> waitInputsOf(gc_node_ref_t ref) const {
        std::vector<gc_node_ref_t> waits(ctrlInputsOf(ref).begin(), ctrlInputsOf(ref).end());
        for (const GCGraphSyncEdge &edge : syncPredsOf(ref)) {
            if (std::find(waits.begin(), waits.end(), edge.pred) == waits.end()) {
                waits.push_back(edge.pred);
            }
        }
        return waits;
    }
    /// The nodes the chain makes wait for `ref`, in either kind, a pair counted once (control users
    /// first, then the users of a sync edge).
    std::vector<gc_node_ref_t> waitUsersOf(gc_node_ref_t ref) const {
        std::vector<gc_node_ref_t> users(uses().ctrl(ref).begin(), uses().ctrl(ref).end());
        for (gc_node_ref_t user : uses().sync(ref)) {
            if (std::find(users.begin(), users.end(), user) == users.end()) {
                users.push_back(user);
            }
        }
        return users;
    }

    /// The ports of the one data edge kind, in port order: every normal-role port, then the
    /// context-role ones (docs/design/effects/edges.cn.md 1.5). The run is one piece of the input
    /// table -- `inBegin .. withBegin` are the normal ports and `withBegin .. ctrlBegin` the
    /// context ones -- so the whole list is `inBegin .. ctrlBegin`.
    std::span<const gc_node_ref_t> dataPortsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        if (!n) {
            return {};
        }
        return inputRun(ref, n->inBegin, n->ctrlBegin);
    }
    /// The role of the port at `port` of `dataPortsOf(ref)`.
    PortRole portRoleOf(gc_node_ref_t ref, size_t port) const {
        const GCNode *n = node(ref);
        if (!n) {
            return PortRole::Normal;
        }
        const size_t normalPorts = static_cast<size_t>(n->withBegin - n->inBegin);
        return port < normalPorts ? PortRole::Normal : PortRole::Context;
    }

    /// The order predecessors of `ref`, in the order they are stored (the source order they were
    /// written in): the nodes that must run before it when both run, along an edge that carries no
    /// "used" (GCGraphOrderEdge). Empty for a node with none.
    std::span<const GCGraphOrderEdge> orderPredsOf(gc_node_ref_t ref) const {
        return sideRunOf(nativePayload_.orderEdges, nativePayload_.orderEdgeCount, ref);
    }
    /// Every order edge of the graph, sorted by (user, pred).
    std::span<const GCGraphOrderEdge> orderEdges() const {
        return {nativePayload_.orderEdges, nativePayload_.orderEdgeCount};
    }
    /// True when some node of the graph is ordered by an order edge.
    bool hasOrderEdges() const { return nativePayload_.orderEdgeCount != 0; }

    /// The sync predecessors of `ref`, in the order they are stored (the written order of the
    /// sync block): the statements before it, whose "used" reaches it. Empty for a node with none.
    std::span<const GCGraphSyncEdge> syncPredsOf(gc_node_ref_t ref) const {
        return sideRunOf(nativePayload_.syncEdges, nativePayload_.syncEdgeCount, ref);
    }
    /// Every sync edge of the graph, sorted by (user, pred).
    std::span<const GCGraphSyncEdge> syncEdges() const {
        return {nativePayload_.syncEdges, nativePayload_.syncEdgeCount};
    }
    /// True when some node of the graph is a statement of a `sync` block after the first.
    bool hasSyncEdges() const { return nativePayload_.syncEdgeCount != 0; }

    /// The users of every node, built the first time it is asked for and kept with the graph
    /// (the frozen block stores each edge once, as an input). Thread-safe.
    const GCUseIndex &uses() const;
    /// How to run this version: the order of its nodes, its branches and calls (exec_plan.h).
    /// The plan is a fact of the module that reads it (`std.execPlan`), so this asks the fact
    /// store through `execPlanOf` and keeps nothing of its own: the graph has no field for a
    /// plan, and a reader that finds no kind is told so rather than given a plan computed here.
    /// Thread-safe.
    const class ExecPlan &execPlan() const;
    std::span<const gc_node_ref_t> normOutputsOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> withOutputsOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> ctrlOutputsOf(gc_node_ref_t ref) const;

    /// The five user sets of `ref`, under the names the draft side gives them (`normUsersOf`,
    /// `withUsersOf`, `ctrlUsersOf`, `syncUsersOf`, `orderUsersOf` of camel/runtime/draft.h): the
    /// nodes that read a value of it in each kind, and the two kinds that are not ports -- the
    /// statements that follow it in a `sync` block's chain, and the nodes it is ordered before
    /// (docs/design/effects/edges.cn.md 1.5, where an edge kind is one notion on both sides of a
    /// freeze).
    ///
    /// `normOutputsOf` and its two siblings are the same three runs, so a reader of a graph asks
    /// either name and gets the same list. The last two have no sibling because neither a sync nor
    /// an order edge is a port: both are kept beside the input runs' groups (`GCUseIndex::sync`,
    /// `GCUseIndex::order`), and `waitUsersOf` is the union of the control and the sync users.
    ///
    /// They exist so that a question about what observes a node -- the liveness question of
    /// camel/runtime/effect_liveness.h reads a data user and a wait, `isUnanchoredPure` reads all
    /// six edge kinds on both sides -- is asked of a frozen graph the way it is asked of a draft,
    /// rather than every caller spelling the traversal again.
    std::span<const gc_node_ref_t> normUsersOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> withUsersOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> ctrlUsersOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> syncUsersOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> orderUsersOf(gc_node_ref_t ref) const;

    std::span<const gc_node_ref_t> normPorts() const;
    std::span<const gc_node_ref_t> withPorts() const;
    std::span<const gc_node_ref_t> closureNodes() const;
    /// The number of arms of the BRCH `brchRef` (0 for another node).
    gc_cnt_t armCountOf(gc_node_ref_t brchRef) const;

    class NodeIterator {
      public:
        NodeIterator(const GCGraph *graph, gc_node_ref_t ref) : graph_(graph), ref_(ref) {
            skipDead();
        }

        const GCNode *operator*() const { return graph_->node(ref_); }
        NodeIterator &operator++() {
            ++ref_;
            skipDead();
            return *this;
        }
        bool operator==(const NodeIterator &other) const {
            return graph_ == other.graph_ && ref_ == other.ref_;
        }
        bool operator!=(const NodeIterator &other) const { return !(*this == other); }
        gc_node_ref_t ref() const { return ref_; }

      private:
        void skipDead() {
            while (graph_ && ref_ < graph_->nodeCount() &&
                   graph_->node(ref_)->kind == GCNodeKind::Dead) {
                ++ref_;
            }
        }

        const GCGraph *graph_ = nullptr;
        gc_node_ref_t ref_    = 0;
    };

    class NodeRange {
      public:
        explicit NodeRange(const GCGraph *graph) : graph_(graph) {}
        NodeIterator begin() const { return NodeIterator(graph_, 0); }
        NodeIterator end() const { return NodeIterator(graph_, graph_ ? graph_->nodeCount() : 0); }

      private:
        const GCGraph *graph_ = nullptr;
    };

    /// Every node, in NodeId order.
    NodeRange nodes() const { return NodeRange(this); }

    bool equals(
        const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
        bool deep = false) const override;
    camel::core::rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;
    /// A collection may move a graph between generations. The frame's view of it
    /// (camel/runtime/frame_layout.h) is a plain object the collector does not move, so the graph
    /// itself is the one thing in that record that has to follow: it is written here, once per
    /// move, and no frame has to remember to refresh it. Nothing else in the record changes after
    /// the graph is made.
    void onMoved() override {
        if (frameLayout_ != nullptr) {
            frameLayout_->graph = this;
        }
    }
    ~GCGraph() override;
    /// The face this graph is read through (`camel/graph/graph.h`): the frozen adapter, made on the
    /// first call and kept here, so a reader holding a `const Graph *` can walk back to the view.
    const camel::graph::GraphView &view() const override;
    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;

  private:
    friend class GCGraphManager;
    friend class GraphDraft;
    friend struct GCGraphBuildAccess;

    /// The view `view()` answers, made on the first call and freed with the graph (`~GCGraph`).
    /// Kept as an opaque pointer and not as the adapter: the adapter names this type, so this
    /// header cannot hold one. `view()` casts it back; nothing else reads it.
    mutable const void *viewCache_ = nullptr;

    /// Gives up this graph's share of each node chunk (the graph is being freed).
    void releaseNodeChunks();

    /// The entries of a side array (order edges, sync edges) whose user is `ref`: the array is
    /// sorted by (user, pred), so they are one run of it.
    template <typename Edge>
    static std::span<const Edge> sideRunOf(const Edge *edges, gc_cnt_t count, gc_node_ref_t ref) {
        if (count == 0 || edges == nullptr) {
            return {};
        }
        const Edge *begin = edges;
        const Edge *end   = begin + count;
        const auto lower =
            std::lower_bound(begin, end, ref, [](const Edge &edge, gc_node_ref_t user) {
                return edge.user < user;
            });
        const auto upper =
            std::lower_bound(lower, end, ref, [](const Edge &edge, gc_node_ref_t user) {
                return edge.user <= user;
            });
        return {lower, static_cast<size_t>(upper - lower)};
    }

    GCGraph(
        GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
        camel::core::type::FunctionType *funcType, camel::core::type::TupleType *runtimeDataType,
        camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
        GraphId outerGraph, GraphId *refs, uint8_t *refRoles, gc_cnt_t refCount,
        const GCGraphNativePayload &payload, ::Tuple *staticArea);

    GraphId id_                                = kInvalidGraphId;
    GraphId typeSpecializationRoot_            = kInvalidGraphId; // see typeSpecializationRoot()
    uint8_t flags_                             = 0;               // see flags()
    GCGraphDebugRecord *debug_                 = nullptr;
    camel::core::type::FunctionType *funcType_ = nullptr;
    camel::core::type::TupleType *runtimeDataType_ = nullptr;
    camel::core::type::TupleType *staticDataType_  = nullptr;
    camel::core::type::TupleType *closureType_     = nullptr;
    GraphId outerGraphId_                          = kInvalidGraphId;
    uint64_t revision_                             = 0; // see revision()
    GraphId *refs_                                 = nullptr;
    uint8_t *refRoles_                             = nullptr;
    gc_cnt_t refCount_                             = 0;
    const GCNodeChunk &chunkOf(gc_node_ref_t ref) const {
        return *nativePayload_.chunks[ref >> kNodeChunkShift];
    }
    std::span<const gc_node_ref_t> inputRun(gc_node_ref_t ref, gc_off_t begin, gc_off_t end) const {
        return {chunkOf(ref).edges + begin, static_cast<size_t>(end - begin)};
    }

    GCGraphNativePayload nativePayload_{};
    ::Tuple *staticArea_ = nullptr;
    /// The frame's view of this graph, made by the constructor and freed by the destructor. It is
    /// not a value of this object: `frameLayout()` stays where it was made when a collection moves
    /// the graph, which is what lets a frame hold a pointer to it across collections.
    FrameLayout *frameLayout_ = nullptr;
    // Built by uses() on first demand, owned by the graph.
    mutable std::atomic<GCUseIndex *> uses_{nullptr};

  public:
    /// The slots: where the fact store keeps what it computed about this graph, one per kind, by
    /// the small integer registration gave the kind (`camel/facts/facts.h`, `camel/runtime/
    /// fact_slots.h`). A Graph fact's slot holds the value itself; a Node fact's slot holds a
    /// dense array indexed by node id. The store is the one owner of the values -- it writes a
    /// slot when it stores a fact and clears it before it releases the value, and `~GCGraph`
    /// (which ends the facts through `facts::forgetGraph`) is the other end. A reader that has
    /// the graph asks here: one pointer load, one bound check, one slot load, and null means "ask
    /// the store".
    ///
    /// The graph holds one pointer to its table and nothing else: a graph no fact was ever
    /// written into has no table (a null pointer), and the table is made on the first write with a
    /// slot for each kind registered at that moment. A kind registered later grows the table -- a
    /// larger copy, published with one atomic store, the replaced table retired until the graph
    /// ends (`FactSlotTable`). A kind at or past the table's capacity is therefore not "past a
    /// limit": it is a kind this graph's table has not grown to yet, and the store answers it.

    /// The slot of a Graph fact `kind`: null when this graph's table has no slot for it.
    const void *factSlot(std::uint32_t kind) const noexcept {
        return factSlotIn(factSlots_.load(std::memory_order_acquire), kind);
    }
    /// The slot `kind` has in `table`, which a caller took with `factSlotTable`: the same read,
    /// through the table as it stood at that moment. A table a growth replaced still answers --
    /// the graph keeps it until it ends -- so a reader that took it before the growth is safe.
    static const void *factSlotInTable(const FactSlotTable *table, std::uint32_t kind) noexcept {
        return factSlotIn(table, kind);
    }
    /// The table the graph's slots are in right now: null until the first fact is written into
    /// it. A handle for a reader that wants to read the same table twice (a test that grows the
    /// table between the two reads).
    const FactSlotTable *factSlotTable() const noexcept {
        return factSlots_.load(std::memory_order_acquire);
    }
    /// How many kinds the graph's current table has a slot for: 0 when it has none, which is a
    /// graph no fact was written into and not a graph whose table is merely empty.
    std::uint32_t factSlotCapacity() const noexcept {
        const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
        return table == nullptr ? 0 : table->capacity;
    }
    /// Publishes (`value` not null) or clears (null) the slot of `kind`. Clearing never makes a
    /// table: a graph no fact was written into has nothing to clear.
    void setFactSlot(std::uint32_t kind, const void *value) const noexcept;
    /// The slot of a Node fact `kind` at `node`: null when the graph has no array for that kind or
    /// the node is not one of its nodes.
    const void *nodeFactSlot(std::uint32_t kind, gc_node_ref_t node) const noexcept {
        const FactSlotTable *table = factSlots_.load(std::memory_order_acquire);
        if (table == nullptr || kind >= table->capacity || node >= nodeCount()) {
            return nullptr;
        }
        const auto *array = table->nodeArrays[kind].load(std::memory_order_acquire);
        return array == nullptr ? nullptr : array->slots[node].load(std::memory_order_acquire);
    }
    /// Writes one node's slot, making the kind's dense array on the first Node fact of it. The
    /// store calls it under its own lock, so two threads writing different nodes of one kind do
    /// not make two arrays; the making is still guarded by compare-exchange, because a writer that
    /// is not the store's is not this class's to rule out.
    void setNodeFactSlot(std::uint32_t kind, gc_node_ref_t node, const void *value) const noexcept;

  private:
    /// The table that has a slot for `kind`, growing the table -- and retiring the one it
    /// replaces -- when it does not. Null when the table could not be made.
    FactSlotTable *slotTableFor(std::uint32_t kind) const noexcept;
    /// The dense array of `kind`, made on first use. Null when it could not be made.
    FactNodeArray *nodeFactArrayFor(std::uint32_t kind) const noexcept;
    /// Keeps a table a growth replaced, so that a reader that loaded it before the swap still
    /// reads live memory. Freed with the graph.
    void retireFactSlotTable(FactSlotTable *table) const noexcept;
    /// The same for a Node fact's dense array, which is made once and kept for the graph's life.
    void keepFactNodeArray(FactNodeArray *array) const noexcept;

    mutable std::atomic<FactSlotTable *> factSlots_{nullptr};
    mutable std::atomic<FactSlotTable *> retiredFactSlotTables_{nullptr};
    mutable std::atomic<FactNodeArray *> factNodeArrays_{nullptr};
};

/// Which of a FUNC node's callee's captured variables the call writes, as a bit per capture of
/// the callee's capture table in the order its captures were made (GCFuncRef::reserved). It is
/// what the value the call hands on carries the new version of, so the builder that made the
/// node and every reader of it agree on the same set. 0 for a node without a FUNC payload.
uint32_t funcWriteMaskOf(const GCGraph &graph, gc_node_ref_t ref);

/// The type of the value a FUNC node hands on: the callee's exit type alone when the callee
/// writes no captured variable, and otherwise the tuple of the exit value (absent for a `void`
/// exit) and the new version of each written variable, in the callee's capture order (the
/// callee's capture ports, after its declared `with` ports). A `void` callee that writes
/// exactly one variable has that version for its value, not a tuple of one element: the version
/// of a variable is a cell, and that is what a read of it takes. Builder::callValueTypeOf
/// decides the same thing where the node is made; this is the same rule read back from a
/// frozen graph, which is what the box check and the backends have.
camel::core::type::Type *callValueTypeOf(const GCGraph &callee, uint32_t writtenCaptures);

/// The payload of the LOOP node `ref` of a frozen graph, as values.
inline GCLoopBody loopBodyOf(const GCGraph &graph, gc_node_ref_t ref) {
    return GCLoopBody{
        .kind            = graph.loopKindOf(ref),
        .iterableForm    = graph.loopIterableFormOf(ref),
        .collectionCount = graph.loopCollectionCountOf(ref),
    };
}

/// The Programs and graph versions of a context (program.cpp). Both live in the graph space and
/// are freed when nothing reaches them: a graph version when no live Program holds it, a Program
/// when no root, no function value and no Program that copies it names it.
///
/// What roots a Program: being the installed program of the context, a detached program a back
/// end is running (trackDetached), a pinned one (an operator definition, a draft group while the
/// group lives), a program the pipeline has made and not yet settled (reserve ... settle), and a
/// program a running call was entered through (rootForRun). Everything else is reached from
/// those: a Program traces its graphs, a graph its static values, a function value its Program.
///
/// Two collections free what is unreached, and both mark through the heap, so that a function
/// value of a Program keeps it. Between passes (nothing runs) collect() has the heap marked
/// without sweeping it (GenerationalAllocatorWithGC::collectGraphSpace). While a program runs
/// the collector of run-time values does it with a major collection (sweepMarked). The manager
/// frees the Programs and graphs nothing marked.
/// The floor of the graph-space collection (`--gc graph_mb <megabytes>`, default 64): the graph
/// space asks for a major collection when it holds this much more than it did after the last
/// one. Chosen by the command line before the first program exists; a manager made later reads
/// it. The size after the last collection replaces it once it is larger.
void setGraphCollectionFloorBytes(size_t bytes);

class GCGraphManager;

/// A watch over the graphs a context frees. A cache keyed by the address of a graph (its plan, its
/// cost, its offset) is wrong the moment the space hands that address to the next graph, so every
/// such cache holds one of these and drops what it kept for each graph it is told ended: the
/// manager's `freeGraph` is the one place a graph's memory is given back, and it tells every watch
/// before it does. The list of watches is the manager's, in one place, so a cache cannot be left
/// out of it by forgetting to register: it only has to hold the watch.
///
/// The notice is a record, not a call into the cache: `take()` gives the graphs freed since the
/// last call, and the cache drops its entries under its own lock when it next looks something up
/// (`pending()` is the cheap question that decides whether to take). A call into the cache from
/// the collector's sweep would meet whatever lock a parked worker holds.
class FreedGraphWatch {
  public:
    FreedGraphWatch(const FreedGraphWatch &)            = delete;
    FreedGraphWatch &operator=(const FreedGraphWatch &) = delete;
    ~FreedGraphWatch();

    /// Whether a graph was freed since the last `take`.
    bool pending() const { return pending_.load(std::memory_order_acquire); }
    /// The graphs freed since the last call, each once. They stay pending until `settled()`, which
    /// the cache calls once it has dropped what it kept for them.
    std::vector<const GCGraph *> take();
    void settled();

  private:
    friend class GCGraphManager;
    explicit FreedGraphWatch(GCGraphManager &manager) : manager_(&manager) {}
    void noteFreed(const GCGraph *graph);

    GCGraphManager *manager_;
    std::mutex mutex_;
    std::vector<const GCGraph *> freed_;
    std::atomic<bool> pending_{false};
};

class GCGraphManager {
  public:
    GCGraphManager();
    ~GCGraphManager();

    /// A new, empty Program of the graph space, owned by the manager and rooted until settle();
    /// the caller binds its graphs (Program::bind) while it builds them.
    Program *reserve();
    /// Installs `program` as the program of the context, the first one or a replacement; what
    /// the previous program held and nothing else holds is freed.
    void adoptRoot(const Program *program);
    void replaceRoot(const Program *program);
    /// replaceRoot, but only while `expected` is still the installed program: a commit that
    /// rewrote a program that is no longer the context's publishes only if nothing overtook it
    /// (design 4.3.1, which asks for one compare-and-swap instead of a lock). Answers whether it
    /// replaced it.
    bool replaceRootIfCurrent(const Program *expected, const Program *program);
    /// The installed program, nullptr when there is none.
    const Program *root() const;
    // The collector reads this stable vector only when collections are allowed.
    // Runtime publishers hold NoCollectionScope while changing it.
    std::vector<camel::core::rtdata::Object *> &gcRoots() { return gcRoots_; }
    const std::vector<camel::core::rtdata::Object *> &gcRoots() const { return gcRoots_; }

    /// Drops the installed program.
    void clear();

    /// Keeps a program that a rewrite of a detached root produced (a function being exported,
    /// see RuntimeGraphDraftSession::commit) alive until releaseDetached().
    void trackDetached(const Program *program);
    /// Lets go of the tracked detached programs.
    void releaseDetached();
    /// Ends the rooting of the programs the pipeline made since the last settle: from here they
    /// live as long as something reaches them.
    void settle(const Program *keep = nullptr);
    /// Roots `program` while a call that was entered through it runs (and unroots it).
    void rootForRun(const Program *program);
    void unrootForRun(const Program *program);
    /// While programs run, the explicit collection is off: the heap may hold their function
    /// values, which only the collector of run-time values sees.
    void enterRun() { ++running_; }
    void leaveRun() { --running_; }
    /// Frees a graph no program holds (a commit's encoding it did not need).
    void release(GCGraph *graph);
    /// The newest program of the manager that holds this graph, nullptr when none does. A version
    /// a commit left unchanged is held by the program before it too, and names the graphs it calls
    /// by id: what it calls is what the program it is read in holds. This answers for a view of the
    /// latest program (a dump, the debugger); whoever runs or rewrites a graph has the program it
    /// was given.
    ///
    /// `graph` is the graph as a value, not a representation: the question is "which program holds
    /// this graph", and the answer is found by the identity the caller names (`Program::holds`), so
    /// a reader holding a `const graph::Graph *` -- the callee of a call, the anchor of a fact, the
    /// root a pass was handed -- asks once and does not learn which representation it has.
    const Program *programOf(const camel::graph::Graph &graph) const;
    /// Visits every program the manager holds, newest first, under one hold of the graph space's
    /// lock. `programOf` answers "which program holds this graph" for a caller that has the graph
    /// as a value; a reader that has only a face of it -- a `GraphView` from a dump or from the
    /// debugger -- asks the same question by handing each program to `Program::holds`, and this is
    /// how it reaches them. A callback and no container: a program is freed by the sweep, so a
    /// list handed out would be a list of pointers the caller cannot keep.
    template <typename Visit> void forEachProgram(Visit &&visit) const {
        std::lock_guard lock(mutex_);
        for (auto program = programs_.rbegin(); program != programs_.rend(); ++program) {
            visit(static_cast<const Program &>(**program));
        }
    }
    /// Keeps a program whose holder keeps it outside the heap alive: the definition graphs of
    /// operators, for as long as the context (camel/runtime/definitions.h), and every program a
    /// C++ holder keeps across a safepoint, through the handle that says so
    /// (camel/runtime/graph.h#ProgramHold). A holder that is not in the heap is a holder the
    /// collector cannot see, so the holder says so here; unpin() is what says it is done, and the
    /// next sweep frees the program if nothing else reaches it.
    ///
    /// A pin is counted: `pinned_` may name one program more than once, and unpin() drops one
    /// name, so two holders of one program (a session's committed program and the context's own
    /// root) do not take each other's root away.
    ///
    /// This is not a nicety: a program the collector does not reach is a program whose graphs it
    /// does not trace, and a collection that falls in that window moves the values their static
    /// areas hold and leaves the old addresses in the slots. Measured under --gc-check poison on
    /// the two `modules.nn` cases: a reserved-but-unrooted draft group is a report, not a pass.
    void pin(const Program *program);
    /// The holder is done: the program stops being a root. Frees nothing itself -- the sweep that
    /// follows does, so a pin/unpin pair inside one collection window never leaves a hole.
    void unpin(const Program *program);

    /// Frees the Programs and graph versions nothing reaches, marking from the roots and the
    /// heap. Does nothing while a program runs.
    void collect();
    /// The collector of run-time values has marked what it reaches: frees the marked-not Programs
    /// and graph versions.
    void sweepMarked();

    /// Called by Program::bind for a program the manager owns.
    /// `id` is the identity the graph is bound under, handed in because the block may not be a
    /// graph yet: an encoder binds the memory a graph is built in before it builds it, and a
    /// graph's own id is written by its constructor, so reading it here would read what the
    /// allocator left.
    void noteGraph(GCGraph *graph, GraphId id);
    /// Called for a graph a rewrite encoded but has not bound into a program: a graph version a
    /// session makes on the way (a specialization) is used by the drafts of the session before a
    /// commit binds it, or not at all. The collector knows it from here on, but does not free it
    /// until the pass settles, so that the session's work table can still reach it; a graph no
    /// program binds by then is freed like any other.
    void noteUnbound(GCGraph *graph);
    /// Takes `graph` out of the manager's books without destructing it: the memory of a graph
    /// that was bound before it was built. `id` is the identity it was bound under (`noteGraph`),
    /// passed in because the block is not a graph and holds no id to read.
    void forget(GCGraph *graph, GraphId id);

    /// The store the facts of this manager's graphs are held in (camel/facts/facts.h): the context
    /// gives it here when it makes the manager, one store for the whole context, and every graph
    /// that enters the books is told to it -- a graph bound into a program, or one a rewrite
    /// encoded and has not bound yet. Null for a manager no context gave a store to, and then a
    /// graph announces its end (a no-op) to nobody.
    void setFactsStore(camel::facts::Store *store) { factsStore_ = store; }

    /// A watch over the graphs this manager frees (`FreedGraphWatch`). It ends with its holder.
    std::unique_ptr<FreedGraphWatch> watchFreedGraphs();

  private:
    friend class FreedGraphWatch;
    friend class Program;
    void rebuildGcRoots();
    void unwatch(FreedGraphWatch *watch);
    std::vector<FreedGraphWatch *> watches_;
    void freeGraph(GCGraph *graph);
    static void freeProgram(Program *program);
    void
    freeDead(const std::vector<Program *> &deadPrograms, const std::vector<GCGraph *> &deadGraphs);

    mutable std::recursive_mutex mutex_;
    std::vector<Program *> programs_;
    std::unordered_set<GCGraph *> graphs_;
    /// Graphs a rewrite encoded and did not bind yet (noteUnbound): the sweep leaves them alone
    /// until the pass settles, then they are freed unless a program holds them.
    std::unordered_set<GCGraph *> unbound_;
    /// The identity each graph was bound under (noteGraph): the memory of a block that was never
    /// built carries none, and the facts store keys its line of versions by it, so freeing such a
    /// block tells the store this identity.
    std::unordered_map<const GCGraph *, GraphId> boundIds_;
    const Program *current_ = nullptr;
    /// The context's fact store (see setFactsStore). Not owned: the context outlives its manager.
    camel::facts::Store *factsStore_ = nullptr;
    std::vector<const Program *> detached_;
    /// One name per live pin (GCGraphManager::pin): a program held by two ProgramHold handles is
    /// named twice, and unpin() drops one name.
    std::vector<const Program *> pinned_;
    std::vector<const Program *> provisional_;
    std::vector<const Program *> runRoots_;
    std::vector<camel::core::rtdata::Object *> gcRoots_;
    int running_ = 0;
    /// The graph space is collected when it holds this much more than it did after the last
    /// collection (the floor, or its size then).
    size_t liveBytes_       = 0;
    size_t collectionFloor_ = size_t{64} << 20;
    void noteGrowth();
    void collectIfGrown();
    void noteSwept();
};

/// A Program a holder in C++ keeps, and the root that keeping it takes.
///
/// The collector reaches a Program through the heap or through a root. A holder in C++ -- a draft
/// group's program, a session's committed program and its working copy, a pass's state -- is
/// neither, so it roots the program through this handle: the constructor pins (GCGraphManager::pin)
/// and the destructor unpins. A program the collector does not reach is a program whose graphs it
/// does not trace, and a collection that falls in that window moves the values their static areas
/// hold and leaves the old addresses in the slots: measured under --gc-check poison on the two
/// `modules.nn` large-bytecode cases, a program held only by a C++ member is rc=134, and a
/// `--gc-stress safepoint=1,kind=minor` run without poison segfaults for the same reason.
///
/// This is the way a class member names a Program: `scripts/check-program-holders.mjs` reports
/// every other one (a bare `Program *`, a `shared_ptr<Program>`) unless the member declares at its
/// declaration which of four reasons it cannot or must not pin
/// (docs/technical/36_gc_handle_rules.md, rule 7). `ProgramHold` itself and `GCGraphManager` are
/// the two names it exempts outright.
///
/// Move-only: the root has one owner, and moving the handle moves the root. Pins are counted, so
/// two handles on one program unroot it only when both are gone.
class ProgramHold {
  public:
    ProgramHold() = default;
    /// Roots `program` in `context` until this handle is destroyed or reset. A null program is
    /// allowed -- a holder that has not been given its program yet -- and roots nothing.
    ProgramHold(camel::core::context::Context &context, const Program *program);
    ~ProgramHold();

    ProgramHold(const ProgramHold &)            = delete;
    ProgramHold &operator=(const ProgramHold &) = delete;
    ProgramHold(ProgramHold &&other) noexcept;
    ProgramHold &operator=(ProgramHold &&other) noexcept;

    /// The program, for the holder to use it. pin/unpin name a program by a const pointer and no
    /// Program is const in fact -- the const form is a read-only view of an object the manager
    /// rewrites -- so the handle keeps the object itself, and a holder that reserved the program
    /// builds it through here.
    Program *get() const { return program_; }
    Program &operator*() const { return *program_; }
    Program *operator->() const { return program_; }
    explicit operator bool() const { return program_ != nullptr; }
    /// The program, as a name an argument or a comparison can take. It is the object the handle
    /// roots, so it is alive as long as the handle is -- and no longer: it is not a way to keep
    /// one, which is what the handle is for.
    operator const Program *() const { return program_; }

    /// Unroots the program now; the sweep that follows frees it when nothing else reaches it.
    void reset();

  private:
    camel::core::context::Context *context_ = nullptr;
    Program *program_                       = nullptr;
};

/// A run a **holder in C++** opens for itself: it keeps `program` and the value slots a call
/// hands back while those slots are live in C++, so the program is rooted for the whole window
/// (ProgramHold) and the explicit collection is off for it (the run counter). The collector moves
/// a program's static values when it collects, and a `slot_t` in a C++ local is not a root: it is
/// only valid while a run is open and nothing may collect -- which is why the window belongs to
/// whoever holds the slots, and not to the back end that ran the graph inside it.
class ProgramRunScope {
  public:
    ProgramRunScope(camel::core::context::Context &context, const Program *program);
    ~ProgramRunScope();
    ProgramRunScope(const ProgramRunScope &)            = delete;
    ProgramRunScope &operator=(const ProgramRunScope &) = delete;

  private:
    camel::core::context::Context *context_;
    ProgramHold hold_;
};

/// The value a gate forwards: its first ordinary input, or its first context input when it has no
/// ordinary one. A ref that is not a gate forwards itself; a gate that forwards nothing answers
/// `kInvalidNodeRef`.
///
/// This is **the** reading of a gate, stated once for every reader of a graph: a GATE orders the
/// value it reads after other nodes -- an inlined call gates its arguments after what the call
/// waited for -- and changes nothing else (design principles 3.1: a gate's
/// trailing input is a wait rather than a use). The value is the **first** ordinary input, and
/// everything after it in that list is a wait. Resolving a forwarded value reference, emitting the
/// draft payload and asking a node for its result type all read `front()`; `back()` is the last
/// wait and answers nothing about the value a gate passes on.
///
/// It is a template over the reader rather than a function of `GCGraph` because a draft hands out
/// its own reader while it is being written: the methods asked for here -- `node`, `nodeCount`,
/// `normInputsOf`, `withInputsOf` -- are the ones both representations answer. Input lists are
/// taken by `const auto`, because a reader may answer with a span over its own storage or with a
/// vector it built.
///
/// The walk needs no step bound: a graph is acyclic, and a debug build asserts the step it took.
template <class Reader>
inline gc_node_ref_t forwardedInputOf(const Reader &graph, gc_node_ref_t ref) {
    if (ref == kInvalidNodeRef || ref >= graph.nodeCount()) {
        return kInvalidNodeRef;
    }
    const auto *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Gate) {
        return kInvalidNodeRef;
    }
    const auto norm = graph.normInputsOf(ref);
    if (!norm.empty()) {
        ASSERT(norm.front() != kInvalidNodeRef, "The ordinary input a gate forwards is a node.");
        return norm.front();
    }
    const auto with = graph.withInputsOf(ref);
    return with.empty() ? kInvalidNodeRef : with.front();
}

/// The value behind a chain of gates: `forwardedInputOf` followed to the first node that is not a
/// gate. A ref that is not a gate answers itself.
template <class Reader>
inline gc_node_ref_t valueBehindGates(const Reader &graph, gc_node_ref_t ref) {
    while (ref != kInvalidNodeRef && ref < graph.nodeCount()) {
        const auto *node = graph.node(ref);
        if (node == nullptr || node->kind != GCNodeKind::Gate) {
            return ref;
        }
        const gc_node_ref_t forwarded = forwardedInputOf(graph, ref);
        if (forwarded == kInvalidNodeRef) {
            return kInvalidNodeRef;
        }
        ref = forwarded;
    }
    return kInvalidNodeRef;
}

/// The node whose value `graph` returns, seen through forwarding gates: the last *statement* the
/// graph does. `kInvalidNodeRef` for a null graph or when the walk finds no value. It starts at the
/// return node (the exit node when there is none) and follows `forwardedInputOf`, then, for a gate
/// that forwards no value, the statement it waits on.
gc_node_ref_t resolveRuntimeTailValueRef(const GCGraph *graph);

/// The statements a gate waits on: every ordinary input after the value it forwards. Empty when
/// `ref` is not a gate, or a gate that waits on nothing (the same reading as `forwardedInputOf`).
///
/// It answers with a vector rather than a view: a reader may hand out a span over its own storage
/// or a vector it built, and a view over the second would outlive nothing.
template <class Reader>
inline std::vector<gc_node_ref_t> gateWaitsOf(const Reader &graph, gc_node_ref_t ref) {
    if (ref == kInvalidNodeRef || ref >= graph.nodeCount()) {
        return {};
    }
    const auto *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Gate) {
        return {};
    }
    const auto norm = graph.normInputsOf(ref);
    if (norm.size() <= 1) {
        return {};
    }
    return std::vector<gc_node_ref_t>(norm.begin() + 1, norm.end());
}

} // namespace camel::runtime
