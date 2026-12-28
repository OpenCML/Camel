// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/*
 * The module cache switches, at the one place where a tool reads them.
 *
 * `--no-cache`, `--cache-dir` and `--cache-root-only` have to hold before the first module is
 * loaded, so they are taken out of the command line before a tool's own argument parser runs. The
 * command line and the debugger share this reading, the section of their help, and the words a
 * process hands to its child, so the two entry points cannot drift apart.
 */

#include "camel/compile/cache/unit_cache.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel_cli {

/// The cache switches a command line named.
struct CacheOptions {
    bool noCache = false;
    /// `--cache-root-only`: read only the root `--cache-dir` names, never the cache beside a
    /// source.
    bool rootOnly = false;
    /// The root `--cache-dir` named; empty when it was not given.
    std::string cacheDir;
};

/// The CACHING section of the command line's help.
inline const char *cacheOptionsHelp() {
    return "\nCACHING\n"
           "        --no-cache            compile every unit and use no cache file: the module "
           "cache\n"
           "                              (docs/design/modules/cache.cn.md) reads and writes "
           "nothing\n"
           "        --cache-dir <path>    where the module cache writes and looks first (default: "
           "__cmc__\n"
           "        --cache-dir=<path>    beside each source); a unit lands at "
           "<path>/<stem>-<eight "
           "hex\n"
           "                              digits>.cmc, and a miss there reads the cache beside the "
           "source\n"
           "        --cache-root-only     read and write the cache only under --cache-dir: a run "
           "that\n"
           "                              starts with no cache anywhere (needs --cache-dir)\n";
}

/// Takes `--no-cache`, `--cache-dir <path>`, `--cache-dir=<path>` and `--cache-root-only` out of
/// `arguments`, whose first word is the program name, and returns the words that remain. The
/// option forms, the order in which they are read, and the error line for a missing directory are
/// the command line's. `error` is the complete line to print when the options cannot be read.
inline std::vector<std::string> takeCacheOptions(
    const std::vector<std::string> &arguments, CacheOptions &options, std::string &error) {
    std::vector<std::string> remaining;
    remaining.reserve(arguments.size());
    if (!arguments.empty()) {
        remaining.push_back(arguments.front());
    }
    for (size_t i = 1; i < arguments.size(); ++i) {
        const std::string &arg = arguments[i];
        if (arg == "--no-cache") {
            options.noCache = true;
        } else if (arg == "--cache-root-only") {
            options.rootOnly = true;
        } else if (arg == "--cache-dir") {
            if (i + 1 >= arguments.size()) {
                error = "Error: --cache-dir requires a directory.";
                return {};
            }
            options.cacheDir = arguments[++i];
        } else if (arg.starts_with("--cache-dir=")) {
            std::string dir = arg.substr(std::string_view("--cache-dir=").size());
            if (dir.empty()) {
                error = "Error: --cache-dir requires a directory.";
                return {};
            }
            options.cacheDir = std::move(dir);
        } else {
            remaining.push_back(arg);
        }
    }
    return remaining;
}

/// Puts the options in force before the first unit is asked about. `--no-cache` turns the read and
/// the write off together; a named directory is made and proved writable first, unless the cache
/// is off, and `--cache-root-only` makes that directory the one place the cache is read from too.
/// `error` is the complete line to print when the directory cannot be used.
inline bool applyCacheOptions(const CacheOptions &options, std::string &error) {
    if (options.noCache) {
        camel::compile::cache::setEnabled(false);
        return true;
    }
    if (options.rootOnly && options.cacheDir.empty()) {
        error = "Error: --cache-root-only requires --cache-dir.";
        return false;
    }
    if (!options.cacheDir.empty() && camel::compile::cache::enabled()) {
        std::string detail;
        if (!camel::compile::cache::prepareCacheDirectory(options.cacheDir, detail)) {
            error = "Error: --cache-dir '" + options.cacheDir + "': " + detail;
            return false;
        }
        camel::compile::cache::setCacheDirectory(options.cacheDir);
    }
    if (options.rootOnly && camel::compile::cache::enabled()) {
        camel::compile::cache::setCacheRootOnly(true);
    }
    return true;
}

/// Adds the words that put the same options in force in a child process.
inline void appendCacheOptions(std::vector<std::string> &arguments, const CacheOptions &options) {
    if (options.noCache) {
        arguments.push_back("--no-cache");
    } else if (!options.cacheDir.empty()) {
        arguments.push_back("--cache-dir");
        arguments.push_back(options.cacheDir);
        if (options.rootOnly) {
            arguments.push_back("--cache-root-only");
        }
    }
}

} // namespace camel_cli