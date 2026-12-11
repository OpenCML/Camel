// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The two parts of `camel/utils/install_layout.h` whose callers all live in the library: the module
// roots a run searches, and the helper that puts a path in that list once. As inline definitions
// they were compiled into every tool that asks where a module may be, and a change to the order of
// the roots rebuilt all of them.
//
// The rest of the header stays inline on purpose: the cpp emitter is built as a program of its own
// with no runtime library linked into it, and it reads the installation through the executable and
// library directories and the `CAMEL_HOME` verdict.

#include "camel/utils/install_layout.h"

#include "camel/utils/env.h"
#include "camel/utils/path.h"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace camel::utils {

namespace detail {

void pushUniquePath(
    std::vector<std::string> &out, std::unordered_set<std::string> &seen,
    const std::filesystem::path &candidate, const std::filesystem::path &baseDir) {
    if (candidate.empty()) {
        return;
    }
    std::filesystem::path p = candidate;
    if (!p.is_absolute()) {
        if (!baseDir.empty()) {
            p = baseDir / p;
        } else {
            p = std::filesystem::current_path() / p;
        }
    }
    p               = std::filesystem::absolute(p).lexically_normal();
    std::string key = pathToUtf8(p);
    if (seen.insert(key).second) {
        out.push_back(key);
    }
}

} // namespace detail

std::vector<std::string>
buildModuleSearchPaths(const std::string &entryDir, const ModuleSearchPathOptions &opts) {
    namespace fs = std::filesystem;

    std::vector<std::string> paths;
    std::unordered_set<std::string> seen;
    fs::path baseEntry = entryDir.empty() ? fs::current_path() : pathFromUtf8(entryDir);
    baseEntry          = fs::absolute(baseEntry).lexically_normal();

    // The entry file's directory is *not* one of the roots: it is the entry program's own
    // directory, and a module's own directory comes before these roots (design principles
    // 10.2). Baking it in here made it a root for every library too, so a library's import
    // resolved differently depending on who imported it. The context puts the importing
    // module's directory in front of this list.
    //
    // `-I` / `--include`: the module roots, in command-line order, before every root that comes
    // from the environment. A relative root is resolved against the entry directory, like the
    // roots of CAMEL_PACKAGES below (the whole module root list has one base).
    for (const auto &item : opts.includeDirs) {
        detail::pushUniquePath(paths, seen, pathFromUtf8(item), baseEntry);
    }

    const auto appendEnvList = [&](const std::string &name) {
        for (const auto &item : detail::splitPathList(getEnv(name))) {
            detail::pushUniquePath(paths, seen, pathFromUtf8(item), baseEntry);
        }
    };

    if (opts.includeCamelPackages) {
        appendEnvList("CAMEL_PACKAGES");
    }

    std::string stdlib =
        opts.stdlibOverride.empty() ? getEnv("CAMEL_STD_LIB") : opts.stdlibOverride;
    if (!stdlib.empty()) {
        detail::pushUniquePath(paths, seen, pathFromUtf8(stdlib), baseEntry);
    }

    fs::path exeDir = detail::executableDirectoryRaw();
    if (opts.includeExecutableRelated) {
        if (exeDir.empty()) {
            // The roots next to the running executable are where an installation is found; without
            // the executable's directory they cannot be determined, and guessing the current
            // directory would make the roots depend on where the shell stood.
            throw std::runtime_error(
                "the directory of the running executable cannot be read, so the module roots next "
                "to it cannot be determined; set CAMEL_HOME to the installation root");
        }
        detail::pushUniquePath(paths, seen, exeDir);
        detail::pushUniquePath(paths, seen, exeDir / "stdlib");
        detail::pushUniquePath(paths, seen, exeDir.parent_path() / "stdlib");
    }

    if (opts.includeInstallRoot) {
        fs::path installRoot = resolveInstallRoot();
        detail::pushUniquePath(paths, seen, installRoot);
        detail::pushUniquePath(paths, seen, installRoot / "stdlib");
        detail::pushUniquePath(paths, seen, installRoot / "bin");
        detail::pushUniquePath(paths, seen, installRoot / "bin" / "stdlib");
    }
    return paths;
}

} // namespace camel::utils