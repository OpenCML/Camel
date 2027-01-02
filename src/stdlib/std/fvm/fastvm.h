// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/arrival_request.h"
#include "camel/core/arrival_table.h"
#include "camel/core/build_mode.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/context/frame.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/runtime_sched.h"
#include "camel/runtime/freed_graph_watch.h"
#include "camel/runtime/graph.h"
#include "compile.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "jit/jit_config.h"

#if ENABLE_FASTVM_JIT
#include "jit/jit.h"
#include "jit/runtime/trampoline.h"
#include "jit/tier/tier_policy.h"
#include <mutex>
namespace jit = camel::jit;
#endif

namespace ctx = camel::core::context;

namespace camel::core::exec {
class StreamActivity;
}
namespace camel::runtime {
struct FastVmCodeEntry;
}
class Stream;

/**
 * What a call-boundary safepoint of the interpreter does on the calling thread when a host
 * scheduler runs the interpreter on several threads (hosted.cpp). The allocator collects on
 * whichever thread reaches a safepoint; with other threads running, a collection may only
 * start once they have all stopped at a safepoint of their own, and that agreement belongs to
 * the host. So the host installs a hook for the duration of a hosted call, and the interpreter
 * calls it in place of the allocator's safepoint. The hook returns when the thread may go on
 * (it may have collected itself, or waited for another thread to). nullptr: the thread is the
 * only one running the program (std::fvm, std::jit).
 */
struct FastVmSafepointHook {
    void (*poll)(void *host, std::string_view reason) = nullptr;
    void *host                                        = nullptr;
};

/// The hook of the calling thread (thread-local; hosted.cpp).
FastVmSafepointHook &fastVmSafepointHook() noexcept;
/// The chain hook of the calling thread (thread-local; hosted.cpp), installed by a host that runs
/// the chain instructions of a parallel image (std::prl). nullptr: the image runs its chains in
/// plan order, as std::fvm and std::jit do.
struct FastVmChainHook {
    /// A FORK offered the chain at `entryPc` on `frame`: push a token for it. `openCalls` is the
    /// number of graph calls open on this thread before the chain's graph (the recursion limit's
    /// floor), and `faultDepth` the fault-isolation depth the chain runs in. `offeredChain` is the
    /// plan's index of the chain this FORK offers (over its region's chain table); the host marks
    /// every traced value its activation frame holds before the chain can be taken. Empty when
    /// the FORK names no chain. `flags` is the FORK instruction's flags.
    void (*fork)(
        void *host, size_t entryPc, ctx::Frame *frame, size_t openCalls, uint32_t faultDepth,
        std::optional<uint32_t> offeredChain, uint8_t flags) = nullptr;
    /// A JOINCHAIN reached: true when the chain was this thread's and it runs it now; false when
    /// the chain was taken and the caller should continue at the instruction's target. `chain` is
    /// the plan's index of the chain this join waits for, and `frame` the activation that reached
    /// it; a join waits for its own fork even when a branch makes the joins reach the thread in
    /// another order. When the chain was taken, `faulted` (if not null) answers whether the frame
    /// held a fault the chain recorded before it completed, so the caller can read the fault before
    /// the instruction it continues at runs; a chain this thread runs itself records its fault in
    /// the caller's own execution.
    bool (*join)(void *host, ctx::Frame *frame, uint32_t chain, bool *faulted) = nullptr;
    /// An ENDCHAIN reached: true when it ended the chain this call entry started, false when it
    /// ended a chain the activation took back at its own join. `chain` and `frame` name the chain
    /// and activation the ENDCHAIN belongs to; a chain of a nested call ends its own segment, not
    /// the entry's, and a chain that was never offered (the tail chain) has no segment to end.
    bool (*end)(void *host, ctx::Frame *frame, uint32_t chain) = nullptr;
    /// The activation is unwinding on a fault: wait for every chain offered in its scope before
    /// the activation's frames are released. Called before the frames go back, so a pending chain
    /// never runs on a frame that has already returned to the pool.
    void (*unwind)(void *host) = nullptr;
    /// A frame is being returned normally, before its held counts go back: the host checks that
    /// every chain offered on this frame has reached its join. A chain still pending here is a
    /// producer fault, not something the return path may quietly finish.
    void (*frameReturn)(void *host, ctx::Frame *frame) = nullptr;
    /// ATOMICLOCK/ATOMICUNLOCK of the atomic block `block` on `frame`.
    void (*atomicLock)(void *host, uint32_t block, ctx::Frame *frame) = nullptr;
    void (*atomicUnlock)(void *host)                                  = nullptr;
    void *host                                                        = nullptr;
};
FastVmChainHook &fastVmChainHook() noexcept;
/// A fault is unwinding this activation: let the host wait for the chains it offered while its
/// frames still exist.
inline void fastVmUnwindChains() {
    FastVmChainHook &hook = fastVmChainHook();
    if (hook.unwind != nullptr) {
        hook.unwind(hook.host);
    }
}
/// A frame is about to give its held counts back on the normal return path: the host checks that
/// no chain it offered on that frame is still unjoined.
inline void fastVmFrameReturns(ctx::Frame *frame) {
    FastVmChainHook &hook = fastVmChainHook();
    if (hook.frameReturn != nullptr) {
        hook.frameReturn(hook.host, frame);
    }
}
/// The hook of a repetition whose rounds a host may hand to a pool: at BEGIN of a cuttable EACH or
/// LOOP the host runs the rounds and leaves the instruction's value in the frame. True: the loop is
/// done and the run goes on after its End. False: the run keeps the loop where it stands.
struct FastVmEachHook {
    bool (*begin)(
        void *host, ctx::Frame &frame, const camel::runtime::ExecLoop &loop,
        const LoopPc &pcs) = nullptr;
    void *host             = nullptr;
    /// A ranged round (callEachRange) stops at the next root-frame node after this counter names
    /// a round below its own; the host sets it for the PRL range loop and leaves it null where a
    /// round may not be abandoned. The ordinary and inspected loops never read it.
    const std::atomic<size_t> *faultRound = nullptr;
    size_t round                          = 0;
};
class FastVmChainScope {
  public:
    explicit FastVmChainScope(FastVmChainHook hook) : saved_(fastVmChainHook()) {
        fastVmChainHook() = hook;
    }
    ~FastVmChainScope() { fastVmChainHook() = saved_; }
    FastVmChainScope(const FastVmChainScope &)            = delete;
    FastVmChainScope &operator=(const FastVmChainScope &) = delete;

  private:
    FastVmChainHook saved_;
};
/// Out of line: the hook, or the allocator's own safepoint without one.
void fastVmSafepointSlowPath();

/**
 * GC safepoint for FVM call transitions (CALL / FUNC / TAIL). FVM does not poll
 * per bytecode; at a call boundary every live value sits in a FramePool frame
 * (a registered root), so a pending collection can run here. Every call checks
 * the global slow-path flag (one load): tensor-heavy code allocates most of its
 * memory in a few calls, and a collection delayed by even a handful of them lets
 * the heap grow to several times what NodeVM needs for the same program.
 */
inline void fastVmCallBoundarySafepoint() {
    if (camel::core::mm::autoSpaceSafepointSlowPathEnabled()) [[unlikely]] {
        fastVmSafepointSlowPath();
    }
}

/**
 * The graph and entry pc a higher-order operator (map, foreach, ...) calls.
 */
struct HigherOrderCallSite {
    camel::runtime::GCGraph *runtimeGraph = nullptr;
    size_t entryPc                        = 0;
};

struct FastVMConfig {
    enum class JitMode {
        Disabled,
        OnDemand,
        Always,
    };

    JitMode jitMode        = JitMode::Disabled;
    size_t jitHotThreshold = 1;
    bool enableJitTraceMir = false;
    /// The pass this run is (`std::fvm` or `std::jit`), so a compile a run refuses says who did.
    std::string_view passName;
    /// File that receives per-graph bytecode and execution counts at the end of the run
    /// (`std::fvm stats="file"`); empty: none.
    std::string statsPath;
    /// Print the run's settings on standard error before the program runs (`config=true` on the
    /// declaration). Off by default: a run that did not ask prints nothing.
    bool reportConfig = false;
};

/// The ranges of the bytecode vector that no live graph version uses: a graph made while the
/// program runs gets one, and gives it back when the collector frees the version (CodeLease,
/// kept in the version's plan), so that a program that makes graphs without end does not fill
/// the vector.
class CodeSpace {
  public:
    /// The start of a free range of `length` bytecodes (taken), if there is one.
    std::optional<size_t> allocate(size_t length) {
        std::lock_guard lock(mutex_);
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if (it->second >= length) {
                const size_t start = it->first;
                const size_t left  = it->second - length;
                free_.erase(it);
                if (left != 0) {
                    free_.emplace(start + length, left);
                }
                return start;
            }
        }
        return std::nullopt;
    }
    void release(size_t start, size_t length) {
        if (length == 0) {
            return;
        }
        std::lock_guard lock(mutex_);
        auto next = free_.lower_bound(start);
        if (next != free_.end() && start + length == next->first) {
            length += next->second;
            next = free_.erase(next);
        }
        if (next != free_.begin()) {
            auto previous = std::prev(next);
            if (previous->first + previous->second == start) {
                start = previous->first;
                length += previous->second;
                free_.erase(previous);
            }
        }
        free_.emplace(start, length);
    }
    bool hasFree() const {
        std::lock_guard lock(mutex_);
        return !free_.empty();
    }

  private:
    mutable std::mutex mutex_;
    std::map<size_t, size_t> free_;
};

/// Gives a graph version's bytecode range back to its code space when the version is freed.
struct CodeLease {
    CodeLease(std::shared_ptr<CodeSpace> space, size_t start, size_t length)
        : space(std::move(space)), start(start), length(length) {}
    CodeLease(const CodeLease &)            = delete;
    CodeLease &operator=(const CodeLease &) = delete;
    ~CodeLease() {
        space->release(start, length);
        for (auto &hook : onRelease) {
            hook();
        }
    }

    std::shared_ptr<CodeSpace> space;
    size_t start;
    size_t length;
    /// Every consumer of the range adds its hook when it learns of the lease; all of them run when
    /// the version is freed, after the range is given back. What the pass cached about the
    /// version's JIT entry names the version (whose address the allocator may hand to another one)
    /// and is cleared here; the JIT entry is compiled after the lease is made, so that hook is
    /// attached then. The debug map drops the rows published for the range here too: a pc the
    /// range held is answered from the image that owns it while the version holds it, and no row
    /// of the range outlives the range. A hook holds a weak view of what it releases, so a version
    /// that outlives the pass leaves nothing to do.
    std::vector<std::function<void()>> onRelease;
};

class FastVMSchedPass;
class FastVMHostImage;

/// The interpreter of this thread's run, and the setter its loop uses: a higher-order operator of
/// one of this pass's runs finds its way back to the run it belongs to.
FastVMSchedPass *fastVmRunningPass() noexcept;
void fastVmSetRunningPass(FastVMSchedPass *pass) noexcept;

class FastVMSchedPass : public RuntimeGraphSchedulePass {
  public:
    struct CallResult {
        slot_t result         = {};
        ctx::Frame *rootFrame = nullptr;
        // Not null when the activation ended in a tail call of compiled code instead of
        // returning: `rootFrame` is then the frame prepared for that code (this entry point of
        // it), and running it yields the result. The interpreter hands the call back rather
        // than making it, so that a tail call never nests on the native stack.
        void *tailFn = nullptr;
        // True when the activation stopped at an `arrivesLater` operator and is held in the
        // interpreter's single pending activation. `result` then says nothing and `tailFn` is
        // null; `rootFrame` is still held and the caller must not release the frame or restore the
        // call stack. The host resumes it through resumeHostedWait() after the wait arrives.
        bool waiting = false;
        // True when a ranged round stopped at a root-frame node boundary because the host's
        // `faultRound` named a lower round. The round was abandoned, not joined: its frame and
        // values stay with the range and are released with the range.
        bool stopped = false;
    };

    /// Where a hosted activation stopped at a wait. The interpreter's call stack stays where it
    /// was; resuming re-enters the loop at the same OPER pc, which then runs the node's completion
    /// once with the arrival the table took.
    struct HostedResume {
        ctx::Frame *rootFrame       = nullptr;
        ctx::Frame *rootActiveFrame = nullptr;
        ctx::Frame *currFrame       = nullptr;
        size_t pc                   = 0;
        size_t stackDepthBase       = 0;
        size_t nestedCallsBase      = 0;
    };

    struct WaitActivation {
        enum class State { Waiting, Arrived };
        camel::execute::ArrivalTable::WaitId id = camel::execute::ArrivalTable::kNoWait;
        double deadline                         = 0.0;
        double arrival                          = 0.0;
        State state                             = State::Waiting;
        HostedResume resume;
        camel::execute::ArrivalTable *table = nullptr;
        std::mutex mutex;
        std::condition_variable cv;
        ~WaitActivation();
    };

    struct HostedCallState {
        ctx::Frame *rootFrame    = nullptr;
        size_t callerSavedDepth  = 0;
        size_t callerSavedNested = 0;
        // The nested-call count at which the hosted root activation was entered. A nested
        // activation (a function-value call or a higher-order element) adds to nestedCalls_, so
        // only the root activation sees this value and may stop; the rest keep their blocking
        // kernel.
        size_t waitBaseNested = 0;
        bool active           = false;
        bool waitAllowed      = false;
    };

  private:
    // Calls that may be open at once without being tail calls (camel/execute/limits.h).
    size_t maxRecursionDepth_;
    /// Whether this run already reported that the build has no native code generator for `std::jit`
    /// (see apply): once per pass object, and the sentence names the pass, so it is not repeated.
    bool saidNoCodeGenerator_ = false;
    /// The graph `applyFrom` was asked for, read and cleared by `apply`: the entry graph of this
    /// run, and nullptr when the run starts at the program's own entry.
    const camel::runtime::GCGraph *entryGraph_ = nullptr;
    /// The function value `applyWithFunction` was asked for: the entry function of this run, held
    /// by a root because it lives on the heap and moves at safepoints. Every read of the entry
    /// value goes through this root, after the compile that can collect. Null when the run has
    /// only the program's root. `std::jit` is this same pass with the JIT switched on and takes
    /// the same entry path, including this root.
    std::shared_ptr<camel::core::mm::RootHandle> entryFunctionRoot_;

  public:
    /// are keyed by a graph address, and the space may hand that address to the next graph it
    /// builds.
    void dropFreedGraphs();
    /// The graphs the context freed since an answer was kept: their entries go, as the space may
    /// hand the address to the next graph it builds.
    std::unique_ptr<camel::runtime::FreedGraphWatch> freedGraphs_;

    void populateDirectCallFrame(
        ctx::Frame *callerFrame, ctx::Frame *calleeFrame, data_arr_t srcArgs, data_arr_t dstSlots,
        data_arr_t argTypes);
    void
    captureCallArgValues(ctx::Frame *callerFrame, data_arr_t srcArgs, std::vector<slot_t> &out);
    void populateDirectCallFrameFromValues(
        ctx::Frame *calleeFrame, data_arr_t dstSlots, data_arr_t argTypes,
        std::span<const slot_t> argValues);
    void populateMarkedCallFrame(
        ctx::Frame *calleeFrame, Function *func, std::span<const slot_t> normArgs,
        std::span<const slot_t> withArgs = {});
    void populateFunctionClosureFrame(ctx::Frame *calleeFrame, Function *func);

  public:
    // `callResult` is the destination slot of the instruction that makes the call: the failure
    // the checks below report names the caller's position of that call, which is the node whose
    // result slot this is.
    void populateIndirectCallFrame(
        ctx::Frame *callerFrame, ctx::Frame *calleeFrame, Function *func, data_arr_t nargs,
        data_arr_t wargs, camel::runtime::gc_data_idx_t callResult);

  public:
    // What one indirect CALL site has learned about the callee it last reached: the callee's
    // runtime graph, its entry, and where each argument goes in its frame. A call through a
    // function value asks the graph and its ports on every call; a site that keeps reaching one
    // graph answers from this record instead, and a site that reaches another graph makes the
    // record again, so the record is a memo of the checks `populateIndirectCallFrame` makes, never
    // a different rule.
    struct IndirectSite {
        const void *key                 = nullptr; // the Function's graph the record was made for
        const camel::runtime::Program *program = nullptr; // and the closure whose table it reads
        camel::runtime::GCGraph *target = nullptr;
        // The version entry the entry pc came from. Retiring that entry, or publishing another
        // range in it, gives its code back; a record whose entry no longer holds this pc names
        // bytecode that may belong to another compile.
        const camel::runtime::FastVmCodeEntry *entry = nullptr;
        size_t entryPc                  = 0;
        struct Port {
            camel::runtime::gc_data_idx_t dst;
            camel::runtime::gc_data_idx_t src;
            camel::core::type::TypeCode code;
        };
        std::vector<Port> ports; // norm ports, then the with ports
        std::vector<std::pair<camel::runtime::gc_data_idx_t, camel::core::type::TypeCode>> closure;
    };
    // The record of the site at `pc`, made for `function` when there is none or it was made for
    // another graph. The checks that fail a call whose arguments disagree with its callee run here.
    IndirectSite &indirectSiteFor(
        size_t pc, Function *function, const camel::runtime::Program *closure,
        ctx::Frame *callerFrame, data_arr_t nargs, data_arr_t wargs,
        camel::runtime::gc_data_idx_t callResult);
    // The frame of the call a site makes, filled from its record.
    void fillIndirectFrame(
        const IndirectSite &site, ctx::Frame *callerFrame, ctx::Frame *calleeFrame,
        Function *function);
    // What an indirect tail call reads from its caller before the caller's frame may be released:
    // the argument and closure values, in the layout of the site's record. A direct copy from the
    // caller to the target frame would alias its own arguments when both are one frame.
    struct IndirectCallValues {
        std::vector<slot_t> ports;
        std::vector<slot_t> closure;
    };
    IndirectCallValues captureIndirectCallValues(
        const IndirectSite &site, ctx::Frame *callerFrame, Function *function);
    void fillIndirectCallFrameFromValues(
        const IndirectSite &site, ctx::Frame *calleeFrame, Function *function,
        const IndirectCallValues &values);

  private:
    std::vector<IndirectSite> indirectSites_;
    // Frame pool used by the interpreter and JIT trampolines.
    ctx::FramePool framePool_;
    // The one wait a hosted activation can hold. The interpreter's frames and call stack stay
    // untouched while it is Waiting; the host resumes the same activation after the arrival.
    std::shared_ptr<WaitActivation> activeWait_;
    // The hosted activation the interpreter is running for the host, when it may stop at a wait.
    HostedCallState hostedCall_;
    /// Counters of the hosted wait path, for `std::prl wait_stats=true`. They are counted and
    /// reported only by a profile build (`camel/core/build_mode.h`); a Release build keeps the
    /// counts nowhere, and a run that asks for them is told they are not recorded there. They
    /// describe the path this run took, not a second gate: a candidate that does not satisfy the
    /// wait conditions runs its blocking kernel as before.
    uint64_t waitSuspends_         = 0;
    uint64_t waitResumes_          = 0;
    uint64_t waitDueNow_           = 0;
    uint64_t waitFallbackNested_   = 0;
    uint64_t waitFallbackProducer_ = 0;
    uint64_t waitFallbackOther_    = 0;

    // The bytecode this interpreter runs. It is the pass's own (ownBytecodes_, compiled by
    // apply) unless the pass was constructed over the image of a host (hosted.cpp): then it is
    // the host's vector, shared with the interpreters of the host's other threads and never
    // written by any of them.
    bytecode_vec_t ownBytecodes_;
    bytecode_vec_t &bytecodes_;
    // Which ranges of the pass's own bytecodes are free (a host's image is never written).
    std::shared_ptr<CodeSpace> codeSpace_ = std::make_shared<CodeSpace>();
    // The debug map's image for the rows of this pass's own bytecode. The pass opens one when it
    // begins compiling into its own vector and releases the one it had before that vector is
    // replaced by a new run's compile, and releases the last when the pass goes; a host's image
    // publishes its own rows (hosted.cpp), so a pass over a host image opens none here. Lease
    // hooks drop the image's ranges as versions are freed; an image's id is never handed out
    // again, so a hook that runs after the image was released finds nothing to release.
    camel::source::code_image_id_t pcOriginsImage_ = camel::source::kInvalidCodeImageId;
    std::weak_ptr<camel::source::SourceContext> pcOriginsSource_;
    void openPcOriginsImage();
    void releasePcOriginsImage();
    void leaseCode(camel::runtime::GCGraph *graph, size_t start, size_t length);
    /// Drops the JIT entry and flags of one code entry before its bytecode is replaced by a newer
    /// generation's. Other entries of the same graph version keep their code and JIT entries.
    void dropJitEntry(camel::runtime::FastVmCodeEntry &entry);
    std::unordered_map<camel::runtime::GCGraph *, size_t> offsetMap_;
    // Where each graph's loops sit in this image, by the loop's position in its plan. Brought in
    // from the link and read by the scheduler that drives the rounds of an EACH itself; nothing
    // here reads it yet, which is why carrying it changes no reading.
    std::unordered_map<camel::runtime::GCGraph *, std::vector<LoopPc>> loopPcs_;
    // The row sites of this pass's own image, by pc and flat; a pass over a host image reads the
    // host's (`rowSitesAtPc`). The image carries the sites as instructions carry them.
    std::vector<PcRowSites> ownPcRowSites_;
    std::vector<RowSite> ownRowSites_;
    /// What the last producer's run of `callBorrowed` stopped with. A producer's run ends at its
    /// own construct's round boundary, which is a return like any other, so where it stopped comes
    /// back here rather than in the call's result: the rounds of a construct that delivers a
    /// stream are the consumer's to pull, one per pull, and the run itself answers one round.
    bool producerDelivered_ = false;
    /// What the last round handed out, with the reference its round took for the one that keeps it
    /// (`camel::execute::detail::DeliveredValue`): a pull takes it over, and a round value a run
    /// takes the place of gives its reference back when this name is replaced.
    camel::execute::detail::DeliveredValue producerElement_{};
    size_t producerResumePc_ = 0;
    /// The construct whose range a call runs (`callEachRange`); null for every other run. The
    /// loop's End event leaves at every round of a range, as a producer's leaves after one round.
    const camel::runtime::ExecLoop *eachRangeLoop_ = nullptr;
    /// The repetition hook of the call that is running this interpreter: the host hands it in with
    /// that call (`callHosted`, `callChainEntry`, `callEachRange`) and it lasts only for the run.
    /// Empty: the interpreter keeps the loops linear.
    FastVmEachHook eachHook_;
    /// A stream consumption the fast interpreter opened and the pulls it made of that producer,
    /// for the run's account of which back end ran the stream. A profile build resets them at the
    /// start of each run and reports them in `statsAtExit` under `gc_stats`; a Release build
    /// carries neither the reset, the addition nor the report (`camel/core/build_mode.h`).
    size_t streamRegionOpens_   = 0;
    size_t streamProducerPulls_ = 0;
    /// Runs whose reachable graphs held a JOIN, and which the node VM ran instead (see apply).
    /// Counted and reported only by a profile build; a Release build leaves it at zero.
    size_t nodeVmFallbacks_ = 0;
    /// This call was entered at a chain's head (`callChainEntry`): its ENDCHAIN ends the call at
    /// the borrowed frame without releasing it. Cleared on return and on any exception.
    bool chainEntryStop_ = false;
    /// The root frame this run borrowed from its host, whether at a chain's head or for one range
    /// of a repetition: a tail call leaves it in place and a fault does not release it. Null when
    /// the root frame is this run's own. Restored on return and on any exception.
    ctx::Frame *borrowedRootFrame_ = nullptr;
    bool isBorrowedRoot(const ctx::Frame *frame) const {
        return borrowedRootFrame_ != nullptr && frame == borrowedRootFrame_;
    }
    // The programs whose graphs the run executes (a frozen graph names its callees by id).
    camel::execute::RunPrograms programs_;
    // The image this pass interprets, when a host owns it (hosted.cpp). Null for the pass's own
    // bytecode, which keeps its entries in process-shared version state as before.
    FastVMHostImage *hostImage_ = nullptr;
    /// The number of bytecodes this pass may read. A host publishes it atomically: its image
    /// appends ranges while other threads run the ranges already there, so a reader must not ask
    /// the shared vector for its size. A pass that owns its bytecode has no such writer.
    size_t bytecodeCount() const;
    std::vector<slot_t> tailArgValuesScratch_;

    /// What a graph version's JIT compilation refused it for: the function the graph is, the
    /// operator the back end would not compile, the sentence and the pc.
    ///
    /// Declared in both configurations. The interface further down names it in a build without the
    /// JIT as well (the stub that answers "no version has machine code" takes one and ignores it),
    /// and a type that exists only where a back end exists cannot be named there.
    struct JitRefusal {
        std::string function;
        std::string rejectedOperator;
        std::string reason;
        size_t pc = 0;
    };

#if ENABLE_FASTVM_JIT
    std::unique_ptr<jit::IJitBackend> jitBackend_;
    /// The pass's lock for a JIT compile, held for the whole compile: the backend's code pages and
    /// page table (`jitBackend_`, a back end this pass makes for itself), this pass's bytecode
    /// vector and code space, the version's entry, and the extra words a compile writes on the
    /// bytecode are all written for this pass's back end and this pass's versions, so two threads
    /// of one run that meet the same graph compile it once under it
    /// (`fastvm.cpp#compileAndCacheGraph`), and a compile in another context -- which has a pass, a
    /// back end and versions of its own -- neither waits for this one nor makes it wait. The JIT
    /// coverage probe compiles through the same back end and takes the same lock
    /// (`fastvm_stats.cpp#FastVMSchedPass::statsNoteGraph`). Held for a compile and released before
    /// the code runs: a run never takes it.
    std::mutex jitCompileMutex_;
    /// The graph version each JIT entry was compiled for, by entry. The pass makes it, the leases
    /// of the versions hold it weakly: an entry is erased when the collector frees its version,
    /// because the version's address can be reused and a stale entry would name a graph that is
    /// gone. Its own mutex, as the interpreter thread reads it while another compiles.
    struct JitGraphCache {
        std::mutex mutex;
        std::unordered_map<jit::JitEntryFn, camel::runtime::GCGraph *> byFn;
        void forget(jit::JitEntryFn fn) {
            std::lock_guard lock(mutex);
            byFn.erase(fn);
        }
    };
    std::shared_ptr<JitGraphCache> jitCache_ = std::make_shared<JitGraphCache>();
    mutable std::mutex jitCacheMutex_;
    /// What a graph version's JIT compilation refused it for, keyed by the version. The
    /// version's own state carries one flag (`jitCompileFailedOf`); this is what a report names,
    /// and it is erased with the version's code (the same place the version's failure flag is
    /// reset). The operator is empty when the blocker is not an operator bytecode (a call that
    /// writes captured variables, a branch table the lowering cannot read) and when the compiler
    /// failed after the blocker scan (register allocation): the back end names no operator then,
    /// and the reading says so rather than guessing one.
    std::unordered_map<camel::runtime::GCGraph *, JitRefusal> jitRefusals_;
    /// Compile attempts refused because the graph's loops deliver a stream, in this run.
    /// Counted and reported only by a profile build; a Release build leaves it at zero.
    size_t jitStreamRefusals_ = 0;
    jit::JitConfig jitConfig_{};
    jit::TierPolicy tierPolicy_{jitConfig_};
    bool enableJitTraceMir_ = false;
    // Shared JIT call context consumed by interpreter-side FUNC/TAIL slow paths. A pass that
    // runs a program makes it in `apply`; a hosted interpreter has one of its own below.
    void *currentJitCtx_{};
    // The call context of a hosted interpreter, fixed to its frame pool and image bytecodes.
    std::optional<jit::JitContext> hostedJitContext_;
    void compileAndCacheGraph(camel::runtime::GCGraph *graph, size_t entryPc);
    /// Records `fn` as the JIT entry of `graph` and has the version's lease clear it when the
    /// version is freed.
    void attachJitEntry(camel::runtime::GCGraph *graph, jit::JitEntryFn fn);
    /// How many JIT entries name a live graph version (the pass's share of the cache).
    size_t jitEntryCount() const;
    /// What the back end is given to compile `graph`, whose bytecode starts at `entryPc`.
    jit::CompilationUnit jitUnitFor(
        camel::runtime::GCGraph *graph, size_t entryPc,
        const jit::CompilationDebugOptions *debug) const;
    bool jitEnabled() const { return jitConfig_.policy != jit::JitPolicy::Disabled; }
    /// Makes the code generator when this pass has none. A hosted interpreter does not run
    /// `apply`, so it asks for it before compiling its own code (`jit=true`) or when an operator
    /// asks for the machine code of a graph (`jit:exec`).
    void prepareJitBackend();

    Bytecode *materializeCallTarget(size_t pc, Bytecode *bc);
    jit::JitEntryFn jitFnOf(camel::runtime::GCGraph *graph) const;
    void setJitFnOf(camel::runtime::GCGraph *graph, jit::JitEntryFn fn);
    bool jitCompileFailedOf(camel::runtime::GCGraph *graph) const;
    void
    setJitCompileFailedOf(camel::runtime::GCGraph *graph, bool failed, bool resetReport = false);
    bool jitFailureReportedOf(camel::runtime::GCGraph *graph) const;
    void setJitFailureReportedOf(camel::runtime::GCGraph *graph, bool reported);
#else
    // A build without the JIT (ENABLE_FASTVM_JIT=0: every processor but x86-64). The two
    // interpreter loops name these in their indirect call outside any #if; with them the loops
    // compile unchanged and the call goes to the interpreter (see invokeCallOrJit below).
    void *currentJitCtx_{};
    constexpr bool jitEnabled() const { return false; }
#endif

    // Coverage statistics (fastvm_stats.cpp), off unless std::fvm is given stats="file". While
    // they are on, opCounts_ points to one counter per bytecode pc and the interpreter counts
    // every bytecode it runs; otherwise it is null and the interpreter is not slowed.
    struct Stats;
    std::shared_ptr<Stats> stats_;
    std::string statsPath_;
    uint64_t *opCounts_ = nullptr;
    size_t graphLengthOf(camel::runtime::GCGraph *graph) const; // in bytecode units; 0 unknown
    void statsBegin();
    void statsNoteGraph(camel::runtime::GCGraph *graph, size_t pc);
    void statsNoteCompiled(size_t pc);
    void statsWrite();

    // The settings this pass was made with, kept whole: the reading below prints the run's own,
    // and a build without a native code generator has no jitConfig_ to ask for the call count.
    FastVMConfig config_;
    /// Prints the settings the run got, as one line on standard error (`config=true` on the
    /// declaration). The mode is the one this build will use, not the one a declaration asked
    /// for, because a build without a code generator compiles nothing.
    void reportConfig(std::ostream &os) const;

    // The interpreter's own call stack: a direct call (FUNC) pushes its return pc and frame
    // here and does not nest on the native stack. The two arrays start with room for the
    // default limit and grow (outside the hot path) up to the limit in effect.
    std::vector<size_t> pcStack_ = std::vector<size_t>(
        camel::execute::kDefaultMaxRecursionDepth + camel::execute::kEntryCalls);
    std::vector<ctx::Frame *> frameStack_ = std::vector<ctx::Frame *>(
        camel::execute::kDefaultMaxRecursionDepth + camel::execute::kEntryCalls);
    size_t stackDepth_ = 0;
#if ENABLE_FASTVM_JIT
    // For an entry of pcStack_ pushed by the driver of framed code: where the caller's code
    // continues (JitContext::resumeAddr). Grown with pcStack_ by the driver.
    std::vector<uint64_t> resumeStack_;
    // For the same entry: the entry function of the calling activation, so that the return behind
    // the call resumes it without a read of the graph's version state.
    std::vector<jit::JitEntryFn> callerEntryStack_;
#endif
    // Calls that do nest on the native stack: a call through a function value (CALL) and each
    // element call of a higher-order operator run in a nested call(). They are open calls like
    // the ones on pcStack_, and the limit is on the sum.
    size_t nestedCalls_ = 0;
    // Stack depth at the entry of the chain this thread is running. A worker that helps at a join
    // enters another chain with the frames of the chain it was already running still below it;
    // those frames belong to the earlier activation and are not open calls of the chain now run.
    size_t chainBaseDepth_ = 0;
    /// Open graph calls of the chain this thread is running: the recursion limit's count and the
    /// floor a FORK hands to the chain it offers.
    size_t chainOpenCalls() const noexcept {
        const size_t direct = stackDepth_ >= chainBaseDepth_ ? stackDepth_ - chainBaseDepth_ : 0;
        return direct + nestedCalls_;
    }
    /// The calls of `invoke` that found their graph version's prepared state already built: the
    /// version was compiled by an earlier call, so this one compiled nothing.
    size_t invokeReuse_ = 0;

    // A limit of the run met in an activation (the count of open calls, the native stack): the
    // guard records the fault here and raises `LimitStop`, an empty marker no handler of a fault
    // or a diagnostic takes. The activation's own loop reports the fault at the instruction it
    // was executing and leaves by its return; the call's return (`call`) raises the marker again
    // for the activation above it, or throws the report once when the activation is the entry's.
    // The stop is a return rather than the fault raised through the handler of each open call:
    // on Windows that handler keeps about 8-10 KiB of the native stack alive while the next one
    // unwinds (`limits.h`, `kNativeStackMargin`). `limitStop_` is read at a call's return, never
    // per instruction: a walk runs no node after the guard.
    bool limitStop_ = false;
    std::optional<camel::core::error::RuntimeFault> limitFault_;
    std::optional<camel::core::error::Diagnostic> limitDiagnostic_;
    /// Records `fault` as the limit that stops this run and raises the marker.
    [[noreturn]] void stopAtLimit(camel::core::error::RuntimeFault fault);
    /// Reports `limitFault_` at (siteFrame, pc) into `limitDiagnostic_`. Out of line: the frames
    /// that return or unwind hold no report.
    __attribute__((noinline)) void reportLimitFault(ctx::Frame *siteFrame, size_t pc);
    /// Throws the report once, at the entry; `limitStop_` is cleared first.
    [[noreturn]] __attribute__((noinline)) void throwLimitReport();
    /// The stop a call's return sees: the entry throws the report once, any activation above
    /// gets the marker.
    [[noreturn]] __attribute__((noinline)) void leaveLimitStop(bool rootActivation);

    // Raises MaxRecursionDepthExceeded, before the call, when one more nested call would
    // exceed the limit or would not fit the native stack. `caller` is the frame the call is
    // made from.
    void requireNestedCallRoom(const ctx::Frame *caller);
    /// One element call of a higher-order operator: a nested, counted call.
    slot_t callElement(const HigherOrderCallSite &site, ctx::Frame *frame);

    /// Called by the inspected loop before each instruction: records the origin of the
    /// instruction at `pc` as the current runtime origin and reports the instruction to the
    /// execution observer, if any.
    void inspectInstruction(size_t pc, ctx::Frame *frame);
    /// Called by the inspected loop where it catches a fault, before the frames of the stack
    /// are released (a debugger shows the stack and the values there): reports the fault to
    /// the execution observer, if any.
    void observeFault(const camel::core::error::RuntimeFault &fault);

    void precompile(const camel::runtime::Program &program, camel::runtime::GCGraph *runtimeRoot);
    /// Compiles and links a graph that has no bytecode yet (see graphEntryPc).
    void
    compileLate(camel::runtime::GCGraph *graph, const camel::runtime::Program *program = nullptr);
    HigherOrderCallSite higherOrderCallSite(Function *func, const camel::runtime::Program *closure);

    void push(size_t pc, ctx::Frame *frame);
    std::pair<size_t, ctx::Frame *> pop();

    void evalMarkedOperator(
        const MarkOpCode op, data_idx_t self, data_arr_t nargs, data_arr_t wargs,
        ctx::Frame &currFrame);
    /// A call of a graph whose exit turns faults into errors, made through a function value: the
    /// callee runs in an activation of its own, so a fault raised inside it becomes the failed form
    /// of the result. `func` is the callee the call site resolved, `nargs` the call's actual
    /// arguments and `wargs` the sites the call names -- `wargs[0]` is the function and the rest
    /// are the call's `with` arguments, the layout `populateIndirectCallFrame` reads. `callSite`
    /// is the call's row site taken by value (`firstRowSiteAtPc`): the callee's graph may be
    /// compiled here, which appends its sites to the pass's row table and moves it.
    void runFaultBoundaryCall(
        data_idx_t self, Function *func, const camel::runtime::Program *closure, data_arr_t nargs,
        data_arr_t wargs, ctx::Frame &currFrame, bool resultIsDropped,
        std::optional<RowSite> callSite = std::nullopt);
    /// A call whose callee graph's exit turns faults into errors, for a call site that fills the
    /// callee frame its own way: the frames of the call are the ones a fault inside it unwinds and
    /// the caller's are not (the callee's activation knows its start, the frame acquired here), the
    /// callee runs in an activation of its own, and the exit is the kernel's -- a fault becomes the
    /// failed form of the result and a value is boxed by the type the graph's exit node carries.
    /// The plan's rows at the call's position run on both paths, the way the return instruction
    /// would have run them: `callSite` is the row site of the call's bytecode taken by value, and
    /// its position and scope name the rows the call runs (`RowSite`, bytecode.h). `fillFrame`
    /// fills the acquired callee frame; it runs before the call.
    void runFaultBoundaryNested(
        data_idx_t self, ctx::Frame &callerFrame, camel::runtime::GCGraph *calleeGraph,
        const std::function<void(ctx::Frame *)> &fillFrame, const camel::runtime::Program *program,
        bool resultIsDropped, std::optional<RowSite> callSite = std::nullopt);
    /// The first row site at `pc`, by value. The pass's row table is flat and a graph compiled at
    /// run time appends its sites to it (`compileLate`), which moves the table a span of it names,
    /// so a call that keeps its site across such a compile holds the value, not a view of it.
    std::optional<RowSite> firstRowSiteAtPc(size_t pc) const {
        const auto sites = rowSitesAtPc(pc);
        return sites.empty() ? std::nullopt : std::optional<RowSite>(sites.front());
    }

  public:
    /// `hostImage`: the bytecode of a host scheduler to interpret in place of the pass's own
    /// (see "Hosted interpreters" below); nullptr for a pass that runs programs itself.
    FastVMSchedPass(
        const ctx::context_ptr_t &ctx, const FastVMConfig &config = {},
        bytecode_vec_t *hostImage = nullptr)
        : RuntimeGraphSchedulePass(ctx),
          maxRecursionDepth_(camel::execute::recursionLimit(*ctx).frames),
          framePool_(camel::execute::framePoolBytes(maxRecursionDepth_), true),
          bytecodes_(hostImage ? *hostImage : ownBytecodes_)
#if ENABLE_FASTVM_JIT
          ,
          jitConfig_([&config]() {
              jit::JitConfig c{};
              switch (config.jitMode) {
              case FastVMConfig::JitMode::Disabled:
                  c.policy = jit::JitPolicy::Disabled;
                  break;
              case FastVMConfig::JitMode::OnDemand:
                  c.policy = jit::JitPolicy::OnDemand;
                  break;
              case FastVMConfig::JitMode::Always:
                  c.policy = jit::JitPolicy::Always;
                  break;
              }
              c.hotThreshold = config.jitHotThreshold;
              return c;
          }()),
          enableJitTraceMir_(config.enableJitTraceMir)
#endif
    {
        statsPath_ = config.statsPath;
        config_    = config;
        framePool_.setActivities(ctx::frameActivities(ctx));
        framePool_.registerGcTracer();
#if ENABLE_FASTVM_JIT
        // A hosted interpreter never runs `apply`, which is where the pass that runs programs
        // makes the call context its compiled code reads. Give it one of its own, fixed to this
        // interpreter's frame pool and image bytecodes; the hosted driver updates the depth and
        // stack fields before every compiled entry.
        if (hostImage != nullptr) {
            hostedJitContext_.emplace();
            hostedJitContext_->vm      = this;
            hostedJitContext_->base    = bytecodes_.data();
            hostedJitContext_->poolTop = framePool_.topAddr();
            currentJitCtx_             = &*hostedJitContext_;
        }
#endif
    }
    virtual ~FastVMSchedPass();

    virtual const Function *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

    /// `apply`, from `entry` instead of the program's entry graph (nullptr: the same as `apply`).
    const Function *applyFrom(
        const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
        std::ostream &os) override;

    /// Runs `function` -- the pipeline's value, whose graph is the program's root -- as the entry,
    /// with the captures the value carries bound into the graph's closure nodes. This is the
    /// entry run, so its answer sets the process exit code the way `apply` does. `std::jit` is
    /// this pass with the JIT switched on, so both front ends take this entry and the same
    /// capture binding.
    const Function *applyWithFunction(
        const camel::runtime::Program *program, const Function *function,
        std::ostream &os) override;

    /// Runs `graph` of `program` and hands back its value: the fast VM's entry for a caller that
    /// holds a graph and arguments rather than a whole program to run. The node VM's `callGraph` is
    /// the same entry on its machine, and both exist for the same caller: a program that calls a
    /// scheduling pass (design principles 10.1), a kernel that executes the function it is given,
    /// the bindings. The arguments fill the graph's parameters and `withArguments` its `with`
    /// ports; `closure` fills the body's captured values, which only a caller holding the function
    /// value knows -- a caller that does not leaves them as the graph has them.
    ///
    /// The arguments are borrowed: the caller keeps the references it holds (a kernel passes the
    /// operands its operator was given, `values-and-memory` 6), the entry gives the callee one
    /// reference per counted formal and runs the formal's entry rows before the first instruction,
    /// and the callee gives those references back at the formals' last uses. A caller handing over
    /// references it made for the call releases its own after the call returns; `callGraph`'s
    /// callers hand the references themselves over, so that entry takes none.
    ///
    /// What is prepared is the graph version's, not this call's: the bytecode is compiled on the
    /// first call of a version and the version's entry pc is read from the graph after that
    /// (`compileLate`), so a second call of the same function compiles nothing
    /// (`invokeReuseCount`). A version the collector freed is gone with its entry.
    slot_t invoke(
        const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
        camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
        std::span<const slot_t> withArguments, std::span<const slot_t> closure);

    /// Calls that found their graph version's prepared state already built: the reading that says a
    /// function invoked twice was compiled once.
    size_t invokeReuseCount() const { return invokeReuse_; }

    /// The pcs of each loop's three events in the image, for the scheduler that drives the rounds
    /// of an EACH itself (nullptr for a graph whose loops are not in this image). A hosted
    /// interpreter's image owns the places, and a graph version has a bytecode range per program,
    /// so the caller names the pc its frame runs: the places are pcs in that range.
    const std::vector<LoopPc> *loopPcsOf(camel::runtime::GCGraph *graph, size_t pc) const;
    /// The pcs of each loop's event in `program`'s range for `graph` (nullptr when that range is
    /// not in this image). A region recipe names the program whose graph it consumes, so the
    /// consumption asks by that program rather than by a pc of its own.
    const std::vector<LoopPc> *
    loopPcsOf(camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const;
    /// The row sites of the instruction at `pc`: the positions and scopes whose rows it runs. The
    /// interpreter and the JIT helpers read them off the instruction's pc; a pc outside the image,
    /// or one that carries no site, answers none.
    std::span<const RowSite> rowSitesAtPc(size_t pc) const;
    /// The site of the instruction at `pc` on `frame`: the position, the node, the scope and the
    /// mode off the instruction's row site. An instruction the image gives no site runs no rows and
    /// answers a site no position and no node; nothing reads a position off the result slot. A
    /// merge site names the scope the chosen arm keeps at the merge, and `joinArm` is the arm the
    /// choice slot picked (a negative value for an instruction that is not a merge).
    camel::execute::OperatorCallSite
    rowSiteAtPc(camel::core::context::Frame &frame, size_t pc, int32_t joinArm = -1) const;

    /// Tells this pass that it interprets `image`, whose own entry and loop-place tables are the
    /// ones to use. The image outlives the pass (the host owns both).
    void setHostImage(FastVMHostImage *image) { hostImage_ = image; }
    /// The program a frame's graph belongs to, for the fault selection a frame's exit makes.
    /// A hosted interpreter of an image that takes no run-time graphs names its program; a
    /// registered run answers by the graph.
    const camel::runtime::Program *faultProgramFor(const camel::runtime::GCGraph *graph) const;

    /// Opens the program's run for a hosted interpreter that resolves graphs through bytecode
    /// (the single-threaded parallel path). Does nothing when this pass already runs it.
    void beginHostedRun(const camel::runtime::Program &program);
    /// Joins the run the initiating thread opened for this program instead of opening a second
    /// one: the worker is part of that run, so it neither counts in or out nor advances the epoch.
    void borrowHostedRun(const camel::runtime::Program &program);

#if ENABLE_FASTVM_JIT
    /// The refusal recorded for `graph`'s version, when the back end would not compile it: the
    /// function and, when the back end named one, the operator it refused. A report (and a test)
    /// reads this instead of parsing a log sentence.
    std::optional<JitRefusal> jitRefusalOf(camel::runtime::GCGraph *graph) const;

    /// Whether `graph` calls a graph whose exit turns faults into errors. Such a call is a fault
    /// boundary, and the boundary is opened where the interpreter's CALL arm opens it; a graph
    /// that makes one of those calls is not compiled, so it runs where the boundary is.
    bool callsAcrossFaultBoundary(const camel::runtime::GCGraph *graph) const;

    /// Whether `graph`'s version has machine code: an entry the back end compiled for that version
    /// and that is still the version's own. "Has machine code" is not "the JIT is enabled" -- a
    /// build without one, a version the back end refused and a version whose entry was erased with
    /// it all answer false. A caller that must not fall back to the interpreter (`jit::compile`
    /// runs compiled code and never a replayed interpretation) asks this before it schedules
    /// anything.
    bool hasJitCodeFor(const camel::runtime::GCGraph *graph) const;

    /// Compiles `graph`'s version now and answers whether it has machine code afterwards: the other
    /// half of the question above, and the one a caller that must not fall back to the interpreter
    /// (`jit::compile`) has to ask, because `#jit` allows no replayed interpretation. Asking
    /// "has it code" before that call would refuse a program for a version the JIT simply has not
    /// warmed up yet (`hot_threshold`), and asking after would let the interpreter run it once.
    /// The refusal must therefore be learned after a compile attempt and before any execution.
    ///
    /// This forces the compilation of one version, bypassing the tier policy; it changes no default
    /// scheduling -- only a caller that asks gets the compile. When the back end refuses, the
    /// answer is false and `why`, if given, is the refusal the back end recorded (function,
    /// operator, reason, pc), the same one `jitRefusalOf` reads.
    bool ensureJitCodeFor(camel::runtime::GCGraph *graph, JitRefusal *why = nullptr);

    /// Compiles, before the program runs, every graph a `jit:exec` operator of the program names:
    /// the functions the programmer tagged `#jit`. The tag is an explicit choice, so there is no
    /// call count to wait for, and the machine code is made when the pass starts the run, not at
    /// the first call -- the compile time is part of start-up and not of the timed execution. A
    /// graph the back end declines keeps no code, and its calls run the original graph.
    void compileTaggedGraphs();

    /// The call of a FUNC bytecode of framed code whose callee has frameless machine code, made on
    /// the spot: the callee's frame is a block on the machine stack, the arguments are copied to its
    /// parameter slots and the callee's entry runs, with no exit to the driver and no pool frame.
    /// True when the call was made and its result stored in `frame`; false when it is not one this
    /// can make (no machine code yet, framed code, a frame too large for the stack block, a write
    /// to captured variables), and then nothing was done and the driver makes the call. A fault the
    /// callee records is the caller's to leave through, as for any helper.
    bool tryDirectFramelessCall(Bytecode &bc, ctx::Frame *frame, void *jitCtx);
#else
    /// A build without the JIT compiles no version, so no version has machine code.
    constexpr bool hasJitCodeFor(const camel::runtime::GCGraph *) const { return false; }
    /// And none can be compiled now.
    constexpr bool ensureJitCodeFor(camel::runtime::GCGraph *, JitRefusal * = nullptr) {
        return false;
    }
#endif

    /// `rootActivation`: the frame is the activation this run (or this host chain) entered, so a
    /// fault that ends it is answered for here instead of being handed to a caller's call node
    /// (gotovm.cpp, `handleFaultedReturn`). The host's entries pass true; an activation this pass
    /// runs for a callee -- the driver's remainder or its interpreted callee -- passes false and
    /// hands its fault on.
    CallResult callBorrowed(size_t pc, ctx::Frame *rootFrame);
    CallResult callBorrowed(size_t pc, ctx::Frame *rootFrame, bool rootActivation);
    /// One call of `callBorrowed` that is a producer's run: it ends at the round boundary of
    /// `producing` instead of at RETN, because the rounds of a construct that delivers a stream are
    /// pulled by a consumer and not by the run the construct stands in (`streams note 2.3`).
    CallResult
    callBorrowed(size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing);
    CallResult callBorrowed(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        bool rootActivation);
    /// The same loop resumed at the OPER pc an activation stopped at. `resume` is the state the
    /// wait took before it yielded; the loop's frames and call stack were never unwound.
    CallResult callBorrowed(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait = false);
    CallResult callBorrowed(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait, bool rootActivation);
    /// What one pull of a producer's activity answered: the element a round handed out and the pc
    /// the next pull goes on from, or that the construct has no round left.
    struct ProducerPull {
        bool delivered = false;
        /// The element a round handed out, with the reference its round took for the one that
        /// keeps it (`camel::execute::detail::DeliveredValue`); a run the pull hands out instead
        /// replaces it and the round value's reference goes back with it.
        camel::execute::detail::DeliveredValue element{};
        size_t resumePc = 0;
    };
    ProducerPull
    pullProducer(ctx::Frame &frame, size_t pc, const camel::runtime::ExecLoop &producing);
    /// Opens one consumption of a region recipe's producer: the activity holds the frame the
    /// rounds run in and the pc they are at, so a pull goes on from where the last one stopped.
    std::unique_ptr<camel::core::exec::StreamActivity> openRegion(const ::Stream &recipe);
    /// Writes the recipe of a loop that delivers its rounds as a stream into the loop's own slot
    /// of `frame`: what the interpreter's LBEG writes before it leaves the construct. The rounds
    /// are not run here; a consumer's activity pulls them from the recipe.
    void writeDeliveringLoopRecipe(ctx::Frame &frame, const camel::runtime::ExecLoop &construct);
    /// One piece of stream work a worker runs with this pass and its region opener installed, so a
    /// producer's next rounds resume on the worker's own interpreter, not on the one that opened
    /// its activity. The work is a function and a context, not a `std::function`, so a prefetch
    /// mark adds no allocation to the element path.
    using StreamWork = void (*)(void *);
    void runStreamWork(StreamWork work, void *context);
    /// The same loop compiled a second time with the hooks of the execution observer
    /// (inspectvm.cpp): what a program runs on while an observer is installed.
    CallResult callBorrowedInspected(size_t pc, ctx::Frame *rootFrame);
    CallResult callBorrowedInspected(size_t pc, ctx::Frame *rootFrame, bool rootActivation);
    /// The observer's loop with a producer's run: the same early return at the construct's round
    /// boundary, with the hooks on (`inspectvm.cpp` compiles this file again under that name).
    CallResult callBorrowedInspected(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing);
    CallResult callBorrowedInspected(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        bool rootActivation);
    /// The observer's loop with the hosted resume state: the same signature as the waiting loop,
    /// compiled a second time under another name (`inspectvm.cpp`).
    CallResult callBorrowedInspected(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait = false);
    CallResult callBorrowedInspected(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait, bool rootActivation);
    /// The same loop compiled a third time, only for a round that a host owns
    /// (`callEachRange`): eachrangevm.cpp compiles gotovm.cpp under this name, and only this build
    /// carries the `faultRound` stop at a root-frame node boundary. The ordinary and inspected
    /// loops have no such instruction.
    CallResult callBorrowedEachRange(size_t pc, ctx::Frame *rootFrame);
    CallResult callBorrowedEachRange(size_t pc, ctx::Frame *rootFrame, bool rootActivation);
    CallResult callBorrowedEachRange(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing);
    CallResult callBorrowedEachRange(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        bool rootActivation);
    CallResult callBorrowedEachRange(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait = false);
    CallResult callBorrowedEachRange(
        size_t pc, ctx::Frame *rootFrame, const camel::runtime::ExecLoop *producing,
        const HostedResume *resume, bool mayWait, bool rootActivation);
    slot_t call(size_t pc, ctx::Frame *rootFrame, bool rootActivation = false);

    // Shared by interpreted and JIT native-operator paths. `pc` is the instruction this operator
    // is, in the image the caller executes: the anchor names the node it belongs to through it
    // (native_call.cpp), so it is stated rather than found. The operator's rows run at its
    // position on the frame, inside the hook the operator runs through. `parallelChains` is the
    // interpreter loop's answer to the fork-shared question, handed to the rows.
    slot_t
    invokeNativeOperator(const Bytecode &bc, ctx::Frame &frame, size_t pc, bool parallelChains);
    /// Forms the arrival request of an `arrivesLater` operator without running its kernel. The
    /// views are the ones invokeNativeOperator builds, so the declaration sees the same call.
    bool invokeArrivalHook(
        const Bytecode &bc, ctx::Frame &frame, camel::core::sem::ArrivalRequest &request);
    /// Runs the completion rows of a waiting operator once, with the arrival its slot now holds.
    /// The kernel is not run a second time; the rows see the value the arrival produced.
    slot_t completeWaitingOperator(
        const Bytecode &bc, ctx::Frame &frame, size_t pc, double arrival, bool parallelChains);

    /// Wait counters of this interpreter, for the host's `wait_stats` line in a profile build.
    struct WaitStats {
        uint64_t suspends         = 0;
        uint64_t resumes          = 0;
        uint64_t dueNow           = 0;
        uint64_t fallbackNested   = 0;
        uint64_t fallbackProducer = 0;
        uint64_t fallbackOther    = 0;
    };
    WaitStats waitStats() const {
        if constexpr (camel::profile::kProfile) {
            return {
                waitSuspends_,
                waitResumes_,
                waitDueNow_,
                waitFallbackNested_,
                waitFallbackProducer_,
                waitFallbackOther_};
        } else {
            return {};
        }
    }

    // ---- Hosted interpreters (hosted.cpp) --------------------------------------------------
    //
    // A scheduler that evaluates graphs itself (the parallel scheduler) can run some of them
    // as bytecode: it compiles them once into an image (FastVMHostImage), constructs one pass
    // per thread over that image, and enters it with the two calls below. Such a pass never
    // runs apply(); it interprets only (the JIT stays off) and never compiles.
    //
    // One pass belongs to one thread: its frame pool, call stack and counters are not shared.
    // The image is shared and read-only while hosted calls run.

    /// A frame of `graph` from this interpreter's pool, for the host to fill with the
    /// arguments of a hosted call. It must be passed to callHosted next (the pool is a stack).
    ctx::Frame *acquireHostedFrame(camel::runtime::GCGraph *graph) {
        return framePool_.acquire(graph->frameLayout());
    }
    /// Runs the graph compiled at `pc` on `frame` (from acquireHostedFrame) and returns its
    /// value; the frame is released whether the call returns or throws. `hostOpenCalls`: the
    /// calls open on this thread in the host, the hosted one included; the interpreter counts
    /// its own calls on top of them, so the recursion limit is reached at the same call as in
    /// the host. A fault leaves as a located Diagnostic, as from call(); whether it is recorded
    /// is the host's choice (camel::core::error::DescribedFaultScope).
    /// `allowWait`: the host is the root call of a single-threaded parallel run, so an
    /// `arrivesLater` operator may stop the activation instead of blocking the thread. With
    /// `waiting` in the answer, the frame and call stack are kept for resumeHostedWait(); every
    /// other outcome has already released the frame and restored the caller's depth. `eachHook`
    /// is the host's repetition hook for this call, or empty to keep the loops linear.
    CallResult callHosted(
        size_t pc, ctx::Frame *frame, size_t hostOpenCalls, bool allowWait = false,
        FastVmEachHook eachHook = {});
    /// Runs one round of `loop` in a range the host owns: enters at the loop's round start, and
    /// the loop's End event leaves after every round, kept or not; the host owns the range's
    /// progress and enters the next round. The frame is the host's: a round returns with it and
    /// neither the loop's own end nor a fault releases it. `openCalls` is the number of graph
    /// calls open on the host thread below the range, as for callHosted; `eachHook` is the
    /// host's repetition hook for this call.
    CallResult callEachRange(
        ctx::Frame *frame, const camel::runtime::ExecLoop &loop, size_t roundStartPc,
        size_t openCalls, FastVmEachHook eachHook);
    /// Waits for the pending activation of a waiting hosted call. A real-clock run sleeps on the
    /// activation's condition until the table takes the arrival; a virtual-clock run has no other
    /// runnable work, so it moves the clock with advanceVirtualClock() and expects that arrival.
    /// Neither path calls the blocking kernel: the activation is the only wait the interpreter
    /// holds.
    void waitForHostedWait(bool virtualMode);
    /// Resumes the activation waitForHostedWait() released, on the host thread that owns the
    /// interpreter. Returns the call's answer when the activation finished, or another wait when
    /// the resumed code reaches a second `arrivesLater` operator.
    CallResult resumeHostedWait(FastVmEachHook eachHook = {});

    /// Runs a chain segment entered at `pc` on `frame` (which belongs to another activation of
    /// this interpreter's pool or to the scheduler) until the segment's ENDCHAIN, and returns
    /// without releasing `frame`. `frame` stays the caller's: it is not given back on success, and
    /// a borrowed root frame is not released on a fault either; the frames this run pushed above
    /// it are. A normal ENDCHAIN answers {NullSlot, nullptr}; a RETN before it answers the frame it
    /// would release, which the caller then owns. The thread that takes a chain in the parallel
    /// scheduler enters through this; `openCalls` is the number of graph calls the offering thread
    /// had open (the recursion limit's floor); `eachHook` is the host's repetition hook for this
    /// call.
    CallResult callChainEntry(
        size_t pc, ctx::Frame *frame, size_t openCalls = 0, FastVmEachHook eachHook = {});

    /// Entry pc of `graph`, compiling it (and what it reaches) first when it was created after
    /// startup, e.g. a gradient built at run time.
    size_t
    graphEntryPc(camel::runtime::GCGraph *graph, const camel::runtime::Program *program = nullptr);
    uint32_t noteIndirectCall(camel::runtime::GCGraph *graph) const;

    // Frames of direct calls and tail calls: used by the interpreter loops with and without
    // the JIT, and by compiled code.
    inline ctx::Frame *acquireFrameForCall(camel::runtime::GCGraph *graph) {
        GUARD(graph != nullptr, "Runtime graph is null.");
        return framePool_.acquire(graph->frameLayout());
    }
    inline ctx::Frame *acquireFrameForTail(camel::runtime::GCGraph *graph) {
        GUARD(graph != nullptr, "Runtime graph is null.");
        ctx::Frame *f = framePool_._acquire(graph->frameLayout());
        framePool_._resetTop();
        return f;
    }
#if ENABLE_FASTVM_JIT
    /// Enters an entry graph's compiled code with this pass and its region opener installed, as a
    /// run of the interpreter enters it (`callBorrowed`): the code can pull a producer through a
    /// stream consumption the way the interpreter's loop events do.
    slot_t invokeJitEntry(jit::JitEntryFn fn, ctx::Frame *frame, void *jitCtx);
    /// `rootActivation`: the frame is the activation this run (or this host chain) entered, so a
    /// fault that ends it is reported (or, for a hosted pass, described) here instead of being
    /// handed to a caller's call node.
    slot_t invokeOwnedJitFrame(
        jit::JitEntryFn fn, ctx::Frame *frame, void *jitCtx, bool rootActivation = false);
    /// The driver of framed code (x64::JitExitKind): runs `fn` on `frame` and does, for every
    /// exit the code takes, what the interpreter does for that bytecode, until the activation
    /// entered here has returned. Calls between framed graphs stay in this loop, on the
    /// interpreter's call stack (push / pop), and do not nest on the native stack.
    ///
    /// A fault a node of an activation takes is recorded at its node and the activation's
    /// remaining bytecodes run on in the interpreter, as they do in a run without the JIT: the
    /// compiled code's fault is the interpreter's fault, not the end of the activation.
    slot_t
    runFramedJit(jit::JitEntryFn fn, ctx::Frame *frame, void *jitCtx, bool rootActivation = false);
    bool jitFramedOf(camel::runtime::GCGraph *graph) const;
    /// Whether the bytecode at `pc` in the frame's graph is an instruction of a node, and where
    /// that node's instructions end: the table the interpreter's fault gate reads (gotovm.cpp,
    /// `faultNodeAtPc`).
    bool jitFaultNodeAtPc(
        const ctx::Frame *frame, size_t pc, size_t &end, camel::runtime::gc_node_ref_t &node) const;
    /// Records the fault compiled code reported in the JitContext at the node of its bytecode in
    /// `cur` and returns the bytecode after that node's instructions. A fault no node takes (a
    /// limit of the run, a diagnostic, memory) ends the activation here, at the bytecode's place.
    size_t recordJitFaultAtNode(void *jitCtx, ctx::Frame *cur);
    /// Runs the remaining bytecodes of `frame` from `startPc` in the interpreter, with `frame` as
    /// the activation whose exit answers for the faults the frame holds. The activation's exit
    /// throws its fault on (a PropagatedFault when not at a fault boundary, the boundary's
    /// diagnostic at one); a tail call of compiled code comes back as that call (tailFn), and a
    /// tail call of interpreted code replaces the faulted frame and runs to its end (a value).
    CallResult runRemainderInInterpreter(ctx::Frame *frame, size_t startPc);
    /// Raises the located diagnostic of the fault compiled code recorded in the JitContext
    /// before it returned (`frame` is the frame it was entered on).
    [[noreturn]] void raiseJitFault(void *jitCtx, ctx::Frame *frame);
    inline ctx::Context &context() { return *context_; }
    camel::runtime::GCGraph *jitFnToGraph(jit::JitEntryFn fn) const;
    slot_t invokeCallOrJit(
        size_t pc, camel::runtime::GCGraph *runtimeGraph, ctx::Frame *frame, void *jitCtx,
        uint32_t callCount = 0);
#else
    /// Without the JIT a call is a call of the interpreter.
    inline slot_t
    invokeCallOrJit(size_t pc, camel::runtime::GCGraph *, ctx::Frame *frame, void *, uint32_t = 0) {
        return call(pc, frame);
    }
#endif
};
