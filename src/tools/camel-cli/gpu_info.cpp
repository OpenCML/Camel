// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Read the GPU report from the installed Tiles module on demand.

#include "gpu_info.h"

#include "camel/utils/install_layout.h"

#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <type_traits>

namespace {
using Report = void (*)(void (*)(const char *));

void printStatus(const char *status, const std::string &reason) {
    const nlohmann::json report = {
        {"status", status},
        {"driver_version", nullptr},
        {"nvrtc_version", nullptr},
        {"device_count", nullptr},
        {"reason", reason},
    };
    std::cout << report.dump(-1, ' ', true, nlohmann::json::error_handler_t::replace) << '\n';
}
} // namespace

void printGpuInfo() {
    try {
        const auto module = camel::utils::resolveInstallRoot() / "stdlib" / "tiles.cmo";
        if (!std::filesystem::exists(module)) {
            printStatus("not_built", "the installation has no Tiles module");
            return;
        }
#ifdef _WIN32
        const auto loaded = LoadLibraryExW(module.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!loaded) {
            const auto code = GetLastError();
            printStatus(
                "unavailable",
                "cannot load tiles.cmo (Windows error " + std::to_string(code) + ")");
            return;
        }
        const auto close = [](HMODULE library) { FreeLibrary(library); };
        const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(close)> handle(
            loaded,
            close);
        const auto report =
            reinterpret_cast<Report>(GetProcAddress(loaded, "camel_tiles_gpu_info_v1"));
#else
        void *loaded = dlopen(module.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!loaded) {
            printStatus("unavailable", dlerror());
            return;
        }
        const auto close = [](void *library) { dlclose(library); };
        const std::unique_ptr<void, decltype(close)> handle(loaded, close);
        const auto report = reinterpret_cast<Report>(dlsym(loaded, "camel_tiles_gpu_info_v1"));
#endif
        if (!report) {
            printStatus("unavailable", "tiles.cmo has no compatible GPU information entry point");
            return;
        }
        report([](const char *json) { std::cout << json << '\n'; });
    } catch (const std::runtime_error &error) {
        printStatus("unavailable", error.what());
    }
}
