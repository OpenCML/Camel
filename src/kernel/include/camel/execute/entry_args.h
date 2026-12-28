// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Arguments of the entry function, given from outside the program.
 *
 * `main` may take parameters, ordinary ones and `with` ones. The entry graph takes the same
 * parameters and passes them on (see Builder::build), so a program whose `main` has parameters
 * compiles to an entry graph with ports. A value given from outside (`--arg name=value` on the
 * command line) is bound here: the port becomes a constant of the entry graph, exactly as a
 * capture is bound when a function is specialized. Binding is partial application: parameters
 * that get no value stay ports.
 *
 *   - A scheduling pass needs every parameter bound; the pass driver refuses to run an entry
 *     graph that still has ports and names them (RuntimeDiag::EntryArgumentMissing).
 *   - A translation pass decides for itself what a remaining port means (onnx::export_model makes
 * it an input of the model).
 *
 * How the text of a value is read depends on the declared type of the parameter:
 *   int / i32 / float / f32 /    the literal itself (`3`, `0.5`, `true`, any text), read at the
 *   bool / string                declared width: an `i32` is an int32 all the way and an `f32` a
 *                                float all the way, so a value the declared type cannot hold is
 *                                refused rather than read wider and narrowed. A number is one
 *                                whole number token by camel/utils/number_text.h (no hexadecimal
 *                                form, no `Infinity`, no blanks). Text that is not a number is
 *                                RuntimeDiag::InvalidNumberText; a number the type cannot hold
 *                                (an overflow or an underflow) is
 *                                RuntimeDiag::ConversionOutOfRange, with the declared type's name
 *                                and its range in the reason;
 *   c64 / c128                    a complex number as the language writes one: the real part,
 *                                 the sign of the imaginary part and the imaginary part
 *                                 (`1+2i`, `0.5-0.25i`), or only the imaginary part with its
 *                                 sign (`-2i`); each part is one whole number token by
 *                                 parseWholeFloat at the declared width (a c64's parts are
 *                                 floats), under the same two causes (the reason names the
 *                                 part). A number that is not written as a complex one is taken
 *                                 as its real part, with an imaginary part of zero (`1.5` is
 *                                 `1.5+0i`: a literal takes its type from context, design
 *                                 principles 7.1);
 *   a struct or tuple             a directory: every leaf is read from
 *                                 `<dir>/<field.path>` (fields and tuple indices joined by
 *                                 dots, the layout nn.save_params writes);
 *   a type defined by a module    the loader the module registered for it
 *                                 (registerEntryArgumentLoader; the tensor module reads a
 *                                 `.npy` file for a Tensor parameter).
 *
 * The value `main` returns goes out the same way it would come in (writeEntryResultTo; the
 * output of the command line, `-o` / `--output <file>`, standard output by default) -- it is the
 * value of an ordinary function, written only because the driver was asked to (design principles
 * 10.6). Written to a file: a scalar as a text file holding the literal, a struct
 * or tuple as a directory with one file per leaf, a module-defined type through the saver the
 * module registered (a Tensor as a `.npy` file).
 */

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/type/base.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <functional>
#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace camel::execute {

/// One `name=value` given from outside.
struct EntryArgument {
    std::string name;
    std::string text;
};

/// Splits `name=value`. Returns false when there is no `=` or the name is empty.
bool parseEntryArgument(const std::string &spec, EntryArgument &out);

/**
 * Reads a value of a module-defined type from its command-line text (a file path, usually).
 * `declared` is the type of the parameter (or of the struct field) the value is for; the loader
 * checks the value against it and stores the exact type of what it read in `valueType`. The
 * result may be a fresh object of the auto space. Failure is an exception (std::exception or
 * a RuntimeFault) whose message says why. A loader that does not take the type at all — the
 * values of a type code may be of more than one kind, as a Tensor is one kind of array —
 * returns NullSlot, and the caller reports it like a type no loader takes.
 */
using EntryArgumentLoader = std::function<
    slot_t(const std::string &text, core::type::Type *declared, core::type::Type *&valueType)>;

/// Registers the loader for the values of the type with code `code`. Modules call this when
/// they are loaded; registering a code again replaces the earlier loader.
void registerEntryArgumentLoader(core::type::TypeCode code, EntryArgumentLoader loader);

/**
 * Binds `arguments` to the parameters of the entry graph of `program` and returns the program
 * that results (`program` itself when there is nothing to bind). A name that is not a parameter,
 * a name given twice or a value that cannot be read as the parameter's type is reported as
 * RuntimeDiag::EntryArgumentInvalid in the runtime diagnostics, located at `main`; nullptr is
 * returned then.
 */
const runtime::Program *bindEntryArguments(
    const core::context::context_ptr_t &context, const runtime::Program *program,
    std::span<const EntryArgument> arguments);

/// The same for arguments as written on a command line (`name=value` each). A text without
/// `=` is reported like any other invalid argument.
const runtime::Program *bindEntryArgumentSpecs(
    const core::context::context_ptr_t &context, const runtime::Program *program,
    std::span<const std::string> specs);

/**
 * Writes a value of a module-defined type to `path` (the counterpart of EntryArgumentLoader).
 * Returns the path it wrote, which may be `path` with the format's extension added. Failure is
 * an exception whose message says why. An empty path is the saver saying it does not write this
 * type, the counterpart of the loader's NullSlot (see loadValue).
 */
using EntryResultSaver =
    std::function<std::string(slot_t value, core::type::Type *type, const std::string &path)>;

/// Registers the saver for the values of the type with code `code`.
void registerEntryResultSaver(core::type::TypeCode code, EntryResultSaver saver);

/**
 * Has the value the entry graph returns written to the output when a scheduling pass has run
 * the program. `path` is the output file, or empty for standard output. The value is `main`'s
 * own -- an ordinary function's value, not a result of the program and never an exit code
 * (design principles 10.6) -- and the driver writes it out because `main` declared a return type,
 * which is the program asking for it. The type decides nothing else: an `int`, a `bool` and a
 * `byte` are written as any other value is, and none of them is an exit code. The exit code is
 * only what `process::exit(code)` gives; not calling it means 0.
 *
 *   - `main` returns nothing (declared `void`, or no declared return type): nothing is written;
 *     with a file, that is RuntimeDiag::EntryResultNotWritten.
 *   - any other value joins the program's output. On standard output it is printed as `println`
 *     prints it, on a line of its own. To a file it is written in the layout the argument
 *     loaders read (see the head of this file).
 *
 * A value that cannot be written to the file is RuntimeDiag::EntryResultNotWritten, located at
 * `main`.
 *
 * A `main` that declares no return type still ends with a value (its body's); the declaration
 * decides only whether the driver may write it out (Context::entryResultDeclared; design
 * principles 10.6). Without a declaration nothing is printed, and with a file that is
 * EntryResultNotWritten.
 *
 * Under a declared `T!`: a value that has not failed is treated as its `T`. A failed one is an
 * error nobody handled: RuntimeDiag::UnhandledError on standard error (as JSON when
 * `jsonDiagnostics`), located where the error value was made, and a non-zero exit code. The
 * report goes to `diagnosticsOut` when one is given -- the command line passes the stream its one
 * report is written to, so the report joins that stream -- and to standard error otherwise.
 */
void writeEntryResultTo(
    const core::context::context_ptr_t &context, std::string path, bool jsonDiagnostics = false,
    std::ostream *diagnosticsOut = nullptr);

/// The type of the value an entry writes out, or nullptr when there is nothing to write:
/// nullptr when the entry's result is not declared (a body whose return type is not written
/// ends with a value, and that value is neither printed nor written), and nullptr when the
/// declaration names no type the graph carries (no graph, no function type, or no exit type).
/// The one place that answers this, asked by the driver and by the C++ writer.
inline const core::type::Type *
entryResultType(const core::context::Context &context, runtime::GCGraph *graph) {
    if (!context.entryResultDeclared()) {
        return nullptr;
    }
    if (graph == nullptr || graph->funcType() == nullptr || !graph->funcType()->hasExitType()) {
        return nullptr;
    }
    return graph->funcType()->exitType();
}

/// The names of the parameters of the entry graph that have no value, `with` ones first.
std::vector<std::string> unboundEntryParameters(const runtime::GCGraph *root);

/// A value bindEntryArguments made a constant of the entry graph.
struct BoundEntryArgument {
    std::string name;       // the parameter
    slot_t value;           // the object as it is now (the collector may have moved it)
    core::type::Type *type; // its exact type
};

/// The objects (tensors, structs, tuples, strings) bound so far, in binding order. For
/// translation passes that name what they emit after the parameter it came from. Scalars are
/// not listed: a number has no identity to find again in a graph.
std::vector<BoundEntryArgument> boundEntryArguments();

/**
 * Reports an error value nobody handled (design principles 3.6): the diagnostic stream, in the
 * format the command line chose (`json`), located where the error value says it was made. The
 * stream is `diagnosticsOut` when one is given, standard error otherwise; the command line's
 * JSON report is one stream, so a report written into it stays part of the one array the run
 * writes.
 *
 * Two things reach it. The value an entry graph returns, when `main` declares a fallible result
 * (writeEntryResultTo), and the value a pass ends with (`(f: F) => F!`, design principles 10.1):
 * the pass driver stops the pipeline there and reports it here, and the run ends with a non-zero
 * exit code (Context::setProcessExitCode). One rule, one report.
 */
void reportUnhandledError(
    core::context::Context &ctx, slot_t fallible, bool json,
    std::shared_ptr<const core::error::Diagnostic> cause = nullptr,
    std::ostream *diagnosticsOut                         = nullptr);

/**
 * Reports the error value a pass ended with and returns the exit code the run ends with (design
 * principles 10.1: a pass is `(f: F) => F!`). The driver that ran the pass list calls this, with
 * the diagnostic format the command line chose, as soon as it sees PassApplyStatus::Errored and
 * before anything else runs: the value is alive in the frame the pass made it in. The exit code
 * is non-zero, the same one a failed result of `main` gets. The report goes where
 * reportUnhandledError puts it: `diagnosticsOut` when given, standard error otherwise.
 */
int reportPassErrorValue(
    const core::context::context_ptr_t &ctx, slot_t error, bool json,
    std::shared_ptr<const core::error::Diagnostic> cause = nullptr,
    std::ostream *diagnosticsOut                         = nullptr);

/// Where diagnostics about the entry function are located: the definition of `main`.
uint64_t entryFunctionOrigin(const core::context::Context &context);

/// The key under which the Builder registers the origin of `main` in the debug map.

} // namespace camel::execute
