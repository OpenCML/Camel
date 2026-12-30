// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Native runtime GCGraph layout.
 *
 * Compile-time GIR remains a one-shot build artifact. Before execution starts,
 * the reachable compile graph closure is materialized into immutable runtime
 * graph objects. Runtime execution then consumes GCGraph directly.
 *
 * The frozen layout (docs/design/graph-model/storage.cn.md, section 2.1; migration step 3):
 * 1. A node is a fixed 28-byte record (GCNode) in one array; its NodeId (gc_node_ref_t) is its
 *    index in that array, from 0 to nodeCount() - 1. A sentinel record follows the last node.
 * 2. Each edge is stored once, as an entry of the input table: a node's inputs are one run of
 *    it, its Norm inputs, then its With inputs; the record keeps the starts and the next
 *    record's start ends the run.
 * 3. What a node of a kind carries beyond the record (the callee of a FUNC, the operator of an
 *    OPER, the positions of a FILL, ...) is in the payload area, in 8-byte words, at the word
 *    offset the record names.
 * 4. Users (the reverse direction) are not stored: GCGraph::uses() builds the index the first
 *    time anything asks for it and keeps it for the graph's lifetime.
 * 6. The source position of each node is a column parallel to the records (nodeOrigin): one
 *    32-bit origin id per node, 0 when the node has none. Beside it, only in a graph where some
 *    node has any, the numeric permissions the program granted with the standard permission
 *    tags: one mask per node (nodePermissions; design principles 8.5,
 * docs/design/operators/permissions.cn.md 5), and the attributes libraries attached to the nodes:
 * one 32-bit interned set per node (nodeAttrs; camel/core/node_attrs.h, docs/reference/tags.cn.md
 * 1).
 * 7. A graph refers to other graphs only through its reference table (refs(), design 3.7): a
 *    by-value entry holds the graph itself, and a by-name entry names an environment-table entry
 *    by its encoded key. A FUNC node names its callee by an index into it (GCFuncRef), and the
 *    graphs the function constants of the static area point to, the graphs written inside this
 *    one and the graphs it calls directly are entries of it, each marked with the roles it has
 *    (GCGraphRefRole).
 * 5. Hot-path data stays plain; cold debug metadata lives elsewhere (GCGraphDebugRecord).
 *
 * The node kinds (`GCNodeKind`, and the id and offset types) are declared in
 * `camel/graph/node_kind.h`, and the placement questions a pass asks of a node (`nodeMayFault`,
 * `graph::is_chain_statement`, `castMayFault`, `shapesAreFixed`) in
 * `camel/graph/graph_placement.h`: this file holds the graph's layout, those two hold what is
 * asked of a node, and a change to a question recompiles the TUs that ask it rather than every TU
 * that holds a graph.
 */

#pragma once

#include "camel/core/frame_layout.h"
#include "camel/core/graph_id.h"
#include "camel/core/loop_kind.h"
#include "camel/core/oper_id.h"
#include "camel/core/operator.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/symbol.h"
#include "camel/core/type/intern.h"
#include "camel/graph/graph.h"
#include "camel/graph/node_kind.h"
#include "camel/graph/stored_kinds.h"
#include "camel/runtime/fact_slots.h"
#include "camel/utils/assert.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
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

class Function;

namespace camel::runtime {

class ClosurePrograms;
class ExecPlan;
class EnvTable;
class EnvTableSet;
class Program;

} // namespace camel::runtime

namespace camel::runtime {

/// What a validator may assume of a graph and what it must check
/// (docs/design/graph-model/model.cn.md 9, 5.4). The checks that every state shares (references,
/// branch arms, the types of the slots, the types along the edges, no cycle of inputs) are not
/// listed; this is what differs:
///  - Executable: every value has one writing and the graph has no cycle of inputs. The state a
///    back end runs.
///  - Tabled: some value has several writings (an equivalence table on the graph). Not
///    executable until an extraction picks one writing per value; acyclic at the level of nodes.
enum class GraphState : uint8_t { Executable, Tabled };

enum class GCReturnKind : uint8_t {
    None,
    Self,
    LastDataInput,
};

enum class GCCallKind : uint8_t {
    Indirect = 0,
};

/// Which way a member read names its member: by place (an element of a tuple) or by name (a field
/// of a struct).
enum class MemberKind : uint8_t {
    TupleIndex = 0,
    StructKey  = 1,
};

enum class GCFillKind : uint8_t {
    Tuple           = 0,
    Array           = 1,
    Struct          = 2,
};

/// The role of a data port (docs/design/graph-model/model.cn.md 5.1): the ordinary argument of the
/// callee's signature, or the context (`with`) argument. The role is a property of the port, not a
/// second edge kind: there is one data edge kind, and each of its ports carries one of these.
enum class PortRole : uint8_t {
    Normal,
    Context,
};

enum GCNodeFlag : uint8_t {
    /// A call written `static f(...)`: a rule side reads it as a call to expand when its code is
    /// built. It is a property of the call node, kept beside its kind so a direct call (a FUNC)
    /// and a call through a function value (a CALL) carry the same mark, and so it survives the
    /// graph's encoding.
    kGCNodeFlagStaticCall = 1 << 0,
    /// A LOOP or EACH whose value is the terminal record `(terminal, delivered rounds)` instead of
    /// the sequence of the values its rounds deliver (`camel/execute/loop_frame.h`,
    /// `ExecLoop::terminalRecord`). The producer that gives a loop this form sets the mark beside
    /// the record type it writes; the plan reads the mark, not the type, so a terminal record is
    /// never mistaken for an ordinary tuple or array value.
    kGCNodeFlagTerminalRecord = 1 << 1,
};

class GCGraph;

/// `isUnreadClosure` of a draft, read the way the other graph questions are asked of a frozen
/// graph.
bool isUnreadClosure(const GCGraph &graph, gc_node_ref_t ref);

/// Whether a static slot of this type has to be walked when the graph references a static area
/// holds are collected: the type is traced by the graph and its shape is known. A `Ref` holds a
/// reference to a value and not to a graph, and a composite whose shape is not resolved yet does
/// not say what it holds. Both the encoder and the two readers of a frozen graph's static area
/// ask this one question, so it is answered here once.
bool shouldTraverseStaticSlotType(camel::core::type::Type *type);

/// The live set of a frozen graph, the same walk `liveNodesOf(const GraphDraft &)` runs (one
/// kernel, two faces): the nodes backward reachable from entry, exit, output, return, the norm and
/// `with` ports and the closure nodes the graph exports, over the norm, `with`, control and sync
/// inputs, with a loop's region ports and a branch's join. A node outside it can never be run or
/// read by the program, so a value it reads is read by nobody -- which is what lets a write whose
/// only reader is such a node be called dead (design principles 3.1, 11.1). Sorted by ref.
std::vector<gc_node_ref_t> liveNodesOf(const GCGraph &graph);

/// The aggregate questions of `camel/runtime/draft.h`, asked of a frozen graph: how many members
/// the aggregate has (0 when it is not one), and whether its last member may be dropped -- no root
/// names it, nothing but the aggregate reads that member, and every reader of the aggregate reads a
/// member below the last, so nothing has to be renumbered.
uint32_t aggregateArity(const GCGraph &graph, gc_node_ref_t ref);

/// What may be said about an aggregate, and nothing more. Two values, both refusals: a member's
/// lifetime cannot be judged here, because a member is a slot the construction's `with`
/// arguments name (`FillPayload::slots`) and not necessarily one of the aggregate's ordinary
/// inputs -- an aggregate with two members has one input. Guards on a root,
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
} // namespace graph

/// Whether a node owns a control region of this graph, and so stands on the outside for what runs
/// inside it (`docs/design/graph-model/model.cn.md` 5.2): a `PICK`, a `LOOP` or an `EACH` that
/// carries an arm, a part of a loop, or the body (and condition) of a repetition. Such a node
/// computes nothing itself and still carries an order edge -- an each's rounds have no order among
/// them, and the region it stands for is still a statement of the graph.
bool nodeStandsForItsRegion(const GCGraph &graph, gc_node_ref_t ref);

/// Whether an order edge ending on this node says nothing: the node may be arranged freely and does
/// not stand for its region. The seal check refuses such an edge, and every path that carries order
/// edges across a rewrite asks this same question before it writes one, so "written" and "refused"
/// cannot drift apart -- there is never an edge the writer knew the check would reject.
bool nodeTakesNoOrder(const GCGraph &graph, gc_node_ref_t ref);

/// The read-only view of `graph` (`Graph::view`), for a reader that holds a `const graph::Graph *`
/// and nothing else (`facts::GraphAccess::view`).
const camel::graph::GraphView *graphViewOf(const camel::graph::Graph &graph);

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

/// What a graph does with a fault that reaches its exit (design principles 3.6): one of three
/// closed values. An ordinary function and an ordinary block hand the fault to what called them;
/// the root function ends the program at the position the fault carries; a `try` block's graph
/// turns the faults that arose in it into error values. The value is kept in the graph's flags
/// (kGraphFlagExitBehaviorMask), so it travels with the graph through encoding, decoding and
/// comparison like every other graph-wide property.
enum class GraphExitBehavior : uint8_t {
    PassOn             = 0,
    Terminate          = 1,
    FaultsBecomeErrors = 2,
};

/// Which part of a rule declaration a graph is: the graph a rule is written with marks its left
/// side, its right side and its condition. The rewrite engines and rulesets read the mark to know
/// a rule side, never the graph's name; a graph a program wrote is `None` whatever its name.
enum class GraphRuleSide : uint8_t { None, Left, Right, Condition };

/// Properties a graph has besides its nodes (GCGraph::flags).
enum GCGraphFlag : uint8_t {
    /// Bit 0 is retired.
    /// A graph's macro-ness is the declaration's fact -- `#macro`, read by tag::declaresMacro off
    /// the exit node (GCGraph::isMacro) -- so there is no flag and no writer. The number stays
    /// unused so that every other bit keeps the value it had.
    /// The graph was made by a commit that recorded made graphs (GCGraph::madeByPass): a
    /// specialization, an outlined region, a graph a transaction built, or one a satellite program
    /// added or took in from a program that made it. The record is the graph's own, so an encoded
    /// copy carries it and the table that holds the copy holds it with the graph. Bit 1 was unused.
    kGraphFlagMadeByPass = 1 << 1,
    /// Some values of the graph have several writings (an equivalence table, writings.h). Such
    /// a graph is not in the executable state: it has no execution plan and no back end or
    /// exporter takes it; extraction brings it back.
    kGraphFlagHasWritings = 1 << 2,
    /// The graph is the semantic body of an `#impl` function (design principles 8.8): an
    /// ordinary call of the function runs its kernel operator instead, and a consumer that must
    /// see inside (autodiff, fusion, export, a rule) reads this graph. `Program::implBodies`
    /// lists the graphs that carry it.
    kGraphFlagImplBody = 1 << 3,
    /// The graph's exit behaviour (GraphExitBehavior), in two bits. A graph that passes faults on
    /// writes nothing, so the two bits are 0 for every ordinary graph and the value costs nothing
    /// on the graphs that do not write them.
    kGraphFlagExitBehaviorShift = 4,
    kGraphFlagExitBehaviorMask  = 3 << kGraphFlagExitBehaviorShift,
    /// The part of a rule declaration the graph is (GraphRuleSide), in two bits. An ordinary graph
    /// writes nothing here.
    kGraphFlagRuleSideShift = 6,
    kGraphFlagRuleSideMask  = 3 << kGraphFlagRuleSideShift,
};

/// kWritingDerived: congruence closure found the equivalence, it need not be stored.
inline constexpr uint8_t kWritingDerived = 1 << 0;

/// One equivalence between two nodes of a graph (docs/design/graph-model/storage.cn.md 5): they are
/// writings of one value. A graph keeps the log of them (writings.h derives the classes from it).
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
/// The operator a `yield` is (streams note 1.2; work/release-0-3-0/streams-core-spec.cn.md 1.2):
/// `std:op/yield`, whose first input is the producing construction's local resource. The operator
/// arrives with the front end that builds a producer, so until then no graph has one, and the
/// checks that read it hold vacuously. One spelling, here, because three places answer for it: the
/// seal's rules that read a local port's readers, the interpreter that hands an element out where
/// it meets one, and the front end that builds one.
inline const std::string kYieldOperatorUriText{camel::core::uri::Yield};
inline const std::string_view kYieldOperatorUri{kYieldOperatorUriText};
inline constexpr gc_off_t kNoPayload = static_cast<gc_off_t>(-1);

/// One node of a frozen graph: a fixed 28-byte record (docs/design/graph-model/storage.cn.md, 2.1).
/// Its inputs and its payload are found through the graph (GCGraph::normInputsOf, nodeBodyAs).
struct GCNode {
    GCNodeKind kind = GCNodeKind::Data;
    uint8_t flags   = 0;
    uint16_t reserved_ = 0; // keeps the record free of padding bytes (chunks compare it bytewise)
    gc_slot_idx_t dataIndex = 0;
    /// The type of the node's value (camel/core/type/intern.h); kNoTypeId when it has none.
    camel::core::type::TypeId typeId = camel::core::type::kNoTypeId;
    /// Index in the input table of the first Norm, With, Sync and Order input: the node's inputs
    /// are one run of the table, cut into the four groups of the three edge kinds (the data edge's
    /// two roles, the sync edges, the order edges). The Order inputs end where the next record's
    /// Norm inputs begin, or where the chunk's table ends.
    gc_off_t inBegin = 0;
    /// Where the With, Sync and Order groups begin, as offsets from `inBegin`. A graph is 16-bit
    /// addressed in what one node holds (graph-model R4), so a node has at most 65535 inputs.
    uint16_t withOff  = 0;
    uint16_t syncOff  = 0;
    uint16_t orderOff = 0;
    uint16_t reservedTail_ =
        0; // keeps the record free of padding bytes (records are compared bytewise)
    /// Offset of the payload in the payload area, in 8-byte words; kNoPayload when none.
    gc_off_t payload = kNoPayload;

    gc_off_t withBegin() const { return inBegin + withOff; }
    gc_off_t syncBegin() const { return inBegin + syncOff; }
    gc_off_t orderBegin() const { return inBegin + orderOff; }

    /// The type of the node's value, nullptr when it has none.
    camel::core::type::Type *dataType() const {
        return typeId == camel::core::type::kNoTypeId
                   ? nullptr
                   : camel::core::type::TypeTable::instance().get(typeId);
    }

    constexpr bool hasFlag(uint8_t mask) const { return (flags & mask) != 0; }
    /// Whether a LOOP or EACH makes the terminal record `(terminal, delivered rounds)` instead of
    /// the sequence of its rounds' values: kGCNodeFlagTerminalRecord.
    constexpr bool isTerminalRecord() const { return hasFlag(kGCNodeFlagTerminalRecord); }
    constexpr bool hasPayload() const { return payload != kNoPayload; }
};
static_assert(sizeof(GCNode) == 28, "A frozen node record is 28 bytes.");
static_assert(std::is_trivially_copyable_v<GCNode>);

/// The unit the payload area is addressed in. Payload bodies hold pointers (the callee of a
/// FUNC, the implementation an OPER caches), so the unit is their alignment.
using gc_payload_word_t                   = uint64_t;
inline constexpr size_t kPayloadWordBytes = sizeof(gc_payload_word_t);

/// The roles of an entry of a graph's reference table (bit flags; one graph can have several).
/// A by-value entry no role names is a graph this one holds as a value (a lambda, a branch arm, a
/// nested declaration): the table says what it refers to, and "which one is a subgraph" is read
/// from the graph's cold record (`subGraphs`), not from a role.
enum GCGraphRefRole : uint8_t {
    kGraphRefCallee = 1 << 0, // a dependency: called by a FUNC node, a BIND target, or recorded
    kGraphRefStatic = 1 << 2, // the graph of a function constant of the static area
    kGraphRefRule   = 1 << 3, // the graph a declaration tag of the graph names (a derivative rule)
};

/// One entry of a graph's reference table as a builder supplies it. A by-value entry names the
/// graph by its id; a by-name entry names an environment-table entry by its encoded key, interned
/// as a symbol, and has no graph id. The two are distinct references even when the name currently
/// resolves to the same graph. A direct call, a bind's target, a function constant, a recorded
/// dependency and a declaration tag's rule that name a graph the environment tables hold are
/// written by name; a graph the tables do not name (a lambda, a nested graph, a transform's graph)
/// stays by value.
struct GCGraphRef {
    GraphId id              = kInvalidGraphId;
    camel::core::SymId name = camel::core::kEmptySym;
    uint8_t roles           = 0;

    bool byName() const { return name != camel::core::kEmptySym; }
};
static_assert(std::is_trivially_copyable_v<GCGraphRef>);

/// "No graph" in a GCFuncRef or a GCLoopRef: a FUNC node that names no callee yet, the condition
/// of a For loop.
inline constexpr uint32_t kNoLoopGraph = UINT32_MAX;

/// Payload of a FUNC node: the index of the callee in the graph's reference table (a draft has
/// one too, GraphDraft::payloadGraphs), kNoLoopGraph for none yet.
struct GCFuncRef {
    uint32_t ref = kNoLoopGraph;
};
static_assert(std::is_trivially_copyable_v<GCFuncRef>);

/// Payload of a LOOP node in a frozen graph: its form, how many values the loop collects into
/// arrays (its collection slots; 0 for a loop that collects nothing -- one that keeps only its
/// last state, or hands its positions out as a stream; a loop the source writes collects what it
/// hands out each round otherwise, and a producer may give slots too), and where its elements
/// come from (camel::core::LoopIterableForm: an array, or the pair of the interval's two bounds).
/// A loop is its body *region* -- the condition and the body are two control regions of the same
/// graph, sharing the frame of the computation around them (design principles 4.3) -- so the
/// node names no graph at all.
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

/// How the rounds of an EACH node join into its value (the each-node cut). The design names the
/// join by which result the node's value is. An associative reduction is not among them: `fold`
/// is a LOOP.
enum class EachJoin : uint8_t {
    /// Position i of the value is round i's result (`map`, `[e for x in xs]`).
    Collect = 0,
    /// The results of the rounds whose condition holds, in the rounds' order -- the `if` of a
    /// comprehension (`[e for x in xs if c]`); `filter` is the case `e = x`. A round whose
    /// condition does not hold runs no body and contributes nothing.
    Keep = 1,
    /// The results of the rounds whose condition holds, in the order the rounds finish: the `each
    /// arrived` numbering. A round whose condition does not hold runs no body and contributes
    /// nothing. A sequential run finishes rounds in their order and a parallel run appends each
    /// round's result as it arrives. The numeric value is the one the payload has always used; the
    /// slots of the retired one-round joins are not reused.
    Arrived = 4,
};

/// The names of an EACH's join, as the dumps and the plans write them: "collect", "keep",
/// "arrived". One spelling for every reader of the payload, so a label, a document and a text dump
/// name the same join with the same word.
inline const char *eachJoinName(EachJoin join) {
    switch (join) {
    case EachJoin::Collect:
        return "collect";
    case EachJoin::Keep:
        return "keep";
    case EachJoin::Arrived:
        return "arrived";
    }
    return "collect";
}

/// Payload of an EACH node in a frozen graph: how its rounds join. The iteration space is the
/// node's normal inputs and the body is its body *region* (GCRegionKind::EachBody), so the node
/// names no graph and the payload is three bytes of meaning in a fixed-size record. The condition,
/// when the repetition has one, is a region of the same graph (GCRegionKind::EachCond).
struct GCEachRef {
    EachJoin join = EachJoin::Collect;
    /// The form of the iteration space, one byte: 0 when the rounds are the elements of an array,
    /// 1 when the space is a range, iterated by index -- the element of a round is computed from
    /// the range's two bounds and the round's number, and no array of it is ever built (design
    /// principles 6.2, "范围直接按下标迭代，不先转成数组"). Only 0 and 1 are ever written; the plan
    /// that runs the EACH is the one that reads it (std/exec/exec_plan.cpp), exactly as it reads a
    /// LOOP's form. The byte was `reserved0`: it carries a meaning now, and a later meaning of this
    /// record does not take this byte again.
    uint8_t spaceForm = 0;
    /// One byte: when 1, the rounds' results are rows of a batch -- a round answers `RowsOf<R>`
    /// (one value per row of the batch) and the node's value is `RowsOf<ArrayType<R>>`: for each
    /// row, the results of its rounds, in round order. 0 for an EACH that stands on its own (its
    /// value is the array of the rounds' results). A batched EACH is what `vmap` makes of a loop
    /// whose rounds it lifts, and nothing else writes this byte. The byte was `reserved1`: it
    /// carries a meaning now, and a later meaning of this record does not take this byte again.
    uint8_t batched    = 0;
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
    /// Whether the rounds' results are rows of a batch, as GCEachRef::batched states it: a round
    /// answers `RowsOf<R>` and the node's value is `RowsOf<ArrayType<R>>`.
    bool batched = false;
};
static_assert(std::is_trivially_copyable_v<GCEachBody>);

struct GCCallBody {
    GCCallKind callKind = GCCallKind::Indirect;
    uint8_t reserved0   = 0;
    uint16_t reserved1  = 0;
    uint32_t reserved2  = 0;
};
static_assert(std::is_trivially_copyable_v<GCCallBody>);

struct GCPickBody {
    gc_cnt_t armCount = 0;
};
static_assert(std::is_trivially_copyable_v<GCPickBody>);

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
    /// the choice is the compiler's (design principles 9.4: one rule, one place that reads it).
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

/// Whether a region is executed, or skipped, as a whole with the node that owns it: an arm of a
/// PICK, a LOOP's condition or body, an EACH's condition or body. An annotation region (`Inline`,
/// `Block`, `Atomic`) only records where nodes came from and is looked through; `Dead` is the place
/// an id keeps after its region is removed. This is the one reading of "control region" on the
/// payload side -- the validator, the payload encode and the draft's region dissolving ask it, so
/// the three cannot drift apart. The view layer spells the same five kinds in `camel::facts`'
/// `isControl` (src/kernel/facts/control_regions.cpp), which reads `graph::RegionKind`.
constexpr bool isControlRegionKind(GCRegionKind kind) {
    return kind == GCRegionKind::Arm || kind == GCRegionKind::LoopCond ||
           kind == GCRegionKind::LoopBody || kind == GCRegionKind::LoopFilter ||
           kind == GCRegionKind::EachBody || kind == GCRegionKind::EachCond ||
           kind == GCRegionKind::EachKey || kind == GCRegionKind::JoinSegment;
}

/// Whether a control region's result adds its owner to the use relation as an ordinary reader.
///
/// A control region's owner is a reader of the region's result
/// (docs/design/graph-model/model.cn.md 5.4). Where the owner already reads that value as an input
/// -- a PICK's arm result, a LOOP's or EACH's body result -- the input is that use and the owner is
/// already in the user lists; where it does not, as for a loop filter's test or a segment of a
/// region JOIN, the plan reads the result and no port states it. The read is still a use of the
/// value, so both user indexes (the draft's lists and the frozen graph's `GCUseIndex`) add the
/// owner as a Normal reader when this returns true. One rule, asked by both, keeps the two readings
/// of "who used this value" the same.
inline bool controlRegionResultAddsNormalReader(
    GCRegionKind kind, gc_node_ref_t result, gc_node_ref_t owner, bool ownerReadsResult) {
    return isControlRegionKind(kind) && result != kInvalidNodeRef && owner != kInvalidNodeRef &&
           !ownerReadsResult;
}

/// Whether `kind` is one of the two regions a repetition carries a round through: the condition a
/// round is tested at and the body a round runs (a LOOP's and an EACH's alike). The two kinds of
/// repetition state the pair the same way, so a reader that walks a repetition's regions asks this
/// rather than listing the four region kinds a second time.
constexpr bool isRepetitionRegionKind(GCRegionKind kind) {
    return kind == GCRegionKind::LoopCond || kind == GCRegionKind::LoopBody ||
           kind == GCRegionKind::LoopFilter || kind == GCRegionKind::EachBody ||
           kind == GCRegionKind::EachCond || kind == GCRegionKind::EachKey;
}

/// Whether a node takes the regions it owns with it when it leaves the graph -- a PICK's arms, a
/// LOOP's condition and body, an EACH's condition and body. `GraphDraft::eraseNode` dissolves them
/// through this, so a draft never keeps a control region whose owner is gone; the node kinds here
/// and the region kinds in `isControlRegionKind` are the two halves of the same rule. Which kinds
/// own regions is the kind table's answer (`NodeKindInfo::ownsRegions`), asked here rather than
/// listed again: a kind that starts owning regions says so in the one row. The table is the graph
/// component's own state and not this header's to see, so the question is answered in `graph.cpp`
/// (`src/kernel/runtime/graph.cpp`); a caller asks it like any other predicate over the graph.
bool ownsControlRegions(GCNodeKind kind);

/// What a region's exit hands out: one value, or the elements of a run (`...` written where the
/// value of a repetition's body goes; `docs/design/structures/join.cn.md` rule 1 and
/// section 4). It is one field of the stored record, so an array delivery and a stream delivery
/// read the same answer and cannot disagree about it.
enum class GCRegionExit : uint8_t {
    Value  = 0, // the exit yields one value
    Spread = 1, // the exit yields a run, whose elements the delivery hands out
};

struct GCRegion {
    GCRegionKind kind      = GCRegionKind::Root;
    GCRegionExit exit      = GCRegionExit::Value; // the kind of exit the region records
    uint16_t reserved1     = 0;
    uint32_t parent        = 0;               // the region it is in; 0 for the body
    gc_node_ref_t owner    = kInvalidNodeRef; // control regions: the PICK, LOOP or EACH node
    uint32_t index         = 0;               // Arm: which arm
    gc_node_ref_t result   = kInvalidNodeRef; // the node whose value the region yields, if any
    uint32_t portBegin     = 0; // its form ports: regionPorts[portBegin ..< +portCount]
    uint32_t portCount     = 0;
    uint32_t origin        = 0;               // source origin (0: none)
    uint32_t attrs         = 0;               // the tag set of the region (camel/core/node_attrs.h)
    GraphId inlineOf       = kInvalidGraphId; // Inline: the function whose body this is
    gc_node_ref_t callSite = kInvalidNodeRef; // Inline: the call it replaced; Arm: the call of the
                                              // graph that is the arm, until it is inlined
    // Inline: the name of that function as an interned symbol (`core::SymId`), taken when the body
    // was inlined. The function may be no graph of the program afterwards (nothing calls it any
    // more, so the reference tables do not name it), and a reader of the region -- a dump, a
    // debugger -- still says which function the body is a copy of. It also fills the four bytes
    // between `callSite` and the pointer after it, so that no byte of a region is padding: a region
    // is compared and hashed as the bytes it is (the content hash of a graph, `RewriteMemo`).
    uint32_t inlineName = 0;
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
    // How many order edges and sync edges the nodes' input runs hold in all
    // (GCGraph::orderInputsOf, syncInputsOf): the edges themselves are runs of the input table
    // beside the data edges.
    gc_cnt_t orderEdgeCount    = 0;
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
    /// The users a sync edge names: the statements written after `ref` in its `sync` block
    /// (docs/design/evaluation/evaluation.cn.md 2). Kept beside the input runs' groups because a
    /// sync edge is not a port.
    std::span<const gc_node_ref_t> sync(gc_node_ref_t ref) const { return group(ref, 2); }
    /// The users an order edge names: the nodes `ref` must run before when both run, along an edge
    /// that carries no "used". Its own group of the users, beside the port groups.
    std::span<const gc_node_ref_t> order(gc_node_ref_t ref) const { return group(ref, 3); }

  private:
    std::span<const gc_node_ref_t> group(gc_node_ref_t ref, size_t kind) const {
        const size_t at = static_cast<size_t>(ref) * kGroups + kind;
        return {users_.data() + begins_[at], begins_[at + 1] - begins_[at]};
    }

    static constexpr size_t kGroups = 4;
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
    const GCGraph *graph    = nullptr;
    std::string_view reason = {};

    bool hasGraph() const { return graph != nullptr; }
    /// `graph=<id>`, or `none reason=<why>`.
    std::string describe() const;
};

/// The graph a function value names, as far as it is still there. It lives in the graph space,
/// which Count mode marks from the graph-space roots: a function value a static area holds is a
/// pool constant and is not a root by itself, so a target that only the value names can be swept
/// while the value is still in the static area. `GCGraphManager` roots the values held outside the
/// pools (collectExternalValueRoots) and marks the closure they reach; a value that did not escape
/// has its target rooted by whoever still holds the graph that owns the static area, and a reader
/// that would dereference the target asks here first. A target that is gone reads as absent; the
/// value keeps what it named.
struct GCStaticFunctionTarget {
    const GCGraph *graph = nullptr;
    GraphId id           = kInvalidGraphId;
};

GCStaticFunctionTarget staticFunctionTargetOf(const ::Function &value);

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
    /// Whether `name` can be traced to one place in the source (the view's
    /// `GraphView::nameComesFromSource`): false for a name the compiler made up because no source
    /// named the code, and for a name derived from one. A cold fact of the graph, set where the
    /// name is set; a graph with no name answers true.
    bool nameComesFromSource() const;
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
    /// The pass of the pipeline that made this version; empty for a graph built from source or read
    /// from a unit body. It is cold provenance beside `valueMoves`: a reader names which pass
    /// changed a graph along the version chain, and a graph whose revision did not move keeps the
    /// pass that last changed it.
    std::string_view passName() const;
    /// Records `pass` as the pass that made this version. The pipeline's own call, made on every
    /// graph whose content a pass changed (`pass.cpp`); no edit interface sets it.
    void setProvenancePass(std::string pass);
    /// The values the edits that made this version moved, in edit order, `(from, to)`: `to` carries
    /// what `from` computed, and a `to` of kInvalidNodeRef says the edit erased the value and
    /// nothing carries it (the rewrite record of
    /// `docs/internals/graph-store.cn.md` 2). `from` is the id the old node had in
    /// the draft that made this version -- this graph no longer has that node, so it has no other
    /// name for it -- and `to` is this graph's own reference. Empty for a graph no edit made. Cold
    /// debug data: it is a record of how the version came to be, not a column of the graph.
    std::span<const std::pair<gc_node_ref_t, gc_node_ref_t>> valueMoves() const;
    camel::core::type::FunctionType *funcType() const;
    const camel::core::type::TupleType *runtimeDataType() const;
    const camel::core::type::TupleType *staticDataType() const;
    const camel::core::type::TupleType *closureType() const;
    /// The tuple type of the closure a function value of this graph holds: `closureType()` when the
    /// graph states one, otherwise the tuple of the types of its closure ports (`closureNodes`),
    /// which is the layout a BIND of this graph fills. Made once, on the first ask.
    const camel::core::type::TupleType *closureTupleType() const;
    bool hasFrameLayout() const;
    size_t frameSize() const;
    /// The frame's view of this graph, the record a frame holds instead of the graph
    /// (camel/core/frame_layout.h): the same two tuple types, the frame size, the static area
    /// and the graph's name, in one plain object the collector never moves. The record is made with
    /// the graph and freed with it.
    const FrameLayout *frameLayout() const { return frameLayout_; }
    bool isMacro() const;
    /// The semantic body of an `#impl` function (kGraphFlagImplBody): an ordinary call of the
    /// function is a call of its kernel operator, and this graph is what an expansion reads
    /// (design principles 8.8).
    bool isImplBody() const { return (flags_ & kGraphFlagImplBody) != 0; }
    /// The part of a rule declaration this graph is (kGraphFlagRuleSideMask); `None` for every
    /// graph a program wrote, whatever its name.
    GraphRuleSide ruleSide() const {
        return static_cast<GraphRuleSide>(
            (flags_ & kGraphFlagRuleSideMask) >> kGraphFlagRuleSideShift);
    }
    /// The kernel the semantic body of an `#impl` function implements (design principles 8.8):
    /// the operator URI a direct call of the function is compiled to, empty for every other
    /// graph. A consumer that must see inside the function (autodiff, fusion, export, a rule)
    /// finds the body from the OPER at a call site through it, instead of the kernel's own
    /// derivative or lowering rule, which is execution and not meaning.
    const std::string &implKernelUri() const;
    /// The facts of the declaration this graph is (design principles 9.2): the interned attribute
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
    /// The graph this one is written in, invalid for a root graph. Cold derivation data (the
    /// debug record), not graph content.
    GraphId outerGraphId() const;
    /// The graph's revision (graph facts, camel/facts/facts.h): a process-wide number. A
    /// commit keeps it for a graph it did not change and gives a new one to a graph a pass edited
    /// into different content. It says nothing about the graphs this one refers to
    /// (closureRevision in reachable.h does). Equal revisions of one GraphId mean equal content.
    uint64_t revision() const { return revision_; }
    /// The function this graph is a type-only specialization of, or was derived from a
    /// specialization of (std::opt's recursion bound counts them): the first function in the
    /// chain that is not one itself. kInvalidGraphId for a graph that has no such ancestor. Cold
    /// derivation data, not graph content.
    GraphId typeSpecializationRoot() const;
    /// GCGraphFlag bits.
    uint8_t flags() const { return flags_; }
    /// What the graph does with a fault that reaches its exit (design principles 3.6,
    /// GraphExitBehavior): the two bits of the graph's flags, no second field.
    GraphExitBehavior exitBehavior() const {
        return static_cast<GraphExitBehavior>(
            (flags_ & kGraphFlagExitBehaviorMask) >> kGraphFlagExitBehaviorShift);
    }
    /// The executable state (graph store design 3.7): every value has exactly one writing.
    bool executable() const { return (flags_ & kGraphFlagHasWritings) == 0; }
    /// The graph was made by a commit that recorded made graphs (kGraphFlagMadeByPass): the record
    /// a pass boundary reads beside the ids of the graphs a pass was given. It is the graph value's
    /// own, so the copy an encode makes carries it.
    bool madeByPass() const { return (flags_ & kGraphFlagMadeByPass) != 0; }
    /// Records the graph as one a commit made (kGraphFlagMadeByPass). The graph space's own call --
    /// `Program::bindOwn`, `Program::bindTaken(..., made)` and a session's made-graph note -- and
    /// no edit interface sets it.
    void recordMadeByPass() { flags_ = static_cast<uint8_t>(flags_ | kGraphFlagMadeByPass); }
    /// The equivalences between the nodes of the graph: empty in the executable state.
    std::span<const WritingUnion> writings() const {
        return {nativePayload_.writings, nativePayload_.writingCount};
    }
    bool isRoot() const;
    ::Tuple *staticArea() const { return staticArea_; }

    /// The reference table: each reference this graph makes, once each (see the file comment).
    /// An entry with a name is by name and holds no graph; an entry without a name is by value and
    /// holds the target graph itself -- the graph this one is built to name. By-name entries are
    /// resolved through the environment tables (Program::calleeOf).
    std::span<GCGraph *const> refs() const { return {refs_, refCount_}; }
    /// The by-name entries of the reference table, aligned with refs(): the encoded key of the
    /// entry as an interned symbol, or kEmptySym for a by-value entry.
    std::span<const camel::core::SymId> refNames() const { return {refNames_, refCount_}; }
    camel::core::SymId refName(size_t index) const { return refNames_[index]; }
    bool isNamedRef(size_t index) const { return refNames_[index] != camel::core::kEmptySym; }
    /// The roles of entry `index` of the reference table (GCGraphRefRole bits).
    uint8_t refRoles(size_t index) const { return refRoles_[index]; }
    /// Visits every name this graph reads through its environment table: a by-name callee, a
    /// by-name function value of its static area and a by-name rule entry all are entries of the
    /// reference table with a name. One place answers "which names does this graph resolve", so a
    /// reader that follows names (the import links of the table the graph reads in, a walk over
    /// the graphs it names, a re-encode closure) asks this and not the nodes alone: a by-name
    /// function value is no node's callee, and a rule is no node's callee either. The visitor
    /// receives the encoded key.
    template <typename Visitor> void forEachNamedReference(Visitor &&visit) const {
        for (gc_cnt_t i = 0; i < refCount_; ++i) {
            if (refNames_[i] != camel::core::kEmptySym) {
                visit(refNames_[i]);
            }
        }
    }
    /// True when a function constant of the static area names a graph (kGraphRefStatic).
    bool hasStaticGraphRefs() const {
        for (gc_cnt_t i = 0; i < refCount_; ++i) {
            if (refRoles_[i] & kGraphRefStatic) {
                return true;
            }
        }
        return false;
    }
    /// The entries of the reference table with role `role`, in table order: the by-value entries,
    /// each as the graph it holds.
    std::vector<GCGraph *> refsWithRole(uint8_t role) const;
    /// The graphs called directly, written inside this one, referred to by a function
    /// constant, and named by a declaration tag of the graph (a derivative rule): views of the
    /// reference table by role.
    std::vector<GCGraph *> dependencies() const { return refsWithRole(kGraphRefCallee); }
    /// The graphs written inside this one (a lambda, a branch arm, a declaration the module keeps),
    /// in the order the graph was built with them. Cold derivation data: the reference table holds
    /// the same graphs by value with no role, and this list is the graph's own answer to "which
    /// graphs does it hold", not a role read off a reference.
    std::vector<GraphId> subGraphs() const;
    std::vector<GCGraph *> staticGraphRefs() const { return refsWithRole(kGraphRefStatic); }
    /// The graphs a declaration tag of this graph names (`kGraphRefRule`), held by value: a rule
    /// whose argument is a declaration the environment tables name is a by-name entry and holds no
    /// graph here, so a reader that resolves the rule asks `Program::ruleGraphs(graph)` -- the
    /// table answers the name, the same answer a by-name direct call gets.
    std::vector<GCGraph *> ruleGraphs() const { return refsWithRole(kGraphRefRule); }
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
    /// The graph this one was derived from, and kInvalidGraphId for a graph that was not derived:
    /// the graph model's `lineage`. `jvp` writes it on every graph it builds from a primal, so a
    /// transform looking at a call of a lifted graph can reach the function the call meant without
    /// guessing from the name. Cold derivation data, not a reference role.
    GraphId lineage() const;
    /// The graphs this one was lifted from, in the order they were written (the lineage list the
    /// reference table no longer carries as a role).
    std::vector<GraphId> lineageRefs() const;
    std::span<const slot_t> staticSlots() const;
    /// Visits each top-level static slot that holds a heap value (a traced type, not a reference,
    /// not an empty slot): the graph's own static data, whether the pool owns its count or a
    /// compiler unit made it. Every frame of the graph borrows this area, so a reader that hands
    /// the graph to other tasks reads this whole set. A value nested in another is reached through
    /// the outer one.
    void forEachStaticValue(
        const std::function<void(camel::core::rtdata::Object *, const camel::core::type::Type *)>
            &visit) const;
    /// Visits each top-level static slot whose counted heap value this graph's pool owns: the
    /// graph's release gives those counts back and nothing else. The same filter
    /// `forEachStaticValue` uses over the area, with the ownership bit `poolOwnsCounts_` on top.
    void forEachPooledConstant(
        const std::function<void(camel::core::rtdata::Object *, const camel::core::type::Type *)>
            &visit) const;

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
    /// FUNC/BIND node `ref`: the callee by value (invalid when the node names none, is not a
    /// FUNC/BIND node, or its reference entry is by name).
    GraphId calleeIdOf(gc_node_ref_t ref) const;
    /// FUNC/BIND node `ref`: the callee by value, the graph the reference entry holds; nullptr
    /// when the node names none, is not a FUNC/BIND node, or its reference entry is by name.
    const GCGraph *calleeGraphOf(gc_node_ref_t ref) const;
    /// FUNC/BIND node `ref`: the callee by name, the encoded environment-table key as an interned
    /// symbol; kEmptySym when the node names none or names by value.
    camel::core::SymId calleeNameOf(gc_node_ref_t ref) const;
    /// The graph a function constant of the static area names, with the reason when it names none.
    ///
    /// `calleeGraphOf` answers for a FUNC/BIND node -- a call written by name. A function value
    /// kept in a `let` or passed as an argument arrives as a DATA node holding a static function,
    /// and this is the one entry that turns such a value into a graph. It refuses rather than
    /// guesses, and the reason says which check refused: a static slot is never read as an id. The
    /// node has to be a DATA node of function type (`not-a-data-node`, `no-static-slot`,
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
            .batched   = body->batched != 0};
    }
    /// The two bounds of the interval a loop iterates (LoopIterableForm::Interval), the first
    /// bound first: the pair of integers the front end built for `a..b`, whose components 0 and 1
    /// are the bounds (a construction whose template is the static pair). Nothing when
    /// `ref` is not such a pair. The interval's value in any other position is an `int[]`
    /// (design principles 6.2), not this pair.
    std::optional<std::pair<gc_node_ref_t, gc_node_ref_t>>
    intervalBoundsOf(gc_node_ref_t ref) const;
    /// The two integers of the interval pair `intervalBoundsOf` reads, when a pass wrote that pair
    /// as the constant holding the same two values instead of the construction that builds it: the
    /// pair is the value, not the form, so a loop's bounds are read the same from either. The first
    /// bound first. Nothing when `ref` is not such a constant.
    std::optional<std::pair<int64_t, int64_t>> intervalPairValuesOf(gc_node_ref_t ref) const;

    /// The payload of node `ref` as a `Body` (see the payload structs above). The node must
    /// have one: every node of the kinds FUNC, CALL, PICK, OPER and LOOP does.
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
     * the nodes it consumes (Norm, then With, in order), its order and sync predecessors, and its
     * payload. Two versions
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
        return n ? inputRun(ref, n->inBegin, n->withBegin()) : std::span<const gc_node_ref_t>();
    }
    std::span<const gc_node_ref_t> withInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        return n ? inputRun(ref, n->withBegin(), n->syncBegin()) : std::span<const gc_node_ref_t>();
    }
    /// The sync predecessors of `ref`, in the order they are stored (by node number): the
    /// statements before it in its `sync` block, whose "used" reaches it.
    std::span<const gc_node_ref_t> syncInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        return n ? inputRun(ref, n->syncBegin(), n->orderBegin())
                 : std::span<const gc_node_ref_t>();
    }
    /// The order predecessors of `ref`, by node number: the nodes that must run before it when
    /// both run, along an edge that carries no "used".
    std::span<const gc_node_ref_t> orderInputsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        return n ? inputRun(ref, n->orderBegin(), inputRunEnd(ref))
                 : std::span<const gc_node_ref_t>();
    }
    /// The nodes `ref` runs after when both run, in node order: its sync predecessors -- the
    /// statements before it in its `sync` block, an edge that carries "used" -- and its order
    /// predecessors, the edge that orders and uses nothing. Those are the two runs of the input
    /// table that order a node (`syncBegin .. orderBegin` and `orderBegin .. inputRunEnd`), and a
    /// reader that only needs "what has to run before this one" asks this instead of the two, so
    /// which kinds of edge there are stays enumerated here. It still has to know that a sync edge
    /// makes the statement before it run and an order edge does not: the list mixes the two.
    std::vector<gc_node_ref_t> runsAfterOf(gc_node_ref_t ref) const {
        const std::span<const gc_node_ref_t> sync  = syncInputsOf(ref);
        const std::span<const gc_node_ref_t> order = orderInputsOf(ref);
        std::vector<gc_node_ref_t> after(sync.size() + order.size());
        std::merge(sync.begin(), sync.end(), order.begin(), order.end(), after.begin());
        return after;
    }

    /// What `ref` waits for and is therefore used with: its sync predecessors, as a list
    /// (`GraphDraft::waitInputsOf`). An order edge orders and uses nothing.
    std::vector<gc_node_ref_t> waitInputsOf(gc_node_ref_t ref) const {
        std::vector<gc_node_ref_t> waits;
        for (const gc_node_ref_t pred : syncInputsOf(ref)) {
            waits.push_back(pred);
        }
        return waits;
    }
    /// The nodes that wait for `ref`: its sync users, as a list.
    std::vector<gc_node_ref_t> waitUsersOf(gc_node_ref_t ref) const {
        return std::vector<gc_node_ref_t>(uses().sync(ref).begin(), uses().sync(ref).end());
    }

    /// The ports of the one data edge kind, in port order: every normal-role port, then the
    /// context-role ones (docs/design/graph-model/model.cn.md 5.1). The run is one piece of the
    /// input table -- `inBegin .. withBegin` are the normal ports and `withBegin .. syncBegin` the
    /// context ones -- so the whole list is `inBegin .. syncBegin`.
    std::span<const gc_node_ref_t> dataPortsOf(gc_node_ref_t ref) const {
        const GCNode *n = node(ref);
        if (!n) {
            return {};
        }
        return inputRun(ref, n->inBegin, n->syncBegin());
    }
    /// The role of the port at `port` of `dataPortsOf(ref)`.
    PortRole portRoleOf(gc_node_ref_t ref, size_t port) const {
        const GCNode *n = node(ref);
        if (!n) {
            return PortRole::Normal;
        }
        const size_t normalPorts = static_cast<size_t>(n->withOff);
        return port < normalPorts ? PortRole::Normal : PortRole::Context;
    }

    /// How many order edges the graph has in all (the sum of the nodes' order groups), and how many
    /// sync edges.
    size_t orderEdgeCount() const { return nativePayload_.orderEdgeCount; }
    size_t syncEdgeCount() const { return nativePayload_.syncEdgeCount; }
    /// True when some node of the graph is ordered by an order edge, or is a statement of a `sync`
    /// block after the first.
    bool hasOrderEdges() const { return nativePayload_.orderEdgeCount != 0; }
    bool hasSyncEdges() const { return nativePayload_.syncEdgeCount != 0; }

    /// The users of every node, built the first time it is asked for and kept with the graph
    /// (the frozen block stores each edge once, as an input). Thread-safe.
    const GCUseIndex &uses() const;
    /// How to run this version: the order of its nodes, its branches and calls (exec_plan.h).
    /// The plan is a fact of the module that reads it (`std.execPlan`), so this asks the fact
    /// store through `execPlanOf` and keeps nothing of its own: the graph has no field for a
    /// plan, and a reader that finds no kind is told so rather than given a plan computed here.
    /// The answer is a holder, not a reference into the fact slot: another worker may replace
    /// and release the published plan while this one is running, so the caller keeps this share
    /// for as long as it reads the plan. Thread-safe.
    std::shared_ptr<const ExecPlan> execPlan() const;
    std::span<const gc_node_ref_t> normOutputsOf(gc_node_ref_t ref) const;
    std::span<const gc_node_ref_t> withOutputsOf(gc_node_ref_t ref) const;

    std::span<const gc_node_ref_t> normPorts() const;
    std::span<const gc_node_ref_t> withPorts() const;
    std::span<const gc_node_ref_t> closureNodes() const;
    /// The number of arms of the PICK `pickRef` (0 for another node).
    gc_cnt_t armCountOf(gc_node_ref_t pickRef) const;
    /// The frame slot in which a run keeps the arm each branch took, per branch (by node reference,
    /// in node order). They are the last slots of the frame, one per branch: the frame is the
    /// graph's, but which arm ran is state of a run, so no node's payload names its slot.
    std::vector<std::pair<gc_node_ref_t, gc_slot_idx_t>> branchChoiceSlots() const;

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

    ~GCGraph() override;
    /// The face this graph is read through (`camel/graph/graph.h`): the frozen adapter, made on the
    /// first call and kept here, so a reader holding a `const Graph *` can walk back to the view.
    const camel::graph::GraphView &view() const override;
    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;
    /// The closure programs of this version, one per environment table. Null until the first
    /// function value of this version is run; the context's closure cache owns the entries and
    /// installs this pointer, and the version traces what it names.
    ClosurePrograms *closurePrograms() const {
        return closurePrograms_.load(std::memory_order_acquire);
    }
    void installClosurePrograms(ClosurePrograms *programs) {
        closurePrograms_.store(programs, std::memory_order_release);
    }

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

    /// Where the input run of `ref` ends: at the next record's first input in the chunk, or at the
    /// end of the chunk's table for the last record of it.
    gc_off_t inputRunEnd(gc_node_ref_t ref) const {
        const GCNodeChunk &chunk = chunkOf(ref);
        const size_t at          = ref & (kNodeChunkNodes - 1);
        return at + 1 < chunk.nodeCount ? chunk.nodes()[at + 1].inBegin
                                        : static_cast<gc_off_t>(chunk.edgeCount);
    }

    GCGraph(
        GraphId id, const GCGraphDerivation &derivation, GCGraphDebugRecord *debugRecord,
        camel::core::type::FunctionType *funcType, camel::core::type::TupleType *runtimeDataType,
        camel::core::type::TupleType *staticDataType, camel::core::type::TupleType *closureType,
        GraphId outerGraph, GCGraph **refs, uint8_t *refRoles, camel::core::SymId *refNames,
        gc_cnt_t refCount, const GCGraphNativePayload &payload, ::Tuple *staticArea);

    GraphId id_                                = kInvalidGraphId;
    uint8_t flags_                             = 0;               // see flags()
    /// Whether this graph's constant pool holds the counts of the heap values in its static
    /// slots (`GCGraphDerivation::poolOwnsCounts`): `~GCGraph` gives them back. It shares the
    /// word the flag byte sits in, so the graph's arena size does not grow for it.
    bool poolOwnsCounts_                           = false;
    GCGraphDebugRecord *debug_                 = nullptr;
    camel::core::type::FunctionType *funcType_ = nullptr;
    camel::core::type::TupleType *runtimeDataType_ = nullptr;
    camel::core::type::TupleType *staticDataType_  = nullptr;
    camel::core::type::TupleType *closureType_     = nullptr;
    mutable std::atomic<const camel::core::type::TupleType *> closureTupleCache_{nullptr};

    uint64_t revision_                             = 0; // see revision()
    GCGraph **refs_                                = nullptr;
    uint8_t *refRoles_                             = nullptr;
    camel::core::SymId *refNames_                  = nullptr;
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
    /// The closure programs of this version, built on the first ask. The context's cache owns the
    /// entries; the graph only names them so a reached version keeps its closure programs alive.
    std::atomic<ClosurePrograms *> closurePrograms_{nullptr};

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

/// The payload of the LOOP node `ref` of a frozen graph, as values.
inline GCLoopBody loopBodyOf(const GCGraph &graph, gc_node_ref_t ref) {
    return GCLoopBody{
        .kind            = graph.loopKindOf(ref),
        .iterableForm    = graph.loopIterableFormOf(ref),
        .collectionCount = graph.loopCollectionCountOf(ref),
    };
}

/// The Programs, graph versions and environment tables of a context (program.cpp). All live in the
/// graph space and are freed when nothing reaches them: a graph version when no live Program or
/// function value holds it, a Program when no root, no function value and no Program that copies it
/// names it, a table when no Program's transition index and no function value carries it.
///
/// What roots a Program: being the entry program of the context, a program a caller tracks as
/// detached (trackDetached), a program an explicit holder keeps (a handle of a published program,
/// an edit session, a C++ holder through ProgramHold, a call entered through it: pin and
/// rootForRun), and a program the pipeline made and has not yet settled (reserve ... settle). The
/// explicit holders are counted in the manager's rooted set: two holders of one program each say
/// so, and the program is a root until the last one lets go. Everything else is reached from those:
/// a Program traces its graphs and its two table indices, a graph its static values, a function
/// value its Program, its graph and its environment table, a table the graphs its entries name and
/// the tables its imports name.
///
/// A function value is also a root of the graph space by itself: without being traced from a root,
/// a value whose holders exceed the references the graph constant pools and the values those pools
/// reach is held outside the pool (`collectExternalFunctionRoots`) and roots the Program, graph and
/// table it reaches. That is the count-mode root rule; the whole rule is decided at one place only,
/// in the graph-space root tracer.
///
/// Two collections free what is unreached, and both mark through the heap, so that a function
/// value of a Program keeps it. Between passes (nothing runs) collect() has the heap marked
/// without sweeping it (GenerationalAllocatorWithGC::collectGraphSpace). While a program runs
/// the collector of run-time values does it with a major collection (sweepMarked). The manager
/// frees the Programs and graphs nothing marked, and the environment tables no Program or value
/// carries.
/// The floor of the graph-space collection (`--gc graph_mb <megabytes>`, default 64): the graph
/// space asks for a major collection when it holds this much more than it did after the last
/// one. Chosen by the command line before the first program exists; a manager made later reads
/// it. The size after the last collection replaces it once it is larger.
void setGraphCollectionFloorBytes(size_t bytes);

/// The ports of a graph in the order a call hands over its actual inputs: the ordinary ports, the
/// declared `with` ports, then the capture ports (`docs/design/graph-model/model.cn.md` 4; the
/// `FUNC` and `BIND` rows of the node table). A direct call passes the captures as its trailing
/// context arguments and a function value is their `BIND`, so one reading answers both.
template <typename Graph> size_t callPortCount(const Graph &graph) {
    return graph.normPorts().size() + graph.withPorts().size() + graph.closureNodes().size();
}

/// The `index`-th port in `callPortCount` order; `kInvalidNodeRef` past the last one.
template <typename Graph> gc_node_ref_t callPortAt(const Graph &graph, size_t index) {
    const auto normPorts = graph.normPorts();
    if (index < normPorts.size()) {
        return normPorts[index];
    }
    index -= normPorts.size();
    const auto withPorts = graph.withPorts();
    if (index < withPorts.size()) {
        return withPorts[index];
    }
    index -= withPorts.size();
    const auto closurePorts = graph.closureNodes();
    return index < closurePorts.size() ? closurePorts[index] : kInvalidNodeRef;
}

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

    /// A new, empty Program of the graph space, owned by the manager; the caller binds its graphs
    /// (Program::bind) while it builds them. A program reserved between runs is a root of the
    /// manager until settle(), when the pass is over.
    Program *reserve();
    /// A new, empty Program for the closure of one function value. It is not rooted by the
    /// manager: the graph version that is the closure's root reaches it through
    /// `GCGraph::updateRefs`, so it lives and dies with that version, not with a pass.
    Program *reserveClosure();
    /// Installs `program` as the entry program the module's load made: it is the first and only
    /// one, rooted for the life of the manager; a commit hands its caller a new program and does
    /// not replace this one.
    void adoptEntry(const Program *program);
    /// The entry program, nullptr when there is none.
    const Program *entry() const;

    /// Drops the entry program (and the manager's root of it).
    void clear();

    /// Keeps a private program alive until releaseDetached(): a function being exported, a pass's
    /// private program, or a program a commit returned to a caller that does not install it. Each
    /// program tracked here is a root of the manager.
    void trackDetached(const Program *program);
    /// Lets go of the tracked detached programs (and of the manager's roots of them).
    void releaseDetached();
    /// Ends the rooting the manager took of the programs reserved since the last settle: from here
    /// they live as long as a holder holds them. `keep`, the program the pipeline hands on, stays
    /// rooted by the manager until the next settle.
    void settle(const Program *keep = nullptr);
    /// Roots `program` while a call that was entered through it runs (and lets go of it).
    void rootForRun(const Program *program);
    void unrootForRun(const Program *program);
    /// While programs run, the explicit collection is off: the heap may hold their function
    /// values, which only the collector of run-time values sees.
    void enterRun() {
        std::lock_guard lock(mutex_);
        ++running_;
    }
    void leaveRun() {
        std::lock_guard lock(mutex_);
        --running_;
    }
    /// Frees a graph no program holds (a commit's encoding it did not need).
    void release(GCGraph *graph);
    /// The newest published (finished) program that holds this graph, nullptr when none does. A
    /// version a commit left unchanged is held by the program before it too, and names the graphs
    /// it calls by id: what it calls is what the program it is read in holds. This answers for a
    /// view of the latest program (a dump, the debugger); whoever runs or rewrites a graph has the
    /// program it was given.
    ///
    /// `graph` is the graph as a value, not a representation: the question is "which program holds
    /// this graph", and the answer is found by the identity the caller names (`Program::holds`), so
    /// a reader holding a `const graph::Graph *` -- the callee of a call, the anchor of a fact, the
    /// root a pass was handed -- asks once and does not learn which representation it has.
    ///
    /// A program not yet published does not take part: `reserve` registers it with the collector,
    /// and `publish` is what makes it an answer to this question, once its tables, graphs and root
    /// are complete. A draft therefore names no program, and a graph in both a committed program
    /// and an active draft answers the committed one.
    const Program *programOf(const camel::graph::Graph &graph) const;
    /// Makes a finished program an answer to `programOf` and `forEachProgram`. It is called once,
    /// when the program's tables, graphs and root are complete; after that the program is only
    /// read. A program that has not been published is still traced and swept (it was registered by
    /// `reserve`), but no reader finds it through the manager's query list.
    void publish(const Program *program);
    /// Makes a finished, read-only program readable to the facts store: an encoded transform
    /// group's program or a closure program. It is not committed and does not enter `programOf`.
    /// Facts about its graphs (their callees, sequence use, program summaries) must resolve in the
    /// program that holds them. A session's working copy is never marked. A program a pass runs
    /// on is marked for the length of the pass and forgotten when the pass is over
    /// (`forgetFactsProgram`); the registry of facts-visible programs has the same length before
    /// and after a pass.
    void noteFactsProgram(const Program *program);
    /// Takes the facts-readable mark back: the program is finished as a source of facts. The
    /// sweep frees it once nothing holds it.
    void forgetFactsProgram(const Program *program);
    /// The program a fact resolves for `graph`: the newest published program, encoded group or
    /// closure program that holds it. A draft or a session's working copy is skipped, so a
    /// committed graph copied into one still answers its committed program. When `valueTable` is
    /// given, the manager records the program that attached the table's set
    /// (`Program::setEnvTables`, `programOfEnvTable`): two program versions can hold the same graph
    /// while only the value's own program carries the table it was made with, so that owner answers
    /// when it is facts-visible and holds the graph -- a published program, a closure program, or
    /// the program a pass runs on while it runs. Only the graph-only answer is used when the owner
    /// is not facts-visible or does not hold the graph. The graph-only answer is the newest holder
    /// the manager indexed for that graph when the program became readable (`publish`,
    /// `noteFactsProgram`), in the order the programs became readable; no list of programs is
    /// walked for it. A graph the manager never indexed has no holder to name.
    const Program *
    programForFacts(const camel::graph::Graph &graph, const EnvTable *valueTable = nullptr) const;
    /// Visits every published program the manager holds, newest first, under one hold of the graph
    /// space's lock. `programOf` answers "which program holds this graph" for a caller that has the
    /// graph as a value; a reader that has only a face of it -- a `GraphView` from a dump or from
    /// the debugger -- asks the same question by handing each program to `Program::holds`, and
    /// this is how it reaches them. A callback and no container: a program is freed by the sweep,
    /// so a list handed out would be a list of pointers the caller cannot keep.
    template <typename Visit> void forEachProgram(Visit &&visit) const {
        std::lock_guard lock(mutex_);
        for (auto program = queryable_.rbegin(); program != queryable_.rend(); ++program) {
            visit(static_cast<const Program &>(**program));
        }
    }
    /// Keeps a program whose holder keeps it outside the heap alive: the definition graphs of
    /// operators, for as long as the context (camel/runtime/definitions.h), a handle of a published
    /// program (stdlib/graph/handle.h), and every program a C++ holder keeps across a safepoint,
    /// through the handle that says so (camel/runtime/graph.h#ProgramHold). A holder that is not in
    /// the heap is a holder the collector cannot see, so the holder says so here; `unpin` is what
    /// says it is done, and the next sweep frees the program if nothing else reaches it.
    ///
    /// A pin is one root of the manager's rooted set, counted per program: two holders of one
    /// program (a session's committed program and the context's own root) do not take each other's
    /// root away. `unpin` gives one root back; the program stays a root while any holder has one.
    ///
    /// This is not a nicety: a program the collector does not reach is a program whose graphs it
    /// does not trace, and a collection that falls in that window moves the values their static
    /// areas hold and leaves the old addresses in the slots. Measured under --gc-check poison on
    /// the two `modules.nn` cases: a reserved-but-unrooted draft group is a report, not a pass.
    void pin(const Program *program);
    /// The holder is done: one root of the program is given back. Frees nothing itself -- the
    /// sweep that follows does, so a pin/unpin pair inside one collection window never leaves a
    /// hole.
    void unpin(const Program *program);

    /// Registers an environment table set and its tables with the graph-space sweep: a set a
    /// Program attaches (`Program::setEnvTables`) is noted here, so the sweep can free the tables
    /// and the set nothing marks. The attaching program is recorded as the owner of the set, of
    /// its root table and of each of its tables: the tables name no program themselves, and this
    /// record is how a value's table names the program it was made in (`programForFacts`). The
    /// program's root table is the table its entry value reads its names in: the graph of the
    /// program's root is no entry of a module table, so the root table is recorded with the set
    /// rather than looked up among the others.
    void
    noteEnvTableSet(const EnvTableSet *tables, const EnvTable *rootTable, const Program *program);
    /// The table set the program `program` attached (`Program::setEnvTables`), or nullptr when it
    /// attached none or has been freed. This is the one record a Program reads its table set from.
    const EnvTableSet *envTableSetOf(const Program *program) const;
    /// The root table recorded for `program` with its table set, or nullptr.
    const EnvTable *envTableRootOf(const Program *program) const;
    /// Drops the table-set record of `program`: called when the program takes another program's
    /// place (an assigned copy attaches its own tables) or is freed.
    void forgetEnvTableAttachment(const Program *program);
    /// Traces the table set and root table `program` attached, as the program's own trace: the
    /// program holds no pointer to them itself, so this is called from `Program::updateRefs` and
    /// is how a program that no explicit root names (a closure program a graph version traces)
    /// keeps its tables alive. A program that attached none is left alone.
    void traceAttachedTables(
        const Program *program, const camel::core::rtdata::Object::RefRelocator &relocate);
    /// The program that attached `tables` (`Program::setEnvTables`), or nullptr when no program
    /// did. A set belongs to one program; the returned program may have been freed since the
    /// attach (the set outlives it), so a caller compares the pointer or asks the graph space
    /// before reading it.
    const Program *envTableSetOwner(const EnvTableSet *tables) const;
    /// The program that attached the set `table` is in, or nullptr when no program did. The table
    /// names no program of its own; the returned program may have been freed since the attach.
    const Program *programOfEnvTable(const EnvTable *table) const;

    /// The graph-space roots this manager owns: every program it roots (the entry program, the
    /// detached and provisional lists, the programs an explicit holder pinned), the environment
    /// tables a rooted Program reaches, and the function values held outside the graph pools
    /// (`collectExternalFunctionRoots`), with the closure they reach. The context registers this
    /// as its root tracer with the allocator (context.cpp). Both memory modes mark them: a value
    /// that is dead but not swept yet keeps its program one more cycle, and the next sweep frees
    /// both. The external-root rule is evaluated here, once per graph-space collection.
    void markRootPrograms(const camel::core::rtdata::Object::RefRelocator &relocate) const;

    /// A value held outside the graph constant pools that is a root of the graph space, with the
    /// type it is reached at (a container's `updateRefs` needs the layout it is traced with).
    struct ExternalRoot {
        const camel::core::rtdata::Object *object = nullptr;
        const camel::core::type::Type *type       = nullptr;
    };
    /// The values held outside the graph constant pools, under the one root rule of the graph
    /// space (docs/design/graph-model/storage.cn.md §7): walking from every graph's
    /// constant pool along the objects' own `updateRefs`, counting each reference edge a pool or a
    /// value the pools reach makes to a value, a candidate -- a value the pools reach, or any live
    /// function value of the counted heap -- is a root when its holders exceed the references the
    /// pools and the values they reach make to it. A Program, a graph and a table are not count
    /// candidates: they are rooted by their roots' reach and by the transitional indices a Program
    /// and a function value trace. The caller holds `mutex_`.
    std::vector<ExternalRoot> collectExternalValueRoots() const;

    /// Frees the Programs and graph versions nothing reaches, marking from the roots and the
    /// heap. Does nothing while a program runs.
    void collect();
    /// The collector of run-time values has marked what it reaches: frees the marked-not Programs
    /// and graph versions.
    void sweepMarked();

    /// Called by Program::bind for a program the manager owns, for a graph that is already built
    /// -- a graph's own id is written by its constructor, and `id` is the identity it is bound
    /// under. The manager books it so it frees it when nothing holds it, and tells the facts store
    /// its identity.
    void noteGraph(GCGraph *graph, GraphId id);
    /// Called for a graph a rewrite encoded but has not bound into a program: a graph version a
    /// session makes on the way (a specialization) is used by the drafts of the session before a
    /// commit binds it, or not at all. The collector knows it from here on, but does not free it
    /// until the pass settles, so that the session's work table can still reach it; a graph no
    /// program binds by then is freed like any other.
    void noteUnbound(GCGraph *graph);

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
    void unwatch(FreedGraphWatch *watch);
    std::vector<FreedGraphWatch *> watches_;
    /// A graph taken out of every manager table under `mutex_`; it is destroyed after that lock is
    /// given up.
    struct DetachedGraph {
        GCGraph *graph;
    };
    DetachedGraph detachGraphLocked(GCGraph *graph);
    static void freeDetachedGraph(DetachedGraph detached);
    void freeGraph(GCGraph *graph);
    static void freeProgram(Program *program);

    mutable std::recursive_mutex mutex_;
    std::vector<Program *> programs_;
    /// How many programs are marked facts-visible (`noteFactsProgram`): a pass registers its
    /// closure program and forgets it when the pass is over, so the count returns to what it was.
    size_t factsPrograms_ = 0;
    /// The programs `publish` made queryable, oldest first. `programs_` is what the collector
    /// traces and sweeps; this list is what a reader asks, and a program enters it only once its
    /// tables, graphs and root are complete. The sweep removes a dead program from both.
    std::vector<const Program *> queryable_;
    std::unordered_set<GCGraph *> graphs_;
    /// Graphs a rewrite encoded and did not bind yet (noteUnbound): the sweep leaves them alone
    /// until the pass settles, then they are freed unless a program holds them.
    std::unordered_set<GCGraph *> unbound_;
    const Program *entry_ = nullptr;
    /// The context's fact store (see setFactsStore). Not owned: the context outlives its manager.
    camel::facts::Store *factsStore_ = nullptr;
    /// The programs the manager itself roots: trackDetached takes one and releaseDetached gives it
    /// back.
    std::vector<const Program *> detached_;
    /// The programs the manager roots as reserved until settle(): reserve() takes one while a
    /// pipeline builds them, settle() gives back all but the one the pipeline hands on.
    std::vector<const Program *> provisional_;
    /// The explicit roots of the programs that are not in a list above: a handle of a published
    /// program, a holder through ProgramHold, a call entered through the program (rootForRun).
    /// Counted per program, so two holders of one program each say so and the program stays a root
    /// until the last one lets go.
    std::unordered_map<const Program *, uint32_t> rooted_;
    /// The environment tables and table sets a Program attached (noteEnvTableSet): the graph-space
    /// sweep frees the ones nothing marks. The owner maps record which program attached each set
    /// and table: a table names no program, and a value's table names the program it was made in
    /// through this record (`programForFacts`). A row stays while the set or table is alive: a
    /// freed program's row is no answer (`programForFacts` checks the space), and a row leaves
    /// with the set or table the sweep frees.
    std::unordered_set<const EnvTableSet *> envTableSets_;
    std::unordered_set<const EnvTable *> envTables_;
    std::unordered_map<const EnvTableSet *, const Program *> envTableSetOwners_;
    std::unordered_map<const EnvTable *, const Program *> envTableOwners_;
    /// The table set and root table each program attached: what `Program::envTables` and
    /// `Program::rootTable` read (one-line forwards to these rows). The set and its tables are
    /// graph-space objects; while the program is rooted (it is in `programs_`) the manager marks
    /// the set and its root table here, because a Program holds no table pointer of its own.
    mutable std::unordered_map<const Program *, const EnvTableSet *> envTableSetOfProgram_;
    mutable std::unordered_map<const Program *, const EnvTable *> envTableRootOfProgram_;
    /// Adds `program` to `queryable_` once; the caller holds `mutex_`.
    void publishLocked(const Program *program);
    /// The graphs that became readable (published or facts-visible) and the programs that hold
    /// them, oldest first: what a graph-only `programForFacts` asks instead of walking `programs_`.
    /// A program enters it once when it becomes readable; an entry whose program was freed is
    /// dropped from the row by the read that meets it, and a forgotten one is taken out. The
    /// entry records that the program held the graph when it became readable, and a reader still
    /// checks `holds` against the graph it was asked about. The rows are the manager's cache of
    /// that order: a read keeps them, it does not change what the manager answers.
    mutable std::unordered_map<const GCGraph *, std::vector<const Program *>> graphHolders_;
    /// Records `program` as a holder of every graph it holds, once; the caller holds `mutex_`.
    void indexHoldersLocked(const Program *program);
    /// Takes `program` out of every holder row; the caller holds `mutex_`.
    void unindexHoldersLocked(const Program *program);
    bool isRootedLocked(const Program *program) const;
    /// Frees an environment table set or table nothing marked: the destructor runs and the graph
    /// space gives the memory back.
    static void freeEnvTableSet(const EnvTableSet *tables);
    static void freeEnvTable(const EnvTable *table);
    int running_ = 0;
    /// The graph space is collected when it holds this much more than it did after the last
    /// collection (the floor, or its size then).
    size_t liveBytes_       = 0;
    size_t collectionFloor_ = size_t{64} << 20;
    void noteGrowth();
    void collectIfGrown();
    void noteSwept();
    /// Profile builds only: who holds the graphs a sweep leaves alive. Counted per root the manager
    /// keeps (the entry program, its detached and provisional holds) and for what no such root
    /// reaches, which only the heap or a graph hold does (a function value, a handle, a fact).
    void reportLiveVersionHolders() const;
};

/// A Program a holder in C++ keeps, and the root that keeping it takes.
///
/// The collector reaches a Program through the heap or through a root. A holder in C++ -- a draft
/// group's program, a session's committed program and its working copy, a pass's state -- is
/// neither, so it roots the program through this handle: the constructor pins the program
/// (GCGraphManager::pin, one explicit root of the manager) and the destructor lets go of it. A
/// program the collector does not reach is a program whose graphs it does not trace, and a
/// collection that falls in that window moves the values their static areas hold and leaves the
/// old addresses in the slots: measured under --gc-check poison on the two `modules.nn`
/// large-bytecode cases, a program held only by a C++ member is rc=134, and a
/// `--gc-stress safepoint=1,kind=minor` run without poison segfaults for the same reason.
///
/// This is the way a class member names a Program: `scripts/check-program-holders.mjs` reports
/// every other one (a bare `Program *`, a `shared_ptr<Program>`) unless the member declares at its
/// declaration which of four reasons it cannot or must not pin.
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
/// value it reads after the statements it waits for and changes nothing else (design principles
/// 3.1; graph model 4.1: a gate has exactly one data input and its waits are sync edges). The value
/// is the first ordinary input; a gate has no second data input, and the waits are its sync
/// predecessors (`gateWaitsOf`), never trailing ordinary inputs. Resolving a forwarded value
/// reference, emitting the draft payload and asking a node for its result type all read `front()`.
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

/// The statements a gate waits on: its sync predecessors. Empty when `ref` is not a gate, or a gate
/// that waits on nothing. A gate enters with exactly one data input; what orders it after other
/// statements is a sync edge (graph model 4.1, evaluation 6.9), not a second ordinary input.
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
    const auto sync = graph.syncInputsOf(ref);
    return std::vector<gc_node_ref_t>(sync.begin(), sync.end());
}

} // namespace camel::runtime
