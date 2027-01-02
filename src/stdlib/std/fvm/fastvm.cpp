// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "fastvm.h"
#include "camel/core/arrival_table.h"
#include "camel/core/build_mode.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/module/module.h"
#include "camel/core/rtdata/aggregate.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/view.h"
#include "camel/execute/call_result.h"
#include "camel/execute/executor.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/fault_propagation.h"
#include "camel/execute/function_call.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/loop_driver.h"
#include "camel/execute/loop_frame.h"
#include "camel/execute/observer.h"
#include "camel/execute/operator_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/stream_recipe.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/counters.h"
#include "camel/profile/profile.h"
#include "camel/runtime/call_handoff.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/formal_slot.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/stream_constructs.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"
#include "hosted.h"
#include "nodevm.h"
#include "opperf.h"
#include "runtime_support.h"
#include "version_state.h"

#include <algorithm>
#include <atomic>
#include <limits>

#if ENABLE_FASTVM_JIT
#include "jit/backend/backend.h"
#include "jit/runtime/trampoline.h"

#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#endif

using namespace std;
using namespace camel::core::error;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using namespace camel::core::context;

#if ENABLE_FASTVM_JIT
using namespace camel::jit;
#endif

namespace {

// Framed code reads the collector's request for a safepoint as one byte.
static_assert(sizeof(camel::core::mm::detail::autoSpaceSafepointSlowPath) == 1);

constexpr uintptr_t kFastVmFlagCompileFailed   = 1u << 0;
constexpr uintptr_t kFastVmFlagFailureReported = 1u << 1;

inline camel::runtime::FastVmCodeEntry *fastVmActiveEntry(camel::runtime::GCGraph *graph) {
    if (!graph) {
        return nullptr;
    }
    auto &state = camel::runtime::fastVmStateOf(*graph);
    return state.hasEntries() ? &state.active() : nullptr;
}

inline const camel::runtime::Program *fastVmActiveProgram(camel::runtime::GCGraph *graph) {
    const auto *entry = fastVmActiveEntry(graph);
    return entry ? entry->program : nullptr;
}

inline std::optional<size_t> fastVmEntryPcOf(camel::runtime::GCGraph *graph) {
    const auto *entry = fastVmActiveEntry(graph);
    if (entry == nullptr || !entry->ready.load(std::memory_order_acquire) || entry->entryPc == 0) {
        return std::nullopt;
    }
    return static_cast<size_t>(entry->entryPc - 1);
}

/// The entry for this program and table, without selecting it. A caller that is about to run the
/// entry selects it, so the JIT and flags it reads are this entry's rather than whichever program
/// ran last.
inline std::optional<size_t> fastVmEntryPcFor(
    camel::runtime::GCGraph *graph, const camel::runtime::Program *program,
    const camel::runtime::EnvTableSet *tables) {
    if (!graph) {
        return std::nullopt;
    }
    auto *entry = camel::runtime::fastVmStateOf(*graph).findEntry(program, tables);
    if (entry == nullptr || !entry->ready.load(std::memory_order_acquire) || entry->entryPc == 0) {
        return std::nullopt;
    }
    return static_cast<size_t>(entry->entryPc - 1);
}

inline bool fastVmSelectEntryAtPc(camel::runtime::GCGraph *graph, size_t pc) {
    if (!graph) {
        return false;
    }
    auto &state = camel::runtime::fastVmStateOf(*graph);
    if (camel::runtime::FastVmCodeEntry *entry = state.entryAtPc(pc)) {
        state.selectEntry(*entry);
        return true;
    }
    return false;
}

inline std::optional<size_t> fastVmGraphLengthOf(camel::runtime::GCGraph *graph) {
    const auto *entry = fastVmActiveEntry(graph);
    if (entry == nullptr || !entry->ready.load(std::memory_order_acquire) ||
        entry->graphLength == 0) {
        return std::nullopt;
    }
    return static_cast<size_t>(entry->graphLength - 1);
}

#if ENABLE_FASTVM_JIT
// A compile on one thread publishes the entry and the flags while a run on another thread reads
// them (`version_state.h`, `FastVmCodeEntry`): every access to the two words is a `std::atomic_ref`
// load or store. The shape is published first and the entry second, both with release, and the
// entry is loaded with acquire before the flags are read, so a reader that sees a JIT entry sees
// the shape of the code it names.
inline jit::JitEntryFn fastVmJitEntryOf(camel::runtime::GCGraph *graph) {
    auto *entry = fastVmActiveEntry(graph);
    if (!entry) {
        return nullptr;
    }
    return reinterpret_cast<jit::JitEntryFn>(
        std::atomic_ref<uintptr_t>(entry->jitEntry).load(std::memory_order_acquire));
}

inline void setFastVmJitEntryOf(camel::runtime::GCGraph *graph, jit::JitEntryFn fn) {
    if (auto *entry = fastVmActiveEntry(graph)) {
        std::atomic_ref<uintptr_t>(entry->jitEntry)
            .store(reinterpret_cast<uintptr_t>(fn), std::memory_order_release);
    }
}

/// Selects the entry that owns this JIT entry. Direct calls enter compiled code by the function the
/// caller's bytecode holds, without a graph lookup first; the flags and lease they read are this
/// entry's.
inline bool fastVmSelectEntryOfJit(camel::runtime::GCGraph *graph, jit::JitEntryFn fn) {
    if (!graph || fn == nullptr) {
        return false;
    }
    auto &state = camel::runtime::fastVmStateOf(*graph);
    camel::runtime::FastVmCodeEntry *owner = nullptr;
    state.forEachEntry([&](camel::runtime::FastVmCodeEntry &entry) {
        if (owner == nullptr && entry.ready.load(std::memory_order_acquire) &&
            std::atomic_ref<uintptr_t>(entry.jitEntry).load(std::memory_order_acquire) ==
                reinterpret_cast<uintptr_t>(fn)) {
            owner = &entry;
        }
    });
    if (owner != nullptr) {
        state.selectEntry(*owner);
        return true;
    }
    return false;
}
#endif

inline uintptr_t fastVmFlagsOf(camel::runtime::GCGraph *graph) {
    auto *entry = fastVmActiveEntry(graph);
    return entry ? std::atomic_ref<uintptr_t>(entry->flags).load(std::memory_order_acquire) : 0;
}

inline bool fastVmJitCompileFailedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagCompileFailed) != 0;
}

inline void setFastVmJitCompileFailedOf(camel::runtime::GCGraph *graph, bool failed) {
    auto *entry = fastVmActiveEntry(graph);
    if (!entry) {
        return;
    }
    auto flagsWord  = std::atomic_ref<uintptr_t>(entry->flags);
    uintptr_t flags = flagsWord.load(std::memory_order_relaxed);
    flags = failed ? (flags | kFastVmFlagCompileFailed) : (flags & ~kFastVmFlagCompileFailed);
    flagsWord.store(flags, std::memory_order_release);
}

inline bool fastVmJitFailureReportedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagFailureReported) != 0;
}

inline void setFastVmJitFailureReportedOf(camel::runtime::GCGraph *graph, bool reported) {
    auto *entry = fastVmActiveEntry(graph);
    if (!entry) {
        return;
    }
    auto flagsWord  = std::atomic_ref<uintptr_t>(entry->flags);
    uintptr_t flags = flagsWord.load(std::memory_order_relaxed);
    flags = reported ? (flags | kFastVmFlagFailureReported) : (flags & ~kFastVmFlagFailureReported);
    flagsWord.store(flags, std::memory_order_release);
}

#if ENABLE_FASTVM_JIT
constexpr uintptr_t kFastVmFlagJitFramed = 1u << 2; // the JIT entry is framed code

inline bool fastVmJitFramedOf(camel::runtime::GCGraph *graph) {
    return (fastVmFlagsOf(graph) & kFastVmFlagJitFramed) != 0;
}

inline void setFastVmJitFramedOf(camel::runtime::GCGraph *graph, bool framed) {
    auto *entry = fastVmActiveEntry(graph);
    if (!entry) {
        return;
    }
    auto flagsWord  = std::atomic_ref<uintptr_t>(entry->flags);
    uintptr_t flags = flagsWord.load(std::memory_order_relaxed);
    flags           = framed ? (flags | kFastVmFlagJitFramed) : (flags & ~kFastVmFlagJitFramed);
    flagsWord.store(flags, std::memory_order_release);
}

/// Whether the graph runs a loop of regions (`docs/internals/exec-relation.cn.md`, section 5;
/// ExecPlan::loops). Such a graph is compiled at its first call even under the on-demand threshold:
/// its cost is the rounds, which a call count cannot see, and the entry function of a program —
/// entered once — can be where a ten-million-round loop is written.
inline bool graphHasLoopRegions(const camel::runtime::GCGraph *graph) {
    if (graph == nullptr) {
        return false;
    }
    return !camel::execute::planOf(*graph).loops.empty();
}

/// The call count the tier rule is given for an entry graph. An entry graph is not called: the
/// program enters it once, so it has no call site to count (`invokeCallOrJit`'s `callCount`). Zero
/// is what that is, and it keeps the rule's own answer for such a graph: the eager-loop arm is the
/// one an entry graph can take (`tier_policy.h`).
constexpr uint32_t kEntryGraphCalls = 0;

/// Whether the graph hands a stream out as its own result. Such a graph is left to the
/// interpreter: its recipe is what the caller receives, and the rounds the stream names are
/// entered in the frame an activity holds (docs/internals/exec-relation.cn.md 9, the back ends). A
/// graph that holds a delivering loop and consumes its stream itself is compiled: the compiled LBEG
/// asks the runtime helper for the recipe and jumps past the loop, so only the recipe's writer is
/// the runtime's and the rest of the graph is code. A graph that only consumes a stream is compiled
/// as well: its loop pulls the activity through the runtime call the interpreter's loop events
/// make.
inline bool graphHandsOutStream(const camel::runtime::GCGraph *graph) {
    if (graph == nullptr) {
        return false;
    }
    bool delivers = false;
    for (const camel::runtime::ExecLoop &loop : camel::execute::planOf(*graph).loops) {
        if (loop.delivers) {
            delivers = true;
            break;
        }
    }
    if (!delivers) {
        return false;
    }
    const camel::runtime::GCNode *result = graph->returnNode();
    if (result == nullptr) {
        result = graph->outputNode();
    }
    return result != nullptr && camel::runtime::holdsStreamValue(result->dataType());
}
#endif

inline uint32_t incFastVmIndirectCallCountOf(camel::runtime::GCGraph *graph) {
    if (!graph) {
        return 0;
    }
    constexpr uintptr_t kMax = std::numeric_limits<uint32_t>::max();
    // A relaxed add: the version is run by several threads when its bytecode is handed over
    // (`std::prl`), and each indirect call made on any of them counts once for the tier rule. The
    // saturated form keeps the count at the rule's own ceiling.
    auto &count         = camel::runtime::fastVmStateOf(*graph).indirectCallCount;
    const uintptr_t raw = count.fetch_add(1, std::memory_order_relaxed);
    if (raw >= kMax) {
        count.store(kMax, std::memory_order_relaxed);
        return static_cast<uint32_t>(kMax);
    }
    return static_cast<uint32_t>(raw + 1);
}

// Direct-call layouts encode callee port slots during bytecode linking. Most calls move scalar
// values between positive dynamic slots, so copying through slotBase() avoids the generic
// Frame::get/set routing while preserving static-slot fallback for closures and constants.
inline slot_t readCallSlot(Frame *frame, data_idx_t index) {
    return LIKELY(index > 0) ? frame->slotBase()[static_cast<size_t>(index)]
                             : frame->get<slot_t>(index);
}

inline void writeCallSlot(Frame *frame, data_idx_t index, slot_t value) {
    if (LIKELY(index > 0)) {
        frame->slotBase()[static_cast<size_t>(index)] = value;
        return;
    }
    frame->set(index, value);
}

/// Whether the caller's plan writes the callee's formals itself, at the rows of the call position
/// (`prepareCallFrameAtPosition`): a counted argument by the Copy or Move its shares ask for, a
/// plain one by a Word. The caller then fills none of them ahead of the rows -- a formal filled
/// once by the caller's word and again by the row would meet its own word, and the value it held
/// would be handed back while the row takes it. A plan without rows (refused, or the old driver)
/// keeps the caller's pre-fill.
static bool callFormalsByRows(Frame *callerFrame) {
    if (callerFrame == nullptr || callerFrame->graph() == nullptr) {
        return false;
    }
    return camel::execute::planOf(*callerFrame).slotRowRefusal.empty();
}

} // namespace

FastVMSchedPass::~FastVMSchedPass() { releasePcOriginsImage(); }

size_t FastVMSchedPass::bytecodeCount() const {
    return hostImage_ != nullptr ? hostImage_->codeCount() : bytecodes_.size();
}

void FastVMSchedPass::writeDeliveringLoopRecipe(
    ctx::Frame &frame, const camel::runtime::ExecLoop &construct) {
    const camel::runtime::ExecPlan &plan  = camel::execute::planOf(frame);
    camel::runtime::GCGraph *runtimeGraph = frame.runtimeGraph();
    const camel::runtime::FastVmVersionState &regionState =
        camel::runtime::fastVmStateOf(*runtimeGraph);
    const camel::runtime::Program *regionClosure =
        regionState.hasEntries() ? regionState.active().program : nullptr;
    if (regionClosure == nullptr) {
        regionClosure = programs_.main();
    }
    GUARD(regionClosure != nullptr, "A region recipe needs the closure that runs its graph.");
    camel::execute::writeRegionRecipe(
        frame,
        plan,
        construct,
        regionClosure,
        runtimeGraph,
        fastVmChainHook().fork != nullptr);
}

namespace {

/// The interpreter of this thread's run: a higher-order operator of one of this pass's runs finds
/// its way back to the run it belongs to from here.
thread_local FastVMSchedPass *tlsCurrentPass = nullptr;

} // namespace

FastVMSchedPass *fastVmRunningPass() noexcept { return tlsCurrentPass; }

void fastVmSetRunningPass(FastVMSchedPass *pass) noexcept { tlsCurrentPass = pass; }

// The graphs the context freed since this pass kept an answer about them: what is keyed by the
// address of a graph goes, as the space may hand the address to the next graph it builds. The watch
// is made by the first use of a cache that names graphs by address; it is one for all of them.
void FastVMSchedPass::dropFreedGraphs() {
    if (freedGraphs_ == nullptr) {
        freedGraphs_ = context_->watchFreedGraphs();
    }
    if (freedGraphs_->pending()) [[unlikely]] {
        for (const camel::runtime::GCGraph *freed : freedGraphs_->take()) {
            for (auto &site : indirectSites_) {
                if (site.key == freed || site.target == freed) {
                    site = IndirectSite{};
                }
            }
        }
        freedGraphs_->settled();
    }
}

void FastVMSchedPass::populateDirectCallFrame(
    Frame *callerFrame, Frame *calleeFrame, data_arr_t srcArgs, data_arr_t dstSlots,
    data_arr_t argTypes) {
    GUARD(callerFrame != nullptr && calleeFrame != nullptr, "FastVM call frame is null.");
    if (callFormalsByRows(callerFrame)) {
        return;
    }
    GUARD(
        srcArgs.size() == dstSlots.size(),
        "FastVM encoded direct-call layout is arity-mismatched.");
    GUARD(
        argTypes.size() == dstSlots.size(),
        "FastVM encoded direct-call layout has no declared type for every destination slot.");
    // The slot's declaration decides how the argument is written (rtdata/base.h,
    // narrowSlotByType): the word the caller holds is not the slot's value until it is the
    // encoding the declaration names.
    if (srcArgs.size() == 1) {
        writeCallSlot(
            calleeFrame,
            dstSlots[0],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[0]),
                readCallSlot(callerFrame, srcArgs[0])));
        return;
    }
    for (size_t argIndex = 0; argIndex < srcArgs.size(); ++argIndex) {
        writeCallSlot(
            calleeFrame,
            dstSlots[argIndex],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[argIndex]),
                readCallSlot(callerFrame, srcArgs[argIndex])));
    }
}

void FastVMSchedPass::captureCallArgValues(
    Frame *callerFrame, data_arr_t srcArgs, std::vector<slot_t> &out) {
    GUARD(callerFrame != nullptr, "FastVM direct call source frame is null.");
    out.resize(srcArgs.size());
    if (srcArgs.size() == 1) {
        out[0] = readCallSlot(callerFrame, srcArgs[0]);
        return;
    }
    for (size_t argIndex = 0; argIndex < srcArgs.size(); ++argIndex) {
        out[argIndex] = readCallSlot(callerFrame, srcArgs[argIndex]);
    }
}

void FastVMSchedPass::populateDirectCallFrameFromValues(
    Frame *calleeFrame, data_arr_t dstSlots, data_arr_t argTypes,
    std::span<const slot_t> argValues) {
    GUARD(calleeFrame != nullptr, "FastVM direct call target frame is null.");
    GUARD(
        argValues.size() == dstSlots.size(),
        "FastVM encoded direct-call layout is arity-mismatched.");
    GUARD(
        argTypes.size() == dstSlots.size(),
        "FastVM encoded direct-call layout has no declared type for every destination slot.");
    if (argValues.size() == 1) {
        writeCallSlot(
            calleeFrame,
            dstSlots[0],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[0]),
                argValues[0]));
        return;
    }
    for (size_t argIndex = 0; argIndex < argValues.size(); ++argIndex) {
        writeCallSlot(
            calleeFrame,
            dstSlots[argIndex],
            camel::runtime::formalSlotValue(
                static_cast<camel::core::type::TypeCode>(argTypes[argIndex]),
                argValues[argIndex]));
    }
}

void FastVMSchedPass::populateFunctionClosureFrame(Frame *calleeFrame, Function *func) {
    GUARD(calleeFrame != nullptr, "FastVM closure target frame is null.");
    GUARD(func != nullptr, "FastVM closure Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM closure target graph is null.");

    const auto closureNodes = targetGraph->closureNodes();
    if (closureNodes.empty()) {
        return;
    }

    Tuple *closure = func->tuple();
    GUARD(closure != nullptr, "FastVM closure tuple is null.");
    GUARD(
        closure->size() == closureNodes.size(),
        std::format(
            "FastVM closure-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            closureNodes.size(),
            closure->size()));
    for (size_t i = 0; i < closureNodes.size(); ++i) {
        const auto *port = targetGraph->node(closureNodes[i]);
        GUARD(port != nullptr, "FastVM closure port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(port->dataType()->code(), closure->get<slot_t>(i)));
    }
}

// The checks every indirect call makes of its arguments against the callee's ports. They are one
// function so that the call that asks each time and the site that remembers the answer
// (`indirectSiteFor`) fail in the same words.
static void checkIndirectCall(
    Frame *callerFrame, camel::runtime::GCGraph *targetGraph, data_arr_t nargs, data_arr_t wargs,
    camel::runtime::gc_data_idx_t callResult) {
    GUARD(!wargs.empty(), "FastVM indirect CALL requires with-arg[0] as Function.");

    const auto *callerGraph = callerFrame->graph();
    GUARD(callerGraph != nullptr, "FastVM indirect call source frame has no runtime graph.");

    // The caller's position of the call: the node whose result slot the instruction writes. The
    // plan's row table is the translation the node-form back ends share, but the framed JIT exit
    // runs instructions that table does not carry, so the graph is asked directly -- and only when
    // a check fails, so the call path pays nothing for a message it usually does not write.
    const auto callPosition = [&] {
        for (camel::runtime::gc_cnt_t at = 0; at < callerGraph->nodeCount(); ++at) {
            const auto *one = callerGraph->node(at);
            if (one != nullptr && one->kind == camel::runtime::GCNodeKind::Call &&
                one->dataIndex == callResult) {
                return std::format("node {}", at);
            }
        }
        return std::format("node ? (result slot {})", callResult);
    };

    // A call site whose arguments and target ports disagree is a defect of the *rewrite* that wrote
    // the call: the program is wrong, the machine is not. It is reported the way the node VM
    // reports it (`fillFrameForIndirectCall`, src/stdlib/std/exec/graph_runtime_support.cpp) -- the
    // pass fails with the caller's position and the counts -- and never as an abort: an abort
    // answers the disagreement with this machine's own verdict, in place of the caller's.
    const auto normPorts = targetGraph->normPorts();
    if (nargs.size() != normPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call norm-arity mismatch: caller graph '{}' {} has {} args, "
                "target graph '{}' has {} norm ports.",
                callerGraph->name(),
                callPosition(),
                nargs.size(),
                targetGraph->name(),
                normPorts.size()));
    }
    const auto withPorts = targetGraph->withPorts();
    if (wargs.size() - 1 != withPorts.size()) {
        throw std::runtime_error(
            std::format(
                "Runtime indirect call with-arity mismatch: caller graph '{}' {} has {} "
                "explicit with args, target graph '{}' has {} with ports.",
                callerGraph->name(),
                callPosition(),
                wargs.size() - 1,
                targetGraph->name(),
                withPorts.size()));
    }
}

void FastVMSchedPass::populateIndirectCallFrame(
    Frame *callerFrame, Frame *calleeFrame, Function *func, data_arr_t nargs, data_arr_t wargs,
    camel::runtime::gc_data_idx_t callResult) {
    GUARD(callerFrame != nullptr, "FastVM indirect call source frame is null.");
    GUARD(calleeFrame != nullptr, "FastVM indirect call target frame is null.");
    GUARD(func != nullptr, "FastVM indirect call callee Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM indirect call target graph is null.");
    checkIndirectCall(callerFrame, targetGraph, nargs, wargs, callResult);
    if (callFormalsByRows(callerFrame)) {
        // The caller's plan writes every argument at the call position's rows. The captures are
        // the ones those rows leave to the function value.
        populateFunctionClosureFrame(calleeFrame, func);
        return;
    }
    const auto normPorts = targetGraph->normPorts();
    for (size_t i = 0; i < normPorts.size(); ++i) {
        const auto *port = targetGraph->node(normPorts[i]);
        GUARD(port != nullptr, "FastVM indirect call norm port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(
                port->dataType()->code(),
                callerFrame->get<slot_t>(nargs[i])));
    }
    const auto withPorts = targetGraph->withPorts();
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = targetGraph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM indirect call with port is null.");
        calleeFrame->set(
            port->dataIndex,
            camel::runtime::formalSlotValue(
                port->dataType()->code(),
                callerFrame->get<slot_t>(wargs[i + 1])));
    }

    populateFunctionClosureFrame(calleeFrame, func);
}

FastVMSchedPass::IndirectSite &FastVMSchedPass::indirectSiteFor(
    size_t pc, Function *function, const camel::runtime::Program *closure, Frame *callerFrame,
    data_arr_t nargs, data_arr_t wargs, camel::runtime::gc_data_idx_t callResult) {
    if (freedGraphs_ != nullptr && freedGraphs_->pending()) [[unlikely]] {
        dropFreedGraphs();
    }
    if (pc >= indirectSites_.size()) [[unlikely]] {
        indirectSites_.resize(std::max(bytecodeCount(), pc + 1));
    }
    IndirectSite &site = indirectSites_[pc];
    auto *targetGraph  = function->graph();
    const camel::runtime::Program *program = closure;
    // A record is usable only while the entry it was made from still publishes this pc for this
    // program's table. A version entry is retired and its range given back when another program
    // compiles the same graph; the range may then hold another graph's code. Checking the entry
    // before the record is used keeps the record a memo of the checks and not a claim that the
    // range stays this entry's.
    const auto siteIsCurrent = [&]() {
        const auto *entry = site.entry;
        return entry != nullptr && program != nullptr && entry->program == program &&
               entry->tables == program->envTables() &&
               entry->ready.load(std::memory_order_acquire) && entry->entryPc != 0 &&
               static_cast<size_t>(entry->entryPc - 1) == site.entryPc;
    };
    if (LIKELY(site.key == targetGraph && site.program == program && siteIsCurrent())) {
        return site;
    }
    GUARD(targetGraph != nullptr, "FastVM indirect call target graph is null.");
    GUARD(closure != nullptr, "FastVM indirect call has no closure.");
    dropFreedGraphs();
    checkIndirectCall(callerFrame, targetGraph, nargs, wargs, callResult);
    auto *runtimeTarget = closure->root();
    GUARD(
        runtimeTarget != nullptr,
        "FastVM indirect CALL requires a materialized runtime graph target.");
    IndirectSite made;
    made.key            = targetGraph;
    made.program        = program;
    made.target         = runtimeTarget;
    made.entryPc        = graphEntryPc(runtimeTarget, program);
    // The entry that graphEntryPc selected for the target and this program's table. A hosted
    // image publishes the same range into the version entry, so the record has one validity
    // answer for both paths; a path that cannot name the entry leaves it null and never reuses
    // the record.
    auto &targetState = camel::runtime::fastVmStateOf(*runtimeTarget);
    if (auto *entry = targetState.findEntry(program, program->envTables());
        entry != nullptr && entry->ready.load(std::memory_order_acquire) &&
        entry->entryPc == made.entryPc + 1) {
        made.entry = entry;
    }
    const auto addPorts = [&](auto ports, data_arr_t from, size_t firstFrom) {
        for (size_t i = 0; i < ports.size(); ++i) {
            const auto *port = targetGraph->node(ports[i]);
            GUARD(port != nullptr, "FastVM indirect call port is null.");
            made.ports.push_back({port->dataIndex, from[firstFrom + i], port->dataType()->code()});
        }
    };
    addPorts(targetGraph->normPorts(), nargs, 0);
    addPorts(targetGraph->withPorts(), wargs, 1);
    for (const auto node : targetGraph->closureNodes()) {
        const auto *port = targetGraph->node(node);
        GUARD(port != nullptr, "FastVM closure port is null.");
        made.closure.emplace_back(port->dataIndex, port->dataType()->code());
    }
    site = std::move(made);
    return site;
}

void FastVMSchedPass::fillIndirectFrame(
    const IndirectSite &site, Frame *callerFrame, Frame *calleeFrame, Function *function) {
    if (!callFormalsByRows(callerFrame)) {
        for (const auto &port : site.ports) {
            calleeFrame->set(
                port.dst,
                camel::runtime::formalSlotValue(port.code, callerFrame->get<slot_t>(port.src)));
        }
    }
    if (site.closure.empty()) {
        return;
    }
    Tuple *closure = function->tuple();
    GUARD(closure != nullptr, "FastVM closure tuple is null.");
    GUARD(
        closure->size() == site.closure.size(),
        std::format(
            "FastVM closure-arity mismatch for graph '{}': expected {}, got {}.",
            site.target->name(),
            site.closure.size(),
            closure->size()));
    for (size_t i = 0; i < site.closure.size(); ++i) {
        calleeFrame->set(
            site.closure[i].first,
            camel::runtime::formalSlotValue(site.closure[i].second, closure->get<slot_t>(i)));
    }
}

FastVMSchedPass::IndirectCallValues FastVMSchedPass::captureIndirectCallValues(
    const IndirectSite &site, Frame *callerFrame, Function *function) {
    GUARD(callerFrame != nullptr, "FastVM indirect tail source frame is null.");
    GUARD(function != nullptr, "FastVM indirect tail function is null.");
    IndirectCallValues values;
    values.ports.resize(site.ports.size());
    for (size_t i = 0; i < site.ports.size(); ++i) {
        values.ports[i] = callerFrame->get<slot_t>(site.ports[i].src);
    }
    values.closure.resize(site.closure.size());
    if (!site.closure.empty()) {
        Tuple *closure = function->tuple();
        GUARD(closure != nullptr, "FastVM closure tuple is null.");
        GUARD(
            closure->size() == site.closure.size(),
            std::format(
                "FastVM closure-arity mismatch for graph '{}': expected {}, got {}.",
                site.target->name(),
                site.closure.size(),
                closure->size()));
        for (size_t i = 0; i < site.closure.size(); ++i) {
            values.closure[i] = closure->get<slot_t>(i);
        }
    }
    return values;
}

void FastVMSchedPass::fillIndirectCallFrameFromValues(
    const IndirectSite &site, Frame *calleeFrame, Function *function,
    const IndirectCallValues &values) {
    GUARD(calleeFrame != nullptr, "FastVM indirect tail target frame is null.");
    GUARD(function != nullptr, "FastVM indirect tail function is null.");
    GUARD(
        values.ports.size() == site.ports.size(),
        "FastVM indirect tail argument count does not match the call site.");
    GUARD(
        values.closure.size() == site.closure.size(),
        "FastVM indirect tail closure count does not match the call site.");
    for (size_t i = 0; i < site.ports.size(); ++i) {
        calleeFrame->set(
            site.ports[i].dst,
            camel::runtime::formalSlotValue(site.ports[i].code, values.ports[i]));
    }
    for (size_t i = 0; i < site.closure.size(); ++i) {
        calleeFrame->set(
            site.closure[i].first,
            camel::runtime::formalSlotValue(site.closure[i].second, values.closure[i]));
    }
}

void FastVMSchedPass::populateMarkedCallFrame(
    Frame *calleeFrame, Function *func, std::span<const slot_t> normArgs,
    std::span<const slot_t> withArgs) {
    GUARD(calleeFrame != nullptr, "FastVM marked call target frame is null.");
    GUARD(func != nullptr, "FastVM marked call Function is null.");
    auto *targetGraph = func->graph();
    GUARD(targetGraph != nullptr, "FastVM marked call target graph is null.");

    const auto normPorts = targetGraph->normPorts();
    const auto withPorts = targetGraph->withPorts();
    GUARD(
        normArgs.size() == normPorts.size(),
        std::format(
            "FastVM marked call norm-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            normPorts.size(),
            normArgs.size()));
    GUARD(
        withArgs.size() == withPorts.size(),
        std::format(
            "FastVM marked call with-arity mismatch for graph '{}': expected {}, got {}.",
            targetGraph->name(),
            withPorts.size(),
            withArgs.size()));

    for (size_t i = 0; i < normPorts.size(); ++i) {
        const auto *port = targetGraph->node(normPorts[i]);
        GUARD(port != nullptr, "FastVM marked call norm port is null.");
        calleeFrame->set(port->dataIndex, normArgs[i]);
    }
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = targetGraph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM marked call with port is null.");
        calleeFrame->set(port->dataIndex, withArgs[i]);
    }

    populateFunctionClosureFrame(calleeFrame, func);
    // The operator's arguments are borrowed (`values-and-memory` 6): the callee takes the
    // references it owns for its formals and runs their entry rows here, where every other entry
    // into a graph does, so the bytecode that starts at the first node reads a formal the plan
    // counts.
    camel::runtime::applyBorrowedIncomingFormals(camel::execute::planOf(*targetGraph), calleeFrame);
}

namespace {

// Graphs created while the program runs are compiled into the same bytecode vector, which the
// interpreter and the JIT address by pointer while frames are active: it must never move. Its
// capacity is reserved up front (untouched pages cost no memory).
constexpr size_t kLateBytecodeReserve = size_t{1} << 22; // 4M bytecodes, 32 MiB

} // namespace

void FastVMSchedPass::dropJitEntry(camel::runtime::FastVmCodeEntry &entry) {
#if ENABLE_FASTVM_JIT
    const uintptr_t oldEntry =
        std::atomic_ref<uintptr_t>(entry.jitEntry).load(std::memory_order_acquire);
    if (oldEntry != 0 && jitCache_) {
        std::lock_guard lock(jitCache_->mutex);
        jitCache_->byFn.erase(reinterpret_cast<JitEntryFn>(oldEntry));
    }
#endif
    // The entry is cleared first and the flags after it. A drop is made by the pass that owns the
    // bytecode image, as it replaces the image or the version dies; the words are written as
    // atomics so a reader of the two on another thread of the process never sees half of one.
    std::atomic_ref<uintptr_t>(entry.jitEntry).store(0, std::memory_order_release);
    std::atomic_ref<uintptr_t>(entry.flags).store(0, std::memory_order_release);
}

void FastVMSchedPass::openPcOriginsImage() {
    if (&bytecodes_ != &ownBytecodes_) {
        return; // a host's image publishes its own rows
    }
    releasePcOriginsImage();
    camel::source::source_context_ptr_t source =
        context_ ? context_->sourceContext() : camel::source::source_context_ptr_t{};
    if (!source) {
        return;
    }
    pcOriginsSource_ = source;
    pcOriginsImage_  = source->debugMap().openCodeImage();
}

void FastVMSchedPass::releasePcOriginsImage() {
    if (pcOriginsImage_ == camel::source::kInvalidCodeImageId) {
        return;
    }
    if (auto source = pcOriginsSource_.lock()) {
        source->debugMap().releaseCodeImage(pcOriginsImage_);
    }
    pcOriginsImage_ = camel::source::kInvalidCodeImageId;
    pcOriginsSource_.reset();
}

void FastVMSchedPass::precompile(
    const camel::runtime::Program &program, camel::runtime::GCGraph *runtimeRoot) {
    GUARD(runtimeRoot != nullptr, "Runtime root graph is null.");
    const camel::profile::PhaseScope timed("fvm:bytecode");
    // The pass's bytecode vector is replaced by this run's compile below, so the rows of the image
    // it was are dropped now and a fresh image is opened for the rows this compile publishes. The
    // release comes first: a fresh image could lay its first range where the old one had a range,
    // and the old image's rows must not answer for it while they are still held. Entries an
    // earlier image left in version state carry their own image's id, so the leases they release
    // here reach no row of the new image.
    openPcOriginsImage();
    auto linked = compileAndLink(
        context_,
        program,
        runtimeRoot,
        compileStrategyNamed(config_.passName),
        pcOriginsImage_);
    codeSpace_  = std::make_shared<CodeSpace>();
    // Every indirect record names a pc of the image just replaced and an entry that publication
    // has replaced or retired; none of them is an answer about the new image.
    indirectSites_.clear();
    bytecodes_  = std::move(linked.codes);
    bytecodes_.reserve(bytecodes_.size() + std::max(kLateBytecodeReserve, bytecodes_.size() * 4));
    offsetMap_                = std::move(linked.offsetMap);
    loopPcs_                  = std::move(linked.loopPcs);
    ownPcRowSites_            = std::move(linked.pcRowSites);
    ownRowSites_              = std::move(linked.rowSites);
    const std::uint64_t epoch = camel::runtime::environmentTableEpoch();
    for (const auto &[offset, length, runtimeGraph] : linked.graphs) {
        if (!runtimeGraph) {
            continue;
        }
        // The bytecode was compiled from the plans of the current generation. An entry from an
        // earlier generation was compiled against an earlier environment table, and a by-name call
        // in it may name a different callee now: that entry's JIT code is dropped and its flags
        // cleared. This compile replaces the pass's whole bytecode image; an entry made for
        // another program or table had its pcs in the image that was just replaced and is gone
        // with it, while this program's entry keeps its code.
        camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*runtimeGraph);
        state.retireEntriesExcept(
            &program,
            program.envTables(),
            [this](camel::runtime::FastVmCodeEntry &entry) { dropJitEntry(entry); });
        camel::runtime::fastVmPublishBytecodeRange(
            state,
            program,
            program.envTables(),
            epoch,
            offset,
            length,
            false,
            [this](camel::runtime::FastVmCodeEntry &entry) { dropJitEntry(entry); });
        leaseCode(runtimeGraph, offset, length);
    }
}

void FastVMSchedPass::leaseCode(camel::runtime::GCGraph *graph, size_t start, size_t length) {
    if (&bytecodes_ != &ownBytecodes_) {
        return; // a host's image
    }
    camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*graph);
    if (!state.hasEntries()) {
        return;
    }
    camel::runtime::FastVmCodeEntry &entry = state.active();
    auto lease                             = std::make_shared<CodeLease>(codeSpace_, start, length);
    // The range's rows go with the range: while the version holds the range its pcs are answered
    // from this image's rows, and when the version is freed the rows are dropped so a reuse of
    // the range by another version of the graph does not read them. The image is kept by id and
    // the debug map by weak view: the hook runs after its image may have been released (the pass
    // replaced its bytecode), and an id that is gone releases nothing.
    if (pcOriginsImage_ != camel::source::kInvalidCodeImageId) {
        const camel::source::code_image_id_t image               = pcOriginsImage_;
        const camel::runtime::GraphId graphId                    = graph->id();
        const std::weak_ptr<camel::source::SourceContext> source = pcOriginsSource_;
        lease->onRelease.push_back([source, image, graphId, start] {
            if (auto liveSource = source.lock()) {
                liveSource->debugMap().releasePcOrigins(image, graphId, start);
            }
        });
    }
    entry.codeLease = std::move(lease);
#if ENABLE_FASTVM_JIT
    // An entry that already has its JIT code (a second lease of the same graph and program) keeps
    // the entry cleared with the new lease.
    attachJitEntry(graph, fastVmJitEntryOf(graph));
#endif
}

void FastVMSchedPass::compileLate(
    camel::runtime::GCGraph *graph, const camel::runtime::Program *program) {
    const camel::profile::PhaseScope timed("fvm:bytecode");
    GUARD(program != nullptr, "FastVM late compile needs the closure of the graph.");
    const camel::runtime::Program &resolved = *program;
    const std::uint64_t epoch = camel::runtime::environmentTableEpoch();
    // An entry is reusable only when it was made for this program's table. Another program's
    // entry for the same graph version is not this program's code, and neither is its callee's.
    auto knownForProgram = [&](camel::runtime::GCGraph *candidate) -> std::optional<size_t> {
        if (candidate == nullptr) {
            return std::nullopt;
        }
        auto *entry =
            camel::runtime::fastVmStateOf(*candidate).findEntry(&resolved, resolved.envTables());
        if (entry == nullptr || entry->entryPc == 0) {
            return std::nullopt;
        }
        return static_cast<size_t>(entry->entryPc - 1);
    };
    // What is compiled is read from the graphs themselves, not from a table keyed by address: a
    // graph created at run time can be collected and its address reused by a new one.
    // Bytecode a freed graph version left is used first. The size is not known before the graph
    // is compiled, so with a free range to try, it is compiled once to be measured (nothing
    // registered), then again where it goes.
    const bool own = &bytecodes_ == &ownBytecodes_;
    size_t at      = bytecodes_.size();
    bool inGap     = false;
    if (own && codeSpace_->hasFree()) {
        const auto probe = compileAndLinkFrom(
            context_,
            resolved,
            graph,
            compileStrategyNamed(config_.passName),
            knownForProgram,
            at,
            /*image=*/camel::source::kInvalidCodeImageId);
        if (const auto start = codeSpace_->allocate(probe.codes.size())) {
            at    = *start;
            inGap = true;
        }
    }
    auto linked = compileAndLinkFrom(
        context_,
        resolved,
        graph,
        compileStrategyNamed(config_.passName),
        knownForProgram,
        at,
        pcOriginsImage_);
    if (inGap) {
        std::copy(linked.codes.begin(), linked.codes.end(), bytecodes_.begin() + at);
    } else if (bytecodes_.size() + linked.codes.size() > bytecodes_.capacity()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "FastVM: no room left to compile graph '{}' created at run time ({} bytecodes in "
                "use)",
                graph->name(),
                bytecodes_.size()));
    }
    if (!inGap) {
        bytecodes_.insert(bytecodes_.end(), linked.codes.begin(), linked.codes.end());
    }
    if (own) {
        // The row sites of the range this compile lays out. A range reused from a freed graph
        // carries that graph's sites until they are cleared: the pc table is rewritten for every
        // pc of the range, not only for the pcs that have rows now.
        const size_t rangeEnd =
            at + (linked.pcRowSites.size() > at ? linked.pcRowSites.size() - at : 0);
        if (ownPcRowSites_.size() < rangeEnd) {
            ownPcRowSites_.resize(rangeEnd);
        }
        for (size_t pc = at; pc < rangeEnd; ++pc) {
            ownPcRowSites_[pc] = PcRowSites{};
        }
        const uint32_t siteBase = static_cast<uint32_t>(ownRowSites_.size());
        ownRowSites_.insert(ownRowSites_.end(), linked.rowSites.begin(), linked.rowSites.end());
        for (size_t pc = at; pc < linked.pcRowSites.size(); ++pc) {
            PcRowSites entry = linked.pcRowSites[pc];
            if (entry.count == 0) {
                continue;
            }
            entry.begin += siteBase;
            ownPcRowSites_[pc] = entry;
        }
    }
    for (const auto &[offset, length, runtimeGraph] : linked.graphs) {
        if (runtimeGraph == nullptr) {
            continue;
        }
        camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*runtimeGraph);
        camel::runtime::fastVmPublishBytecodeRange(
            state,
            resolved,
            resolved.envTables(),
            epoch,
            offset,
            length,
            false,
            [this](camel::runtime::FastVmCodeEntry &entry) { dropJitEntry(entry); });
        leaseCode(runtimeGraph, offset, length);
        // A graph first compiled here was not in the image when `precompile` filled the loop table.
        // Its places are this compile's, and the run reads them the same way: a loop whose inputs
        // have no value leaves through the place after its End. A version at an address an earlier
        // graph with loops held starts from what this compile found, which may hold no loop at all.
        if (auto it = linked.loopPcs.find(runtimeGraph); it != linked.loopPcs.end()) {
            loopPcs_[runtimeGraph] = std::move(it->second);
        } else {
            loopPcs_.erase(runtimeGraph);
        }
#if ENABLE_FASTVM_JIT
        setJitCompileFailedOf(runtimeGraph, false, true);
        {
            // A version leased here has no entry and no refusal: both belong to the code an earlier
            // version of it was given, and the entry pc on the version is what makes the next call
            // compile it.
            std::lock_guard lock(jitCacheMutex_);
            jitRefusals_.erase(runtimeGraph);
        }
#endif
        statsNoteGraph(runtimeGraph, offset);
    }
}

void FastVMSchedPass::push(size_t pc, Frame *frame) {
    if (chainOpenCalls() >= maxRecursionDepth_ + camel::execute::kEntryCalls) {
        stopAtLimit(camel::execute::recursionLimitFault(frame->graphName(), maxRecursionDepth_));
    }
    if (stackDepth_ >= pcStack_.size()) [[unlikely]] {
        // A chain run by a worker that helped at a join starts below the frames of the chain that
        // was already running; `chainBaseDepth_` is that floor, and the limit is on the calls
        // above it (chainOpenCalls). The arrays therefore hold the floor plus the whole limit,
        // not the limit alone.
        const size_t needed = std::max(
            stackDepth_ + 1,
            chainBaseDepth_ + maxRecursionDepth_ + camel::execute::kEntryCalls);
        const size_t grown = std::max(pcStack_.size() * 2, needed);
        pcStack_.resize(grown);
        frameStack_.resize(grown);
    }
    pcStack_[stackDepth_]    = pc;
    frameStack_[stackDepth_] = frame;
    ++stackDepth_;
}

std::pair<size_t, Frame *> FastVMSchedPass::pop() {
    GUARD(stackDepth_ > 0, "FastVM call stack underflow.");
    --stackDepth_;
    size_t pc    = pcStack_[stackDepth_];
    Frame *frame = frameStack_[stackDepth_];
    return {pc, frame};
}

void FastVMSchedPass::requireNestedCallRoom(const Frame *caller) {
    // The entry graph's call of main is open too and is not counted (kEntryCalls).
    const size_t openCalls = chainOpenCalls();
    if (openCalls >= maxRecursionDepth_ + camel::execute::kEntryCalls) {
        stopAtLimit(camel::execute::recursionLimitFault(caller->graphName(), maxRecursionDepth_));
    }
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        stopAtLimit(camel::execute::nativeStackExhaustedFault(caller->graphName(), openCalls));
    }
}

void FastVMSchedPass::stopAtLimit(camel::core::error::RuntimeFault fault) {
    limitFault_.emplace(std::move(fault));
    limitStop_ = true;
    throw camel::execute::LimitStop{};
}

__attribute__((noinline)) void FastVMSchedPass::reportLimitFault(Frame *siteFrame, size_t pc) {
    if (!limitFault_) {
        return;
    }
    limitDiagnostic_.emplace(
        camel::core::error::reportRuntimeFault(
            *context_,
            *limitFault_,
            camel::core::error::makePcExecutionSite(context_->sourceContext(), siteFrame, pc)));
    limitFault_.reset();
}

[[noreturn]] __attribute__((noinline)) void FastVMSchedPass::throwLimitReport() {
    camel::core::error::Diagnostic report = std::move(*limitDiagnostic_);
    limitDiagnostic_.reset();
    limitStop_ = false;
    throw std::move(report);
}

[[noreturn]] __attribute__((noinline)) void FastVMSchedPass::leaveLimitStop(bool rootActivation) {
    if (rootActivation) {
        throwLimitReport();
    }
    throw camel::execute::LimitStop{};
}

slot_t FastVMSchedPass::callElement(const HigherOrderCallSite &site, Frame *frame) {
    ++nestedCalls_;
#if ENABLE_FASTVM_JIT
    slot_t result = invokeCallOrJit(site.entryPc, site.runtimeGraph, frame, currentJitCtx_);
#else
    slot_t result = call(site.entryPc, frame);
#endif
    --nestedCalls_;
    // The result is handed straight to its store: `map` copies the element bytes into the output
    // array, `filter` reads a boolean, `foreach` drops it. A view is therefore harmless here; the
    // stores where a value outlives the element materialise it.
    return result;
}

void FastVMSchedPass::inspectInstruction(size_t pc, Frame *frame) {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    if (auto sourceContext = context_->sourceContext()) {
        if (frame != nullptr && frame->runtimeGraph() != nullptr) {
            origin = sourceContext->debugMap().pcOrigin(frame->runtimeGraph()->id(), pc);
        }
        sourceContext->setCurrentRuntimeOrigin(origin);
    }
    auto *observer = camel::execute::executionObserver();
    if (observer == nullptr) {
        return;
    }
    const Bytecode &bc = bytecodes_[pc];
    camel::execute::InstructionSite site;
    site.pc     = pc;
    site.frame  = frame;
    site.origin = origin;
    switch (bc.opcode) {
    case OpCode::FUNC:
        // A direct call and a call of a function value both put a callee frame above this one: the
        // observer is told the same thing whichever way the call is spelled.
        site.effect     = camel::execute::InstructionEffect::Call;
        site.resultSlot = bc.result;
        break;
    case OpCode::CALL:
        // A call through a function value that the plan put in tail position replaces the
        // activation instead of putting a callee above it.
        site.effect     = (bc.flags & BytecodeHeader::kTailCall) != 0
                              ? camel::execute::InstructionEffect::TailCall
                              : camel::execute::InstructionEffect::Call;
        site.resultSlot = bc.result;
        break;
    case OpCode::RETN:
        site.effect = camel::execute::InstructionEffect::Return;
        break;
    case OpCode::TAIL:
        site.effect = camel::execute::InstructionEffect::TailCall;
        break;
    case OpCode::PICK:
        // The head of a branch: it picks the arm and writes no value of the branch, which is
        // written once, at its merge (the JOIN instruction, ExecStep::BranchMerge). A debugger
        // that took the branch's value as made here would show the arm's result before it ran.
        site.resultSlot = bc.result;
        site.branchHead = true;
        break;
    case OpCode::JUMP:
    case OpCode::LTST:
    case OpCode::LEND:
        site.effect = camel::execute::InstructionEffect::Jump; // its result field is no slot
        break;
    default:
        site.resultSlot = bc.result;
        break;
    }
    observer->beforeInstruction(site);
}

void FastVMSchedPass::observeFault(const camel::core::error::RuntimeFault &fault) {
    if (auto *observer = camel::execute::executionObserver()) [[unlikely]] {
        observer->faultRaised(fault, faultIsCaughtByBoundary(fault));
    }
}

void FastVMSchedPass::reportConfig(std::ostream &os) const {
    // The settings the run got, not the ones the declaration offers. The one place the two can
    // differ is the mode: `ENABLE_FASTVM_JIT` is x86-64 only, so a build without a code generator
    // compiles nothing whichever mode its declaration asked for, and the MIR the JIT would keep
    // is kept by nobody. Everything else is what the constructor mapped in.
#if ENABLE_FASTVM_JIT
    const char *mode =
        jitConfig_.policy == jit::JitPolicy::Always
            ? "Always"
            : (jitConfig_.policy == jit::JitPolicy::OnDemand ? "OnDemand" : "Disabled");
    const size_t threshold = jitConfig_.hotThreshold;
    const bool traceMir    = enableJitTraceMir_;
#else
    const char *mode       = "Disabled";
    const size_t threshold = config_.jitHotThreshold;
    const bool traceMir    = false;
#endif
    os << "[fastvm] config jit=" << mode << " hot_threshold=" << threshold
       << " trace_mir=" << (traceMir ? "on" : "off")
       << " stats=" << (statsPath_.empty() ? std::string("(none)") : statsPath_) << '\n';
}

const Function *FastVMSchedPass::applyFrom(
    const camel::runtime::Program *program, const camel::runtime::GCGraph *entry,
    std::ostream &os) {
    if (entry == nullptr) {
        return apply(program, os);
    }
    // The graph this run starts from, handed to `apply` the way its own body reads it; `apply`
    // clears it, so a later run of this pass starts at the program's entry again.
    // Held for the length of the call and cleared on the way out, including through an exception:
    // the member is read by `apply`, and a throw out of it must not leave a later run starting from
    // a graph this call named.
    struct ClearOnExit {
        const camel::runtime::GCGraph **field;
        ~ClearOnExit() { *field = nullptr; }
    } clearOnExit{&entryGraph_};
    entryGraph_ = entry;
    return apply(program, os);
}

const Function *FastVMSchedPass::applyWithFunction(
    const camel::runtime::Program *program, const Function *function, std::ostream &os) {
    if (function == nullptr) {
        return apply(program, os);
    }
    // The entry value lives on the heap and every compile and safepoint before the root frame is
    // filled can move it. Keep its root, and read the value from that root at each use; the
    // caller's own root ends with this call.
    struct ClearOnExit {
        std::shared_ptr<camel::core::mm::RootHandle> *field;
        ~ClearOnExit() { *field = nullptr; }
    } clearOnExit{&entryFunctionRoot_};
    entryFunctionRoot_ = std::make_shared<camel::core::mm::RootHandle>(
        camel::core::mm::autoSpace(),
        const_cast<Function *>(function),
        nullptr,
        "camel.pass.entry");
    return apply(program, os);
}

const Function *FastVMSchedPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    (void)os;
    GUARD(
        entryGraph_ != nullptr || program->root() != nullptr,
        "FastVM requires a non-null runtime root graph.");

    if constexpr (camel::profile::kProfile) {
        streamRegionOpens_   = 0;
        streamProducerPulls_ = 0;
        nodeVmFallbacks_     = 0;
#if ENABLE_FASTVM_JIT
        jitStreamRefusals_ = 0;
#endif
    }

    // The run's clock: this pass's virtual mode is the run's until the run ends. A fallback to
    // the node VM below runs inside this scope, so it inherits the mode instead of inventing one.
    camel::execute::ClockRunScope clockScope(context_->arrivalTable(), virtualClock());
    // A JOIN's segments are run by the consumer that pulls the join, one segment at a time and
    // with a stop at the segment's end. This interpreter has no join activity yet, so a program
    // whose reachable graphs hold one is run on the node VM's interpreter instead: the pass names
    // the same program and the same values, and the constructs the bytecode interpreter does run
    // are untouched. The fallback is decided once here, before anything is compiled or run, so a
    // graph with a join never leaves a partly built image behind.
    {
        const camel::runtime::GCGraph *reachableRoot =
            entryGraph_ != nullptr ? entryGraph_ : program->root();
        bool hasJoin = false;
        bool hasKeyedEach = false;
        if (reachableRoot != nullptr) {
            for (camel::runtime::GCGraph *graph : camel::runtime::collectReachableGraphs(
                     *program,
                     const_cast<camel::runtime::GCGraph *>(reachableRoot))) {
                const auto &plan = camel::execute::planOf(*graph);
                if (!plan.joins.empty()) {
                    hasJoin = true;
                }
                for (const camel::runtime::ExecLoop &loop : plan.loops) {
                    if (loop.keyed) {
                        hasKeyedEach = true;
                    }
                }
                if (hasJoin && hasKeyedEach) {
                    break;
                }
            }
        }
        if (hasJoin || hasKeyedEach) {
            if constexpr (camel::profile::kProfile) {
                ++nodeVmFallbacks_;
            }
            const camel::runtime::GCGraph *entry = entryGraph_;
            entryGraph_                          = nullptr;
            NodeVMSchedPass fallback(context_);
            // The fallback's construction can collect; read the entry value from its root
            // after it, at the call into the node VM.
            const Function *entryFunction =
                entryFunctionRoot_ != nullptr ? entryFunctionRoot_->getAs<Function>() : nullptr;
            if (entryFunction != nullptr) {
                return fallback.applyWithFunction(program, entryFunction, os);
            }
            return entry != nullptr ? fallback.applyFrom(program, entry, os)
                                    : fallback.apply(program, os);
        }
    }

#if !ENABLE_FASTVM_JIT
    // `std::jit` in a build whose JIT has no code generator for this processor: the pass is
    // accepted and runs the bytecode interpreter. The pass says so itself, at the moment it runs,
    // and not from a table of names in the pipeline: the sentence is a warning the run reports,
    // and it names the pass, not a back end the pipeline picked.
    if (config_.jitMode != FastVMConfig::JitMode::Disabled && !saidNoCodeGenerator_) {
        saidNoCodeGenerator_ = true;
        if (context_) {
            auto warning  = camel::core::error::DiagnosticBuilder::of(
                                camel::core::error::RuntimeDiag::JitWithoutCodeGenerator)
                                .commit();
            warning.stage = "pass:std::jit";
            auto sink     = context_->runtimeDiagSink();
            if (sink) {
                try {
                    sink->add(std::move(warning));
                } catch (const camel::core::error::DiagnosticsLimitExceededBaseException &) {
                    // The run's sink already holds an error; its own report is the one that
                    // matters.
                }
                sink->dump(std::cerr, false);
            }
        }
    }
#endif

    if (config_.reportConfig) {
        reportConfig(std::cerr);
    }

    if (camel::profile::enabled()) {
#if ENABLE_FASTVM_JIT
        camel::profile::setBackend(
            jitConfig_.policy == jit::JitPolicy::Disabled ? "std::fvm" : "std::jit");
#else
        // A build without the JIT runs this pass as `std::fvm`, whichever name it was given.
        camel::profile::setBackend("std::fvm");
#endif
    }

    auto *runtimeRoot = entryGraph_ != nullptr ? const_cast<camel::runtime::GCGraph *>(entryGraph_)
                                               : program->root();
    entryGraph_       = nullptr;
    camel::execute::RunScope runScope(programs_, *context_, program);
    precompile(*program, runtimeRoot);

    // The entry is a function value whose graph captures values where it was written: the root
    // frame reads them from the graph's closure nodes, so they are filled from the value before
    // the first instruction. The value is read from its root here, after `precompile` (which can
    // collect and move it), and the fill rule is the one shared by all four back ends. A run
    // without a value (the program's own root) has none to fill.
    const auto bindEntryClosure = [this](camel::runtime::GCGraph *graph, Frame *frame) {
        const Function *entry =
            entryFunctionRoot_ != nullptr ? entryFunctionRoot_->getAs<Function>() : nullptr;
        camel::execute::bindEntryFunctionCaptures(entry, *graph, *frame);
    };

    stackDepth_  = 0;
    nestedCalls_ = 0;
    // Written however the run ends (no-op unless std::fvm is given stats="file").
    struct StatsAtExit {
        FastVMSchedPass *vm;
        ~StatsAtExit() {
            vm->statsWrite();
            if (camel::core::mm::statsReportEnabled()) {
                // These six readings are carried only by a profile build: a Release build keeps
                // neither the counters nor these names (camel/core/build_mode.h). `gc_stats`
                // alone still decides whether a profile run prints the allocator's report.
                if constexpr (camel::profile::kProfile) {
                    std::cerr << "fvm_code_bytecodes=" << vm->bytecodeCount() << '\n';
                    std::cerr << "fvm_stream_region_opens=" << vm->streamRegionOpens_ << '\n';
                    std::cerr << "fvm_stream_producer_pulls=" << vm->streamProducerPulls_ << '\n';
                    std::cerr << "fvm_nodevm_fallbacks=" << vm->nodeVmFallbacks_ << '\n';
#if ENABLE_FASTVM_JIT
                    // The entries name the graph versions that were compiled on the way; one whose
                    // version the collector freed must not be here (it would name a dead graph and
                    // the map would grow with every run-time specialization).
                    std::cerr << "fvm_jit_entries=" << vm->jitEntryCount() << '\n';
                    std::cerr << "fvm_jit_stream_refusals=" << vm->jitStreamRefusals_ << '\n';
#endif
                }
            }
        }
    } statsAtExit{this};

#if ENABLE_FASTVM_JIT
    // The code generator is made in every release that has one, also for the pass whose policy
    // compiles none of its own call sites: `jit:exec` is the operator that runs a function's
    // machine code (`src/stdlib/jit.cml`), so the graphs it names are compiled whatever the
    // scheduling pass was asked to do. Under `Disabled` nothing else is compiled -- the tier policy
    // still refuses every call site, and `compileTaggedGraphs` below is the one caller that asks
    // for a graph -- so `std::fvm` runs exactly the program it ran before, and only the functions a
    // `#jit` call names are machine code.
    if (!jitBackend_) {
        jitBackend_ = createBackend();
    }
    for (const auto &[g, _] : offsetMap_) {
        if (g) {
            setJitCompileFailedOf(g, false, true);
            std::lock_guard lock(jitCacheMutex_);
            jitRefusals_.erase(g);
        }
    }
    JitContext jitCtx{this, bytecodes_.data()};
    // The pool this run takes its frames from: the compiled code reads the address from the
    // context it is entered with, so the same code runs on this thread's pool and no other.
    jitCtx.poolTop = framePool_.topAddr();
    if constexpr (camel::profile::kProfile) {
        jitCtx.inlineRcCounter = &camel::profile::counters::thread().jitInlineRc;
    }
    currentJitCtx_ = &jitCtx;
    statsBegin();
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "JIT",
        "JIT policy: {}",
        jitConfig_.policy == JitPolicy::Disabled
            ? "Disabled"
            : (jitConfig_.policy == JitPolicy::Always ? "Always" : "OnDemand")));
    if (jitConfig_.policy == JitPolicy::Always) {
        CAMEL_LOG_INFO_S(
            "JIT",
            "JIT Always: switched to lazy compile-by-touch (no startup full-graph compile)");
        compileAndCacheGraph(runtimeRoot, offsetMap_.at(runtimeRoot));
    } else if (jitConfig_.policy == JitPolicy::OnDemand) {
        CAMEL_LOG_INFO_S("JIT", "JIT OnDemand: start with interpreter, compile on hot threshold");
    }
    if (jitBackend_) {
        compileTaggedGraphs();
    }
    // An entry graph is entered once and has no call site to count, so the call-count arm of the
    // hot threshold can never reach it; the eager-loop arm can (`tier_policy.cpp`, which compiles a
    // graph whose cost is its rounds). Without this an entry graph is never compiled under the
    // default OnDemand policy, and a program that `std::opt` has inlined into its entry graph --
    // the call boundaries the hot threshold hangs on folded away -- runs entirely on the
    // interpreter (b1's `std::jit` 120 ms, 554 ms with `std::opt` before it). The
    // predicate is the call targets' own, so the two cannot drift apart.
    if (jitBackend_ && !jitFnOf(runtimeRoot) &&
        tierPolicy_.shouldJit(kEntryGraphCalls, graphHasLoopRegions(runtimeRoot))) {
        compileAndCacheGraph(runtimeRoot, offsetMap_.at(runtimeRoot));
    }
    JitEntryFn entryJitFn = jitFnOf(runtimeRoot);
    if (jitBackend_ && entryJitFn) {
        CAMEL_LOG_INFO_S("JIT", "Executing entry graph '{}' via JIT", runtimeRoot->name());
        Frame *frame = framePool_.acquire(runtimeRoot->frameLayout());
        bindEntryClosure(runtimeRoot, frame);
        opperf::start();
        slot_t result = invokeJitEntry(entryJitFn, frame, &jitCtx);
        opperf::stop();
        opperf::report(std::cout);
        context_->captureProcessExitCode(runtimeRoot, result);
        camel::execute::printExecPlanCountsIfWanted();
        return nullptr;
    }
    CAMEL_LOG_INFO_S(
        "JIT",
        "Entry graph '{}' not in JIT cache, falling back to interpreter",
        runtimeRoot->name());
#else
    statsBegin();
#endif

    opperf::start();
    size_t pc    = graphEntryPc(runtimeRoot, program);
    Frame *frame = framePool_.acquire(runtimeRoot->frameLayout());
    bindEntryClosure(runtimeRoot, frame);
    try {
        slot_t result = call(pc, frame, true);
        context_->captureProcessExitCode(runtimeRoot, result);
    } catch (...) {
        stackDepth_  = 0;
        nestedCalls_ = 0;
        throw;
    }
    opperf::stop();
    opperf::report(std::cout);
    camel::execute::printExecPlanCountsIfWanted();
    return nullptr;
}

slot_t FastVMSchedPass::invoke(
    const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments, std::span<const slot_t> closure) {
    GUARD(program != nullptr, "FastVM invoke needs the program the graph belongs to.");
    GUARD(graph != nullptr, "FastVM invoke needs a graph.");
    // A pass that compiles on its first call without a run through `apply` (a test pass does) has
    // opened no image yet, and the graph is compiled into the pass's own vector on its first call.
    // Open it here then.
    if (pcOriginsImage_ == camel::source::kInvalidCodeImageId && &bytecodes_ == &ownBytecodes_) {
        openPcOriginsImage();
    }
    // The run the values live in. `apply` opens this same scope around a whole program, and a call
    // made from inside that run -- an operator that asks the scheduler for a graph, the way `jit:exec`
    // does once per `#jit` call -- is already in it: opening a second run scans every graph of the
    // program and roots it again, which is most of what such a call costs when the callee is a small
    // graph. What has to hold is that the graph, the arguments and the answer are roots while the
    // collector may move them, and the run that is open is that.
    std::optional<camel::execute::RunScope> openedRun;
    if (!programs_.hasRunFor(program)) {
        openedRun.emplace(programs_, ctx ? *ctx : *context_, program);
    }

    // What is prepared is this program's code for the graph *version*: the entry pc is stored in
    // the version's entry for the program's table, so a version that has one was compiled by an
    // earlier call and this call compiles nothing. A version the collector freed is gone with its
    // entries, and the version made in its place is compiled on its own first call -- the state
    // follows the graph, not this pass's table.
    const bool prepared = fastVmEntryPcFor(graph, program, program->envTables()).has_value();
    if (prepared) {
        ++invokeReuse_;
        CAMEL_LOG_INFO_S("invoke", "graph '{}' reused its prepared version", graph->name());
    }
    // The bytecode of a graph the program did not run through `apply` is compiled here for the
    // first time. It goes into the pass's own vector, which must never move while a frame is
    // active, so its capacity is reserved before the first late compile -- the same reserve
    // `apply` makes for a program, and the same reason.
    if (&bytecodes_ == &ownBytecodes_ && bytecodes_.capacity() == 0) {
        bytecodes_.reserve(kLateBytecodeReserve);
    }
    const size_t entryPc = graphEntryPc(graph, program);

    Frame *frame     = framePool_.acquire(graph->frameLayout());
    const auto ports = graph->normPorts();
    GUARD(
        ports.size() == arguments.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} argument(s), got {}.",
            graph->name(),
            ports.size(),
            arguments.size()));
    for (size_t i = 0; i < ports.size(); ++i) {
        const auto *port = graph->node(ports[i]);
        GUARD(port != nullptr, "FastVM invoke parameter port is null.");
        frame->set(port->dataIndex, arguments[i]);
    }
    const auto withPorts = graph->withPorts();
    GUARD(
        withPorts.size() == withArguments.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} with-argument(s), got {}.",
            graph->name(),
            withPorts.size(),
            withArguments.size()));
    for (size_t i = 0; i < withPorts.size(); ++i) {
        const auto *port = graph->node(withPorts[i]);
        GUARD(port != nullptr, "FastVM invoke with-parameter port is null.");
        frame->set(port->dataIndex, withArguments[i]);
    }
    // The body's captured values are read from the graph's closure nodes and written nowhere else,
    // so a caller that holds the graph and not the function value leaves them as the graph has
    // them -- the same rule the node VM's `callGraph` states.
    const auto closureNodes = graph->closureNodes();
    GUARD(
        closure.empty() || closureNodes.size() == closure.size(),
        std::format(
            "FastVM invoke of graph '{}' needs {} closure value(s), got {}.",
            graph->name(),
            closureNodes.size(),
            closure.size()));
    for (size_t i = 0; i < closureNodes.size() && i < closure.size(); ++i) {
        const auto *node = graph->node(closureNodes[i]);
        GUARD(node != nullptr, "FastVM invoke closure node is null.");
        frame->set(node->dataIndex, closure[i]);
    }
    // A kernel that runs the function value it was handed passes its operands borrowed: the callee
    // takes one reference per counted formal and runs the formal's entry rows before the first
    // instruction, as a call site's `prepareCallFrame` does for the caller that transfers.
    camel::runtime::applyBorrowedIncomingFormals(camel::execute::planOf(*graph), frame);

    // One call on top of the calls already open in the program that asked for it, counted the way
    // a call through a function value is: it runs on the native stack and the recursion limit is
    // on the sum. With no activation open below it (a host entry of its own) there is nothing to
    // carry the stop: the fault leaves as its own, or the report of a limit inside the callee
    // leaves as it did.
    try {
        requireNestedCallRoom(frame);
    } catch (const camel::execute::LimitStop &) {
        if (chainOpenCalls() == 0) {
            camel::core::error::RuntimeFault fault = std::move(*limitFault_);
            limitFault_.reset();
            limitStop_ = false;
            throw std::move(fault);
        }
        throw;
    }
    ++nestedCalls_;
    try {
#if ENABLE_FASTVM_JIT
        // A JIT context is the one the running program's `apply` installed; a call from outside a
        // run has none, and compiled code has nowhere to record a fault it takes, so it is the
        // interpreter that runs the graph then.
        slot_t result = currentJitCtx_ ? invokeCallOrJit(entryPc, graph, frame, currentJitCtx_)
                                       : call(entryPc, frame);
#else
        slot_t result = call(entryPc, frame);
#endif
        --nestedCalls_;
        return result;
    } catch (const camel::execute::LimitStop &) {
        --nestedCalls_;
        if (chainOpenCalls() == 0) {
            throwLimitReport();
        }
        throw;
    } catch (...) {
        --nestedCalls_;
        throw;
    }
}

void FastVMSchedPass::evalMarkedOperator(
    const MarkOpCode op, data_idx_t self, data_arr_t nargs, data_arr_t wargs, Frame &currFrame) {
    switch (op) {
    default:
        throw std::runtime_error(
            "Unsupported marked operator in FastVM.: the dispatch reached a case no handler "
            "covers");
    }
}

// The fault-isolation node (docs/design/evaluation/evaluation.cn.md 6): a call of the function
// value given first, in which a fault of the program becomes the failed form of the node's `T!`.

/// A call whose callee graph's exit turns faults into errors opens a boundary: the callee runs
/// nested, a fault it raises becomes the failed form of the result, and a value it returns is
/// boxed by the type the graph's exit node carries, not by what the signature lowers to. The
/// decision is the callee graph's own exit behaviour, not the presence of a `try` anywhere.
///
/// A direct call and a call through a function value answer the same way: the call site fills the
/// callee frame, and this function owns the boundary, the nested activation and the exit, so the
/// exit is stated once for every spelling of a call.
void FastVMSchedPass::runFaultBoundaryNested(
    data_idx_t self, Frame &callerFrame, camel::runtime::GCGraph *calleeGraph,
    const std::function<void(Frame *)> &fillFrame, const camel::runtime::Program *program,
    bool resultIsDropped, std::span<const RowSite> callSites) {
    GUARD(calleeGraph != nullptr, "Fault-boundary callee graph is null.");
    // The room for the call is the caller's: a recursion limit reached here is a fault of the
    // enclosing graph, outside the boundary (design principles 3.6, resources exhausted, are not
    // faults a boundary turns).
    requireNestedCallRoom(&callerFrame);
    // The call's rows, at the position and scope the call's bytecode carries (RowSite, bytecode.h).
    // The call runs the rows at its own position on both paths -- before the callee enters and
    // after its value is born -- and never reads its position from the result slot.
    // The site is taken by value here: the span names this pass's flat row table, and a callee
    // graph compiled at run time appends its sites to that table (`compileLate`), which moves it.
    // A reference kept across the callee's entry would read a freed table.
    const std::optional<RowSite> callSiteRow =
        callSites.empty() ? std::nullopt : std::optional<RowSite>(callSites.front());
    const auto callSite = [&]() -> std::optional<camel::execute::OperatorCallSite> {
        if (!callSiteRow.has_value()) {
            return std::nullopt;
        }
        const RowSite &rowSite                   = *callSiteRow;
        const camel::runtime::ExecPlan &plan     = camel::execute::planOf(callerFrame);
        const camel::runtime::gc_node_ref_t node = rowSite.position < plan.topo.size()
                                                       ? plan.topo[rowSite.position]
                                                       : camel::runtime::kInvalidNodeRef;
        return camel::execute::siteOfPosition(
            plan,
            callerFrame,
            node,
            rowSite.position,
            rowSite.scope,
            rowSite.mode == kRowSiteCommon ? camel::execute::kSiteRowsCommon
                                           : camel::execute::kSiteRowsWhole,
            rowSite.hasRows);
    };
    // The executor's answer to the fork-shared question, as the interpreter loop reads it once:
    // a host that runs this image's chains through the chain scheduler (std::prl) installed its
    // hook on this thread; fvm and jit have none.
    const bool parallelChains      = fastVmChainHook().fork != nullptr;
    const size_t stackDepthBefore  = stackDepth_;
    const size_t nestedCallsBefore = nestedCalls_;
    bool faulted                   = false;
    // The callee's frame is acquired outside the boundary's scope (camel/execute/fault_isolation.h,
    // `runAcrossBoundary`): inside the scope a guard it raises would leave as the boundary's error
    // value. The callee's own activation knows its start -- this frame -- so a fault it leaves
    // with gives back and releases the frames from there; the frames of the activation that made
    // the call are below it and keep their loops.
    Frame *calleeFrame = framePool_.acquire(calleeGraph->frameLayout());
    const slot_t value =
        camel::execute::runAcrossBoundary(camel::execute::exitValueType(*calleeGraph), true, [&] {
            fillFrame(calleeFrame);
            const camel::runtime::ExecPlan &calleePlan = camel::execute::planOf(*calleeGraph);
            if (const auto site = callSite(); site.has_value()) {
                camel::execute::prepareCallFrameAtPosition(
                    site->plan,
                    &callerFrame,
                    site->position,
                    site->scope,
                    calleePlan,
                    calleeFrame);
            }
            try {
                return callElement(
                    HigherOrderCallSite{
                        .runtimeGraph = calleeGraph,
                        .entryPc      = graphEntryPc(calleeGraph, program)},
                    calleeFrame);
            } catch (...) {
                faulted = true;
                throw;
            }
        });
    if (faulted) {
        GUARD(
            stackDepth_ == stackDepthBefore,
            "A fault left the call stack changed at its isolation boundary.");
        (void)stackDepthBefore;
        // callElement counts its nested activation without a guard.
        nestedCalls_ = nestedCallsBefore;
    }
    const slot_t settled = camel::execute::finishCallResult(value, resultIsDropped, &callerFrame);
    callerFrame.set(self, settled);
    // The rows the plan has at this call's position (camel/execute/operator_call.h, `runNode`):
    // the call neither jumped into the callee nor returned through `label_RETN`, so this is the
    // place the node ran and the rows run here -- for the value that was born and for the uses
    // the call made of what it was given.
    if (const auto site = callSite(); site.has_value()) {
        (void)camel::execute::runNode(*site, [&] { return settled; }, parallelChains);
    }
}

/// The call of a function value whose callee graph's exit turns faults into errors: the frame is
/// the one the call site fills -- norms from `nargs`, the call's `with` arguments from `wargs`
/// behind the function this call was read from -- and the boundary itself belongs to
/// `runFaultBoundaryNested`.
void FastVMSchedPass::runFaultBoundaryCall(
    data_idx_t self, Function *func, const camel::runtime::Program *closure, data_arr_t nargs,
    data_arr_t wargs, Frame &currFrame, bool resultIsDropped, std::span<const RowSite> callSites) {
    GUARD(func != nullptr && func->graph() != nullptr, "Fault-boundary callee is null.");
    const HigherOrderCallSite site = higherOrderCallSite(func, closure);

    runFaultBoundaryNested(
        self,
        currFrame,
        site.runtimeGraph,
        [&](Frame *calleeFrame) {
            populateIndirectCallFrame(&currFrame, calleeFrame, func, nargs, wargs, self);
        },
        closure,
        resultIsDropped,
        callSites);
}

#if ENABLE_FASTVM_JIT

namespace {

/// The fault compiled code names by its fault kind, for the graph whose code raised it: the fault
/// the interpreter's own instruction raises for the same case. `budgetLeft` and `nestedCalls` are
/// the run's at the fault (`raiseJitFault` had them).
RuntimeFault jitFaultOfKind(
    x64::JitFaultKind kind, const std::string &graphName, size_t maxRecursionDepth,
    size_t budgetLeft, size_t nestedCalls) {
    switch (kind) {
    case x64::JitFaultKind::DivisionByZero:
        return RuntimeFault::make(RuntimeDiag::DivisionByZero);
    case x64::JitFaultKind::MaxRecursionDepthExceeded:
        return RuntimeFault::make(
            RuntimeDiag::MaxRecursionDepthExceeded,
            graphName,
            maxRecursionDepth);
    case x64::JitFaultKind::NativeStackExhausted:
        return RuntimeFault::make(
            RuntimeDiag::MaxRecursionDepthExceeded,
            graphName,
            camel::execute::nativeStackExhaustedDetail(
                maxRecursionDepth - std::min(budgetLeft + 1, maxRecursionDepth) + nestedCalls));
    default:
        return RuntimeFault::make(
            RuntimeDiag::RuntimeError,
            std::format(
                "compiled code reported an unknown fault ({})",
                static_cast<uint32_t>(kind)));
    }
}

} // namespace

#if defined(_MSC_VER)
__declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
slot_t FastVMSchedPass::invokeOwnedJitFrame(
    JitEntryFn fn, Frame *frame, void *jitCtx, bool rootActivation) {
    // Framed code has a driver of its own. What follows is for frameless code only: code that
    // calls nothing, keeps frames on the machine stack, and so must not have a safepoint of the
    // collector under it.
    fastVmSelectEntryOfJit(frame->graph(), fn);
    if (fastVmJitFramedOf(frame->graph())) {
        return runFramedJit(fn, frame, jitCtx, rootActivation);
    }
    slot_t *slots = frame->slotBase();
    // Slot 0 of a frame is always present: the kernel's frame layout reserves at least one storage
    // word for every frame (`Frame::storageSlotsFor`, used by `ActiveFrameStore::frameBytesOf`),
    // and the compiled back end keeps the activation's pointer in it. That is the kernel's one
    // layout, not a second JIT frame layout; before the reservation a graph with no data slot wrote
    // this pointer onto the fault-state tail word and released a bogus state.
    slots[0]      = reinterpret_cast<slot_t>(frame);
    auto *jc      = static_cast<JitContext *>(jitCtx);
    // Compiled code counts its own nested calls against what the interpreter's stack has left, so
    // that a recursion ends at the same call whichever of the two runs it. What is left is the
    // room the interpreters' own check allows -- the limit plus the entry call kEntryCalls exempts
    // (push(), requireNestedCallRoom()) -- less the calls already open, whichever spelling put
    // them there: push() for a direct call, nestedCalls_ for a call through a function value.
    // Both are subtracted, because the count must not depend on the spelling
    // (camel/execute/limits.h) after std::cxx::devirtualize rewrites one into the other.
    const size_t room = maxRecursionDepth_ + camel::execute::kEntryCalls;
    jc->depthBudget   = room - std::min(chainOpenCalls(), room);
    // The count does not bound the machine stack its native calls use: they also stop above
    // the bound on the stack of the thread that runs them (the low bound plus the fixed margin),
    // as the interpreters' nested calls.
    jc->stackLimit = camel::execute::nativeStackFloor();
    slot_t result;
    // No safepoint may be reached until the compiled code returns (see mm::detail).
    camel::core::mm::detail::nativeCodeDepth.fetch_add(1, std::memory_order_relaxed);
    try {
        result = fn(slots, jitCtx);
    } catch (...) {
        // A frame goes back with a loop still open only when the run is unwinding past that loop's
        // exit; what the loop held comes home before the slots are reset
        // (camel/execute/loop_frame.h, `releaseWithOpenLoops`).
        camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
        camel::execute::releaseWithOpenLoops(framePool_, frame, false);
        throw;
    }
    camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
    // Compiled code cannot throw: it reports a fault by returning with it recorded. A fault a node
    // of this frame takes is recorded at its node and the rest of the activation runs in the
    // interpreter, as a framed activation's does (runFramedJit); the activation is its own here,
    // so its exit answers for the faults it holds.
    if (jc->faultKind != 0) [[unlikely]] {
        const size_t nodeEnd = recordJitFaultAtNode(jitCtx, frame);
        try {
            CallResult tail = runRemainderInInterpreter(frame, nodeEnd);
            if (limitStop_) [[unlikely]] {
                // The remainder stopped at a limit and reported it: the frames it ran on are
                // given back; the stop leaves as the caller's return (or the entry's report).
                throw camel::execute::LimitStop{};
            }
            if (tail.tailFn != nullptr) {
                // The remainder ended in a tail call of compiled code: that code is this
                // activation's code now, and the root activation stays the one entered here.
                return invokeOwnedJitFrame(
                    reinterpret_cast<JitEntryFn>(tail.tailFn),
                    tail.rootFrame,
                    jitCtx,
                    rootActivation);
            }
            // A tail call of interpreted code replaced the faulted frame and ran to its end: the
            // fault went with the frame, and the value that returned is this activation's.
            if (tail.rootFrame) {
                fastVmFrameReturns(tail.rootFrame);
                tail.rootFrame->releaseHeldCounts(true);
                framePool_.release(tail.rootFrame);
            }
            return tail.result;
        } catch (const camel::execute::PropagatedFault &passed) {
            if (!rootActivation) {
                throw;
            }
            throw camel::core::error::reportRuntimeFault(*context_, passed.fault, passed.site);
        } catch (const camel::core::error::Diagnostic &diagnostic) {
            if (rootActivation && camel::core::error::isIsolatedFault(diagnostic)) {
                // A fault boundary's activation answers with the error value of its exit.
                return camel::execute::faultToExitError(diagnostic);
            }
            throw;
        }
    }
    // The end rows at the graph's last position answer its value: a Move to Return takes the word
    // and the reference its slot held out together for the caller's result slot, a Copy leaves the
    // holder's own reference with the word carrying one for the caller's slot, and every other slot
    // is empty from here on.
    result = camel::runtime::applySlotRowsAtEnd(
        camel::runtime::execPlanAtVersion(*frame->frameLayout()),
        frame);
    if (framePool_.isActive(frame)) {
        fastVmFrameReturns(frame);
        frame->releaseHeldCounts(true);
        framePool_.release(frame);
    }
    return result;
}

void FastVMSchedPass::raiseJitFault(void *jitCtx, Frame *frame) {
    auto *jc        = static_cast<JitContext *>(jitCtx);
    const auto kind = static_cast<x64::JitFaultKind>(jc->faultKind);
    const size_t pc = jc->faultPc;
    // Only meaningful for NativeStackExhausted: the refused call had taken its unit already.
    const size_t budgetLeft = jc->depthBudget;
    jc->faultKind           = 0;
    jc->faultPc             = 0;
    if (kind == x64::JitFaultKind::PendingException) {
        // What a helper of framed code caught: located already where it is a fault.
        std::exception_ptr pending = std::move(jc->pending);
        jc->pending                = nullptr;
        camel::execute::releaseWithOpenLoops(framePool_, frame, false);
        std::rethrow_exception(pending);
    }
    // The fault is in the graph the frame belongs to (compiled code calls only itself), at the
    // bytecode it recorded: the position the interpreter reports for the same fault.
    const ExecutionSite site =
        makePcExecutionSite(context_->sourceContext(), frame, pc, 0, "", ExecutionSiteKind::JitPc);
    const std::string graphName = frame->graphName();
    // A loop this frame is still inside gives back what it held: the frame is released at once and
    // the slots that name the value go with it (camel/execute/loop_frame.h,
    // `releaseWithOpenLoops`).
    camel::execute::releaseWithOpenLoops(framePool_, frame, false);
    const RuntimeFault fault =
        jitFaultOfKind(kind, graphName, maxRecursionDepth_, budgetLeft, nestedCalls_);
    throw reportRuntimeFault(*context_, fault, site);
}

bool FastVMSchedPass::jitFaultNodeAtPc(
    const Frame *frame, size_t pc, size_t &end, camel::runtime::gc_node_ref_t &node) const {
    end  = pc;
    node = camel::runtime::kInvalidNodeRef;
    if (frame == nullptr) {
        return false;
    }
    const auto *graph = frame->runtimeGraph();
    if (graph == nullptr) {
        return false;
    }
    // The compiler's table for the graph whose code holds `pc`: a hosted image keeps its own, the
    // same table the interpreter's fault gate reads (gotovm.cpp, `faultNodeAtPc`).
    const camel::runtime::FastVmCodeEntry *entry = nullptr;
    if (hostImage_ != nullptr) {
        entry = hostImage_->compileEntryAtPc(graph, pc);
    }
    if (entry == nullptr) {
        entry = camel::runtime::fastVmStateOf(*graph).entryAtPc(pc);
    }
    if (entry == nullptr || pc < entry->countedEntryPc) {
        return false;
    }
    const size_t local = pc - entry->countedEntryPc;
    const auto row     = entry->faultNodeAtPc.find(local);
    if (row == entry->faultNodeAtPc.end() || row->second == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    size_t stop = local + 1;
    for (;;) {
        const auto next = entry->faultNodeAtPc.find(stop);
        if (next == entry->faultNodeAtPc.end() || next->second != row->second) {
            break;
        }
        ++stop;
    }
    node = row->second;
    end  = entry->countedEntryPc + stop;
    return true;
}

size_t FastVMSchedPass::recordJitFaultAtNode(void *jitCtx, Frame *cur) {
    auto *jc                           = static_cast<JitContext *>(jitCtx);
    const auto kind                    = static_cast<x64::JitFaultKind>(jc->faultKind);
    const size_t pc                    = jc->faultPc;
    size_t nodeEnd                     = 0;
    camel::runtime::gc_node_ref_t node = camel::runtime::kInvalidNodeRef;
    if (!jitFaultNodeAtPc(cur, pc, nodeEnd, node)) {
        // Not a fault of a node: a limit of the run, a place the plan gave no node, or a
        // diagnostic a helper reported. It ends the activation here, as compiled code has always
        // ended it, at the bytecode's place in the graph.
        raiseJitFault(jitCtx, cur);
    }
    if (kind == x64::JitFaultKind::PendingException) {
        // What a helper caught: a fault a callee handed to an operator's node (with the place it
        // was raised, which the node keeps as the fault's site), the operator's own fault, or
        // something that is no fault of a node (raiseJitFault rethrows that).
        try {
            std::rethrow_exception(jc->pending);
        } catch (const camel::execute::PropagatedFault &passed) {
            jc->pending   = nullptr;
            jc->faultKind = 0;
            jc->faultPc   = 0;
            camel::execute::recordFrameFault(*cur, passed.fault, passed.site, node);
            return nodeEnd;
        } catch (const RuntimeFault &fault) {
            jc->pending   = nullptr;
            jc->faultKind = 0;
            jc->faultPc   = 0;
            if (!camel::core::error::isIsolatableFault(fault.diag())) [[unlikely]] {
                // A limit of the run is raised where the operator stood, as the interpreter
                // raises it, not recorded at a node.
                throw reportRuntimeFault(
                    *context_,
                    fault,
                    makePcExecutionSite(
                        context_->sourceContext(),
                        cur,
                        pc,
                        0,
                        "",
                        ExecutionSiteKind::JitPc));
            }
            const auto site = camel::execute::makeNodeFaultSite(
                context_.get(),
                cur->runtimeGraph(),
                node,
                stackDepth_ + nestedCalls_);
            camel::execute::recordFrameFault(*cur, fault, site, node);
            return nodeEnd;
        } catch (...) {
            raiseJitFault(jitCtx, cur);
        }
    }
    if (kind == x64::JitFaultKind::DivisionByZero) {
        jc->faultKind   = 0;
        jc->faultPc     = 0;
        const auto site = camel::execute::makeNodeFaultSite(
            context_.get(),
            cur->runtimeGraph(),
            node,
            stackDepth_ + nestedCalls_);
        camel::execute::recordFrameFault(
            *cur,
            RuntimeFault::make(RuntimeDiag::DivisionByZero),
            site,
            node);
        return nodeEnd;
    }
    raiseJitFault(jitCtx, cur);
}

FastVMSchedPass::CallResult
FastVMSchedPass::runRemainderInInterpreter(Frame *frame, size_t startPc) {
    // The activation runs on in the interpreter with `frame` as the activation whose exit answers
    // for its faults: the fault recorded at the node the compiled code left stands in the frame
    // as the interpreter's own recording does, so the fault gate, the recording of a callee's
    // fault at a call node and the canonical choice at the exit all apply unchanged. The call
    // stack is the driver's: entries it pushed stay, and an activation whose exit hands a fault up
    // (a PropagatedFault) leaves its caller's call node to record it, as this activation does for
    // its own callee. A frame that holds a fault ends through the interpreter's exit, which throws,
    // or in a tail call: of compiled code (tailFn) or of interpreted code, whose frame replaces the
    // faulted one and runs to its end (a value). Both are for the caller of this function.
    HostedResume resume;
    resume.rootFrame       = frame;
    resume.rootActiveFrame = frame;
    resume.currFrame       = frame;
    resume.pc              = startPc;
    resume.stackDepthBase  = stackDepth_;
    resume.nestedCallsBase = nestedCalls_;
    return callBorrowed(startPc, frame, nullptr, &resume, false);
}

bool FastVMSchedPass::jitFramedOf(camel::runtime::GCGraph *graph) const {
    return fastVmJitFramedOf(graph);
}

slot_t
FastVMSchedPass::runFramedJit(JitEntryFn fn, Frame *frame, void *jitCtx, bool rootActivation) {
    auto *jc                = static_cast<JitContext *>(jitCtx);
    const size_t depthBase  = stackDepth_;
    const size_t nestedBase = nestedCalls_;
    fastVmSelectEntryOfJit(frame->graph(), fn);
    // The activation that runs, its code, and where in the code it continues (0: its entry).
    Frame *cur       = frame;
    JitEntryFn curFn = fn;
    uint64_t resume  = 0;
    // The bytecode the driver is at, for the position of a fault raised here.
    size_t pc = fastVmEntryPcOf(frame->graph()).value_or(0);

    // Starts `callee` (a frame filled with its arguments) as the next activation. If its graph
    // has framed code, that code becomes `cur` and nothing is returned: the loop enters it.
    // Otherwise the callee runs to its end here, in frameless code or in the interpreter, and
    // its result is returned.
    //
    // `entry` is the callee's compiled entry and `framedEntry` the shape of that code, both read by
    // the caller from the call's own bytecode, where the compile wrote them (fastvm.cpp,
    // `compileAndCacheGraph`; bytecode.h, `getFuncExtraFramed`). A call whose target was compiled
    // therefore costs no read of the graph's version state here. A callee reached through an
    // interpreted tail call has no call bytecode in hand and asks the state, as before: that is a
    // graph reached this way, not the steady state of a call.
    auto startCallee = [&](camel::runtime::GCGraph *target,
                           Frame *callee,
                           JitEntryFn entry,
                           bool framedEntry) -> std::optional<slot_t> {
        for (;;) {
            if (entry != nullptr && framedEntry) {
                cur    = callee;
                curFn  = entry;
                resume = 0;
                return std::nullopt;
            }
            cur = callee;
            if (entry != nullptr) {
                return invokeOwnedJitFrame(entry, callee, jitCtx);
            }
            // The interpreter nests on the native stack here; like its own nested calls it
            // is refused when the stack is nearly full.
            if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
                stopAtLimit(
                    camel::execute::nativeStackExhaustedFault(
                        callee->graphName(),
                        stackDepth_ + nestedCalls_));
            }
            if (camel::execute::executionObserver() != nullptr) [[unlikely]] {
                // An observer wants every interpreted activation on its loop (see call()).
                return call(graphEntryPc(target, fastVmActiveProgram(target)), callee);
            }
            CallResult interpreted =
                callBorrowed(graphEntryPc(target, fastVmActiveProgram(target)), callee);
            if (limitStop_) [[unlikely]] {
                // The activation stopped at a limit and reported it: the driver leaves as its
                // caller's return, or as the report at the entry.
                throw camel::execute::LimitStop{};
            }
            if (interpreted.tailFn == nullptr) {
                if (interpreted.rootFrame) {
                    fastVmFrameReturns(interpreted.rootFrame);
                    interpreted.rootFrame->releaseHeldCounts(true);
                    framePool_.release(interpreted.rootFrame);
                }
                return interpreted.result;
            }
            // It ended in a tail call of compiled code: that code is the callee now.
            callee      = interpreted.rootFrame;
            target      = callee->graph();
            entry       = jitFnOf(target);
            framedEntry = entry != nullptr && fastVmJitFramedOf(target);
        }
    };

    // Where the caller continues when the activation it starts returns: its own entry, kept beside
    // the pc and the resume address of the call, so that a return needs no read of the version
    // state either.
    auto saveCallerEntry = [&](size_t depth, JitEntryFn entry) {
        if (callerEntryStack_.size() < pcStack_.size())
            callerEntryStack_.resize(pcStack_.size());
        callerEntryStack_[depth] = entry;
    };

    // A value an activation the driver ended produced: it goes to the caller entry this driver
    // pushed for the activation, as the return of a compiled activation does, and the driver is
    // pointed at the caller's code; at the driver's root the value is the driver's result and is
    // returned.
    slot_t endedValue            = NullSlot;
    bool endedWithValue          = false;
    auto deliverActivationReturn = [&](slot_t value) -> std::optional<slot_t> {
        if (stackDepth_ == depthBase) {
            return value;
        }
        auto [callPc, caller]        = pop();
        pc                           = callPc;
        const Bytecode &callBytecode = bytecodes_[callPc];
        const data_idx_t callResult  = callBytecode.result;
        const slot_t settled         = camel::execute::finishCallResult(
            value,
            (callBytecode.flags & BytecodeHeader::kDropsResult) != 0,
            caller);
        writeCallSlot(caller, callResult, settled);
        if (callResult != 0) {
            // The pre-call rows ran when the call entered the callee; the rows at the call's
            // position run here, where the call's value is born, as the interpreter's
            // `leaveActivationWith` runs them (camel/execute/operator_call.h, `runNode`).
            (void)camel::execute::runNode(
                rowSiteAtPc(*caller, callPc),
                [&] { return settled; },
                false);
        }
        cur    = caller;
        curFn  = callerEntryStack_[stackDepth_];
        resume = resumeStack_[stackDepth_];
        return std::nullopt;
    };

    // Runs the remaining bytecodes of `activation` from `startPc` in the interpreter, with the
    // activation as the one whose exit answers for the faults it holds (runRemainderInInterpreter).
    // The interpreter hands an activation's fault to its caller's call node and runs that caller's
    // remaining bytecodes on; the compiled callers this driver pushed are walked the same way: a
    // fault that reaches the top of the driver's stack belongs to the activation the driver's root
    // ended in and leaves the driver (`throw`), while every other activation's caller takes it at
    // its call node and runs on in the interpreter too. A remainder that ends in a tail call of
    // compiled code comes back as that call, which the driver takes as its next activation. A
    // remainder that ends with a value does so after a tail call of interpreted code replaced the
    // faulted frame, the fault going with it (gotovm.cpp, `label_TAIL`): the value is the
    // activation's and is left in endedValue for the driver to deliver.
    auto continueFaulted = [&](Frame *activation, size_t startPc) {
        for (;;) {
            cur = activation;
            pc  = startPc;
            try {
                CallResult interpreted = runRemainderInInterpreter(activation, startPc);
                if (limitStop_) [[unlikely]] {
                    throw camel::execute::LimitStop{};
                }
                if (interpreted.tailFn != nullptr) {
                    cur    = interpreted.rootFrame;
                    curFn  = reinterpret_cast<JitEntryFn>(interpreted.tailFn);
                    resume = 0;
                    return;
                }
                if (interpreted.rootFrame) {
                    fastVmFrameReturns(interpreted.rootFrame);
                    interpreted.rootFrame->releaseHeldCounts(true);
                    framePool_.release(interpreted.rootFrame);
                }
                endedValue     = interpreted.result;
                endedWithValue = true;
                return;
            } catch (const camel::execute::PropagatedFault &passed) {
                if (stackDepth_ <= depthBase) {
                    throw;
                }
                auto [callPc, caller]                  = pop();
                size_t nodeEnd                         = 0;
                camel::runtime::gc_node_ref_t callNode = camel::runtime::kInvalidNodeRef;
                GUARD(
                    jitFaultNodeAtPc(caller, callPc, nodeEnd, callNode),
                    "A faulted activation returned to a bytecode that is not a node of its "
                    "caller.");
                camel::execute::recordFrameFault(*caller, passed.fault, passed.site, callNode);
                activation = caller;
                startPc    = nodeEnd;
            }
        }
    };

    // A fault a callee the driver started ended with (it ran as interpreted or frameless code):
    // the caller entry the call pushed is on the driver's stack, and the call's node takes the
    // fault, as the interpreter's return from a faulted callee takes it. The caller's remaining
    // bytecodes run on in the interpreter; the activation adopted here is the one its end lands
    // in. Throws when the fault reaches the driver's root (see continueFaulted).
    auto takeFaultFromCallee = [&](const camel::execute::PropagatedFault &passed) {
        auto [callPc, caller]                  = pop();
        size_t nodeEnd                         = 0;
        camel::runtime::gc_node_ref_t callNode = camel::runtime::kInvalidNodeRef;
        GUARD(
            jitFaultNodeAtPc(caller, callPc, nodeEnd, callNode),
            "A faulted callee returned to a bytecode that is not a node of its caller.");
        camel::execute::recordFrameFault(*caller, passed.fault, passed.site, callNode);
        continueFaulted(caller, nodeEnd);
    };

    // As the interpreters: release what this driver holds and bring the call stack back to where
    // it was entered. What it holds is every active frame at or above the frame it was entered
    // with: every outer frame is below that frame, so anything still active above it was acquired
    // during this driver's own run. The pool, not the driver's pushed entries, is the authority
    // for that set. `cur` and `frameStack_` do not name every frame the driver holds: when a fault
    // leaves a compiled callee, the interpreter's current frame can still be active above the
    // deepest tracked frame without a live `frameStack_` entry (its inner handler pops that entry
    // as it rethrows). Sorting such a partial list released a caller under its still-active
    // callee. The pool is a stack, so take every active frame in the driver's range and release
    // it highest first. The pool's own ordering assertion stays in force.
    auto releaseDriverFrames = [&]() {
        // A fault ends the activation while a chain it offered may still be running: wait for
        // it while this activation's frames still exist, as the interpreter's unwind path does.
        fastVmUnwindChains();
        std::vector<Frame *> mine;
        framePool_.foreach ([&](Frame *active) {
            if (reinterpret_cast<uintptr_t>(active) >= reinterpret_cast<uintptr_t>(frame))
                mine.push_back(active);
        });
        std::sort(mine.begin(), mine.end(), [](const Frame *left, const Frame *right) {
            return reinterpret_cast<uintptr_t>(left) > reinterpret_cast<uintptr_t>(right);
        });
        for (Frame *held : mine)
            camel::execute::releaseWithOpenLoops(framePool_, held, false);
        stackDepth_  = depthBase;
        nestedCalls_ = nestedBase;
    };

    try {
        for (;;) {
            endedWithValue = false;
            slot_t *slots  = cur->slotBase();
            // Slot 0 is the kernel's reserved activation-pointer word (see invokeOwnedJitFrame).
            slots[0]       = reinterpret_cast<slot_t>(cur);
            jc->exitKind   = static_cast<uint32_t>(x64::JitExitKind::Return);
            jc->resumeAddr = resume;
            slot_t result  = curFn(slots, jitCtx);
            if (jc->faultKind != 0) [[unlikely]] {
                pc = jc->faultPc;
                // Compiled code reported a fault. A fault a node takes is recorded at that node
                // and the activation's remaining bytecodes run on in the interpreter, as they do
                // in the interpreter when one of its own instructions faults; the faults that end
                // an activation at once (a limit of the run, a diagnostic, memory) are raised by
                // recordJitFaultAtNode as before. The activation's end then hands its fault on to
                // the callers the driver pushed, one call node at a time.
                const size_t nodeEnd = recordJitFaultAtNode(jitCtx, cur);
                continueFaulted(cur, nodeEnd);
                if (endedWithValue) {
                    // The remainder ended the activation with a value: the fault went with the
                    // frame a tail call replaced. The value is delivered as the activation's
                    // return below.
                    if (auto value = deliverActivationReturn(endedValue)) {
                        return *value;
                    }
                    continue;
                }
                resume = 0;
                continue;
            }
            const auto exitKind  = static_cast<x64::JitExitKind>(jc->exitKind);
            bool activationEnded = false;
            if (exitKind == x64::JitExitKind::Return) {
                // The end rows at the graph's last position answer its value; the frame's other
                // slots are empty from here on.
                result = camel::runtime::applySlotRowsAtEnd(
                    camel::runtime::execPlanAtVersion(*cur->frameLayout()),
                    cur);
                fastVmFrameReturns(cur);
                cur->releaseHeldCounts(true);
                framePool_.release(cur);
                activationEnded = true;
            } else {
                pc           = jc->exitPc;
                resume       = jc->resumeAddr;
                Bytecode *bc = &bytecodes_[pc];
                switch (exitKind) {
                case x64::JitExitKind::Call: {
                    fastVmCallBoundarySafepoint();
                    bc           = materializeCallTarget(pc, bc);
                    auto *target = getFuncExtraRuntimeGraph(bc);
                    // A call of a graph whose exit turns faults into errors is a boundary, and the
                    // driver stands outside it: `runFaultBoundaryNested` gives the callee its own
                    // frames, catches the fault it raises as the failed form of the result and
                    // boxes a value it returns by the exit's type, then runs the plan's rows at
                    // this call's position. The callee is not entered as the next activation:
                    // compiled code would run it with no boundary around it.
                    if (target != nullptr &&
                        target->exitBehavior() ==
                            camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
                        runFaultBoundaryNested(
                            bc->result,
                            *cur,
                            target,
                            [&](Frame *calleeFrame) {
                                populateDirectCallFrame(
                                    cur,
                                    calleeFrame,
                                    bc->directCallSrcArgs(),
                                    bc->directCallDstSlots(),
                                    bc->directCallArgTypes());
                            },
                            nullptr,
                            (bc->flags & BytecodeHeader::kDropsResult) != 0,
                            rowSitesAtPc(pc));
                        break;
                    }
                    // What the compile wrote onto this call's own bytecode: the callee's entry and
                    // whether its code is framed (bytecode.h, `getFuncExtraFramed`).
                    const JitEntryFn entry = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
                    const bool framedEntry = entry != nullptr && getFuncExtraFramed(bc);
                    const size_t depth     = stackDepth_;
                    push(pc, cur);
                    if (resumeStack_.size() < pcStack_.size())
                        resumeStack_.resize(pcStack_.size());
                    resumeStack_[depth] = resume;
                    saveCallerEntry(depth, curFn);
                    Frame *caller = cur;
                    Frame *callee = framePool_.acquire(target->frameLayout());
                    cur           = callee;
                    populateDirectCallFrame(
                        caller,
                        callee,
                        bc->directCallSrcArgs(),
                        bc->directCallDstSlots(),
                        bc->directCallArgTypes());
                    const auto &targetPlan =
                        camel::runtime::execPlanAtVersion(*callee->frameLayout());
                    if (const auto sites = rowSitesAtPc(pc); !sites.empty()) {
                        const RowSite &site = sites.front();
                        camel::execute::prepareCallFrameAtPosition(
                            camel::execute::planOf(*caller),
                            caller,
                            site.position,
                            site.scope,
                            targetPlan,
                            callee);
                    }
                    try {
                        if (auto value = startCallee(target, callee, entry, framedEntry)) {
                            result          = *value;
                            activationEnded = true;
                        }
                    } catch (const camel::execute::PropagatedFault &passed) {
                        // The callee ended with a fault (interpreted or frameless code): this
                        // activation's call node takes it and its remaining bytecodes run on.
                        if (stackDepth_ <= depthBase) {
                            throw;
                        }
                        takeFaultFromCallee(passed);
                        if (endedWithValue) {
                            if (auto value = deliverActivationReturn(endedValue)) {
                                return *value;
                            }
                        }
                    }
                    break;
                }
                case x64::JitExitKind::Tail: {
                    fastVmCallBoundarySafepoint();
                    bc           = materializeCallTarget(pc, bc);
                    auto *target = getFuncExtraRuntimeGraph(bc);
                    // The callee's entry and its code's shape, from this call's bytecode; a tail
                    // call replaces the activation, so there is no caller entry to keep.
                    const JitEntryFn entry = reinterpret_cast<JitEntryFn>(getFuncExtraFn(bc));
                    const bool framedEntry = entry != nullptr && getFuncExtraFramed(bc);
                    captureCallArgValues(cur, bc->directCallSrcArgs(), tailArgValuesScratch_);
                    // The target frame's counted formals -- the arguments, the `with` ports and
                    // the captures among them -- take their references before this frame goes
                    // back, so the count of a value the call passes never passes through zero on
                    // its way to the target (camel/execute/operator_call.h, holdIncomingFormals).
                    if (cur->holdsCounts()) {
                        const auto &tailTargetPlan =
                            camel::runtime::execPlanAtVersion(*target->frameLayout());
                        camel::execute::holdIncomingFormals(
                            tailTargetPlan,
                            bc->directCallDstSlots(),
                            tailArgValuesScratch_);
                    }
                    if (bc->result != 0) {
                        cur->set(bc->result, NullSlot);
                    }
                    cur->releaseHeldCounts();
                    framePool_.release(cur);
                    Frame *callee = framePool_.acquire(target->frameLayout());
                    cur           = callee;
                    populateDirectCallFrameFromValues(
                        callee,
                        bc->directCallDstSlots(),
                        bc->directCallArgTypes(),
                        tailArgValuesScratch_);
                    try {
                        if (auto value = startCallee(target, callee, entry, framedEntry)) {
                            result          = *value;
                            activationEnded = true;
                        }
                    } catch (const camel::execute::PropagatedFault &passed) {
                        // The tail target ended with a fault (interpreted or frameless code). A
                        // tail call replaced this activation, so the fault is the caller's call
                        // node's -- if there is one inside this driver; at the root it leaves.
                        if (stackDepth_ <= depthBase) {
                            throw;
                        }
                        takeFaultFromCallee(passed);
                        if (endedWithValue) {
                            if (auto value = deliverActivationReturn(endedValue)) {
                                return *value;
                            }
                        }
                    }
                    break;
                }
                case x64::JitExitKind::Poll:
                    // A round of a loop that runs natively reached its back edge while the
                    // collector waits: the interpreter polls there, so the driver does, and the
                    // code goes on behind the exit.
                    fastVmCallBoundarySafepoint();
                    break;
                case x64::JitExitKind::Chain: {
                    // A chain or atomic instruction of the activation: its hook is the host's
                    // (std::prl), the same one the interpreter reaches at these bytecodes. The
                    // activation's frame is the current frame; the code goes on behind the
                    // instruction.
                    const FastVmChainHook &hook = fastVmChainHook();
                    switch (bc->opcode) {
                    case OpCode::FORK:
                        if (hook.fork != nullptr) {
                            std::optional<uint32_t> offeredChain;
                            if (bc->result > 0) {
                                offeredChain = static_cast<uint32_t>(bc->result - 1);
                            }
                            hook.fork(
                                hook.host,
                                static_cast<size_t>(static_cast<uint32_t>(bc->fastop[0])),
                                cur,
                                chainOpenCalls(),
                                camel::core::error::faultIsolationDepth(),
                                offeredChain,
                                bc->flags);
                        }
                        break;
                    case OpCode::ENDCHAIN:
                        if (hook.end != nullptr) {
                            const uint32_t endedChain =
                                bc->result > 0 ? static_cast<uint32_t>(bc->result - 1) : UINT32_MAX;
                            // A compiled activation is never the borrowed root a chain entry
                            // starts (that entry runs in the interpreter), so an ENDCHAIN here
                            // ends only a segment the activation owns; the driver goes on behind
                            // it as the interpreter does when its root is not the entry's.
                            (void)hook.end(hook.host, cur, endedChain);
                        }
                        break;
                    case OpCode::ATOMICLOCK:
                        if (hook.atomicLock != nullptr) {
                            hook.atomicLock(hook.host, static_cast<uint32_t>(bc->fastop[0]), cur);
                        }
                        break;
                    case OpCode::ATOMICUNLOCK:
                        if (hook.atomicUnlock != nullptr) {
                            hook.atomicUnlock(hook.host);
                        }
                        break;
                    default:
                        GUARD(false, "Unexpected bytecode at a chain JIT exit.");
                        break;
                    }
                    break;
                }
                case x64::JitExitKind::Interp: {
                    const data_arr_t nargs = bc->nargs();
                    const data_arr_t wargs = bc->wargs();
                    if (bc->opcode == OpCode::SCHD) {
                        // A marked operator reached from compiled code: the count's rows at its
                        // position are the hook's (camel/execute/operator_call.h), the same way the
                        // interpreter runs them at gotovm.cpp's `label_SCHD`.
                        camel::execute::callOperator(
                            rowSiteAtPc(*cur, pc),
                            [&] {
                                evalMarkedOperator(
                                    bc->extra()->mark,
                                    bc->result,
                                    nargs,
                                    wargs,
                                    *cur);
                                return bc->result == 0 ? NullSlot : cur->get<slot_t>(bc->result);
                            },
                            false);
                    } else {
                        GUARD(bc->opcode == OpCode::CALL, "Unexpected bytecode at a JIT exit.");
                        // A call through a function value, as the interpreters make it: nested
                        // on the native stack and counted.
                        fastVmCallBoundarySafepoint();
                        auto *function = cur->get<Function *>(wargs[0]);
                        GUARD(function != nullptr, "JIT CALL resolved a null Function callee.");
                        Function *calleeFn                     = function;
                        const camel::runtime::Program *closure = nullptr;
                        closure      = camel::runtime::closureProgramFor(*context_, calleeFn);
                        function     = calleeFn;
                        auto *target = closure->root();
                        if (target == nullptr) {
                            camel::core::error::throwUnmaterializedCallTarget();
                        }
                        // Compile the target for the closure of the function value, and drop
                        // machine code an earlier closure's table produced for this version.
                        const size_t targetEntryPc = graphEntryPc(target, closure);
                        // The plan put this call in tail position, and this activation is not the
                        // entry one: it is replaced by the callee unless the target is a boundary.
                        // That is the same rule the interpreter follows (gotovm.cpp, `label_CALL`).
                        const bool tailReplacesActivation =
                            (bc->flags & BytecodeHeader::kTailCall) != 0 &&
                            (stackDepth_ + nestedCalls_ > 0);
                        // A call of a graph whose exit turns faults into errors is a boundary, and
                        // it is one here as it is in the interpreter (gotovm.cpp, `label_CALL`):
                        // the callee runs nested under the boundary, a fault it raises becomes the
                        // failed form of the result and a value is boxed by the exit's type, with
                        // the plan's rows at this call's position run by `runFaultBoundaryCall`.
                        // Compiled code enters the callee without one otherwise.
                        if (target->exitBehavior() ==
                            camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
                            runFaultBoundaryCall(
                                bc->result,
                                function,
                                closure,
                                nargs,
                                wargs,
                                *cur,
                                (bc->flags & BytecodeHeader::kDropsResult) != 0,
                                rowSitesAtPc(pc));
                            if (tailReplacesActivation) {
                                // The boundary's value is this activation's value: the word leaves
                                // the call's slot with the reference the slot held, so the frame's
                                // release has no reference of it to give back
                                // (camel/execute/call_result.h).
                                result = bc->result == 0 ? NullSlot : cur->takeSlot(bc->result);
                                cur->releaseHeldCounts();
                                framePool_.release(cur);
                                activationEnded = true;
                            }
                            break;
                        }
                        if (tailReplacesActivation) {
                            // Read the arguments and the closure before the caller frame goes
                            // back, then start the callee from this same activation.
                            const IndirectSite &site = indirectSiteFor(
                                pc,
                                function,
                                closure,
                                cur,
                                nargs,
                                wargs,
                                bc->result);
                            const IndirectCallValues values =
                                captureIndirectCallValues(site, cur, function);
                            // The target frame's counted formals take their references before
                            // this frame goes back, so the count of a value the call passes never
                            // passes through zero on its way to the target
                            // (camel/execute/operator_call.h, holdIncomingFormal).
                            if (cur->holdsCounts()) {
                                const auto &tailTargetPlan =
                                    camel::runtime::execPlanAtVersion(*target->frameLayout());
                                for (size_t i = 0; i < site.ports.size(); ++i) {
                                    camel::execute::holdIncomingFormal(
                                        tailTargetPlan,
                                        site.ports[i].dst,
                                        values.ports[i]);
                                }
                                for (size_t i = 0; i < site.closure.size(); ++i) {
                                    camel::execute::holdIncomingFormal(
                                        tailTargetPlan,
                                        site.closure[i].first,
                                        values.closure[i]);
                                }
                            }
                            if (bc->result != 0) {
                                cur->set(bc->result, NullSlot);
                            }
                            cur->releaseHeldCounts();
                            framePool_.release(cur);
                            Frame *callee = framePool_.acquire(target->frameLayout());
                            fillIndirectCallFrameFromValues(site, callee, function, values);
                            cur                    = callee;
                            const JitEntryFn entry = jitFnOf(target);
                            const bool framedEntry = entry != nullptr && fastVmJitFramedOf(target);
                            if (auto value = startCallee(target, callee, entry, framedEntry)) {
                                result          = *value;
                                activationEnded = true;
                            }
                            break;
                        }
                        const uint32_t callCount = noteIndirectCall(target);
                        requireNestedCallRoom(cur);
                        Frame *callee = framePool_.acquire(target->frameLayout());
                        populateIndirectCallFrame(cur, callee, function, nargs, wargs, bc->result);
                        const auto &targetPlan =
                            camel::runtime::execPlanAtVersion(*callee->frameLayout());
                        if (const auto sites = rowSitesAtPc(pc); !sites.empty()) {
                            const RowSite &site = sites.front();
                            camel::execute::prepareCallFrameAtPosition(
                                camel::execute::planOf(*cur),
                                cur,
                                site.position,
                                site.scope,
                                targetPlan,
                                callee);
                        }
                        ++nestedCalls_;
                        slot_t value = NullSlot;
                        try {
                            value =
                                invokeCallOrJit(targetEntryPc, target, callee, jitCtx, callCount);
                        } catch (const camel::execute::PropagatedFault &passed) {
                            // The callee ran nested and ended with a fault: this activation's own
                            // call node takes it, as the interpreter's inner handler records a
                            // callee's fault at the node whose bytecode threw, and its remaining
                            // bytecodes run on in the interpreter.
                            --nestedCalls_;
                            size_t nodeEnd = 0;
                            camel::runtime::gc_node_ref_t callNode =
                                camel::runtime::kInvalidNodeRef;
                            GUARD(
                                jitFaultNodeAtPc(cur, pc, nodeEnd, callNode),
                                "A faulted callee returned to a bytecode that is not a node of its "
                                "caller.");
                            camel::execute::recordFrameFault(
                                *cur,
                                passed.fault,
                                passed.site,
                                callNode);
                            continueFaulted(cur, nodeEnd);
                            if (endedWithValue) {
                                if (auto value = deliverActivationReturn(endedValue)) {
                                    return *value;
                                }
                            }
                            break;
                        }
                        --nestedCalls_;
                        const slot_t settled = camel::execute::finishCallResult(
                            value,
                            (bc->flags & BytecodeHeader::kDropsResult) != 0,
                            cur);
                        cur->set(bc->result, settled);
                        // The rows the plan has at this call's position, the same ones
                        // gotovm.cpp's `label_CALL` runs (camel/execute/operator_call.h,
                        // `runNode`).
                        (void)camel::execute::runNode(
                            rowSiteAtPc(*cur, pc),
                            [&] { return settled; },
                            false);
                    }
                    break;
                }
                default:
                    throw std::runtime_error(
                        "Unknown exit kind of framed JIT code.: the dispatch reached a case no "
                        "handler covers");
                }
            }
            if (!activationEnded) {
                continue;
            }
            // `result` is the value of an activation whose frame is released.
            if (auto value = deliverActivationReturn(result)) {
                return *value;
            }
        }
    } catch (const camel::execute::LimitStop &) {
        // A limit of the run was met in the code this driver runs (the count, the native stack)
        // or in a call it made: the fault is reported at the instruction the code was at when the
        // call was refused; the driver's frames give back and the stop leaves as its caller's
        // return, or as the report at the entry.
        if (limitFault_) {
            reportLimitFault(cur, pc);
        }
        releaseDriverFrames();
        if (rootActivation) {
            throwLimitReport();
        }
        throw;
    } catch (const camel::execute::PropagatedFault &passed) {
        releaseDriverFrames();
        // The activation the driver's root ended in handed its fault on: when that root is the
        // activation the run (or the host entry, for a hosted pass) entered, the run (or the host)
        // answers for it as it answers for the interpreter's entry activation (gotovm.cpp,
        // `handleFaultedReturn`). A driver entered for a callee hands the fault back to its
        // caller's call node.
        if (hostImage_ != nullptr && rootActivation) {
            throw camel::execute::describeFrameFault(
                *context_,
                camel::core::error::ActivatedFault{passed.fault, passed.site});
        }
        if (rootActivation) {
            throw camel::core::error::reportRuntimeFault(*context_, passed.fault, passed.site);
        }
        throw;
    } catch (const camel::core::error::Diagnostic &diagnostic) {
        releaseDriverFrames();
        // A fault boundary at the exit of the activation the driver was entered for answers with
        // the error value of its exit, as the interpreter's `handleFaultedReturn` does; any other
        // diagnostic was recorded where it was raised and leaves as it is.
        if (rootActivation && camel::core::error::isIsolatedFault(diagnostic)) {
            return camel::execute::faultToExitError(diagnostic);
        }
        throw;
    } catch (...) {
        releaseDriverFrames();
        try {
            throw;
        } catch (const RuntimeFault &fault) {
            throw reportRuntimeFault(
                *context_,
                fault,
                makePcExecutionSite(context_->sourceContext(), cur, pc));
        }
    }
}

camel::runtime::GCGraph *FastVMSchedPass::jitFnToGraph(JitEntryFn fn) const {
    std::lock_guard lock(jitCache_->mutex);
    auto it = jitCache_->byFn.find(fn);
    return it != jitCache_->byFn.end() ? it->second : nullptr;
}

size_t FastVMSchedPass::jitEntryCount() const {
    std::lock_guard lock(jitCache_->mutex);
    return jitCache_->byFn.size();
}

void FastVMSchedPass::attachJitEntry(camel::runtime::GCGraph *graph, JitEntryFn fn) {
    if (!graph || !fn) {
        return;
    }
    {
        std::lock_guard lock(jitCache_->mutex);
        jitCache_->byFn[fn] = graph;
    }
    // The entry names the version: the lease of its bytecode range clears the entry when the
    // collector frees the version. The hook holds the cache weakly, as the version may outlive
    // the pass (and, with it, the cache it names). The lease is the active entry's: a caller that
    // attaches code has just selected the entry that code was made for.
    camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*graph);
    if (!state.hasEntries()) {
        return;
    }
    auto *lease = static_cast<CodeLease *>(state.active().codeLease.get());
    if (lease == nullptr) {
        return;
    }
    const std::weak_ptr<JitGraphCache> cache = jitCache_;
    lease->onRelease.push_back([cache, fn] {
        if (const auto alive = cache.lock()) {
            alive->forget(fn);
        }
    });
}

JitEntryFn FastVMSchedPass::jitFnOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitEntryOf(graph) : nullptr;
}

void FastVMSchedPass::setJitFnOf(camel::runtime::GCGraph *graph, JitEntryFn fn) {
    if (graph) {
        setFastVmJitEntryOf(graph, fn);
    }
}

bool FastVMSchedPass::jitCompileFailedOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitCompileFailedOf(graph) : false;
}

void FastVMSchedPass::setJitCompileFailedOf(
    camel::runtime::GCGraph *graph, bool failed, bool resetReport) {
    if (!graph) {
        return;
    }
    setFastVmJitCompileFailedOf(graph, failed);
    if (resetReport) {
        setFastVmJitFailureReportedOf(graph, false);
    }
}

bool FastVMSchedPass::jitFailureReportedOf(camel::runtime::GCGraph *graph) const {
    return graph ? fastVmJitFailureReportedOf(graph) : false;
}

void FastVMSchedPass::setJitFailureReportedOf(camel::runtime::GCGraph *graph, bool reported) {
    if (graph) {
        setFastVmJitFailureReportedOf(graph, reported);
    }
}

bool FastVMSchedPass::hasJitCodeFor(const camel::runtime::GCGraph *graph) const {
    if (graph == nullptr) {
        return false;
    }
    // The entry a version carries is the one its own compilation attached; a version the back end
    // refused carries none, and saying so here keeps a caller from reading a stale entry as code.
    auto *version = const_cast<camel::runtime::GCGraph *>(graph);
    return jitFnOf(version) != nullptr && !jitCompileFailedOf(version);
}

void FastVMSchedPass::prepareJitBackend() {
#if ENABLE_FASTVM_JIT
    if (jitBackend_ == nullptr) {
        jitBackend_ = createBackend();
    }
#endif
}

bool FastVMSchedPass::ensureJitCodeFor(
    camel::runtime::GCGraph *graph, FastVMSchedPass::JitRefusal *why) {
    if (graph == nullptr) {
        return false;
    }
    // The code generator is the pass's (`jitBackend_`, made by `apply` whenever the build has one),
    // and a build without one answers no here: the caller states that as its refusal, which is the
    // promise a `#jit` function makes. A hosted interpreter does not run `apply`, so it makes the
    // code generator here when an operator asks for a graph's machine code. The policy is
    // deliberately not consulted: what `jit:exec` asks is whether machine code for this graph
    // exists, and `std::fvm` -- the arm a `#jit` program is measured on -- has the same code
    // generator as `std::jit`, it only compiles no call sites of its own.
    prepareJitBackend();
    if (jitBackend_ == nullptr) {
        return false;
    }
    if (hasJitCodeFor(graph)) {
        return true;
    }
    // The version's own entry pc, and the pass's one on-demand compile: the tier policy decides
    // when a version is compiled on its own, and a caller that must not run interpreted decides
    // instead. The refusal is read after the attempt, so the caller learns it before anything runs.
    compileAndCacheGraph(graph, graphEntryPc(graph, fastVmActiveProgram(graph)));
    if (!hasJitCodeFor(graph) && why != nullptr) {
        std::lock_guard lock(jitCacheMutex_);
        const auto found = jitRefusals_.find(graph);
        if (found != jitRefusals_.end()) {
            *why = found->second;
        }
    }
    return hasJitCodeFor(graph);
}

bool FastVMSchedPass::tryDirectFramelessCall(Bytecode &bc, Frame *frame, void *jitCtx) {
    // The entry and the shape of the code, from the call's own bytecode, as the driver reads them.
    auto *fn = reinterpret_cast<JitEntryFn>(getFuncExtraFn(&bc));
    // A call whose callee writes no captured variables is the only one a frameless direct call
    // suits, and a call hands on its callee value alone now (a FUNC node carries no write mask):
    // nothing of what the callee writes travels beside that value.
    if (fn == nullptr || getFuncExtraFramed(&bc)) {
        return false;
    }
    camel::runtime::GCGraph *target = getFuncExtraRuntimeGraph(&bc);
    if (target == nullptr || !target->hasFrameLayout()) {
        return false;
    }
    constexpr size_t kMaxSlots = 64;
    const size_t slotCount     = target->runtimeDataType()->size();
    if (slotCount > kMaxSlots) {
        return false;
    }
    const data_arr_t sources = bc.directCallSrcArgs();
    const data_arr_t targets = bc.directCallDstSlots();
    if (sources.size() != targets.size()) {
        return false;
    }
    slot_t block[kMaxSlots];
    block[0] = NullSlot; // the frame pointer slot: frameless code never reads it
    for (size_t i = 0; i < sources.size(); ++i) {
        block[targets[i]] = frame->get<slot_t>(sources[i]);
    }
    // The caller's call position: its rows run after the callee returns, the way the interpreter
    // runs them where the call's value is born.
    const size_t callPc = static_cast<size_t>(&bc - bytecodes_.data());
    auto *jc          = static_cast<JitContext *>(jitCtx);
    const size_t room = maxRecursionDepth_ + camel::execute::kEntryCalls;
    jc->depthBudget   = room - std::min(chainOpenCalls(), room);
    jc->stackLimit    = camel::execute::nativeStackFloor();
    // No safepoint may be reached until the compiled code returns (see mm::detail).
    camel::core::mm::detail::nativeCodeDepth.fetch_add(1, std::memory_order_relaxed);
    const slot_t result = fn(block, jitCtx);
    camel::core::mm::detail::nativeCodeDepth.fetch_sub(1, std::memory_order_relaxed);
    if (jc->faultKind != 0) [[unlikely]] {
        // The callee's code reported a fault, kept at the callee's own bytecode in the callee's
        // graph: the place it was raised. The caller's call node takes it as it takes the fault
        // of a callee the interpreter ran (gotovm.cpp, `handleFaultedReturn`): the fault keeps the
        // place it was raised in, and the caller's remaining nodes run on. The caller is compiled
        // code, so the handed fault waits in the JitContext for the driver: a fault a node takes,
        // or the diagnostic of one that ends the activation at once (a limit of the run, a
        // reported diagnostic, memory).
        const auto kind          = static_cast<x64::JitFaultKind>(jc->faultKind);
        const size_t calleePc    = jc->faultPc;
        ExecutionSite calleeSite = camel::core::error::makeGraphExecutionSite(
            context_->sourceContext(),
            target,
            stackDepth_ + nestedCalls_);
        calleeSite.kind = camel::core::error::ExecutionSiteKind::JitPc;
        calleeSite.pc   = calleePc;
        if (auto sourceContext = context_->sourceContext()) {
            calleeSite.cachedOrigin = sourceContext->debugMap().pcOrigin(target->id(), calleePc);
        }
        std::exception_ptr handed;
        if (kind == x64::JitFaultKind::PendingException) {
            // What a helper of the callee caught at its bytecode: a fault a callee of it handed
            // up, the callee's own node fault, a diagnostic, or a failure of memory.
            const std::exception_ptr pending = jc->pending;
            try {
                std::rethrow_exception(pending);
            } catch (const camel::execute::PropagatedFault &passed) {
                handed = std::make_exception_ptr(
                    camel::execute::PropagatedFault(passed.fault, passed.site));
            } catch (const RuntimeFault &fault) {
                handed =
                    camel::core::error::isIsolatableFault(fault.diag())
                        ? std::make_exception_ptr(
                              camel::execute::PropagatedFault(fault, calleeSite))
                        : std::make_exception_ptr(
                              camel::core::error::reportRuntimeFault(*context_, fault, calleeSite));
            } catch (...) {
                handed = pending;
            }
        } else if (kind == x64::JitFaultKind::DivisionByZero) {
            handed = std::make_exception_ptr(
                camel::execute::PropagatedFault(
                    RuntimeFault::make(RuntimeDiag::DivisionByZero),
                    calleeSite));
        } else {
            const RuntimeFault fault = jitFaultOfKind(
                kind,
                target->name(),
                maxRecursionDepth_,
                jc->depthBudget,
                nestedCalls_);
            handed = std::make_exception_ptr(
                camel::core::error::reportRuntimeFault(*context_, fault, calleeSite));
        }
        jc->pending   = handed;
        jc->faultKind = static_cast<uint32_t>(x64::JitFaultKind::PendingException);
        jc->faultPc   = static_cast<uint32_t>(callPc);
        return true;
    }
    const slot_t settled = camel::execute::finishCallResult(
        result,
        (bc.flags & BytecodeHeader::kDropsResult) != 0,
        frame);
    frame->set(bc.result, settled);
    // The rows at the call's position run where the call's value is born, as they do when the
    // driver or the interpreter returns from a callee (camel/execute/operator_call.h, `runNode`).
    (void)camel::execute::runNode(rowSiteAtPc(*frame, callPc), [&] { return settled; }, false);
    return true;
}

void FastVMSchedPass::compileTaggedGraphs() {
    // The graphs `jit:exec` names, in the order the program's graphs were linked, each once. The
    // function value of the call is the operator's `with` 0, a constant of the graph that holds it
    // (compile_pass.cpp writes it so).
    std::vector<camel::runtime::GCGraph *> tagged;
    std::unordered_set<camel::runtime::GCGraph *> seen;
    for (const auto &[holder, entryPc] : offsetMap_) {
        (void)entryPc;
        if (holder == nullptr || !holder->hasNodePayload()) {
            continue;
        }
        for (auto it = holder->nodes().begin(); it != holder->nodes().end(); ++it) {
            const camel::runtime::GCNode *node = *it;
            if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Oper) {
                continue;
            }
            const auto *body = holder->nodeBodyAs<camel::runtime::GCOperBody>(it.ref());
            if (body == nullptr || body->uri() != "jit:exec") {
                continue;
            }
            const auto with = holder->withInputsOf(it.ref());
            if (with.empty()) {
                continue;
            }
            const camel::runtime::GCNode *value = holder->node(with.front());
            if (value == nullptr || value->kind != camel::runtime::GCNodeKind::Data ||
                value->dataIndex >= 0 || holder->staticArea() == nullptr) {
                continue;
            }
            auto *function = camel::core::rtdata::fromSlot<::Function *>(
                holder->staticArea()->get<slot_t>(static_cast<size_t>(-value->dataIndex)));
            if (function != nullptr && function->graph() != nullptr &&
                seen.insert(function->graph()).second) {
                tagged.push_back(function->graph());
            }
        }
    }
    for (camel::runtime::GCGraph *graph : tagged) {
        // A graph the code generator declines is warned about by the compile itself, and its calls
        // run the original graph (`jit:exec`): nothing is refused here.
        (void)ensureJitCodeFor(graph, nullptr);
    }
}

std::optional<FastVMSchedPass::JitRefusal>
FastVMSchedPass::jitRefusalOf(camel::runtime::GCGraph *graph) const {
    if (graph == nullptr) {
        return std::nullopt;
    }
    std::lock_guard lock(jitCacheMutex_);
    const auto found = jitRefusals_.find(graph);
    if (found == jitRefusals_.end()) {
        return std::nullopt;
    }
    return found->second;
}

bool FastVMSchedPass::callsAcrossFaultBoundary(const camel::runtime::GCGraph *graph) const {
    if (graph == nullptr) {
        return false;
    }
    const camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*graph);
    const camel::runtime::Program *entryProgram =
        state.hasEntries() ? state.active().program : nullptr;
    const camel::runtime::Program *closure =
        entryProgram != nullptr &&
                camel::core::mm::graphSpace().isAllocated(
                    const_cast<camel::runtime::Program *>(entryProgram)) &&
                entryProgram->contains(graph)
            ? entryProgram
            : programs_.main();
    if (closure == nullptr) {
        return false;
    }
    const camel::runtime::Program &program = *closure;
    // The graphs this one names: a `try` block is a graph of its own, named by the node that
    // applies it, and its exit is where the fault becomes a value.
    for (const camel::runtime::GCGraph *ref : graph->refs()) {
        if (ref != nullptr &&
            ref->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
            return true;
        }
    }
    if (!graph->hasNodePayload()) {
        return false;
    }
    const camel::runtime::EnvTable *table = program.enclosingTable(*graph);
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const camel::runtime::GCGraph *callee = program.calleeOf(table, *graph, it.ref());
        if (callee != nullptr &&
            callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
            return true;
        }
    }
    return false;
}

#endif

size_t FastVMSchedPass::graphLengthOf(camel::runtime::GCGraph *graph) const {
    return fastVmGraphLengthOf(graph).value_or(0);
}

#if ENABLE_FASTVM_JIT
CompilationUnit FastVMSchedPass::jitUnitFor(
    camel::runtime::GCGraph *graph, size_t entryPc, const CompilationDebugOptions *debug) const {
    return CompilationUnit{
        .runtimeGraph      = graph,
        .bytecodes         = std::span<const Bytecode>(bytecodes_.data(), bytecodeCount()),
        .entryPc           = entryPc,
        .graphLength       = fastVmGraphLengthOf(graph).value_or(0),
        .safepointFlagAddr = &camel::core::mm::detail::autoSpaceSafepointSlowPath,
        .pcRowSites = hostImage_ != nullptr ? std::span<const PcRowSites>(hostImage_->pcRowSites())
                                            : std::span<const PcRowSites>(ownPcRowSites_),
        .rowSites   = hostImage_ != nullptr ? std::span<const RowSite>(hostImage_->rowSites())
                                            : std::span<const RowSite>(ownRowSites_),
        .debug      = debug,
    };
}

void FastVMSchedPass::compileAndCacheGraph(camel::runtime::GCGraph *graph, size_t entryPc) {
    if (!graph) {
        return;
    }
    // The caller hand the code range it wants compiled; select the entry that owns it so the JIT
    // cache, flags and lease written below are that entry's.
    fastVmSelectEntryAtPc(graph, entryPc);
    // One compile of this pass at a time (`jitCompileMutex_`): the code pages and page table of
    // its backend, the version's entry and the extra words a compile writes on the bytecode are
    // placed under this lock, so two threads that meet the same graph compile it once, and the
    // thread that reads what was published reads it whole. The backend and the bytecode are the
    // pass's, so a compile in another context, with a pass of its own, does not wait here.
    std::lock_guard compileLock(jitCompileMutex_);
    std::lock_guard lock(jitCacheMutex_);
    if (jitFnOf(graph) || jitCompileFailedOf(graph)) {
        return;
    }
    // A fault boundary is opened where the interpreter's CALL arm opens it: the callee runs in an
    // activation of its own, and a fault it raises comes back as the failed form of the result.
    // Compiled code calls its callees directly and has no such arm, so neither the graph that is a
    // boundary nor the graph that calls one is compiled: both run in the interpreter, where the
    // boundary is. `try` therefore does not reach the JIT, which is the same trade the interpreted
    // boundary already makes.
    const bool isBoundary =
        graph->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    if (isBoundary || callsAcrossFaultBoundary(graph)) {
        JitRefusal refusal{.function = graph->name()};
        refusal.reason = isBoundary ? "it is a fault boundary itself"
                                    : "it calls a graph whose exit turns faults into errors";
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_INFO_S("JIT", "JIT declined graph '{}': {}", graph->name(), refusal.reason);
            setJitFailureReportedOf(graph, true);
        }
        jitRefusals_[graph] = std::move(refusal);
        return;
    }
    // A graph that hands a stream out as its own result is not compiled: the recipe is what the
    // caller receives, and the rounds it names run in the frame an activity holds (
    // docs/internals/exec-relation.cn.md 9, the back ends). Interpreted, the graph runs the same
    // rounds at the same positions. A graph that holds a delivering loop and consumes its stream
    // itself compiles: its LBEG asks the runtime helper for the recipe and jumps past the loop, and
    // a graph that only consumes a stream pulls the activity through the runtime call the
    // interpreter's loop events make.
    if (graphHandsOutStream(graph)) {
        if constexpr (camel::profile::kProfile) {
            ++jitStreamRefusals_;
        }
        JitRefusal refusal{.function = graph->name()};
        refusal.reason = "its result is a stream";
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_INFO_S("JIT", "JIT declined graph '{}': {}", graph->name(), refusal.reason);
            setJitFailureReportedOf(graph, true);
        }
        jitRefusals_[graph] = std::move(refusal);
        return;
    }
    // The machine code of one graph, as two readings of the same interval: a phase of the run
    // (`--time-phases`: "jit", detail the graph, nested in the pass that made it) and the span the
    // profile report counts (`jit:compile`, profile builds only, behind CAMEL_PROFILE). Taken
    // after the cache check, so a graph that already has its code is not a compile.
    const std::string codegenName(graph->name());
    const camel::utils::phase::Scope codegenPhase("jit", codegenName);
    const camel::profile::PhaseScope codegenSpan("jit:compile");
    GUARD(
        graph->hasFrameLayout(),
        std::format("Graph '{}' has no finalized frame layout.", graph->name()));

    CompilationDebugOptions debugOptions{
        .enableDebugTrace = enableJitTraceMir_,
    };
    const CompilationUnit unit =
        jitUnitFor(graph, entryPc, enableJitTraceMir_ ? &debugOptions : nullptr);
    std::string failureReason;
    auto compiled = jitBackend_->compile(unit, &failureReason);
    if (!compiled) {
        setJitCompileFailedOf(graph, true);
        // The refusal is kept where a report can read it, keyed by the version this graph is: the
        // function is the graph's, and the operator is the one the back end would not compile --
        // which it names only when the blocker is an operator bytecode. A compiler that fails after
        // the blocker scan (register allocation) names none, and the reading says so by leaving it
        // empty instead of guessing the operator of a node.
        JitRefusal refusal{.function = graph->name()};
        const auto blockers = jitBackend_->blockers(unit);
        if (!blockers.empty()) {
            const auto &first = blockers.front();
            refusal.reason    = first.text;
            refusal.pc        = first.pc;
            if (first.kind == "OPER" && first.pc < bytecodeCount()) {
                refusal.rejectedOperator =
                    context_->execMgr().getNameOfAnOperator(bytecodes_[first.pc].extra()->func);
            }
        } else {
            refusal.reason = failureReason.empty() ? "unknown failure" : failureReason;
        }
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_WARN_S(
                "JIT",
                "OnDemand compile skipped for graph '{}' (function '{}'){}: {}",
                graph->name(),
                refusal.function,
                refusal.rejectedOperator.empty()
                    ? std::string("; the back end named no operator")
                    : std::format("; the back end refuses operator '{}'", refusal.rejectedOperator),
                refusal.reason);
            setJitFailureReportedOf(graph, true);
        }
        jitRefusals_[graph] = std::move(refusal);
        return;
    }
    // Hex dump of generated machine code (only when Info for "JIT" would emit; avoids work when
    // off)
    if (Logger::ShouldEmit(LogLevel::Info, "JIT")) {
        if (!compiled->code.empty()) {
            const uint8_t *p              = compiled->code.data();
            const size_t size             = compiled->code.size();
            constexpr size_t bytesPerLine = 16;
            CAMEL_LOG_INFO_S(
                "JIT",
                "JIT executed code for graph '{}' ({} bytes, pc {} length {}):",
                graph->name(),
                size,
                entryPc,
                fastVmGraphLengthOf(graph).value_or(0));
            for (size_t i = 0; i < size; i += bytesPerLine) {
                std::string line;
                for (size_t j = 0; j < bytesPerLine && i + j < size; ++j) {
                    char buf[4];
                    snprintf(buf, sizeof(buf), "%02x ", p[i + j]);
                    line += buf;
                }
                CAMEL_LOG_INFO_S("JIT", "  [{:4}] {}", static_cast<unsigned>(i), line);
            }
        }
    }
    const bool framed = compiled->framed;
    auto fn           = jitBackend_->load(std::move(compiled));
    if (fn) {
        setFastVmJitFramedOf(graph, framed);
        setJitFnOf(graph, fn);
        attachJitEntry(graph, fn);
        statsNoteCompiled(entryPc);
        setJitCompileFailedOf(graph, false);
        setJitFailureReportedOf(graph, false);
        for (size_t pc = 0; pc < bytecodeCount();) {
            Bytecode &bc = bytecodes_[pc];
            if (bc.opcode == OpCode::FUNC || bc.opcode == OpCode::TAIL) {
                if (getFuncExtraFn(&bc) == nullptr && getFuncExtraRuntimeGraph(&bc) == graph &&
                    getFuncExtraTargetPc(&bc) == entryPc) {
                    // The entry and the shape of the code it enters, together: the driver of framed
                    // code reads both from the call's own bytecode (bytecode.h,
                    // `getFuncExtraFramed`) rather than asking the graph's version state at every
                    // call -- a plan read from the fact store plus a locked table, three times per
                    // call on a workload that calls once per iteration. The shape goes in first and
                    // the entry second, both with release: a call site on another thread that reads
                    // the entry sees the shape it belongs to, and one that reads before this patch
                    // still finds no entry and runs the call in the interpreter.
                    setFuncExtraFramed(&bc, framed);
                    setFuncExtraFn(&bc, reinterpret_cast<void *>(fn));
                }
            }
            pc += bc.opsize;
        }
        // What the rounds of the graph's loops became: native code where the shape allowed it,
        // the loop helpers where it did not (and why). The statistics carry the same detail.
        std::string loopSummary;
        {
            std::vector<std::pair<std::string, size_t>> byDetail;
            for (const auto &construct : jitBackend_->runtimeConstructs(unit)) {
                if (construct.kind != "LOOP")
                    continue;
                auto it = std::find_if(byDetail.begin(), byDetail.end(), [&](const auto &entry) {
                    return entry.first == construct.detail;
                });
                if (it == byDetail.end())
                    byDetail.emplace_back(construct.detail, 1);
                else
                    ++it->second;
            }
            for (const auto &[detail, count] : byDetail) {
                if (!loopSummary.empty())
                    loopSummary += ", ";
                loopSummary += detail == "native" ? "native rounds" : detail;
                if (count > 1)
                    loopSummary += std::format(" ({} loops)", count);
            }
        }
        CAMEL_LOG_INFO_S(
            "JIT",
            "OnDemand: compiled & cached graph '{}' as {} code{}",
            graph->name(),
            framed ? "framed" : "frameless",
            loopSummary.empty() ? std::string() : "; loop rounds: " + loopSummary);
    } else {
        setJitCompileFailedOf(graph, true);
        if (!jitFailureReportedOf(graph)) {
            CAMEL_LOG_WARN_S("JIT", "OnDemand compile load failed for graph '{}'.", graph->name());
            setJitFailureReportedOf(graph, true);
        }
    }
}

Bytecode *FastVMSchedPass::materializeCallTarget(size_t pc, Bytecode *bc) {
    if (!bc || getFuncExtraFn(bc) != nullptr) {
        return bc;
    }
    if (!jitEnabled()) {
        return bc;
    }
    auto *runtimeTarget = getFuncExtraRuntimeGraph(bc);
    GUARD(runtimeTarget != nullptr, "FastVM direct call target is not materialized.");
    if (jitCompileFailedOf(runtimeTarget)) {
        return bc;
    }
    size_t targetPc = getFuncExtraTargetPc(bc);
    uint32_t count  = incFuncExtraCount(bc);
    if (tierPolicy_.shouldJit(count, graphHasLoopRegions(runtimeTarget))) {
        compileAndCacheGraph(runtimeTarget, targetPc);
        return &bytecodes_[pc];
    }
    return bc;
}

#endif // ENABLE_FASTVM_JIT

// The four functions below are the interpreter's own: a build without the JIT needs them too.
const camel::runtime::Program *
FastVMSchedPass::faultProgramFor(const camel::runtime::GCGraph *faultGraph) const {
    if (faultGraph == nullptr) {
        return nullptr;
    }
    const auto *hostProgram = hostImage_ != nullptr ? hostImage_->program() : nullptr;
    // A hosted interpreter of an image that takes no run-time graphs has no run of its own; the
    // image names the program its graphs belong to. A registered run answers by the closure the
    // graph's active entry was made for, else by the run's own closure.
    if (hostProgram != nullptr && !programs_.hasRunFor(hostProgram)) {
        return hostProgram;
    }
    if (const camel::runtime::Program *active =
            fastVmActiveProgram(const_cast<camel::runtime::GCGraph *>(faultGraph));
        active != nullptr) {
        return active;
    }
    return programs_.main();
}

slot_t FastVMSchedPass::call(size_t pc, Frame *rootFrame, bool rootActivation) {
    // With an execution observer (a debugger) installed, the activation is reported and runs
    // on the loop that has the observer's hooks (inspectvm.cpp). One load of a pointer per
    // nested activation otherwise; the loop of a normal run has no hook at all.
    if (camel::execute::executionObserver() != nullptr) [[unlikely]] {
        camel::execute::ActivationScope observedActivation;
        CallResult inspected = callBorrowedInspected(pc, rootFrame, rootActivation);
        if (limitStop_) [[unlikely]] {
            // The stop's frames and loops were given back by the loop that caught it.
            leaveLimitStop(rootActivation);
        }
        if (inspected.rootFrame) {
            fastVmFrameReturns(inspected.rootFrame);
            inspected.rootFrame->releaseHeldCounts(true);
            framePool_.release(inspected.rootFrame);
        }
        return inspected.result;
    }
    CallResult result = callBorrowed(pc, rootFrame, nullptr, rootActivation);
    if (limitStop_) [[unlikely]] {
        // A limit of the run stopped this activation: its frames and loops are given back and the
        // report is made. At the entry the report is thrown here, once; under another activation
        // the marker goes up, and that activation's call-return sees the same stop.
        leaveLimitStop(rootActivation);
    }
#if ENABLE_FASTVM_JIT
    if (result.tailFn != nullptr) {
        // The interpreted activation ended in a tail call of compiled code (it has returned
        // from the native stack by now): the code runs as this activation, so a fault that ends
        // it answers where the interpreted activation's own would (rootActivation).
        return invokeOwnedJitFrame(
            reinterpret_cast<JitEntryFn>(result.tailFn),
            result.rootFrame,
            currentJitCtx_,
            rootActivation);
    }
#endif
    if (result.rootFrame) {
        fastVmFrameReturns(result.rootFrame);
        result.rootFrame->releaseHeldCounts(true);
        framePool_.release(result.rootFrame);
    }
    return result.result;
}

HigherOrderCallSite
FastVMSchedPass::higherOrderCallSite(Function *func, const camel::runtime::Program *closure) {
    GUARD(func != nullptr, "Higher-order call target function is null.");
    GUARD(closure != nullptr, "FastVM higher-order call has no closure.");
    auto *runtimeGraph = closure->root();
    GUARD(
        runtimeGraph != nullptr,
        "FastVM higher-order runtime call requires a materialized runtime graph.");
    return {.runtimeGraph = runtimeGraph, .entryPc = graphEntryPc(runtimeGraph, closure)};
}

size_t FastVMSchedPass::graphEntryPc(
    camel::runtime::GCGraph *graph, const camel::runtime::Program *program) {
    GUARD(graph != nullptr, "Runtime graph is null.");
    const camel::runtime::Program *closure = program != nullptr ? program : programs_.main();
    GUARD(closure != nullptr, "FastVM needs the closure that runs this graph.");
    const camel::runtime::Program &resolved = *closure;
    if (hostImage_ != nullptr) {
        // Each program has its own hosted entry for a graph version: a by-name callee in the
        // bytecode is read in the table of the program that is running. Another program's entry
        // is not this call's code.
        if (const auto entry = hostImage_->entryOf(graph, &resolved)) {
            return *entry;
        }
        if (hostImage_->appendAllowed()) {
            // A graph the program made while it runs: the image appends it, and its entry is
            // looked up in the image's own table rather than in process-shared version state.
            std::optional<camel::utils::phase::Scope> firstExecutionPhase;
            if constexpr (camel::profile::kProfile) {
                firstExecutionPhase.emplace("first_execution");
            }
            return hostImage_->appendGraph(context_, resolved, graph);
        }
    }
    // A graph version can be held by more than one program, and a by-name call in it resolves in
    // the table of the program that is running. Each program's bytecode is kept in its own entry;
    // this call uses the entry made for this program's table.
    camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*graph);
    camel::runtime::FastVmCodeEntry *entry    = state.findEntry(&resolved, resolved.envTables());
    if (entry == nullptr || entry->entryPc == 0) [[unlikely]] {
        // The "first execution of a new version" phase: a version that has no entry point has never
        // run, so this call is its first execution, and the phase measures what that first
        // execution costs here -- giving the new version its bytecode (`compileLate`, which also
        // opens `fvm:bytecode`, and is a part of this phase and not a second reading of it). A
        // profile build reports it as the phase `first_execution`; a Release build carries no phase
        // here, so the reader finds the key only in the build that can measure it
        // (`camel/core/build_mode.h`). Nothing about which version runs when changes.
        std::optional<camel::utils::phase::Scope> firstExecutionPhase;
        if constexpr (camel::profile::kProfile) {
            firstExecutionPhase.emplace("first_execution");
        }
        compileLate(graph, &resolved);
        entry = state.findEntry(&resolved, resolved.envTables());
    }
    GUARD(
        entry != nullptr && entry->entryPc != 0,
        "FastVM compiled no entry for the graph and program that asked to run it.");
    state.selectEntry(*entry);
    return static_cast<size_t>(entry->entryPc - 1);
}

uint32_t FastVMSchedPass::noteIndirectCall(camel::runtime::GCGraph *graph) const {
    return incFastVmIndirectCallCountOf(graph);
}

#if ENABLE_FASTVM_JIT

slot_t FastVMSchedPass::invokeCallOrJit(
    size_t pc, camel::runtime::GCGraph *runtimeGraph, Frame *frame, void *jitCtx,
    uint32_t callCount) {
    GUARD(runtimeGraph != nullptr, "FastVM JIT/invoke target runtime graph is null.");
    currentJitCtx_ = jitCtx;
    fastVmSelectEntryAtPc(runtimeGraph, pc);
    JitEntryFn fn  = jitFnOf(runtimeGraph);
    if (fn) {
        EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
            "JIT",
            "invokeCallOrJit: graph '{}' pc={} -> JIT",
            runtimeGraph->name(),
            pc));
        return invokeOwnedJitFrame(fn, frame, jitCtx);
    }
    const bool compileFailed = jitCompileFailedOf(runtimeGraph);
    if (!compileFailed && tierPolicy_.shouldJit(callCount, graphHasLoopRegions(runtimeGraph))) {
        compileAndCacheGraph(runtimeGraph, pc);
        fn = jitFnOf(runtimeGraph);
        if (fn) {
            EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
                "JIT",
                "invokeCallOrJit: graph '{}' pc={} -> JIT (after compile)",
                runtimeGraph->name(),
                pc));
            return invokeOwnedJitFrame(fn, frame, jitCtx);
        }
    }
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "JIT",
        "invokeCallOrJit: graph '{}' pc={} -> interpreter",
        runtimeGraph->name(),
        pc));
    return call(pc, frame);
}
#endif

namespace {

using camel::execute::pathArgument;

FastVMConfig makeDefaultFastVmJitConfig() {
    // The JIT has a code generator for x86-64 only; in a build without it `std::jit` is the
    // bytecode interpreter of `std::fvm`, with the same results. The pass reports that when it
    // runs (RuntimeDiag::JitWithoutCodeGenerator), so the same command line runs on every
    // platform.
    FastVMConfig config{};
    config.jitMode           = FastVMConfig::JitMode::OnDemand;
    config.jitHotThreshold   = 1;
    config.enableJitTraceMir = false;
    return config;
}

} // namespace

/// `std::fvm` is the bytecode VM, and `std::jit` is the same VM with the JIT switched on;
/// `std::jit` is the alias its declaration gives it.
CAMEL_PASS_KERNEL(
    fastVmKernel, "std:fvm",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        FastVMConfig config{};
        config.statsPath    = pathArgument(args, "stats");
        config.reportConfig = args.getBool("config");
        // `counts=true` asks for the plan-reach reading on stderr; the command line asks for it,
        // so the environment does not (design principles 10.3).
        camel::execute::askExecPlanCounts(args.getBool("counts"));
        config.passName = "std::fvm";
        auto pass       = std::make_unique<FastVMSchedPass>(ctx, config);
        pass->setVirtualClock(args.getString("clock") == "virtual");
        return pass;
    });

CAMEL_PASS_KERNEL(
    fastVmJitKernel, "std:jit",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        FastVMConfig config     = makeDefaultFastVmJitConfig();
        config.statsPath        = pathArgument(args, "stats");
        config.reportConfig     = args.getBool("config");
        const int64_t threshold = args.getInt("hot_threshold");
        config.jitHotThreshold  = threshold < 0 ? 0 : static_cast<size_t>(threshold);
        // The same reading `std::fvm` gives, asked for the same way: on the command line.
        camel::execute::askExecPlanCounts(args.getBool("counts"));
        config.passName = "std::jit";
        auto pass       = std::make_unique<FastVMSchedPass>(ctx, config);
        pass->setVirtualClock(args.getString("clock") == "virtual");
        return pass;
    });

namespace camel::execute {

camel::core::error::ExecutionSite makeNodeFaultSite(
    camel::core::context::Context *context, camel::runtime::GCGraph *graph,
    camel::runtime::gc_node_ref_t node, size_t depth) {
    auto sourceContext = context != nullptr ? context->sourceContext() : nullptr;
    camel::core::error::ExecutionSite site =
        camel::core::error::makeGraphExecutionSite(sourceContext, graph, depth);
    site.kind = camel::core::error::ExecutionSiteKind::Node;
    if (graph != nullptr && node != camel::runtime::kInvalidNodeRef) {
        const uint64_t origin = graph->nodeOrigin(node);
        if (origin != 0) {
            site.cachedOrigin = origin;
        }
    }
    return site;
}

} // namespace camel::execute
