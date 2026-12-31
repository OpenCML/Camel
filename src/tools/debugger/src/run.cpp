// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/module_source.h"
#include "camel/compile/windows_parser_guard.h"

// Before any header that defines or undefines the C macro EOF that nlohmann/json uses.
#include "nlohmann/json.hpp"

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass/snapshot.h"
#include "camel/parse/entry.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/utils/log.h"
#include "compile.h"
#include "core/debug_core.h"
#include "diag_limit.h"
#include "run.h"
#include "server.h"
#include "state.h"

#include "camel/passes/trans/json/gir.h"
#include "src/stdlib/std/gir/dot/graphviz.h"

using namespace camel::core::error;

#include "camel/core/debug_breakpoint.h"
#ifndef NDEBUG
#include "camel/core/mm/debug_hook.h"
#endif

#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <vector>

namespace debugger {

namespace {

/// Pass 快照收集器：经 setPassSnapshotHandler 的 userData 传入（进程内静态，生命周期覆盖
/// runScriptOnce）。钩子回调内立刻把图序列化为 DOT 存入 getPassGraphStore()，不保留
/// 图的指针（GC 会移动/回收）。
struct PassGraphCollector {
    PassGraphStore *store = nullptr;
    context_ptr_t ctx;
    size_t nextIndex = 1; // index 0 保留给 pass 管线之前的入口图
};

// The pass snapshot handler is the pipeline's own hook, so what it is handed is the graph as the
// pass that made it holds it (the implementation side), not the view a reader is given.
void passGraphSnapshotHandler(
    const char *passName, size_t passOutputIndex, camel::runtime::GCGraph *graph, void *userData) {
    (void)passOutputIndex; // 以收集器的单调 nextIndex 为准，跨多次 applyPassesDetailed 不重复
    auto *collector = static_cast<PassGraphCollector *>(userData);
    if (!collector || !collector->store)
        return;
    std::string dot = dumpCompactRuntimeGraph(graph, collector->ctx);
    if (dot.empty())
        return;
    PassGraphEntry entry;
    entry.index = collector->nextIndex++;
    entry.pass  = passName ? passName : "";
    entry.dot   = std::move(dot);
    entry.gir   = dumpJsonRuntimeGraph(graph, collector->ctx);
    {
        std::lock_guard<std::mutex> lock(collector->store->mutex);
        collector->store->entries.push_back(std::move(entry));
    }
    core::DebugCore::instance().pipelineBoundary(
        collector->nextIndex - 1,
        passName ? passName : "",
        graph);
}

PassGraphCollector &passGraphCollector() {
    static PassGraphCollector collector;
    return collector;
}

/// 退出 runScriptOnce 时清除全局 pass 快照钩子，避免残留回调引用已结束的收集上下文。
struct PassSnapshotGuard {
    ~PassSnapshotGuard() {
        setPassSnapshotHandler(nullptr, nullptr);
        auto &collector = passGraphCollector();
        collector.store = nullptr;
        collector.ctx.reset();
    }
};

/// 管线被某 pass 消费时，最近一条快照的图即为该 pass 的输入，标记 consumed。
void markLastPassGraphConsumed() {
    auto &store = getPassGraphStore();
    std::lock_guard<std::mutex> lock(store.mutex);
    if (!store.entries.empty())
        store.entries.back().consumed = true;
}

} // namespace

void clearRunState() {
    auto &st = getState();
    st.ctx.reset();
    st.parser.reset();
    st.mainModule.reset();
    st.compiledPending = false;
}

namespace {

using debugger::core::DebugCore;

/// The pass sequence as it runs under the debugger, and what the user is told when it is not
/// the one that was asked for (empty otherwise). Only the sequential interpreters have hooks
/// (docs/design/tooling/debugger.cn.md, 1): compiled code cannot be stopped, so std::jit runs as
/// the interpreter it is built on; the parallel scheduler runs several nodes at once and has no
/// single current node, so it is replaced by std::fvm, one of the orders it may choose.
std::vector<std::string>
debuggablePasses(const std::vector<std::string> &passes, std::string &notice) {
    std::vector<std::string> out;
    for (const std::string &pass : passes) {
        std::string reason;
        if (pass == "std::jit") {
            reason = "compiled code cannot be stopped";
        } else if (pass == "std::prl") {
            // DESIGN-QUESTION(parallel-debugging)
            reason = "the parallel scheduler runs several nodes at once, so there is no single "
                     "current node; the order of evaluation under the debugger is the "
                     "sequential one of std::fvm";
        }
        if (reason.empty()) {
            out.push_back(pass);
            continue;
        }
        if (!notice.empty()) {
            notice += "\n";
        }
        notice += "[camel-db] " + pass + " runs as std::fvm under the debugger: " + reason + ".";
        out.push_back("std::fvm");
    }
    return out;
}

/// Compiles `targetFile` into the debugger state. The core records the names of the program
/// while the builders run.
bool compileInto(const std::string &targetFile) {
    auto &st           = getState();
    st.compiledPending = false;
    auto file          = std::make_unique<std::ifstream>(targetFile);
    if (!file->is_open()) {
        std::cout << "Error: cannot open file " << targetFile << std::endl;
        return false;
    }
    CompilationState comp = createCompilationStateForPath(targetFile);
    st.ctx                = comp.ctx;
    st.parser             = comp.parser;
    st.mainModule         = comp.mainModule;

    auto &core = DebugCore::instance();
    core.beginCompile(st.ctx);
    bool ok = false;
    try {
        st.parser->parse(*file);
        // A module that does not parse is a diagnostic against the module: compileForLoad records
        // it there (camel/core/module/userdef.h) and the answer is `loaded()`, as after any other
        // failed compile. The catches below stay for the failures that are not a module's own.
        camel::core::module::compileForLoad(st.mainModule, CompileStage::Done);
        ok = st.mainModule->loaded();
        if (!ok) {
            st.ctx->dumpAllModuleDiagnostics(std::cout, false);
        } else {
            // As the command line does: warnings (a call that is never executed is one) go
            // to standard error before anything runs.
            st.ctx->dumpModuleWarnings(std::cerr, false);
        }
    } catch (DiagnosticsLimitExceededBaseException &e) {
        // The compilation stopped at its error limit: the diagnostics are in the modules. The
        // exception carries the one the limit stopped on, and the modules hold it when it is one
        // of theirs; when it is not -- a limit reached somewhere that dump says nothing about --
        // a load that failed with no reason at all is what a reader of this output must never get.
        st.ctx->dumpAllModuleDiagnostics(std::cout, false);
        const auto dumped = camel_cli::moduleDiagSinks(st.ctx->allUserModules());
        camel_cli::reportLimitLine(e, dumped, std::cout, false);
    } catch (::Diagnostic &d) {
        std::cout << "Diagnostic error: " << d.toText() << std::endl;
    } catch (std::exception &e) {
        std::cout << "Error: " << e.what() << std::endl;
    }
    core.endCompile(
        ok ? &st.ctx->entryProgram(camel::compile::entryProgramAssembly(st.ctx))->root()->view()
           : nullptr);
    st.compiledPending = ok;
    return ok;
}

} // namespace

bool compileScript(const std::string &targetFile) {
    const bool ok  = compileInto(targetFile);
    getTaskState() = "loaded";
    return ok;
}

RunOutcome runScriptOnce(const std::string &targetFile) {
    {
        // The snapshots of the previous run are gone with it.
        auto &store = getPassGraphStore();
        std::lock_guard<std::mutex> lock(store.mutex);
        store.entries.clear();
    }

    auto &srv = getServer();
    if (srv.isRunning()) {
        srv.startMemoryScan();
        bool hasAllocBreakSpaces = !srv.getAllocBreakSpaces().empty();
        srv.enableAllocStep(hasAllocBreakSpaces);
        EXEC_WHEN_DEBUG({
            if (hasAllocBreakSpaces) {
                camel::DebugBreakpoint::EnableType("alloc_before");
                camel::DebugBreakpoint::EnableType("alloc");
            } else {
                camel::DebugBreakpoint::DisableType("alloc_before");
                camel::DebugBreakpoint::DisableType("alloc");
            }
        });
    }

    auto &st         = getState();
    const bool quiet = st.quiet;
    if (!quiet) {
        std::string runMsg = "Running " + targetFile;
        std::cout << runMsg << std::endl;
        Logger::WriteToAllStreams(runMsg);
    }
    getTaskState() = "running";

    auto &core = DebugCore::instance();
    // A compilation made for this run (compileScript) is used; otherwise compile now.
    if (!st.compiledPending && !compileInto(targetFile)) {
        getTaskState() = "loaded";
        core.endRun("failed", std::nullopt);
        return RunOutcome::Failed;
    }
    st.compiledPending = false;

    std::string notice;
    std::vector<std::string> passes = debuggablePasses(st.runPasses, notice);
    // A debug adapter shows the notice from the core's event; other clients read the log.
    if (!notice.empty() && !quiet)
        std::cerr << notice << std::endl;
    core.beginRun(notice);
    // Every exit reports the end of the run to the core.
    std::string outcome = "failed";
    struct EndRun {
        DebugCore &core;
        const std::string &outcome;
        const context_ptr_t &ctx;
        ~EndRun() {
            std::cout << std::flush;
            std::cerr << std::flush;
            core.endRun(
                outcome,
                outcome == "completed" && ctx ? std::optional<int>(ctx->processExitCodeOr(0))
                                              : std::nullopt);
        }
    } endRun{core, outcome, st.ctx};

    const auto failed = [&] {
        const auto &diags = st.ctx->runtimeDiagSink();
        if (diags->hasErrors())
            diags->dump(std::cout, false);
        getTaskState() = "loaded";
        return RunOutcome::Failed;
    };

    try {
        static const std::vector<std::string> defaultFallback{::runPassName()};
        st.ctx->clearProcessExitCode();

        requireKnownPasses(passes, st.ctx);
        const auto *program = st.ctx->entryProgram(camel::compile::entryProgramAssembly(st.ctx));
        // The loaded program is held until the passes have it (and for the fallback run).
        camel::runtime::ProgramHold loadedHold(*st.ctx, program);
        // The values given for the parameters of `main` become constants of the entry graph
        // before the first pass sees it. What `main` returns is written to standard output only
        // when its declaration asks for it (design principles 10.6), the same rule the command
        // line follows: a `main` that declares no return type ends with its body's value and
        // nothing writes it.
        program = camel::execute::bindEntryArgumentSpecs(st.ctx, program, st.runArgs);
        if (program == nullptr)
            return failed();
        camel::runtime::ProgramHold boundHold(*st.ctx, program);
        auto *graph = program->root();
        st.ctx->setEntryResultDeclared(
            camel::parse::entryDeclaresReturnType(st.parser ? st.parser->ast().get() : nullptr)
                .value_or(true));
        camel::execute::writeEntryResultTo(st.ctx, std::string());

        // The graph before the passes is snapshot 0 (no pass name); the hook collects the
        // graph each pass returns (from 1). The guard clears the global hook on every exit.
        auto &passGraphStore = getPassGraphStore();
        if (graph && graph->hasNodePayload()) {
            std::string dot = dumpCompactRuntimeGraph(graph, st.ctx);
            if (!dot.empty()) {
                PassGraphEntry entry;
                entry.index = 0;
                entry.dot   = std::move(dot);
                entry.gir   = dumpJsonRuntimeGraph(graph, st.ctx);
                std::lock_guard<std::mutex> lock(passGraphStore.mutex);
                passGraphStore.entries.push_back(std::move(entry));
            }
        }
        core.pipelineBoundary(0, "", graph);
        auto &collector     = passGraphCollector();
        collector.store     = &passGraphStore;
        collector.ctx       = st.ctx;
        collector.nextIndex = 1;
        setPassSnapshotHandler(&passGraphSnapshotHandler, &collector);
        PassSnapshotGuard snapshotGuard;

        auto result = applyPassesDetailed(program, passes, st.ctx, std::cout);
        program     = result.program;
        if (result.errored()) {
            // A pass ended with an error value (design principles 10.1): the pipeline stopped there
            // and the error is reported the way an error value nobody handled is (3.9). The
            // debugger's own diagnostics are the text ones.
            camel::execute::reportPassErrorValue(
                st.ctx,
                result.errorValue,
                false,
                result.errorCause);
            return failed();
        }
        if (result.failed())
            return failed();
        if (result.consumed())
            markLastPassGraphConsumed();
        if (!result.consumed()) {
            auto fallbackResult = applyPassesDetailed(program, defaultFallback, st.ctx, std::cout);
            program             = fallbackResult.program;
            if (fallbackResult.errored()) {
                camel::execute::reportPassErrorValue(
                    st.ctx,
                    fallbackResult.errorValue,
                    false,
                    fallbackResult.errorCause);
                return failed();
            }
            if (fallbackResult.failed())
                return failed();
            if (fallbackResult.consumed())
                markLastPassGraphConsumed();
        }
        if (!quiet)
            std::cout << "Run completed." << std::endl;
        getTaskState() = "completed";
        outcome        = "completed";
        return RunOutcome::Completed;
    } catch (const debugger::core::RunAborted &aborted) {
        outcome = "terminated";
        if (aborted.restart)
            return RunOutcome::RestartRequested;
        if (!quiet) {
            std::cout << "Task terminated." << std::endl;
            Logger::WriteToAllStreams("Task terminated.");
        }
        getTaskState() = "terminated";
        return RunOutcome::Terminated;
    } catch (TerminateRequestedException &) {
        outcome = "terminated";
        std::cout << "Task terminated." << std::endl;
        Logger::WriteToAllStreams("Task terminated.");
        getTaskState() = "terminated";
        return RunOutcome::Terminated;
    } catch (RestartRequestedException &) {
        outcome = "terminated";
        return RunOutcome::RestartRequested;
    } catch (DiagnosticsLimitExceededBaseException &) {
        // The sink stops at its first error (a fault that ends the program is one): the
        // diagnostic is recorded there and shown as the command line shows it.
        return failed();
    } catch (::Diagnostic &d) {
        // Recorded and shown like every other diagnostic of a run. The sink throws when it
        // reaches its error limit, which the first error does: that must not leave a handler.
        if (!d.persisted && st.ctx) {
            try {
                st.ctx->runtimeDiagSink()->add(Diagnostic(d));
            } catch (const DiagnosticsLimitExceededBaseException &) {
            }
        }
        if (st.ctx && st.ctx->runtimeDiagSink()->hasErrors())
            return failed();
        std::cout << d.toText() << std::endl;
        getTaskState() = "loaded";
        return RunOutcome::Failed;
    } catch (std::exception &e) {
        std::cout << "Error: " << e.what() << std::endl;
        getTaskState() = "loaded";
        return RunOutcome::Failed;
    }
}

} // namespace debugger
