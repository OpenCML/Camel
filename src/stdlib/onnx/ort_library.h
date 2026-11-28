// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The ONNX Runtime, opened at run time.
 *
 * This tree vendors no ONNX Runtime header (`onnxruntime_c_api` is nowhere in it), so the few
 * things this file needs from the C API are declared here: the two members of `OrtApiBase`, in
 * the order the official `onnxruntime_c_api.h` (ONNX Runtime 1.30) declares them, and the one
 * symbol the library exports. Every other entry of the C API is a field of the `OrtApi` struct,
 * which the step that creates a session declares as the prefix it needs -- the field order must
 * follow that official header exactly, because the pointer `GetApi` returns is a raw struct.
 *
 * `OrtGetApiBase` is the whole of the exported surface, so nothing else is looked up by name.
 *
 * Where the library is looked for is fixed, and the list is in the message a failed load hands
 * back, because that message is what tells a user where to put it. `CAMEL_HOME` locates an
 * installation and is used as such; the library's position is not a setting, and settings do not
 * live in environment variables (design principles 9, line 661), so there is no `CAMEL_*`
 * variable for it. "Install it wherever you like" is served by the platform's own loader: the
 * `PATH` on Windows, `LD_LIBRARY_PATH` on Linux.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace camel::onnx::ort {

/// The API version this build asks for. ONNX Runtime answers only the version it was built for.
inline constexpr std::uint32_t kApiVersion = 22;
inline constexpr const char *kLibraryName =
#ifdef _WIN32
    "onnxruntime.dll";
#else
    "libonnxruntime.so";
#endif

/// The two members of the official `OrtApiBase`, in the official order: `GetApi` is the first
/// member and `GetVersionString` the second. (Reading them the other way round does not fail at
/// once -- the version string is a pointer, so it looks like a table -- and it makes the very first
/// session call crash, which is how the order was found.)
struct OrtApiBase {
    struct OrtApi *(*GetApi)(std::uint32_t version);
    const char *(*GetVersionString)();
};

/*
 * The C API table.
 *
 * `GetApi` returns a pointer to the official `OrtApi`, which is a run of function pointers and no
 * data, so the prefix this build drives is declared as exactly that: an array of function
 * pointers. The entries this file calls are named in `ApiView` below, with the position the
 * official `onnxruntime_c_api.h` declares them at; the rest of the array is never touched. The
 * positions are the ones ORT_API_VERSION 23 publishes, and `GetApi(22)` answers a table that is a
 * prefix of it, because the C API only appends: a version never moves an entry.
 */
struct OrtApi {
    void (*entry[112])(void);
};

/// One entry of the table as the type the official header gives it.
template <typename Fn> Fn apiAt(const OrtApi *api, std::size_t position) {
    return reinterpret_cast<Fn>(api->entry[position - 1]);
}

/// The entries of the table named, so that a call reads as the header reads.
///
/// The opaque handles are the header's own `struct OrtX` names; this file only ever passes
/// pointers to them, so nothing about their contents is needed here.
struct ApiView {
    explicit ApiView(const OrtApi *table) {
        createStatus    = apiAt<decltype(createStatus)>(table, kCreateStatus);
        getErrorCode    = apiAt<decltype(getErrorCode)>(table, kGetErrorCode);
        getErrorMessage = apiAt<decltype(getErrorMessage)>(table, kGetErrorMessage);
        createEnv       = apiAt<decltype(createEnv)>(table, kCreateEnv);
        createSession   = apiAt<decltype(createSession)>(table, kCreateSession);
        createSessionFromArray =
            apiAt<decltype(createSessionFromArray)>(table, kCreateSessionFromArray);
        run                  = apiAt<decltype(run)>(table, kRun);
        createSessionOptions = apiAt<decltype(createSessionOptions)>(table, kCreateSessionOptions);
        sessionGetInputCount = apiAt<decltype(sessionGetInputCount)>(table, kSessionGetInputCount);
        sessionGetOutputCount =
            apiAt<decltype(sessionGetOutputCount)>(table, kSessionGetOutputCount);
        sessionGetInputName  = apiAt<decltype(sessionGetInputName)>(table, kSessionGetInputName);
        sessionGetOutputName = apiAt<decltype(sessionGetOutputName)>(table, kSessionGetOutputName);
        createRunOptions     = apiAt<decltype(createRunOptions)>(table, kCreateRunOptions);
        createTensorWithDataAsOrtValue =
            apiAt<decltype(createTensorWithDataAsOrtValue)>(table, kCreateTensorWithDataAsOrtValue);
        getTensorMutableData = apiAt<decltype(getTensorMutableData)>(table, kGetTensorMutableData);
        castTypeInfoToTensorInfo =
            apiAt<decltype(castTypeInfoToTensorInfo)>(table, kCastTypeInfoToTensorInfo);
        sessionGetInputTypeInfo =
            apiAt<decltype(sessionGetInputTypeInfo)>(table, kSessionGetInputTypeInfo);
        sessionGetOutputTypeInfo =
            apiAt<decltype(sessionGetOutputTypeInfo)>(table, kSessionGetOutputTypeInfo);
        getTensorElementType = apiAt<decltype(getTensorElementType)>(table, kGetTensorElementType);
        getDimensionsCount   = apiAt<decltype(getDimensionsCount)>(table, kGetDimensionsCount);
        getDimensions        = apiAt<decltype(getDimensions)>(table, kGetDimensions);
        getTensorTypeAndShape =
            apiAt<decltype(getTensorTypeAndShape)>(table, kGetTensorTypeAndShape);
        getTensorShapeElementCount =
            apiAt<decltype(getTensorShapeElementCount)>(table, kGetTensorShapeElementCount);
        createCpuMemoryInfo = apiAt<decltype(createCpuMemoryInfo)>(table, kCreateCpuMemoryInfo);
        getAllocatorWithDefaultOptions =
            apiAt<decltype(getAllocatorWithDefaultOptions)>(table, kGetAllocatorWithDefaultOptions);
        allocatorFree     = apiAt<decltype(allocatorFree)>(table, kAllocatorFree);
        releaseEnv        = apiAt<decltype(releaseEnv)>(table, kReleaseEnv);
        releaseStatus     = apiAt<decltype(releaseStatus)>(table, kReleaseStatus);
        releaseMemoryInfo = apiAt<decltype(releaseMemoryInfo)>(table, kReleaseMemoryInfo);
        releaseSession    = apiAt<decltype(releaseSession)>(table, kReleaseSession);
        releaseValue      = apiAt<decltype(releaseValue)>(table, kReleaseValue);
        releaseRunOptions = apiAt<decltype(releaseRunOptions)>(table, kReleaseRunOptions);
        releaseTypeInfo   = apiAt<decltype(releaseTypeInfo)>(table, kReleaseTypeInfo);
        releaseTensorTypeAndShapeInfo =
            apiAt<decltype(releaseTensorTypeAndShapeInfo)>(table, kReleaseTensorTypeAndShapeInfo);
        releaseSessionOptions =
            apiAt<decltype(releaseSessionOptions)>(table, kReleaseSessionOptions);
    }

    // The positions, as the official header declares them (ORT_API_VERSION 23).
    static constexpr std::size_t kCreateStatus                   = 1;
    static constexpr std::size_t kGetErrorCode                   = 2;
    static constexpr std::size_t kGetErrorMessage                = 3;
    static constexpr std::size_t kCreateEnv                      = 4;
    static constexpr std::size_t kCreateSession                  = 8;
    static constexpr std::size_t kCreateSessionFromArray         = 9;
    static constexpr std::size_t kRun                            = 10;
    static constexpr std::size_t kCreateSessionOptions           = 11;
    static constexpr std::size_t kSessionGetInputCount           = 31;
    static constexpr std::size_t kSessionGetOutputCount          = 32;
    static constexpr std::size_t kSessionGetInputTypeInfo        = 34;
    static constexpr std::size_t kSessionGetOutputTypeInfo       = 35;
    static constexpr std::size_t kSessionGetInputName            = 37;
    static constexpr std::size_t kSessionGetOutputName           = 38;
    static constexpr std::size_t kCreateRunOptions               = 40;
    static constexpr std::size_t kCreateTensorWithDataAsOrtValue = 50;
    static constexpr std::size_t kGetTensorMutableData           = 52;
    static constexpr std::size_t kCastTypeInfoToTensorInfo       = 56;
    static constexpr std::size_t kGetTensorElementType           = 61;
    static constexpr std::size_t kGetDimensionsCount             = 62;
    static constexpr std::size_t kGetDimensions                  = 63;
    static constexpr std::size_t kGetTensorShapeElementCount     = 65;
    static constexpr std::size_t kGetTensorTypeAndShape          = 66;
    static constexpr std::size_t kCreateCpuMemoryInfo            = 70;
    static constexpr std::size_t kAllocatorFree                  = 77;
    static constexpr std::size_t kGetAllocatorWithDefaultOptions = 79;
    static constexpr std::size_t kReleaseEnv                     = 93;
    static constexpr std::size_t kReleaseStatus                  = 94;
    static constexpr std::size_t kReleaseMemoryInfo              = 95;
    static constexpr std::size_t kReleaseSession                 = 96;
    static constexpr std::size_t kReleaseValue                   = 97;
    static constexpr std::size_t kReleaseRunOptions              = 98;
    static constexpr std::size_t kReleaseTypeInfo                = 99;
    static constexpr std::size_t kReleaseTensorTypeAndShapeInfo  = 100;
    static constexpr std::size_t kReleaseSessionOptions          = 101;

    struct Env;
    struct Status;
    struct Session;
    struct SessionOptions;
    struct Allocator;
    struct MemoryInfo;
    struct Value;
    struct RunOptions;
    struct TypeInfo;
    struct TensorTypeAndShapeInfo;

    using CreateStatusFn    = Status *(*)(std::int32_t code, const char *message);
    using GetErrorCodeFn    = std::int32_t (*)(const Status *status);
    using GetErrorMessageFn = const char *(*)(const Status *status);
    using CreateEnvFn       = Status *(*)(std::int32_t severity, const char *logId, Env **out);
    using CreateSessionFn   = Status *(*)(const Env *env, const char *modelPath,
                                          const SessionOptions *options, Session **out);
    using CreateSessionFromArrayFn = Status *(*)(const Env *env, const void *modelData,
                                                 std::size_t modelDataLength,
                                                 const SessionOptions *options, Session **out);
    using RunFn = Status *(*)(Session * session, const RunOptions *runOptions,
                              const char *const *inputNames, const Value *const *inputs,
                              std::size_t inputCount, const char *const *outputNames,
                              std::size_t outputCount, Value **outputs);
    using CreateSessionOptionsFn           = Status *(*)(SessionOptions * *out);
    using SessionGetCountFn                = Status *(*)(const Session *session, std::size_t *out);
    using SessionGetNameFn                 = Status *(*)(const Session *session, std::size_t index,
                                                         Allocator *allocator, char **value);
    using CreateRunOptionsFn               = Status *(*)(RunOptions * *out);
    using CreateTensorWithDataAsOrtValueFn = Status *(*)(const MemoryInfo *info, void *data,
                                                         std::size_t dataLength,
                                                         const std::int64_t *shape,
                                                         std::size_t shapeLength,
                                                         std::int32_t elementType, Value **out);
    using GetTensorMutableDataFn           = Status *(*)(Value * value, void **out);
    using CastTypeInfoToTensorInfoFn       = Status *(*)(const TypeInfo *typeInfo,
                                                         const TensorTypeAndShapeInfo **out);
    using SessionGetTypeInfoFn             = Status *(*)(const Session *session, std::size_t index,
                                                         TypeInfo **out);
    using GetTensorElementTypeFn           = Status *(*)(const TensorTypeAndShapeInfo *info,
                                                         std::int32_t *out);
    using GetDimensionsCountFn = Status *(*)(const TensorTypeAndShapeInfo *info, std::size_t *out);
    using GetDimensionsFn = Status *(*)(const TensorTypeAndShapeInfo *info, std::int64_t *values,
                                        std::size_t count);
    using GetTensorTypeAndShapeFn = Status *(*)(const Value *value, TensorTypeAndShapeInfo **out);
    using GetTensorShapeElementCountFn = Status *(*)(const TensorTypeAndShapeInfo *info,
                                                     std::size_t *out);
    using CreateCpuMemoryInfoFn = Status *(*)(std::int32_t allocatorType, std::int32_t memType,
                                              MemoryInfo **out);
    using GetAllocatorWithDefaultOptionsFn = Status *(*)(Allocator * *out);
    using AllocatorFreeFn                  = Status *(*)(Allocator * allocator, void *pointer);
    template <typename T> using ReleaseFn  = void (*)(T *);

    CreateStatusFn createStatus                                     = nullptr;
    GetErrorCodeFn getErrorCode                                     = nullptr;
    GetErrorMessageFn getErrorMessage                               = nullptr;
    CreateEnvFn createEnv                                           = nullptr;
    CreateSessionFn createSession                                   = nullptr;
    CreateSessionFromArrayFn createSessionFromArray                 = nullptr;
    RunFn run                                                       = nullptr;
    CreateSessionOptionsFn createSessionOptions                     = nullptr;
    SessionGetCountFn sessionGetInputCount                          = nullptr;
    SessionGetCountFn sessionGetOutputCount                         = nullptr;
    SessionGetNameFn sessionGetInputName                            = nullptr;
    SessionGetNameFn sessionGetOutputName                           = nullptr;
    CreateRunOptionsFn createRunOptions                             = nullptr;
    CreateTensorWithDataAsOrtValueFn createTensorWithDataAsOrtValue = nullptr;
    GetTensorMutableDataFn getTensorMutableData                     = nullptr;
    CastTypeInfoToTensorInfoFn castTypeInfoToTensorInfo             = nullptr;
    SessionGetTypeInfoFn sessionGetInputTypeInfo                    = nullptr;
    SessionGetTypeInfoFn sessionGetOutputTypeInfo                   = nullptr;
    GetTensorElementTypeFn getTensorElementType                     = nullptr;
    GetDimensionsCountFn getDimensionsCount                         = nullptr;
    GetDimensionsFn getDimensions                                   = nullptr;
    GetTensorTypeAndShapeFn getTensorTypeAndShape                   = nullptr;
    GetTensorShapeElementCountFn getTensorShapeElementCount         = nullptr;
    CreateCpuMemoryInfoFn createCpuMemoryInfo                       = nullptr;
    GetAllocatorWithDefaultOptionsFn getAllocatorWithDefaultOptions = nullptr;
    AllocatorFreeFn allocatorFree                                   = nullptr;
    ReleaseFn<Env> releaseEnv                                       = nullptr;
    ReleaseFn<Status> releaseStatus                                 = nullptr;
    ReleaseFn<MemoryInfo> releaseMemoryInfo                         = nullptr;
    ReleaseFn<Session> releaseSession                               = nullptr;
    ReleaseFn<Value> releaseValue                                   = nullptr;
    ReleaseFn<RunOptions> releaseRunOptions                         = nullptr;
    ReleaseFn<TypeInfo> releaseTypeInfo                             = nullptr;
    ReleaseFn<TensorTypeAndShapeInfo> releaseTensorTypeAndShapeInfo = nullptr;
    ReleaseFn<SessionOptions> releaseSessionOptions                 = nullptr;
};

using OrtGetApiBaseFn = const OrtApiBase *(*)();

/// The library names tried in one directory, most specific first: on Linux the soname the
/// linker records, then the development name. Windows DLLs carry no version suffix.
inline std::vector<std::string> libraryFileNames() {
#ifdef _WIN32
    return {kLibraryName};
#else
    return {"libonnxruntime.so.1", "libonnxruntime.so"};
#endif
}

/// Every path tried, in order: `$CAMEL_HOME/lib` (and, on Windows, `$CAMEL_HOME/bin`), then the
/// bare names the system loader resolves (`PATH` on Windows, `LD_LIBRARY_PATH` on Linux).
inline std::vector<std::filesystem::path> candidates() {
    std::vector<std::filesystem::path> paths;
    const char *home = std::getenv("CAMEL_HOME");
    if (home != nullptr && *home != '\0') {
        const std::filesystem::path root = std::filesystem::path(home);
        for (const std::string &name : libraryFileNames()) {
            paths.push_back(root / "lib" / name);
#ifdef _WIN32
            paths.push_back(root / "bin" / name);
#endif
        }
    }
    for (const std::string &name : libraryFileNames()) {
        paths.push_back(std::filesystem::path(name));
    }
    return paths;
}

/// The text of a failed load: what was looked for, and the two ways to make it found.
inline std::string failureMessage(const std::vector<std::filesystem::path> &tried) {
    std::string text = "onnx: cannot load ";
    text += kLibraryName;
    text += "; tried ";
    for (size_t i = 0; i < tried.size(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += tried[i].string();
    }
    text += ". Put the library in $CAMEL_HOME/lib (Windows: %CAMEL_HOME%\\bin is looked in too), "
            "or where the system loader finds it (Windows: PATH; Linux: LD_LIBRARY_PATH).";
    return text;
}

/// A loaded ONNX Runtime: the handle, the C API table, and the version the library reports.
///
/// Nothing here creates a session or a tensor; this step answers whether the runtime is there.
class Library {
  public:
    Library() = default;
    ~Library() { close(); }
    Library(const Library &)            = delete;
    Library &operator=(const Library &) = delete;

    /// Opens the first candidate that loads and exports `OrtGetApiBase`, and asks it for the C API
    /// table at `kApiVersion`. `false` means the runtime is not available here, and `message()`
    /// says why in the terms a user needs: the library, the paths tried, and where to put it.
    bool open() {
        const std::vector<std::filesystem::path> tried = candidates();
        for (const std::filesystem::path &path : tried) {
            void *handle = openOne(path);
            if (handle == nullptr) {
                continue;
            }
            const OrtGetApiBaseFn getApiBase =
                reinterpret_cast<OrtGetApiBaseFn>(findSymbol(handle, "OrtGetApiBase"));
            if (getApiBase == nullptr) {
                closeOne(handle);
                continue;
            }
            const OrtApiBase *base = getApiBase();
            if (base == nullptr || base->GetVersionString == nullptr || base->GetApi == nullptr) {
                closeOne(handle);
                continue;
            }
            const OrtApi *table = base->GetApi(kApiVersion);
            if (table == nullptr) {
                version_ = base->GetVersionString();
                closeOne(handle);
                message_ = "onnx: cannot load " + std::string(kLibraryName) +
                           "; the library found at " + path.string() + " reports version " +
                           version_ + ", which this build cannot drive (it needs API version " +
                           std::to_string(kApiVersion) + "). Install a matching ONNX Runtime.";
                return false;
            }
            handle_  = handle;
            apiBase_ = base;
            api_     = table;
            version_ = base->GetVersionString() != nullptr ? base->GetVersionString() : "";
            return true;
        }
        message_ = failureMessage(tried);
        return false;
    }

    bool isOpen() const { return handle_ != nullptr && apiBase_ != nullptr && api_ != nullptr; }

    /// The C API table, as the entries `ApiView` names them.
    ApiView table() const { return ApiView(api_); }
    const std::string &version() const { return version_; }
    const std::string &message() const { return message_; }

  private:
    static void *openOne(const std::filesystem::path &path) {
#ifdef _WIN32
        return reinterpret_cast<void *>(LoadLibraryW(path.wstring().c_str()));
#else
        return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
    }
    static void *findSymbol(void *handle, const char *name) {
#ifdef _WIN32
        return reinterpret_cast<void *>(GetProcAddress(reinterpret_cast<HMODULE>(handle), name));
#else
        return dlsym(handle, name);
#endif
    }
    static void closeOne(void *handle) {
#ifdef _WIN32
        FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
        dlclose(handle);
#endif
    }
    void close() {
        if (handle_ != nullptr) {
            closeOne(handle_);
            handle_ = nullptr;
        }
        apiBase_ = nullptr;
        api_     = nullptr;
    }

    void *handle_              = nullptr;
    const OrtApiBase *apiBase_ = nullptr;
    const OrtApi *api_         = nullptr;
    std::string version_;
    std::string message_;
};

} // namespace camel::onnx::ort