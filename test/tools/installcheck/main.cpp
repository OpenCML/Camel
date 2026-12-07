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
 *
 * Both halves run the same steps (`useRuntime`); only the call at the start differs, which is what
 * makes the pair a reading of the entry rather than of two programs.
 */

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/init.h"
#include "camel/runtime/install.h"

#include <iostream>
#include <string>

namespace {

/// Creates a context and asks it for the builtin module the empty name stands for. This is the
/// smallest use of the runtime there is: the module's factory and the executor layer the context
/// hands a program to are both registered by the install entry.
int useRuntime(bool installFirst) {
    if (installFirst) {
        camel::runtime::install();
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

} // namespace

int main(int argc, char **argv) {
    camel::initialize();
    bool installFirst = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--install") {
            installFirst = true;
        } else {
            std::cerr << "camel-installcheck: unknown argument '" << argument << "'\n";
            return 2;
        }
    }
    return useRuntime(installFirst);
}