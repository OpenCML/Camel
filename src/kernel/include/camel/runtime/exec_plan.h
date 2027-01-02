// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The execution plan of a graph version (docs/design/execution/execution.cn.md 3).
 *
 * What every back end needs to run a graph and would otherwise compute for itself: the order its
 * live nodes run in, where each arm of a branch starts, the callee and the argument slots of each
 * direct call, which calls are in tail position. It is computed once, the first time a back end
 * asks, from the frozen graph alone, and kept with the graph version: a rewrite makes a new
 * version, which gets a new plan. Only the nodes the exit depends on are in it. The order is
 * deterministic: the same graph gives the same plan in every run.
 *
 * The plan belongs to the module that reads it: `std::exec` registers the fact kind
 * `std.execPlan` and computes it (`buildExecPlan`), and a reader asks the store (`execPlanOf`) --
 * never a field of the graph, and never a computation of its own. What the kind hands out is a
 * whole immutable value: nothing a back end records while it runs lives in it. The state a
 * bytecode engine keeps about the code it made for a version is the engine's own, keyed by the
 * plan (fvm/version_state.h), and so is the operator a back end resolved for a node.
 */

#pragma once

#include "camel/core/oper_shape.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/facts/facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/resources.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::core::context {
class Frame; // the slots a back end reads a node's values from (camel/core/context/frame.h)
} // namespace camel::core::context

namespace camel::runtime {

/// Whether a value of this type is one the plan counts: a value the collector reads through, which
/// is the set the frame layout marks and the set the count is kept for. The type declares it, at
/// the moment its owner registers the code (`TypeFlag::GC_Traced`, camel/core/type/base.h), so the
/// answer is a fact of the type and not a list of codes kept here; every other value -- a
/// primitive, a view, a handle whose type declares no trace -- answers false.
///
/// The plan asks by type and the run asks by the frame's slot type (`applyRefEntriesAtPosition`):
/// one question, two moments, so a row the plan laid as live and a row the run applies cannot
/// drift apart. What a value of a counted type *is* reclaimed by stays the runtime's answer: a
/// traced type is the collector's, and a handle type whose owner also declares a count
/// (`ForeignResourceDescriptor::counted`) goes when its last holder gives the reference back.
inline bool isCountedType(const camel::core::type::Type *type) noexcept {
    return type != nullptr && type->isGCTraced();
}

/// A node of the plan with what a back end reads of it while running, resolved once: the record,
/// the input runs, the payload and the arms of a PICK. They point into the frozen graph, which
/// does not move, so running a node does not look anything up in the graph.
struct ExecNode {
    gc_node_ref_t ref         = kInvalidNodeRef;
    const GCNode *node        = nullptr;
    const gc_node_ref_t *norm = nullptr;
    const gc_node_ref_t *with = nullptr;
    const std::byte *body     = nullptr; // the payload; null when the node has none
    uint32_t normCount        = 0;
    uint32_t withCount        = 0;
    uint32_t armCount         = 0; // PICK only
    /// The operation a back end runs inline for this node, None when it runs as the operator it
    /// names (`inlineShapeOf`, camel/runtime/node_operator.h).
    camel::ops::OperShape shape = camel::ops::OperShape::None;

    std::span<const gc_node_ref_t> normInputs() const { return {norm, normCount}; }
    std::span<const gc_node_ref_t> withInputs() const { return {with, withCount}; }
    template <typename Body> const Body *bodyAs() const {
        return reinterpret_cast<const Body *>(body);
    }
};

/// What a position of the plan stands for. A branch is two positions of one node: the head, where
/// the arm to run is chosen, and the merge, where the arms meet and the branch has its value. Every
/// other position is a node of the graph that runs there. A position that is the head of a branch
/// is not a node for the tables that follow a node's reads and writes: the branch is read and
/// written once, at its merge. A position whose node's value type is `never` gives no value, so the
/// path ends where it runs: it is the position a path leaves the frame at, and nothing after it on
/// that path runs (slot-ownership.cn.md §7). A back end runs it as any other node; the rows of a
/// graph's positions are all it changes.
enum class ExecStep : uint8_t { Node, BranchHead, BranchMerge, Leave };

/// A branch of the graph as a back end runs it: the one place that says where its head and its
/// merge are in the order, where each arm starts and ends, and which slot carries the choice from
/// the head to the merge. A back end does not look at how the graph stores a branch; it reads this.
struct ExecBranch {
    gc_node_ref_t pick  = kInvalidNodeRef; // the PICK: its inputs are the selector and the cases
    gc_node_ref_t value = kInvalidNodeRef; // the node whose value is the branch's: the PICK
    uint32_t head       = 0;               // the position where the arm is chosen
    uint32_t merge      = 0;               // the position where the arms meet
    uint32_t armCount   = 0;
    uint32_t armBegin   = 0;      // the arms' entries and tails: branchArmEntries[armBegin + arm]
    gc_data_idx_t choiceSlot =
        0; // the run's slot: the head writes the arm taken, the merge reads it
};

/// One segment of a JOIN: the range of the plan it occupies, the slot its result is read from,
/// and whether its exit hands out one value or a run (`GCRegionExit`). The ranges are in plan
/// order, one after another; a segment starts only when the join reaches it.
struct ExecJoinSegment {
    uint32_t begin           = 0;
    uint32_t end             = 0; // exclusive
    gc_data_idx_t resultSlot = 0;
    bool spread              = false;
};

/// A JOIN node and the segments it owns, as a back end runs it. The node is the value's place in
/// the plan: a walk that meets the join writes its recipe into `slot` and skips [begin, position].
/// A consumption runs the segments in order, one range at a time; each segment's result is one
/// value or one run, and a run's elements are the join's elements in that segment's position.
struct ExecJoin {
    uint32_t position  = 0; // the topo index of the JOIN node
    uint32_t begin     = 0; // the first segment's first topo index
    gc_data_idx_t slot = 0;
    uint64_t origin    = 0;
    std::vector<ExecJoinSegment> segments;
    /// The data slots the segments read from outside the join, in the order first read: the values
    /// a recipe captures so a consumption can run the segments in a frame of its own.
    std::vector<gc_data_idx_t> inputSlots;
};

/// One source of a keyed EACH: what the plan reads the elements from and the element type the
/// group's substream carries. A source that is an array is read by its first dimension; one that
/// is a stream is pulled to its end.
struct ExecEachKeyedSource {
    gc_data_idx_t slot                         = 0;
    bool stream                                = false;
    const camel::core::type::Type *elementType = nullptr;
};

/// One of a keyed EACH's in-place computations: the key of an element, or the condition that
/// keeps it. The range is the region's nodes in plan order (ports included); the run reads the
/// result from `resultSlot` and writes the element port at `slots[portOffset]`.
struct ExecEachKeyedRegion {
    uint32_t begin           = 0;
    uint32_t end             = 0; // exclusive
    gc_data_idx_t resultSlot = 0;
    uint32_t portOffset      = 0; // in ExecLoop::slots
};

/// The number of a delivering EACH's rounds whose stream runs may be live at once when its rounds
/// are an arrived set over a counted space. The runs in the window are round-robined on the
/// sequential back ends; a run that ends leaves the window and the next round's run takes its
/// place until the space is spent. A stream space is read one round at a time and keeps a window
/// of one.
inline constexpr uint32_t kEachRunWindow = 4;

/// A LOOP node whose condition and body are regions of the graph, as a back end runs it in the
/// frame of the graph (docs/internals/exec-relation.cn.md 5). In `topo` the nodes of the condition
/// are one range, those of the body the next, and the LOOP node follows them: [begin, condEnd) is
/// the condition -- with the `if` filter, when the loop has one -- and [condEnd, position) the
/// body. A round is the condition, the test of the round (at `testAt`), the filter when there is
/// one, the body, and the LOOP node, which takes the result of the body as the state and starts the
/// next round at `begin`. Slots are data slots of the frame.
///
/// An EACH is the same chain with no state and a join (`join`): its condition's range, when it has
/// one, is [begin, condEnd) and its body's is [condEnd, position); the test at `condEnd` decides
/// whether the round's result is kept and binds the body's element and index, and the node's
/// position ends the round by writing the round's result into the value's array.
struct ExecLoop {
    uint32_t position        = 0; // the topo index of the LOOP node
    uint32_t begin           = 0;
    uint32_t condEnd         = 0;
    /// Where the test event runs: the end of the `while` condition when the loop has one, or the
    /// start of the filter / body otherwise. With a filter the while test and the element pull run
    /// here, then the filter's nodes, then the `Filter` event at `condEnd` (the body's start).
    uint32_t testAt          = 0;
    uint32_t stateCount      = 0;     // k
    uint32_t collectionCount = 0;     // s
    /// The region the LOOP's or EACH's body is in, and the kind of exit a round makes: one value,
    /// or a run the collection joins element by element (`GCRegionExit`, which the builder wrote
    /// into that region's record). Both a LOOP and an EACH keep it: an EACH of a spread body
    /// flattens the runs exactly as a LOOP does. The kind is read once here, where the graph is in
    /// hand, and the driver reads it off this record: a round is the hot path, and asking the graph
    /// again each round would re-answer a question the plan already answered.
    uint32_t bodyRegion = 0;
    bool handsOutARun   = false;

    /// The two counts above as the layout the graph answers, taken from `LoopView` where the plan
    /// is built: the run-time side takes a component's place out of one record, as the graph side
    /// does, instead of adding the offset itself.
    camel::runtime::LoopLayout layout;
    bool iterates            = false; // for, for ... while: one element a round
    bool hasCond             = false; // while, for ... while, for ... while ...
    /// Whether the head wrote an `if` filter: a round whose filter value is false runs no body,
    /// keeps the state and hands out nothing. The filter is a `LoopFilter` region between the
    /// condition and the body; its value is read from `filterResultSlot` (`loopFilter`).
    bool hasFilter = false;
    /// The record of the test an EACH with a condition makes before its condition runs: the
    /// repetition is over when the space has no round left, and then the condition must not run
    /// (it would read a port nothing bound: the element of the round before, or none at all). It is
    /// a copy of the repetition's record with no condition, so `loopTest` on it asks only whether
    /// the rounds are spent; its one event is a `Test` at the repetition's first node, and the stop
    /// goes to the repetition's own End. It is never a repetition on its own: a walk over the
    /// records that looks for repetitions skips it.
    bool guard = false;
    /// On a repetition that has one: the index of its guard record, which stands after every
    /// repetition in the plan's records so the repetitions keep the indices they had.
    uint32_t guardIndex = UINT32_MAX;
    /// The iteration space's own state, for a space the round index cannot stand in for. An array,
    /// a range, a string or a map is counted: the round index is the element's position, so the
    /// space needs no slot and this is UINT32_MAX. A stream is *pulled* -- its elements do not
    /// exist until they are asked for -- so a consumption keeps what it has read so far in one
    /// activation, which `loopBegin` opens where the loop starts and closes where it ends (a loop
    /// abandoned on the way out closes it too). The value is the subscript into that frame's dense
    /// table of activities -- each stream-space loop of the plan has one, in the order they appear
    /// -- never a frame slot and never a pointer: the collector follows the frame, and the
    /// activation is the frame's, not the value's (a `Stream` is an unexecuted computation and
    /// holds no state of a consumption, camel/core/rtdata/stream.h). Two kinds of space, one slot:
    /// the kind is read from the node's input type, so the slot does not say it. A LOOP and an
    /// EACH over a stream both read through one: the repetition differs in what it does with the
    /// element, not in how the element arrives.
    ///
    /// A space written as several sequences (`for (x, y) in (a, b)`) is one tuple-typed node, and
    /// every component that is a stream is read on its own: the field is then the first of that
    /// many activations, one per stream component, and `cursorCount` is how many there are. The
    /// components are read in the order the tuple states them, so `cursorSlot + j` is the `j`th
    /// stream component's own consumption and no component reads another's elements. A space that
    /// is one stream keeps the count at 1, and every repetition the plan wrote before the tuple
    /// form existed reads it that way.
    uint32_t cursorSlot = UINT32_MAX;
    /// When a delivering repetition's round hands out a run that is itself a stream, the activation
    /// of that run's consumption while the round hands its elements on. It is a place in the same
    /// dense table as `cursorSlot`; `UINT32_MAX` when the run is an array or the round hands none.
    uint32_t runCursorSlot = UINT32_MAX;
    /// How many of the rounds' stream runs are live together while the repetition hands them out.
    /// One when a round is read to its end before the next starts, and `kEachRunWindow` for an
    /// Arrived EACH over a counted space: `runCursorSlot` is then the first of that many
    /// consecutive activations, one per live round. The runs are read round-robin, so the first
    /// element of the first round is followed by the first of the second and not by the second of
    /// the first.
    uint32_t runWindow = 1;
    /// How many stream components the space has: 1 for a space that is one stream, and the number
    /// of stream fields for a space written as several sequences (see `cursorSlot`).
    uint32_t cursorCount = 1;
    /// Whether this repetition's own value is the recipe of the sequence its rounds make: the
    /// construct *delivers* its sequence as a stream instead of collecting it into an array
    /// (`streams note 1.1`). It is read from the type of the node's value, so the graph keeps no
    /// flag for it and nothing writes it: a graph that delivers answers a `Stream`, and one that
    /// collects answers an array or nothing. The node's own type is the whole question: a value
    /// whose type is a stream is a delivery, and a value of any other type -- an array, a tuple, a
    /// struct, nothing -- is not one, so the field is read off the type alone and no reader of it
    /// has to ask what form the value holds.
    bool delivers = false;
    /// Whether one round of this delivering repetition may run before the consumer asks for its
    /// element (`streams note 2.3`): asked once here of the whole repetition with
    /// `camel::facts::nodeIsFreelyArrangeable`, and read by a scheduler that prefetches a stream.
    /// A producer whose rounds can write, reach outside the program, fault where they are written
    /// or are not known to end keeps this false and is pulled only when the consumer asks.
    bool producerMayRunFirst = false;
    /// Who returns the own reference of the round's result. One answer per loop, fixed where the
    /// plan is built; the handover (`takeLoopRound`), the round rows
    /// (`applyRefEntriesForLoopRound`) and the loop-owned state table
    /// (`loopHandsStateOverByRound`) all read this one field and no other condition. The cells,
    /// one returner each:
    ///
    /// | loop | delivers | state | collects | components | returns the round result |
    /// | EACH | - | any | any | no | the handover (`takeLoopRound`): the round result's own |
    /// |      |   |     |     |    | reference; the state and the collection tapes hold their |
    /// |      |   |     |     |    | own references |
    /// | LOOP | no | 0 | no | no | the plan's rows at the LOOP node's position |
    /// | LOOP | no | any | no | no | the loop-owned state table: the old base per handover |
    /// |      |    |     |    |    | (`settleLoopStateAfterHandover`), the last at the frame end |
    /// | LOOP | no | any | yes | no | the plan's rows at the LOOP node's position, per round |
    /// |      |    |     |    |    | (when the frame holds counts) or at the exit |
    /// | LOOP | no | >=2 | no | yes | the frame's replace settle at the state slot, per round |
    /// |      |    |     |     |    | (`Frame::settleReplacedCountedValue`, where a producer |
    /// |      |    |     |     |    | replaces the component); the last components go to the |
    /// |      |    |     |     |    | loop's value tuple at the exit |
    /// | LOOP | yes | >0 | no | no | the loop-owned state table |
    /// | LOOP | yes | 0 | any | no | the run's reader (`applyRefEntriesForDeliveredValue`); |
    /// |      |     |     |     |    | the rows at the loop position wait for it |
    /// | LOOP | yes | >0 | yes | no | `Handover` where the handover runs (`takeLoopRound`, |
    /// |      |     |     |     |    | `handsOutARun` no), else the run's reader |
    /// | both | any | any | any | any | `terminalRecord`: the record (`noteLoopTerminalRound`); |
    /// |      |     |     |     |    | no round rows and no handover release |
    ///
    /// The frame's held copies (`Frame::unreturnedCopies`) are what the frame end
    /// (`releaseHeldCounts`) answers for the value a slot holds at the end. Where a round writes a
    /// slot's value again -- an EACH's round result, a state component a producer replaces -- the
    /// value the slot held gives its base and its pending copies back where it is replaced
    /// (`Frame::set`), so the copies an earlier round left do not stay on the slot and the frame
    /// end does not give them all to the last round's value.
    ///
    /// A frame that does not hold counts takes no copies and keeps no loop-owned base: its rows
    /// wait for the exit (`applyRefEntriesForLoopExit`) or for the run's reader.
    enum class RoundReturn : uint8_t {
        /// Not a `LOOP` (an `EACH`): its own driver joins the rounds; no round result is handed
        /// over.
        Each,
        /// The plan's rows at the `LOOP` node's position return the round result: per round when
        /// the frame holds counts, at the exit otherwise. A collecting loop always runs them.
        Rows,
        /// A writing loop with state: the loop-owned state table returns the state's own
        /// reference, the old one at each handover and the last at the frame end.
        FrameState,
        /// The state is the body's own component slots: the value a round's producer puts into a
        /// state slot settles the value that slot held where it replaces it (the frame's replace
        /// settle gives its base and its pending copies back), and the loop's value tuple takes
        /// the last components at the exit.
        StateComponents,
        /// A delivering loop whose round value is not its state: the handover (`takeLoopRound`)
        /// returns the round result; the rows at the loop position wait for the run's reader.
        Handover,
        /// A delivering loop whose round value the round sets as the loop's own (no state, or
        /// state in its collection slots and a run): the rows at the loop position wait for, and
        /// the run's reader runs, what the round held.
        Delivered,
        /// A terminal-record loop: the round notes its state into the record
        /// (`noteLoopTerminalRound`); no round rows and no handover release.
        TerminalRecord,
    };
    RoundReturn roundReturn = RoundReturn::Each;
    /// Whether the plan's rows at the loop node's position return the round's result: the cells
    /// where the handover does not release it (`Rows`, `FrameState`, `StateComponents`).
    static bool rowsReturnTheRoundResult(RoundReturn how) noexcept {
        return how == RoundReturn::Rows || how == RoundReturn::FrameState ||
               how == RoundReturn::StateComponents;
    }
    /// How the rounds join the node's value.
    /// `Loop` is a LOOP: nothing joins, and every member of this record keeps the meaning it always
    /// had -- nothing below asks `join` unless it is not `Loop`. `Position`, `Keep` and `Arrived`
    /// are the ways an EACH collects its rounds: a rule about the result, never about the order the
    /// rounds run in, because an EACH's rounds have no order at all (the kind's commit rule says
    /// so).
    ///
    /// An EACH carries no state: `stateCount` is 0, it iterates one collection (the node's normal
    /// input), and `stateSlot` holds its value -- the array the rounds fill. `hasCond` says whether
    /// its comprehension wrote an `if`: then the rounds' results are joined only where it holds,
    /// and `condPortCount` says how many ports of that condition the round binds.
    enum class Join : uint8_t {
        /// A LOOP: every other member of this record means what it meant before EACH existed.
        Loop = 0,
        /// The i-th round's result is the i-th element of the value (`map`'s rule).
        Position = 1,
        /// The i-th round's result is kept, in the rounds' order, when the i-th round's condition
        /// holds -- the `if` of a comprehension (`[e for x in xs if c]` keeps `e`; `filter` is the
        /// case `e = x`). A round whose condition does not hold runs no body and joins nothing.
        Keep = 2,
        /// The results of the kept rounds, numbered by the order their rounds finish (`each
        /// arrived`): a sequential run's answer is the order its rounds run in, a parallel run
        /// appends each round's result as it arrives.
        Arrived = 3,
    };
    Join join = Join::Loop;
    /// Where the elements come from (camel::core::LoopIterableForm). `false` (Array): the slot of
    /// `iterableSlot` holds the array, and the round takes its element at the round number.
    /// `true` (Interval): Norm input 0 is the pair of the interval's two bounds, and the round
    /// takes `intervalFrom + round` while it is below `intervalTo`; no array of the interval
    /// exists (`for i in a..b`: the compiler fuses it, design principles 6.2).
    bool intervalIterates = false;
    /// One bound of an interval iterable: the integer the rounds are taken from, and where the
    /// plan has it. A bound the graph computes is read from its slot in the frame; one the graph
    /// holds as a constant is that constant (the pair of bounds is a value, and a pass may write
    /// it, or one of its two integers, as a constant instead of the FILL).
    struct IntervalBound {
        gc_data_idx_t slot = 0; // the frame slot of the bound, when !isConstant
        int64_t value      = 0; // the constant, when isConstant
        bool isConstant    = false;
    };
    gc_data_idx_t stateSlot    = 0; // the slot of the LOOP node: the state, a tuple if it wraps
    /// Whether the node makes the terminal record `(terminal, delivered rounds)` instead of the
    /// sequence of its rounds' values (`kGCNodeFlagTerminalRecord`): the node's slot `stateSlot`
    /// holds that record for the whole run, and `roundValueSlot` holds the state (a LOOP's state,
    /// tuple of states, or an EACH's last delivered value) while it is not a delivered sequence.
    /// The rounds are the elements actually delivered; a filtered-out round, or an EACH whose body
    /// kept nothing, is not one. The value has no delivery stream.
    bool terminalRecord = false;
    /// Where a running repetition keeps the value of its current round when it delivers that
    /// sequence as a stream: its state (a tuple if it wraps), or an EACH's element. The node's
    /// own slot `stateSlot` is then its value, the recipe of the delivered sequence, declared
    /// and traced as a stream; a producer's frame must not keep a round's state there, because
    /// the collector reads it as the stream the slot is declared to hold. The body's result slot
    /// is the round's value and has the round's type, so the state is kept there; the node's
    /// slot stays null in a producer frame and holds the recipe in the frame the stream is made
    /// in. 0 (every repetition that does not deliver, and a plan with no such slot) reads
    /// `stateSlot`, as before.
    gc_data_idx_t roundValueSlot = 0;
    /// How many leading state components a delivering LOOP's stream positions take, when the
    /// body's round result also carries states the head did not declare (the `var`s the body
    /// writes, kept as state so their final values reach the names after the loop). 0 or the
    /// whole state count means no projection: the round value is the position itself. The stream
    /// type's element says what those positions are; the terminal keeps the whole state.
    uint32_t positionCount = 0;
    /// Bit j set when the loop takes the first value of state j over instead of making a second
    /// name of it (`camel::runtime::loopStatesHandingOverTheirFirstValue`): the value is the one
    /// this graph's own update made, with no other reader, so the round that writes the state in
    /// place writes the array the loop was handed and no copy is made at the entry for a name
    /// nothing reads.
    uint32_t handedStates      = 0;
    /// Bit j set when the entry copies state j (`camel::runtime::loopStatesNeedingEntryCopy`): the
    /// plan answers the state in place, the loop does not take its first value over, and the graph
    /// does not already copy that value in front of the loop. A state the plan replaces each round,
    /// or one the graph already copies, starts as a name and makes no entry copy.
    uint32_t entryCopyStates   = 0;
    /// Bit j set when state j's round may hand the state's own object back as the round's result
    /// (`camel::runtime::loopStatesReturningOwnValue`): the plan answers the state in place, or the
    /// round hands the state's value back as its own port, or the reading cannot answer it. Only
    /// such a state keeps its own reference when the round hands it back as the object it already
    /// holds (`takeLoopRound`); a state whose value the round copies, or a state that is not an
    /// array, keeps none.
    uint32_t ownStateRounds    = 0;
    gc_data_idx_t iterableSlot = 0;
    /// An EACH whose body declares the round's index as its second port: that port's slot, 0 when
    /// the body declares no such port (and always 0 for a LOOP, whose body has no index port).
    gc_data_idx_t indexPortSlot = 0;
    /// The two bounds of an interval iterable (intervalIterates): the integers `from` and `to` of
    /// the half-open interval [from, to).
    IntervalBound intervalFrom;
    IntervalBound intervalTo;
    /// The upper bound on the rounds of a space written as several sequences one of which is a
    /// stream: the shortest of its counted components, read from the graph by the run (an array's
    /// length, a range's count, a string's code points -- the builder computes the shortest of them
    /// and links it as a normal input, and the plan names it here). The counted components
    /// themselves are read by the round's own region, on the graph, at the round number
    /// (`pullEveryComponent`); this is the one count the run needs, because it is what says the
    /// rounds are over before any stream is pulled for a round that cannot exist.
    ///
    /// Two states, and they are not the same one: `hasSpaceCap == false` means the space has **no**
    /// bound at all -- every component is a stream, and the repetition ends when one of them does
    /// (repetition reference, "任一边结束就结束"). A bound of `0` is a real bound: a counted
    /// component with no element gives no round, so nothing is pulled and the repetition does not
    /// run. Reading the absent bound as 0 would run no round where the streams still had elements.
    bool hasSpaceCap = false;
    IntervalBound spaceCap;
    gc_data_idx_t condResultSlot = 0;
    gc_data_idx_t bodyResultSlot = 0;
    /// The nodes whose slots the result slots read (behind forwarding gates), for the fault gate:
    /// when a result has no value because a node it depends on faulted, the loop stops before the
    /// next round instead of reading the slot the round did not write.
    gc_node_ref_t condResultNode   = kInvalidNodeRef;
    gc_node_ref_t bodyResultNode   = kInvalidNodeRef;
    gc_node_ref_t filterResultNode = kInvalidNodeRef;
    /// The frame slot holding the filter's bool (`hasFilter`), and where its ports begin in
    /// `slots`: after the body's ports, the same shape the body's element ports have (the element,
    /// or the round number and stream components of a paired space), then the state's k. Reading
    /// them does not move the body's ports or condition's ports.
    gc_data_idx_t filterResultSlot = 0;
    uint32_t filterPortsOffset     = 0;
    uint32_t filterPortCount       = 0;
    /// How many ports of an EACH's condition the round binds before the condition runs (the element
    /// first, then the index). 0 for a LOOP and for an EACH with no `if`: a LOOP's condition ports
    /// are its state's, bound by `bindLoopState`.
    uint32_t condPortCount = 0;
    /// The slot the rounds are counted in: the number of rounds done while the loop runs, -1 once
    /// its test has stopped it.
    gc_data_idx_t roundSlot = 0;
    /// Whether a round of this loop has any reference row to apply: the rows at the loop node's
    /// own position, or those at the body result's gate (`applyRefEntriesForLoopRound` applies
    /// those two and nothing else). The plan build answers it where the rows are laid, so a round
    /// of a loop with neither does not walk its range to find that out. A record no build filled
    /// answers true: its rows are applied as they would be without the flag.
    bool roundRefRows = true;
    /// The gate (or port) whose rows return the body result's copies: a position inside the
    /// loop's range, or UINT32_MAX when no such node in the range names the body result's slot.
    /// The plan build found it where the rows were laid, so a round applies the rows there
    /// instead of walking the range for the gate again.
    uint32_t bodyGatePosition = UINT32_MAX;
    /// The node of the state tuple FILL this loop's plan elides (`stateComponents`, and the FILL
    /// the plan names in `ExecPlan::elidedAt`): the loop's value tuple is made once and brought up
    /// to date when the loop leaves. kInvalidNodeRef when the loop has no elided FILL. The round
    /// rows that give that tuple back carry `RefAction::elidedStateFill`.
    gc_node_ref_t elidedFillNode = kInvalidNodeRef;
    /// The slots of the loop's `slots` table whose declared type holds no counted value: bit i
    /// answers for `slots[i]`. A round writes such a slot as a plain word -- the slot it replaces
    /// holds no counted value, so there is nothing to settle -- and any other slot takes the
    /// frame's accessor. A slot past the 63rd keeps the accessor.
    uint64_t scalarPorts = 0;
    /// How many ports the body declares: they begin at `bodyPortsOffset` and a round binds every
    /// one of them -- an EACH's element port, its index port when the body declares one, and one
    /// port per stream component of a space written as several sequences (`pullEveryComponent`).
    /// 0 when the body's ports are only what the plan names elsewhere: a LOOP over one sequence has
    /// its element port named by `bodyPortsOffset` alone and its state's by `bindLoopState`, and a
    /// LOOP over several sequences one of which is a stream declares the round's number and one
    /// port per stream component, which the round binds (`pullTupleRound`) -- so that LOOP's count
    /// is as many as that body declares, and the parallel back end reads it to know which ports a
    /// block must not carry.
    uint32_t bodyPortCount = 0;
    /// loopSlots[slotsOffset ..< +k] the slots of the first values of the state, then k of the
    /// condition's ports (when hasCond), then the body's ports: the element first (when it
    /// iterates), then k. A space of several sequences one of which is a stream puts one port per
    /// stream component after that first port, which is the round's number there rather than an
    /// element, and the state's k after them.
    uint32_t slotsOffset       = 0;
    const gc_data_idx_t *slots = nullptr; // &loopSlots[slotsOffset]
    /// Where the body's ports begin in `slots`: a place in the slot table, not a component of a
    /// value. `slots[bodyPortsOffset]` is the frame slot of the body's first port -- the round's
    /// element when the loop iterates (loop_frame.h, `elementType`). The table's order is the
    /// plan's (the state's first values, the condition's ports, then the body's), so the place is
    /// kept where `slots` is filled rather than added up by a reader.
    uint32_t bodyPortsOffset = 0;
    /// The tuple the state is wrapped in when the loop wraps it (k > 1 or it collects); else null.
    /// Read from the type the node writes, so a repetition that delivers its rounds as a stream
    /// takes it from the stream's element, and a node that writes anything else leaves it null
    /// (exec_plan.cpp, `stateTupleOf`).
    const camel::core::type::TupleType *valueType = nullptr;
    /// The state of a loop of several values kept as its k components instead of a tuple made
    /// again every round: true when the body ends in a tuple FILL that nothing but the LOOP node
    /// reads and every component is a value the body itself computes (exec_plan.cpp,
    /// `planStateComponents`). Then stateSlots[j] is the frame slot of component j: the body's
    /// own slot for it, so a round writes the next state in place and no tuple is allocated; the
    /// loop's value tuple is made when the loop starts and brought up to date when it ends.
    bool stateComponents            = false;
    uint32_t stateSlotsOffset       = 0;
    const gc_data_idx_t *stateSlots = nullptr; // k slots, by component (stateComponents only)
    /// A last-only collecting loop whose state is its components (stateComponents) fills its tape
    /// when it leaves, not a round: the components the exit writes into the loop's value tuple are
    /// the last round's state, so the cell is written from those fields there (loop_frame.h,
    /// `lastOnlyEntryOf`). Per collection slot c: 0 = the tape is written a round as every
    /// last-only tape is; 1 = the entry is the state component `lastOnlyEntryField[c]` (the value
    /// of its field in the loop's value); 2 = the entry is the tuple of the first
    /// `lastOnlyEntryField[c]` state components, the round's own value tuple, whose construction
    /// the plan elides with the round result (exec_plan.cpp, `planStateComponents`).
    uint8_t lastOnlyEntryKind[LoopLayout::kMarkedCollections]  = {};
    uint8_t lastOnlyEntryField[LoopLayout::kMarkedCollections] = {};
    /// The frame slots of a collecting loop's collection arrays (s of them), each the slot of the
    /// access node that reads that component (k + c) of the loop's value: the arrays are kept
    /// where the program reads them instead of inside the state tuple. 0 when the graph has no
    /// such reader (reported as a shape the rows do not write yet).
    std::vector<gc_data_idx_t> collectionSlotList;
    const gc_data_idx_t *collectionSlots = nullptr; // collectionSlotList.data(), s slots
    /// A keyed EACH: the iteration space is one or more sources whose elements are grouped by a
    /// key computed per element; the body is run once per key with the key and one whole-element
    /// substream per source. `EachKey` regions are the in-place key computations; `EachCond`
    /// regions, when present, filter an element before it is grouped. The body's ports are the
    /// key followed by one substream per source (in `keyedSources` order).
    bool keyed = false;
    std::vector<ExecEachKeyedSource> keyedSources;
    std::vector<ExecEachKeyedRegion> keyedKeys;
    std::vector<ExecEachKeyedRegion> keyedConds;
    uint32_t keyedBodyBegin                        = 0;
    uint32_t keyedBodyEnd                          = 0; // exclusive
    const camel::core::type::Type *keyedKeyType    = nullptr;
    const camel::core::type::Type *keyedResultType = nullptr;
    uint64_t origin                                = 0;
};

/// What the memory plan decided about an update node's storage: an "returns a new value" update
/// (a path assignment, a rebinding like `xs = xs->sort`) either reuses the storage of the value it
/// is given or copies, and the decision is made once, here, from the graph
/// (docs/design/values/semantics.cn.md 2). Every back end runs the node the plan names for
/// it (ExecPlan::operatorUriFor) instead of deciding for itself.
///
/// These are the plan's own answers and only these: every member is a value `storageReuseAt` really
/// holds. A word a *reading* prints that no decision here could give -- `declared`, the answer an
/// operator's own claim about reusing an operand makes (camel/runtime/storage_reuse.h) -- is the
/// tool's vocabulary and is written where the tool is: a member nobody can write into the column is
/// a fourth answer the plan does not have, and a reader of this enum would have to be told so every
/// time it is used.
enum class StorageReuse : uint8_t {
    /// Not an update node: the plan decided nothing about it.
    None = 0,
    /// The plan proved the old value has no other observer -- the cell holds a value this same
    /// variable's own update made, and nothing read the cell since: the update reuses the input's
    /// storage.
    Input = 1,
    /// The cell escapes (a `var` parameter's or a captured cell): the plan cannot prove it here,
    /// so the update asks the array itself at run time (Array::canWriteInPlace): the only
    /// reference to a block it owns is written in place, anything else is copied.
    ByArrayCount = 2,
    /// The old value has an observer the plan can see (a read of the cell that keeps the value),
    /// or its origin is unknown: the update copies.
    Copy = 3,
};

/// What a back end does at a position of the plan for a loop that starts or goes on there.
enum class ExecLoopEvent : uint8_t {
    Begin,  // the loop is entered: the first state; the condition's ports
    Test,   // the while condition (if any) has run: stop, pull the element, bind the ports
    End,    // the LOOP node: take the next state and go back to `begin`, or leave
    Filter, // the `if` filter has run: skip the body when false
};
/// How many events one loop has; the high bits of an encoded loop event are the loop index, the
/// low bits this count (`ExecPlan::loopEvents`).
inline constexpr uint32_t kExecLoopEventCount = 4;
inline constexpr uint32_t execLoopEventCode(uint32_t loop, ExecLoopEvent event) {
    return loop * kExecLoopEventCount + static_cast<uint32_t>(event);
}
inline constexpr uint32_t execLoopIndexOf(uint32_t code) { return code / kExecLoopEventCount; }
inline constexpr ExecLoopEvent execLoopEventOf(uint32_t code) {
    return static_cast<ExecLoopEvent>(code % kExecLoopEventCount);
}

/// Two chains of one group that write the same data slot. The group's cut refuses to fork where
/// this is non-empty (the write is in place and the other chain could still read the old value).
struct ChainWriteConflict {
    gc_slot_idx_t slot   = 0;
    gc_node_ref_t first  = kInvalidNodeRef;
    gc_node_ref_t second = kInvalidNodeRef;
    uint32_t firstChain  = 0;
    uint32_t secondChain = 0;
};

class ExecPlan {
  public:
    /// The live nodes in the order they run (every node after its inputs; an arm of a branch is
    /// one range between the PICK and its merge).
    std::vector<gc_node_ref_t> topo;
    /// The nodes of `topo`, in the same order: what a back end that walks the nodes while it runs
    /// reads. Built when it is asked for and handed over by value, because a plan is a value and
    /// keeps no table a reader fills in -- the reader holds the table it walks.
    std::vector<ExecNode> nodesOfTopo() const;
    /// The position in `topo` of each node, by node reference; kNotInPlan for a node that does
    /// not run (dead).
    static constexpr uint32_t kNotInPlan = UINT32_MAX;
    std::vector<uint32_t> topoIndexByRef;
    /// The data slot of each node, by node reference.
    std::vector<gc_data_idx_t> dataIndexByRef;

    /// Per topo index: the callee of a FUNC node, by id (kInvalidGraphId for other nodes). The
    /// version of the callee is the one the program the graph is run in holds
    /// (Program::graph): a version shared by several programs has callees that differ.
    std::vector<GraphId> directCallTargetIds;
    /// Per topo index: the call there (a FUNC or a CALL) is the graph's result and nothing but
    /// forwarding follows it (a tail call), or it feeds a tail merge through forwarding. The names
    /// keep their direct-call spelling because the fields predate calls through function values;
    /// `isTailCallAt` is the rule readers ask and covers both spellings.
    std::vector<uint8_t> directCallTailEligible;
    std::vector<uint8_t> directCallFeedsTailBranch;
    /// Per topo index: the call at that position crosses a fault boundary -- its callee's exit
    /// turns faults into errors (camel/execute/fault_isolation.h, `runAcrossBoundary`) --
    /// and the type the exit's value is boxed at, read off the callee once, when the plan is
    /// built, rather than per call by each back end. `directCallResultIsStored` says the call's
    /// value has somewhere to go, a reader or the graph's result: a back end whose "no
    /// destination" is spelled differently from another's cannot answer that from its own slots,
    /// so the plan states it once.
    std::vector<uint8_t> directCallCrossesFaultBoundary;
    std::vector<uint8_t> directCallResultIsStored;
    std::vector<const camel::core::type::Type *> directCallExitTypes;
    /// Per topo index: the call at that position (a FUNC or a CALL) declares a void result type and
    /// nothing reads it. Such a call has no value to keep: the back end drops what the callee hands
    /// back at the call's return instead of storing it, and the plan states that once, where it is
    /// built, rather than leaving every back end to ask the type or the readers at each call. A
    /// void result that a reader does use keeps its value, as the graph's ports say it does.
    std::vector<uint8_t> callResultIsDropped;
    bool crossesFaultBoundaryAt(size_t topoIndex) const;
    bool resultIsStoredAt(size_t topoIndex) const;
    bool dropsCallResultAt(size_t topoIndex) const;
    const camel::core::type::Type *exitTypeAt(size_t topoIndex) const;
    /// Whether the direct call at topo index i takes the failure its argument `argIndex` carries
    /// (norm, then with): the callee's parameter at that position declares `T!`. False for a node
    /// that is not a direct call, an argument past the call's own, or a callee the plan could not
    /// read a port of -- a failure there is not shown to be seen by the callee.
    bool directCallParamIsFallibleAt(size_t topoIndex, size_t argIndex) const;
    /// The data slots of the arguments of the FUNC node at topo index i (norm, then with):
    /// directCallArgSlots[directCallArgOffsets[i] ..< directCallArgOffsets[i + 1]].
    std::vector<uint32_t> directCallArgOffsets;
    std::vector<gc_data_idx_t> directCallArgSlots;
    /// Per argument of that same call, in the same order: whether the callee's parameter at
    /// that position declares a fallible (`T!`) type -- the callee's norm ports then its with
    /// ports. It is the one answer to "does the callee see the failure this argument carries":
    /// a failure in an argument whose parameter declares `T!` is the callee's own to read, and
    /// the gate before the call is not a reason to keep the callee from running
    /// (camel/execute/fault_inputs.h, `inputPositionTakesFailure`). Read off the callee once,
    /// when the plan is built, like the call's exit type; a call through a function value names
    /// its callee only when it runs and has no row here.
    std::vector<uint8_t> directCallParamFallible;
    /// What each position of `topo` stands for.
    std::vector<ExecStep> step;
    /// The branches of the graph, in the order of their heads, and per position the branch the
    /// position is the head or the merge of (an index into `branches`, kNoBranch for any other).
    static constexpr uint32_t kNoBranch = UINT32_MAX;
    std::vector<ExecBranch> branches;
    std::vector<uint32_t> branchAt;
    std::unordered_map<gc_node_ref_t, uint32_t> branchIndexByNode;
    /// For a branch, branchArmEntries[branch.armBegin + arm] is the position where that arm starts
    /// executing: its first position in `topo` (whatever that node does; the events of a loop that
    /// starts there run before it), or the merge when the arm has nothing to execute.
    std::vector<uint32_t> branchArmEntries;
    /// The same for where the arm ends: the last position of the arm in `topo`; the merge when the
    /// arm has nothing to execute.
    std::vector<uint32_t> branchArmTails;

    /// ---- The regions of the graph, and the chains inside them --------------------------------
    //
    // A region is a piece of the graph one activation runs on its own: the top level of the graph,
    // or one arm of a branch. Its executable nodes are its items, in the linear order of the plan,
    // with a whole PICK..merge region standing as one item of its parent (the PICK picks an arm at
    // run time and that arm's region runs inside the item). A chain is a maximal run of items
    // between which no concurrency is possible; a region whose items are totally ordered is one
    // chain and runs inline on the thread that runs it.
    //
    // Which items a region holds and how they are ordered against each other is one answer for
    // every back end and is worked out once, when the plan is built (`planRegions`): the columns
    // below. A back end that runs a region as a task graph reads them; one that walks the graph
    // node by node ignores them. A graph the region model does not cover says so in
    // `regionRefusal` and holds no regions.
    static constexpr uint32_t kNoChain = UINT32_MAX;
    enum class ExecItemKind : uint8_t { Leaf = 0, Call, Mark, NativeCall, Branch };
    struct ExecItem {
        gc_node_ref_t node = kInvalidNodeRef;
        uint32_t branch    = 0; // an index into `branches`, for a Branch item
        ExecItemKind kind  = ExecItemKind::Leaf;
        bool tailCall      = false; // a call (FUNC or CALL) in tail position (`isTailCall`)
        bool afterTail     = false; // skipped once the tail call has run
        bool leaveAfter    = false; // an operator of a module: the region is left after it
    };
    struct ExecRegion {
        int32_t parent      = -1; // an index into `regions`; -1 for the top level
        uint32_t parentItem = 0;  // the item of the parent region this region runs inside
        uint32_t depth      = 0;
        bool sequential     = true;                      // its items are totally ordered
        uint32_t itemBegin = 0, itemCount = 0;           // into `regionItems`
        uint32_t chainBegin = 0, chainCount = 0;         // into `regionChainStarts`
        uint32_t edgeBegin = 0, edgeCount = 0;           // into `regionEdgeFrom`/`regionEdgeTo`
        uint32_t reducedBegin = 0, reducedCount = 0;     // into `regionReducedFrom`/`To`
        uint32_t chainEdgeBegin = 0, chainEdgeCount = 0; // into `regionChainEdgeFrom`/`To`
        /// The chain this region's tail call belongs to, laid out last and left to the original
        /// thread; kNoChain when the region has none (or has no chains to fork). A region with a
        /// tail call never offers that chain with FORK: the chains before it converge first, then
        /// the thread that entered the region runs this one last on its own frame.
        uint32_t tailChain = kNoChain;
        /// Two chains of this region write one slot. The region is then `sequential`, holds no
        /// chains and gets no fork point; these rows stay readable.
        std::vector<ChainWriteConflict> chainWriteConflicts;
    };
    static constexpr uint32_t kNoRegion = UINT32_MAX;
    std::vector<ExecItem> items;     // every item of every region, in the order they are made
    std::vector<ExecRegion> regions; // regions[0] is the top level
    /// By node reference: the region the node is an item of; kNoRegion for a node that executes
    /// nothing (a data or a port node, and a node in a range of a branch that no arm covers).
    std::vector<uint32_t> regionOf;
    /// An item of a region is items[regionItems[region.itemBegin + k]], k over `itemCount`.
    std::vector<uint32_t> regionItems;
    /// The items of a chain are regionItems[regionChains[regionChainStarts[c]]] ..< the item
    /// after it, c over the region's `chainBegin ..< chainBegin + chainCount`.
    std::vector<uint32_t> regionChains;
    std::vector<uint32_t> regionChainStarts;
    /// The chain segments as the plan's own facts, so a reader places what it needs at them
    /// without deriving a boundary again. `itemHeadPlaces`/`itemAfterPlaces` give each item's span
    /// in `topo`: the place where the item starts and the place after its last place. A branch
    /// item starts at its PICK's head, not at the place `topoIndexByRef` gives its node (a PICK's
    /// last place is its merge). `regionChainHeadPlaces`/`regionChainAfterPlaces` give the same
    /// for each chain column: the head of the chain's first item and the place after its last
    /// item's span. These are filled with the region columns; `chainContiguousOrder` guards them.
    std::vector<uint32_t> itemHeadPlaces;
    std::vector<uint32_t> itemAfterPlaces;
    std::vector<uint32_t> regionChainHeadPlaces;
    std::vector<uint32_t> regionChainAfterPlaces;
    /// The edges a region's item list is ordered by, by the item's place in that list. The first
    /// pair of columns is the graph before the transitive reduction -- what "the item after this
    /// one waits for it, and where its value is first read" is read from -- and the second is the
    /// same after it, which is what the chains are cut along and what their copies of those two
    /// readings are read from.
    std::vector<uint32_t> regionEdgeFrom;
    std::vector<uint32_t> regionEdgeTo;
    std::vector<uint32_t> regionReducedFrom;
    std::vector<uint32_t> regionReducedTo;
    /// The edges between the chains of a region, by the chain's place in that region. A region
    /// holds chains only when it is not `sequential`, so both tables and these two are empty for a
    /// region that runs inline.
    std::vector<uint32_t> regionChainEdgeFrom;
    std::vector<uint32_t> regionChainEdgeTo;
    /// For a branch, the region its arm runs in, parallel to `branchArmEntries`; kNoRegion for an
    /// arm that runs nothing.
    std::vector<uint32_t> branchArmRegion;
    /// Why the graph has no regions ("it has a loop", "it has an atomic block", ...); empty when
    /// it has them.
    std::string regionRefusal;
    bool regionsBuilt = false;

    /// ---- The fork points of the repetitions ---------------------------------------------------
    //
    // A repetition's rounds are a region the plan orders again and again, and the region model
    // above covers one activation, not a round: what a scheduler reads about the rounds is here
    // instead (`camel/execute/fork_points.h`). Nothing in a walk of the nodes reads it.
    struct PlanForkPoint {
        /// The index into `loops`.
        uint32_t loopIndex = 0;
        /// The topo index of the repetition's node.
        uint32_t position = 0;
        /// The repetition joins its rounds (an EACH) rather than carrying state.
        bool each = false;
        /// The rounds are pulled from a space that does not hold them yet (a stream): no round runs
        /// before the one before it.
        bool pulls = false;
        /// A round's body executes nothing.
        bool emptyBody = false;
        /// The executable items of one round's body, in the plan's order.
        uint32_t bodyItems = 0;
        /// The chains the body cuts into: one means the body runs inline.
        uint32_t bodyChains = 1;
        /// The most items a single chain holds.
        uint32_t widestChain = 1;
        /// The body's items are totally ordered.
        bool sequential = true;
        /// The rounds may be arranged freely: an EACH unless its space is pulled or its sequence is
        /// delivered as a stream, a LOOP only when it carries no state and `core.arrangeable` holds
        /// at the LOOP node; a body of one chain or none does not split either.
        bool canSplit = false;
        /// Why the answer is what it is: empty when the rounds may split, otherwise what refuses
        /// them.
        std::string why;
        /// The chains this body was cut into, into `forkPointChainStarts`/`forkPointChainItems`:
        /// one chain when the body is sequential, none when it was not cut (empty body, or a write
        /// conflict below).
        uint32_t chainBegin = 0, chainCount = 0;
        /// Two of the body's chains write one slot. The body is then `sequential`, has one chain
        /// and gets no fork point; these rows stay readable.
        std::vector<ChainWriteConflict> chainWriteConflicts;
    };
    std::vector<PlanForkPoint> forkPoints;
    /// The body chains of every fork point, as topo positions. A body's chains are contiguous in
    /// these tables, starting at its `chainBegin`; `forkPointChainStarts` has a sentinel.
    std::vector<uint32_t> forkPointChainItems;
    std::vector<uint32_t> forkPointChainStarts;

    /// ---- The values a fork group shares and the updates it defends ----------------------------
    //
    // A fork group is a region's chains or a repetition body's chains. A value used by two of its
    // chains is read by both while they may run at once. The plan's answer is Copy for every
    // update of that value inside the group (storageReuseAt), and the value's give-back rows wait
    // for the group's join: the loop node for a body, the arm's merge for a region arm, and the
    // graph's end for the top level. `returnAt == topo.size()` names that last join.
    struct ForkShared {
        gc_node_ref_t value = kInvalidNodeRef;
        /// Exactly one of these names the group: `region` for a region's chains, `loopIndex` for
        /// a repetition body's. The top-level region is region 0.
        uint32_t region     = kNoRegion;
        uint32_t loopIndex  = UINT32_MAX;
        uint32_t returnAt   = 0;
        uint32_t chainBegin = 0, chainCount = 0;   // into `forkSharedChains`
        uint32_t updateBegin = 0, updateCount = 0; // into `forkSharedUpdates` (node refs)
    };
    std::vector<ForkShared> forkShared;
    /// The chains of each record, as the columns of `regionChainStarts`/`regionChainHeadPlaces`
    /// for a region's group (`region.chainBegin + c`); a repetition body's record names its fork
    /// point's own chain indexes (`forkPointChainStarts`), whose tables are not the region's.
    std::vector<uint32_t> forkSharedChains;
    std::vector<gc_node_ref_t> forkSharedUpdates;
    /// The values a chain of a fork group reads but did not produce, with the slot and traced type
    /// the hand-off marks before offering the chain: one short table per chain (indexed by the
    /// chain's global index, the one whose start is `regionChainStarts[index]`). The producer
    /// question is the plan's own answer (the topo order and the region tree); the hand-off reads
    /// this table instead of re-deriving it.
    struct ForkSharedMark {
        gc_data_idx_t slot                            = 0;
        const camel::core::type::Type *type           = nullptr;
        bool operator==(const ForkSharedMark &) const = default;
    };
    std::vector<std::vector<ForkSharedMark>> forkSharedMarks;
    // What the plan says about a fork group is the graph's fact: which values one group's chains
    // share (`forkShared`) and where their rows run. Whether a run has to keep such a value's
    // reference in the slot until the frame ends is not the plan's to answer: it holds only when
    // the run really runs the group's chains on other threads, which the executor that calls the
    // ref-row walk says with its `parallelChains` argument (nvm, fvm and jit never do; the prl
    // chain schedulers do).

    /// The node whose value is the result of the graph (see resolveRuntimeTailValueRef); invalid
    /// when the graph returns nothing or the value is not a slot.
    gc_node_ref_t tailValueRef = kInvalidNodeRef;
    size_t tailValueTopoIndex  = 0;
    bool tailValueIsBranch     = false;
    /// Whether the value the graph returns can be one the graph borrowed, which the return rule
    /// must count again for the caller. A tail branch can return any arm's value, so the plan asks
    /// its borrowed-value column for any entry then; a direct tail asks about that one node. False
    /// lets the return rule skip resolving the tail and its branches: whatever they name is
    /// already the graph's own or the program's.
    bool tailReturnMayBeBorrowed = false;
    /// The tail value is the last thing the graph does but forwarding GATEs: a call that is the
    /// tail value, or feeds a tail merge through forwarding, replaces the rest of the graph (a
    /// tail call). This is the one rule every back end uses.
    bool tailAnchorOk = false;
    /// The calls in tail position (by node reference, sorted): the tail value itself and the calls
    /// that feed a tail merge, whether written as a FUNC or through a function value as a CALL.
    std::vector<gc_node_ref_t> tailCalls;
    bool isTailCall(gc_node_ref_t ref) const {
        return std::binary_search(tailCalls.begin(), tailCalls.end(), ref);
    }
    /// The call at `topo` index `topoIndex` is in tail position: `directCallTailEligible` and
    /// `directCallFeedsTailBranch` are the two halves of the rule `tailAnchorOk` describes -- the
    /// call is the graph's tail value, or it ends an arm of a tail branch -- and a back end asks
    /// the rule here instead of combining the two fields itself. Both spellings, a FUNC and a CALL,
    /// take the same position rule. `tailCalls` is their union by node reference, for the callers
    /// that hold a node rather than a position in `topo`.
    bool isTailCallAt(size_t topoIndex) const {
        return directCallTailEligible[topoIndex] != 0 || directCallFeedsTailBranch[topoIndex] != 0;
    }
    /// The data slots of the ports a caller binds, norm ports then with ports.
    std::vector<gc_data_idx_t> calleePortSlots;

    /// The loops of the graph that are regions of it. loopEventOffsets[i] ..< loopEventOffsets[i
    /// + 1] are the events at topo index i, each `execLoopEventCode(loop index, ExecLoopEvent)`,
    /// the outer loop's first; both are empty when the graph has no such loop.
    std::vector<ExecLoop> loops;
    std::vector<gc_data_idx_t> loopSlots;
    /// The JOIN nodes of the graph, in plan order. A join's segments are the ranges it owns; the
    /// outer walk of a plan skips the whole join from `begin` to `position`, one construct.
    std::vector<ExecJoin> joins;
    /// A JOIN terminal port: the second segment reads a gate in its own region, and the join
    /// writes the value the first segment ends with into the gate's slot before that segment
    /// runs. `segment` is the segment the gate belongs to (the first segment reads no terminal).
    struct ExecJoinTerminal {
        uint32_t join      = 0; // index in `joins`
        uint32_t segment   = 0; // index in the join's segments
        gc_data_idx_t slot = 0;
    };
    std::vector<ExecJoinTerminal> joinTerminals;
    /// By topo index: the node is the body's tuple FILL of a loop that keeps its state as its
    /// components (ExecLoop::stateComponents). The FILL builds a tuple nothing reads — the loop
    /// takes the components themselves and makes its value tuple at its start and end — so a
    /// back end that walks the plan does not run it. Empty when no loop of the graph does this.
    std::vector<uint8_t> elidedAt;
    std::vector<uint32_t> loopEventOffsets;
    std::vector<uint32_t> loopEvents;
    std::span<const uint32_t> loopEventsAt(size_t topoIndex) const {
        return {
            loopEvents.data() + loopEventOffsets[topoIndex],
            loopEventOffsets[topoIndex + 1] - loopEventOffsets[topoIndex]};
    }
    /// Whether the graph holds a LOOP node of its own: a fact about the body a back end walks, and
    /// the bytecode hand-off asks it here so that it does not walk the nodes itself. It is not
    /// `loops`, which holds the repetitions the region model covers: a guard record is a LOOP node
    /// that table leaves out.
    bool bodyHasLoop = false;

    /// The function of each OPER node is not kept here. Resolving one can import a module, and the
    /// answer is the run's: an address a back end resolved in place is that back end's state and
    /// not data about the graph, so it lives in a table the back end owns and keys by the plan.

    /// ---- In-place updates: where the decision lives
    /// (docs/design/values/semantics.cn.md 2) -------------------
    //
    // An update node is an OPER node that could reuse the storage of the value it is given: it
    // is the *copying* form of an operator that has an in-place one (`v = v->append(x)`,
    // `xs = xs->sort`, `xs[i] = v` on a value), or an in-place form itself. The plan decides, once,
    // whether the update reuses the storage of the value it is given (StorageReuse), and every back
    // end follows: a node the plan marks Copy runs the plain form of the operator (operatorUriFor),
    // which copies; the two forms that reuse the storage run the in-place form, which asks the
    // array itself where the plan could not prove it (StorageReuse::ByArrayCount).
    std::vector<StorageReuse> storageReuseAt; // by topo index; None for every other node
    /// The plan's decision for one node, or `std::nullopt` when the plan holds no entry for that
    /// reference at all -- the reference is not one of the graph this plan was built from. That is
    /// a different answer from `StorageReuse::None`, which says the plan holds the node and
    /// decided nothing about it: a run that executes a graph its plan does not cover answers
    /// `nullopt` here, and a reading that folded the two together could not tell "no entry" from
    /// "no decision".
    std::optional<StorageReuse> storageReuseOf(gc_node_ref_t ref) const;
    /// How many update nodes the plan decided each way.
    size_t storageReuseCount(StorageReuse decision) const;

    /// ---- The references that come back: route 4's plan half ------------------------------------
    //
    // Design principles 3.5: a value is freed by counting alone, the count equals the number of
    // its holders, and the count comes from one last-use analysis on the execution plan that every
    // back end follows. What follows is that analysis's output. It is laid out from the "position
    // of the last use" column below, and the four back ends execute it through one call --
    // `camel::execute::callOperator` (include/camel/execute/operator_call.h), which runs
    // `applyRefEntriesAtPosition` at the position where the operator has run and is that function's
    // only caller -- so that the count a run keeps and the count the plan printed are one table and
    // not two that agree.
    // What a count releases is the *resource*: the block's memory still belongs to the wrappers
    // that name it (see the note on `ForeignResourceControlBlock::releaseCountNow`).
    //
    // The rule: the output of a
    // value node is held by each of its uses, the last use takes the producing reference over, and
    // every other use is a copy. Said in references: a value is born with one (its producer's),
    // takes `copies` more (one per copy), and one comes back after each use -- so
    // `1 + copies = giveBacks + kept`, where `kept` is 1 when the program itself keeps the value
    // (it is the graph's result): then the surviving reference is the caller's.
    //
    // A frame can leave before a use's give-back row runs: a fault. The copies the plan prefetched
    // are real holds, so a frame that holds counts keeps one count per dynamic slot of the copies
    // not yet returned (`Frame`'s tail; `applyRefEntriesAtPosition`). A `Retain` row adds its
    // holds, and a `GiveBack` row subtracts its holds unless it returns the slot's base reference.
    // "Which row is that" is the plan's static answer: a produced value's last give-back
    // (`RefAction::releasesSlot`) for a value the program does not keep; `RefAction::returnsBase`
    // records it, and `frameHeldBase` records the same producing fact per held slot for
    // the unwind. An unwind returns `frameHeldBase + unreturnedCopies` for every held slot; an
    // activation that reached a normal end and keeps the value leaves one transferred reference and
    // returns the rest. A value whose base another owner holds has its own reference among its
    // copies, so all its give-backs subtract.
    //
    // A node that only forwards a value (a merge hands on the arm's value, a GATE passes its input
    // through, a port hands on what it was given) produces nothing of its own: its uses are the
    // uses of the values it carries, so the arm whose value the merge hands on is the one whose
    // reference comes back, whichever arm runs.
    //
    // An operator's answer is a value of its own: the operator returns it with a reference of its
    // own, fresh or retained from an operand it answers. The plan reads every counted operator
    // result as produced and gives that one reference back at its last use.
    //
    // A use that *packs* the value into another value -- a FILL builds a closure tuple or an
    // aggregate out of the values it is given -- does not end when the FILL has run: the packing
    // value holds that reference until it dies itself. So the reference comes back where the
    // packing value's last reference dies, not at the FILL's position (`packed` marks those rows).
    // A packing value the program keeps does not die in this graph at all, so what it packs is kept
    // with it (`refKeptAt` below): the closure holds the array that holds the box, and the box's
    // give-back cannot be placed at the array's last read.
    // A packing value handed to a call is the same case, and it is the one the count missed: the
    // callee may keep what it was given (a closure that captures its `step` -- `unfold` -- holds it
    // after the call has returned), so the packing value does not die at the call either, and the
    // reference it carries does not come back here. The call is where the value leaves this plan's
    // sight, not where it dies; the row is not laid, and the packed value is kept.
    // What is *not* this case: a value read by a call and packed into nothing. Each of its uses
    // holds a reference of its own while the call runs, and that reference comes back at the call.
    // This is the class that would release live boxes: a closure captured a handle, the slot that
    // made it was cleared, and the count reached zero while the closure still held it.
    //
    // What this table does decide: where each row runs. A row is written at the position it is due
    // at and is never moved from there -- the node that makes the value for the reference nothing
    // reads, and the node whose use ends for every other row (`planRefRows`). Every back end runs
    // a node's rows when that node has run: the operator's through `callOperator`, every other
    // kind's through the same hook at the place that node is executed
    // (`applyRefEntriesAtPosition`, include/camel/execute/operator_call.h). A CALL and a FILL are
    // nodes of that kind: they make values and they read values, so their positions carry rows
    // as an operator's do. The holds are the producer's, because the edge from a producer to
    // each of its readers is the only edge that orders a hold before every reader; a row moved
    // to "the next operator" has no such edge and a parallel back end may run it early.
    //
    // A position with no instruction of its own in a bytecode back end is a port or a GATE:
    // both only carry another value's slot and are not where the plan's rows for a counted value
    // are read (a GATE reads nothing of the value it forwards), so the slot table below leaves
    // them out and their entry is the carrying node's.
    struct RefGiveBack {
        gc_node_ref_t value = kInvalidNodeRef; // the value node the reference belongs to
        gc_node_ref_t at    = kInvalidNodeRef; // the node that has run when it comes back
        uint32_t count      = 0;               // how many references come back there (1 today)
        /// This is the last reference the value's frame slot holds for a value the graph does not
        /// keep: the give-back returns the slot's hold as well as the use's, so the owning frame
        /// clears the slot after applying it. A value the program keeps is not marked, except a
        /// kept arm result of a tail branch: its last give-back clears the arm slot after the
        /// merge's result slot holds the answer. That row is still marked here because it releases
        /// the slot; that it also returns no base is the planner's own question and stays with the
        /// planner's rows, not in this table.
        bool releasesSlot = false;
    };
    /// By topo index: the node makes the value the plan counts (it is neither a port, nor a
    /// constant, nor a node that only forwards).
    std::vector<uint8_t> refProducedAt;
    /// By topo index: the node is an update whose answer takes the reference of the value it
    /// updates over. The plan gives that operand's base to the node (StorageReuse::Input or
    /// ByArrayCount) or the node runs the in-place form of its operator; the kernel answers the
    /// operand without taking a second reference, so the operand's base row at this position is
    /// skipped while the operand and the answer are the same value. A runtime copy answers a new
    /// value and the operand's row returns its base as usual.
    std::vector<uint8_t> refTransfersOperandAt;
    /// By topo index: how many holds a back end takes when this node has run -- keyed the way an
    /// instruction is, as `refGiveBackAt` is for the references that come back, so that these two
    /// columns are the whole schedule a back end reads. The holds are always taken at the node that
    /// makes the value: that node has a data edge to every reader, so
    /// its position is the one place a hold is ordered before all of them, whatever order a
    /// parallel back end runs the readers in. A reader that wants one value's holds sums the
    /// `Retain` entries that name it (`refEntries`).
    std::vector<uint32_t> refHoldsAt;
    /// By topo index: how many references come back when this node has run. The same schedule as
    /// `refGiveBacks`, keyed the way an instruction is: a back end that emits a count at a position
    /// reads this; `refGiveBacksTotal()` is the plan's whole sum, these rows plus the entry
    /// give-backs of the formals no position names (`refEntryFormalGiveBacks`).
    std::vector<uint32_t> refGiveBackAt;
    /// By topo index: the node's producing reference does not come back inside this graph because
    /// the caller keeps the value -- it is the graph's result. The graph is still one of the
    /// value's holders when the plan ends, and `refHoldsAt` takes one hold per reference the plan
    /// does give back, so the balance is meant to end here. A value a
    /// loop holds is not one of these: its row is laid at the LOOP node's position and runs when
    /// the loop leaves (`applyRefEntriesForLoopExit`). A value packed into a container is not one
    /// of these either: the container holds it with its own count when the graph gives its
    /// reference back.
    std::vector<uint8_t> refKeptAt;
    /// By topo position, in increasing order: the formal port's reference arrives with the call and
    /// is owned by this graph (design `values-and-memory` 3,
    /// "被调者持有形参，在最后一次使用之后交还"). The value is not produced here and its base is
    /// not one of the copies the plan takes; it is the reference the caller transferred. Its rows
    /// -- the prefetched copies and a zero-use give-back -- run when the callee enters
    /// (`applyRefIncomingFormals`), before the first node of the body. A graph has a few formal
    /// ports, so the call-boundary walk reads these positions instead of a column as long as the
    /// node table; an empty list is a graph with no incoming reference formal the walk names. The
    /// positions are appended in topo order, so the list is sorted. A formal nothing reads is not
    /// an input of any node the order reaches, so the walk has no position for its port; its entry
    /// give-back is `refEntryFormalGiveBacks` instead.
    std::vector<uint32_t> refIncomingPositions;
    /// Whether the port at `position` is one of those formal ports.
    bool isIncomingRefFormalAt(size_t position) const noexcept {
        return position < topo.size() && !refIncomingPositions.empty() &&
               std::binary_search(
                   refIncomingPositions.begin(),
                   refIncomingPositions.end(),
                   static_cast<uint32_t>(position));
    }
    /// Whether `ref` is one of those formal ports. An empty list answers false before any table
    /// read, and the position comes from the same `topoIndexByRef` the rule uses.
    bool isIncomingRefFormal(gc_node_ref_t ref) const noexcept {
        if (refIncomingPositions.empty() || ref >= topoIndexByRef.size()) {
            return false;
        }
        const uint32_t position = topoIndexByRef[ref];
        return position != kNotInPlan && isIncomingRefFormalAt(position);
    }
    /// By node reference: a value the graph reads but does not own -- a captured port or a constant
    /// of the graph's static area. Such a value cannot transfer its base at a call; the caller
    /// retains a copy at the call and hands that copy off. Marked so the executor reaches its rows
    /// (at the call positions) rather than skipping them as "not a value this graph makes".
    std::vector<uint8_t> refExternalAt;
    /// By node reference: the value is one the graph reads but does not own and that can carry a
    /// count -- a capture port or a `with` port (the plan's external values). A graph that
    /// hands such a value back as its result takes one reference at the return for the caller; the
    /// rule is `retainBorrowedGraphReturn` (camel/execute/graph_runtime_support.h). Static
    /// constants are not here: the graph arena keeps the compile-time values it makes for the
    /// program, so the graph neither takes nor gives a reference for them.
    std::vector<uint8_t> refBorrowedAt;
    /// By topo index: refGiveBacks[refGiveBackOffsets[i] ..< refGiveBackOffsets[i + 1]] come back
    /// once the node at that position has run, in the order the producing values are laid out.
    std::vector<uint32_t> refGiveBackOffsets;
    std::vector<RefGiveBack> refGiveBacks;
    std::span<const RefGiveBack> refGiveBacksAt(size_t topoIndex) const {
        if (topoIndex + 1 >= refGiveBackOffsets.size()) {
            return {};
        }
        return {
            refGiveBacks.data() + refGiveBackOffsets[topoIndex],
            refGiveBackOffsets[topoIndex + 1] - refGiveBackOffsets[topoIndex]};
    }
    /// The totals the balance `produced + copies = giveBacks + kept` is read from: the rows that
    /// come back because a use or the value's own slot ended, and the references the program keeps.
    size_t refProducedTotal() const;
    size_t refCopiesTotal() const;
    size_t refGiveBacksTotal() const;
    size_t refHandoffsTotal() const;
    size_t refIncomingTotal() const;
    size_t refKeptTotal() const;
    /// Whether the balance holds: every reference a value is born with (or arrives with, as an
    /// incoming formal) is either handed off, given back by the plan or kept. False would mean this
    /// code and the rule disagree.
    bool refBalanceHolds() const;

    /// ---- The position of the last use: route 4's column -------------------------------------
    //
    // The last use is computed on the walk that already decides storage reuse -- it carries the
    // execution order and who reads what -- and not written a second time. So `planStorageReuse`
    // fills this column, and the references that come back are placed from it: a value is never
    // read again after `lastUseAt`, which is the moment its producing reference is handed over
    // (unless the program keeps it).
    //
    // What it answers, for one value: after which position in the plan is this value never read
    // again. `kNoLastUse` is the honest answer for a value nothing reads -- such a value's
    // producing reference comes back at its own position.
    static constexpr uint32_t kNoLastUse = 0xFFFFFFFFu;
    std::vector<uint32_t> lastUseAt; // by topo index; kNoLastUse for a value nothing reads
    uint32_t lastUseOf(gc_node_ref_t ref) const {
        const size_t index = ref < topoIndexByRef.size() ? topoIndexByRef[ref] : kNotInPlan;
        return index == kNotInPlan || index >= lastUseAt.size() ? kNoLastUse : lastUseAt[index];
    }

    /// ---- The entries: the holds and the give-backs, as one list per position -----------------
    //
    // `refHoldsAt` and `refGiveBackAt` are the same schedule counted; this is the schedule as the
    // entries a back end reads, one row per thing to do, so that "what the plan says" and "what the
    // count does" can be compared row by row rather than by two totals that happen to agree. A
    // `Retain` at a position is the node's output taking the holds beyond its own; a `GiveBack` is
    // a reference coming back once that position has run; a `Handoff` moves a reference at a call,
    // from the caller's value or slot to the callee's formal, without changing the count (design
    // `values-and-memory` 3). Handoffs and the Retains that take a copy for a call run before the
    // call; give-backs at the same position run after it. The entry give-backs of the formals the
    // walk has no position for (`refEntryFormalGiveBacks`) are the rows appended after the position
    // ranges: they run at the call entry and no position names them.
    enum class RefEntryKind : uint8_t {
        Retain   = 0,
        GiveBack = 1,
        Handoff  = 2,
    };
    struct RefEntry {
        RefEntryKind kind   = RefEntryKind::GiveBack;
        gc_node_ref_t value = kInvalidNodeRef; // the value the reference belongs to
        uint32_t count      = 0;
        bool releasesSlot   = false; // this give-back also returns the value's frame-slot hold
        bool preCall        = false; // run before the call at this position (handoff / call retain)
        // A handoff that moves the caller's own base reference (a produced or incoming value) to
        // the callee's formal; every other handoff moves a copy the caller retained for the call.
        bool returnsBase = false;
    };
    /// A row of the plan with everything the plan can decide decided: which slot it reads, whether
    /// that read is the position's own value, how many holds it takes or gives back, and which of
    /// the two. What the run still has to ask -- the slot's code, the slot's value, the object
    /// behind it -- is about the frame, so it stays out of here.
    struct RefAction {
        // The slot's value is read only when `usesProduced` is unset; the copy count indexes it in
        // both cases.
        gc_data_idx_t slot = 0;
        uint32_t count     = 0; // holds taken, or given back
        RefEntryKind kind  = RefEntryKind::GiveBack;
        bool usesProduced  = false; // a bytecode back end has not stored this value yet
        bool releasesSlot  = false; // clear the slot after this give-back: it was the slot's hold
        // This give-back returns the slot's own producing reference: the value is produced and
        // the program does not keep it, and this is its last give-back (`releasesSlot`). That
        // reference is not one of the prefetched copies, so the action does not subtract from
        // the count. Every other give-back, including a value without a base in the frame,
        // subtracts.
        bool returnsBase = false;
        /// This row runs before the call at its position (a call-site retain or a handoff), not
        /// after the node.
        bool preCall = false;
        /// The value is a graph constant, held by the static area (`slot` is its negative data
        /// index): the executor resolves the object from the frame's graph, not from a frame slot.
        bool fromStatic = false;
        /// The node the value belongs to, for a static action's type (the frame has no slot for
        /// it).
        gc_node_ref_t value = kInvalidNodeRef;
        /// This give-back returns the state tuple FILL of a loop that keeps its state as its
        /// components (`ExecLoop::elidedFillNode`): the plan elides that FILL, so a back end that
        /// skips it has no tuple in the slot and the round's row would only read an empty slot.
        /// A run whose back end elides the fill skips these rows a round; one that runs the fill
        /// (the macro evaluator) finds the tuple there and runs them.
        bool elidedStateFill = false;
    };
    std::vector<uint32_t> refEntryOffsets;
    std::vector<RefEntry> refEntries;
    std::span<const RefEntry> refEntriesAt(size_t topoIndex) const;
    std::vector<uint32_t> refActionOffsets;
    std::vector<RefAction> refActions;
    std::span<const RefAction> refActionsAt(size_t topoIndex) const;
    /// The entry give-back of an incoming formal the plan has no position for: a formal port
    /// nothing reads, so the execution order never names it and `refIncomingPositions` does not
    /// list its port. Its base still arrives with the call and is this graph's, the same reference
    /// a zero-use formal whose port the walk names arrives owning, so the entry gives it back at
    /// once (`applyRefIncomingFormals`), where that formal's zero-use row sits. A call whose
    /// arguments are borrowed (a marked operator's) takes the base first
    /// (`applyBorrowedIncomingFormals`), as it does for the formals the walk names. A borrowed
    /// formal -- a region recipe's parameter -- is left to its owner by the same borrowed test
    /// every base row meets. Rows keep the ports' declared order: the normal formals, then the
    /// declared `with` ones.
    std::vector<RefAction> refEntryFormalGiveBacks;
    /// What an arm hands back when it is the arm taken: one list per branch and per chosen arm
    /// (`branch.armBegin + chosen`), in the same arm order as the entries and tails. The rows name
    /// values the plan lays down before the branch, and the arm that was not chosen would have
    /// used or delivered. A kept arm result the chosen arm cannot deliver is released together
    /// with the use rows only its unselected arm would have run; a value whose rows all lie in
    /// that arm is released row by row. A kept arm result whose later rows still run is reduced by
    /// its kept reference here without clearing the slot: those rows keep their value, and the last
    /// row empties the arm slot after the merge has carried the answer on. A row of another value
    /// that will still run after the selection is not in the list, so a selected arm's reads keep
    /// their value.
    std::vector<uint32_t> armReleaseOffsets;
    std::vector<RefAction> armReleaseActions;
    std::span<const RefAction> armReleasesAt(const ExecBranch &branch, size_t chosen) const {
        const size_t at = branch.armBegin + chosen;
        if (at + 1 >= armReleaseOffsets.size()) {
            return {};
        }
        return {
            armReleaseActions.data() + armReleaseOffsets[at],
            armReleaseOffsets[at + 1] - armReleaseOffsets[at]};
    }
    /// The dynamic slots whose hold is the frame's: each names a value this graph makes. The hold
    /// is the reference the plan gives back at the value's last use; until then it lives in the
    /// frame slot, and a frame that
    /// leaves before that row runs gives it back here together with the unreturned copies its count
    /// tail records (`Frame::unreturnedCopiesAt`). Built with the rows.
    std::vector<gc_data_idx_t> refFrameHeldSlots;
    std::span<const gc_data_idx_t> frameHeldSlots() const { return refFrameHeldSlots; }
    /// By entry of `refFrameHeldSlots`: the value at that slot is kept by the caller (the graph's
    /// result), so an activation that ends normally leaves the slot for the caller instead of
    /// giving it back. A fault or an abandoned activation gives it back.
    std::vector<uint8_t> refFrameHeldKept;
    std::span<const uint8_t> frameHeldKept() const { return refFrameHeldKept; }
    /// By entry of `refFrameHeldSlots`: 1 when that slot's own reference is the value's producing
    /// reference, 0 when it is a copy another owner holds. The plan's last
    /// give-back for a value the program does not keep returns that base reference
    /// (`RefAction::returnsBase`); every other give-back returns a prefetched copy. An unwind adds
    /// the still-unreturned copies to this base before giving the slot's references back. One
    /// answer, used by the action that returns the base and by the unwind.
    std::vector<uint8_t> refFrameHeldBase;
    std::span<const uint8_t> frameHeldBase() const { return refFrameHeldBase; }

    // ---- The slot rows: who holds each counted reference (slot-ownership.cn.md) ----------------
    //
    // The table the redo is built on: every counted frame slot holds one reference of its own, and
    // a position only copies (the target takes a reference of its own, the source keeps its),
    // moves (the target takes the source's reference, the source slot is empty) or drops (the
    // source slot's reference is given back, the slot is empty) it. A read takes nothing: an
    // operator's result owns its own reference, and an operator that answers its argument adds one
    // itself. A round that hands out a run spreads it into the collection's elements (`Spread`: the
    // run's members become the holder's, the run's slot empties unless the run is kept and each
    // member copied, the holder keeps its own reference). A value the count does not own has its
    // install as a row too (`Word`: the target takes the source slot's word as it stands, no
    // reference is counted and the source slot keeps its word); whether an install writes a row is
    // never in question, the value's type only says which kind of row it writes. Two
    // more row kinds are the check's view
    // of the node and not actions of a back end: `Make` is the node at the position making its own
    // value in its slot, `Read` is a use the node makes of a slot (the check asks the source is
    // full, the node itself does nothing else).
    // Rows are keyed by topo position; position `topo.size()` is the graph's end, where the result
    // is handed to the caller and every other slot is empty. A row at a branch's head or merge may
    // belong to one arm alone: `scope` is zero for a row every path runs, or one plus the arm's
    // place in the plan's arm table (1 + branch.armBegin + arm), so the check runs the row only on
    // the path that takes that arm. A repetition's scopes follow the arms, three per repetition in
    // plan order: entry, round and exit (`1 + branchArmEntries.size() + 3 * loopIndex`).
    //
    // The rows are laid out as the executor reads them: `slotRows` is in the order the segments
    // below place them, and every segment is the rows of one (position, scope) pair -- the path
    // that stands at the position with that scope as its innermost one. The segment holds the
    // position's scope-zero rows and the rows of the scopes the path is on (the innermost one and
    // the ones outside it); a row of scope zero is therefore in every segment of its position. A
    // position the paths reach with one scope only (a position on no arm or repetition, scope
    // zero) is one segment. Entering a repetition is a moment before its first position, not a way
    // of walking that position: the entry segment of the first position holds the entry rows
    // alone, and the position's own (scope zero) rows belong to the round's and the exit's
    // segments there. A branch's head has the same two moments: its own rows are in the segment
    // of the scope it is reached on, and the arms' rows at the head are in each arm's segment
    // alone. `slotRowSegments` is sorted by position, then by scope; `slotRowSegment(position,
    // scope)` is the empty span when no segment of that pair holds rows.
    enum class SlotRowKind : uint8_t {
        Copy   = 0, // the target takes a reference of its own; the source keeps its
        Move   = 1, // the target takes the source's reference; the source slot is empty
        Drop   = 2, // the source slot's reference is given back; the source slot is empty
        Make   = 3, // the node at this position makes its own value in the target slot (`to`)
        Read   = 4, // the node at this position reads the source slot (`from`)
        Unpack = 5, // the tuple in `from` is unpacked into its members, one to each target in
                    // `slotRowUnpackPorts[from.portsOffset ..< +from.portCount)`: whole action,
                    // the tuple slot empties and every port slot fills; a tuple of more than one
                    // reference or a constant keeps the tuple and copies each member instead. A
                    // target that is not a frame slot is where the member is installed (an
                    // array's element), and leaves every frame slot's fullness as it was
        Spread = 6, // the run in `from` is spread into the holder `to` (an array's or stream's
                    // elements): whole action, both full before it, the run's slot empties and the
                    // holder keeps its own; a run of more than one reference keeps the run and
                    // copies each member instead (`unpackCopies`), as Unpack does
        Word = 7,   // a plain value's word: the target takes the word the source holds as it
                    // stands; no reference is counted and the source slot keeps its word. The
                    // check only asks the source slot was written and the target slot is valid;
                    // the word is not a reference, so it records no fullness
    };
    /// Where a row reads from or writes to. `FrameSlot` is a data slot of this plan's frame; the
    /// other holders are outside the frame's slot table: a graph constant (source only), a callee's
    /// formal, an operator's operand (the value an in-place form hands over), the graph's result,
    /// a function value's capture (source only), a capture or member of the value the node at the
    /// row's position makes (target only), an element of the array held in a frame slot (target
    /// only: the value is installed into the container, which keeps its own reference).
    enum class SlotHolderKind : uint8_t {
        FrameSlot    = 0,
        Constant     = 1,
        CalleeFormal = 2,
        Operator     = 3,
        Return       = 4,
        Capture      = 5,
        Aggregate    = 6,
        Element      = 7,
    };
    struct SlotRef {
        SlotHolderKind kind = SlotHolderKind::FrameSlot;
        uint32_t index      = 0; // FrameSlot/Element: the data slot; Constant/Operator: the node;
                                 // CalleeFormal: the formal's ordinal; Capture/Aggregate: the
                                 // capture's or member's ordinal
    };
    struct SlotRow {
        SlotRowKind kind = SlotRowKind::Drop;
        SlotRef from;             // Drop/Read/Word: the source; Copy/Move: the source; Make: unused
        SlotRef to;               // Copy/Move/Make/Word: the target; Drop/Read/Unpack: unused
        uint32_t portsOffset = 0; // Unpack: where its port slots begin in slotRowUnpackPorts
        uint32_t portCount   = 0; // Unpack: how many port slots follow, one per member
        bool unpackCopies =
            false; // Unpack: the tuple stays (more than one reference, or a constant member copied)
        // 0: every path. Before the repetitions: 1 + the arm's place in the plan's arm table (the
        // rows of one branch arm). Past the arms, three per repetition in plan order: the moment
        // of entering the repetition, the round path (the test true path, the body and the rows
        // the round runs at the repetition's position), and the exit path (the test false path,
        // the condition's positions and the exit rows at its position). A row carries one scope;
        // the laid-out segments hold it on the paths whose innermost scope is that scope or one
        // outside it (see slotRowSegments).
        uint32_t scope = 0;
    };
    /// One segment of the laid-out table: the rows a path runs at `position` when its innermost
    /// scope is `scope` (zero when the position is on no arm or repetition). `begin` and `end`
    /// index `slotRows`; segments are sorted by position, then by scope.
    struct SlotRowSegment {
        uint32_t position = 0;
        uint32_t scope    = 0;
        uint32_t begin    = 0;
        uint32_t end      = 0;
    };
    std::vector<SlotRowSegment> slotRowSegments;
    std::vector<SlotRow> slotRows;           // the laid-out rows, segment by segment
    std::vector<SlotRef> slotRowUnpackPorts; // Unpack rows' port slots, by row
    /// The rows of one segment of the laid-out table, in the order the executor runs them (reads,
    /// copies, unpacks, spreads, words, moves, makes, drops). Empty when no segment of that pair
    /// holds rows. A position whose rows are only scope zero's has one segment with scope zero; a
    /// path that asks for its own scope there gets that segment.
    std::span<const SlotRow> slotRowSegment(size_t position, uint32_t scope) const;
    /// Every segment of one position, by scope (empty when the position has no rows).
    std::span<const SlotRowSegment> slotRowSegmentsAt(size_t position) const;
    /// The frame's formal slots: they arrive owning a reference (the caller's rows moved or copied
    /// the argument in, or the frame copied a capture in from the function value). Every other
    /// counted slot is empty at entry.
    std::vector<gc_data_idx_t> slotFormalSlots;
    /// Empty when the table was computed for this graph; otherwise why not. The name is the
    /// construct the table does not answer for yet (`loop`, `join`, `packed`, `no-slot`, ...):
    /// the reading of the all-cases check groups the graphs by it.
    std::string slotRowRefusal;
    /// What the static check of §9 says about the table: `checked` says a table was computed (an
    /// empty table with no refusal is a graph with nothing counted); `passed` is the answer for
    /// it; `reason` is the first violation, or the refusal above.
    struct SlotCheck {
        bool checked = false;
        bool passed  = false;
        std::string reason;
    };
    /// Checks the table of this plan (docs/internals/slot-ownership.cn.md §9): every source full,
    /// every target empty, the frame left with only the result, no reference asked for twice
    /// along any path the plan has; the graph's own reads answered at the position that reads
    /// them and the result handed to the return site at the graph's end. The graph is the plan's
    /// own graph; the rows are the plan's table.
    SlotCheck checkSlotOwnership(const GCGraph &graph) const;
    /// The same check over a table handed in: the plan's graph and columns, with `rows` and
    /// `segments` in place of the plan's own. A reader that breaks a table on purpose (a test)
    /// sees what the check makes of it without touching the plan's rows.
    SlotCheck checkSlotOwnership(
        const GCGraph &graph, std::span<const SlotRow> rows,
        std::span<const SlotRowSegment> segments) const;
    /// The all-cases reading of the table beside the check above: it walks the same paths over the
    /// counted slots and the plain words and names, for each graph, the classes of edge the table
    /// leaves unanswered -- a read of a slot before it was written, a counted value read after it
    /// was given back, a target no row installs into or more than one row does. `classes` holds the
    /// distinct class words the reading found, empty for a table that answers every edge. This is
    /// a reading that the sweep groups, not a rule the build answers to.
    struct SlotAudit {
        bool checked = false;
        std::vector<std::string> classes;
        std::string reason;
    };
    SlotAudit auditSlotTable(const GCGraph &graph) const;
    /// How many entries of each kind the plan holds, which is the balance read row by row:
    /// `produced + retains == giveBacks + kept`.
    size_t refEntriesOfKind(RefEntryKind kind) const;
    bool refEntriesBalance() const;

    /// The operator a back end runs for the OPER node `ref`: the URI the node names, or the form
    /// the plan's decision names instead of it (`OperatorTable::inPlaceForm` and `plainForm`). Two
    /// swaps, one question -- does this node reuse the storage of the value it was given:
    ///
    ///   * the node names an *in-place* form and the plan marked it Copy: it runs the plain
    ///     (copying) form, which allocates;
    ///   * the node names the *copying* form of an operator that has an in-place one and the plan
    ///     marked it Input or ByArrayCount: it runs the in-place form, which is the one that writes
    ///     where the plan handed the storage (the
    ///     value an update is given at its last use is handed over, so `v = v->append(x)` on a
    ///     value runs the form that appends in the storage instead of making a new array).
    ///
    /// Everything else runs the URI it names, and a node the plan decided nothing about runs it
    /// too (StorageReuse::None): the reading that needs a word for that
    /// (camel/runtime/storage_reuse.h) says `copied` for the copying form and `by-count` for a
    /// form that asks the array, because those are what the run does.
    ///
    /// A `std::string` and not a view: the answer for a marked node comes from the operator table's
    /// own `std::string` (`inPlaceForm`) and there is no buffer the caller could be given.
    std::string operatorUriFor(gc_node_ref_t ref) const;

    /// The graph version the plan was built from.
    const GCGraph *graph = nullptr;

    std::span<const gc_data_idx_t> directCallArgSlotsOf(size_t topoIndex) const {
        return {
            directCallArgSlots.data() + directCallArgOffsets[topoIndex],
            directCallArgOffsets[topoIndex + 1] - directCallArgOffsets[topoIndex]};
    }
    /// The branch of the PICK node `pick`; null when it is not in the plan.
    const ExecBranch *branchOfNode(gc_node_ref_t pick) const {
        const auto at = branchIndexByNode.find(pick);
        return at == branchIndexByNode.end() ? nullptr : &branches[at->second];
    }
    /// The branch whose choice travels in `choiceSlot`; the bytecode back ends know the slot and
    /// nothing else of the branch at the instruction.
    const ExecBranch *branchByChoiceSlot(gc_data_idx_t choiceSlot) const {
        for (const ExecBranch &branch : branches) {
            if (branch.choiceSlot == choiceSlot) {
                return &branch;
            }
        }
        return nullptr;
    }
    /// The branch whose head or merge is at position `topoIndex`; null for any other position.
    const ExecBranch *branchAtStep(size_t topoIndex) const {
        const uint32_t at = topoIndex < branchAt.size() ? branchAt[topoIndex] : kNoBranch;
        return at == kNoBranch ? nullptr : &branches[at];
    }
    /// Where each arm of the branch starts executing, by position (see branchArmEntries).
    std::span<const uint32_t> armEntriesOf(const ExecBranch &branch) const {
        return {branchArmEntries.data() + branch.armBegin, branch.armCount};
    }
    /// Where each arm of the branch ends, by position (see branchArmTails).
    std::span<const uint32_t> armTailsOf(const ExecBranch &branch) const {
        return {branchArmTails.data() + branch.armBegin, branch.armCount};
    }
    /// The innermost scope a path stands at `position` on: the arm of the branch whose range
    /// holds the position, or the round of the repetition whose body holds it; zero when neither
    /// does. A walk that enters the plan in the middle of an arm or a repetition -- a join's
    /// segment, a producer's rounds -- starts on the scope that arm or round runs on instead of
    /// meeting its head; this is the answer for that start.
    uint32_t scopeAtPosition(uint32_t position) const;
};

/// Whether two plans plan the same graph version in the same order. Every other table of a plan is
/// a function of the graph and of that order, and the order is deterministic, so two plans that
/// agree on these two are the same plan. It is the kind's `equal` (facts.h): the validator of a
/// fact recomputes it and compares the result with the value the store keeps.
inline bool samePlanAs(const ExecPlan &left, const ExecPlan &right) {
    return left.graph == right.graph && left.topo == right.topo;
}

/// The id of the kind `std.execPlan`, or `facts::kNoKind` when the kind is not registered. The kind
/// belongs to the module that reads the plan, so it is registered by `std::exec` and not by the
/// core (facts.h; the kernel states how a kind is registered and nothing else).
facts::KindId execPlanKind();

/// The plan of `graph`, asked from the fact store: computed the first time it is asked for, kept
/// while the graph lives, and dropped with the graph. Throws `std::logic_error` when the kind is
/// not registered (the reader names the missing kind and computes nothing in its place, facts.h)
/// and one naming the graph when the graph has no plan to give (its values still have several
/// writings: they have to be extracted first).
std::shared_ptr<const ExecPlan> execPlanOf(const GCGraph &graph);

/// The plan of `graph` with its slot table: the plan builder's answer, built with the hooks the
/// plan fact is computed with (the store's answers across calls) and with the rows asked for.
/// The table (docs/internals/slot-ownership.cn.md) is computed only where it is read: a debug
/// build checks every plan it builds, and the scan passes (`test::plan_refs`,
/// `test::slot_check_selfcheck`) read it through this ask. A release program's plan fact computes
/// no rows -- nothing runs the table yet -- so this asks the builder directly; the plan it
/// answers is the one the fact would hold, with the rows beside the same columns.
std::shared_ptr<const ExecPlan> execPlanForScan(const GCGraph &graph);

/// The plan of the version `layout` describes, borrowed from the version's own record
/// (`camel/core/frame_layout.h`) instead of asked of the store on every call: an immutable record
/// holds the fact store's share of the plan and the environment-table generation the plan was read
/// under, and is published by one release store once the plan is decided. An ask loads that record
/// and answers its plan while the generation still matches, so a version's plan is never paired
/// with a generation it was not read under; when the generation moved, the ask fills a new record
/// under the layout's fill lock and publishes it, keeping the earlier records alive until the
/// version dies. The layout is made with the graph, freed in `~GCGraph` and never moved by a
/// collection, so the borrow lives as long as every frame of the version does -- which is what
/// lets a call site hold a reference and no owner. `asked`, when given, is set to true exactly on
/// the ask that filled the record; a caller counts asks and reaches with it
/// (camel/execute/operator_call.h, `printExecPlanCountsIfWanted`).
const ExecPlan &execPlanAtVersion(const FrameLayout &layout, bool *asked = nullptr);

/// Test-only point inside the publication of a version's plan: when set, the thread that decides
/// the new plan calls it while it holds the layout's fill lock, just before the plan is published.
/// The observer runs on the filling thread and may wait for another thread; nothing in the engine
/// sets it, and a caller that sets it clears it before its program continues (the test pass that
/// uses it is `test::plan_publish`, test/passes/test/plan_publish.cpp).
using ExecPlanPublishObserver = void (*)();
void setExecPlanPublishObserverForTest(ExecPlanPublishObserver observer);

/// The `core.sequenceUse` fact of a function graph: what its result asks of its first sequence
/// parameter (`camel/core/sequence_use.h`). The plan asks it for a call that consumes a loop's
/// collection slot, so a reader that is a function reading only the sequence's end stays a
/// one-cell slot; a caller without the fact leaves the slot as a whole sequence.
using CalleeSequenceUseOf = std::function<camel::core::SequenceUse(const GCGraph &)>;

/// Computes the plan of `graph` (a frozen graph with nodes). The kind `std.execPlan`'s computation;
/// a reader asks `execPlanOf`, which keeps the result.
///
/// `withSlotTable` asks for the slot table to be computed beside the plan's other columns
/// (docs/internals/slot-ownership.cn.md): the scan passes ask for it, and so does a debug build's
/// plan fact (which checks every plan); a release program's plan fact asks for none. The rows are
/// the plan's own, not another reading of the graph.
///
/// `calleeOf` answers the graph a FUNC node calls, for the one question the plan asks across a
/// call: which part of a packed call's value is the place a `var` argument was handed in at
/// (`runtime::handedBackPlaceOf`). A computation is anchored on one graph and reads another through
/// whoever holds it (`facts::GraphAccess::callee`), so it is handed in; a caller that has none
/// leaves every such part reading as a value the callee made, which is what the plan did before it
/// could tell them apart.
///
/// `sequenceUseOf` answers the `core.sequenceUse` fact of a callee graph. A collection slot read
/// by a call to a function whose result asks only the sequence's last element (or that element
/// with a default for an empty sequence) stays a one-cell slot rather than a materialized array.
/// A caller that has no fact store leaves such a call a whole-sequence reader.
std::unique_ptr<ExecPlan> buildExecPlan(
    const GCGraph &graph, const CalleeGraphOf &calleeOf = {},
    const CalleeSequenceUseOf &sequenceUseOf = {}, bool withSlotTable = false);

/// Fills the region columns of `plan` (`items`, `regions`, `regionItems`, `regionChains`, the chain
/// facts `itemHeadPlaces`, `itemAfterPlaces`, `regionChainHeadPlaces` and `regionChainAfterPlaces`,
/// the two edge tables, `branchArmRegion` and `regionOf`), or says in `regionRefusal` why this
/// graph has no regions and leaves `regionsBuilt` false. `buildExecPlan` calls it once, after the
/// columns the work reads are in place; a back end that runs regions as a task graph reads what it
/// wrote and one that walks the graph node by node reads nothing.
///
/// Two facts of the graph and not of a region are asked across a call: the halves of a recursion
/// that receive a piece of a value are not ordered against each other, which needs the graph a call
/// goes to (`calleeOf`), and which operators take a piece is the operator table's answer.
void planRegions(const GCGraph &graph, ExecPlan &plan, const CalleeGraphOf &calleeOf);

/// The nodes of `plan` in the order the cut names them: the items of each region chain after chain,
/// with a branch's head, its arms and its merge kept around the arm regions they hold, and every
/// node that is not an item (a value or a port the plan elides, a merge, a node in a range no arm
/// covers) at the place the plan gave it -- the plan's place decides among the places the steps
/// leave, so such a node moves only as far as the place its own edges require: after the last step
/// it waits for and before the first step that waits for it. In that order each chain is one run of
/// positions, which is what a back end that emits the plan as one run reads
/// (`prl-single-path-spec.cn.md`, P1: the linear order is arranged chain by chain).
///
/// Writes nothing and returns false -- leaving `order` empty -- when the plan holds no regions,
/// when the order the plan already has is that one, or when the order the chains name is not one
/// the graph runs in (a chain order that would put a node before one it waits for: the cut leaves
/// out the written order between two halves of a divide, and a run may not), including a node of
/// no step that no place satisfies. The caller builds the plan again on the order this wrote;
/// nothing here touches the plan. An answer that leaves the plan as the one that runs (false) also
/// guards the plan's chain facts (`itemHeadPlaces`, `regionChainHeadPlaces`,
/// `regionChainAfterPlaces`): each premise a reader of the chain facts relies on is checked here,
/// and the guard aborts naming the region, chain, item and places when one does not hold. `why`
/// says which of those answered, and `movedByRegion` -- when a caller asks for it -- counts the
/// nodes of no step it had to move, by the region of the step each one now stands before.
bool chainContiguousOrder(
    const GCGraph &graph, const ExecPlan &plan, std::vector<gc_node_ref_t> &order,
    std::string *why = nullptr, std::vector<uint32_t> *movedByRegion = nullptr);

/// What a debug build prints when it finds a node the plan holds no entry for: how many plans this
/// process built, and the graph the last one was built for (`buildExecPlan` records both). It says
/// which shape the fault has -- a plan never made for this graph, or a plan made for another one --
/// without adding a field to `ExecPlan` and without a second reading.
struct PlanBuildReport {
    uint64_t count = 0;
    std::string graph;
};
PlanBuildReport planBuildReport();

/// Records that a plan was built for `graph`, for the report above: the plan builder in `std::exec`
/// calls this, and the kernel keeps the count so the build and the read name one fact.
std::string recordPlanBuilt(const GCGraph &graph);

/// ---- The anchor, asked from an executor -------------------------------------------------------
//
// One question, two ways of naming the node it is about: a back end that runs nodes holds the node
// (`noteCountedCreationForNode`), and one that runs bytecode holds a pc of the image it executes
// (`noteCountedCreationAt`, which finds the node through the pc table the bytecode engine keeps
// beside the plan -- fvm/version_state.h, where that form is defined). Both reach the same decision
// -- `refProducedAt` at the node's position in the plan -- so the four back ends answer with the
// same instrument and not with four copies of it.
//
// `boxes` is how many boxes the node's execution made, read by the caller from the allocator
// (`core::rtdata::countedBlocksMade`) around the operator call: the caller is the only place that
// can bracket the creation, and the count has to come from the allocator rather than from here.
//
// These report and return nothing. The node has already run, the value is already in its slot and
// the count of the program's values is the plan's business; nothing an anchor learns may refuse a
// creation, reorder a node or take a different path -- an instrument that decides is a test hook.
void noteCountedCreationForNode(const void *graph, gc_node_ref_t node, uint64_t boxes) noexcept;
// A scheduler that runs a node under the plan it holds names that plan, not the graph's current
// record: the two may be different versions, and the anchor asks the plan the node ran under.
void noteCountedCreationForNodeInPlan(
    const ExecPlan *plan, gc_node_ref_t node, uint64_t boxes) noexcept;
void noteCountedCreationAt(const void *graph, size_t pc, uint64_t boxes) noexcept;

/// ---- The count, executed at a node's position -------------------------------------------------
//
// `refEntriesAt` is what the plan says about a position; this is the one function that does it, and
// all four back ends call it at the site where a node has run -- the same site the anchor above is
// asked at, for the same reason: it is the one place every back end reaches with both the node and
// the value it just made.
//
// It runs the `Retain` rows through `retainCountNow` (one holder more) and the `GiveBack` rows
// through `giveBackCountNow` (one holder less, and the resource goes when that was the last). One
// filter decides which rows run: a row is skipped whole when the value it names is not a slot of
// that reference type. A value's rows do not depend on the node that made it being an OPERATOR: a
// CALL and a FILL make values too, and rows that were laid out and never run would leave the box a
// call made with its count for ever while the plan read balanced. `rowsOfValueAreExecuted` asks
// only whether the plan counts the value at all, so the rows of every value the plan counts run
// wherever they were laid.
//
// `produced` is the value the node just made -- the slot the operator wrote, or wrote through the
// scheduler (bytecode stores `bc->result` after this returns, so a back end that runs bytecode
// passes the value here and not the slot). The other values a row names are read from their slots;
// they were made earlier in the same round, and the plan's rows are placed after their producers.
//
// Executing the rows is not instrumentation and is not gated on `--gc-check`: what a run releases
// is the program's behaviour (design principles 3.5), and the flag only says whether the process
// reports what it released.
//
// This is the one entry point, and it is the same one for all four back ends -- no back end derives
// which rows are due from what it knows about the instruction it is running. The two things a back
// end supplies are the position it has just run and the value that run made; the position and scope
// travel on the instruction itself (the row sites of the compiled bytecode), so no back end looks
// a position up from a result slot. Its callers are `camel::execute::callOperator` for the
// operator kind and `camel::execute::runNode` for every other node kind a back end runs
// (include/camel/execute/operator_call.h): both reach this one function, so a place that runs a
// node has no way to skip the rows and no way to run them twice.
/// Whether the rows at a node of this kind are not run where the node runs but where its
/// repetition ends: an operator runs its own inside the call, and a LOOP's or an EACH's run once,
/// when the repetition leaves (`applyRefEntriesForLoopExit`), because the node stands at the end of
/// every round. A back end that runs the rows of every other node through `runNode` asks this and
/// nothing else, so that a kind added later is decided in one place.
constexpr bool rowsRunAtRegionExit(GCNodeKind kind) noexcept {
    return kind == GCNodeKind::Oper || kind == GCNodeKind::Loop || kind == GCNodeKind::Each;
}

// A node's own slot holds the value of its plan position only where the node makes that value or
// stands for a value that was made for it: a GATE forwards its first ordinary input's slot
// (`valueBehindGates`), a PICK's head holds the branch's value only once its merge has written it,
// and a PORT's slot belongs to the region's binding (the node runs nothing at its position). A
// back end that reads the value a position produced asks this and nothing else, and a bytecode
// compiler asks it for whether a position needs an instruction that writes its node's slot, so
// that a kind added later is decided in one place (`rowsRunAtRegionExit` above is the same kind of
// answer for where a node's rows run).
/// What the value of a plan position is:
///   `Own`           -- the node's own slot holds it: the node makes it here (an instruction writes
///                      it), or a DATA's value stands there since the frame was made;
///   `Forwarded`     -- a GATE: the value is its first ordinary input's slot, which is not the
///                      gate's own slot and is where the position's rows are read;
///   `AtAnotherStep` -- a PICK's head: the branch's value is written into its slot at the merge;
///   `NoSlot`        -- a PORT: the slot is the region's binding's, and the node runs nothing at
///                      its position.
enum class PositionValue : uint8_t {
    Own,
    Forwarded,
    AtAnotherStep,
    NoSlot,
};
constexpr PositionValue positionValueAt(GCNodeKind kind, ExecStep step) noexcept {
    if (step == ExecStep::BranchHead) {
        return PositionValue::AtAnotherStep;
    }
    if (kind == GCNodeKind::Port) {
        return PositionValue::NoSlot;
    }
    if (kind == GCNodeKind::Gate) {
        return PositionValue::Forwarded;
    }
    return PositionValue::Own;
}

// ---- The slot rows run ----------------------------------------------------------------
//
// The rows are carried out by one walk (slot_exec.cpp): one segment of the table at a time, the
// rows of one (position, scope) pair in the order the segment holds them. A back end states the
// position (and the scope the path is in) it has reached; it does not decide which rows are due.
//
// `applySlotRowsAtPosition` runs the segment's rows that act on the frame the back end is in. An
// operator's value is in its result slot before the position's rows run (a Move to the operator's
// operand compares the result with the operand: the same object is the operand's reference
// transferred, another is the operator's own answer and the operand's reference comes back). A
// call's `CalleeFormal` rows are not run here: `applySlotRowsBeforeCall` moves or copies the
// caller's values into the callee's formal slots, before the call runs.
//
// `applySlotRowsAtEnd` runs the rows at the graph's end (position topo.size()): the result moves
// or copies to `Return(0)`, and the other end rows (drops) run as any other row. A Move takes the
// word out of its slot without a settle (`Frame::takeSlot`): the reference the slot held travels
// with the word, the caller's result slot takes the word as it stands, and that write settles the
// value the slot held before. A Copy leaves the holder's own reference and the word carries one
// for the caller's result slot. The caller's write is the call site's (`finishCallResult` settles
// a result the caller drops by giving its one reference back); a host entry has no caller frame
// and takes the word as it stands, with its reference. The caller's other end rows run here too.
//
// A row the executor cannot carry out is a plan defect: the walk throws `std::logic_error` whose
// message begins `slot-row-exec-`, the family the plan build refuses too
// (`validateSlotRowsForExecution`).
void applySlotRowsAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, uint32_t scope);
// `applySlotRowsOwnedAtPosition` runs the rows of one position's segment that the scope itself
// owns: a row whose own scope is `scope`, not a row every path through the position runs (scope
// zero, or an enclosing one), which the path took before. A back end uses it where a path that
// shares positions with the round still owns rows there -- the exit rows before a failed test
// (`loopTest`), which the round has not run.
void applySlotRowsOwnedAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, uint32_t scope);
// A position two paths reach with different rows puts the rows every path runs on the instruction
// both paths share (the merge) and the rows one path adds on the instruction that path reaches
// last (the arm's exit). `applySlotRowsCommonAtPosition` runs the segment's rows of scope zero --
// the ones a path that asks for the position's scope gets from any arm, so a merge runs them
// once; `applySlotRowsScopedAtPosition` runs the rows whose own scope is not zero -- the ones a
// single path adds at a shared position. Both still name the (position, scope) whose segment is
// asked for; a static caller with no scope of its own names any scope of that position.
void applySlotRowsCommonAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, uint32_t scope);
void applySlotRowsScopedAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, uint32_t scope);
void applySlotRowsBeforeCall(
    const ExecPlan &plan, camel::core::context::Frame *caller, uint32_t position, uint32_t scope,
    const ExecPlan &calleePlan, camel::core::context::Frame *callee);
slot_t applySlotRowsAtEnd(const ExecPlan &plan, camel::core::context::Frame *frame);

/// The plan build's half of the executor's guarantee: every row of the table is one the walk can
/// carry out. Throws `std::logic_error("slot-row-exec-...")` for a row whose holders the table
/// cannot resolve: a source that holds no value, a target no row writes, an Operator row naming
/// another node, a Return row outside the graph's end, a CalleeFormal row outside a call, an
/// Aggregate member the node's type does not have, a scope naming no arm or repetition.
void validateSlotRowsForExecution(const GCGraph &graph, const ExecPlan &plan);

/// The rows at `position` that run after the node there has run, with the value that run made.
/// The position is the one the back end ran; a position no node occupies (`kNotInPlan`) runs
/// nothing. This is the post-call half at an operator or call position and the whole of every other
/// kind's rows.
///
/// `parallelChains` is the executor's answer to one question about this run: are the chains of a
/// fork group of this frame's plan running on other threads as this row runs? A value the plan
/// records as shared by such a group (`ExecPlan::forkShared`) keeps its reference in the slot
/// until the frame ends only then -- another chain may read the slot at any time. A back end whose
/// chains stay in plan order on one thread (nvm, fvm, jit) never runs them in parallel and passes
/// false; the prl chain schedulers pass their own answer down. The plan
/// itself says only which values are shared; whether this run holds them is the executor's.
void applyRefEntriesAtPosition(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position, slot_t produced,
    bool parallelChains, const camel::core::rtdata::Object *transferredProduced = nullptr) noexcept;

/// The rows of a call position that run before the call: the retains that take a copy for a
/// constant, a capture or a per-round argument, and the handoffs that move references into the
/// callee's formals. The caller is the frame of the call position's node. A give-back at the same
/// position is left to `applyRefEntriesAtPosition` after the call.
void applyRefEntriesBeforeCall(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position,
    bool parallelChains) noexcept;

/// The rows of a tail call at its source position: the pre-call rows, then the post-call rows of
/// every value except the call's own result (which the target graph produces and returns). The
/// caller then transfers its frame to the target; the target's incoming formals are applied by
/// `applyRefIncomingFormals` after the arguments are bound.
void applyRefEntriesAtCallForTail(
    const ExecPlan &plan, camel::core::context::Frame *frame, uint32_t position,
    bool parallelChains) noexcept;

/// The rows of every incoming formal of the callee frame, run once when the callee enters: the
/// prefetched copies of a formal that is read more than once, and the give-back of a formal that is
/// never read. The caller has already transferred (or retained and handed off) the base reference;
/// this is the callee taking hold of what it owns. The rows are the port positions' entries in the
/// plan, the same rows the node form applies at a node's position.
void applyRefIncomingFormals(const ExecPlan &plan, camel::core::context::Frame *frame) noexcept;

/// The same entry rows for an entry whose caller keeps its own references: a native operator that
/// runs the function value it was handed (`camel::execute::invokeFunction`, a back end's `invoke`
/// called from a kernel) receives its arguments borrowed (design `values-and-memory` 6), so the
/// callee is given one reference per counted formal first, before `applyRefIncomingFormals` runs
/// the formal's own rows. The caller's slots keep the base they hold; an entry whose caller
/// transfers its references (the node VM's `callGraph`, a call site) applies
/// `applyRefIncomingFormals` alone.
void applyBorrowedIncomingFormals(
    const ExecPlan &plan, camel::core::context::Frame *frame) noexcept;

/// Gives back what the arm not taken would have used or delivered, at the moment the arm is
/// chosen. This is the one runtime entry for the arm-release table: NVM, macro and PRL reach it
/// from their arm selector, FVM and JIT from their PICK path, and the rows it applies are the same
/// `RefAction` rows the position table uses. A kept arm result the chosen arm cannot hand on is
/// released together with the use rows only an unselected arm would have run; a value whose rows
/// all lie in one arm is released once there, and the slot is cleared so the rows left in the
/// unselected arm, and the merge's use of that arm's value, find nothing to give back again.
void releaseUnselectedArmRefs(
    const ExecPlan &plan, camel::core::context::Frame *frame, const ExecBranch &branch,
    size_t chosen, bool parallelChains) noexcept;

/// The same rows, for the one position no operator runs: the LOOP node's own position, which is run
/// every round and therefore cannot carry the rows of a use inside the round. What is laid there is
/// the give-back a loop's rounds hold a value for -- the row a use inside the round cannot have
/// (exec_plan.cpp, `loopRepeatingOver`) -- and this is called when the loop leaves, so the row runs
/// exactly once, after the last round that could read the value. Its caller is `loopEnd`
/// (camel/execute/loop_frame.h), which every back end reaches: the node-by-node interpreters and
/// the prl scheduler through `stepLoops`, FastVM's bytecode through `LEND` in gotovm.cpp, and
/// the JIT through `jitHelperLoopEnd`. The rows are applied by the same function an operator's rows
/// go through, so the two cannot disagree about what a row means.
void applyRefEntriesForLoopExit(
    const ExecPlan &plan, camel::core::context::Frame *frame, size_t position,
    bool parallelChains) noexcept;

/// The rows at a collecting LOOP node's position whose value the round itself made, run at the
/// end of every round. A value made inside such a round is read by the round's own state hand-over
/// each time the round runs, so its give-back is due at the end of each round, not once when the
/// loop leaves; values made outside the round keep their exit row
/// (`applyRefEntriesForLoopExit`). A loop that does not collect reads its state once, when it
/// leaves, so its rows stay there.
///
/// `stateFillElided` is the back end's answer: it skips the state tuple's FILL
/// (`ExecPlan::elidedAt`), so the rows that give that tuple back (`RefAction::elidedStateFill`)
/// are skipped here. A back end that runs the fill passes false and runs them.
void applyRefEntriesForLoopRound(
    const ExecPlan &plan, camel::core::context::Frame *frame, const camel::runtime::ExecLoop &loop,
    bool parallelChains, bool stateFillElided,
    const camel::core::rtdata::Object *handedOverBase = nullptr) noexcept;

/// The same rows, run for a construct that delivers its sequence as a stream, at the moment its
/// recipe is written into the construct's value slot (`writeRegionRecipe`, stream_recipe.cpp).
///
/// A delivering construct has no value at its exit: what its rounds hand out is a stream, and the
/// recipe that names it is made when the construct's value is asked for. So the rows laid at the
/// construct's position -- the give-back of what a round held a value for -- are run where the
/// value they are about exists, on the value just written, and the exit
/// (`applyRefEntriesForLoopExit`) leaves them alone for a construct that delivers. The holding
/// period of that value is therefore from the write of the recipe into the slot to the reader that
/// gives it back here; a construct that collects its value has no such moment, and its rows stay at
/// the exit.
void applyRefEntriesForDeliveredValue(
    const ExecPlan &plan, camel::core::context::Frame *frame, size_t position, slot_t produced,
    bool parallelChains) noexcept;

/// The same rows of every loop of `frame`'s graph that the run is still inside, given back because
/// the run is not going to leave them: a fault -- or any other exception -- unwinds past
/// `loopEnd`'s leaving branch, so the moment those rows were waiting for never comes, and the last
/// round's hold is never given back. The count is the number of holders (design principles 3.5),
/// and a frame that is going back holds nothing, so the rows a loop was still holding a value for
/// run here instead.
///
/// Called by each scheduler on the way out of a fault, before the frame is released: the slots
/// still name the values at that point, and after `FramePool::release` they do not. A loop that has
/// already left is not one of these -- `loopEnd` sets the round to a negative value on the way out
/// and ran its rows there -- so a run that ends normally gives back nothing here, and no frame
/// gives a row twice. A frame whose graph is not the one the plan was built for reads nothing: the
/// round slots are the plan's, and another graph means something else by them.
void applyRefEntriesOfOpenLoops(camel::core::context::Frame *frame, bool parallelChains) noexcept;

/// How many boxes the node being run made: the sites bracket the operator call with it, and hand
/// the answer to the call above.
///
/// It is a bracket and not a single read because the box is made inside the operator, and it is
/// measured on the allocator's per-thread count so that a scheduler running several threads reads
/// its own work. What a nested executor already reported is subtracted: an operator that runs a
/// graph (map, foreach, a loop body) is bracketed by its caller, and the callee's boxes are the
/// callee's nodes' -- reporting them here too would count the same box twice.
class CountedBoxesBracket {
  public:
    /// Read before the operator runs. Called only while --gc-check asks for the counted blocks.
    void begin() noexcept {
        made_     = camel::core::rtdata::countedBlocksMadeOnThisThread();
        reported_ = camel::core::rtdata::countedCreationsReportedOnThisThread();
    }
    /// Read after it: what this node's execution made that no nested site has reported.
    uint64_t sinceBegin() const noexcept {
        const uint64_t made = camel::core::rtdata::countedBlocksMadeOnThisThread() - made_;
        const uint64_t nested =
            camel::core::rtdata::countedCreationsReportedOnThisThread() - reported_;
        return made > nested ? made - nested : 0;
    }

  private:
    uint64_t made_     = 0;
    uint64_t reported_ = 0;
};

/// One cut of an item list into chains, shared by a region's items and a repetition body's items so
/// that the two cannot drift. `next` is the item graph by place in the list; the helper sorts and
/// deduplicates it. A totally ordered list is one chain and has no reduced table; otherwise the
/// reduced table, the chains and the chain edges are the same answer the region columns hold.
struct ChainCut {
    bool sequential = true;
    std::vector<std::vector<uint32_t>> reduced;
    std::vector<std::vector<uint32_t>> chains;
    std::vector<std::pair<uint32_t, uint32_t>> chainEdges;
};
ChainCut cutChains(std::vector<std::vector<uint32_t>> &next);

/// The chains that write one data slot, as the graph records it: a GATE shares its input's slot and
/// counts as a write of it, so a wait that orders one chain against another is a conflict there.
/// `chains` holds node references; a Data/Port node, or a node with no slot, is not a write.
std::vector<ChainWriteConflict>
chainWriteConflicts(const GCGraph &graph, const std::vector<std::vector<gc_node_ref_t>> &chains);

/// Orders the chains of every region by what the slot rows do to the frame: a chain whose row
/// empties a slot (a drop, a move's handed-over source, an unpack's or spread's emptied source)
/// waits for every other chain that reads that slot. The chain graph is the cut's chain edges
/// plus those ordering edges; read chains stay parallel and meet at the emptying chain. A row
/// that fills a slot (a copy, a move's target, an unpack's ports, a word's target) across chains,
/// or two chains that both write one slot, cannot be ordered without changing what the rows do,
/// so that region's chains are ordered one after another along their cut order instead. Called
/// after the slot table is laid out: at region-cut time the table does not exist yet.
void orderRegionChainsByRows(ExecPlan &plan);

/// TEST-ONLY: builds the loop tables of `plan` again from `plan.topo`, exactly as buildExecPlan
/// does once (buildLoopTables), so that a test pass that reorders a plan's `topo` gets the tables
/// that order deserves -- and the same refusal for a loop that is not one range of it. Nothing in a
/// run calls this: a plan is built once, with these tables.
void rebuildLoopTablesForTests(const GCGraph &graph, ExecPlan &plan);

} // namespace camel::runtime
