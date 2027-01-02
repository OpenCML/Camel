// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Running bytecode on behalf of another scheduler: see hosted.h.

#include "hosted.h"

#include "version_state.h"

#include "camel/core/build_mode.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/execute/loop_frame.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <vector>

using namespace camel::core::context;
using namespace camel::core::error;

namespace {

// Graphs created while a program runs are appended to the image's codes. The interpreter addresses
// them by pointer and a running frame holds one, so the vector must never move: its capacity is
// reserved before any interpreter runs, as an own pass reserves its late bytecode (fastvm.cpp).
constexpr size_t kHostImageBytecodeReserve = size_t{1} << 22; // 4M bytecodes, 64 MiB

// A host image is a new code image: the machine code and code lease an entry held for an earlier
// image name bytecodes this one has replaced. The image publishes its ranges through
// `fastVmPublishBytecodeRange`, which calls this for every range it writes.
void dropHostedMachineCode(camel::runtime::FastVmCodeEntry &entry) {
    std::atomic_ref<uintptr_t>(entry.jitEntry).store(0, std::memory_order_release);
    std::atomic_ref<uintptr_t>(entry.flags).store(0, std::memory_order_release);
    entry.codeLease.reset();
}

} // namespace

FastVmSafepointHook &fastVmSafepointHook() noexcept {
    thread_local FastVmSafepointHook hook;
    return hook;
}

FastVmChainHook &fastVmChainHook() noexcept {
    thread_local FastVmChainHook hook;
    return hook;
}

void fastVmSafepointSlowPath() {
    const FastVmSafepointHook &hook = fastVmSafepointHook();
    if (hook.poll != nullptr) {
        hook.poll(hook.host, "fastvm call boundary");
        return;
    }
    camel::core::mm::autoSpace().safepoint("fastvm call boundary");
}

FastVMHostImage::~FastVMHostImage() {
    if (pcOriginsImage_ == camel::source::kInvalidCodeImageId) {
        return;
    }
    if (auto source = pcOriginsSource_.lock()) {
        source->debugMap().releaseCodeImage(pcOriginsImage_);
    }
    pcOriginsImage_ = camel::source::kInvalidCodeImageId;
    pcOriginsSource_.reset();
}

void FastVMHostImage::build(
    const ctx::context_ptr_t &context, const camel::runtime::Program &program,
    std::span<camel::runtime::GCGraph *const> graphs, bool allowRuntimeGraphs, bool emitWaits) {
    GUARD(codes_.empty() && programs_.empty(), "A host image is built once.");
    const auto &owner = context ? context : program.context();
    GUARD(owner != nullptr, "A host image is built for a program in a context.");
    program_       = camel::runtime::ProgramHold(*owner, &program);
    appendAllowed_ = allowRuntimeGraphs;
    emitWaits_     = emitWaits;
    if (graphs.empty()) {
        if (appendAllowed_) {
            codes_.reserve(kHostImageBytecodeReserve);
        }
        runBaselineRevision_ = camel::runtime::GCGraph::latestRevision();
        return;
    }
    // The rows of the ranges the compile lays out are published under an image of the debug map
    // opened here. The image is released with the host image; appendGraph() publishes under the
    // same image, and no range of a host image is reclaimed while the image stands.
    if (context) {
        if (auto source = context->sourceContext()) {
            pcOriginsSource_ = source;
            pcOriginsImage_  = source->debugMap().openCodeImage();
        }
    }
    // The one request that asks for the chain instructions: this compile is done for the parallel
    // scheduler, whose idle threads are the only ones that can take a chain. std::fvm and std::jit
    // ask through compileStrategyNamed and leave the question alone.
    CompileStrategy request = kCompileStrategy;
    request.emitForkPoints  = true;
    request.emitWaits       = emitWaits_;
    auto linked             = compileAndLinkGraphs(
        context,
        program,
        graphs,
        request,
        [](camel::runtime::GCGraph *) { return std::optional<size_t>{}; },
        0,
        pcOriginsImage_);
    codes_      = std::move(linked.codes);
    graphs_     = std::move(linked.graphs);
    pcRowSites_ = std::move(linked.pcRowSites);
    rowSites_   = std::move(linked.rowSites);
    // This program's entries are the build's; another program's are appended when a function
    // value names it at run time.
    auto built     = std::make_unique<ProgramBytecode>();
    built->program = camel::runtime::ProgramHold(*owner, &program);
    built->entries = std::move(linked.offsetMap);
    built->loopPcs = std::move(linked.loopPcs);
    programs_.push_back(std::move(built));
    // The image's bytecodes are a code image of their own, not the pass's own vector: publish
    // the ranges in the version state a JIT compile reads (`entryPc`, `graphLength`), the same
    // words `apply` publishes for an own image. The compiler table the compile also writes
    // (countedEntryPc, anchors) was made by compileAndLinkGraphs; without these two words the
    // JIT sees a graph of length zero and refuses it.
    // The image is built once, before any interpreter over it runs (hosted.h); a new image is new
    // bytecode, so the code and lease an entry held for an earlier image are dropped here.
    {
        const std::uint64_t epoch = camel::runtime::environmentTableEpoch();
        for (const BytecodeIndex &range : graphs_) {
            if (range.runtimeGraph == nullptr) {
                continue;
            }
            camel::runtime::FastVmVersionState &state =
                camel::runtime::fastVmStateOf(*range.runtimeGraph);
            camel::runtime::fastVmPublishBytecodeRange(
                state,
                program,
                program.envTables(),
                epoch,
                range.offset,
                range.length,
                true,
                dropHostedMachineCode);
        }
    }
    if (appendAllowed_) {
        // Reserve before any interpreter runs: appending only inserts at the end, and the vector's
        // storage must stay where it is while frames hold pcs into it. The row-site arrays the
        // same readers read are reserved the same way.
        codes_.reserve(std::max(kHostImageBytecodeReserve, codes_.size() * 4));
        pcRowSites_.reserve(std::max(kHostImageBytecodeReserve, pcRowSites_.size() * 4));
        rowSites_.reserve(std::max(kHostImageBytecodeReserve, rowSites_.size() * 8));
    }
    codeCount_.store(codes_.size(), std::memory_order_release);
    // Every graph version made before this moment existed before the run: a version appended at
    // run time is one made after it. The image is built before any interpreter over it runs.
    runBaselineRevision_ = camel::runtime::GCGraph::latestRevision();
}

std::optional<size_t> FastVMHostImage::entryOf(const camel::runtime::GCGraph *graph) const {
    return entryOf(graph, program_.get());
}

std::optional<size_t> FastVMHostImage::entryOf(
    const camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const {
    std::shared_lock lock(tableMutex_);
    const ProgramBytecode *bytecode = bytecodeOf(program);
    if (bytecode == nullptr) {
        return std::nullopt;
    }
    const auto it = bytecode->entries.find(const_cast<camel::runtime::GCGraph *>(graph));
    return it == bytecode->entries.end() ? std::nullopt : std::optional<size_t>{it->second};
}

std::optional<FastVMHostImage::PcProgram>
FastVMHostImage::programAtPc(const camel::runtime::GCGraph *graph, size_t pc) const {
    if (graph == nullptr) {
        return std::nullopt;
    }
    // The ranges are in layout order and start where the previous one ends, so the last range
    // with a start at or before the pc is the only one that can hold it; a range of no length
    // holds no pc and is passed over.
    auto it = std::upper_bound(
        graphs_.begin(),
        graphs_.end(),
        pc,
        [](size_t value, const BytecodeIndex &range) { return value < range.offset; });
    while (it != graphs_.begin()) {
        --it;
        if (it->length == 0) {
            continue;
        }
        if (it->runtimeGraph != graph || pc >= it->offset + it->length) {
            return std::nullopt;
        }
        for (const auto &record : programs_) {
            const auto entry = record->entries.find(const_cast<camel::runtime::GCGraph *>(graph));
            if (entry != record->entries.end() && entry->second == it->offset) {
                return PcProgram{it->offset, record->program.get()};
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

const camel::runtime::FastVmCodeEntry *
FastVMHostImage::compileEntryAtPc(const camel::runtime::GCGraph *graph, size_t pc) const {
    std::shared_lock lock(tableMutex_);
    const auto owner = programAtPc(graph, pc);
    if (!owner) {
        return nullptr;
    }
    const auto &state = camel::runtime::fastVmStateOf(*graph);
    const camel::runtime::FastVmCodeEntry *found = nullptr;
    state.forEachEntry([&](const camel::runtime::FastVmCodeEntry &entry) {
        if (found == nullptr && entry.ready.load(std::memory_order_acquire) &&
            entry.program == owner->program && entry.countedEntryPc == owner->start &&
            entry.tables == owner->program->envTables()) {
            found = &entry;
        }
    });
    if (found != nullptr) {
        return found;
    }
    throwRuntimeFault(
        RuntimeDiag::RuntimeError,
        std::format(
            "FastVM: hosted image has no compiler table for graph '{}' at pc {} for the program it "
            "was built for.",
            graph->name(),
            pc));
}

const std::vector<LoopPc> *
FastVMHostImage::loopPcsOfAtPc(const camel::runtime::GCGraph *graph, size_t pc) const {
    std::shared_lock lock(tableMutex_);
    const auto owner = programAtPc(graph, pc);
    if (!owner) {
        return nullptr;
    }
    // The range that holds the pc is one program's entry for the graph: the entry tables name
    // that program, and its loop places are the pcs its bytecode range was compiled with.
    const ProgramBytecode *bytecode = bytecodeOf(owner->program);
    if (bytecode == nullptr) {
        return nullptr;
    }
    const auto pcs = bytecode->loopPcs.find(const_cast<camel::runtime::GCGraph *>(graph));
    return pcs == bytecode->loopPcs.end() ? nullptr : &pcs->second;
}

const std::vector<LoopPc> *FastVMHostImage::loopPcsOf(
    const camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const {
    std::shared_lock lock(tableMutex_);
    const ProgramBytecode *bytecode = bytecodeOf(program);
    if (bytecode == nullptr) {
        return nullptr;
    }
    const auto it = bytecode->loopPcs.find(const_cast<camel::runtime::GCGraph *>(graph));
    return it == bytecode->loopPcs.end() ? nullptr : &it->second;
}

size_t FastVMHostImage::appendGraph(
    const ctx::context_ptr_t &context, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph) {
    GUARD(appendAllowed_, "A host image that is not open to run-time graphs cannot append one.");
    GUARD(graph != nullptr, "A run-time graph to append is null.");
    std::lock_guard appendLock(appendMutex_);
    if (const auto known = entryOf(graph, &program)) {
        return *known;
    }
    CompileStrategy request = kCompileStrategy;
    request.emitForkPoints  = true;
    request.emitWaits       = emitWaits_;
    const size_t base       = codes_.size();
    auto linked             = compileAndLinkFrom(
        context,
        program,
        graph,
        request,
        [this, &program](camel::runtime::GCGraph *candidate) {
            return entryOf(candidate, &program);
        },
        base,
        pcOriginsImage_);
    const auto graphEntry = linked.offsetMap.find(graph);
    if (graphEntry == linked.offsetMap.end()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "FastVM: graph '{}' created at run time produced no bytecode to enter.",
                graph->name()));
    }
    if (codes_.size() + linked.codes.size() > codes_.capacity()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "FastVM: no room left to append graph '{}' created at run time ({} bytecodes in "
                "use, room for {})",
                graph->name(),
                codes_.size(),
                codes_.capacity()));
    }
    const size_t entry = graphEntry->second;
    // The appended graphs' row sites join the image's arrays. A reader may be holding a view of
    // both, so they must already have room: the same refusal as for the codes.
    const size_t newSites = linked.pcRowSites.size() > base ? linked.pcRowSites.size() - base : 0;
    if (pcRowSites_.size() + newSites > pcRowSites_.capacity() ||
        rowSites_.size() + linked.rowSites.size() > rowSites_.capacity()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "FastVM: no room left to append the row sites of graph '{}' created at run time",
                graph->name()));
    }
    codes_.insert(codes_.end(), linked.codes.begin(), linked.codes.end());
    {
        const uint32_t siteBase = static_cast<uint32_t>(rowSites_.size());
        rowSites_.insert(rowSites_.end(), linked.rowSites.begin(), linked.rowSites.end());
        if (pcRowSites_.size() < base) {
            pcRowSites_.resize(base);
        }
        for (size_t localPc = base; localPc < linked.pcRowSites.size(); ++localPc) {
            PcRowSites entry = linked.pcRowSites[localPc];
            if (entry.count != 0) {
                entry.begin += siteBase;
            }
            pcRowSites_.push_back(entry);
        }
    }
    codeCount_.store(codes_.size(), std::memory_order_release);
    {
        // The entries cleared here belong to ranges this image is just publishing. `entryOf`
        // above answers only for a graph this program's table holds, and the linker's known-graph
        // test (`compileAndLinkFrom`) skips such a graph, so every range in `linked.graphs` was
        // absent from this program's image until this publication. Every interpreter in the run
        // enters this program's graphs through this image, so none of them can be in a graph
        // absent from it. The same graph version's entry for another program or table is a
        // different entry and is not cleared. `appendMutex_` serializes appenders, so this is
        // not an entry another appender has just published for this program.
        const std::uint64_t epoch = camel::runtime::environmentTableEpoch();
        for (const BytecodeIndex &range : linked.graphs) {
            if (range.runtimeGraph == nullptr) {
                continue;
            }
            // What makes the clear safe, checked here: a range this image publishes must still be
            // absent from this program's image. A graph the image already held could have an
            // interpreter in it; the linker never compiles one, and this guard turns that fact
            // into a refusal rather than a silently cleared entry.
            GUARD(
                !entryOf(range.runtimeGraph, &program).has_value(),
                "FastVM: a graph appended at run time is already in the image for its program.");
            camel::runtime::FastVmVersionState &state =
                camel::runtime::fastVmStateOf(*range.runtimeGraph);
            camel::runtime::fastVmPublishBytecodeRange(
                state,
                program,
                program.envTables(),
                epoch,
                range.offset,
                range.length,
                true,
                dropHostedMachineCode);
        }
    }
    {
        std::unique_lock lock(tableMutex_);
        for (const BytecodeIndex &range : linked.graphs) {
            graphs_.push_back(range);
        }
        ProgramBytecode *bytecode = nullptr;
        for (const auto &record : programs_) {
            if (record->program.get() == &program) {
                bytecode = record.get();
                break;
            }
        }
        if (bytecode == nullptr) {
            // A function value named this program for its graph: the image roots it from the
            // record it publishes the bytecode under, for as long as the image holds them.
            const auto &owner = context ? context : program.context();
            GUARD(owner != nullptr, "A host image appends a graph for a program in a context.");
            auto record     = std::make_unique<ProgramBytecode>();
            record->program = camel::runtime::ProgramHold(*owner, &program);
            bytecode        = record.get();
            programs_.push_back(std::move(record));
        }
        for (const auto &[runtimeGraph, offset] : linked.offsetMap) {
            bytecode->entries.emplace(runtimeGraph, offset);
        }
        for (auto &[runtimeGraph, pcs] : linked.loopPcs) {
            bytecode->loopPcs.emplace(runtimeGraph, std::move(pcs));
        }
    }
    // A reading counts the graph versions the run made, not the bytecode the first calls
    // appended: a graph that already existed when the run started (a closure's graphs, say) is
    // compiled on its first call and appended too, and the reading does not name it. The image's
    // build entries all exist before the run, so a version above the run's baseline is one the
    // run made; the first append of a version counts it and a later append of the same version
    // for another program does not (the image's entries are kept per program, so the version can
    // be appended more than once).
    for (const BytecodeIndex &range : linked.graphs) {
        if (range.runtimeGraph == nullptr) {
            continue;
        }
        const std::uint64_t revision = range.runtimeGraph->revision();
        if (revision <= runBaselineRevision_) {
            continue;
        }
        if (appendedRuntimeRevisions_.insert(revision).second) {
            appendedGraphs_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return entry;
}

const std::vector<LoopPc> *
FastVMSchedPass::loopPcsOf(camel::runtime::GCGraph *graph, size_t pc) const {
    const auto it = loopPcs_.find(graph);
    if (it != loopPcs_.end()) {
        return &it->second;
    }
    return hostImage_ != nullptr ? hostImage_->loopPcsOfAtPc(graph, pc) : nullptr;
}

const std::vector<LoopPc> *FastVMSchedPass::loopPcsOf(
    camel::runtime::GCGraph *graph, const camel::runtime::Program *program) const {
    const auto it = loopPcs_.find(graph);
    if (it != loopPcs_.end()) {
        return &it->second;
    }
    return hostImage_ != nullptr && program != nullptr ? hostImage_->loopPcsOf(graph, program)
                                                       : nullptr;
}

std::span<const RowSite> FastVMSchedPass::rowSitesAtPc(size_t pc) const {
    const std::vector<PcRowSites> *table = &ownPcRowSites_;
    const std::vector<RowSite> *sites    = &ownRowSites_;
    if (pc >= table->size() && hostImage_ != nullptr) {
        // A pass over a host image publishes no sites of its own: the image's pcs are its pcs.
        table = &hostImage_->pcRowSites();
        sites = &hostImage_->rowSites();
    }
    if (pc >= table->size()) {
        return {};
    }
    const PcRowSites entry = (*table)[pc];
    if (entry.count == 0 || entry.begin >= sites->size()) {
        return {};
    }
    const size_t count = std::min<size_t>(entry.count, sites->size() - entry.begin);
    return std::span<const RowSite>(sites->data() + entry.begin, count);
}

camel::execute::OperatorCallSite
FastVMSchedPass::rowSiteAtPc(camel::core::context::Frame &frame, size_t pc, int32_t joinArm) const {
    const camel::runtime::ExecPlan &plan = camel::execute::planOf(frame);
    const auto sites                     = rowSitesAtPc(pc);
    if (!sites.empty()) {
        const RowSite &site                      = sites.front();
        const camel::runtime::gc_node_ref_t node = site.position < plan.topo.size()
                                                       ? plan.topo[site.position]
                                                       : camel::runtime::kInvalidNodeRef;
        uint32_t scope                           = site.scope;
        if (site.mode == kRowSiteJoin) {
            // The merge runs the rows of the chosen arm's path; the JOIN already read the choice
            // slot, and the arm's scope follows from the branch the merge belongs to.
            const camel::runtime::ExecBranch *branch = plan.branchAtStep(site.position);
            if (branch != nullptr && joinArm >= 0 &&
                static_cast<uint32_t>(joinArm) < branch->armCount) {
                scope = 1u + branch->armBegin + static_cast<uint32_t>(joinArm);
            }
        }
        return camel::execute::siteOfPosition(
            plan,
            frame,
            node,
            site.position,
            scope,
            site.mode == kRowSiteCommon ? camel::execute::kSiteRowsCommon
                                        : camel::execute::kSiteRowsWhole,
            site.hasRows);
    }
    // An instruction the compiler gave no site runs no rows: a site with no position and no node
    // still runs the node's own boundary (the fault question answers nothing for a node that is not
    // one) and reads no row.
    return camel::execute::siteOfPosition(
        plan,
        frame,
        camel::runtime::kInvalidNodeRef,
        camel::runtime::ExecPlan::kNotInPlan,
        0,
        camel::execute::kSiteRowsWhole,
        false);
}

void FastVMSchedPass::beginHostedRun(const camel::runtime::Program &program) {
    if (!programs_.hasRunFor(&program)) {
        programs_.begin(*context_, &program);
    }
}

void FastVMSchedPass::borrowHostedRun(const camel::runtime::Program &program) {
    if (!programs_.hasRunFor(&program)) {
        programs_.borrowRun(&program);
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::callChainEntry(
    size_t pc, ctx::Frame *frame, size_t openCalls, FastVmEachHook eachHook) {
    const bool savedStop           = chainEntryStop_;
    ctx::Frame *savedBorrowed      = borrowedRootFrame_;
    const FastVmEachHook savedHook = eachHook_;
    const size_t savedNested       = nestedCalls_;
    const size_t savedChainBase    = chainBaseDepth_;
    chainEntryStop_                = true;
    borrowedRootFrame_             = frame;
    eachHook_                      = eachHook;
    // A worker helping at a join enters this chain with the frames of the chain it was already
    // running below it. Those frames are not open calls of this chain; counting them would make
    // every nested handoff add them again. The chain's own open calls are counted from its entry.
    chainBaseDepth_ = stackDepth_;
    nestedCalls_    = openCalls;
    try {
        CallResult result = callBorrowed(pc, frame, /*rootActivation=*/true);
        if (limitStop_) [[unlikely]] {
            // The chain stopped at a limit and its report is made: it leaves as the entry's.
            throwLimitReport();
        }
#if ENABLE_FASTVM_JIT
        if (result.tailFn != nullptr) {
            // The chain activation ended in a tail call of compiled code: run that code here, as
            // the host's root call does for its own tail call. The result of a chain is not
            // used, but the code's effects and fault are.
            const slot_t value = invokeJitEntry(
                reinterpret_cast<camel::jit::JitEntryFn>(result.tailFn),
                result.rootFrame,
                currentJitCtx_);
            result = CallResult{value, nullptr, nullptr, false};
        }
#endif
        chainEntryStop_    = savedStop;
        borrowedRootFrame_ = savedBorrowed;
        eachHook_          = savedHook;
        nestedCalls_       = savedNested;
        chainBaseDepth_    = savedChainBase;
        return result;
    } catch (...) {
        chainEntryStop_    = savedStop;
        borrowedRootFrame_ = savedBorrowed;
        eachHook_          = savedHook;
        nestedCalls_       = savedNested;
        chainBaseDepth_    = savedChainBase;
        throw;
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::callEachRange(
    ctx::Frame *frame, const camel::runtime::ExecLoop &loop, size_t roundStartPc, size_t openCalls,
    FastVmEachHook eachHook) {
    const size_t savedNested       = nestedCalls_;
    const bool savedDelivered      = producerDelivered_;
    camel::execute::detail::DeliveredValue savedElement = std::move(producerElement_);
    const size_t savedResume       = producerResumePc_;
    const auto *savedRangeLoop     = eachRangeLoop_;
    ctx::Frame *savedBorrowed      = borrowedRootFrame_;
    const FastVmEachHook savedHook = eachHook_;
    // A range is its own fault boundary on the thread it runs on: when one of its rounds faults,
    // the interpreter gives back the open loops of the frames the range's activation unwinds and
    // releases what it holds. The activation's start is `frame` -- the caller's own frame, which
    // the range borrows (`borrowedRootFrame_`) -- so the frames below it belong to the activation
    // that owns the repetition (the caller itself when it runs a range inline, or the chain it is
    // part of) and are not unwinding: the repetition catches the fault and reports it as a value,
    // and their state slots and held counts stay alive. Only the frames above the borrowed root
    // are the range's own.
    nestedCalls_       = openCalls > stackDepth_ ? openCalls - stackDepth_ : 0;
    eachRangeLoop_     = &loop;
    borrowedRootFrame_ = frame;
    eachHook_          = eachHook;
    try {
        CallResult result =
            callBorrowedEachRange(roundStartPc, frame, &loop, /*rootActivation=*/true);
        nestedCalls_       = savedNested;
        producerDelivered_ = savedDelivered;
        producerElement_   = std::move(savedElement);
        producerResumePc_  = savedResume;
        eachRangeLoop_     = savedRangeLoop;
        borrowedRootFrame_ = savedBorrowed;
        eachHook_          = savedHook;
        if (limitStop_) [[unlikely]] {
            // A round stopped at a limit and its report is made: the range's entry raises it, as
            // the entry of a hosted call does. A round that returned here would read as a finished
            // one and its element would take the null of the stop.
            throwLimitReport();
        }
#if ENABLE_FASTVM_JIT
        if (result.tailFn != nullptr) {
            // A round's final tail call reached compiled code: run it before the range returns.
            const slot_t value = invokeJitEntry(
                reinterpret_cast<camel::jit::JitEntryFn>(result.tailFn),
                result.rootFrame,
                currentJitCtx_);
            return CallResult{value, nullptr, nullptr, false};
        }
#endif
        return result;
    } catch (...) {
        nestedCalls_       = savedNested;
        producerDelivered_ = savedDelivered;
        producerElement_   = std::move(savedElement);
        producerResumePc_  = savedResume;
        eachRangeLoop_     = savedRangeLoop;
        borrowedRootFrame_ = savedBorrowed;
        eachHook_          = savedHook;
        throw;
    }
}

FastVMSchedPass::WaitActivation::~WaitActivation() {
    bool waiting = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        waiting = state == State::Waiting;
    }
    if (waiting && table != nullptr && id != camel::execute::ArrivalTable::kNoWait) {
        table->forget(id);
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::callHosted(
    size_t pc, Frame *frame, size_t hostOpenCalls, bool allowWait, FastVmEachHook eachHook) {
    // The limit is on stackDepth_ + nestedCalls_ (push, requireNestedCallRoom). The calls open
    // in the host nest on the native stack below this activation, which is what nestedCalls_
    // counts; a hosted call entered from inside another one (an operator that called back into
    // the host) finds the first one's direct calls in stackDepth_ already.
    const size_t savedNested       = nestedCalls_;
    const size_t savedDepth        = stackDepth_;
    const bool wasActive           = hostedCall_.active;
    const bool savedWaitAllow      = hostedCall_.waitAllowed;
    const FastVmEachHook savedHook = eachHook_;
    if (!wasActive) {
        hostedCall_.rootFrame         = frame;
        hostedCall_.callerSavedDepth  = savedDepth;
        hostedCall_.callerSavedNested = savedNested;
        hostedCall_.active            = true;
        hostedCall_.waitAllowed       = allowWait;
    } else {
        // Only the root hosted call of a run may stop; a nested one sees no wait permission.
        hostedCall_.waitAllowed = false;
    }
    nestedCalls_ = hostOpenCalls > stackDepth_ ? hostOpenCalls - stackDepth_ : 0;
    if (!wasActive) {
        hostedCall_.waitBaseNested = nestedCalls_;
    }
    eachHook_ = eachHook;
    try {
        // callBorrowed, not call(): a host does not hand graphs over while an execution
        // observer is installed, so the inspected loop is never wanted here.
        const CallResult result = callBorrowed(
            pc,
            frame,
            nullptr,
            nullptr,
            allowWait && !wasActive,
            /*rootActivation=*/true);
        if (limitStop_) [[unlikely]] {
            // The activation stopped at a limit and its report is made: it leaves as the entry's.
            throwLimitReport();
        }
        if (result.waiting) {
            // The activation's frames and call stack stay as they are, and the host resumes this
            // same call after the wait; the caller's depth and wait permission are restored then.
            eachHook_ = savedHook;
            return result;
        }
        nestedCalls_ = savedNested;
        if (wasActive) {
            hostedCall_.waitAllowed = savedWaitAllow;
        } else {
            hostedCall_.rootFrame      = nullptr;
            hostedCall_.waitBaseNested = 0;
            hostedCall_.active         = false;
            hostedCall_.waitAllowed    = false;
            activeWait_.reset();
        }

#if ENABLE_FASTVM_JIT
        if (result.tailFn != nullptr) {
            // The interpreted activation the host entered ended in a tail call of compiled code;
            // run that code here, as call() does for the interpreter's own entry.
            const slot_t value = invokeJitEntry(
                reinterpret_cast<camel::jit::JitEntryFn>(result.tailFn),
                result.rootFrame,
                currentJitCtx_);
            eachHook_ = savedHook;
            return CallResult{value, nullptr, nullptr, false};
        }
#endif
        if (result.rootFrame) {
            fastVmFrameReturns(result.rootFrame);
            result.rootFrame->releaseHeldCounts(true);
            framePool_.release(result.rootFrame);
        }
        eachHook_ = savedHook;
        return CallResult{result.result, nullptr, nullptr, false};
    } catch (const Diagnostic &) {
        // A fault: the loop released every frame of the activation and unwound its stack.
        eachHook_    = savedHook;
        nestedCalls_ = savedNested;
        activeWait_.reset();
        if (wasActive) {
            hostedCall_.waitAllowed = savedWaitAllow;
        } else {
            hostedCall_.rootFrame      = nullptr;
            hostedCall_.waitBaseNested = 0;
            hostedCall_.active         = false;
            hostedCall_.waitAllowed    = false;
        }
        throw;
    } catch (...) {
        // Anything else an operator throws (ProcessExit of `exit`, a C++ exception) passes the
        // loop untouched. The thread runs further hosted calls afterwards (the other elements
        // of a `map` run to their end), so the interpreter is put back as it was: every frame
        // the call opened above its root goes back first, in reverse order, and the root last.
        // The pool is a stack, and a C++ exception can leave frames above the root that no return
        // gave back; releasing the root alone would pass over them.
        eachHook_    = savedHook;
        stackDepth_  = savedDepth;
        nestedCalls_ = savedNested;
        activeWait_.reset();
        if (wasActive) {
            hostedCall_.waitAllowed = savedWaitAllow;
        } else {
            hostedCall_.rootFrame      = nullptr;
            hostedCall_.waitBaseNested = 0;
            hostedCall_.active         = false;
            hostedCall_.waitAllowed    = false;
        }
        if (framePool_.isActive(frame)) {
            framePool_.releaseTo(frame);
        }
        throw;
    }
}

void FastVMSchedPass::waitForHostedWait(bool virtualMode) {
    GUARD(activeWait_ != nullptr, "No hosted wait to wait for.");
    const std::shared_ptr<WaitActivation> activation = activeWait_;
    if (virtualMode) {
        const std::size_t taken = context_->arrivalTable().advanceVirtualClock();
        bool arrived            = false;
        {
            std::lock_guard<std::mutex> lock(activation->mutex);
            arrived = activation->state == WaitActivation::State::Arrived;
        }
        GUARD(
            taken > 0 && arrived,
            "The virtual clock did not take the hosted wait: the wait had no runnable "
            "counterpart.");
    } else {
        std::unique_lock<std::mutex> lock(activation->mutex);
        activation->cv.wait(lock, [&] {
            return activation->state == WaitActivation::State::Arrived;
        });
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::resumeHostedWait(FastVmEachHook eachHook) {
    GUARD(hostedCall_.active && activeWait_ != nullptr, "No hosted wait to resume.");
    const std::shared_ptr<WaitActivation> activation = activeWait_;
    {
        std::lock_guard<std::mutex> lock(activation->mutex);
        GUARD(
            activation->state == WaitActivation::State::Arrived,
            "A hosted wait was resumed before its arrival.");
    }
    const size_t savedNested       = hostedCall_.callerSavedNested;
    const size_t savedDepth        = hostedCall_.callerSavedDepth;
    const FastVmEachHook savedHook = eachHook_;
    Frame *activeRoot              = activation->resume.rootActiveFrame;
    if constexpr (camel::profile::kProfile) {
        ++waitResumes_;
    }
    eachHook_ = eachHook;
    try {
        const CallResult result = callBorrowed(
            activation->resume.pc,
            activation->resume.rootFrame,
            nullptr,
            &activation->resume,
            /*mayWait=*/true,
            /*rootActivation=*/true);
        if (limitStop_) [[unlikely]] {
            // The resumed activation stopped at a limit and its report is made: it leaves as the
            // entry's, with the wait's state given back by the handler that takes it.
            throwLimitReport();
        }
        if (result.waiting) {
            // The resumed code reached another arrivesLater operator; the host waits again.
            eachHook_ = savedHook;
            return result;
        }
        stackDepth_                = savedDepth;
        nestedCalls_               = savedNested;
        hostedCall_.rootFrame      = nullptr;
        hostedCall_.waitBaseNested = 0;
        hostedCall_.active         = false;
        hostedCall_.waitAllowed    = false;
        activeWait_.reset();
#if ENABLE_FASTVM_JIT
        if (result.tailFn != nullptr) {
            const slot_t value = invokeJitEntry(
                reinterpret_cast<camel::jit::JitEntryFn>(result.tailFn),
                result.rootFrame,
                currentJitCtx_);
            eachHook_ = savedHook;
            return CallResult{value, nullptr, nullptr, false};
        }
#endif
        if (result.rootFrame) {
            fastVmFrameReturns(result.rootFrame);
            framePool_.release(result.rootFrame);
        }
        eachHook_ = savedHook;
        return CallResult{result.result, nullptr, nullptr, false};
    } catch (const Diagnostic &) {
        eachHook_ = savedHook;
        activeWait_.reset();
        nestedCalls_               = savedNested;
        hostedCall_.rootFrame      = nullptr;
        hostedCall_.waitBaseNested = 0;
        hostedCall_.active         = false;
        hostedCall_.waitAllowed    = false;
        throw;
    } catch (...) {
        eachHook_ = savedHook;
        activeWait_.reset();
        stackDepth_             = savedDepth;
        nestedCalls_            = savedNested;
        hostedCall_.rootFrame   = nullptr;
        hostedCall_.active      = false;
        hostedCall_.waitAllowed = false;
        if (activeRoot != nullptr && framePool_.isActive(activeRoot)) {
            fastVmUnwindChains();
            framePool_.release(activeRoot);
        }
        throw;
    }
}
