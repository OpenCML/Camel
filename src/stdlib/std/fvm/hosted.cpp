// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Running bytecode on behalf of another scheduler: see hosted.h.

#include "hosted.h"

#include "camel/core/error/runtime.h"

#include <algorithm>
#include <format>
#include <stdexcept>

using namespace camel::core::context;
using namespace camel::core::error;

namespace {

// Graphs created while a program runs are appended to the image's codes. The interpreter addresses
// them by pointer and a running frame holds one, so the vector must never move: its capacity is
// reserved before any interpreter runs, as an own pass reserves its late bytecode (fastvm.cpp).
constexpr size_t kHostImageBytecodeReserve = size_t{1} << 22; // 4M bytecodes, 64 MiB

} // namespace

FastVmSafepointHook &fastVmSafepointHook() noexcept {
    thread_local FastVmSafepointHook hook;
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

void FastVMHostImage::build(
    const ctx::context_ptr_t &context, const camel::runtime::Program &program,
    std::span<camel::runtime::GCGraph *const> graphs, bool allowRuntimeGraphs) {
    GUARD(codes_.empty() && entries_.empty(), "A host image is built once.");
    program_       = &program;
    appendAllowed_ = allowRuntimeGraphs;
    if (graphs.empty()) {
        if (appendAllowed_) {
            codes_.reserve(kHostImageBytecodeReserve);
        }
        return;
    }
    // The one request that asks for the chain instructions: this compile is done for the parallel
    // scheduler, whose idle threads are the only ones that can take a chain. std::fvm and std::jit
    // ask through compileStrategyNamed and leave the question alone.
    CompileStrategy request = kCompileStrategy;
    request.emitForkPoints  = true;
    auto linked             = compileAndLinkGraphs(
        context,
        program,
        graphs,
        request,
        [](camel::runtime::GCGraph *) { return std::optional<size_t>{}; },
        0);
    codes_   = std::move(linked.codes);
    graphs_  = std::move(linked.graphs);
    entries_ = std::move(linked.offsetMap);
    loopPcs_ = std::move(linked.loopPcs);
    if (appendAllowed_) {
        // Reserve before any interpreter runs: appending only inserts at the end, and the vector's
        // storage must stay where it is while frames hold pcs into it.
        codes_.reserve(std::max(kHostImageBytecodeReserve, codes_.size() * 4));
    }
}

std::optional<size_t> FastVMHostImage::entryOf(const camel::runtime::GCGraph *graph) const {
    std::shared_lock lock(tableMutex_);
    const auto it = entries_.find(const_cast<camel::runtime::GCGraph *>(graph));
    return it == entries_.end() ? std::nullopt : std::optional<size_t>{it->second};
}

const std::vector<LoopPc> *FastVMHostImage::loopPcsOf(const camel::runtime::GCGraph *graph) const {
    std::shared_lock lock(tableMutex_);
    const auto it = loopPcs_.find(const_cast<camel::runtime::GCGraph *>(graph));
    return it == loopPcs_.end() ? nullptr : &it->second;
}

size_t FastVMHostImage::appendGraph(
    const ctx::context_ptr_t &context, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph) {
    GUARD(appendAllowed_, "A host image that is not open to run-time graphs cannot append one.");
    GUARD(graph != nullptr, "A run-time graph to append is null.");
    std::lock_guard appendLock(appendMutex_);
    if (const auto known = entryOf(graph)) {
        return *known;
    }
    CompileStrategy request = kCompileStrategy;
    request.emitForkPoints  = true;
    const size_t base       = codes_.size();
    auto linked             = compileAndLinkFrom(
        context,
        program,
        graph,
        request,
        [this](camel::runtime::GCGraph *candidate) { return entryOf(candidate); },
        base);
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
    codes_.insert(codes_.end(), linked.codes.begin(), linked.codes.end());
    {
        std::unique_lock lock(tableMutex_);
        for (const BytecodeIndex &range : linked.graphs) {
            graphs_.push_back(range);
        }
        for (const auto &[runtimeGraph, offset] : linked.offsetMap) {
            entries_.emplace(runtimeGraph, offset);
        }
        for (auto &[runtimeGraph, pcs] : linked.loopPcs) {
            loopPcs_.emplace(runtimeGraph, std::move(pcs));
        }
    }
    appendedGraphs_.fetch_add(linked.graphs.size(), std::memory_order_relaxed);
    return entry;
}

const std::vector<LoopPc> *
FastVMSchedPass::hostImageLoopPcsOf(camel::runtime::GCGraph *graph) const {
    return hostImage_ == nullptr ? nullptr : hostImage_->loopPcsOf(graph);
}

void FastVMSchedPass::beginHostedRun(const camel::runtime::Program &program) {
    if (!programs_.hasRunFor(&program)) {
        programs_.begin(*context_, &program);
    }
}

FastVMSchedPass::CallResult FastVMSchedPass::callChainEntry(size_t pc, ctx::Frame *frame) {
    const bool savedStop   = chainEntryStop_;
    ctx::Frame *savedFrame = chainEntryFrame_;
    chainEntryStop_        = true;
    chainEntryFrame_       = frame;
    try {
        CallResult result = callBorrowed(pc, frame);
        chainEntryStop_   = savedStop;
        chainEntryFrame_  = savedFrame;
        return result;
    } catch (...) {
        chainEntryStop_  = savedStop;
        chainEntryFrame_ = savedFrame;
        throw;
    }
}

slot_t FastVMSchedPass::callHosted(size_t pc, Frame *frame, size_t hostOpenCalls) {
    // The limit is on stackDepth_ + nestedCalls_ (push, requireNestedCallRoom). The calls open
    // in the host nest on the native stack below this activation, which is what nestedCalls_
    // counts; a hosted call entered from inside another one (an operator that called back into
    // the host) finds the first one's direct calls in stackDepth_ already.
    const size_t savedNested = nestedCalls_;
    const size_t savedDepth  = stackDepth_;
    nestedCalls_             = hostOpenCalls > stackDepth_ ? hostOpenCalls - stackDepth_ : 0;
    try {
        // callBorrowed, not call(): a host does not hand graphs over while an execution
        // observer is installed, so the inspected loop is never wanted here.
        const CallResult result = callBorrowed(pc, frame);
        nestedCalls_            = savedNested;

#if ENABLE_FASTVM_JIT
        if (result.tailFn != nullptr) {
            // The interpreted activation the host entered ended in a tail call of compiled code;
            // run that code here, as call() does for the interpreter's own entry.
            return invokeOwnedJitFrame(
                reinterpret_cast<camel::jit::JitEntryFn>(result.tailFn),
                result.rootFrame,
                currentJitCtx_);
        }
#endif
        if (result.rootFrame) {
            result.rootFrame->releaseHeldCounts(true);
            framePool_.release(result.rootFrame);
        }
        return result.result;
    } catch (const Diagnostic &) {
        // A fault: the loop released every frame of the activation and unwound its stack.
        nestedCalls_ = savedNested;
        throw;
    } catch (...) {
        // Anything else an operator throws (ProcessExit of `exit`, a C++ exception) passes the
        // loop untouched. The thread runs further hosted calls afterwards (the other elements
        // of a `map` run to their end), so the interpreter is put back as it was: the pool is a
        // stack, releasing the root frame releases everything above it.
        stackDepth_  = savedDepth;
        nestedCalls_ = savedNested;
        if (framePool_.isActive(frame)) {
            frame->releaseHeldCounts();
            framePool_.release(frame);
        }
        throw;
    }
}
