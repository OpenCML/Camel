// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The device `--devices` selected. Explicit target configuration is a requirement, never a
// capability miss: only a selection that was not given may fall back to the host.

#include <exception>

#include "camel/execute/devices.h"
#include "tiles/internal/capability.h"
#ifdef CAMEL_TILES_CUDA
#include "tiles/internal/cuda_backend.h"
#endif
namespace camel::tiles {
namespace {
#ifdef CAMEL_TILES_CUDA
CudaDeviceAvailability queryDevices(cuda_detail::DriverApi &api, const std::vector<int> &named) {
    CudaDeviceAvailability availability;
    const CUresult initialized = api.cuInit(0);
    if (initialized == CUDA_ERROR_NO_DEVICE) {
        availability.reason  = "this machine has no CUDA device";
        availability.missing = named;
        return availability;
    }
    api.check(initialized, "initializing CUDA failed");
    int count = 0;
    api.check(api.cuDeviceGetCount(&count), "counting CUDA devices failed");
    availability.count = count;
    if (count == 0)
        availability.reason = "this machine has no CUDA device";
    for (const int ordinal : named) {
        CUdevice device = 0;
        if (api.cuDeviceGet(&device, ordinal) != CUDA_SUCCESS)
            availability.missing.push_back(ordinal);
    }
    return availability;
}
#else
constexpr const char *noCudaSupport = "this build of Camel has no CUDA support";
#endif
} // namespace

CudaRuntimeInfo cudaRuntimeInfo() {
#ifdef CAMEL_TILES_CUDA
    CudaRuntimeInfo report{.status = "unavailable"};
    const auto addReason = [&](const std::string &message) {
        if (!report.reason.empty())
            report.reason += ". ";
        report.reason += message;
    };
    try {
        cuda_detail::DriverApi api;
        report.driverVersion = api.driverVersion();
        auto devices         = queryDevices(api, {});
        report.deviceCount   = devices.count;
        if (!devices.reason.empty())
            addReason(devices.reason);
    } catch (const std::runtime_error &error) {
        addReason(error.what());
    }
    try {
        cuda_detail::NvrtcApi api;
        report.nvrtcVersion = api.compilerVersion();
    } catch (const std::runtime_error &error) {
        addReason(error.what());
    }
    if (report.reason.empty())
        report.status = "available";
    return report;
#else
    return {.status = "not_built", .reason = noCudaSupport};
#endif
}
std::optional<int> configuredCudaOrdinal() {
    if (selectedHostOnly())
        return std::nullopt;
    const auto &selection = camel::execute::selectedDevices();
    if (selection.given)
        return selection.cuda.front();
    // No --devices: the run prefers device 0 and the host runs the program when there is none.
    return 0;
}

bool selectedHostOnly() {
    const auto &selection = camel::execute::selectedDevices();
    return selection.given && (selection.cpu || selection.cuda.empty());
}

const char *hostOnlySelectionReason() {
    return "the run selected the host only (--devices cpu) and does not use a CUDA device";
}

bool deviceInUse() {
    // An ordinal is configured, and this machine answers that it has it. The question is the
    // count-and-ordinal one (`cudaDeviceAvailability`), not the back end's own probe: a refusal
    // asks whether a device program could be run at all, and a back end that cannot be built is
    // reported where it is used, not here.
    const auto ordinal = configuredCudaOrdinal();
    if (!ordinal)
        return false;
    const auto available = cudaDeviceAvailability({*ordinal});
    return available.count > 0 && available.missing.empty();
}

CudaDeviceAvailability cudaDeviceAvailability(const std::vector<int> &named) {
#ifdef CAMEL_TILES_CUDA
    try {
        cuda_detail::Api api;
        return queryDevices(api, named);
    } catch (const std::exception &e) {
        // No driver, no NVRTC, or a back end this build cannot load: no device can be used, so
        // every named ordinal is missing and the reason says why.
        return {.missing = named, .reason = e.what()};
    }
#else
    return {.missing = named, .reason = noCudaSupport};
#endif
}
} // namespace camel::tiles
