// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The compiler's whole contribution to the kernel, as one thing (split design 3.6, 3.7).
//
// The kernel asks two questions of the compiler: how to load a module written in Camel (the
// `SourceModuleLoader` a module's constructor calls) and what a `.cml` file declares a pass to be
// (the reader the pipeline calls). One installer, `camel_install_compiler()`, fills both members
// and publishes them together, so a caller that finds the compiler finds both halves.
//
// The interface sits in this layer because the module layer asks the same question and is below
// the layer the reader is defined in: the reader is named here, not included, and only the caller
// that reads a declaration file completes the type.

#pragma once

#include "camel/core/error/diagnostics.h"
#include "camel/core/module/source_loader.h"

namespace camel::execute::detail {

struct PassSourceReader;

} // namespace camel::execute::detail

namespace camel::core::module {

/// The compiler's two contributions, held together because one call installs both.
///
/// Both members are null, and null together, in exactly one state: this process has no compiler.
/// That is a build that links no compiler block, or a host that installed the kernel and not the
/// compiler. A caller that finds no service reports it through `reportNoCompiler` -- one code and
/// one sentence, wherever the question was asked -- and does not read a member to decide it.
struct CompilerService {
    SourceModuleLoader *loader                             = nullptr;
    const camel::execute::detail::PassSourceReader *reader = nullptr;

    /// True when both members are in place. Not a flag to publish, nor a test to decide "is a
    /// compiler installed": it says whether a service that was handed over is whole.
    bool complete() const { return loader != nullptr && reader != nullptr; }
};

/// The service in place, or null when this process has no compiler. Never a half-filled service:
/// `publishCompilerService` sets both members before it makes the service visible.
const CompilerService *compilerService();

/// Publishes `service` whole, once per process. Called by `camel_install_compiler()`.
void publishCompilerService(CompilerService service);

/// Reports "this process has no compiler" to `diagnostics`: `InternalDiag::KernelHasNoCompiler`,
/// one code and one sentence, with nothing of the caller's own in it. The one place the kernel says
/// it; every path that needs the compiler asks here, so a process that never installed one answers
/// the same way whoever asks first.
void reportNoCompiler(camel::core::error::Diagnostics &diagnostics);

/// The sentence `reportNoCompiler` commits, for a caller whose own answer is a string rather than a
/// diagnostic -- a refusal it hands back, a problem it returns. It is the same sentence: a path
/// does not get a second wording of the same fact.
const char *noCompilerSentence();

} // namespace camel::core::module