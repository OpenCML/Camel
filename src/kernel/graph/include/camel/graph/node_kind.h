// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which kind a node is and which node a reference names: the vocabulary the questions `graph.h` and
 * `camel/graph/graph_placement.h` are asked in. The kinds themselves -- `GCNodeKind` -- are stated
 * in `camel/graph/stored_kinds.h`, with the graph model's values
 * (docs/design/graph-model/model.cn.md, section 4.1). The node reference itself -- `gc_node_ref_t`,
 * which names one node by its index, and its invalid value -- is the core's to state
 * (`camel/core/node_ref.h`): a core header asks about a node too. The rest of the vocabulary here
 * is the graph layer's: the namespace stays `camel::runtime` until a later rename
 * (docs/reference/modules.cn.md 4).
 *
 * These declarations live here rather than in `camel/runtime/graph.h` so a header that only names a
 * kind or a node id -- a table of node ids, a function that hands one on, a question asked about a
 * kind -- does not have to hold the frozen graph's layout. `graph.h` includes this header, so a
 * reader of the graph still gets the kinds; what it does not get is the reverse: this header knows
 * nothing of `GCGraph`.
 */

#pragma once

#include "camel/core/node_ref.h"
#include "camel/graph/stored_kinds.h"

#include <cstdint>
#include <iterator>
#include <string_view>

namespace camel::runtime {

using gc_slot_idx_t = int32_t;
using gc_data_idx_t = gc_slot_idx_t;
using gc_off_t      = uint32_t;
using gc_cnt_t      = uint32_t;

constexpr gc_off_t kInvalidOffset = static_cast<gc_off_t>(-1);

/**
 * What a kind answers about itself.
 *
 * A question asked per kind -- how much room a draft leaves above a node, whether a copy has to
 * rewrite references in a payload, whether a node can stand at the entry of an executable region,
 * what it adds to an effect summary, what its payload is made of, where its own faults come from,
 * whether it holds a place in the program's order -- is answered here, once, instead of by a switch
 * in each file that asks it. `kindFactsOf` is the one listing.
 *
 * The answers are the kind's *own*: what a node's regions run, and what the graph a function names
 * does, is asked of those regions and that graph -- by the effect walk, in one place -- and not of
 * the kind. A kind that owns a region carries the order where what it encloses does
 * (`CarriesOrder::WithRegion`, the answer `standsForRegion` states), and a structure's own fault is
 * "none": what faults is the computation in its regions.
 *
 * The answers are not independent, which is why a few kinds share one line: the growth slack is
 * what a rewrite can add to a node's payload before the node has to move (an operator, a branch and
 * a call carry the largest payloads), a kind whose payload carries references is one whose payload
 * a copy has to rewrite (a branch, a function, a binding, a loop, a call), and what a kind
 * contributes to an effect summary is a reading of its own (`EffectContribution`). Every kind the
 * enum names now has its own case, so a kind the table does not name answers the fallback
 * (`kUnlistedKindFacts`, stated below): the answer an unlisted kind got while the switch still had
 * a `default:`. No kind is unlisted today.
 */
/// What a node of a kind adds to an effect summary, as the effect walk reads it: which of the
/// walk's readings applies. Stated here rather than in `effects.h` because the walk asks it in two
/// places -- the summary of one node and the walk over a region -- and each of them keeps its own
/// recursion (one reuses the walk's cache and its recursion detection, the other starts a walk of
/// its own), so the kinds are the part they share and the recursion is the part they do not.
enum class EffectContribution : uint8_t {
    /// A value, a port, a branch, a binding, an each, a gate: what it runs is in the graph's own
    /// regions (the walk visits their nodes) or is nothing at all.
    None = 0,
    /// An operator: its record's clause, read at this node.
    Operator = 1,
    /// A call through a function value: the value's clause, and it may fault and may not end.
    Call = 2,
    /// A function: the summary of the graph the node names, which the caller walks its own way.
    Callee = 3,
    /// A loop: its condition, filter and body are regions of this graph, and what faults, or may
    /// not end, in a round is what they say; the walk visits them. The loop's own running adds its
    /// form and its space (camel/facts/loop_effect.h, `loopFormEffect`): a `while` has no bound
    /// to read
    /// and may not end; a `for` over an array or an interval ends with it; a `for` over a stream
    /// pulls an element a round, which runs the producer's body there, and the stream may fault
    /// and need not end.
    Loop = 4,
};

/// Where a node's own contribution to "may fault" comes from. Not a bool, because three of the five
/// answers are a question asked of another place: the operator's record, the graph a function
/// names. A loop's own answer is "nothing" -- the walk reads its body and condition, which are
/// regions of the same graph -- and so is a branch's: a kind that owns a region does not fault by
/// being that kind (design principles 3.6).
enum class OwnFault : uint8_t {
    /// The node itself cannot fault: a value, a port, a branch, a binding, a gate, an each, a dead
    /// place, and a loop (what faults is in its condition, filter and body, and in the producer
    /// its space pulls when the space is a stream).
    None = 0,
    /// An operator: its record's clause, read at this node.
    OperatorRecord = 1,
    /// A call, or a function node: the summary of the graph it reaches; unknown -> true.
    CalleeGraph = 2,
};

/// What a kind's payload is made of: the fixed-size record a frozen graph keeps for it, or nothing
/// for a kind that carries no payload. `bodyBytes` is that record's size; a draft may keep a
/// variable tail after it (an operator's boxed arguments), which is what `growthSlackBytes` leaves
/// room for and what `bodyBytes` does not count.
enum class NodeBody : uint8_t {
    /// No payload: a value, a port, a gate, a dead place.
    None = 0,
    /// `GCFuncRef`: the graph a function or a binding names.
    FuncRef = 1,
    /// `GCCallBody`: how a call through a function value calls.
    CallBody = 2,
    /// `GCOperBody`: which operator, and the signature the call took.
    OperBody = 3,
    /// `GCPickBody`: how many arms.
    PickBody = 4,
    /// `GCLoopRef`: its form, its collection slots, where its elements come from.
    LoopRef = 5,
    /// `GCEachRef`: its join and the space's form. The rounds have no order among them, so the
    /// record keeps no byte saying they do.
    EachRef = 6,
};

/// Where a node's content lives: what a reading of "is this the same node" compares. Four answers,
/// because a kind's payload is one of three things -- bytes, a value in the static area, a place in
/// a signature -- or nothing.
///
/// `PayloadBytes` is the common answer and it is the narrow one: two implementations of a content
/// identity disagree today on what a payload's *reference* resolves to (a callee's content or its
/// name), so the table states the part they share and the disagreement is recorded where the
/// readers are (`block_form.cpp`, `graph_hash.cpp`); the readers are not switched to this column
/// until the question is decided.
enum class ContentIdentity : uint8_t {
    /// Nothing of its own: a gate, a dead place.
    None = 0,
    /// The payload's bytes.
    PayloadBytes = 1,
    /// The constant in the static area (a `Data` node's value; a `Data` node with a runtime value
    /// has none).
    StaticSlot = 2,
    /// Its place among the signature's parameters (a `Port`).
    ParamPosition = 3,
};

/// Which regions of its own graph a kind owns: the ones a walk enters from this node.
enum class OwnedRegions : uint8_t {
    None = 0,
    /// A branch's arms.
    Arms = 1,
    /// A loop's body and condition, an each's body and (when a comprehension wrote one) condition.
    BodyAndCondition = 2,
    /// A join's segment regions, in the order the join states them.
    Segments = 3,
};

/// How a node writes its arguments in place.
enum class WritesArguments : uint8_t {
    None = 0,
    /// An operator: its record's declaration (`writesOperand`).
    OperatorDeclaration = 1,
    /// A function node: the `var` parameters of the graph it names.
    CalleeVarParam = 2,
    /// A loop: its `with` inputs are captures, and a capture is written.
    Capture = 3,
    /// A call: the `var` parameter of the function type it carries.
    CalleeType = 4,
};

/// Where a node's resource answer lives (`resources.cpp`'s `accessesOf`).
enum class ResourceAnswer : uint8_t {
    None = 0,
    /// An operator: its record's declaration.
    OperatorDeclaration = 1,
    /// A function node: the callee's signature, or its footprint.
    CalleeSignature = 2,
    /// A call or a loop: the node's own walk.
    OwnWalk = 3,
};

/// Whether a node holds a place in the program's order -- whether the sync chain carries it. The
/// kinds that own a region answer the way `standsForRegion` states it: a structure carries the
/// order where what it encloses does (`is_chain_statement`, `draft.cpp`; `carriesOrdering` answered
/// unconditionally, which the same reading corrected). Two kinds answer from outside the table: an
/// operator's answer is its clause (`core.arrangeable` beside `mayBeRecomputed`), which is what
/// `FactLayer` says -- not `false`; and a direct call's answer is its callee's (`Callee`), the
/// declaration's effect or a chain statement in the callee's body. A call of a callee whose body
/// holds no chain statement and whose declaration names no effect is a value a pass may arrange
/// freely; a reader that cannot see the callee answers `true`, the conservative reading.
enum class CarriesOrder : uint8_t {
    Never      = 0,
    Always     = 1,
    WithRegion = 2,
    FactLayer  = 3,
    /// The answer is the callee's: `is_chain_statement` follows the graph the call names, with the
    /// `Program` the reader holds (`graph_placement.h`, `ChainStatementWalk`); with no callee the
    /// call carries the order, since nothing says the body is free.
    Callee = 4,
};

struct KindFacts {
    /// The bytes a draft keeps spare above a node of this kind, so a rewrite can grow the payload
    /// without moving the node.
    uint8_t growthSlackBytes = 12;
    /// Whether a copy of a node of this kind has to rewrite the references in its payload: each one
    /// names a node of the graph the node came from.
    bool payloadCarriesReferences = false;
    /// Whether a node of this kind can stand at the entry of a region a walk may start from: a
    /// value
    /// (`Data`, `Port`) computes nothing, so a walk that starts at one would run what reads it.
    bool isExecutableEntry = true;
    /// What the node adds to an effect summary (`EffectContribution`).
    EffectContribution effect = EffectContribution::None;
    /// The word a reading prints for this kind on one line (`writings.cpp`'s node text). Empty for
    /// a kind that prints none: an each has no word today, as it had none while that text's switch
    /// kept its own list -- adding one would change output, so it stays a gap and not a quiet fix.
    const char *displayName = "";
    /// Whether one evaluation of a node of this kind gives one result a program can leave unused:
    /// an operator, a function call (direct or through a value) and a branch's chosen arm give one
    /// value, so an unused `T!` of them is a value nothing takes. A value and a port are handed
    /// over and a bind and a gate hand a value on without evaluating; a dead place has no result. A
    /// loop, an each and a join give the sequence or stream of their rounds or segments and not one
    /// result (language rules 6.8.6, 6.8.7 and 7.3.1): the fallible nodes inside them are their own
    /// nodes, which the same check visits.
    bool producesOneEvaluationResult = false;

    /// The payload's fixed body (`NodeBody`), and its size in bytes. A kind with no payload answers
    /// `None` and 0; a kind whose payload a draft may extend past the record answers the record's
    /// size here and leaves the tail to `growthSlackBytes`.
    NodeBody body     = NodeBody::None;
    uint8_t bodyBytes = 0;
    /// Where the node's content lives (`ContentIdentity`).
    ContentIdentity identity = ContentIdentity::None;
    /// Which regions of its own graph the kind owns (`OwnedRegions`).
    OwnedRegions ownedRegions = OwnedRegions::None;

    /// How the node writes its arguments in place (`WritesArguments`).
    WritesArguments writesArgumentsBy = WritesArguments::None;
    /// Where the node's resource answer lives (`ResourceAnswer`).
    ResourceAnswer resourceAnswerIn = ResourceAnswer::None;
    /// Whether the node holds a place in the program's order (`CarriesOrder`).
    CarriesOrder carriesOrder = CarriesOrder::Never;

    /// Every column at once: the rows are pinned whole (static_assert below), so a changed answer
    /// is a changed line rather than a comparison a reader has to assemble field by field. The
    /// display name is compared as text, not by pointer: a defaulted comparison compares where the
    /// literal happens to live, which constant evaluation refuses, and the whole-row assertions
    /// below would then not be constant expressions at all.
    constexpr bool operator==(const KindFacts &other) const {
        return growthSlackBytes == other.growthSlackBytes &&
               payloadCarriesReferences == other.payloadCarriesReferences &&
               isExecutableEntry == other.isExecutableEntry && effect == other.effect &&
               std::string_view(displayName) == std::string_view(other.displayName) &&
               producesOneEvaluationResult == other.producesOneEvaluationResult &&
               body == other.body && bodyBytes == other.bodyBytes && identity == other.identity &&
               ownedRegions == other.ownedRegions && writesArgumentsBy == other.writesArgumentsBy &&
               resourceAnswerIn == other.resourceAnswerIn && carriesOrder == other.carriesOrder;
    }
};

/// The answer for a kind the enum names but the table does not: the one the switch's `default:`
/// gave. Kept so that adding a kind without a line above does not silently change an answer it
/// would otherwise share with `Each`, `Gate` and `Dead`.
inline constexpr KindFacts kUnlistedKindFacts{
    12,
    false,
    true,
    EffectContribution::None,
    "",
    false,
    NodeBody::None,
    0,
    ContentIdentity::None,
    OwnedRegions::None,
    WritesArguments::None,
    ResourceAnswer::None,
    CarriesOrder::Never};

/// The facts of `kind`, one listing (`KindFacts`). The switch has no `default:`: every kind the
/// enum names is a case of its own, so the compiler warns (`-Wswitch`) when a new kind arrives
/// without an answer here -- the protection a `default:` would otherwise take away.
constexpr KindFacts kindFactsOf(GCNodeKind kind) {
    switch (kind) {
    case GCNodeKind::Data:
        // A value: no payload to grow, no reference to rewrite, not a place a walk starts from, and
        // nothing of its own to add to an effect summary. Its content is its constant, and its type
        // is the refinement of it. A value is not an evaluation.
        return KindFacts{
            0,
            false,
            false,
            EffectContribution::None,
            "data",
            false,
            NodeBody::None,
            0,
            ContentIdentity::StaticSlot,
            OwnedRegions::None,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::Never};
    case GCNodeKind::Port:
        // A parameter: its content is its place in the signature. It is handed a value and
        // evaluates nothing.
        return KindFacts{
            0,
            false,
            false,
            EffectContribution::None,
            "port",
            false,
            NodeBody::None,
            0,
            ContentIdentity::ParamPosition,
            OwnedRegions::None,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::Never};
    case GCNodeKind::Oper:
        // The operator and its boxed arguments are the payload; a 24-byte slack is what a rewrite
        // adds without moving it. Its effect is the operator's own clause, and so are its own
        // faults and its answer about the order -- three questions the record answers, not the
        // kind (hence `FactLayer`, not a bool). Its evaluation gives one result.
        return KindFacts{
            24,
            false,
            true,
            EffectContribution::Operator,
            "oper",
            true,
            NodeBody::OperBody,
            16,
            ContentIdentity::PayloadBytes,
            OwnedRegions::None,
            WritesArguments::OperatorDeclaration,
            ResourceAnswer::OperatorDeclaration,
            CarriesOrder::FactLayer};
    case GCNodeKind::Pick:
        // The largest payload group, and its arms name nodes of the graph the branch came from.
        // What an arm runs is a region of this graph, so the branch itself adds nothing and does
        // not fault by being a branch; it carries the order where its arms do. The chosen arm
        // gives the one result.
        return KindFacts{
            24,
            true,
            true,
            EffectContribution::None,
            "branch",
            true,
            NodeBody::PickBody,
            4,
            ContentIdentity::PayloadBytes,
            OwnedRegions::Arms,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::WithRegion};
    case GCNodeKind::Call:
        // The callee's payload names a node; a call through a function value may fault and may not
        // end, and its fault is the callee's answer, unknown at the call. An evaluation of the
        // function value gives one result.
        return KindFacts{
            24,
            true,
            true,
            EffectContribution::Call,
            "call",
            true,
            NodeBody::CallBody,
            8,
            ContentIdentity::PayloadBytes,
            OwnedRegions::None,
            WritesArguments::CalleeType,
            ResourceAnswer::OwnWalk,
            CarriesOrder::Always};
    case GCNodeKind::Func:
        // A function node names a graph: its content, its faults and its type are that graph's, and
        // its `var` parameters are what it writes in place. A call evaluates the graph and gives
        // one result. Whether it carries the order is the callee's answer, not the kind's: the
        // declaration's effect or a chain statement in the callee's body (`CarriesOrder::Callee`),
        // and a call of a callee that holds none is a value a pass may arrange freely.
        return KindFacts{
            12,
            true,
            true,
            EffectContribution::Callee,
            "func",
            true,
            NodeBody::FuncRef,
            4,
            ContentIdentity::PayloadBytes,
            OwnedRegions::None,
            WritesArguments::CalleeVarParam,
            ResourceAnswer::CalleeSignature,
            CarriesOrder::Callee};
    case GCNodeKind::Bind:
        // A binding names a graph too, and carries the values it closed over. It binds a value
        // and evaluates nothing.
        return KindFacts{
            12,
            true,
            true,
            EffectContribution::None,
            "bind",
            false,
            NodeBody::FuncRef,
            4,
            ContentIdentity::PayloadBytes,
            OwnedRegions::None,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::Never};
    case GCNodeKind::Loop:
        // Its condition, filter and body are regions of this graph: the walk visits what faults
        // there, the loop itself faults nothing, and its form and space are what ends the rounds
        // or may not -- a `for` over an array or an interval ends with it, a `for` over a stream
        // pulls an element a round (running the producer's body, which may fault) and the stream
        // need not end, a `while` has no bound to read and may not end.
        // A `with` input is a capture, which the loop writes. Its value is the sequence or stream
        // of the rounds' states or results and not one result (rule 6.8.6).
        return KindFacts{
            12,
            true,
            true,
            EffectContribution::Loop,
            "loop",
            false,
            NodeBody::LoopRef,
            8,
            ContentIdentity::PayloadBytes,
            OwnedRegions::BodyAndCondition,
            WritesArguments::Capture,
            ResourceAnswer::OwnWalk,
            CarriesOrder::WithRegion};
    case GCNodeKind::Each:
        // A repetition: its payload is a form, not a reference, and the walk visits what runs
        // inside it, so it adds no line to a summary by itself. It prints no word (see
        // `displayName`). It carries the order of its region (`WithRegion`): the words say the
        // rounds have no order among them, which is no order *between rounds*, and the repetition
        // still runs where the program wrote it -- so the write a round makes is a statement of the
        // graph and not a value a pass may drop. Its value is the sequence or stream of the
        // rounds' results and not one result (rule 6.8.7).
        return KindFacts{
            12,
            false,
            true,
            EffectContribution::None,
            "",
            false,
            NodeBody::EachRef,
            8,
            ContentIdentity::PayloadBytes,
            OwnedRegions::BodyAndCondition,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::WithRegion};
    case GCNodeKind::Join:
        // A join owns its segment regions and nothing else: the walk visits what runs inside them,
        // so it adds no line to a summary by itself. Its order is the order of its segments, which
        // are written in the block where the literal stands. Its value is the stream the segments
        // join and not one result (rule 7.3.1).
        return KindFacts{
            12,
            false,
            true,
            EffectContribution::None,
            "join",
            false,
            NodeBody::None,
            0,
            ContentIdentity::None,
            OwnedRegions::Segments,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::WithRegion};
    case GCNodeKind::Gate:
        // A gate hands a value on: no payload, nothing of its own to add to a summary, and no fault
        // of its own (the arm that reads it faults where it runs). It holds a place in the order
        // because the chain is written through it. It hands a value on; the evaluation is the
        // node upstream.
        return KindFacts{
            12,
            false,
            true,
            EffectContribution::None,
            "gate",
            false,
            NodeBody::None,
            0,
            ContentIdentity::None,
            OwnedRegions::None,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::Always};
    case GCNodeKind::Dead:
        // A removed place: no payload at all, and it is skipped before any of these questions is
        // asked of a real node; its other answers are what an unlisted kind would get, and it is
        // the one kind besides a value that names itself in a reading. A removed place has no
        // result.
        return KindFacts{
            12,
            false,
            true,
            EffectContribution::None,
            "dead",
            false,
            NodeBody::None,
            0,
            ContentIdentity::None,
            OwnedRegions::None,
            WritesArguments::None,
            ResourceAnswer::None,
            CarriesOrder::Never};
    }
    return kUnlistedKindFacts;
}

/// Every kind the enum names, in table order: the rows of `kindFactsOf`, for a reader that has to
/// ask about all of them (the consistency check below, a count).
inline constexpr GCNodeKind kAllKinds[] = {
    GCNodeKind::Data,
    GCNodeKind::Port,
    GCNodeKind::Pick,
    GCNodeKind::Call,
    GCNodeKind::Bind,
    GCNodeKind::Func,
    GCNodeKind::Oper,
    GCNodeKind::Gate,
    GCNodeKind::Loop,
    GCNodeKind::Each,
    GCNodeKind::Join,
    GCNodeKind::Dead,
};

/// Where a kind's own faults come from (`OwnFault`), as `effect` states it. One listing, no
/// `default:`: a new `EffectContribution` has to say where its faults come from before this header
/// compiles again (`-Wswitch`). The walk applies the answer in one place; what a loop's body faults
/// is read off the body's nodes, not from the loop's kind.
constexpr OwnFault ownFaultOf(EffectContribution effect) {
    switch (effect) {
    case EffectContribution::None:
        // A value, a port, a branch, a binding, an each, a gate: nothing of its own.
        return OwnFault::None;
    case EffectContribution::Operator:
        // Its record's clause, read at this node.
        return OwnFault::OperatorRecord;
    case EffectContribution::Call:
        // A call through a function value: the graph it reaches is unknown, so "it may fault".
        return OwnFault::CalleeGraph;
    case EffectContribution::Callee:
        // A function node: the summary of the graph it names.
        return OwnFault::CalleeGraph;
    case EffectContribution::Loop:
        // Its body and condition are regions of this graph, and the walk visits what faults there:
        // the loop itself faults nothing. That it may not end is the loop's own fact, and the walk
        // keeps that flag for it.
        return OwnFault::None;
    }
    return OwnFault::None;
}

// Pinned: a kind whose answer changes has to change here too. (A new kind cannot be pinned until it
// is added; `kindFactsOf` warns about it -- `-Wswitch` -- before this file is compiled again.)
static_assert(kindFactsOf(GCNodeKind::Data).growthSlackBytes == 0);
static_assert(kindFactsOf(GCNodeKind::Port).growthSlackBytes == 0);
static_assert(kindFactsOf(GCNodeKind::Oper).growthSlackBytes == 24);
static_assert(kindFactsOf(GCNodeKind::Pick).growthSlackBytes == 24);
static_assert(kindFactsOf(GCNodeKind::Pick).payloadCarriesReferences);
static_assert(kindFactsOf(GCNodeKind::Loop).payloadCarriesReferences);
static_assert(!kindFactsOf(GCNodeKind::Each).payloadCarriesReferences);
static_assert(!kindFactsOf(GCNodeKind::Data).isExecutableEntry);
static_assert(kindFactsOf(GCNodeKind::Gate).isExecutableEntry);
static_assert(kindFactsOf(GCNodeKind::Oper).effect == EffectContribution::Operator);
static_assert(kindFactsOf(GCNodeKind::Call).effect == EffectContribution::Call);
static_assert(kindFactsOf(GCNodeKind::Func).effect == EffectContribution::Callee);
static_assert(kindFactsOf(GCNodeKind::Loop).effect == EffectContribution::Loop);
static_assert(kindFactsOf(GCNodeKind::Each).effect == EffectContribution::None);

// The five answers of `ownFaultOf`, pinned by hand so a change of one is a change of a line here.
static_assert(ownFaultOf(EffectContribution::None) == OwnFault::None);
static_assert(ownFaultOf(EffectContribution::Operator) == OwnFault::OperatorRecord);
static_assert(ownFaultOf(EffectContribution::Call) == OwnFault::CalleeGraph);
static_assert(ownFaultOf(EffectContribution::Callee) == OwnFault::CalleeGraph);
static_assert(ownFaultOf(EffectContribution::Loop) == OwnFault::None);

/// The rows of the table, each stated whole: one kind, every column. A change of any cell is a
/// change of one line here -- the field order of `KindFacts` is the contract these lines are
/// written in, so a column added has to be added to all of them.
static_assert(
    kindFactsOf(GCNodeKind::Data) == KindFacts{
                                         0,
                                         false,
                                         false,
                                         EffectContribution::None,
                                         "data",
                                         false,
                                         NodeBody::None,
                                         0,
                                         ContentIdentity::StaticSlot,
                                         OwnedRegions::None,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::Never});
static_assert(
    kindFactsOf(GCNodeKind::Port) == KindFacts{
                                         0,
                                         false,
                                         false,
                                         EffectContribution::None,
                                         "port",
                                         false,
                                         NodeBody::None,
                                         0,
                                         ContentIdentity::ParamPosition,
                                         OwnedRegions::None,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::Never});
static_assert(
    kindFactsOf(GCNodeKind::Pick) == KindFacts{
                                         24,
                                         true,
                                         true,
                                         EffectContribution::None,
                                         "branch",
                                         true,
                                         NodeBody::PickBody,
                                         4,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::Arms,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::WithRegion});
static_assert(
    kindFactsOf(GCNodeKind::Call) == KindFacts{
                                         24,
                                         true,
                                         true,
                                         EffectContribution::Call,
                                         "call",
                                         true,
                                         NodeBody::CallBody,
                                         8,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::None,
                                         WritesArguments::CalleeType,
                                         ResourceAnswer::OwnWalk,
                                         CarriesOrder::Always});
static_assert(
    kindFactsOf(GCNodeKind::Bind) == KindFacts{
                                         12,
                                         true,
                                         true,
                                         EffectContribution::None,
                                         "bind",
                                         false,
                                         NodeBody::FuncRef,
                                         4,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::None,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::Never});
static_assert(
    kindFactsOf(GCNodeKind::Func) == KindFacts{
                                         12,
                                         true,
                                         true,
                                         EffectContribution::Callee,
                                         "func",
                                         true,
                                         NodeBody::FuncRef,
                                         4,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::None,
                                         WritesArguments::CalleeVarParam,
                                         ResourceAnswer::CalleeSignature,
                                         CarriesOrder::Callee});
static_assert(
    kindFactsOf(GCNodeKind::Oper) == KindFacts{
                                         24,
                                         false,
                                         true,
                                         EffectContribution::Operator,
                                         "oper",
                                         true,
                                         NodeBody::OperBody,
                                         16,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::None,
                                         WritesArguments::OperatorDeclaration,
                                         ResourceAnswer::OperatorDeclaration,
                                         CarriesOrder::FactLayer});
static_assert(
    kindFactsOf(GCNodeKind::Gate) == KindFacts{
                                         12,
                                         false,
                                         true,
                                         EffectContribution::None,
                                         "gate",
                                         false,
                                         NodeBody::None,
                                         0,
                                         ContentIdentity::None,
                                         OwnedRegions::None,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::Always});
static_assert(
    kindFactsOf(GCNodeKind::Loop) == KindFacts{
                                         12,
                                         true,
                                         true,
                                         EffectContribution::Loop,
                                         "loop",
                                         false,
                                         NodeBody::LoopRef,
                                         8,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::BodyAndCondition,
                                         WritesArguments::Capture,
                                         ResourceAnswer::OwnWalk,
                                         CarriesOrder::WithRegion});
static_assert(
    kindFactsOf(GCNodeKind::Each) == KindFacts{
                                         12,
                                         false,
                                         true,
                                         EffectContribution::None,
                                         "",
                                         false,
                                         NodeBody::EachRef,
                                         8,
                                         ContentIdentity::PayloadBytes,
                                         OwnedRegions::BodyAndCondition,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::WithRegion});
static_assert(
    kindFactsOf(GCNodeKind::Join) == KindFacts{
                                         12,
                                         false,
                                         true,
                                         EffectContribution::None,
                                         "join",
                                         false,
                                         NodeBody::None,
                                         0,
                                         ContentIdentity::None,
                                         OwnedRegions::Segments,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::WithRegion});
static_assert(
    kindFactsOf(GCNodeKind::Dead) == KindFacts{
                                         12,
                                         false,
                                         true,
                                         EffectContribution::None,
                                         "dead",
                                         false,
                                         NodeBody::None,
                                         0,
                                         ContentIdentity::None,
                                         OwnedRegions::None,
                                         WritesArguments::None,
                                         ResourceAnswer::None,
                                         CarriesOrder::Never});

static_assert(std::size(kAllKinds) == 12);

/// The relations between the columns, which a row-by-row pin cannot state: a body is one record or
/// nothing; only a kind with a payload says its content is those bytes; a value is the one kind
/// that computes nothing of its own, and it is the one that cannot stand at an entry; a structure
/// carries the order only where what it encloses does; an operator's answer is the only `FactLayer`
/// one and a direct call's the only `Callee` one; a kind that gives one result is a call or a
/// branch's chosen arm, and never a kind that adds nothing to a summary without owning an arm.
constexpr bool kindFactsAreConsistent() {
    for (const GCNodeKind kind : kAllKinds) {
        const KindFacts facts = kindFactsOf(kind);
        if ((facts.body == NodeBody::None) != (facts.bodyBytes == 0)) {
            return false;
        }
        if (facts.identity == ContentIdentity::PayloadBytes && facts.body == NodeBody::None) {
            return false;
        }
        const bool isValue = facts.identity == ContentIdentity::StaticSlot ||
                             facts.identity == ContentIdentity::ParamPosition;
        if (isValue == facts.isExecutableEntry) {
            return false;
        }
        if (isValue && facts.body != NodeBody::None) {
            return false;
        }
        if (facts.carriesOrder == CarriesOrder::WithRegion &&
            facts.ownedRegions == OwnedRegions::None) {
            return false;
        }
        if ((facts.carriesOrder == CarriesOrder::FactLayer) !=
            (facts.effect == EffectContribution::Operator)) {
            return false;
        }
        // The two answers that come from outside the kind are the operator's clause and the direct
        // call's callee: each is the one kind whose `effect` names the same reader, so the pair
        // cannot drift one row from the other.
        if ((facts.carriesOrder == CarriesOrder::Callee) !=
            (facts.effect == EffectContribution::Callee)) {
            return false;
        }
        if (facts.producesOneEvaluationResult && facts.effect == EffectContribution::None &&
            facts.ownedRegions != OwnedRegions::Arms) {
            return false;
        }
    }
    return true;
}
static_assert(kindFactsAreConsistent());

} // namespace camel::runtime