// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The run-time OpenBLAS: where it is looked for, what the loader answered, and what it says about
 * itself (`openblas_library.h` has the contract).
 */

#include "openblas_library.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "camel/utils/sha256.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace camel::tensor::kernels::blas {

namespace {

/// The directory the executable is in: the first place the library is looked for, so the copy
/// shipped beside the installation wins over whatever the machine also has on `PATH`.
std::filesystem::path executableDirectory() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
#else
    std::error_code error;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path() : self.parent_path();
#endif
}

#ifdef _WIN32
const char *const kLibraryNames[] = {"openblas.dll", "libopenblas.dll"};
#else
const char *const kLibraryNames[] = {"libopenblas.so.0", "libopenblas.so"};
#endif

void *openHandle(const std::string &path, std::string &error) {
#ifdef _WIN32
    const std::wstring wide = std::filesystem::path(path).wstring();
    HMODULE module = LoadLibraryW(wide.c_str());
    if (module == nullptr) {
        const DWORD code = GetLastError();
        error            = std::system_category().message(static_cast<int>(code)) + " (error " +
                std::to_string(code) + ")";
        return nullptr;
    }
    return reinterpret_cast<void *>(module);
#else
    void *handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle == nullptr) {
        const char *reason = dlerror();
        error              = reason != nullptr ? reason : "dlopen failed";
        return nullptr;
    }
    return handle;
#endif
}

void *symbol(void *handle, const char *name) {
#ifdef _WIN32
    return reinterpret_cast<void *>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}

/// The absolute path of the file the handle maps, asked of the loader rather than taken from the
/// name that was tried: the name may be a bare soname resolved through `LD_LIBRARY_PATH`, and a
/// reading has to say which file that was.
std::string mappedPath(void *handle, void *anchor) {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768);
    const DWORD length =
        GetModuleFileNameW(reinterpret_cast<HMODULE>(handle), buffer.data(), DWORD(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    return std::filesystem::path(std::wstring(buffer.data(), length)).string();
#else
    Dl_info info{};
    if (anchor != nullptr && dladdr(anchor, &info) != 0 && info.dli_fname != nullptr) {
        return info.dli_fname;
    }
    return {};
#endif
}

/// The path as a reading writes it: relative to the executable's directory when the file is below
/// it, so the meta of a reading stays meaningful when the installation moves.
std::string displayPath(const std::string &absolute) {
    if (absolute.empty()) {
        return absolute;
    }
    const std::filesystem::path exeDir = executableDirectory();
    if (exeDir.empty()) {
        return absolute;
    }
    std::error_code error;
    const std::filesystem::path relative = std::filesystem::relative(absolute, exeDir, error);
    if (error || relative.empty() || relative.generic_string().rfind("..", 0) == 0) {
        return absolute;
    }
    return relative.generic_string();
}

/// `0.3.34` from `OpenBLAS 0.3.34 NO_AFFINITY DYNAMIC_ARCH …`, and "unknown" when the string does
/// not have that shape: a version a reading can carry has to be the library's own words, not a
/// guess made from the file's name.
std::string parseVersion(const char *config) {
    if (config == nullptr) {
        return "unknown";
    }
    const std::string text(config);
    constexpr std::string_view kPrefix = "OpenBLAS ";
    if (text.rfind(kPrefix, 0) != 0) {
        return "unknown";
    }
    const std::size_t begin = kPrefix.size();
    const std::size_t end   = text.find(' ', begin);
    const std::string version =
        end == std::string::npos ? text.substr(begin) : text.substr(begin, end - begin);
    return version.empty() ? "unknown" : version;
}

/// Reads the whole file for its digest. Only the status line does this, and only once.
std::string digestOf(const std::string &path) {
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return "unknown";
    }
    std::string bytes;
    char block[1 << 16];
    std::size_t read = 0;
    while ((read = std::fread(block, 1, sizeof(block), file)) > 0) {
        bytes.append(block, read);
    }
    std::fclose(file);
    return camel::utils::sha256Hex(bytes);
}

Library openLibrary() {
    Library result;
    std::string failures;

    const std::filesystem::path exeDir = executableDirectory();

    struct Candidate {
        std::string name; // as tried, and as the failure message writes it
        std::string path; // what the loader is given
    };
    std::vector<Candidate> candidates;
    for (const char *name : kLibraryNames) {
        if (!exeDir.empty()) {
            candidates.push_back(
                {name, (exeDir / name).string()});
        }
    }
    for (const char *name : kLibraryNames) {
        candidates.push_back({name, name});
    }

    void *handle = nullptr;
    std::string openedAs;
    for (const Candidate &candidate : candidates) {
        std::string error;
        handle = openHandle(candidate.path, error);
        if (handle != nullptr) {
            openedAs = candidate.path;
            break;
        }
        if (!failures.empty()) {
            failures += ", ";
        }
        failures += "\"" + candidate.name + "\" (" + error + ")";
    }

    if (handle == nullptr) {
        result.display = "builtin";
        result.version = "none";
        result.path.clear();
        result.opened = false;
        result.sgemm  = nullptr;
        result.statusSuffix = failures;
        return result;
    }

    result.opened = true;
    result.handle = handle;
    result.sgemm =
        reinterpret_cast<SgemmFn>(symbol(handle, "cblas_sgemm"));
    result.setThreads =
        reinterpret_cast<SetNumThreadsFn>(symbol(handle, "openblas_set_num_threads"));
    result.getThreads =
        reinterpret_cast<GetNumThreadsFn>(symbol(handle, "openblas_get_num_threads"));

    const std::string mapped = mappedPath(handle, reinterpret_cast<void *>(result.sgemm));
    result.path              = mapped.empty() ? openedAs : mapped;
    result.display           = displayPath(result.path);

    const auto config =
        reinterpret_cast<const char *(*)()>(symbol(handle, "openblas_get_config"));
    result.version = parseVersion(config != nullptr ? config() : nullptr);

    // The library creates its worker pool when it is loaded, at the machine's count. Seeding it
    // to one now is what makes the first `-t` a shrink rather than a request the pool ignores;
    // the pool's own constructor has already run by the time `dlopen` answers.
    if (result.setThreads != nullptr) {
        result.setThreads(1);
    }
    if (result.getThreads != nullptr) {
        result.threads = std::max(result.getThreads(), 0);
    }

    if (result.sgemm == nullptr) {
        result.opened = false;
        result.statusSuffix = "no cblas_sgemm in \"" + result.display + "\"";
    }
    return result;
}

} // namespace

const Library &library() {
    static const Library opened = openLibrary();
    return opened;
}

const std::string &statusLine() {
    static const std::string line = [] {
        const Library &opened = library();
        if (!opened.opened) {
            return std::string("builtin (openblas not opened: tried ") + opened.statusSuffix + ")";
        }
        return "openblas@" + opened.display + " version=" + opened.version +
               " sha256=" + digestOf(opened.path);
    }();
    return line;
}

int libraryThreads() {
    const Library &opened = library();
    if (opened.getThreads == nullptr) {
        return 0;
    }
    return std::max(opened.getThreads(), 0);
}

void setLibraryThreads(int threads) {
    const Library &opened = library();
    if (opened.setThreads == nullptr) {
        return;
    }
    opened.setThreads(std::max(threads, 1));
}

} // namespace camel::tensor::kernels::blas