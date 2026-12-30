// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-ls: the entry point. The server is in server.h, the transport in protocol.h, and
 * everything it knows about a program comes from camel/service/semantic.
 *
 *   camel-ls [--stdio]            serve the language server protocol on the standard streams
 *   camel-ls --dump-model <file>  print the semantic model of a file and exit (for debugging)
 *   camel-ls --time <file>        print how long building the model of a file takes
 *
 * The module cache is off unless `--cache-dir <path>` names its root; `--no-cache` keeps it off.
 */

#include "camel/compile/windows_parser_guard.h"
#include "server.h"

#include "cache_options.h"

#include "camel/core/mm.h"
#include "camel/init.h"
#include "camel/runtime/install.h"
#include "camel/utils/install_layout.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace mm = camel::core::mm;

static bool readFile(const std::string &path, std::string &text) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "camel-ls: cannot read " << path << "\n";
        return false;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    return true;
}

int main(int argc, char *argv[]) {
    // The cache switches have to hold before the first module is loaded, so they are taken out of
    // the command line before the mode arguments are read.
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        arguments.emplace_back(argv[i]);
    }
    camel_cli::CacheOptions cacheOptions;
    std::string cacheError;
    std::vector<std::string> remaining =
        camel_cli::takeCacheOptions(arguments, cacheOptions, cacheError);
    if (!cacheError.empty()) {
        std::cerr << cacheError << "\n";
        return 1;
    }
    // The server has no cache root of its own: without one it reads and writes no module cache, so
    // a user source never gets a `__cmc__` directory beside it. `--cache-dir` names the root;
    // `--no-cache` wins when both are given.
    if (cacheOptions.cacheDir.empty() && !cacheOptions.rootOnly) {
        cacheOptions.noCache = true;
    }

    // The runtime's construction is where the installation root is resolved, and a `CAMEL_HOME`
    // that names no installation is refused there (install_layout.h). A setting that is wrong is a
    // message about that setting; left uncaught it is an exception the program dies of, with the
    // reader left to work out which of them did it.
    std::unique_ptr<camel::ScopedRuntime> camelRuntime;
    try {
        camelRuntime = std::make_unique<camel::ScopedRuntime>();
    } catch (const std::exception &error) {
        std::cerr << "camel-ls: " << error.what() << "\n";
        return 1;
    }
    // The runtime has initialized the library, and no module is loaded yet. A root that cannot be
    // prepared is an error naming the path, not a cache quietly turned off.
    if (!camel_cli::applyCacheOptions(cacheOptions, cacheError)) {
        std::cerr << cacheError << "\n";
        return 1;
    }
    // The analysis this server runs builds a context and compiles modules, so it is a host: the
    // runtime's entry is called here, once, before the first analysis.
    camel::boot();
    camel_install_compiler_provider();

#ifdef _WIN32
    // LSP framing requires exact CRLF bytes; Windows text mode would translate
    // them and corrupt the protocol on both directions.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    (void)mm::autoSpace();
    (void)mm::metaSpace();
    (void)mm::permSpace();

    for (size_t i = 1; i < remaining.size(); ++i) {
        const std::string arg = remaining[i];
        if (arg == "--stdio") {
            continue; // the only transport
        }
        if ((arg == "--dump-model" || arg == "--time") && i + 1 < remaining.size()) {
            camel::service::semantic::AnalysisOptions options;
            options.path = remaining[i + 1];
            if (!readFile(options.path, options.text)) {
                return 1;
            }
            if (arg == "--dump-model") {
                std::cout << camel::service::semantic::analyze(options)->dump();
                return 0;
            }
            // Three ways, several times (the first run also loads the modules): the whole
            // model; the same compilation without a recorder, which is what `camel check`
            // does; the syntactic index alone.
            const auto timed = [&](bool compile, bool record) {
                options.compile  = compile;
                options.record   = record;
                const auto start = std::chrono::steady_clock::now();
                auto model       = camel::service::semantic::analyze(options);
                return std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - start)
                    .count();
            };
            for (int run = 0; run < 7; ++run) {
                const double model   = timed(true, true);
                const double compile = timed(true, false);
                const double syntax  = timed(false, false);
                std::cout << "model " << model << " ms  compile-only " << compile
                          << " ms  syntax-only " << syntax << " ms\n";
            }
            return 0;
        }
        std::cerr << "camel-ls: ignoring unknown argument: " << arg << "\n";
    }

    // Where the compiler this server drives lives: the `bin` of the installation root, and the root
    // is decided by the one function that decides it (`camelHomeProblem` / `resolveInstallRoot` in
    // install_layout.h) -- `CAMEL_HOME` when it is set and names an installation, else the
    // installation the running program was loaded from. A `CAMEL_HOME` that names nothing is
    // reported here; taking it as given would make this server drive a path that does not exist.
    std::string executableDir;
    try {
        executableDir = (camel::utils::resolveInstallRoot() / "bin").string();
    } catch (const std::exception &error) {
        std::cerr << "camel-ls: " << error.what() << "\n";
        return 1;
    }

    camel::ls::Transport transport(std::cin, std::cout);
    camel::ls::Server server(transport, executableDir, cacheOptions);
    const int code = server.run();
    // The reader thread may still be blocked in a read: leave without waiting for it.
    std::cout.flush();
    std::_Exit(code);
}
