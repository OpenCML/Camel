// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-installcheck: the smallest host that uses the runtime, run in the two halves the install
 * entry asks for.
 *
 *   camel-installcheck             the entry is not called: creating a context is the first step
 *                                  that needs what it registers, and the process gets the
 *                                  catalogue's `RuntimeNotInstalled` report and exit code 1 --
 *                                  not a null module and not a crash
 *   camel-installcheck --install   the entry is called first, and the same steps pass: the
 *                                  context is made and its builtin module is there
 *   camel-installcheck --kernel-only
 *                                  the kernel's entries and nothing else: a context is made, the
 *                                  pass-kernel lookup is still absent (the analysis entry was not
 *                                  called), and the two protocols the built-in entry registers
 *                                  answer without a module being imported
 *   camel-installcheck --load-module <path>
 *                                  the loader is asked about one `.cmo`: the report says which
 *                                  entry that file provides
 *   camel-installcheck --fact-kinds [--without-analysis]
 *                                  a kind of fact is asked for by name after installing: the
 *                                  language's `core.effects` is registered by the kernel's analysis
 *                                  entry, so a host that installed it knows the name before any
 *                                  store exists. `--without-analysis` asks the same question of a
 *                                  host that installed only the kernel, where the name is unknown.
 *   camel-installcheck --camel-pass <path> <function> [--with-compiler]
 *                                  a pass written in Camel is named the way the pipeline names one
 *                                  (`<file stem>::<function>`): answering that name loads the
 *                                  module, so a host with no compiler provider gets the report
 *                                  about the compiler rather than one about the pass. With
 *                                  `--with-compiler` the same name is answered with the provider
 *                                  handed over: the control that says the red is the provider's
 *                                  absence and not the name.
 *   camel-installcheck --apply-camel-pass <program> <module> <function>
 *                                  the same pass, applied to the program with the standard library
 *                                  never installed: building the pass needs the compiler, running it
 *                                  needs the reference executor the standard library's entry
 *                                  registers, so the report is what a host without that executor
 *                                  gets instead of a call into nothing.
 *   camel-installcheck --compiler-only <program>
 *                                  the compiler's entry is the only install entry the host calls:
 *                                  so the kernel's three entries and the compiler are in and the
 *                                  standard library is not, and a program written in Camel is
 *                                  compiled with the prelude -- the reading is that a host with
 *                                  the kernel's registrations alone can build both.
 *   camel-installcheck --manifest
 *                                  the three paths a consumer takes, each printed as the list it
 *                                  installs: the host's start-up (the kernel's three entries, then
 *                                  the standard library's, with the number each table carries and,
 *                                  for the kernel, the pass-kernel store and a fact kind read back
 *                                  after the entry), one module imported from the install root a
 *                                  case runs with, and the compiler installed once when it is first
 *                                  wanted.
 *
 * Both halves run the same steps (`useRuntime`); only the call at the start differs, which is what
 * makes the pair a reading of the entry rather than of two programs.
 *
 * This is a test host and not a shipping tool, and one of its modes reaches a header that is not
 * under `src/kernel/include`: naming a pass the way a pipeline names one needs the resolution the
 * executor layer declares to the pass table's callers (`kernel/execute/camel_pass.h`, on the tools'
 * include path). A call like that is what the tools' export scan puts in libcamel's export list, so
 * a mode of this file is a commitment that the symbol stays exported for as long as the tool is
 * built. A host that is shipped would need the name to be a public entry instead.
 */

#include "camel/compile/module_source.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/module/dynamic.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/operator_table.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass_kernels.kernel.generated.h"
#include "camel/init.h"
#include "camel/registrations.kernel.analysis.generated.h"
#include "camel/registrations.kernel.builtin.generated.h"
#include "camel/facts/facts.h"
#include "camel/runtime/install.h"
#include "camel/runtime/program.h"
#include "camel/std/install.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/phase_timer.h"
// The pipeline's way to a pass written in Camel is the name-to-pass resolution, which the executor
// layer declares to the pass table's own callers rather than to a host: this tool is one of those
// callers, so it reaches the header where the resolution is declared (`src/kernel/execute`, on the
// tools' include path).
#include "kernel/execute/camel_pass.h"

// The standard library's two tables: the counts printed for its step are declared beside the tables
// that carry them, and `src` is one of the tools' include roots.
#include "stdlib/std/pass_kernels.std_module.generated.h"
#include "stdlib/std/registrations.gen.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

/// Creates a context and asks it for the builtin module the empty name stands for. This is the
/// smallest use of the runtime there is: the module's factory and the executor layer the context
/// hands a program to are both registered by the install entry.
int useRuntime(bool installFirst) {
    if (installFirst) {
        camel::boot();
        std::cout << "runtime: installed\n";
    }
    try {
        auto context = camel::core::context::Context::create(
            camel::core::context::EntryConfig{}, camel::core::error::DiagsConfig{});
        const auto globals = context->importModule("");
        if (!globals) {
            std::cout << "module: missing\n";
            std::cerr << "camel-installcheck: the context has no builtin module for the empty "
                         "name, and no diagnostic was raised\n";
            return 1;
        }
        std::cout << "module: present\n";
        return 0;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

/// The compiler is the third install entry, and it is not part of the kernel: this host installs the
/// kernel and the standard library, builds a context, and asks for a module written in Camel. The
/// report is the compiler's own code -- "this process has no compiler" -- and names the entry the
/// host did not call.
int useWithoutCompiler(const std::string &modulePath) {
    camel_install_kernel();
    camel_install_std();
    try {
        auto context = camel::core::context::Context::create(
            camel::core::context::EntryConfig{}, camel::core::error::DiagsConfig{});
        auto module = std::make_shared<camel::core::module::UserDefinedModule>(
            "prog", modulePath, context);
        module->compile();
        // The JSON form carries each diagnostic's code, which is what the plan asserts on.
        module->diagnostics()->dump(std::cout, /*json=*/true);
        return module->diagnostics()->hasErrors() ? 1 : 0;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

/// The directory a file is in, made absolute: the module roots below are handed to a context, and a
/// context resolves the names it is given against them, so a relative one would be resolved twice.
std::string directoryOf(const std::string &path) {
    std::error_code ec;
    std::filesystem::path full = std::filesystem::absolute(std::filesystem::path(path), ec);
    if (ec) full = std::filesystem::path(path);
    return full.parent_path().string();
}

/// The name a module written in `path` is known by: its file name without the extension.
std::string moduleNameOf(const std::string &path) {
    return std::filesystem::path(path).stem().string();
}

/// The module root the file given on the command line lives in: a program written beside it finds it
/// by name, which is what makes the two modes below read the file the plan named.
camel::core::context::EntryConfig configAround(const std::string &path) {
    camel::core::context::EntryConfig config;
    config.entryDir = directoryOf(path);
    config.searchPaths.push_back(directoryOf(path));
    return config;
}

/// Names a pass written in Camel the way the pipeline names one: `<module>::<function>`. Answering
/// the name loads the module it is in, and the load is what needs the compiler -- so a host that
/// installed the kernel and the standard library and handed no provider gets the report about the
/// compiler, from the same path a pipeline takes, rather than one about the pass.
int useNamedCamelPass(const std::string &modulePath, const std::string &function, bool withCompiler) {
    camel_install_kernel();
    camel_install_std();
    if (withCompiler) camel::core::module::setCompilerProvider(camel_install_compiler);
    std::cout << "step: provider " << (withCompiler ? "handed over" : "absent") << "\n";
    try {
        auto context = camel::core::context::Context::create(
            configAround(modulePath), camel::core::error::DiagsConfig{});
        std::string problem;
        std::optional<camel::core::error::DiagLabel> errorLocation;
        camel::execute::MissingCamelPass missing;
        std::cout << "step: naming " << moduleNameOf(modulePath) << "::" << function << " from "
                  << directoryOf(modulePath) << "\n";
        camel::execute::registerCamelPass(
            context, moduleNameOf(modulePath), function, problem, &errorLocation, &missing);
        std::cout << "pass: " << (problem.empty() ? "registered" : "refused") << "\n";
        if (!problem.empty()) std::cout << "reason: " << problem << "\n";
        std::cout << "missing: moduleHasNoSuchPass=" << (missing.moduleHasNoSuchPass ? 1 : 0)
                  << " declaresUnexported=" << (missing.declaresUnexported ? 1 : 0)
                  << " provided=" << missing.provided.size() << "\n";
        // The load that answered the name reports why it could not be read; the report is the
        // module's own, so it is dumped the way the entry above dumps the one it asked for.
        bool reported = false;
        std::cout << "modules: " << context->allUserModules().size() << "\n";
        for (const auto &module : context->allUserModules()) {
            auto written = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(module);
            if (!written || !written->diagnostics()) continue;
            std::cout << "module: " << written->name() << " errors="
                      << (written->diagnostics()->hasErrors() ? "yes" : "no") << "\n";
            if (!written->diagnostics()->hasErrors()) continue;
            written->diagnostics()->dump(std::cout, /*json=*/true);
            reported = true;
        }
        return (reported || !problem.empty()) ? 1 : 0;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

/// Counts the calls to the provider, so that "installed once" is a number and not an impression.
std::atomic<int> providerCalls{0};
/// The concurrent install holds the first caller inside the provider until the second has asked;
/// every other mode leaves the gate closed.
std::atomic<bool> providerGate{false};
std::atomic<bool> providerEntered{false};
std::atomic<bool> providerRelease{false};

void countedProvider() {
    providerCalls.fetch_add(1);
    if (providerGate.load(std::memory_order_acquire)) {
        providerEntered.store(true, std::memory_order_release);
        while (!providerRelease.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
    }
    camel_install_compiler();
}

/// Two threads ask for the compiler before it is installed: the first is held in the provider while
/// the second asks, so both are in `installCompilerIfNeeded()` before the service exists; the
/// double check under the loader lock is what makes the provider run once, and both callers see one
/// loader. The phase recorder follows the thread that opens the phase (`phase_timer.h#enableRecording`), so
/// the first caller is the one that enables recording; the phase row is therefore the install
/// itself and not a scope opened on a thread the recorder ignores.
int useConcurrentInstall() {
    camel::boot();
    camel::core::module::setCompilerProvider(&countedProvider);
    providerGate.store(true, std::memory_order_release);
    providerEntered.store(false, std::memory_order_release);
    providerRelease.store(false, std::memory_order_release);
    bool firstLoader = false;
    bool secondLoader = false;
    std::atomic<bool> secondAsked{false};
    std::thread first([&] {
        camel::utils::phase::enableRecording();
        firstLoader = camel::core::module::installCompilerIfNeeded();
    });
    while (!providerEntered.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::thread second([&] {
        secondAsked.store(true, std::memory_order_release);
        secondLoader = camel::core::module::installCompilerIfNeeded();
    });
    while (!secondAsked.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    // Give the second caller time to reach the loader lock while the provider is still running;
    // the readings do not depend on it (both callers return true either way), but the overlap is
    // what makes "asked while the install was running" true of this run and not only of its code.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    providerRelease.store(true, std::memory_order_release);
    first.join();
    second.join();
    providerGate.store(false, std::memory_order_release);

    int compilerLoadRows   = 0;
    bool compilerLoadDetail = false;
    for (const auto &row : camel::utils::phase::snapshot()) {
        if (row.name != "compiler_load") continue;
        ++compilerLoadRows;
        if (!row.detail.empty()) compilerLoadDetail = true;
    }
    const auto *service = camel::core::module::compilerService();
    std::cout << "provider calls: " << providerCalls.load() << "\n";
    std::cout << "first caller: " << (firstLoader ? "installed" : "missing") << "\n";
    std::cout << "second caller: " << (secondLoader ? "installed" : "missing") << "\n";
    std::cout << "service: " << (service != nullptr && service->complete() ? "whole" : "absent")
              << "\n";
    std::cout << "compiler_load rows: " << compilerLoadRows << "\n";
    return (providerCalls.load() == 1 && firstLoader && secondLoader && service != nullptr &&
            service->complete() && compilerLoadRows == 1 && !compilerLoadDetail)
               ? 0
               : 1;
}

/// Loads one `.cmo` by path, so that the loader's answer about a file is a reading rather than a
/// claim: a file that exports the entry named after the module it was asked for is the shape this
/// tree builds, and one that exports the generic entry is the shape a module built elsewhere has.
/// The loader reports the first thing it could not use, so the report says which entry the file
/// provides: "returned null" means an entry was found and called, "has no entry" means none was.
int loadModuleEntry(const std::string &path) {
    camel::boot();
    try {
        auto context = camel::core::context::Context::create(
            camel::core::context::EntryConfig{}, camel::core::error::DiagsConfig{});
        std::string error;
        auto module = camel::core::module::loadCmoModule("plainentry", path, context, &error);
        if (module) {
            std::cout << "load: created\n";
            return 0;
        }
        std::cout << "load: " << error << "\n";
        // The entry was reached when the report is the one the call produced; a file with neither
        // entry never gets that far.
        return error.find("camel_module_create returned null") != std::string::npos ? 0 : 1;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

/// Whether the kernel's own pass kernel (`std:run`) is actually filed. The table's `kernelCount()`
/// is a constant and would print the same number whether or not the entry walked it; this asks the
/// store and the operator table for the entry's effect instead. Before the analysis entry has run
/// the lookup is not installed, so the answer is false and the question is not asked of a missing
/// store.
bool kernelPassKernelInstalled() {
    if (!::passKernelLookupInstalled()) {
        return false;
    }
    return ::passKernelOf(camel::core::OperatorTable::instance().intern("std:run")) != nullptr;
}

/// The three paths a consumer takes, each printed as the list it installs.
///
/// The start-up steps are the entries themselves, called in the order the design gives: the kernel's
/// three, then the standard library's. The table constants name what each table carries; the
/// kernel's own effect is read from the store (`kernelPassKernelInstalled()`, a fact kind's name
/// from `findKind`), because a constant would print the same thing before and after an entry did
/// nothing. The module step imports a module the install ships (found by name under the install
/// root, so no fixture is written for it) and prints how many modules the context holds before and
/// after, which is the import's answer and not a count of files. The compiler step asks for the
/// service twice through the kernel and prints how many times the provider ran: one is the path's
/// reading, two would mean the install ran twice.
int printManifest() {
    std::cout << "path: host startup\n";
    camel_install_kernel();
    std::cout << "step 1: camel_install_kernel pass-kernels="
              << (kernelPassKernelInstalled() ? 1 : 0)
              << " pass-kernel-lookup=" << (::passKernelLookupInstalled() ? "present" : "absent")
              << "\n";
    camel_install_builtin();
    std::cout << "step 2: camel_install_builtin builtin-modules="
              << ::camel::registrations::kernel::builtinModuleFactoryCount() << "\n";
    camel_install_kernel_analysis();
    std::cout << "step 3: camel_install_kernel_analysis fact-kinds="
              << ::camel::registrations::kernel::factKindCount()
              << " core.effects="
              << (camel::facts::findKind("core.effects") != camel::facts::kNoKind ? "registered"
                                                                                    : "absent")
              << " pass-kernels=" << (kernelPassKernelInstalled() ? 1 : 0) << "\n";
    camel_install_std();
    std::cout << "step 4: camel_install_std pass-kernels="
              << ::camel::pass_kernels::std_module::kernelCount()
              << " graph-callers=" << ::camel::registrations::std::graphCallerCount()
              << " pass-call-operators=" << ::camel::registrations::std::passCallOperatorCount()
              << " fact-kinds=" << ::camel::registrations::std::factKindCount() << "\n";
    // The provider is handed over here, the way a host's start-up does it, and not before: the
    // compiler step below is what makes it run.
    camel::core::module::setCompilerProvider(&countedProvider);
    std::cout << "step 5: provider handed over\n";

    std::cout << "path: module import\n";
    try {
        // The install root a case runs with holds one `.cmo` per module the build shipped; the
        // directory that has the one this step imports is the module root, and asking the install
        // for it keeps a fixture out of the tree (`CAMEL_HOME` is what every case runs with).
        camel::core::context::EntryConfig config;
        const char *home = std::getenv("CAMEL_HOME");
        std::string moduleRoot;
        if (home) {
            for (const char *sub : {"libs", "modules", "stdlib", ""}) {
                const std::filesystem::path dir =
                    *sub ? std::filesystem::path(home) / sub : std::filesystem::path(home);
                std::error_code ec;
                if (std::filesystem::exists(dir / "math.cmo", ec)) {
                    moduleRoot = dir.string();
                    config.searchPaths.push_back(moduleRoot);
                    break;
                }
            }
        }
        std::cout << "step 1: module root=" << (moduleRoot.empty() ? "none" : moduleRoot.c_str())
                  << "\n";
        auto context =
            camel::core::context::Context::create(config, camel::core::error::DiagsConfig{});
        const std::size_t before = context->allUserModules().size();
        std::cout << "step 2: context created, modules=" << before << "\n";
        if (moduleRoot.empty()) {
            std::cout << "step 3: no module root to import from: this step is not read here\n";
        } else {
            const auto module = context->importModule("math");
            const std::size_t after = context->allUserModules().size();
            std::cout << "step 3: import math -> " << (module ? "created" : "failed")
                      << ", modules " << before << "->" << after << "\n";
        }
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }

    std::cout << "path: first compile use\n";
    const bool first  = camel::core::module::installCompilerIfNeeded();
    const bool second = camel::core::module::installCompilerIfNeeded();
    std::cout << "step 1: provider calls=" << providerCalls.load()
              << " first=" << (first ? "installed" : "missing")
              << " second=" << (second ? "installed" : "missing") << "\n";
    return first && second && providerCalls.load() == 1 ? 0 : 1;
}

/// A host whose only install call is the compiler's: `camel_install_compiler()` installs the
/// kernel's three entries and the compiler, so the kernel's registrations are there and the
/// standard library's are not. A program written in Camel is compiled the way a host compiles the
/// file it was given: the prelude is declared and the program's graph is built, with no report.
int useCompilerOnly(const std::string &programPath) {
    camel_install_compiler();
    std::cout << "step: only the compiler's entry called\n";
    try {
        camel::core::context::EntryConfig config = configAround(programPath);
        config.entryFile                          = programPath;
        // The prelude is installed with the standard library, not beside the program: the context
        // is given the module roots the command line would give it, so a host that installed the
        // compiler and not the standard library still finds the declaration file. Installing the
        // standard library's registrations and finding its declaration file are different acts.
        const auto roots = camel::utils::buildModuleSearchPaths(directoryOf(programPath));
        config.searchPaths.insert(config.searchPaths.end(), roots.begin(), roots.end());
        auto context =
            camel::core::context::Context::create(config, camel::core::error::DiagsConfig{});
        const bool kernelProtocol = context->execMgr().findWithoutImport(":op/itol").has_value();
        const bool stdProtocol    = context->execMgr().findWithoutImport("std:op/add_i").has_value();
        std::cout << "kernel: " << (kernelProtocol ? "installed" : "missing") << "\n";
        std::cout << "std: " << (stdProtocol ? "installed" : "absent") << "\n";
        auto module = std::make_shared<camel::core::module::UserDefinedModule>(
            moduleNameOf(programPath), programPath, context);
        context->setMainModule(module);
        camel::core::module::compileForLoad(module, camel::core::module::CompileStage::Done);
        const auto prelude = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(
            context->preludeModule());
        if (module->diagnostics()->hasErrors()) {
            module->diagnostics()->dump(std::cout, /*json=*/false);
            // A failed build reports the prelude's errors at the import that needed it; the
            // prelude's own report names the declaration that was refused, so print it beside the
            // import's error.
            if (prelude != nullptr && prelude->diagnostics() != nullptr &&
                prelude->diagnostics()->hasErrors()) {
                prelude->diagnostics()->dump(std::cout, /*json=*/false);
            }
            return 1;
        }
        // The prelude is declared with every program: `checkPreludeDeclarations()` compiles it to
        // Declared, and building the program builds its graph as well. "compiled" reads that
        // declaration and that no error was recorded for it.
        const bool preludeCompiled = prelude != nullptr && prelude->diagnostics() != nullptr &&
                                     !prelude->diagnostics()->hasErrors() &&
                                     prelude->stage() >= camel::core::module::CompileStage::Declared;
        if (!preludeCompiled && prelude != nullptr && prelude->diagnostics() != nullptr &&
            prelude->diagnostics()->hasErrors()) {
            prelude->diagnostics()->dump(std::cout, /*json=*/false);
        }
        std::cout << "prelude: " << (preludeCompiled ? "compiled" : "missing") << "\n";
        const camel::runtime::Program *program =
            context->entryProgram(camel::compile::entryProgramAssembly(context));
        std::cout << "program: "
                  << (program != nullptr && program->root() != nullptr ? "encoded" : "absent")
                  << "\n";
        return (kernelProtocol && !stdProtocol && preludeCompiled && program != nullptr &&
                program->root() != nullptr)
                   ? 0
                   : 1;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

/// A host that installs the kernel's entries and the compiler, and never the standard library: a
/// pass written in Camel is applied to a program with no reference executor installed. Building the
/// pass needs only the compiler; running it needs the executor the standard library's entry
/// registers, so what a host without that executor gets is the answer this mode reads.
int applyCamelPassWithoutExecutor(
    const std::string &programPath, const std::string &passModulePath, const std::string &function) {
    camel_install_kernel();
    camel_install_builtin();
    camel_install_kernel_analysis();
    camel_install_compiler();
    std::cout << "step: kernel and compiler installed, standard library not installed\n";
    try {
        camel::core::context::EntryConfig config = configAround(programPath);
        config.entryFile                          = programPath;
        auto context =
            camel::core::context::Context::create(config, camel::core::error::DiagsConfig{});
        // The entry module is compiled here, the way a host compiles the file it was given: what
        // the pass is applied to is this module's program.
        auto module = std::make_shared<camel::core::module::UserDefinedModule>(
            moduleNameOf(programPath), programPath, context);
        context->setMainModule(module);
        camel::core::module::compileForLoad(module, camel::core::module::CompileStage::Done);
        if (module->diagnostics()->hasErrors()) {
            module->diagnostics()->dump(std::cout, /*json=*/false);
            return 1;
        }
        const camel::runtime::Program *program =
            context->entryProgram(camel::compile::entryProgramAssembly(context));
        std::cout << "program: "
                  << (program != nullptr && program->root() != nullptr ? "encoded" : "absent")
                  << "\n";
        const std::string pass = moduleNameOf(passModulePath) + "::" + function;
        std::cout << "step: naming " << pass << "\n";
        const std::vector<std::string> passes{pass};
        requireKnownPasses(passes, context);
        const PassApplyResult result = applyPassesDetailed(program, passes, context, std::cout);
        if (result.errored()) {
            return camel::execute::reportPassErrorValue(context, result.errorValue, false);
        }
        std::cout << "pass: " << (result.failed() ? "failed" : "ran") << "\n";
        return result.failed() ? 1 : 0;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

} // namespace

/// The kinds the kernel itself defines are installed by the kernel's analysis entry, and a name is
/// how a reader asks for one. This host installs the kernel and then asks for a kind by name: no
/// context and no store exists yet, so the answer is the registration and not a fact that was
/// computed and cached. Without the analysis entry the same question is asked of a host that has
/// only the kernel, which is the control: the name is then unknown, and that is what the entry
/// changing it means.
int askFactKind(bool withAnalysis) {
    camel_install_kernel();
    if (withAnalysis) {
        camel_install_kernel_analysis();
    }
    std::cout << "step: kernel installed"
              << (withAnalysis ? ", analysis installed" : ", analysis not installed") << "\n";
    const camel::facts::KindId kind = camel::facts::findKind("core.effects");
    const bool registered = kind != camel::facts::kNoKind;
    std::cout << "fact-kind: core.effects=" << (registered ? "registered" : "absent") << "\n";
    if (!registered) {
        std::cout << "reason: no kind is registered under that key\n";
    }
    return registered ? 0 : 1;
}

/// The kernel's two entries and no other: install them, build a context, and report. A closed
/// program's host installs the kernel and its built-in modules and never the standard library, so
/// this is the smallest use of the runtime a context can be made in. `Context::create` imports the
/// built-in module the empty name stands for, and that factory is the built-in entry's, so the
/// kernel's entry alone is not enough for one.
///
/// The two protocols the built-in entry registers are then asked of the context without importing
/// anything: `findWithoutImport` reads the registration table and never imports the module a
/// protocol names, so a line that says `found` is the registry's answer and not a module's load.
/// The analysis entry is not called, so the pass-kernel lookup must still be absent: building a
/// deployment context is not installing the analysis half.
int useKernelOnly() {
    camel_install_kernel();
    std::cout << "kernel: installed\n";
    camel_install_builtin();
    std::cout << "builtin: installed\n";
    std::cout << "pass-kernels: " << (::passKernelLookupInstalled() ? "installed" : "absent")
              << "\n";
    try {
        auto context = camel::core::context::Context::create(
            camel::core::context::EntryConfig{}, camel::core::error::DiagsConfig{});
        std::cout << "context: created\n";
        // The core operators' protocol is the empty one: `op/itol` is one of the core's operators.
        const bool core  = context->execMgr().findWithoutImport(":op/itol").has_value();
        // The built-in operators' `array` protocol: `shape` is one of its operators.
        const bool array = context->execMgr().findWithoutImport("array:shape").has_value();
        std::cout << "protocol \"\": " << (core ? "found" : "missing") << "\n";
        std::cout << "protocol array: " << (array ? "found" : "missing") << "\n";
        // The control, in the same run: `std` is the standard library's protocol and no kernel
        // entry installs it, so the same question about it answers `missing`. A registry that
        // answered `found` for anything it was asked would make the two lines above meaningless.
        const bool stdProtocol = context->execMgr().findWithoutImport("std:op/add_i").has_value();
        std::cout << "protocol std: " << (stdProtocol ? "found" : "missing") << "\n";
        return context && core && array && !stdProtocol ? 0 : 1;
    } catch (camel::core::error::Diagnostic &d) {
        std::cerr << d.toText() << std::endl;
        return 1;
    }
}

int main(int argc, char **argv) {
    camel::initialize();
    bool installFirst = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--install") {
            installFirst = true;
        } else if (argument == "--compiler-only" && i + 1 < argc) {
            return useCompilerOnly(argv[++i]);
        } else if (argument == "--without-compiler" && i + 1 < argc) {
            return useWithoutCompiler(argv[++i]);
        } else if (argument == "--concurrent-install") {
            return useConcurrentInstall();
        } else if (argument == "--load-module" && i + 1 < argc) {
            return loadModuleEntry(argv[++i]);
        } else if (argument == "--manifest") {
            return printManifest();
        } else if (argument == "--kernel-only") {
            return useKernelOnly();
        } else if (argument == "--fact-kinds") {
            // `--without-analysis` on the same command asks the one question that says where the
            // answer comes from: a host with only the kernel knows no kind.
            const bool withAnalysis =
                !(i + 1 < argc && std::string_view(argv[i + 1]) == "--without-analysis");
            return askFactKind(withAnalysis);
        } else if (argument == "--apply-camel-pass" && i + 3 < argc) {
            const std::string programPath    = argv[++i];
            const std::string modulePath     = argv[++i];
            const std::string function       = argv[++i];
            return applyCamelPassWithoutExecutor(programPath, modulePath, function);
        } else if (argument == "--camel-pass" && i + 2 < argc) {
            const std::string modulePath = argv[++i];
            const std::string function   = argv[++i];
            bool withCompiler            = false;
            if (i + 1 < argc && std::string(argv[i + 1]) == "--with-compiler") {
                withCompiler = true;
                ++i;
            }
            return useNamedCamelPass(modulePath, function, withCompiler);
        } else {
            std::cerr << "camel-installcheck: unknown argument '" << argument << "'\n";
            return 2;
        }
    }
    return useRuntime(installFirst);
}
