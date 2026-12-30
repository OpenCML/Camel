// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The declarations a module makes of its passes (design principles 10.1). A pass is a
// body-less function of the module's `.cml` file; the pipeline resolves a pass by the module it
// belongs to and the name of that function, and looks up the kernel registered under the same
// path. The core's declarations are `stdlib/std.cml`; a module's are its own `stdlib/<module>.cml`
// file, and the compiler builds neither a graph nor an operator group for them. Nothing in C++
// declares a built-in pass's name, parameters or documentation; the only parameter
// lists left are the test-only passes and the Camel pass whose declaration is its own `with`
// list.

#pragma once

// Moved here so a layer above the pipeline (the standard library's Camel-pass applier, the
// driver that dispatches a pipeline word) can include it: the declaration is the interface, and
// src/kernel/execute/ keeps an include shim under the old name so nothing else moves.

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/diagnostics.h"
#include "camel/execute/pass/detail/pass_spec.h"
#include "camel/execute/pass/params.h"

#include <optional>
#include <string>
#include <vector>

namespace camel::execute::detail {

/// One pass as the standard library declares it.
struct PassDeclaration {
    /// The name inside its module: `opt::inline`, `export_model`.
    std::string name;
    /// The `///` text above the declaration.
    std::string doc;
    std::vector<PassParam> params;
    /// The condition after `when`, as written; empty when the declaration has none. Kept for the
    /// declaration's text and the report; whether it applies to the root function is the recorded
    /// verdict below, not read from this text again.
    std::string when;
    /// Whether the declaration's applicability condition is one the pipeline can show to hold for
    /// the program's root function. The syntax shape check records this verdict on the
    /// declaration; the pipeline reads it here and does not read the condition again.
    bool appliesToRootFunction = true;
    /// The operator this declaration stands for, when it writes `from 'module:name'` (design
    /// principles 9.2): the name the pipeline and a program write is not always the URI the
    /// operator table holds, and only the declaration says which URI that name stands for. Absent
    /// for a declaration with no `from`, which names its operator -- if it has one -- by its own
    /// `module:name`.
    std::optional<std::string> operatorUri;
};

/// Why the declarations of a module could not be read: its declaration file is a module of this
/// program like any other, and a file that does not parse is a diagnostic against it.
///
/// The reader is a second reader of the same file (the module loader is the first), and it used
/// to throw a `std::runtime_error` carrying the parser's first error. That throw left the
/// pipeline: a `.cml` named as a pass module and found through `-I` made the compiler terminate
/// before any command could report it, while the very same file parsed as a program gave a
/// diagnostic. The failure is a value here, and pass resolution reports it through the exit it
/// already has for a pass library that does not compile (`InvalidPassParameter`, with this
/// location as its secondary one).
struct DeclarationProblem {
    /// The sentence for the report: which module, which file, and why.
    std::string text;
    /// The parser's first error, with its position, when it has one.
    std::optional<camel::core::error::DiagLabel> location;
};

/// What one file said: its declarations, or why it could not be read. Never both, and never a
/// throw.
struct DeclarationFile {
    std::vector<PassDeclaration> declarations;
    std::optional<DeclarationProblem> problem;
};

/// What the pipeline asks of the parse layer: reading `.cml` text is its work, so this is an
/// interface, not a dependency, and no file of the pipeline knows the parser.
/// `src/parse/src/pass_declarations.cpp` implements it and installs it when the program loads.
struct PassSourceReader {
    /// Reads one declaration file: `<module>.cml` at `path`, with `module` for the reports it
    /// writes.
    DeclarationFile (*declarationFile)(const std::string &module, const std::string &path);
    /// Splits a pass specification `name key=value ...` into the name and the written
    /// parameters, or says why it is not one.
    std::optional<ParamProblem> (*specification)(const std::string &spec, ParsedSpec &out);
};

/// The reader the parse layer implements, for that install entry to publish: the parse layer does
/// not install itself while the program loads.
const PassSourceReader &thePassSourceReader();

/// Reads a pass specification through the installed reader. Before the parse layer has loaded
/// (never in a program) the specification is refused as a syntax problem that says so.
std::optional<ParamProblem> parsePassSpec(const std::string &spec, ParsedSpec &out);

/// The pass declarations of `module` (`std` for the core), read from `<module>.cml` under the
/// context's module search paths. Empty when the module has no declaration file, and empty when
/// the file could not be read: `declarationProblem` is what says which of the two it was.
const std::vector<PassDeclaration> &
passDeclarations(const std::string &module, const camel::core::context::context_ptr_t &ctx);

/// Why the declarations of `module` could not be read, or nothing when they were read (or when
/// the module has no declaration file at all).
std::optional<DeclarationProblem>
declarationProblem(const std::string &module, const camel::core::context::context_ptr_t &ctx);

/// The declaration of `name` in `module`, or null.
const PassDeclaration *findPassDeclaration(
    const std::string &module, const std::string &name,
    const camel::core::context::context_ptr_t &ctx);

/// Whether the declaration's applicability condition holds for the value the pipeline applies a
/// pass to: the program's root function. The condition is evaluated, not ignored: one the
/// pipeline cannot show to hold is refused, and `why` says which.
bool passDeclarationApplies(const PassDeclaration &declaration, std::string &why);

/// The name the entry program's own module has: the entry file's name without its extension, which
/// is the name the program's declarations are written under. Empty when the host named no entry
/// file, and then no word is the entry program's.
std::string entryModuleNameOf(const camel::core::context::context_ptr_t &ctx);

/// The file the declarations of `module` are read from, or empty when there is none.
std::string
moduleDeclarationPath(const std::string &module, const camel::core::context::context_ptr_t &ctx);

/// Every file `moduleDeclarationPath` looks at, in order. A pass whose declarations cannot be
/// found is refused with this list: the pipeline never falls back to a kernel without the
/// declaration that gives the pass its parameters.
std::vector<std::string> moduleDeclarationCandidates(
    const std::string &module, const camel::core::context::context_ptr_t &ctx);

} // namespace camel::execute::detail
