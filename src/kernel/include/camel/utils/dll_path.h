// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/install_layout.h"

#include <filesystem>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <cstdlib>
#include <limits.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <cstdlib>
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#endif

namespace camel {
namespace utils {

/** Return the current process executable directory; return an empty path on failure. */
inline std::filesystem::path getExecutableDirectory() {
#ifdef _WIN32
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH))
        return {};
    std::filesystem::path p(path);
    return p.has_filename() ? p.parent_path() : p;
#elif defined(__linux__)
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0)
        return {};
    buf[len] = '\0';
    std::filesystem::path p(buf);
    return p.has_filename() ? p.parent_path() : p;
#elif defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0)
        return {};
    char resolved[PATH_MAX];
    if (realpath(buf, resolved) == nullptr)
        return {};
    std::filesystem::path p(resolved);
    return p.has_filename() ? p.parent_path() : p;
#else
    return {};
#endif
}

inline void addLibrarySearchPath(const std::filesystem::path &dir) {
    namespace fs = std::filesystem;
    if (dir.empty()) {
        return;
    }
    fs::path abs = fs::absolute(dir).lexically_normal();
#ifdef _WIN32
    if (SetDefaultDllDirectories(
            LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS)) {
        std::wstring ws = abs.wstring();
        if (!ws.empty() && ws.back() != L'/' && ws.back() != L'\\') {
            ws += L'\\';
        }
        AddDllDirectory(ws.c_str());
    }
#elif defined(__linux__)
    std::string key = "LD_LIBRARY_PATH";
#elif defined(__APPLE__)
    std::string key = "DYLD_LIBRARY_PATH";
#endif
#if defined(__linux__) || defined(__APPLE__)
    std::string append   = abs.string();
    const char *existing = std::getenv(key.c_str());
    if (existing && existing[0]) {
        append += ":";
        append += existing;
    }
    setenv(key.c_str(), append.c_str(), 1);
#endif
}

/// SDK tools only: derive library search paths from the unified InstallRoot.
inline void setupLibrarySearchPathForHost() {
#ifdef _WIN32
    if (!SetDefaultDllDirectories(
            LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS)) {
        auto dirs = buildHostLibrarySearchDirs();
        if (dirs.size() > 1) {
            SetDllDirectoryW(dirs[1].wstring().c_str());
        }
        return;
    }
#endif
    for (const auto &dir : buildHostLibrarySearchDirs()) {
        addLibrarySearchPath(dir);
    }
}

/// App-side setup: put the installation's own library directories where the loader looks, for
/// camel-cpp-built executables that may be deployed anywhere.
///
/// The directories, and their order, are the ones `buildAppLibrarySearchDirs` derives
/// (install_layout.h): the running executable's directory first, then the installation root and its
/// `libs` and `bin`. The root is `CAMEL_HOME` when it is set and names an installation; otherwise
/// it is derived from where `libcamel` or the executable sits, and the call throws when neither
/// directory can be read. It is never the current directory: the root is a property of the
/// installation, not of where the shell happened to stand (see `resolveInstallRoot`).
inline void setupLibrarySearchPathForApp() {
#ifdef _WIN32
    if (!SetDefaultDllDirectories(
            LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS)) {
        auto dirs = buildAppLibrarySearchDirs();
        if (dirs.size() > 1) {
            SetDllDirectoryW(dirs[1].wstring().c_str());
        }
        return;
    }
#endif
    for (const auto &dir : buildAppLibrarySearchDirs()) {
        addLibrarySearchPath(dir);
    }
}

} // namespace utils
} // namespace camel
