// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The outward face of a module std::cpp::module_file writes: a wrapper for each non-generic
 * `export func`, with a signature of the standard C++ types a host has
 * (docs/design/release/reference/host.cn.md; docs/design/release/targets/cpp.cn.md, 6).
 *
 * The wrappers are what a C++ caller calls: `program::host::name(...)`. Each converts its
 * arguments to the internal values of the generated functions and converts the result back, and
 * the failed `T!` and the faults of the Camel code reach the caller as one exception,
 * `program::host::FaultError`, with the diagnostic's kind name, message and location
 * (docs/design/release/reference/host.cn.md, 13; the Python host's FaultError).
 */

#pragma once

#include "function_emitter.h"

#include <string>
#include <vector>

namespace camel::passes::cpp {

/// One exported function of the module and the graph that implements it.
struct ModuleExport {
    std::string name; ///< the name the module exports it under
    /// Its declared type: the signature the source writes, which the wrapper's outward signature
    /// is read from. A resource-generic export (an open resource in its signature) is its
    /// generic type, as the source writes it. A decorated export's outward signature is the type
    /// of what its decorators answered with instead (`decoratedAnswer`).
    const camel::core::type::FunctionType *type = nullptr;
    GCGraph *graph = nullptr; ///< the graph the generated function calls
    /// Whether `graph` is the zero-arg factory the decorators of a decorated export answered
    /// with: the wrapper calls the factory for the function value the name is and calls that
    /// value with the caller's arguments. False for every other export, whose graph is its
    /// function.
    bool decoratedAnswer = false;
};

/// The non-generic `export func`s of the main module, in the order the source declares them, each
/// with the graph that implements it. A function with type parameters is left out: its instances
/// are the ones the export site lists, which are not this feature (docs/design/release/
/// targets/cpp.cn.md). A resource-generic export (an open resource in a parameter, which the
/// host can fill with a callback) is one of them: its graph is the global instance the module
/// builds for a host caller, which the source does not name. A decorated export's graph is the
/// zero-arg factory its decorators answered with (`ModuleExport::decoratedAnswer`): calling it
/// gives the function value the name stands for.
///
/// The graph of an export that is not already a root of `roots` is added to it, so that the
/// generated file defines the function its wrapper calls.
std::vector<ModuleExport> moduleExports(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program &program,
    std::vector<GCGraph *> &roots, ProgramParts &parts, NameScope &globals);

/// The wrappers of `exports`, to be written inside the module's namespace, in the namespace named
/// `hostNamespace`: the exception type, the outward forms of the struct types they use, and one
/// function per export. Empty when there are no exports.
std::string exportWrappers(
    const std::vector<ModuleExport> &exports, ProgramParts &parts,
    const std::string &hostNamespace);

} // namespace camel::passes::cpp
