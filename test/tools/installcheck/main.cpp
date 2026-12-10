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
 *   camel-installcheck --load-module <path>
 *                                  the loader is asked about one `.cmo`: the report says which
 *                                  entry that file provides
 *   camel-installcheck --fact-kinds [--without-analysis]
 *                                  a kind of fact is asked for by name after installing: the
 *                                  language's `core.effects` is registered by the kernel's analysis
 *                                  entry, so a host that installed it knows the name before any
 *                                  store exists. `--without-analysis` asks the same question of a
 *                                  host that installed only the kernel, where the name is unknown.
 *
 * Both halves run the same steps (`useRuntime`); only the call at the start differs, which is what
 * makes the pair a reading of the entry rather than of two programs.
 */

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/module/dynamic.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/execute/compiler_service.h"
#include "camel/init.h"
#include "camel/runtime/facts.h"
#include "camel/runtime/install.h"
#include "camel/std/install.h"

#include <atomic>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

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

/// Counts the calls to the provider, so that "installed once" is a number and not an impression.
std::atomic<int> providerCalls{0};

void countedProvider() {
    providerCalls.fetch_add(1);
    camel_install_compiler();
}

/// Two threads ask for the compiler at the same time, with nothing installed yet: the double check
/// under the loader lock is what makes the provider run once, and both callers see one loader.
int useConcurrentInstall() {
    camel::boot();
    camel::core::module::setCompilerProvider(&countedProvider);
    std::atomic<bool> go{false};
    bool firstLoader = false;
    bool secondLoader = false;
    std::thread first([&] {
        while (!go.load(std::memory_order_acquire)) {
        }
        firstLoader = camel::core::module::installCompilerIfNeeded();
    });
    std::thread second([&] {
        while (!go.load(std::memory_order_acquire)) {
        }
        secondLoader = camel::core::module::installCompilerIfNeeded();
    });
    go.store(true, std::memory_order_release);
    first.join();
    second.join();

    const auto *service = camel::execute::detail::compilerService();
    std::cout << "provider calls: " << providerCalls.load() << "\n";
    std::cout << "first caller: " << (firstLoader ? "installed" : "missing") << "\n";
    std::cout << "second caller: " << (secondLoader ? "installed" : "missing") << "\n";
    std::cout << "service: " << (service != nullptr && service->complete() ? "whole" : "absent")
              << "\n";
    return (providerCalls.load() == 1 && firstLoader && secondLoader && service != nullptr &&
            service->complete())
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
    const camel::runtime::fact::KindId kind = camel::runtime::fact::findKind("core.effects");
    const bool registered = kind != camel::runtime::fact::kNoKind;
    std::cout << "fact-kind: core.effects=" << (registered ? "registered" : "absent") << "\n";
    if (!registered) {
        std::cout << "reason: no kind is registered under that key\n";
    }
    return registered ? 0 : 1;
}

int main(int argc, char **argv) {
    camel::initialize();
    bool installFirst = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--install") {
            installFirst = true;
        } else if (argument == "--without-compiler" && i + 1 < argc) {
            return useWithoutCompiler(argv[++i]);
        } else if (argument == "--concurrent-install") {
            return useConcurrentInstall();
        } else if (argument == "--load-module" && i + 1 < argc) {
            return loadModuleEntry(argv[++i]);
        } else if (argument == "--fact-kinds") {
            // `--without-analysis` on the same command asks the one question that says where the
            // answer comes from: a host with only the kernel knows no kind.
            const bool withAnalysis =
                !(i + 1 < argc && std::string_view(argv[i + 1]) == "--without-analysis");
            return askFactKind(withAnalysis);
        } else {
            std::cerr << "camel-installcheck: unknown argument '" << argument << "'\n";
            return 2;
        }
    }
    return useRuntime(installFirst);
}