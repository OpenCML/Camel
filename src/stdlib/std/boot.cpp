// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Shape (c) only: the host's start-up entry and the compiler provider.
//
// `camel::boot()` installs `std` over the kernel and hands the kernel a provider that loads the
// compiler library beside the kernel the first time a module written in Camel is needed. A host
// links this object statically through `camel-host`; it does not link `camel-compiler`, and a
// process that runs programs without compiling one never loads it.
//
// The kernel is found as the loaded library, not through the caller executable: on ELF systems by
// the address of one of its entries, on Windows by the name it is loaded under. The executable and
// the kernel library can sit in different directories, and the compiler is installed beside the
// kernel. `camel_install_compiler` is looked up by name after the load, so the compiler library is
// not a link input of this object.

#include "camel/runtime/install.h"
#include "camel/std/install.h"

#include "camel/core/module/source_loader.h"

#include <mutex>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

using CompilerInstall = void (*)();

std::string compilerBesideKernel() {
#if defined(_WIN32)
    // An imported function's address in the host is its import thunk, not an address inside the
    // kernel, so the kernel is found by the name it is loaded under.
    HMODULE kernel = GetModuleHandleW(L"camel-kernel.dll");
    if (kernel == nullptr) {
        return {};
    }
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(kernel, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    std::wstring wide(path, length);
    const size_t slash = wide.find_last_of(L"\\/");
    const std::wstring directory =
        slash == std::wstring::npos ? std::wstring() : wide.substr(0, slash + 1);
    const std::wstring name = directory + L"camel-compiler.dll";
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) {
        return {};
    }
    std::string result(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, result.data(), bytes, nullptr, nullptr);
    result.resize(static_cast<size_t>(bytes - 1));
    return result;
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<void *>(&camel_install_kernel), &info) == 0 ||
        info.dli_fname == nullptr) {
        return {};
    }
    std::string library(info.dli_fname);
    const size_t slash = library.find_last_of('/');
    const std::string directory =
        slash == std::string::npos ? std::string() : library.substr(0, slash + 1);
#if defined(__APPLE__)
    return directory + "camel-compiler.dylib";
#else
    return directory + "camel-compiler.so";
#endif
#endif
}

CompilerInstall loadCompiler() {
#if defined(_WIN32)
    const std::string path = compilerBesideKernel();
    if (path.empty()) {
        return nullptr;
    }
    const int wideLength = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (wideLength <= 0) {
        return nullptr;
    }
    std::wstring wide(static_cast<size_t>(wideLength - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), wideLength);
    HMODULE compiler = LoadLibraryW(wide.c_str());
    if (compiler == nullptr) {
        return nullptr;
    }
    return reinterpret_cast<CompilerInstall>(GetProcAddress(compiler, "camel_install_compiler"));
#else
    const std::string path = compilerBesideKernel();
    if (path.empty()) {
        return nullptr;
    }
    void *compiler = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (compiler == nullptr) {
        return nullptr;
    }
    return reinterpret_cast<CompilerInstall>(dlsym(compiler, "camel_install_compiler"));
#endif
}

// The kernel's provider slot calls this under its compiler lock. A failed load leaves the
// service unpublished, so the kernel reports the missing compiler to the caller that needed it.
void compilerProvider() {
    static std::once_flag once;
    static CompilerInstall install = nullptr;
    std::call_once(once, [] { install = loadCompiler(); });
    if (install != nullptr) {
        install();
    }
}

} // namespace

extern "C" void camel_install_compiler_provider() {
    camel::core::module::setCompilerProvider(&compilerProvider);
}

namespace camel {

void boot() {
    camel_install_std();
    camel_install_compiler_provider();
}

} // namespace camel