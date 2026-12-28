// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pass specification of the pipeline, `name key=value ...`: parsing and binding to the
// parameters the pass declares in the standard library. Internal to src/execute; the public API
// is pass/params.h. Reading the text of a specification or of a declaration needs the parser, which
// is the parse layer's work (src/parse/src/pass_spec_reader.h) and reaches the pipeline through the
// reader in pass_declarations.h.

#pragma once

#include "camel/execute/pass/params.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace camel::execute::detail {

/// Why a specification was refused. The first four are what a call of an ordinary function is
/// refused for; `Syntax` covers a specification that is not `name key=value ...` at all (the
/// removed parentheses form, a bare word, an argument that is not a constant).
enum class ParamProblemKind { Syntax, Unknown, Duplicate, WrongType, Missing, OutOfRange };

struct ParamProblem {
    ParamProblemKind kind = ParamProblemKind::Syntax;
    /// Syntax: the reason, without a position (the position is `column`).
    std::string text;
    std::string name;     // the parameter the problem is about
    std::string found;    // WrongType: the type written
    std::string expected; // WrongType: the type declared
    size_t column = 0;    // 0-based column of the highlighted text in the specification
    size_t length = 0;    // how much of the specification to highlight
};

struct WrittenParam {
    std::string key;
    /// The value as written: the text after `=` in the word, exactly as it reached the command
    /// line. A string parameter takes this text, because the shell has already removed the quotes
    /// a user typed (design principles 10.3: the value is read by the declared type, a string as
    /// written), so `out=model.onnx` is the word the pass is given.
    std::string raw;
    /// The value read as a Camel constant expression, when it is one. A bool, int, float or
    /// `int[]` parameter takes this and nothing else; `null` is a constant too, and a nullable
    /// parameter is the only one it fits.
    PassParamValue value;
    bool isConstant = false;
    /// Why the value is not a constant. It is the refusal a bool, int, float or `int[]`
    /// parameter gets; a string parameter takes `raw` instead, so it never sees this message.
    std::string constantProblem;
    size_t column = 0; // 0-based column of the key in the specification
    size_t length = 0; // the whole `key=value` word, for a refusal the declared type decides
};

struct ParsedSpec {
    std::string name; // trimmed, parameters removed
    std::vector<WrittenParam> params;
};

/// The kind of a parameter value as a message names it: `bool`, `int`, `float`, `int[]`, `null`
/// or `string`.
const char *passValueKind(const PassParamValue &value);

/// Whether `value` is a value of the declared type (`null` only where the declaration wrote `T?`).
bool passValueFits(PassParamType type, bool nullable, const PassParamValue &value);

/// Checks the written parameters against the declaration and fills `args` (defaults for the
/// parameters not written). A default is never evaluated here: the declaration already holds
/// its value, which `PassArgs` copies.
std::optional<ParamProblem> bindArgs(
    const std::string &passName, const std::vector<PassParam> &declared, const ParsedSpec &parsed,
    PassArgs &args);

/// The declaration as one line, `safe_fp: bool = false, ...`, or "no parameters".
std::string describeParams(const std::vector<PassParam> &declared);

} // namespace camel::execute::detail