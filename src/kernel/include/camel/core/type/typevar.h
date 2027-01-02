// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Type variables and type functions (design principles 7.6).
 *
 * Both exist only while a module is compiled; neither ever reaches a graph.
 *
 * - TypeVarType is a named hole in a type. A generic function declares its type parameters at
 *   its head (`func first::<T>(xs: T[]): T`) and uses them as plain names in its signature; a
 *   parameterised type declaration (`type Pair<T> = (T, T)`) names its parameters the same
 *   way. A generic function is a subgraph template: every call binds the variables from the
 *   argument types and builds a subgraph in which each variable is replaced by its binding.
 * - TypeFunctionType is what a parameterised type declaration declares: parameter names, which of
 *   them take a compile-time value rather than a type (`type Buf<T, constas n: int> = T[n]`), and
 *   a body, an ordinary type expression over them. Applying it (`Pair<int>`, `Buf<f32, const 4>`)
 *   substitutes the arguments into the body, so a use site only ever holds the resulting type.
 *
 * The free functions are the whole algebra over them: test, substitute, bind.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/extent.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevalue.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::type {

class TypeVarType : public Type {
  public:
    /// `binder`: this occurrence is one the signature can bind, because it writes a type parameter
    /// the declaration declares at its head. Every other occurrence is a use.
    static TypeVarType *create(const std::string &name, bool binder);

    const std::string &name() const { return name_; }
    bool binder() const { return binder_; }

    std::string toString() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    /// A type variable applied to type arguments stands for a type function the surrounding
    /// declaration binds: `type Map<F, T> = F<T>` reads `F<...>` as this application, which the
    /// substitution that binds `F` to a type function evaluates (design principles 7.6).
    const Type *
    applyArguments(std::span<const TypeArgument> arguments, std::string &error) const override;
    /// Occurrences of one variable are equal whether or not they bind.
    bool equals(Type *type) const override;
    CastSafety castSafetyFrom(Type *sourceType) const override;

  private:
    TypeVarType(const std::string &name, bool binder);

    std::string name_;
    bool binder_;
};

/// The variables bound so far and their types, in binding order.
using type_bindings_t = std::vector<std::pair<std::string, Type *>>;

/// The type bound to `name`, or nullptr.
Type *findTypeBinding(const type_bindings_t &bindings, const std::string &name);

/**
 * What runs the guard of a `match type` case (`case p when c => ...`, design principles 7.5).
 * Selecting the case happens inside `substituteTypeVars`, which has no
 * builder, and the guard is an ordinary Camel predicate that only the compiler can run; the build
 * installs this evaluator for as long as it is compiling, exactly as `extentCallEvaluator`
 * (`extent.h`) lets a type ask the compiler for the value of a call written in an extent.
 *
 * `bindings` are the type arguments of the instance and the names the pattern bound (`W`, `Rest`,
 * `E`, `Dims`), so a guard may ask about either. The answer is true (the case is taken), false
 * (the case is not taken and the match goes on with the case written after it), or nothing when
 * the predicate could not be settled -- which leaves the `match type` waiting for a later
 * substitution rather than taking a case the program did not ask for.
 */
using TypeCaseGuardEvaluator = std::function<std::optional<bool>(
    const std::shared_ptr<const TypeCaseGuard> &guard, Type *subject,
    const type_bindings_t &bindings)>;

/// The evaluator in force on this thread; empty outside a build. It lives in the kernel, so the
/// build that installs it and the type layer that asks it share one evaluator even when they are
/// separate libraries.
TypeCaseGuardEvaluator &typeCaseGuardEvaluator();

/**
 * What answers a tag pattern of a `match type` case (`case #leaf => ...`, design principles 9.2).
 * Whether a type carries a tag is the declaration's fact -- the tag registry and the module that
 * declares the type -- and this layer reads neither; the build does, and installs this evaluator
 * for as long as it is compiling, exactly as it installs `typeCaseGuardEvaluator`. Keeping the
 * answer here rather than in the type layer is also what makes the two answers one: the build that
 * asks about a type in a type function is the build that selects the case in a body.
 *
 * The answer is true (the type carries the tag), false (it does not, and the match goes on with
 * the case written after it), or nothing when no build can answer -- which leaves the `match type`
 * waiting, as an unsettled guard does, rather than taking a case the program did not ask for.
 *
 * No bindings are passed with the subject: a tag is asked only once the subject itself was
 * substituted and holds no type variable (`substituteTypeVars` asks after substituting the subject
 * and only inside its `containsTypeVar(subject)` branch), so there is nothing left in it for a
 * binding to name. A tag pattern binds nothing either -- the arm is the tag alone.
 */
using TypeCaseTagEvaluator =
    std::function<std::optional<bool>(const std::string &tag, Type *subject)>;

/// The evaluator in force on this thread; empty outside a build. It lives in the kernel, so the
/// build that installs it and the type layer that asks it share one evaluator even when they are
/// separate libraries.
TypeCaseTagEvaluator &typeCaseTagEvaluator();

/// A parameter of a type function that takes a compile-time value rather than a type (design
/// principles 7.4, 7.6): the name the body reads where an extent stands, the type the declaration
/// gives it, and the value a use takes when it leaves the position out (design principles 6.4).
/// The value itself is a `TypeValue` (`typevalue.h`): a number, or a bool a `match type` case's
/// guard reads. It is not an `ExtentForm` -- a bool is not a length.
struct TypeValueParam {
    std::string name;
    /// What a use's value is read as; null when the declaration did not write the type (reported
    /// where the declaration is lowered).
    Type *type      = nullptr;
    bool hasDefault = false;
    TypeValue defaultValue;
};

class TypeFunctionType : public Type {
  public:
    /// `valueParams` is one flag per parameter of `params`, true where that parameter is a
    /// compile-time value the body reads rather than a type (design principles 7.6): the
    /// parameters of `type Buf<T, constas n: int> = T[n]` are `T` and `n`, and `n` is a value.
    /// Empty means every parameter is a type, which is what a declaration without `constas`
    /// writes. The flags are part of the intern key, so two declarations that differ only in which
    /// parameter takes a value are two declarations.
    /// `moduleProvided` marks a declaration without a body that a module answers (`Jvp<F, m>`):
    /// applying it calls the module's evaluators with the type and value arguments. It is part of
    /// the intern key, so a declaration with a body and a module-provided one are two objects.
    /// `functionValue` marks a generic function type (design principles 7.5): its body is a
    /// function type over its parameters, and it is the type of a value rather than a type
    /// function a type declaration writes. `whenText` is the applicability condition the type
    /// writes, as source text; the type variables are the parameters, so two conditions are
    /// compared after the parameters are renamed by position. Both are part of the intern key.
    static TypeFunctionType *create(
        const std::string &name, std::vector<std::string> params, Type *body,
        std::vector<bool> valueParams = {}, bool moduleProvided = false, bool functionValue = false,
        std::string whenText = {});

    const std::string &name() const { return name_; }
    const std::vector<std::string> &params() const { return params_; }
    Type *body() const { return body_; }
    bool moduleProvided() const { return moduleProvided_; }
    bool functionValue() const { return functionValue_; }
    const std::string &whenText() const { return whenText_; }

    /// Whether the parameter at `index` takes a compile-time value rather than a type.
    bool isValueParam(size_t index) const {
        return index < valueParams_.size() && valueParams_[index];
    }
    /// Whether any parameter takes a compile-time value (a `constas` parameter).
    bool takesValueParameters() const;
    /// The number of parameters that take a type, which is the number of type arguments a use of
    /// the declaration gives it.
    size_t typeParamsCount() const;

    /// The value parameters, in the order the declaration writes them; empty for a declaration
    /// whose parameters are all types. They are what a use is checked and completed against, and
    /// they are part of the declaration wherever it is used -- a type function a module exports is
    /// used in the modules importing it, with the defaults its own declaration writes.
    const std::vector<TypeValueParam> &valueParamDefs() const { return valueParamDefs_; }
    /// Set once, when the declaration is lowered.
    void setValueParamDefs(std::vector<TypeValueParam> params) {
        valueParamDefs_ = std::move(params);
    }
    /// The value parameter with this name, or null when no parameter has it.
    const TypeValueParam *valueParam(const std::string &name) const;

    /// The body with each parameter replaced by the argument at its position: a type parameter by
    /// its type, a value parameter by the form `valueArguments` gives its name -- so
    /// `Buf<T, constas n: int> = T[n]` applied to the type `f32` and to `n = 4` is `f32[4]`, and
    /// applied to `n` being the extent a declaration around the use binds is `f32[m]`, which the
    /// instance then resolves (design principles 7.4, 7.6). The number of type arguments must
    /// equal `typeParamsCount()`; a value parameter the arguments do not bind stays a name in the
    /// body, so a use that leaves out a defaulted parameter is completed before it gets here.
    /// Null when a form the body would have to take cannot be written into it. `context` is the
    /// context the application is evaluated in, handed to a value type function the declaration
    /// leaves to a module (`TypeCallType::evaluateWithValues`).
    Type *apply(
        const type_vec_t &typeArguments, const ExtentFormValues &valueArguments,
        camel::core::context::Context *context = nullptr) const;
    /// `apply` for a declaration whose parameters are all types.
    Type *
    apply(const type_vec_t &arguments, camel::core::context::Context *context = nullptr) const;

    std::string toString() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    bool equals(Type *type) const override;
    CastSafety castSafetyFrom(Type *sourceType) const override;
    bool assignableAsFunctionValue(Type *sourceType) const override;

  private:
    TypeFunctionType(
        const std::string &name, std::vector<std::string> params, std::vector<bool> valueParams,
        Type *body, bool moduleProvided, bool functionValue, std::string whenText);

    std::string name_;
    std::vector<std::string> params_;
    std::vector<bool> valueParams_;
    std::vector<TypeValueParam> valueParamDefs_;
    Type *body_;
    bool moduleProvided_;
    bool functionValue_;
    std::string whenText_;
};

/// Whether a type variable occurs anywhere in `type`.
bool containsTypeVar(Type *type);

/// Whether `type` holds a `Match<rules>` whose rule set is a declaration's value parameter that
/// `bindings` leaves unbound: at this call the record has no set to be built from (design
/// principles 7.5, the dependent types a value parameter selects). A `Match<rules>` that a call
/// resolved through `$value:rules` is not unbound, and neither is one a declaration wrote as a
/// literal set.
bool containsUnboundMatch(Type *type, const type_bindings_t &bindings);

/**
 * `type` with every variable that `bindings` binds replaced by its binding; a variable they do
 * not bind stays. Returns `type` itself (the same object) when nothing in it was replaced, so
 * code that holds no bindings is not affected.
 */
Type *substituteTypeVars(Type *type, const type_bindings_t &bindings);

/**
 * `func` with its members substituted as `substituteTypeVars` does, rebuilding the function even
 * when `bindings` is empty: at an instantiation a `Match<rules>` the declaration writes at a
 * position, whose rule set the call leaves unbound, becomes the empty type its position's
 * nullability allows, and that has to happen even when no type variable is bound. A position a
 * type variable stands in, where the call bound the variable to a type that reads such a record,
 * is not settled by the call: it keeps that variable unbound, the form the check reads as a type
 * it cannot decide yet, and does not take the empty type. A declaration being laid out is not
 * this call: `expandTypePacks` keeps its `Match<rules>` parameters as they are.
 */
FunctionType *substituteFunctionType(FunctionType *func, const type_bindings_t &bindings);

/**
 * `type` with the type packs it writes expanded where they are known already: `(..ParamsOf<F>)`
 * for a function type `F` that is written out has its members, with no variable to wait for. A
 * pack that waits for a variable stays as it is. Returns `type` itself when nothing was expanded.
 */
Type *expandTypePacks(Type *type);

/**
 * `type` with every named extent that `values` binds replaced by its value (`f32[n]`
 * with n = 4 is `f32[4]`). A `constas` parameter is not substituted: it is a
 * parameter, not an extent. Returns `type` itself when nothing in it was replaced.
 */
Type *substituteExtentValues(Type *type, const ExtentValues &values, const ExtentPacks &packs = {});

/**
 * `type` with every named extent that `forms` binds replaced by the form it gives (`f32[n]` with
 * `n = m` is `f32[m]`, and with `n = 3` it is `f32[3]`). A name the map does not bind stays, and
 * a form the extent layer cannot hold where the name stood (`n = m + k` inside a computed
 * extent) answers null: the caller reports that the value cannot be written into the type.
 * Returns `type` itself when nothing in it was replaced.
 */
Type *substituteExtentForms(Type *type, const ExtentFormValues &forms);

/**
 * A new open function type (camel/core/type/composite/func.h): `type` with the variables
 * replaced as substituteTypeVars does, and with its parameter names, `var` marks, modifiers and
 * implementation mark kept. When `extents` is given, its named extents are replaced too and the
 * `constas` parameter those values bind is left out of the result: the instance is called with
 * the runtime arguments only (design principles 7.4). Always a new object, also when nothing was
 * replaced: it is the signature of a graph about to be built, whose result type the body may
 * still decide, so two graphs never share one.
 */
OpenFunctionType *instantiateFunctionType(
    FunctionType *type, const type_bindings_t &bindings, const ExtentValues *extents = nullptr);

/**
 * Binds the variables `pattern` binds (occurrences of its head-declared type parameters) from
 * the type `actual` found at the same position, appending to `bindings`. Only binding
 * occurrences are looked at: a variable that is already bound, and every use, is left for the
 * ordinary check of the substituted type against the argument. Returns false when `actual` does
 * not have the shape `pattern` needs to reach a binding occurrence (an array where a tuple is,
 * tuples of different sizes, ...).
 */
bool bindTypeVars(Type *pattern, Type *actual, type_bindings_t &bindings);

/**
 * Collects what `actual` says about the variables of `pattern`: a variable that is not bound
 * yet is bound from the type found at ANY of its occurrences, binding or not (design
 * principles 7.5: the constraints all arguments give are collected, then solved). `actual`
 * may itself still hold variables (the type an argument is expected to have, not yet known in
 * full); a position where it does binds nothing. A `T?` / `T!` in `pattern` met by a type
 * that is not of that form takes the type as its payload (the value enters the form).
 * Returns false when the shapes differ where a variable still had to be reached. Whether the
 * argument fits the parameter is left to the check of the substituted type.
 */
bool unifyTypeVars(Type *pattern, Type *actual, type_bindings_t &bindings);

/**
 * The same, where `actual` is the type of a position the call stands in rather than the type of
 * an argument: a requirement, not a value. It fills a variable nothing has solved and leaves a
 * solution the arguments gave as it stands -- an open position takes the value the arguments gave
 * (a value that writes a clause fits a position that writes none), so a position does not weaken
 * the clause an instance derived from its argument. A position that writes a clause is held to
 * the result by the check at that position.
 */
bool unifyTypeVarsWithPosition(Type *pattern, Type *actual, type_bindings_t &bindings);

/// The names of all variables in `type`, binding or not, appended to `names` without
/// duplicates.
void collectTypeVars(Type *type, std::vector<std::string> &names);

/// The names of the variables `pattern` can bind (see bindTypeVars), appended to `names`
/// without duplicates. One inside a union is not among them: there is no position of the
/// argument type to take it from. Among the arguments of a module type it is, when those
/// arguments are plain types (OtherType::typeArguments, e.g. `Map<K, V>`).
void collectBindableTypeVars(Type *pattern, std::vector<std::string> &names);

/// A `T??` or `T!!` anywhere in `type`, or nullptr: the same mark twice, which a type
/// expression rejects where it is written and which substitution can still produce
/// (`T?` with `T = int?`).
TupleType *findRepeatedMark(Type *type);

/// `T = int, U = string`, for diagnostics and instance names.
std::string typeBindingsToString(const type_bindings_t &bindings);

/**
 * `type` with every deferred application whose value is the *name* of a `constas` parameter
 * replaced by the value `values` binds, and with the application computed then: a declaration
 * whose result type is written `ShapeOf<F, const has_aux>` (`TypeValue::ofParam`, the value a
 * declaration writes before a call binds the parameter) becomes the type the call's value selects.
 * A name `values` does not bind stays, and the application stays with it. A number enters the body
 * as the extent its name stands for; a bool enters it as the answer of a case's guard, which the
 * build gives while the case is selected (`typeCaseGuardEvaluator`). Returns `type` itself when
 * nothing in it was replaced, like `substituteTypeVars`.
 *
 * With `compute` false the application is not computed: the value is written into it and the
 * application stands as the type the source wrote (`describeTypeWithValues` names it the way a
 * report does). A caller that only wants to *name* the type asks for this, because computing it
 * replaces the application with the type it selects and the reader would no longer see the one they
 * wrote. `used`, when given, receives each name and the value put in its place, in the order the
 * application writes them: that is what a report says beside the type (`k = true in this
 * instance`). `context` is the context the computed application is evaluated in; a `Match` record
 * the application names is looked up in that context's table (`TypeCallType::evaluateWithValues`).
 */
Type *substituteTypeValues(
    Type *type, const std::map<std::string, TypeValue> &values, bool compute = true,
    std::vector<std::pair<std::string, TypeValue>> *used = nullptr,
    camel::core::context::Context *context               = nullptr);

} // namespace camel::core::type
