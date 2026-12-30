// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "module.h"

#include "camel/core/context/context_fwd.h"

namespace camel::core::module {

/** ABI version between the host and a .cmo module; reject mismatches to avoid crashes from
 *
 * interpreter/module version drift. 5: the value representation (V2) gives values a count, a
 * per-kind release/finalizer entry point and external holders, and a Ref is a kernel box; a
 * module built against 4 must be rebuilt. 4 was the non-moving value space and large-object space
 * with one collection kind. */
#define CAMEL_MODULE_ABI_VERSION 5

/** Factory that a .cmo dynamic library must implement: create and return a module instance from
 *
 * context (caller takes ownership). */
using CamelModuleFactory = Module *(*)(camel::core::context::Context *);

#ifdef __cplusplus
extern "C" {
#endif
/** The .cmo must export this: returns CAMEL_MODULE_ABI_VERSION for pre-load version checks. */
int camel_module_abi_version(void);
/** The entry of a module built into this tree: named after the module,
 * `camel_module_create_<name>`, so the loader asks for the module it wants instead of for a name
 * every .cmo carries. The `camel_module_create` below is the contract a third-party .cmo still
 * writes.
 *
 * Symbol required by third-party .cmo modules: returns a new-allocated Module* that the runtime
 *
 * will take over via shared_ptr. */
Module *camel_module_create(camel::core::context::Context *ctx);
#ifdef __cplusplus
}
#endif

/** Load a dynamic library from a .cmo path and call camel_module_create; return the module. The
 *
 * DLL handle is owned by ctx. Returns nullptr on failure; if outError is non-null, write the
 *
 * failure reason (e.g. DLL load failure or ABI mismatch). A context created with
 * `EntryConfig::staticModulesOnly` refuses this: its modules come from registerStaticModule. */
module_ptr_t loadCmoModule(
    const std::string &moduleName, const std::string &path,
    const camel::core::context::context_ptr_t &ctx, std::string *outError = nullptr);

/** Register a module whose code is linked into this image. The factory is the module's named entry
 * (`camel_module_create_<name>`); the kernel creates the module, runs its `load()` through the same
 * path a `.cmo` module takes, and publishes its shapes. No `.cml` is looked for: declarations were
 * checked when the program was translated. `outError` names the failure when the entry returns null
 * or the load throws.
 *
 * A module linked into the same image as the kernel is compiled against that kernel, so the module
 * ABI version is fixed for the image; there is no per-module version symbol to check at runtime. */
module_ptr_t registerStaticModule(
    const camel::core::context::context_ptr_t &ctx, CamelModuleFactory factory,
    std::string *outError = nullptr);

} // namespace camel::core::module
