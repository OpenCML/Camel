// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <memory>
#include <span>
#include <vector>

#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/type/collection.h"
#include "camel/execute/call_result.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/pass/runtime_sched.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"

#include <atomic>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>

namespace ctx            = camel::core::context;
using runtime_data_idx_t = camel::runtime::gc_data_idx_t;
using gc_node_ref_t      = camel::runtime::gc_node_ref_t;

#include "camel/execute/stream_runtime.h"
#include "camel/runtime/program_hold.h"

/// One group's substream queue: the producer side of the `Queue` recipe its body receives. The
/// router fills it as source elements arrive for this key; the body's loop pulls it and answers
/// Pending while it is open and empty. Its elements are traced by the state that owns the queue.
struct KeyedQueue final : ::StreamQueue {
    std::deque<slot_t> elements;
    const camel::core::type::Type *elementType = nullptr;
    bool closed                                = false;

    ::StreamQueueAnswer pull(std::size_t &cursor, slot_t &out) override {
        if (cursor < elements.size()) {
            out = elements[cursor++];
            return ::StreamQueueAnswer::Element;
        }
        return closed ? ::StreamQueueAnswer::End : ::StreamQueueAnswer::Pending;
    }
};

/// The run state of one keyed EACH producer. A value or void body groups the sources once and runs
/// the body for each group after they end; a stream body whose producer is written directly in the
/// body region keeps one queue per source and one body-stream consumption per group, and resumes a
/// group's consumption only while that group has input or its sources have ended. It is an
/// external GC root: the queued elements and the values made for the groups are held only here
/// between the region runs that compute them.
struct KeyedEachRunState {
    struct Group {
        slot_t key = NullSlot;
        std::vector<std::vector<slot_t>> elements; // materialized body: one vector per source
        // Incremental stream body: one queue per source and the opened body-stream consumption.
        std::vector<KeyedQueue *> queues;
        std::unique_ptr<camel::core::exec::StreamActivity> body;
        bool bodyOpen = false;
        bool done     = false;
        bool waiting  = false;
    };
    struct LiveArray {
        ::Array *array                           = nullptr;
        const camel::core::type::ArrayType *type = nullptr;
    };
    struct SourceCursor {
        bool stream                                   = false;
        const camel::core::type::Type *elementType    = nullptr;
        ::Array *array                                = nullptr;
        const camel::core::type::ArrayType *arrayType = nullptr;
        std::size_t index                             = 0;
        std::unique_ptr<camel::core::exec::StreamActivity> activity;
        bool ended   = false;
        bool pending = false;
    };
    const camel::runtime::ExecLoop *loop = nullptr;
    // The queues are declared before the groups that hold body activities reading them, so a
    // group's activity is destroyed before the queue storage it points at.
    std::deque<KeyedQueue> queues; // stable addresses for the queue recipes
    std::vector<Group> groups;
    std::vector<SourceCursor> sources; // incremental stream body: one cursor per source
    std::vector<std::vector<slot_t>> sourceElements; // materialized body: one vector per source
    std::vector<slot_t> values;
    std::vector<LiveArray> arrays;
    std::size_t sourceCursor = 0;
    bool initialized         = false;
    bool grouped             = false;
    bool incremental         = false;
    slot_t map               = NullSlot;
    // The element and key whose region runs may trigger a collection; kept rooted across those
    // runs and relocated before they are stored in a group.
    slot_t pendingElement                             = NullSlot;
    const camel::core::type::Type *pendingElementType = nullptr;
    slot_t pendingKey                                 = NullSlot;

    KeyedEachRunState();
    ~KeyedEachRunState();
    KeyedEachRunState(const KeyedEachRunState &)            = delete;
    KeyedEachRunState &operator=(const KeyedEachRunState &) = delete;

    void trace(const camel::core::rtdata::Object::RefRelocator &relocate);
};

class NodeVMSchedPass : public RuntimeGraphSchedulePass {
    /// What a walk answers when `run` stops. `Done` is a walk that reached the end of its graph and
    /// has that graph's value. `Yielded` is a producer that stopped where it hands an element out
    /// and holds the element; `Blocked` is a walk waiting for a stream it reads to have one. Only
    /// `Done` is answered in this tree -- no walk suspends yet -- and the code that drives a walk
    /// which answers either of the others is the stream runtime's to write.
    enum class WalkAnswer { Done, Yielded, Blocked };

    struct WalkOutcome {
        WalkAnswer answer = WalkAnswer::Done;
        /// The graph's value for `Done`, the element handed out for `Yielded`. A round's element
        /// arrives as a `DeliveredValue` that carries the reference its round took, so a walk that
        /// hands out a run in its place lets that reference go where the outcome is replaced.
        camel::execute::detail::DeliveredValue value{};
    };

    /// One walk over one graph: what `run` reads and writes while it runs the graph's nodes in the
    /// plan's order. Everything it needs to stop in the middle of the graph and to go on from the
    /// same place is here -- the graph and the closure its call ids are read in, the plan and the
    /// tables taken from it, the frame, the position in `topo`, and the state of the branches and
    /// loops the walk is inside. `call` fills one and runs it to its end; a producer that suspends
    /// keeps its walk, so a field that is the walk's own may not be replaced by a local of `run`.
    struct NodeWalk {
        static constexpr size_t kNoPosition = std::numeric_limits<size_t>::max();

        camel::runtime::GCGraph *runtimeGraph = nullptr;
        ctx::Frame *frame                     = nullptr;
        /// The program the walk's call ids are read in. A synchronous activation borrows the
        /// program its caller's run already holds; a walk that suspends into an activity pins its
        /// closure until the activity ends, and a tail call into another program pins that program
        /// for as long as the walk stands in it. A tail call replaces the closure, and the walk's
        /// previous root is let go with it.
        const camel::runtime::Program *closure = nullptr;
        /// The root the walk holds for its closure: empty while the walk borrows the program its
        /// caller roots, set while it is an activity or has been moved to another program by a
        /// tail call.
        camel::runtime::ProgramHold closureRoot;
        const camel::runtime::ExecPlan *plan = nullptr;
        std::span<const gc_node_ref_t> nodes;
        std::vector<camel::runtime::ExecNode> recordsOf;
        const camel::runtime::ExecNode *records = nullptr;
        std::atomic<operator_t> *opers          = nullptr;

        /// The position in `nodes` the walk runs next: where a suspended walk goes on.
        size_t position = 0;
        /// Whether a round of `run` has started this walk. A walk `call` fills has not, and its
        /// position is its first node; a walk a round stopped in the middle of has, and the round
        /// after it goes on from `position` instead of running the graph again from its start.
        bool started = false;
        /// The construct this walk runs, when it runs one: a consumption of a region recipe walks
        /// the segment of the plan its construct occupies (`ExecLoop::begin` to
        /// `ExecLoop::position`), stops where a round ends and hands that round's value out
        /// (docs/internals/exec-relation.cn.md 9). A walk of a whole graph has none, and there a
        /// repetition that delivers a stream is skipped rather than run, its recipe handed on
        /// (2.4).
        const camel::runtime::ExecLoop *producing = nullptr;
        /// The innermost branch the walk is inside: where its arms start and end, and where a taken
        /// arm's end skips to. `kNoPosition` when the walk is in none.
        size_t tillPos = kNoPosition, skipPos = kNoPosition, mergePos = kNoPosition;
        /// Where a walk that runs one JOIN segment stops (exclusive): `kNoPosition` for a walk of a
        /// whole graph or a producer's construct, whose end is the graph's.
        size_t stopPosition = kNoPosition;
        /// Every branch the walk is inside, outermost first: (start, end) in `topo`, which is what
        /// a skip from an arm has to respect.
        std::vector<std::pair<size_t, size_t>> enclosingArms;
        /// The innermost scope the walk's current position is on: the arm of the branch it took,
        /// or the round of the repetition it is inside; zero on neither. A position's rows are the
        /// segment of this scope (`ExecPlan::slotRowSegment`).
        uint32_t scope = 0;
        /// Every arm and round the walk is inside, innermost last: the position whose rows end it
        /// and the scope to go back to -- an arm at its merge, a round at the repetition's
        /// position.
        std::vector<std::pair<size_t, uint32_t>> scopesBelow;
        /// The loop the walk is in the middle of: the `kNoLoop` a round's guard test is skipped
        /// for.
        uint32_t resumedLoop = camel::execute::kNoLoop;
        /// A fusion group whose rounds were deferred, and the buffers one round needs (the group's
        /// members in `topo` order and the `with` values the operator is called with).
        std::vector<gc_node_ref_t> groupDeferred;
        std::vector<gc_node_ref_t> groupMembersOf;
        std::vector<slot_t> withValuesOf;
        /// A keyed EACH whose groups this walk is producing: the state a pull after the first
        /// resumes. Null on every walk that is not producing one.
        std::shared_ptr<KeyedEachRunState> keyedRun;
        /// The keyed EACH whose key or condition region this walk runs, when it runs one of those
        /// regions rather than the EACH itself. The EACH's own start is the region's first node,
        /// so it is not a construct to begin here; a repetition inside the region still is.
        const camel::runtime::ExecLoop *keyedRegionOf = nullptr;

        /// The frames of this call: the one the graph was entered with, and the two a tail call may
        /// take over (see the comment above call() in nodevm.cpp).
        ctx::Frame *rootFrame = nullptr;
        ctx::Frame *tailLow   = nullptr;
        ctx::Frame *tailHigh  = nullptr;
        /// The node whose operator faulted, for the location a fault is reported at.
        gc_node_ref_t faultNodeRef = camel::runtime::kInvalidNodeRef;
    };

    // Calls that may be open at once without being tail calls (camel/execute/limits.h).
    size_t maxRecursionDepth_;

    // Activations of call() on the native stack, the entry graph's included.
    size_t currRecursionDepth_ = 0;

    // A limit of the run met inside a walk (the count of open calls, the native stack, a fault the
    // walk cannot isolate): what `requireRecursionRoom` and the walks record here instead of
    // raising, and how the activation leaves. `limitStop_` says a limit was met and the walk must
    // not run another node; the fault the guard refused (`limitFault_`) is reported at the
    // activation whose walk met it; the report (`limitDiagnostic_`) travels to the entry, where it
    // is thrown once. Limits leave by each activation returning, not by raising the fault through
    // the handler of every open call: the handler of an open call keeps about 8-10 KiB of native
    // stack alive on Windows while it unwinds the next one, against 2.4-2.9 KiB of native frame
    // for a call of this VM, which the fixed margin of the stack guard (limits.h,
    // `kNativeStackMargin`) does not hold. `LimitStop` is the empty marker that leaves the walk
    // that met the limit (`limits.h`); a call that returns with `limitStop_` set is followed at
    // once by the call node (`onCall`, `onFunc`, `evalNativeOperator`) raising that marker, and
    // `call` turns it into the return of this activation (the entry throws the report once).
    bool limitStop_ = false;
    std::optional<camel::core::error::RuntimeFault> limitFault_;
    std::optional<camel::core::error::Diagnostic> limitDiagnostic_;
    ctx::FramePool framePool_;
    // The programs whose graphs this run executes (a frozen graph names its callees by id).
    camel::execute::RunPrograms programs_;
    std::vector<runtime_data_idx_t> operIndices_;
    std::vector<slot_t> callArgScratch_;

    // The function each operator node of a graph version was resolved to, once it has run: this
    // pass's own table, keyed by the plan (a plan is an immutable fact of the graph and keeps no
    // table a back end writes in place). Kept for the run, so a node that runs again does not look
    // its operator up by URI again.
    //
    // The key is an address, and an address is not an identity. This table was keyed by the plan's
    // address alone, and the graph space handed that address to the next version's plan: a table
    // made for a version of seven node places answered for one of twenty, and the word read past
    // its end was called as an operator (mm.graph_space/graph_space.grad_in_a_loop, at any graph
    // budget small enough to reuse a version). Every entry therefore keeps the plan it belongs to,
    // weakly, and an entry whose plan is gone is dropped, never answered -- the rule the bytecode
    // engine already keeps its per-version state under (fvm/version_state.h). Do not drop that
    // field to make the key simpler: it is what makes an address safe to key on. A field added
    // here that belongs to the plan (a size, a name, an id) is read back under the same question
    // -- is this still the plan it was written for -- and the answer to that question is this
    // field.
    struct ResolvedOpers {
        std::weak_ptr<const camel::runtime::ExecPlan> plan;
        std::unique_ptr<std::atomic<operator_t>[]> table;
    };
    std::unordered_map<const camel::runtime::ExecPlan *, ResolvedOpers> resolvedOpers_;
    /// The operator table of `plan`, made on the first ask.
    std::atomic<operator_t> *resolvedOpersOf(const camel::runtime::ExecPlan &plan);

    // `program` is the program the graph belongs to, when the caller knows it (the callee of a
    // direct call is in the caller's program); looked up otherwise.
    slot_t call(
        camel::runtime::GCGraph *runtimeGraph, ctx::Frame *rootFrame,
        const camel::runtime::Program *program = nullptr, bool rootActivation = false);
    // The activation's exit when its walk ended with faults: selects the canonical fault and
    // answers true with `value` when a root boundary turns it into an error value, or throws
    // otherwise. Kept out of `call` and not inlined: `call` nests once per open call, and a fault
    // exit's local `ActivatedFault` is large enough that carrying it in every recursive activation
    // overflowed the native stack at depth 4000 with the guard off. It runs only after the walk,
    // and only for an activation that has faults.
    __attribute__((noinline)) bool finishFaultedExit(
        const WalkOutcome &outcome, NodeWalk &walk, const camel::runtime::Program *rootProgram,
        bool rootActivation, slot_t &value);
    // Runs `walk`'s graph from the position the walk is at and answers how it stopped. It reads and
    // writes only the walk: the frame comes from `call`, which also takes it back, so a walk that
    // stops short leaves the frame to whoever holds the walk.
    WalkOutcome run(NodeWalk &walk);
    // The node loop, in two builds of the same code: `Gated` asks the fault hooks only after the
    // frame has a fault; the other build has no fault of its own and hands the walk to the gated
    // loop at the first fault or when it enters a faulted frame. The fast build is the one every
    // recursion level runs; the gated build is out of line so its hook calls and fault flag do
    // not widen the recursive frame. `resuming` keeps the round's loop and deferred-group state
    // when a node records a fault, as if the node had just run and the loop had gone on.
    template <bool Gated> WalkOutcome runLoop(NodeWalk &walk, bool resuming);
    // Runs one keyed EACH: `runKeyedCollect` for a node whose value is a Map or nothing, and
    // `runKeyedProducer` for one that delivers a stream (one pull produces up to one element).
    void runKeyedCollect(NodeWalk &walk, const camel::runtime::ExecLoop &loop);
    WalkOutcome runKeyedProducer(NodeWalk &walk);
    // Groups the sources of `loop` into `state` and runs the body for each group when the value is
    // not a stream; the delivering producer uses the groups and opens one body stream per group.
    void keyedGroupSources(
        NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state);
    // Opens the source cursors of a keyed EACH whose body stream can suspend on its group
    // substreams: a repetition in the body or a callee's repetition over them.
    void keyedInitIncremental(
        NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state);
    // Runs the body for one incremental group with fresh queue-backed substreams and opens the
    // body-stream consumption the router resumes.
    void keyedOpenIncrementalBody(
        NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state,
        std::size_t group);
    slot_t keyedBodyResult(
        NodeWalk &walk, const camel::runtime::ExecLoop &loop, KeyedEachRunState &state,
        std::size_t group);
    slot_t keyedRunRegion(
        NodeWalk &walk, uint32_t begin, uint32_t end, slot_t element,
        camel::runtime::gc_data_idx_t portSlot, camel::runtime::gc_data_idx_t resultSlot,
        const camel::runtime::ExecLoop *keyedRegionOf = nullptr);
    // Records the fault of a call that is not in tail position and would exceed the limit of open
    // calls or not fit the native stack (every call() nests on it), sets `limitStop_` and throws
    // the empty `LimitStop` marker: the walk leaves at once and the report is made once, at this
    // activation's call (`leaveLimitStop`), not raised as a fault through every open call. It is
    // checked in the caller, before the call, so the diagnostic points at the call expression (as
    // FastVM's does) and not at the callee's definition. The activation of the entry graph is not
    // a call of the program and is not counted.
    void requireRecursionRoom(const camel::runtime::GCGraph *caller);
    // The way an activation leaves when its walk met a limit of the run (`limitStop_`): the loops
    // give back what they held, the activation's frames go back, and the fault the walk met is
    // reported here when this activation is the one that met it. `call` answers the report as the
    // diagnostic to throw once, outside its own handlers (those have already given the frames
    // back, and must not see a report leaving), when this activation is the entry one or was
    // entered as a call's own entry (`rootActivation`: a host's `callGraph`, `applyFrom`,
    // `applyWithFunction`, which no node above it would carry the marker for); every other
    // activation answers NullSlot, and the call node raises the marker at the call's return. Out
    // of line, and no local is kept in `call`: this does not widen the native frame every open
    // call holds.
    __attribute__((noinline)) std::optional<camel::core::error::Diagnostic>
    leaveLimitStop(NodeWalk &walk, bool rootActivation);
    // Tail-call frame management (see the comment above call() in nodevm.cpp). `bind` writes the
    // arguments into the frame this chooses; `stageBeforeRelease` runs only when choosing it
    // releases the source frame, so a direct call can copy its arguments out before the frame goes
    // away. A call whose arguments are already staged (a call through a function value) passes a
    // do-nothing stage and a bind that writes what it staged.
    template <typename Bind, typename StageBeforeRelease>
    ctx::Frame *tailCallFrame(
        camel::runtime::GCGraph *target, ctx::Frame *rootFrame, ctx::Frame *source,
        ctx::Frame *&tailLow, ctx::Frame *&tailHigh, Bind &&bind,
        StageBeforeRelease &&stageBeforeRelease);
    void releaseTailFrames(ctx::Frame *&tailLow, ctx::Frame *&tailHigh);
    // The node-kind actions of `run`, kept beside the state they read: one method per action, so
    // the shared dispatcher chooses and this policy executes.
    struct NodePolicy;

  public:
    NodeVMSchedPass(const ctx::context_ptr_t &ctx);
    ~NodeVMSchedPass() override;

    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;

    /// `apply`, from `entry` instead of the program's entry graph (nullptr: the same as `apply`).
    /// The entry of a program a program named is a sub-execution: it does not take the process exit
    /// code, since that is the entry `main`'s answer and this one is not it.
    const Function *applyFrom(
        const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
        std::ostream &os) override;

    /// Runs `function` -- the pipeline's value, whose graph is the program's root -- as the entry,
    /// with the captures the value carries bound into the graph's closure nodes. This is the
    /// entry run, so its answer sets the process exit code the way `apply` does. The value is
    /// rooted here and read from its root at the fill; the fill is
    /// `camel::execute::bindEntryFunctionCaptures`, the rule the fast VM and the prl scheduler
    /// also use (the prl scheduler falls back to this entry for a JOIN or a keyed repetition).
    const Function *applyWithFunction(
        const camel::runtime::Program *program, const Function *function,
        std::ostream &os) override;

    /// Runs `function`'s body with `arguments` for its ordinary parameters and `withArguments` for
    /// its `with` parameters, and returns its value. This is the entry point for calling a function
    /// *value*: what its body captured where it was written lives in the closure the value was made
    /// with (`function->tuple()`), which only the holder of the value knows, so a caller that holds
    /// the value has no way of leaving those captures empty. `callGraph` is the entry point below
    /// it, for the graph of a function whose value the caller does not hold -- a graph a context
    /// published for an instance, or the entry of a program -- and there the closure is the
    /// caller's to pass, and empty when the caller has none. Arguments are borrowed: the callee
    /// takes its own reference for every counted formal and gives it back. The answer is the
    /// caller's own result: a counted object carries one reference and is rooted while the result
    /// lives, and gives that reference back when the result leaves scope; a scalar carries none.
    camel::execute::CallResult callFunction(
        ::Function *function, std::span<const slot_t> arguments,
        std::span<const slot_t> withArguments = {});

    /// Runs `graph` of `program` once with `arguments` for its ordinary parameters, `withArguments`
    /// for its `with` parameters, `closure` for the values its body captured, and returns its
    /// value. For a function written in Camel that a native caller runs (a pass written in Camel,
    /// a rule's condition); `program` must stay alive and rooted for the call, and so must the
    /// arguments. A body that captured values reads them from the closure nodes of its graph, which
    /// only the caller can fill: a caller holding the function value passes `function->tuple()`
    /// (what the indirect calls of the graph runtime do), and a caller that passes no closure
    /// leaves them empty.
    ///
    /// Arguments are borrowed: the entry takes one reference for every counted formal and the
    /// callee gives that reference back at the formal's last use (`values-and-memory` 3). The
    /// answer is the caller's own result, as `callFunction` states.
    camel::execute::CallResult callGraph(
        const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
        std::span<const slot_t> arguments, std::span<const slot_t> withArguments = {},
        std::span<const slot_t> closure = {});

    /// Opens one consumption of a region recipe (`camel/core/rtdata/stream.h`, `Form::Region`): a
    /// walk over the graph the recipe names, the frames it runs in held by the activity, and the
    /// values the recipe captured bound into its closure nodes. The walk stops where a `yield`
    /// hands an element out and goes on from there at the next pull, so the activity keeps this
    /// pass: what a producer has done so far is the walk's, and only the pass can run it on.
    /// `owner` is this pass, kept by the activity so that resuming a suspended producer is one call
    /// and not a second run.
    std::unique_ptr<camel::core::exec::StreamActivity>
    openRegion(const ::Stream &recipe, std::shared_ptr<NodeVMSchedPass> owner);
    /// Opens one consumption of a join recipe (`Form::Join`): its segments are walked in order,
    /// one segment range at a time, each in the consumption's frame; a segment that hands out a
    /// stream is consumed until it ends, and the last one is handed to the consumer to take over.
    std::unique_ptr<camel::core::exec::StreamActivity>
    openJoin(const ::Stream &recipe, std::shared_ptr<NodeVMSchedPass> owner);

  private:
    /// The activities this pass has opened and still holds: one per walk that stopped with work
    /// left. They belong to a run, so they die with it, and letting one go is what frees the
    /// frames it kept.
    camel::execute::StreamRuntime streamRuntime_;

    /// Frees what a finished or abandoned walk of this pass holds: the tail frames and the frame,
    /// in that order. One text, because the two callers -- a walk that reached its end and an
    /// activity that is going away -- must never come to free different things.
    void releaseFrames(NodeWalk &walk);

    __attribute__((noinline)) slot_t evalNativeOperator(
        camel::runtime::GCGraph *graph, const camel::runtime::ExecNode &node,
        const camel::runtime::ExecPlan &plan, ctx::Frame &frame, operator_t op);
    /// Runs a marked operator (camel/core/operator_table.h), which calls the function values it
    /// receives. Kept out of line on purpose: call() recurses on the native stack once per Camel
    /// call, and these helpers run once per higher-order operator, so inlining them (with their
    /// locals) into call() would only enlarge every recursion level.
    __attribute__((noinline)) void evalMarkedOperator(
        camel::core::OperId oper, camel::runtime::GCGraph *graph,
        camel::runtime::gc_node_ref_t nodeRef, ctx::Frame &currFrame);
};
