// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The compiler's whole contribution to the kernel, as one thing (split design 3.6, 3.7).
//
// The kernel asks two questions of the compiler: how to load a module written in Camel (the
// `SourceModuleLoader` the kernel calls from a module's constructor) and what a `.cml` file
// declares a pass to be (the reader the pipeline calls). Two questions, one installer:
// `camel_install_compiler()` fills both members and publishes them in one order, so a caller that
// finds the compiler finds both halves.

#pragma once

#include "camel/core/module/source_loader.h"
#include "camel/execute/pass/detail/pass_declarations.h"

namespace camel::execute::detail {

/// The compiler's two contributions, held together because one call installs both.
///
/// Publication order is the whole of the "no half-installed compiler" statement: the reader is
/// filled in first and the loader second, and the loader is what the kernel reads as "the compiler
/// is here" (`camel::core::module::sourceModuleLoader()`, or `installCompilerIfNeeded()` returning
/// true). A caller that sees a loader therefore sees a reader, and vice versa is not a case anyone
/// needs: nobody asks for a pass's declarations before the compiler is wanted for a module.
///
/// Both members are null, and null together, in exactly one state: this process has no compiler.
/// That is a build that links no compiler block, or a host that installed the kernel and not the
/// compiler. A caller must not read a member to decide that: the kernel reports it as
/// `InternalDiag::KernelHasNoCompiler`, from `UserDefinedModule::reportWithoutLoader()` -- the one
/// place a module says why it cannot be read. Reading a member is for a caller that has already
/// established the service is there: the loader from a module's construction until its program is
/// built, the reader whenever the pipeline reads a `.cml`.
struct CompilerService {
    camel::core::module::SourceModuleLoader *loader = nullptr;
    PassSourceReader reader{};

    /// True when both members are in place. Not a flag to publish, nor a test to decide "is a
    /// compiler installed": it says whether a service that was handed over is whole.
    bool complete() const { return loader != nullptr && reader.declarationFile != nullptr; }
};

/// The service in place, or null when this process has no compiler. Never a half-filled service:
/// `publishCompilerService` sets both members before it makes the loader visible.
const CompilerService *compilerService();

/// Publishes `service` whole, once per process. Called by `camel_install_compiler()`.
void publishCompilerService(CompilerService service);

} // namespace camel::execute::detail