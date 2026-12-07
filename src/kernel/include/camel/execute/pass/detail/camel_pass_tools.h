// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// The tools a pass written in Camel is read with: its with parameters and its signature.
///
/// They are here, not in the file that applies such a pass, because two layers read them -- the
/// pipeline that registers a pass by name, and the standard library's applier that a driver
/// dispatches to -- and a second copy of these rules would be a second answer to "is this function
/// a pass". Definition in the header, inline, so there is one definition in every program.

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/module/userdef.h"
#include "camel/core/node_attrs.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/detail/pass_declarations.h"
#include "camel/execute/pass/params.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace camel::execute::detail {

using ::PassParamType;
using ::PassParamValue;
using camel::core::context::context_ptr_t;
using camel::core::type::TypeCode;

/// One `with` parameter of a pass written in Camel: the name the pipeline writes and the type
/// its value is converted to.
struct CamelParam {
    std::string name;
    PassParamType passType = PassParamType::Bool;
    TypeCode code          = TypeCode::Bool;
    /// The declared type itself, for the one parameter whose value is not built from the code: a
    /// function (`cost: (n: Node, inputs: float[]) => float`) needs its own type as the `with`
    /// argument's type.
    camel::core::type::Type *type = nullptr;
};

/// The pass parameters of `type`, in declaration order, or why it has none this pipeline can
/// supply. A pass whose declaration is its own `with` list takes a bool, an int, a float, a string
/// or a function: those are the values the pipeline can put into a `with` argument, and a `with`
/// parameter has no default in source, so the pipeline has to write each of them (design
/// principles 4.4, 9.3). A parameter of another type — `int[]`, or a nullable `T?`, which a
/// default of `null` makes omittable — belongs to a declaration in the module's `.cml`, where the
/// declaration holds its type and its default together.
inline std::optional<std::string>
passParamsOf(const camel::core::type::FunctionType &type, std::vector<CamelParam> &params) {
    if (!type.hasArgNames()) {
        return "its `with` parameters have no names, so the pipeline cannot write them";
    }
    for (size_t i = 0; i < type.withTypesCount(); ++i) {
        CamelParam param;
        param.name = std::string(type.argNameAt(i));
        if (param.name.empty()) {
            return "one of its `with` parameters has no name";
        }
        switch (type.withTypeAt(i)->code()) {
        case TypeCode::Bool:
            param.passType = PassParamType::Bool;
            break;
        case TypeCode::Int32:
        case TypeCode::Int64:
            param.passType = PassParamType::Int;
            break;
        case TypeCode::Float32:
        case TypeCode::Float64:
            param.passType = PassParamType::Float;
            break;
        case TypeCode::String:
            param.passType = PassParamType::String;
            break;
        case TypeCode::Function:
            // A function value: the pipeline resolves the name the call wrote to the value, and
            // the `with` argument is that value.
            param.passType = PassParamType::Function;
            break;
        case TypeCode::Array: {
            // `Rule[]`: the rule set the engine takes. Its element is a value type and not a
            // scalar, so it is the one array besides `int[]` a pass parameter holds. The value is
            // the constant the declaration wrote (`[]`, the empty set); nothing is called to
            // answer it, and the applier makes the array from this declared type.
            const auto *array =
                static_cast<const camel::core::type::ArrayType *>(type.withTypeAt(i));
            if (array->elemType() == nullptr || array->elemType()->toString() != "Rule") {
                return std::format(
                    "its `with` parameter '{}' has type {}, and a pass written in Camel takes a "
                    "bool, an int, a float, a string, an `int[]`, a `Rule[]` or a function; a "
                    "parameter of another type, with the default that makes it optional, is "
                    "declared in the module's `.cml`",
                    param.name,
                    type.withTypeAt(i)->toString());
            }
            param.passType = PassParamType::RuleArray;
            break;
        }
        default:
            return std::format(
                "its `with` parameter '{}' has type {}, and a pass written in Camel takes a bool, "
                "an int, a float, a string or a function; a parameter of another type, with the "
                "default that makes it optional, is declared in the module's `.cml`",
                param.name,
                type.withTypeAt(i)->toString());
        }
        param.code = type.withTypeAt(i)->code();
        param.type = type.withTypeAt(i);
        params.push_back(std::move(param));
    }
    return std::nullopt;
}

/// Whether `type` has the signature of a pass: one ordinary parameter of a type variable `F`, any
/// number of `with` parameters of a pass parameter type, result `F!`. A pass is a function
/// transform `(f: F) => F!` (design principles 9.1); `Program`, the snapshot, is the
/// implementation's own and is not on the interface. `params` receives the `with` parameters;
/// `problem` says what is wrong when it has not.
inline bool hasGenericPassSignature(
    const camel::core::type::FunctionType &type, std::vector<CamelParam> &params,
    std::string &problem) {
    if (type.normTypesCount() != 1 || type.normTypeAt(0)->code() != TypeCode::TypeVar) {
        problem = "a pass is a function (f: F) => F! of a function f";
        return false;
    }
    const auto *result = camel::core::type::asFallible(type.exitType());
    if (result == nullptr || !result->payloadType()->equals(type.normTypeAt(0))) {
        problem = "a pass returns F! (the function it produced, of the type it was given)";
        return false;
    }
    if (auto why = passParamsOf(type, params)) {
        problem = *why;
        return false;
    }
    return true;
}

/// The passes a module provides, by name: the pass declarations of its `.cml` file, which is what
/// `<module>::<name>` can name . "Which passes it provides" is
/// read from the declaration and from nothing else: an exported function is a pass because the
/// module declared it one, never because its signature happens to look like one, and never because
/// C++ registered a kernel under that name. The declaration's applicability condition is what
/// `findDescriptor` checks before it runs, so this follows `findPassDeclaration` for the same
/// reason the pipeline does.
///
/// Only a declaration module is read this way. `declarationModule()` is what says that the `.cml`
/// is the single statement of a native module's surface, and `Context` sets it exactly where a
/// `.cml` is found beside the `.cmo` it declares (6.4, step 1). A module written in Camel is read
/// the older way, from the functions it exports: it declares its passes itself, and there the
/// exported
/// `(f: F) => F!` function is its pass — the shape is the whole declaration.
inline std::vector<std::string> passNamesOf(
    const camel::core::module::UserDefinedModule &module, const std::string &name,
    const context_ptr_t &ctx) {
    if (!module.declarationModule()) {
        std::vector<std::string> names;
        for (const auto &function : module.exportedFunctions()) {
            if (function.type == nullptr) {
                continue;
            }
            std::vector<CamelParam> params;
            std::string problem;
            if (hasGenericPassSignature(*function.type, params, problem)) {
                names.push_back(function.name);
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }
    std::vector<std::string> names;
    for (const auto &declaration : camel::execute::detail::passDeclarations(name, ctx)) {
        names.push_back(declaration.name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

/// The default value a `PassParam` carries when the source has none: the pipeline fills it but
/// the parameter is required, so `bindArgs` refuses a specification that leaves it out.
inline PassParamValue zeroOf(PassParamType type) {
    switch (type) {
    case PassParamType::Bool:
        return false;
    case PassParamType::Int:
        return int64_t{0};
    case PassParamType::Float:
        return 0.0;
    case PassParamType::String:
        return std::string();
    case PassParamType::IntArray:
        // A pass written in Camel declares no `int[]` parameter: `passParamsOf` refuses one, so
        // no parameter of this pass ever arrives here. The case is here so the switch covers every
        // type a parameter may have.
        return std::vector<int64_t>();
    case PassParamType::Function:
        // A function parameter has no default (`readPassParams` fills this): the depth of the
        // value is here only so the switch covers every type a parameter may have.
        return std::monostate{};
    case PassParamType::RuleArray:
        // A rule set is a constant and a pass's own `with` list cannot write one: a `Rule[]`
        // parameter belongs to a declaration in the module's `.cml`, where the declaration holds
        // the type and the default (`[]`) together. This is the registration's depth of the
        // value, not a rule set.
        return std::vector<std::string>();
    }
    return false;
}

} // namespace camel::execute::detail
