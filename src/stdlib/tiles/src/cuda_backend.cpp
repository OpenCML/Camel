// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Load the NVIDIA APIs, select the device and cache compiled kernel modules.

#include "tiles/internal/cuda_backend.h"
#include "camel/execute/devices.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/profile_hooks.h"
#include "tiles/program.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#ifdef CAMEL_TILES_CUDA
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
namespace camel::tiles::cuda_detail {
Library::Library(const std::vector<std::string> &paths) {
    for (const auto &p : paths) {
#ifdef _WIN32
        handle_ = reinterpret_cast<void *>(LoadLibraryW(std::filesystem::path(p).c_str()));
#else
        handle_ = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        if (handle_) {
#ifdef _WIN32
            // NVRTC loads its builtins lazily by basename. Keep the matching sibling
            // loaded without modifying the process-wide DLL search path or PATH.
            auto version = reinterpret_cast<int (*)(int *, int *)>(
                GetProcAddress(reinterpret_cast<HMODULE>(handle_), "nvrtcVersion"));
            if (version) {
                int major = 0, minor = 0;
                wchar_t location[32768]{};
                if (version(&major, &minor) == 0 &&
                    GetModuleFileNameW(reinterpret_cast<HMODULE>(handle_), location, 32768)) {
                    auto sibling = std::filesystem::path(location).parent_path() /
                                   ("nvrtc-builtins64_" + std::to_string(major) +
                                    std::to_string(minor) + ".dll");
                    builtins_    = LoadLibraryW(sibling.c_str());
                }
            }
#endif
            return;
        }
    }
    throw BackendUnavailable(
        "cannot load " + paths.front() + "; install the NVIDIA driver/CUDA NVRTC runtime");
}
Library::~Library() {
#ifdef _WIN32
    if (handle_)
        FreeLibrary(reinterpret_cast<HMODULE>(handle_));
    if (builtins_)
        FreeLibrary(reinterpret_cast<HMODULE>(builtins_));
#else
    if (handle_)
        dlclose(handle_);
#endif
}
void *Library::findSymbol(const char *name) {
#ifdef _WIN32
    auto p = GetProcAddress(reinterpret_cast<HMODULE>(handle_), name);
#else
    auto p = dlsym(handle_, name);
#endif
    if (!p)
        throw std::runtime_error(std::string("missing CUDA runtime symbol ") + name);
    return reinterpret_cast<void *>(p);
}
namespace {
std::vector<std::string> nvrtcPaths() {
    std::vector<std::string> paths;
    if (auto *overridePath = std::getenv("CAMEL_TILES_NVRTC"))
        paths.emplace_back(overridePath);
    paths.emplace_back(CAMEL_TILES_CUDA_NVRTC);
#ifdef _WIN32
    std::vector<std::filesystem::path> dirs;
    if (auto *root = std::getenv("CUDA_PATH")) {
        dirs.emplace_back(std::filesystem::path(root) / "bin" / "x64");
        dirs.emplace_back(std::filesystem::path(root) / "bin");
    }
    for (const auto &dir : dirs) {
        std::error_code ec;
        std::vector<std::string> found;
        for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
            const auto name = e.path().filename().string();
            if (name.starts_with("nvrtc64_") && name.ends_with(".dll") &&
                !name.ends_with(".alt.dll"))
                found.push_back(e.path().string());
        }
        std::sort(found.rbegin(), found.rend());
        paths.insert(paths.end(), found.begin(), found.end());
    }
    paths.insert(paths.end(), {"nvrtc64_130_0.dll", "nvrtc64_120_0.dll", "nvrtc64_112_0.dll"});
#else
    paths.insert(paths.end(), {"libnvrtc.so", "libnvrtc.so.13", "libnvrtc.so.12"});
#endif
    return paths;
}
} // namespace
DriverApi::DriverApi()
#ifdef _WIN32
    : driver({"nvcuda.dll"}) {
#else
    : driver({"libcuda.so.1"}) {
#endif
#define TILES_STR_INNER(x) #x
#define TILES_STR(x) TILES_STR_INNER(x)
    cuInit = driver.symbol<decltype(&::cuInit)>(TILES_STR(cuInit));
    cuDriverGetVersion =
        driver.symbol<decltype(&::cuDriverGetVersion)>(TILES_STR(cuDriverGetVersion));
    cuDeviceGet      = driver.symbol<decltype(&::cuDeviceGet)>(TILES_STR(cuDeviceGet));
    cuDeviceGetCount = driver.symbol<decltype(&::cuDeviceGetCount)>(TILES_STR(cuDeviceGetCount));
    cuDeviceGetName  = driver.symbol<decltype(&::cuDeviceGetName)>(TILES_STR(cuDeviceGetName));
    cuDeviceGetAttribute =
        driver.symbol<decltype(&::cuDeviceGetAttribute)>(TILES_STR(cuDeviceGetAttribute));
    cuDevicePrimaryCtxRetain =
        driver.symbol<decltype(&::cuDevicePrimaryCtxRetain)>(TILES_STR(cuDevicePrimaryCtxRetain));
    cuDevicePrimaryCtxRelease =
        driver.symbol<decltype(&::cuDevicePrimaryCtxRelease)>(TILES_STR(cuDevicePrimaryCtxRelease));
    cuCtxPushCurrent = driver.symbol<decltype(&::cuCtxPushCurrent)>(TILES_STR(cuCtxPushCurrent));
    cuCtxPopCurrent  = driver.symbol<decltype(&::cuCtxPopCurrent)>(TILES_STR(cuCtxPopCurrent));
    cuCtxSynchronize = driver.symbol<decltype(&::cuCtxSynchronize)>(TILES_STR(cuCtxSynchronize));
    cuGetErrorName   = driver.symbol<decltype(&::cuGetErrorName)>(TILES_STR(cuGetErrorName));
    cuGetErrorString = driver.symbol<decltype(&::cuGetErrorString)>(TILES_STR(cuGetErrorString));
    cuModuleLoadData = driver.symbol<decltype(&::cuModuleLoadData)>(TILES_STR(cuModuleLoadData));
    cuModuleUnload   = driver.symbol<decltype(&::cuModuleUnload)>(TILES_STR(cuModuleUnload));
    cuModuleGetFunction =
        driver.symbol<decltype(&::cuModuleGetFunction)>(TILES_STR(cuModuleGetFunction));
    cuMemAlloc        = driver.symbol<decltype(&::cuMemAlloc)>(TILES_STR(cuMemAlloc));
    cuMemFree         = driver.symbol<decltype(&::cuMemFree)>(TILES_STR(cuMemFree));
    cuMemHostAlloc    = driver.symbol<decltype(&::cuMemHostAlloc)>(TILES_STR(cuMemHostAlloc));
    cuMemFreeHost     = driver.symbol<decltype(&::cuMemFreeHost)>(TILES_STR(cuMemFreeHost));
    cuMemcpyHtoD      = driver.symbol<decltype(&::cuMemcpyHtoD)>(TILES_STR(cuMemcpyHtoD));
    cuMemcpyHtoDAsync = driver.symbol<decltype(&::cuMemcpyHtoDAsync)>(TILES_STR(cuMemcpyHtoDAsync));
    cuMemcpyDtoH      = driver.symbol<decltype(&::cuMemcpyDtoH)>(TILES_STR(cuMemcpyDtoH));
    cuMemcpyDtoHAsync = driver.symbol<decltype(&::cuMemcpyDtoHAsync)>(TILES_STR(cuMemcpyDtoHAsync));
    cuStreamCreate    = driver.symbol<decltype(&::cuStreamCreate)>(TILES_STR(cuStreamCreate));
    cuStreamSynchronize =
        driver.symbol<decltype(&::cuStreamSynchronize)>(TILES_STR(cuStreamSynchronize));
    cuStreamDestroy   = driver.symbol<decltype(&::cuStreamDestroy)>(TILES_STR(cuStreamDestroy));
    cuStreamWaitEvent = driver.symbol<decltype(&::cuStreamWaitEvent)>(TILES_STR(cuStreamWaitEvent));
    cuLaunchKernel    = driver.symbol<decltype(&::cuLaunchKernel)>(TILES_STR(cuLaunchKernel));
    cuEventCreate     = driver.symbol<decltype(&::cuEventCreate)>(TILES_STR(cuEventCreate));
    cuEventDestroy    = driver.symbol<decltype(&::cuEventDestroy)>(TILES_STR(cuEventDestroy));
    cuEventRecord     = driver.symbol<decltype(&::cuEventRecord)>(TILES_STR(cuEventRecord));
    cuEventSynchronize =
        driver.symbol<decltype(&::cuEventSynchronize)>(TILES_STR(cuEventSynchronize));
    cuEventQuery = driver.symbol<decltype(&::cuEventQuery)>(TILES_STR(cuEventQuery));
    cuEventElapsedTime =
        driver.symbol<decltype(&::cuEventElapsedTime)>(TILES_STR(cuEventElapsedTime));
#undef TILES_STR
#undef TILES_STR_INNER
}
NvrtcApi::NvrtcApi() : rtc(nvrtcPaths()) {
    nvrtcCreateProgram  = rtc.symbol<decltype(&::nvrtcCreateProgram)>("nvrtcCreateProgram");
    nvrtcVersion        = rtc.symbol<decltype(&::nvrtcVersion)>("nvrtcVersion");
    nvrtcCompileProgram = rtc.symbol<decltype(&::nvrtcCompileProgram)>("nvrtcCompileProgram");
    nvrtcDestroyProgram = rtc.symbol<decltype(&::nvrtcDestroyProgram)>("nvrtcDestroyProgram");
    nvrtcGetPTXSize     = rtc.symbol<decltype(&::nvrtcGetPTXSize)>("nvrtcGetPTXSize");
    nvrtcGetPTX         = rtc.symbol<decltype(&::nvrtcGetPTX)>("nvrtcGetPTX");
    nvrtcGetProgramLogSize =
        rtc.symbol<decltype(&::nvrtcGetProgramLogSize)>("nvrtcGetProgramLogSize");
    nvrtcGetProgramLog  = rtc.symbol<decltype(&::nvrtcGetProgramLog)>("nvrtcGetProgramLog");
    nvrtcGetErrorString = rtc.symbol<decltype(&::nvrtcGetErrorString)>("nvrtcGetErrorString");
    nvrtcGetNumSupportedArchs =
        rtc.symbol<decltype(&::nvrtcGetNumSupportedArchs)>("nvrtcGetNumSupportedArchs");
    nvrtcGetSupportedArchs =
        rtc.symbol<decltype(&::nvrtcGetSupportedArchs)>("nvrtcGetSupportedArchs");
}
void DriverApi::check(CUresult r, const char *action) {
    if (r != CUDA_SUCCESS)
        throw std::runtime_error(std::string(action) + ": " + failureText(r));
}
std::string DriverApi::failureText(CUresult result) {
    const char *name    = nullptr;
    const char *message = nullptr;
    if (cuGetErrorName(result, &name) != CUDA_SUCCESS || !name)
        name = "CUDA error";
    if (cuGetErrorString(result, &message) != CUDA_SUCCESS || !message)
        message = "unknown error";
    return std::string(name) + " (" + message + ")";
}
int DriverApi::driverVersion() {
    int version = 0;
    check(cuDriverGetVersion(&version), "query CUDA driver version");
    return version;
}
void NvrtcApi::check(nvrtcResult r, const char *action) {
    if (r != NVRTC_SUCCESS)
        throw std::runtime_error(std::string(action) + ": " + nvrtcGetErrorString(r));
}
std::string NvrtcApi::compilerVersion() {
    int major = 0, minor = 0;
    check(nvrtcVersion(&major, &minor), "query NVRTC version");
    return std::to_string(major) + "." + std::to_string(minor);
}
Current::Current(Api &a, CUcontext ctx) : api(a) {
    api.check(api.cuCtxPushCurrent(ctx), "activate CUDA context");
}
Current::~Current() {
    CUcontext popped;
    api.cuCtxPopCurrent(&popped);
}
Backend::Backend(MemoryPolicy policy)
    : devicePool_(api, PoolKind::Device, policy.device, this),
      hostPool_(api, PoolKind::Host, policy.host),
      scalarCacheOpen_(policy.device.maxEntries && policy.device.idleBytes) {
    // The selection is the run's configuration (design principles 13.4): without `--devices` a
    // missing device is a capability miss and the host runs the program; with it every named
    // device must be there, and a missing one is a diagnostic naming it, never a fallback.
    const auto &selection        = camel::execute::selectedDevices();
    const bool explicitSelection = selection.given && !selection.cuda.empty();
    const auto initialized       = api.cuInit(0);
    if (initialized == CUDA_ERROR_NO_DEVICE) {
        if (explicitSelection)
            throw DeviceUnavailable(selection.cuda.front(), "this machine has no CUDA device");
        throw BackendUnavailable("no CUDA device is available");
    }
    if (initialized != CUDA_SUCCESS) {
        if (explicitSelection)
            throw DeviceUnavailable(
                selection.cuda.front(),
                "initializing CUDA failed: " + api.failureText(initialized));
        api.check(initialized, "initialize CUDA");
    }
    if (explicitSelection) {
        int count = 0;
        api.check(api.cuDeviceGetCount(&count), "count CUDA devices");
        for (const int selected : selection.cuda) {
            CUdevice probe        = 0;
            const CUresult result = api.cuDeviceGet(&probe, selected);
            if (result != CUDA_SUCCESS)
                throw DeviceUnavailable(
                    selected,
                    "this machine has " + std::to_string(count) + " CUDA device(s); " +
                        api.failureText(result));
        }
    }
    const int ordinal = configuredCudaOrdinal().value_or(0);
    api.check(api.cuDeviceGet(&device, ordinal), "select CUDA device");
    char name[256]{};
    api.check(api.cuDeviceGetName(name, sizeof(name), device), "query CUDA device");
    int major = 0, minor = 0;
    api.check(
        api.cuDeviceGetAttribute(&major, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, device),
        "query compute capability");
    api.check(
        api.cuDeviceGetAttribute(&minor, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, device),
        "query compute capability");
    description = std::string(name) + " (sm_" + std::to_string(major * 10 + minor) + ")";
    // What `std::profile` reports as the device: the ordinal this backend chose.
    if (profile_hooks::device) {
        profile_hooks::device(("cuda:" + std::to_string(ordinal)).c_str());
    }
    int count = 0;
    api.check(api.nvrtcGetNumSupportedArchs(&count), "query NVRTC architectures");
    std::vector<int> archs(count);
    api.check(api.nvrtcGetSupportedArchs(archs.data()), "query NVRTC architectures");
    int target = 0;
    for (int a : archs)
        if (a <= major * 10 + minor)
            target = std::max(target, a);
    if (!target)
        throw std::runtime_error("NVRTC does not support this GPU architecture");
    architecture = "--gpu-architecture=compute_" + std::to_string(target);
    const CUresult retained = api.cuDevicePrimaryCtxRetain(&context, device);
    if (retained == CUDA_ERROR_OUT_OF_MEMORY) {
        // The device is there and this run may use it; what it does not have is room for a
        // context, because another process is holding its memory. Saying so keeps a report from
        // reading as a broken driver or a build without a card.
        throw std::runtime_error(
            "CUDA device " + std::to_string(ordinal) + " has no free memory for a context (" +
            "CUDA_ERROR_OUT_OF_MEMORY); another process is using it -- see nvidia-smi, or name "
            "another ordinal with --devices");
    }
    api.check(retained, "retain CUDA context");
    devicePool_.bindContext(context);
    hostPool_.bindContext(context);
}
Compiled::Compiled(
    Api &api, CUcontext context, const std::string &source, const std::vector<std::string> &options,
    std::shared_ptr<const GeneratedCuda> code)
    : api(api), context(context), generated(std::move(code)),
      rawSource(generated ? std::string{} : source), options(options) {}
const std::string &Compiled::source() const { return generated ? generated->source : rawSource; }
bool Compiled::matches(
    const std::string &source, const std::shared_ptr<const GeneratedCuda> &code) const {
    if (generated && code)
        return generated == code || generated->key == code->key;
    return !generated && !code && rawSource == source;
}
Compiled::~Compiled() {
    if (module && api.cuCtxPushCurrent(context) == CUDA_SUCCESS) {
        api.cuModuleUnload(module);
        CUcontext popped;
        api.cuCtxPopCurrent(&popped);
    }
}
ModuleLease::ModuleLease(std::shared_ptr<Backend> backend, std::shared_ptr<Compiled> compiled)
    : backend(std::move(backend)), compiled(std::move(compiled)) {}
Backend::~Backend() {
    // Return the ready scalars and free pooled idle blocks while the primary
    // context is still valid. Active submissions have dropped their references.
    clearReadyScalars();
    devicePool_.trim();
    hostPool_.trim();
    if (context) {
        gemmHandles_.reset();
        cache.clear();
        api.cuDevicePrimaryCtxRelease(device);
    }
}
MemoryPool &Backend::pool(PoolKind kind) noexcept {
    return kind == PoolKind::Device ? devicePool_ : hostPool_;
}
std::shared_ptr<ReadyScalar> Backend::readyScalar(ScalarUploadKey key) {
    std::lock_guard lock(scalarMutex_);
    if (scalarCacheOpen_)
        for (auto entry = readyScalars_.begin(); entry != readyScalars_.end(); ++entry)
            if (entry->value && entry->key == key) {
                std::rotate(readyScalars_.begin(), entry, entry + 1);
                return readyScalars_.front().value;
            }
    return {};
}
void Backend::rememberScalar(
    ScalarUploadKey key, const std::shared_ptr<AllocationLease> &lease) noexcept {
    if (!lease || lease->kind_ != PoolKind::Device || lease->backend_.get() != this ||
        !lease->block_.handle || lease->capacity() > 4096)
        return;
    try {
        auto value = std::make_shared<ReadyScalar>(devicePool_);
        std::shared_ptr<ReadyScalar> evicted;
        {
            std::lock_guard lock(scalarMutex_);
            if (!scalarCacheOpen_)
                return;
            for (auto entry = readyScalars_.begin(); entry != readyScalars_.end(); ++entry)
                if (entry->value && entry->key == key) {
                    std::rotate(readyScalars_.begin(), entry, entry + 1);
                    return;
                }
            value->block_ = std::exchange(lease->block_, {});
            evicted       = std::move(readyScalars_.back().value);
            std::move_backward(readyScalars_.begin(), readyScalars_.end() - 1, readyScalars_.end());
            readyScalars_.front() = {key, std::move(value)};
        }
        // Returning an evicted block may enter the driver and must be outside the mutex.
    } catch (const std::bad_alloc &) {
        // A cache miss retains the current allocation policy on a host allocation failure.
    }
}
void Backend::clearReadyScalars() noexcept {
    decltype(readyScalars_) retired;
    {
        std::lock_guard lock(scalarMutex_);
        retired.swap(readyScalars_);
    }
}
void Backend::disableReuse() noexcept {
    // Stop reuse on both pools before any owner drops a lease share, so a block
    // that may still be the target of pending work is abandoned rather than
    // cached or freed.
    devicePool_.disableReuse();
    hostPool_.disableReuse();
    {
        std::lock_guard lock(scalarMutex_);
        scalarCacheOpen_ = false;
    }
    clearReadyScalars();
}
std::vector<std::string> Backend::compileOptions() const {
    // These are language defaults, not permissions to relax numerical semantics.
    return {
        architecture,
        "--std=c++14",
        "--fmad=false",
        "--prec-div=true",
        "--prec-sqrt=true",
        "--ftz=false"};
}
bool Backend::cached(const Program &program) {
    const auto options = compileOptions();
    std::lock_guard lock(mutex);
    return std::any_of(cache.begin(), cache.end(), [&](const auto &entry) {
        return entry->options == options &&
               entry->matches(program.source(), program.generatedCuda());
    });
}
ModuleLease Backend::module(const std::string &source) { return module(source, {}); }
ModuleLease Backend::module(const Program &program) {
    return module(program.source(), program.generatedCuda());
}
ModuleLease Backend::module(const std::string &source, std::shared_ptr<const GeneratedCuda> code) {
    const auto options = compileOptions();
    // Device, context and NVRTC library are fixed for this backend's lifetime.
    // Hold the cache lock only for lookup/publication, never for compilation or
    // execution. Each caller activates its context on its own thread.
    auto find = [&]() -> std::shared_ptr<Compiled> {
        for (size_t i = 0; i < cache.size(); ++i) {
            if (cache[i]->options != options || !cache[i]->matches(source, code))
                continue;
            auto found = cache[i];
            std::rotate(cache.begin() + i, cache.begin() + i + 1, cache.end());
            return found;
        }
        return {};
    };
    {
        std::lock_guard lock(mutex);
        if (auto found = find())
            return {shared_from_this(), std::move(found)};
    }
    nvrtcProgram program = nullptr;
    api.check(
        api.nvrtcCreateProgram(&program, source.c_str(), "camel_tiles.cu", 0, nullptr, nullptr),
        "create NVRTC program");
    struct Guard {
        Api &a;
        nvrtcProgram &p;
        ~Guard() { a.nvrtcDestroyProgram(&p); }
    } guard{api, program};
    std::vector<const char *> arguments;
    for (const auto &option : options)
        arguments.push_back(option.c_str());
    // The NVRTC compile of one region: `std::profile` reports it as device compilation, whose
    // cost is the region's first use and is cached afterwards.
    const auto compileStart = std::chrono::steady_clock::now();
    auto status =
        api.nvrtcCompileProgram(program, static_cast<int>(arguments.size()), arguments.data());
    if (profile_hooks::deviceCompile) {
        profile_hooks::deviceCompile(
            "nvrtc",
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - compileStart)
                                      .count()));
    }
    if (status != NVRTC_SUCCESS) {
        size_t size = 0;
        api.check(api.nvrtcGetProgramLogSize(program, &size), "read NVRTC log");
        std::string log(size, '\0');
        if (size)
            api.check(api.nvrtcGetProgramLog(program, log.data()), "read NVRTC log");
        throw std::runtime_error("CUDA compilation failed: " + log);
    }
    size_t size = 0;
    api.check(api.nvrtcGetPTXSize(program, &size), "get PTX size");
    std::string ptx(size, '\0');
    api.check(api.nvrtcGetPTX(program, ptx.data()), "get PTX");
    auto compiled = std::make_shared<Compiled>(api, context, source, options, code);
    Current current(api, context);
    api.check(api.cuModuleLoadData(&compiled->module, ptx.data()), "load PTX");
    std::shared_ptr<Compiled> evicted;
    {
        std::lock_guard lock(mutex);
        // Concurrent misses may compile the same source. Publish only one entry;
        // release duplicate/evicted modules after dropping the cache mutex.
        if (auto found = find())
            return {shared_from_this(), std::move(found)};
        cache.push_back(compiled);
        if (cache.size() > 32) {
            evicted = std::move(cache.front());
            cache.pop_front();
        }
    }
    return {shared_from_this(), std::move(compiled)};
}
namespace {
/// What the one probe of the process found. Building the back end is what loads the driver and
/// calls `cuInit`, so the answer — success or miss — is kept and no later caller asks again.
/// A miss carries the sentence that explains it, and the device `--devices` named when that is
/// what was missing.
struct ProbeOutcome {
    enum class Kind : uint8_t { Ready, Unavailable, DeviceMissing, Fault };

    std::shared_ptr<Backend> backend;
    Kind kind = Kind::Ready;
    int ordinal = 0;
    std::string reason;
};

/// Take the one measurement: build the back end, or record why it cannot be built.
ProbeOutcome probeBackend() {
    ProbeOutcome outcome;
    const auto &selection = camel::execute::selectedDevices();
    // The host-only selection needs no driver at all, and is answered before the probe: its
    // fallback stays silent. The sentence is the module's one text for it (capability.cpp), so a
    // build without the Toolkit headers answers a `--devices cpu` run the same way this one does.
    if (selectedHostOnly()) {
        outcome.kind   = ProbeOutcome::Kind::Unavailable;
        outcome.reason = hostOnlySelectionReason();
        return outcome;
    }
    // One line per actual probe, and exactly one for the process:
    // `gpu_probe.once_per_process` (test/plans/feat/modules/tiles.plan.toml) asserts it.
    if (deviceProbeStarted)
        deviceProbeStarted();
    try {
        outcome.backend = std::make_shared<Backend>();
    } catch (const DeviceUnavailable &e) {
        outcome.kind    = ProbeOutcome::Kind::DeviceMissing;
        outcome.ordinal = e.ordinal();
        outcome.reason  = e.what();
    } catch (const BackendUnavailable &e) {
        // The driver, NVRTC or the device is not there. Without `--devices` that is a capability
        // miss (the host runs the program); with it the run named a device, so the report names
        // it, exactly as `createBackend` did before the probe cached the answer.
        outcome.kind = selection.given && !selection.cuda.empty()
                           ? ProbeOutcome::Kind::DeviceMissing
                           : ProbeOutcome::Kind::Unavailable;
        outcome.ordinal = selection.cuda.empty() ? 0 : selection.cuda.front();
        outcome.reason  = e.what();
    } catch (const std::exception &e) {
        // Not a capability miss: an ordinary back-end failure, which is reported as before. It
        // is kept too, so a broken back end is not rebuilt on every preferred call.
        outcome.kind   = ProbeOutcome::Kind::Fault;
        outcome.reason = e.what();
    }
    return outcome;
}
} // namespace
std::shared_ptr<Backend> sharedBackend() {
    // Once per process: the first caller that wants a device takes the measurement, and every
    // later one reads its cached answer, including a miss. A fresh exception is built per call
    // rather than rethrowing a shared one, so concurrent callers do not share an exception
    // object.
    static const ProbeOutcome outcome = probeBackend();
    if (outcome.backend)
        return outcome.backend;
    switch (outcome.kind) {
    case ProbeOutcome::Kind::DeviceMissing:
        throw DeviceUnavailable(outcome.ordinal, outcome.reason);
    case ProbeOutcome::Kind::Fault:
        throw std::runtime_error(outcome.reason);
    case ProbeOutcome::Kind::Unavailable:
    default:
        throw BackendUnavailable(outcome.reason);
    }
}
Backend &backend() { return *sharedBackend(); }
} // namespace camel::tiles::cuda_detail
#endif
