// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/module/dynamic.h"
#include "camel/core/context/context.h"
#include "camel/utils/dll_path.h"
#include "camel/utils/log.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

namespace fs = std::filesystem;

void *openDll(const std::string &path) {
#ifdef _WIN32
    // The path is UTF-8; the loader takes UTF-16, and the process code page would not contain
    // the file name of a directory outside it.
    return static_cast<void *>(LoadLibraryW(camel::utils::pathFromUtf8(path).c_str()));
#else
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void closeDll(void *handle) {
    if (!handle)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

#ifdef _WIN32
std::string lastDlErrorString() {
    DWORD code = GetLastError();
    if (code == 0) {
        return "unknown loader error";
    }
    LPWSTR wide = nullptr;
    DWORD len   = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&wide),
        0,
        nullptr);
    std::wstring ws = (len > 0 && wide != nullptr) ? std::wstring(wide, len) : L"";
    if (wide) {
        LocalFree(wide);
    }
    ws.erase(std::remove(ws.begin(), ws.end(), L'\r'), ws.end());
    ws.erase(std::remove(ws.begin(), ws.end(), L'\n'), ws.end());
    std::string msg;
    if (!ws.empty()) {
        int size = WideCharToMultiByte(
            CP_UTF8,
            0,
            ws.c_str(),
            static_cast<int>(ws.size()),
            nullptr,
            0,
            nullptr,
            nullptr);
        if (size > 0) {
            msg.resize(static_cast<size_t>(size));
            WideCharToMultiByte(
                CP_UTF8,
                0,
                ws.c_str(),
                static_cast<int>(ws.size()),
                msg.data(),
                size,
                nullptr,
                nullptr);
        }
    }
    std::ostringstream os;
    os << "Win32Error(" << code << "): " << (msg.empty() ? "unknown error" : msg);
    return os.str();
}
#else
std::string lastDlErrorString() {
    const char *err = dlerror();
    return err ? std::string(err) : std::string("unknown loader error");
}
#endif

std::vector<fs::path> collectPythonCandidateDirs() {
    std::vector<fs::path> dirs;
    dirs.push_back(fs::current_path() / "modules" / "python" / "dlls");
    auto installRoot = camel::utils::resolveInstallRoot();
    dirs.push_back(installRoot / "modules" / "python" / "dlls");

    // The active environment, chosen once (`activePythonEnvironment`), is where the
    // interpreter and its DLLs are looked for after the installation's own copies.
    std::string venv;
    if (const std::optional<ActivePythonEnvironment> active = activePythonEnvironment();
        active.has_value()) {
        venv = active->path;
    }
    if (!venv.empty()) {
        fs::path root = camel::utils::pathFromUtf8(venv);
        dirs.push_back(root);
#ifdef _WIN32
        dirs.push_back(root / "Scripts");
        dirs.push_back(root / "DLLs");
#else
        dirs.push_back(root / "bin");
        dirs.push_back(root / "lib");
#endif
    }
    return dirs;
}

std::optional<std::string> parsePythonVersionTag(const std::string &versionLike) {
    int major = -1;
    int minor = -1;
    char dot  = 0;
    std::stringstream ss(versionLike);
    if (!(ss >> major >> dot >> minor) || dot != '.') {
        return std::nullopt;
    }
    if (major < 0 || minor < 0) {
        return std::nullopt;
    }
    std::ostringstream out;
    out << major;
    if (minor < 10) {
        out << '0';
    }
    out << minor;
    return out.str();
}

std::optional<std::string> detectPythonVersionFromVenvCfg(const fs::path &venvRoot) {
    if (venvRoot.empty()) {
        return std::nullopt;
    }
    std::ifstream in(venvRoot / "pyvenv.cfg");
    if (!in) {
        return std::nullopt;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("version", 0) != 0) {
            continue;
        }
        auto pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        std::string value = line.substr(pos + 1);
        value.erase(0, value.find_first_not_of(" \t"));
        value.erase(value.find_last_not_of(" \t") + 1);
        auto tag = parsePythonVersionTag(value);
        if (tag.has_value()) {
            return tag;
        }
    }
    return std::nullopt;
}

std::optional<std::string> detectPythonVersionFromDllName(const fs::path &dir) {
    if (dir.empty() || !fs::exists(dir) || !fs::is_directory(dir)) {
        return std::nullopt;
    }
    for (const auto &entry : fs::directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string name = camel::utils::pathToUtf8(entry.path().filename());
        std::string lower(name);
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        if (lower.rfind("python", 0) == 0 && lower.size() >= 11 &&
            lower.substr(lower.size() - 4) == ".dll") {
            std::string digits = lower.substr(6, lower.size() - 10); // python + digits + .dll
            if (digits.size() == 3 && digits[0] == '3') {
                return digits; // e.g. 311
            }
            if (digits.size() == 2 && digits[0] == '3') {
                return std::string("3") + "0" + digits.substr(1); // e.g. 39 -> 309
            }
        }
    }
    return std::nullopt;
}

std::optional<std::string> detectActivePythonVersionTag() {
    const std::optional<ActivePythonEnvironment> active = activePythonEnvironment();
    if (!active.has_value()) {
        return std::nullopt;
    }
    const fs::path root = camel::utils::pathFromUtf8(active->path);
    // A `virtualenv` writes its version into `pyvenv.cfg` and keeps its DLLs beside that file; a
    // conda environment has no `pyvenv.cfg` and keeps its interpreter under `Library/bin`.
    if (!active->conda) {
        auto fromCfg = detectPythonVersionFromVenvCfg(root);
        if (fromCfg.has_value()) {
            return fromCfg;
        }
        auto fromDll = detectPythonVersionFromDllName(root);
        if (fromDll.has_value()) {
            return fromDll;
        }
        auto fromScripts = detectPythonVersionFromDllName(root / "Scripts");
        if (fromScripts.has_value()) {
            return fromScripts;
        }
        return std::nullopt;
    }
    auto fromRoot = detectPythonVersionFromDllName(root);
    if (fromRoot.has_value()) {
        return fromRoot;
    }
    auto fromBin = detectPythonVersionFromDllName(root / "Library" / "bin");
    if (fromBin.has_value()) {
        return fromBin;
    }
    return std::nullopt;
}

std::string bridgeFileNameForTag(const std::string &tag) {
#ifdef _WIN32
    return "py_bridge" + tag + ".dll";
#elif defined(__APPLE__)
    return "libpy_bridge" + tag + ".dylib";
#else
    return "libpy_bridge" + tag + ".so";
#endif
}

std::vector<std::string> listAvailableBridgeTags(const fs::path &dir) {
    std::vector<std::string> out;
    if (dir.empty() || !fs::exists(dir) || !fs::is_directory(dir)) {
        return out;
    }
    for (const auto &entry : fs::directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string name = camel::utils::pathToUtf8(entry.path().filename());
        std::string lower(name);
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
#ifdef _WIN32
        if (lower.rfind("py_bridge3", 0) == 0 && lower.size() > 13 &&
            lower.substr(lower.size() - 4) == ".dll") {
            out.push_back(lower.substr(9, lower.size() - 13));
        }
#elif defined(__APPLE__)
        if (lower.rfind("libpy_bridge3", 0) == 0 && lower.size() > 16 &&
            lower.substr(lower.size() - 6) == ".dylib") {
            out.push_back(lower.substr(12, lower.size() - 18));
        }
#else
        if (lower.rfind("libpy_bridge3", 0) == 0 && lower.size() > 13 &&
            lower.substr(lower.size() - 3) == ".so") {
            out.push_back(lower.substr(12, lower.size() - 15));
        }
#endif
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool tryLoadPythonBridgeForActiveEnv(
    const camel::core::context::context_ptr_t &ctx, std::string *outError) {
    auto activeTag = detectActivePythonVersionTag();
    if (!activeTag.has_value()) {
        CAMEL_LOG_INFO_S(
            "Context",
            "run | python bridge | no env tag (venv/conda/python) -> legacy .cmo load");
        return true; // No active env info; keep legacy behavior.
    }
    fs::path installRoot = camel::utils::resolveInstallRoot();
    fs::path libsDir     = installRoot / "libs";
    fs::path bridgePath  = libsDir / bridgeFileNameForTag(activeTag.value());
    if (!fs::exists(bridgePath)) {
        std::vector<std::string> avail;
        camel::log::info_lazy("Context", [&] {
            if (avail.empty()) {
                avail = listAvailableBridgeTags(libsDir);
            }
            return std::format(
                "run | python bridge | tag {} | missing {} | other bridge tags under libs: {}",
                activeTag.value(),
                camel::utils::pathToUtf8(bridgePath),
                avail.size());
        });
        if (outError) {
            if (avail.empty()) {
                avail = listAvailableBridgeTags(libsDir);
            }
            std::ostringstream os;
            os << "python bridge for active environment not found: "
               << camel::utils::pathToUtf8(bridgePath);
            if (!avail.empty()) {
                os << ". Available bridge tag(s): ";
                for (size_t i = 0; i < avail.size(); ++i) {
                    os << (i == 0 ? "" : ", ") << avail[i];
                }
            }
            *outError = os.str();
        }
        return false;
    }
    void *bridge = openDll(camel::utils::pathToUtf8(bridgePath));
    if (!bridge) {
        if (outError) {
            *outError = "failed to load python bridge: " + camel::utils::pathToUtf8(bridgePath) +
                        " (" +
                        lastDlErrorString() + ")";
        }
        return false;
    }
    CAMEL_LOG_INFO_S(
        "Context",
        "run | python bridge | tag {} | loaded {}",
        activeTag.value(),
        camel::utils::pathToUtf8(bridgePath));
    ctx->addLoadedDll(camel::utils::pathToUtf8(bridgePath), bridge);
    return true;
}

void addRuntimeLibrarySearchPath(const fs::path &dir, std::set<std::string> &seen) {
    if (dir.empty()) {
        return;
    }
    std::error_code ec;
    fs::path abs = fs::absolute(dir, ec).lexically_normal();
    if (ec || !fs::exists(abs) || !fs::is_directory(abs)) {
        return;
    }
    std::string key = camel::utils::pathToUtf8(abs);
    if (!seen.insert(key).second) {
        return;
    }
    camel::utils::addLibrarySearchPath(abs);
}

void registerRuntimeSearchDirs(const std::string &moduleName, const std::string &cmoPath) {
    std::set<std::string> seen;
    const fs::path cmo = camel::utils::pathFromUtf8(cmoPath);
    addRuntimeLibrarySearchPath(cmo.parent_path(), seen);

    fs::path installRoot = camel::utils::resolveInstallRoot();
    addRuntimeLibrarySearchPath(installRoot / "libs", seen);
    addRuntimeLibrarySearchPath(installRoot / "bin", seen);
    addRuntimeLibrarySearchPath(installRoot, seen);

    if (moduleName == "python" || moduleName == "pyplot") {
        for (const auto &dir : collectPythonCandidateDirs()) {
            addRuntimeLibrarySearchPath(dir, seen);
        }
    }
}

template <typename F> F getSymbol(void *handle, const char *name) {
#ifdef _WIN32
    return reinterpret_cast<F>(GetProcAddress(static_cast<HMODULE>(handle), name));
#else
    return reinterpret_cast<F>(dlsym(handle, name));
#endif
}

} // namespace

using namespace camel::core::context;

namespace camel::core::module {

module_ptr_t loadCmoModule(
    const std::string &moduleName, const std::string &path,
    const camel::core::context::context_ptr_t &ctx, std::string *outError) {
    auto setErr = [&](const std::string &s) {
        if (outError)
            *outError = s;
    };
    if (ctx && ctx->staticModulesOnly()) {
        const std::string message =
            "static deployment refuses .cmo module '" + moduleName + "' at " + path +
            ": link the module into the executable and register it at start-up, or use a dynamic "
            "host to load modules at runtime";
        CAMEL_LOG_WARN_S("Context", "{}", message);
        setErr(message);
        return nullptr;
    }
    registerRuntimeSearchDirs(moduleName, path);
    if (moduleName == "python" || moduleName == "pyplot") {
        std::string bridgeErr;
        if (!tryLoadPythonBridgeForActiveEnv(ctx, &bridgeErr)) {
            setErr(bridgeErr);
            return nullptr;
        }
    }
    void *handle = openDll(path);
    if (!handle) {
        CAMEL_LOG_WARN_S("Context", "Failed to load .cmo: {}", path);
        setErr(
            "failed to load DLL: " + path + " (" + lastDlErrorString() +
            "). Check dependent runtime DLLs (e.g. python3xx.dll) and search paths.");
        return nullptr;
    }

    using AbiVersionFn = int (*)();
    auto abiVersionFn  = getSymbol<AbiVersionFn>(handle, "camel_module_abi_version");
    if (!abiVersionFn) {
        CAMEL_LOG_WARN_S(
            "Context",
            "camel_module_abi_version not found in: {} (rebuild .cmo with current SDK)",
            path);
        closeDll(handle);
        setErr(
            "camel_module_abi_version not found in " + path + " (rebuild .cmo with current SDK)");
        return nullptr;
    }
    int moduleAbi = abiVersionFn();
    if (moduleAbi != CAMEL_MODULE_ABI_VERSION) {
        CAMEL_LOG_WARN_S(
            "Context",
            "Module ABI version mismatch: {} has version {}, host expects {}; skip loading",
            path,
            moduleAbi,
            CAMEL_MODULE_ABI_VERSION);
        closeDll(handle);
        setErr(
            "ABI version mismatch: .cmo has version " + std::to_string(moduleAbi) +
            ", host expects " + std::to_string(CAMEL_MODULE_ABI_VERSION));
        return nullptr;
    }

    // The entry a module built into this tree exports is named after the module, so a .cmo that is
    // not the one that was asked for lacks exactly that symbol, and the report names the symbol and
    // the module it belongs to: a wrong file says which entry it does not provide instead of
    // binding whatever routine happens to carry the generic name.
    //
    // A .cmo built outside this tree exports the generic `camel_module_create` instead: the name a
    // module carries wherever it is built, and the contract camel/core/module/dynamic.h states for
    // one. It is asked for second, so a library of this tree answers with its own entry and the
    // generic one is reached only where the named one is not there.
    const std::string entry = "camel_module_create_" + moduleName;
    auto factory            = getSymbol<CamelModuleFactory>(handle, entry.c_str());
    if (!factory) {
        factory = getSymbol<CamelModuleFactory>(handle, "camel_module_create");
    }
    if (!factory) {
        CAMEL_LOG_WARN_S("Context", "{} not found in: {}", entry, path);
        closeDll(handle);
        setErr(
            "the module '" + moduleName + "' at " + path + " has no entry " + entry +
            " (nor camel_module_create)");
        return nullptr;
    }

    Module *raw = factory(ctx.get());
    if (!raw) {
        closeDll(handle);
        setErr("camel_module_create returned null for " + path);
        return nullptr;
    }

    ctx->addLoadedDll(path, handle);
    return std::shared_ptr<Module>(raw);
}

module_ptr_t registerStaticModule(
    const camel::core::context::context_ptr_t &ctx, CamelModuleFactory factory,
    std::string *outError) {
    auto setErr = [&](const std::string &s) {
        if (outError)
            *outError = s;
    };
    if (!ctx) {
        setErr("registerStaticModule requires a context");
        return nullptr;
    }
    if (!factory) {
        setErr("registerStaticModule requires a module entry");
        return nullptr;
    }
    // The module and the kernel are compiled by one build into one image, so they share
    // CAMEL_MODULE_ABI_VERSION by construction. A static module carries no version symbol to read;
    // a .cmo loaded at run time keeps the ABI check in loadCmoModule.
    // `EntryConfig::staticModulesOnly` is an import policy of the Context, not a condition of this
    // entry: a host registers its modules here, and a module file is refused when one is imported.
    std::shared_ptr<Module> module;
    try {
        Module *raw = factory(ctx.get());
        if (!raw) {
            setErr("the static module entry returned null");
            return nullptr;
        }
        module                 = std::shared_ptr<Module>(raw);
        const std::string name = module->name();
        return ctx->acceptStaticModule(std::move(module), name);
    } catch (const std::exception &e) {
        setErr("the static module failed to load: " + std::string(e.what()));
        return nullptr;
    } catch (...) {
        setErr("the static module failed to load");
        return nullptr;
    }
}

} // namespace camel::core::module
