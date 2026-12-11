// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/env.h"
#include "camel/utils/path.h"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#endif

#if defined(_WIN32) && !defined(CAMEL_DLL_EXPORTS)
#define CAMEL_INSTALL_LAYOUT_API __declspec(dllimport)
#elif defined(_WIN32)
#define CAMEL_INSTALL_LAYOUT_API __declspec(dllexport)
#else
#define CAMEL_INSTALL_LAYOUT_API
#endif

namespace camel::utils {

namespace detail {

/// The directory the running executable sits in, or an empty path when it cannot be read.
///
/// This one stays here, along with the library directory and the `CAMEL_HOME` verdict below: the
/// cpp emitter is built as a program of its own, with no library of the runtime linked into it, and
/// it reads the installation through these three. A definition in a translation unit would leave
/// that program with nothing to link against.
inline std::filesystem::path executableDirectoryRaw() {
#ifdef _WIN32
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) {
        return {};
    }
    std::filesystem::path p(path);
    return p.has_filename() ? p.parent_path() : p;
#elif defined(__linux__)
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0) {
        return {};
    }
    buf[len] = '\0';
    std::filesystem::path p(buf);
    return p.has_filename() ? p.parent_path() : p;
#elif defined(__APPLE__)
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0) {
        return {};
    }
    char resolved[PATH_MAX];
    if (realpath(buf, resolved) == nullptr) {
        return {};
    }
    std::filesystem::path p(resolved);
    return p.has_filename() ? p.parent_path() : p;
#else
    return {};
#endif
}

inline std::vector<std::string> splitPathList(const std::string &value) {
    std::vector<std::string> out;
    if (value.empty()) {
        return out;
    }
#ifdef _WIN32
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    size_t start = 0;
    while (start <= value.size()) {
        size_t end = value.find(sep, start);
        std::string token =
            (end == std::string::npos) ? value.substr(start) : value.substr(start, end - start);
        if (!token.empty()) {
            out.push_back(token);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return out;
}

/// Append `candidate` to `out` unless the same absolute, normalised path is already in it.
///
/// A relative candidate is taken against `baseDir` (the entry program's directory) and, without
/// one, against the working directory; `seen` is the set the caller keeps across the whole list.
CAMEL_INSTALL_LAYOUT_API void pushUniquePath(
    std::vector<std::string> &out, std::unordered_set<std::string> &seen,
    const std::filesystem::path &candidate, const std::filesystem::path &baseDir = {});

/// The directory holding the running copy of `libcamel`, or an empty path when it cannot be read.
///
/// A program that linked the runtime is not asking which executable it is: it is asking which
/// installation its own library came from. The address of this function is inside `libcamel`, so
/// the loader knows the file it was mapped from, and that file's directory is the installation's
/// `libs` (or `bin`, where a Windows build puts the DLL).
inline std::filesystem::path libraryDirectoryRaw() {
#if defined(_WIN32)
    HMODULE module  = nullptr;
    const auto self = reinterpret_cast<LPCWSTR>(&libraryDirectoryRaw);
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            self,
            &module)) {
        return {};
    }
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(module, path, MAX_PATH)) {
        return {};
    }
    const std::filesystem::path p(path);
    return p.has_filename() ? p.parent_path() : p;
#elif defined(__linux__) || defined(__APPLE__)
    Dl_info info{};
    if (dladdr(reinterpret_cast<void *>(&libraryDirectoryRaw), &info) == 0 ||
        info.dli_fname == nullptr) {
        return {};
    }
    const std::filesystem::path p(info.dli_fname);
    return p.has_filename() ? p.parent_path() : p;
#else
    return {};
#endif
}

} // namespace detail

struct ModuleSearchPathOptions {
    std::string stdlibOverride;
    /// Extra roots from `-I` / `--include`, in command-line order. They come first among the
    /// module roots and precede every environment-provided root (design principles 10.2: a
    /// module's own directory, then the `-I` roots in the order given, then the standard
    /// library; `CAMEL_PACKAGES` adds roots of the same kind as `-I`, after them).
    std::vector<std::string> includeDirs;
    bool includeInstallRoot       = true;
    bool includeExecutableRelated = true;
    bool includeCamelPackages     = true;
};

/// What is wrong with `CAMEL_HOME`, or an empty string when the variable is unset or names a
/// usable installation root.
///
/// The variable is the one way a user says which installation to run, and it is a switch of the
/// environment that *is* a switch of behaviour (design principles: a switch becomes an option, and
/// an illegal value is an error). Taking it as given would let a path that does not exist, or a
/// directory that is not an installation, silently produce a run whose module roots point nowhere,
/// and every import failed with "not found" long after anything mentioned `CAMEL_HOME`. The
/// directory must exist and hold at least one of the directories an installation has (`bin`,
/// `stdlib`, `libs`, `include`); the message names the variable and the path, so the run that
/// refuses says what to fix.
inline std::string camelHomeProblem() {
    namespace fs        = std::filesystem;
    std::string envRoot = getEnv("CAMEL_HOME");
    if (envRoot.empty()) {
        return {};
    }
    const fs::path dir = fs::absolute(pathFromUtf8(envRoot)).lexically_normal();
    std::error_code ec;
    if (!fs::exists(dir, ec) || ec) {
        return "CAMEL_HOME points to '" + pathToUtf8(dir) + "', which does not exist";
    }
    if (!fs::is_directory(dir, ec) || ec) {
        return "CAMEL_HOME points to '" + pathToUtf8(dir) + "', which is not a directory";
    }
    for (const char *part : {"bin", "stdlib", "libs", "include"}) {
        if (fs::is_directory(dir / part, ec) && !ec) {
            return {};
        }
    }
    return "CAMEL_HOME points to '" + pathToUtf8(dir) +
           "', which holds none of the directories of an installation (bin, stdlib, libs, "
           "include)";
}

/// The installation root a run reads its standard library and its runtime from: `CAMEL_HOME` when
/// it is set (and valid: see camelHomeProblem), else the directory above the running executable
/// when that is an installation's `bin`.
///
/// Neither fallback is the current directory: when the executable's directory cannot be
/// read there is nothing to derive an installation from, and a run in whatever directory the shell
/// happened to be in would silently take that directory for the installation root. It throws
/// instead, and the caller reports the message.
inline std::filesystem::path resolveInstallRoot() {
    namespace fs = std::filesystem;
    if (const std::string problem = camelHomeProblem(); !problem.empty()) {
        throw std::runtime_error(problem);
    }
    std::string envRoot = getEnv("CAMEL_HOME");
    if (!envRoot.empty()) {
        return fs::absolute(pathFromUtf8(envRoot)).lexically_normal();
    }

    // The library the program linked carries the installation with it: `libcamel` was loaded from
    // an installation's `libs` (or `bin` on Windows), so the directory above the one it sits in is
    // the root its standard library is found under. A program built against one runs from any
    // directory then, which is what a products's own binary needs: it is placed wherever the user
    // keeps it, and nothing in it names the installation.
    if (const fs::path libDir = detail::libraryDirectoryRaw(); !libDir.empty()) {
        const fs::path norm = fs::absolute(libDir).lexically_normal();
        if (norm.filename() == "libs" || norm.filename() == "bin") {
            return norm.parent_path();
        }
    }

    fs::path exeDir = detail::executableDirectoryRaw();
    if (!exeDir.empty()) {
        fs::path norm = fs::absolute(exeDir).lexically_normal();
        if (norm.filename() == "bin" && norm.has_parent_path()) {
            return norm.parent_path();
        }
        return norm;
    }
    throw std::runtime_error(
        "the directory of the running executable cannot be read, so the installation root cannot "
        "be found; set CAMEL_HOME to the installation root");
}

/// The module roots of a run, in the order a module is looked up: the `-I` roots in the order
/// given, then the roots the environment names, then the installation's own.
CAMEL_INSTALL_LAYOUT_API std::vector<std::string> buildModuleSearchPaths(
    const std::string &entryDir, const ModuleSearchPathOptions &opts = ModuleSearchPathOptions{});

inline std::vector<std::filesystem::path> buildHostLibrarySearchDirs() {
    namespace fs = std::filesystem;
    std::vector<fs::path> dirs;
    fs::path exeDir = detail::executableDirectoryRaw();
    if (exeDir.empty()) {
        exeDir = fs::current_path();
    }
    dirs.push_back(fs::absolute(exeDir).lexically_normal());
    dirs.push_back(fs::absolute(exeDir / "libs").lexically_normal());
    dirs.push_back(fs::absolute(exeDir.parent_path() / "libs").lexically_normal());

    fs::path installRoot = resolveInstallRoot();
    dirs.push_back(installRoot);
    dirs.push_back((installRoot / "libs").lexically_normal());
    dirs.push_back((installRoot / "bin").lexically_normal());
    return dirs;
}

inline std::vector<std::filesystem::path> buildAppLibrarySearchDirs() {
    namespace fs = std::filesystem;
    std::vector<fs::path> dirs;
    fs::path exeDir = detail::executableDirectoryRaw();
    if (!exeDir.empty()) {
        dirs.push_back(fs::absolute(exeDir).lexically_normal());
    }
    fs::path installRoot = resolveInstallRoot();
    dirs.push_back(installRoot);
    dirs.push_back((installRoot / "libs").lexically_normal());
    dirs.push_back((installRoot / "bin").lexically_normal());
    return dirs;
}

} // namespace camel::utils
