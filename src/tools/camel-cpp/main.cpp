// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-cpp: a Camel program to an executable, in one step.
 *
 *   camel-cpp <file.cml> [-o <executable>] [passes before std::cpp ...]
 *
 * It runs `camel <file.cml> [passes] std::cpp std::nop` (the `camel` next to this tool), so the
 * program is translated without being run, and gets the C++ of the program. It writes it next to
 * the executable as <name>.cpp, and builds it with the C++ compiler ($CXX, else c++ / clang++)
 * and the headers of the installation ($CAMEL_HOME/include). A standalone program needs nothing
 * else; a program that uses operators of runtime modules carries a `CAMEL_LINK` manifest at the
 * top of its C++ and is linked against the kernel, the module archives of its link closure and
 * std from the installation, statically. It needs no module file and no shared Camel library when
 * it runs (docs/design/cpp-standalone/README.cn.md section 10).
 */

#include "camel/utils/install_layout.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

namespace {

std::string quoted(const fs::path &p) { return "\"" + p.string() + "\""; }

int runCommand(const std::string &command) {
    std::cerr << "[camel-cpp] " << command << std::endl;
#ifdef _WIN32
    // cmd.exe drops the outer quotes of a command that starts with a quote.
    return std::system(("\"" + command + "\"").c_str());
#else
    const int status = std::system(command.c_str());
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

std::string compiler() {
    if (const char *cxx = std::getenv("CXX"); cxx != nullptr && *cxx != '\0') {
        return cxx;
    }
#ifdef _WIN32
    return "clang++";
#else
    return "c++";
#endif
}

struct LinkManifest {
    std::vector<std::string> modules;
    std::vector<std::string> libraries;
    bool open = false;
};

std::vector<std::string> commaList(const std::string &text) {
    std::vector<std::string> items;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end  = text.find(',', start);
        const std::string item = text.substr(start, end == std::string::npos ? end : end - start);
        if (!item.empty()) {
            items.push_back(item);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return items;
}

/// The machine-readable line `std::cpp` writes at the top of a bridged program:
/// `// CAMEL_LINK: modules=<names>; libraries=<names>; open=<0|1>`.
std::optional<LinkManifest> readLinkManifest(const std::string &text) {
    constexpr std::string_view prefix = "// CAMEL_LINK:";
    const std::size_t at              = text.find(prefix);
    if (at == std::string::npos) {
        return std::nullopt;
    }
    const std::size_t end  = text.find('\n', at);
    const std::string line = text.substr(at, end == std::string::npos ? end : end - at);
    LinkManifest manifest;
    std::size_t start = prefix.size();
    while (start < line.size()) {
        std::size_t stop = line.find(';', start);
        if (stop == std::string::npos) {
            stop = line.size();
        }
        std::string field = line.substr(start, stop - start);
        while (!field.empty() && (field.front() == ' ' || field.front() == '\t')) {
            field.erase(field.begin());
        }
        while (!field.empty() && (field.back() == ' ' || field.back() == '\t')) {
            field.pop_back();
        }
        const std::size_t equals = field.find('=');
        if (equals != std::string::npos) {
            const std::string key   = field.substr(0, equals);
            const std::string value = field.substr(equals + 1);
            if (key == "modules") {
                manifest.modules = commaList(value);
            } else if (key == "libraries") {
                manifest.libraries = commaList(value);
            } else if (key == "open") {
                manifest.open = value == "1";
            }
        }
        start = stop + 1;
    }
    return manifest;
}

std::string archiveLibrary(const std::string &name, const fs::path &lib) {
    auto archive = [&](const std::string &stem) {
#ifdef _WIN32
        return lib / (stem + ".lib");
#else
        return lib / ("lib" + stem + ".a");
#endif
    };
    if (name == "camel-kernel") {
#ifdef _WIN32
        return archive("camel-kernel-static");
#else
        return archive("camel-kernel");
#endif
    }
    if (name == "camel-std") {
#ifdef _WIN32
        return archive("camel-std-static");
#else
        return archive("camel-std");
#endif
    }
    if (name == "fmt") {
        return archive("fmt");
    }
    if (name.starts_with("camel-module-")) {
#ifdef _WIN32
        return archive(name + "-static");
#else
        return archive(name);
#endif
    }
    return {};
}

} // namespace

int main(int argc, char *argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: camel-cpp <file.cml> [-o <executable>] [passes before std::cpp ...]\n";
        return 2;
    }
    const fs::path source = argv[1];
    fs::path executable   = source.stem();
#ifdef _WIN32
    executable += ".exe";
#endif
    std::vector<std::string> passes;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc) {
            executable = argv[++i];
        } else {
            passes.push_back(arg);
        }
    }

    const fs::path home = camel::utils::resolveInstallRoot();
    fs::path tool       = camel::utils::detail::executableDirectoryRaw() / "camel";
#ifdef _WIN32
    tool += ".exe";
#endif
    if (!fs::exists(tool)) {
        tool = home / "bin" / tool.filename();
    }
    fs::path cpp = executable;
    cpp.replace_extension(".cpp");

    std::string translate = quoted(tool) + " " + quoted(source);
    for (const std::string &p : passes) {
        translate += " " + p;
    }
    translate += " std::cpp std::nop > " + quoted(cpp);
    if (runCommand(translate) != 0) {
        std::cerr << "[camel-cpp] std::cpp did not translate " << source << std::endl;
        return 1;
    }

    std::ifstream in(cpp);
    std::stringstream text;
    text << in.rdbuf();
    const std::string generated                = text.str();
    const std::optional<LinkManifest> manifest = readLinkManifest(generated);
    const bool bridged = generated.find("camel/standalone/bridge.h") != std::string::npos;
    if (bridged && !manifest) {
        std::cerr << "[camel-cpp] " << cpp
                  << " uses runtime modules but carries no CAMEL_LINK manifest" << std::endl;
        return 1;
    }
    if (manifest && manifest->open) {
        std::cerr << "[camel-cpp] open programs (link=open) are not linked yet" << std::endl;
        return 1;
    }

    std::string build = compiler() + " -std=c++20 -O2 -ffp-contract=off -I" +
                        quoted(home / "include") + " " + quoted(cpp) + " -o " + quoted(executable);
    if (manifest) {
        // The executable carries the kernel, the modules and std statically. The manifest names
        // those archives in link order; the installation holds them beside the headers.
        const fs::path lib = home / "libs";
#ifndef _WIN32
        // The archives were built against the C++ runtime the installation ships beside them;
        // naming that runtime first keeps a host's older libstdc++ from being linked instead.
        const fs::path shipped = lib / "libstdc++.so.6";
        if (fs::exists(shipped)) {
            build += " " + quoted(shipped) + " -Wl,-rpath," + quoted(lib);
        }
#endif
        for (const std::string &name : manifest->libraries) {
            const fs::path archive = archiveLibrary(name, lib);
            if (archive.empty()) {
                std::cerr << "[camel-cpp] the link manifest names an unknown library '" << name
                          << "'" << std::endl;
                return 1;
            }
            if (!fs::exists(archive)) {
                std::cerr << "[camel-cpp] the link manifest names " << archive.string()
                          << ", which is not installed" << std::endl;
                return 1;
            }
            build += " " + quoted(archive);
        }
#ifndef _WIN32
        build += " -ldl -lpthread";
#endif
    }
    if (runCommand(build) != 0) {
        std::cerr << "[camel-cpp] the C++ compiler failed on " << cpp << std::endl;
        return 1;
    }
    std::cerr << "[camel-cpp] " << executable.string()
              << (manifest ? " (links the Camel runtime statically)" : " (standalone)")
              << std::endl;
    return 0;
}
