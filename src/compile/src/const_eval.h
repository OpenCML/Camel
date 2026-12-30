// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The compiler's compile-time evaluator: one component for every value the compiler works out
 * while it builds a graph.
 *
 * The faces that ask for such a value are `when` conditions, compile-time predicates over
 * types, constant formals (a `with <const …>` parameter, a `constas` parameter, a tag argument,
 * an extent), the access of a constant, the exact value of an expression written of literals,
 * and the `static` forms the builder settles while building the graph. They all come here.
 *
 * The value layer is the exact literal value (camel/compile/literal.h, literal.cpp): a literal
 * expression is folded without intermediate overflow or rounding, and the arithmetic this
 * component applies to constants uses the same operations, through one operator dispatch. The
 * literal folder and the walk over constants are two ways into one evaluator, not two
 * evaluators: there is no other place a build-time value is computed.
 *
 * The walk reads GCT (the typed tree the graph is built from): data, names, blocks, branches,
 * `match type`, `static for` / `static loop`, the access of a constant, and calls of pure
 * functions whose arguments are constants. Anything else is refused with why, and the caller
 * decides whether the refusal is a diagnostic or a fallback to the ordinary build.
 */

#pragma once

#include "camel/compile/gct.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/literal.h"
#include "camel/execute/limits.h"
#include "camel/utils/phase_timer.h"
#include "const_eval_call.h"
#include "const_eval_kernel.h"
#include "const_eval_scope.h"
#include "const_eval_sequence.h"
#include "gct/const_value.h"
#include "typecheck/generics.h"
#include "typecheck/type_oracle.h"

#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace camel::compile::const_eval {

using std::size_t;
using namespace camel::core::data;
using namespace camel::core::type;
/// Why a call in a place that needs a compile-time constant did not become one. The evaluator
/// reports a refusal instead of guessing a value; the caller decides whether a refusal is a
/// diagnostic (a constant position) or a fallback to the ordinary build (a value position).
enum class EvalProblem {
    ArgumentNotConstant,
    Effects,
    /// A name a body reads has no compile-time value here: it is not a parameter, and the
    /// build holds no constant for it. A fold that resolves names in the declaring module's
    /// scope reports it as a value the build does not know, not as an effect.
    NameNotConstant,
    TooDeep,
    ResultNotConstantKind,
    /// A query on a type that still has a type variable: not known yet, so neither true nor false.
    TypeNotConcrete,
    /// A loop evaluated ahead of time asks for more rounds than the static rounds limit allows.
    /// `rounds` and `limit` carry the two numbers for the diagnostic a must-evaluate position
    /// reports; a position that may leave the computation for run time leaves it silently.
    TooManyRounds,
    Construct,
};

struct EvalFailure {
    EvalProblem kind = EvalProblem::Construct;
    /// The call the refusal is about, when it is a nested one; empty for the call being folded.
    std::string call;
    std::string why;
    /// Set when kind is TooManyRounds: the rounds the loop needs and the limit in effect.
    size_t rounds = 0;
    size_t limit  = 0;
};

struct EarlyReturn {
    data_ptr_t value = nullptr;
};

/// The field names and values of a comprehension built at build time, so that `.[key]` on it
/// can be answered. A comprehension itself is not a constant (a composite is not a kind a
/// constant value has), but the access that reads one element of it is.
struct EvalComposite {
    std::vector<std::string> names;
    std::vector<data_ptr_t> values;
};

/// A known function value the evaluator met while walking a body: a `func` literal or a name bound
/// to one. It is not a constant kind of its own: the names the closure reads are the environment
/// where the lambda was written, and its body is walked again when a call through the value binds
/// its arguments. The evaluator that made the closure is kept so the body reads names and calls
/// in the same place the lambda was written.
class ClosureData : public Data {
  public:
    ClosureData(
        GCT::node_ptr_t func, type_bindings_t vars, std::unordered_map<std::string, data_ptr_t> env,
        std::unordered_map<std::string, Type *> typeEnv,
        std::shared_ptr<const ConstEvalScope> scope,
        const GCT::TypedTree::TypeOfRoundPath &roundPath, ConstEvalRuntime runtime, size_t depth)
        : Data(func != nullptr && func->size() > 0 ? func->at(0)->dataType() : nullptr),
          func(std::move(func)), vars(std::move(vars)), env(std::move(env)),
          typeEnv(std::move(typeEnv)), scope(std::move(scope)), roundPath(roundPath),
          runtime(std::move(runtime)), depth(depth) {}

    bool equals(const data_ptr_t &other) const override { return other.get() == this; }
    data_ptr_t clone(bool) const override {
        auto copied = std::make_shared<
            ClosureData>(func, vars, env, typeEnv, scope, roundPath, runtime, depth);
        return copied;
    }
    const std::string toString() const override { return "<closure>"; }
    data_ptr_t convertTo(Type *type) override {
        return type != nullptr && type == type_ ? shared_from_this() : nullptr;
    }

    GCT::node_ptr_t func;
    type_bindings_t vars;
    std::unordered_map<std::string, data_ptr_t> env;
    std::unordered_map<std::string, Type *> typeEnv;
    /// The stage's scope: the records, names and local constants the closure's body reads.
    std::shared_ptr<const ConstEvalScope> scope;
    /// The round path the lambda was written in: a call in its body reads the record of that
    /// round.
    GCT::TypedTree::TypeOfRoundPath roundPath;
    ConstEvalRuntime runtime;
    size_t depth = 0;
};

/// The name an operator was written under, without the builtin prefix.
std::string plainName(const std::string &written);
/// The resolved operator identity recorded on a use, read from the call node or from the
/// type-applied operator it calls, at the round path the reading walk is in. Nothing when the use
/// has no resolved operator identity: a caller must not fall back to the operator's written name.
const GCT::TypedTree::ResolvedOperator *
resolvedOperatorOf(const GCT::node_ptr_t &node, const GCT::TypedTree::TypeOfRoundPath &round);
data_ptr_t makeBool(bool value);
bool asBool(const data_ptr_t &data, bool &value);
/// Whether a value of this type can be a compile-time constant at all: a number, a bool, a
/// string, or an array of those (a fixed rank with constant extents, or a one-dimensional array
/// whose length the value states). A tuple, a struct, a function or a handle cannot.
bool isConstantKind(Type *type);
/// A tag argument is a place (`Place`) or another closed value of the design: a struct, a tuple
/// or a fixed-length array of constant leaves. Only the tag-argument evaluation opts into this; a
/// `when` condition and a constant call still read a scalar unless the call's result kind says
/// otherwise.
bool isCompositeConstantKind(Type *type);
/// Whether `data` is a resolved array value whose every element is a constant leaf or a constant
/// array. A rank-zero value and an array with holes are not values the evaluator hands a
/// compiled step.
bool isConstantArrayValue(const data_ptr_t &data);
/// The exact value of a typed constant, and the text of a string constant.
std::optional<literal::Value> literalOf(const data_ptr_t &data);
std::optional<std::string> stringOf(const data_ptr_t &data);
/// The text a compile-time key of a static access names its member by: the digits of an
/// integer or the characters of a string. One reading for the checker, the graph builder's
/// static access and its enum variant path.
std::optional<std::string> keyTextOfData(const data_ptr_t &data);

/// The shapes of a `match type` case that a type has besides struct and tuple: the shape bits of
/// `GCT::typeCaseBit` for an array, a function, a `T?`, a `T!`, a map and a set (an ordinary tuple
/// and a struct are told apart by the callers, which also walk their fields). A type that has one
/// carries no shape of its own for `case #tag`: whether it is a leaf is the declaration's fact.
/// Stated once: the graph builder's static expansion and the evaluator's `match type` read the
/// same shapes.
uint16_t extraTypeShapes(const Type *type);

/// The operators whose value over exact literal values is computed by the component
/// (`+ - * / % ^ neg ~`, and the comparisons that fold to a boolean). The exact arithmetic of a
/// literal expression and the arithmetic of the walk are the same computation.
bool isFoldedOperator(const std::string &group);
bool isComparisonOperator(const std::string &group);
/// The exact value of `group` over `values` (the operands, left to right); nothing when the
/// operator has no value here (integer division or a remainder by zero, a power that runs
/// away, a remainder with a float operand).
std::optional<literal::Value>
applyExactOperator(const std::string &group, const std::vector<literal::Value> &values);
/// The value a comparison of two exact values gives; nothing for any other group.
std::optional<bool>
compareExact(const std::string &group, const literal::Value &left, const literal::Value &right);
/// The exact arithmetic value of an expression written of literals only, or nothing when it is
/// not one (a name, a call, an operator the program overloads). A comparison is a boolean and
/// is returned by `foldLiteralCall`, not here. `hasProgramOverloads` says whether the program
/// declares its own operator of that group, which the folder must leave alone.
std::optional<literal::Value> foldLiteralExpression(
    const GCT::node_ptr_t &gct,
    const std::function<bool(const std::string &)> &hasProgramOverloads);

/// The exact value of a literal expression or a foldable call over literals: an arithmetic
/// operator's value, or a comparison's boolean. Nothing when the node is not one of those, an
/// operator the program overloads, or the operator has no exact value here.
using FoldedLiteral = std::variant<literal::Value, bool>;
std::optional<FoldedLiteral> foldLiteralCall(
    const GCT::node_ptr_t &gct,
    const std::function<bool(const std::string &)> &hasProgramOverloads);

/// Whether a call of `group` with `operandCount` operands lets a literal operand take the other
/// operand's type: a folded operator, or a named operator call. A call with fewer than two
/// operands has no sibling to take a type from.
bool literalOperandsRelate(const std::string &group, size_t operandCount, bool anyOperatorCall);

/// A condition may call a function of the library: a `match type` predicate is one, and its
/// body is ordinary Camel. The instance's graph answers it when the result is a constant of the
/// graph (the common case: every arm of `match type` ends in `true` or `false`). A body that
/// computes the answer from a value argument (`has_field::<T>('w')` folds the field names of T)
/// leaves a graph of operators instead; the same GCT the graph is built from is then walked
/// here, over the constants the call gives. Only pure forms are walked: data, names, blocks,
/// `match type`, `static for`/`static loop`, branches, static access, the comparison and
/// arithmetic operators, and calls of other pure functions whose arguments are constants.
///
/// The walk over GCT that answers `when` conditions, compile-time predicates over types,
/// constant formals and the constants a `static` form needs. It reads GCT and nothing else: the
/// builder hands it the name and call resolvers, so a condition is read in the declaration's
/// own module and a call inside it is folded with the same builder that asked.
class ConstantEvaluator {
  public:
    ConstantEvaluator(GCT::node_ptr_t expression, camel::core::type::type_bindings_t vars)
        : expression_(std::move(expression)), vars_(std::move(vars)) {}

    /// Evaluates the body of `func` with its parameters bound: `args` are the ordinary
    /// parameters (`constas` values included, in written order), `withArgs` the `with` ones.
    /// The stage's own scope holds the names and records it already has; a call is read from its
    /// `ResolutionRecord` and checked body.
    /// Evaluates `func` with the stage's own scope: the names and records the stage already holds,
    /// the checker's selected calls and checked bodies. No builder callback is asked; a call is
    /// read from its `ResolutionRecord` and checked body.
    static data_ptr_t runFunction(
        const GCT::node_ptr_t &func, const camel::core::type::type_bindings_t &vars,
        const std::vector<data_ptr_t> &args, const std::vector<data_ptr_t> &withArgs,
        const ConstEvalScope &scope, size_t depth, const ConstEvalRuntime *runtime = nullptr) {
        ConstantEvaluator evaluator(func->at(1), vars);
        evaluator.scope_       = std::make_shared<ConstEvalScope>(scope);
        evaluator.roundPath_ =
            scope.round != nullptr ? *scope.round : GCT::TypedTree::TypeOfRoundPath{};
        evaluator.runtime_     = runtime != nullptr ? *runtime : ConstEvalRuntime{};
        evaluator.depth_       = depth;
        FunctionType *type     = asFunctionType(func->at(0)->dataType());
        const size_t withCount = type->withTypesCount();
        for (size_t i = 0; i < withCount && i < withArgs.size(); ++i) {
            if (withArgs[i] != nullptr) {
                evaluator.env_[std::string(type->argNameAt(i))] = withArgs[i];
            }
        }
        for (size_t i = 0; i < type->normTypesCount() && i < args.size(); ++i) {
            if (args[i] != nullptr) {
                data_ptr_t value = args[i];
                Type *formal     = camel::core::type::substituteTypeVars(type->normTypeAt(i), vars);
                if (formal != nullptr && !containsTypeVar(formal) && value->type() != nullptr &&
                    value->type()->code() == TypeCode::Array && formal->code() == TypeCode::Array &&
                    !formal->equals(value->type()) && !formal->assignableFrom(value->type())) {
                    // A value whose own array type already fits the formal one keeps that type:
                    // an open formal (`T[]`) takes a value with its extents, and a fold over it
                    // still reads the shape the value has. A conversion is for a value that
                    // does not fit, not for one the position only widens to an open form.
                    if (data_ptr_t converted = convertDataTo(value, formal)) {
                        value = converted;
                    }
                }
                evaluator.env_[std::string(type->argNameAt(withCount + i))] = value;
            }
        }
        return evaluator.run();
    }

    /// Evaluates a known closure: the body is walked where the lambda was written, with the names
    /// it captured, its `with` parameters bound to `withArgs` and its ordinary parameters bound
    /// to `args`, as a call through a function value gives them.
    static data_ptr_t runClosure(
        const std::shared_ptr<ClosureData> &closure, const std::vector<data_ptr_t> &args,
        const std::vector<data_ptr_t> &withArgs = {}) {
        if (closure == nullptr || closure->func == nullptr || closure->func->size() < 2) {
            fail(EvalProblem::Construct, {}, "its closure has no body this evaluation can read");
        }
        ConstantEvaluator evaluator(closure->func->at(1), closure->vars);
        evaluator.env_              = closure->env;
        evaluator.typeEnv_          = closure->typeEnv;
        evaluator.scope_            = closure->scope;
        evaluator.roundPath_        = closure->roundPath;
        evaluator.runtime_          = closure->runtime;
        evaluator.depth_            = closure->depth + 1;
        FunctionType *type          = asFunctionType(closure->func->at(0)->dataType());
        if (type == nullptr) {
            fail(EvalProblem::Construct, {}, "its closure has no function type");
        }
        const size_t withCount = type->withTypesCount();
        for (size_t i = 0; i < withCount && i < withArgs.size(); ++i) {
            if (withArgs[i] != nullptr) {
                evaluator.env_[std::string(type->argNameAt(i))] = withArgs[i];
            }
        }
        for (size_t i = 0; i < type->normTypesCount() && i < args.size(); ++i) {
            if (args[i] != nullptr) {
                // A value passed at a position whose type is written there takes that type, as
                // an argument of a declared call does.
                data_ptr_t value = args[i];
                Type *formal =
                    camel::core::type::substituteTypeVars(type->normTypeAt(i), closure->vars);
                if (formal != nullptr && !containsTypeVar(formal) && value->type() != nullptr &&
                    value->type()->code() == TypeCode::Array && formal->code() == TypeCode::Array &&
                    !formal->equals(value->type()) && !formal->assignableFrom(value->type())) {
                    if (data_ptr_t converted = convertDataTo(value, formal)) {
                        value = converted;
                    }
                }
                evaluator.env_[std::string(type->argNameAt(withCount + i))] = value;
            }
        }
        return evaluator.run();
    }

    /// Evaluates one expression with the stage's own scope: the same names, records, selected
    /// calls and checked bodies the stage hands an evaluation it starts.
    static data_ptr_t runExpression(
        const GCT::node_ptr_t &expression, const camel::core::type::type_bindings_t &vars,
        const ConstEvalScope &scope, size_t depth, const ConstEvalRuntime *runtime = nullptr) {
        ConstantEvaluator evaluator(expression, vars);
        evaluator.scope_ = std::make_shared<ConstEvalScope>(scope);
        evaluator.roundPath_ =
            scope.round != nullptr ? *scope.round : GCT::TypedTree::TypeOfRoundPath{};
        evaluator.runtime_ = runtime != nullptr ? *runtime : ConstEvalRuntime{};
        evaluator.depth_   = depth;
        return evaluator.run();
    }

    data_ptr_t run() {
        data_ptr_t last = nullptr;
        try {
            last = eval(expression_);
        } catch (const EarlyReturn &early) {
            return early.value;
        }
        return last;
    }

  private:
    [[noreturn]] static void fail(EvalProblem kind, std::string call, std::string why) {
        throw EvalFailure{kind, std::move(call), std::move(why)};
    }

    /// A loop that needs `rounds` rounds ahead of time; the limit is read from the one limit both
    /// std::macro and this evaluator use.
    [[noreturn]] void failTooManyRounds(size_t rounds) {
        const size_t limit = camel::execute::staticRoundLimit(runtime_.context);
        throw EvalFailure{
            EvalProblem::TooManyRounds,
            {},
            std::format(
                "the loop needs {} rounds, more than the limit of {} rounds (`{}`)",
                rounds,
                limit,
                camel::execute::kMaxStaticRoundsOption),
            rounds,
            limit};
    }
    void checkRoundLimit(size_t rounds) {
        if (rounds > camel::execute::staticRoundLimit(runtime_.context)) {
            failTooManyRounds(rounds);
        }
    }

    /// The value the stage's own view gives a name, when the evaluation was started with one.
    data_ptr_t scopeValueNamed(const std::string &name) {
        if (scope_ == nullptr || scope_->view == nullptr) {
            return nullptr;
        }
        return scope_->view->valueNamed(name);
    }

    /// The value the stage's view gives a name node (`constas` frames and the like).
    data_ptr_t scopeValueOf(const GCT::node_ptr_t &node) {
        if (scope_ == nullptr || scope_->view == nullptr || node == nullptr) {
            return nullptr;
        }
        return scope_->view->valueOf(node);
    }

    Type *bound(Type *type) const {
        return camel::core::type::substituteTypeVars(type, effectiveBindings());
    }

    /// The type bindings in force while the body is walked: the function's own type parameters,
    /// plus the names the walk bound as it went (`match type` and `static loop ... for i, F in
    /// fields T` bind the type the round is on). A nested call is folded with these, so the
    /// field a predicate recurses over -- `is_plain::<F>()` inside `static loop` over
    /// `fields T` -- is the concrete field's own type and its instance is the one asked about.
    /// The loop's own name wins over an outer one of the same name, which is the scope the body
    /// is read in.
    camel::core::type::type_bindings_t effectiveBindings() const {
        camel::core::type::type_bindings_t all = vars_;
        for (const auto &entry : typeEnv_) {
            bool replaced = false;
            for (auto &outer : all) {
                if (outer.first == entry.first) {
                    outer.second = entry.second;
                    replaced     = true;
                    break;
                }
            }
            if (!replaced) {
                all.emplace_back(entry.first, entry.second);
            }
        }
        return all;
    }

    // An element of a composite literal as the value it names. A computed element is a reference
    // the enclosing execution node binds, or one the caller's resolver answers; a literal is
    // shared by every call of its function, so a resolved value is always rebuilt as a copy.
    data_ptr_t resolveElement(const data_ptr_t &element) {
        if (element == nullptr) {
            return nullptr;
        }
        if (const auto ref = std::dynamic_pointer_cast<RefData>(element)) {
            const auto found = env_.find(ref->ref());
            if (found != env_.end()) {
                return resolveData(found->second);
            }
            // An array or tuple literal at a call argument is not inside an execution node that
            // binds its computed elements: the stage's scope answers the names the literal
            // wrote, like it answers any other name the argument reads.
            if (data_ptr_t resolved = scopeValueNamed(ref->ref())) {
                return resolveData(resolved);
            }
            fail(
                EvalProblem::NameNotConstant,
                ref->ref(),
                "it reads '" + ref->ref() + "', which is not a compile-time constant");
        }
        return resolveData(element);
    }

    /// An array from values already named: its element type is the one the position states, or
    /// the values' own, and its extents are the stated ones, or the length its values give a
    /// rank-one position with an open extent. Values of another element type are converted where
    /// the type layer has that conversion.
    data_ptr_t arrayFromValues(const ArrayType *arrayType, const std::vector<data_ptr_t> &values) {
        ArrayDataFactory factory;
        Type *elemType          = arrayType->elemType();
        const bool concreteElem = elemType != nullptr && elemType->code() != TypeCode::Ref &&
                                  elemType->code() != TypeCode::Void && !containsTypeVar(elemType);
        if (concreteElem) {
            factory.setElemType(elemType);
        }
        const auto extents      = arrayType->extents();
        bool allConstantExtents = !extents.empty();
        for (const ExtentForm &extent : extents) {
            allConstantExtents = allConstantExtents && extent.isConstant();
        }
        std::vector<int64_t> statedExtents;
        if (allConstantExtents) {
            statedExtents.reserve(extents.size());
            for (const ExtentForm &extent : extents) {
                statedExtents.push_back(extent.constant());
            }
        }
        for (const data_ptr_t &source : values) {
            if (source == nullptr || source->type() == nullptr) {
                fail(EvalProblem::Construct, {}, "an element of the literal has no value");
            }
            data_ptr_t value = source;
            if (concreteElem && !elemType->equals(value->type())) {
                if (elemType->code() == TypeCode::Array &&
                    elemType->assignableFrom(value->type())) {
                    // Keep a nested array's own concrete shape; the element position's open type
                    // says the rank, and the value says the extent.
                } else {
                    data_ptr_t converted = convertDataTo(value, elemType);
                    if (converted == nullptr) {
                        fail(
                            EvalProblem::Construct,
                            {},
                            "an element of the literal does not fit '" + elemType->toString() +
                                "'");
                    }
                    value = converted;
                }
            }
            factory.add(value);
        }
        if (statedExtents.empty() && !arrayType->anyRank() && arrayType->rank() == 1 &&
            extents.size() == 1) {
            // Rank one with an open extent: the elements the value has are its length.
            statedExtents.push_back(static_cast<int64_t>(values.size()));
        }
        if (!statedExtents.empty()) {
            factory.setExtents(statedExtents);
        }
        return factory.build();
    }

    /// An array literal with a spread: its items are the written values and the elements of each
    /// spread's array, in the order they stand. The graph builder joins the pieces at run time;
    /// here each piece is known, so the value is the concatenation. A spread whose operand has no
    /// array value, or an array of another element type, is not a value this evaluation forms.
    data_ptr_t resolveSpreadLiteral(const GCT::node_ptr_t &node, const data_ptr_t &data) {
        const auto *tree        = GCT::Tree::of(node);
        const auto *spreads     = tree->spreadItemsOf(data);
        const auto *deferredRaw = tree->deferredItemsOf(data);
        const auto array        = std::static_pointer_cast<ArrayData>(data);
        const auto *arrayType   = asArrayType(data->type());
        if (arrayType == nullptr) {
            fail(EvalProblem::Construct, {}, "an array literal has no array type");
        }
        if (array->isRankZero()) {
            fail(
                EvalProblem::Construct,
                {},
                "a rank-zero array is not a value this evaluation resolves");
        }
        std::unordered_map<size_t, size_t> spreadAt;
        for (size_t i = 0; spreads != nullptr && i < spreads->size(); ++i) {
            spreadAt[(*spreads)[i].index] = i;
        }
        std::unordered_map<size_t, GCT::node_ptr_t> deferredAt;
        for (size_t i = 0; deferredRaw != nullptr && i < deferredRaw->size(); ++i) {
            deferredAt[(*deferredRaw)[i].index] = (*deferredRaw)[i].expr;
        }
        Type *elemType = arrayType->elemType();
        // A literal the front end leaves without an element type takes the type its known values
        // give it. Only a literal whose element type is stated can say a spread's elements have
        // another type than its own.
        const bool concreteElem = elemType != nullptr && elemType->code() != TypeCode::Ref &&
                                  elemType->code() != TypeCode::Void && !containsTypeVar(elemType);
        std::vector<data_ptr_t> values;
        values.reserve(array->raw().size());
        for (size_t i = 0; i < array->raw().size(); ++i) {
            if (const auto spread = spreadAt.find(i); spread != spreadAt.end()) {
                const GCT::node_ptr_t &operand = (*spreads)[spread->second].operand;
                if (operand == nullptr) {
                    fail(EvalProblem::Construct, {}, "a spread of the literal has no operand");
                }
                const data_ptr_t spreadValue = resolveData(eval(operand));
                const auto spreadArray       = std::dynamic_pointer_cast<ArrayData>(spreadValue);
                if (spreadArray == nullptr || spreadArray->type() == nullptr ||
                    spreadArray->type()->code() != TypeCode::Array) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "a spread of the literal is not an array whose elements are known");
                }
                const auto *spreadType = asArrayType(spreadArray->type());
                if (spreadType == nullptr || spreadType->rank() != 1 || spreadArray->isRankZero() ||
                    !spreadArray->resolved()) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "a spread of the literal is an array whose length this evaluation does not "
                        "know");
                }
                if (concreteElem && (spreadType->elemType() == nullptr ||
                                     !elemType->equals(spreadType->elemType()))) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "a spread of the literal has elements of another type than the literal");
                }
                for (const data_ptr_t &element : spreadArray->raw()) {
                    data_ptr_t value = resolveElement(element);
                    if (value == nullptr) {
                        fail(EvalProblem::Construct, {}, "an element of a spread has no value");
                    }
                    values.push_back(std::move(value));
                }
                continue;
            }
            if (const auto deferred = deferredAt.find(i); deferred != deferredAt.end()) {
                data_ptr_t value = resolveElement(eval(deferred->second));
                if (value == nullptr) {
                    fail(EvalProblem::Construct, {}, "an element of the literal has no value");
                }
                values.push_back(std::move(value));
                continue;
            }
            data_ptr_t value = resolveElement(array->raw()[i]);
            if (value == nullptr) {
                fail(EvalProblem::Construct, {}, "an element of the literal has no value");
            }
            values.push_back(std::move(value));
        }
        return arrayFromValues(arrayType, values);
    }

    // The value of a composite literal whose fields came from computed nodes: the GCT keeps the
    // field values as reference names, and the enclosing execution node binds each name to the
    // value it computed. The literal itself is shared by every call of the function, so the
    // resolved value is a copy. A tuple's clone and a struct's clone keep the placeholder element
    // types (`(ref, ref)`) the literal was made with, so the copy is rebuilt from the resolved
    // values: its type is then the concrete one the value has (`(int, int)`, `{ kind: string,
    // index: int }`), or the declared named struct when the literal was written for one. A
    // constant literal is returned as it is.
    data_ptr_t resolveData(const data_ptr_t &data) {
        const auto composite = std::dynamic_pointer_cast<CompositeData>(data);
        if (composite == nullptr) {
            return data;
        }
        // An array is rebuilt even when its elements are all values: a literal is written with
        // an open rank-one type, and its value's shape is the length its elements give it. A
        // resolved tuple or struct has no shape to add.
        if (composite->resolved() && std::dynamic_pointer_cast<ArrayData>(data) == nullptr) {
            return data;
        }
        if (data->type() != nullptr && data->type()->code() == TypeCode::Struct) {
            const auto *structType = static_cast<const StructType *>(data->type());
            const auto fields      = std::static_pointer_cast<StructData>(data);
            StructDataFactory factory;
            for (size_t i = 0; i < structType->size(); ++i) {
                const std::string name(structType->fieldName(i));
                const auto found = fields->raw().find(name);
                if (found == fields->raw().end() || found->second == nullptr) {
                    fail(EvalProblem::Construct, name, "a field of the literal has no value");
                }
                data_ptr_t value = resolveElement(found->second);
                if (value == nullptr) {
                    fail(EvalProblem::Construct, name, "a field of the literal has no value");
                }
                Type *fieldType = structType->typeAt(i);
                if (structType->named() && fieldType != nullptr &&
                    fieldType->code() != TypeCode::Ref && !fieldType->equals(value->type())) {
                    if (data_ptr_t converted = convertDataTo(value, fieldType)) {
                        value = converted;
                    }
                }
                factory.add(name, value);
            }
            if (structType->named()) {
                if (const auto built = factory.buildAs(const_cast<StructType *>(structType))) {
                    return built;
                }
            }
            return factory.build();
        }
        if (data->type() != nullptr && data->type()->code() == TypeCode::Tuple) {
            const auto elements = std::static_pointer_cast<TupleData>(data);
            TupleDataFactory factory;
            for (const data_ptr_t &element : elements->raw()) {
                data_ptr_t value = resolveElement(element);
                if (value == nullptr) {
                    fail(EvalProblem::Construct, {}, "an element of the literal has no value");
                }
                factory.add(value);
            }
            return factory.build();
        }
        if (data->type() != nullptr && data->type()->code() == TypeCode::Array) {
            const auto *arrayType = asArrayType(data->type());
            const auto array      = std::static_pointer_cast<ArrayData>(data);
            if (arrayType == nullptr) {
                fail(EvalProblem::Construct, {}, "an array literal has no array type");
            }
            if (array->isRankZero()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "a rank-zero array is not a value this evaluation resolves");
            }
            std::vector<data_ptr_t> values;
            values.reserve(array->raw().size());
            for (const data_ptr_t &element : array->raw()) {
                data_ptr_t value = resolveElement(element);
                if (value == nullptr) {
                    fail(EvalProblem::Construct, {}, "an element of the literal has no value");
                }
                values.push_back(std::move(value));
            }
            return arrayFromValues(arrayType, values);
        }
        const data_ptr_t copy    = data->clone(true);
        const auto copyComposite = std::dynamic_pointer_cast<CompositeData>(copy);
        std::vector<data_ptr_t> values;
        const std::vector<std::string> names = copyComposite->refs();
        values.reserve(names.size());
        for (const std::string &name : names) {
            const auto found = env_.find(name);
            if (found == env_.end()) {
                fail(
                    EvalProblem::NameNotConstant,
                    name,
                    "it reads '" + name + "', which is not a compile-time constant");
            }
            values.push_back(found->second);
        }
        copyComposite->resolve(values);
        return copy;
    }

    data_ptr_t eval(const GCT::node_ptr_t &node) {
        if (node == nullptr) {
            return nullptr;
        }
        using Kind = GCT::NodeKind;
        switch (node->type()) {
        case Kind::DATA: {
            const data_ptr_t &data = node->data();
            if (const auto *spreads = GCT::Tree::of(node)->spreadItemsOf(data);
                spreads != nullptr && !spreads->empty()) {
                return resolveSpreadLiteral(node, data);
            }
            return resolveData(data);
        }
        case Kind::TYPE:
            return nullptr;
        case Kind::DREF: {
            const auto found = env_.find(node->name());
            if (found != env_.end()) {
                return found->second;
            }
            if (data_ptr_t data = scopeValueOf(node)) {
                return data;
            }
            if (data_ptr_t data = scopeValueNamed(node->name())) {
                return data;
            }
            fail(
                EvalProblem::NameNotConstant,
                node->name(),
                "it reads '" + node->name() + "', which is not a compile-time constant");
        }
        case Kind::NREF: {
            data_ptr_t value   = eval(node->size() > 0 ? node->at(0) : nullptr);
            env_[node->name()] = value;
            return value;
        }
        case Kind::VARI:
            // A `var` declaration is its initializer: the node carries no name (the name is a
            // mutable cell, not a value). A read of it is a DREF, which the case above refuses
            // as not a compile-time constant, so a body that reads one is not folded.
            return eval(node->size() > 0 ? node->at(0) : nullptr);
        case Kind::EXEC: {
            // A block (`{ ... }`) is an EXEC nested in a body: its `return` gives the block's
            // value and the statements after it still run. Only a `return` in the body's own
            // EXEC leaves the function.
            ++execDepth_;
            data_ptr_t last = nullptr;
            try {
                for (size_t i = 0; i < node->size(); ++i) {
                    last = eval(node->at(i));
                }
            } catch (const EarlyReturn &early) {
                --execDepth_;
                if (execDepth_ == 0) {
                    throw;
                }
                return early.value;
            }
            --execDepth_;
            return last;
        }
        case Kind::EXIT:
            throw EarlyReturn{eval(node->size() > 0 ? node->at(0) : nullptr)};
        case Kind::CAST:
            return eval(node->size() > 0 ? node->at(0) : nullptr);
        case Kind::TMTCH:
            return evalTypeMatch(node);
        case Kind::SFOR:
            return evalStaticFor(node);
        case Kind::SLOOP:
            return evalStaticLoop(node);
        case Kind::PICK:
            return evalBranch(node);
        case Kind::CASE:
            return eval(node->size() > 0 ? node->at(0) : nullptr);
        case Kind::SACC:
            return evalStaticAccess(node);
        case Kind::SCOMP:
            return evalComprehension(node);
        case Kind::COMPREHENSION:
            return evalEach(node);
        case Kind::ACCS: {
            data_ptr_t base = eval(node->size() > 0 ? node->at(0) : nullptr);
            if (base == nullptr) {
                fail(EvalProblem::Construct, {}, "it reads a member of a value that is not known");
            }
            if (node->accessByIndex()) {
                const size_t index = node->accessIndex();
                if (const auto tuple = std::dynamic_pointer_cast<TupleData>(base)) {
                    if (index >= tuple->size()) {
                        fail(EvalProblem::Construct, {}, "the index of the access is out of range");
                    }
                    return tuple->get(index);
                }
                if (const auto array = std::dynamic_pointer_cast<ArrayData>(base)) {
                    const std::vector<data_ptr_t> &items = array->raw();
                    if (index >= items.size()) {
                        fail(EvalProblem::Construct, {}, "the index of the access is out of range");
                    }
                    return items[index];
                }
                fail(
                    EvalProblem::Construct,
                    {},
                    "it indexes a value whose elements are not laid out by position");
            }
            const std::string &key = node->accessKey();
            if (const auto object = std::dynamic_pointer_cast<StructData>(base)) {
                if (!object->has(key)) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "it reads a field '" + key + "' the value does not have");
                }
                return object->get(key);
            }
            fail(EvalProblem::Construct, {}, "it reads a field of a value that is not a struct");
        }
        case Kind::LINK:
            return evalCall(node);
        case Kind::TAPP:
            fail(
                EvalProblem::Construct,
                {},
                "it applies type arguments to a function outside a call");
        case Kind::FUNC: {
            auto closure = std::make_shared<
                ClosureData>(node, vars_, env_, typeEnv_, scope_, roundPath_, runtime_, depth_);
            return closure;
        }
        default:
            fail(
                EvalProblem::Construct,
                {},
                "it uses a construct this build-time evaluation does not read (kind " +
                    std::to_string(static_cast<int>(node->type())) + ")");
        }
    }

    data_ptr_t evalTypeMatch(const GCT::node_ptr_t &node) {
        Type *subject = bound(node->at(0)->dataType());
        if (subject == nullptr) {
            fail(
                EvalProblem::TypeNotConcrete,
                {},
                "it asks a 'match type' about a type that is not known yet");
        }
        // A type can often be read by its outside even when a part inside it is not settled:
        // `T[]` is an array whatever `T` becomes, `Match<rules>[]` is an array whose element the
        // build computes, and a case that names a shape reads only the outside. A case that
        // names a type reads the whole type. An arm is taken only when it matches for every
        // type the open parts can still become; an arm that may match some of them stops the
        // fold as Unknown, never at the `_` arm after it.
        const bool outsideStated = typecheck::typeOutsideStated(subject);
        const auto settled       = [](Type *type) {
            return type != nullptr && !containsTypeVar(type) && !containsTypeCall(type) &&
                   !GCT::hasTypeOfPlaceholder(type);
        };
        uint16_t shape = 0;
        if (subject->code() == TypeCode::Struct) {
            shape = GCT::typeCaseBit(GCT::TypeCaseKind::Struct);
        } else if (subject->code() == TypeCode::Tuple && tree::isInternal(subject)) {
            shape = GCT::typeCaseBit(GCT::TypeCaseKind::Tuple);
        }
        // Nothing is added for the types that are neither: being a leaf is a tag a declaration
        // states, and a case that names one is asked about the declaration there (design
        // principles 9.2). This fold holds no builder and so cannot read a declaration, which is
        // why such a case is not folded here: the same match is read by the build itself.
        for (size_t i = 1; i < node->size(); ++i) {
            if (node->at(i)->typeCaseTagCount() != 0) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "a case of its 'match type' names a tag, which the build reads");
            }
        }
        const uint16_t wildcard = GCT::typeCaseBit(GCT::TypeCaseKind::Wildcard);
        const uint16_t extra    = extraTypeShapes(subject);
        uint32_t armIndex       = 0;
        for (size_t i = 1; i < node->size(); ++i) {
            const GCT::node_ptr_t &arm = node->at(i);
            if (arm == nullptr || arm->type() != GCT::NodeKind::TCASE) {
                continue;
            }
            const uint32_t armRound    = armIndex++;
            const uint16_t patterns    = arm->typeCasePatterns();
            bool definitely            = (patterns & wildcard) != 0;
            bool maybe                 = false;
            if (!definitely) {
                definitely = (patterns & (shape | extra)) != 0;
                if (!definitely && patterns != 0 && !outsideStated) {
                    // The arm names a shape and the subject's outside is not settled yet: the
                    // arm may still match what the open subject becomes.
                    maybe = true;
                }
            }
            for (size_t k = 0; !definitely && k < arm->typeCaseTypeCount(); ++k) {
                Type *pattern = bound(arm->typeCaseTypeAt(k));
                if (pattern == nullptr) {
                    maybe = true;
                    continue;
                }
                if (typeEquals(subject, pattern)) {
                    definitely = true;
                } else if (
                    !outsideStated || !typecheck::typeOutsideStated(pattern) ||
                    containsTypeVar(pattern)) {
                    // The subject, the pattern or a part of either is not settled: the two may
                    // still become one type, and nothing here says which.
                    maybe = true;
                } else if (settled(subject) && settled(pattern)) {
                    // Both types are settled and they are not equal: this pattern cannot match.
                } else if (subject->code() != pattern->code()) {
                    // The stated outsides differ: this pattern cannot match, whatever the open
                    // parts become.
                } else {
                    // Same outside, open inside (`T[]` against `int[]`): whether the open parts
                    // make them the same is not decided by the outside.
                    maybe = true;
                }
            }
            if (definitely) {
                RoundGuard round(*this, node, armRound);
                return eval(arm->size() > 0 ? arm->at(0) : nullptr);
            }
            if (maybe) {
                fail(
                    EvalProblem::TypeNotConcrete,
                    {},
                    "it asks a 'match type' about " + subject->toString() +
                        ", which is not settled yet and a case may match it");
            }
        }
        fail(
            EvalProblem::Construct,
            {},
            "no case of its 'match type' matches " + subject->toString());
    }

    /// The evaluator's view of a written sequence: the names and values it already holds and
    /// the stage's expression evaluation. The sequence reader itself knows no evaluator.
    class SequenceAdapter final : public StaticSequenceScope {
      public:
        explicit SequenceAdapter(ConstantEvaluator &evaluator) : evaluator_(evaluator) {}
        std::optional<literal::Value> literalOf(const GCT::node_ptr_t &expr) override;
        std::optional<data_ptr_t> constantNamed(const std::string &name) override;
        std::optional<data_ptr_t> constantValueOf(const GCT::node_ptr_t &expr) override;
        Type *boundType(Type *type) override;
        Type *typeOfNode(const GCT::node_ptr_t &node) override;
        bool restTupleNamed(
            const std::string &name, Type *&tupleType,
            std::vector<gir::node_handle_t> &elements) override;
        void onRangeStepZero(std::uint64_t where, const GCT::node_ptr_t &subject) override;
        void onUnknownCall(const GCT::node_ptr_t &subject) override;

      private:
        ConstantEvaluator &evaluator_;
    };

    /// Visits each round of a `static for`/`static loop`: the field name and type for `fields T`,
    /// the position and the element's type for `indices ts`, and the element itself for a
    /// sequence the head writes out (`for i in 0..5`). Does not touch the environment.
    /// `round` is called with `(name, index, type, element)`, where `element` carries a value
    /// only for a written sequence: it is the one round value that is not a position or a name.
    void walkRounds(
        const GCT::node_ptr_t &operand, bool byIndices, bool bySequence,
        const std::function<void(
            const std::string &name, size_t index, Type *type, const int64_t *element)> &round) {
        if (bySequence) {
            SequenceAdapter adapter(*this);
            const std::optional<StaticSequence> sequence = staticLoopSequenceOf(operand, adapter);
            if (!sequence.has_value() || sequence->byElements()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "the sequence of its 'static loop' is not known when it is compiled");
            }
            const size_t rounds = sequence->rounds();
            checkRoundLimit(rounds);
            for (size_t i = 0; i < rounds; ++i) {
                const data_ptr_t value = sequence->valueAt(i);
                int64_t element        = 0;
                if (auto number = std::dynamic_pointer_cast<PrimaryData<int64_t>>(value)) {
                    element = number->data();
                } else if (auto number = std::dynamic_pointer_cast<PrimaryData<int32_t>>(value)) {
                    element = static_cast<int64_t>(number->data());
                } else {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "the sequence of its 'static loop' is not known when it is compiled");
                }
                round(std::to_string(element), i, Type::Int64(), &element);
            }
            return;
        }
        if (byIndices) {
            const data_ptr_t data = eval(operand);
            if (const auto tuple = std::dynamic_pointer_cast<TupleData>(data)) {
                checkRoundLimit(tuple->size());
                for (size_t i = 0; i < tuple->size(); ++i) {
                    const data_ptr_t element = tuple->get(i);
                    round(
                        std::to_string(i),
                        i,
                        element != nullptr ? element->type() : nullptr,
                        nullptr);
                }
                return;
            }
            const auto array = std::dynamic_pointer_cast<ArrayData>(data);
            if (array == nullptr || array->type() == nullptr ||
                array->type()->code() != TypeCode::Array) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it walks 'indices' of a value that is not a tuple or an array");
            }
            if (!array->resolved() || array->isRankZero()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it walks 'indices' of an array that has no resolved positions here");
            }
            const auto *arrayType = asArrayType(array->type());
            if (arrayType == nullptr || arrayType->anyRank() || arrayType->extents().empty()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it walks 'indices' of an array whose rank the build does not know");
            }
            size_t count      = array->raw().size();
            const auto &first = arrayType->extents()[0];
            if (first.isConstant()) {
                count = static_cast<size_t>(first.constant());
            } else if (arrayType->rank() != 1) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it walks 'indices' of an array whose length the build does not know");
            }
            Type *elementType =
                arrayType->rank() == 1 ? arrayType->elemType() : arrayType->elementAlongAxis(0);
            checkRoundLimit(count);
            for (size_t i = 0; i < count; ++i) {
                round(std::to_string(i), i, elementType, nullptr);
            }
            return;
        }
        Type *subject = bound(operand->dataType());
        if (subject == nullptr || containsTypeVar(subject)) {
            fail(
                EvalProblem::TypeNotConcrete,
                {},
                "it walks the fields of a type that still has a type variable");
        }
        if (!tree::isInternal(subject)) {
            fail(
                EvalProblem::Construct,
                {},
                "it walks the fields of a type that is not a struct or a tuple");
        }
        // The two refusals above -- `TypeNotConcrete` above, and `Construct` for a type that is not
        // a struct or an ordinary tuple -- have already answered this question. So the empty answer
        // cannot arrive here, and it throws if that ever stops being true, where a count of zero
        // would quietly walk no fields.
        const auto fields = tree::arity(subject);
        if (!fields) {
            throw std::logic_error("when: the guarded subject has no members");
        }
        checkRoundLimit(*fields);
        for (size_t i = 0; i < *fields; ++i) {
            round(
                std::string(tree::childName(subject, i)),
                i,
                tree::childType(subject, i),
                nullptr);
        }
    }

    /// Binds the walked entry in the body: its index as an `int` for `indices`, its field name
    /// as a string for `fields`, and the element itself as an `int` for a written sequence.
    void bindRoundValue(
        const std::string &valueName, const std::string &name, size_t index, bool byIndices,
        const int64_t *element = nullptr) {
        if (element != nullptr) {
            env_[valueName] = data_ptr_t(std::make_shared<PrimaryData<int64_t>>(*element));
            return;
        }
        env_[valueName] =
            byIndices
                ? data_ptr_t(std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(index)))
                : data_ptr_t(std::make_shared<StringData>(name));
    }

    data_ptr_t evalStaticFor(const GCT::node_ptr_t &node) {
        const std::string valueName = node->staticForValueName();
        const std::string typeName  = node->staticForTypeName();
        const bool byIndices        = node->staticForIndices();
        const auto saved            = env_;
        const auto savedTypes       = typeEnv_;
        walkRounds(
            node->staticForOperand(),
            byIndices,
            false,
            [&](const std::string &name, size_t index, Type *type, const int64_t *) {
                env_ = saved;
                bindRoundValue(valueName, name, index, byIndices);
                if (!typeName.empty() && type != nullptr) {
                    typeEnv_[typeName] = type;
                }
                RoundGuard round(*this, node, index);
                eval(node->staticForBody());
            });
        env_     = saved;
        typeEnv_ = savedTypes;
        return nullptr;
    }

    data_ptr_t evalStaticLoop(const GCT::node_ptr_t &node) {
        const size_t stateCount     = node->staticLoopStateCount();
        const std::string valueName = node->staticLoopValueName();
        const std::string typeName  = node->staticLoopTypeName();
        const bool byIndices        = node->staticLoopIndices();
        const bool bySequence       = node->staticLoopSequence();
        const auto saved            = env_;
        const auto savedTypes       = typeEnv_;
        std::vector<data_ptr_t> state(stateCount, nullptr);
        for (size_t j = 0; j < stateCount; ++j) {
            state[j] = eval(node->staticLoopInitial(j));
            if (const GCT::node_ptr_t stateTypeNode = node->staticLoopStateType(j);
                stateTypeNode != nullptr && state[j] != nullptr && state[j]->type() != nullptr) {
                // The head states the type the state has in each round; an empty literal's value
                // is given that element type here, as a run-time store into the state would give
                // it.
                Type *stateType = bound(stateTypeNode->dataType());
                if (stateType != nullptr && !containsTypeVar(stateType) &&
                    stateType->code() == TypeCode::Array &&
                    state[j]->type()->code() == TypeCode::Array &&
                    !stateType->equals(state[j]->type())) {
                    if (data_ptr_t converted = convertDataTo(state[j], stateType)) {
                        state[j] = converted;
                    }
                }
            }
        }
        // The value is the sequence of the states after the rounds: each round's states, the
        // state itself for one state and the states as a tuple for several. The initial value is
        // not among them and no round is the empty sequence.
        std::vector<data_ptr_t> values;
        walkRounds(
            node->staticLoopOperand(),
            byIndices,
            bySequence,
            [&](const std::string &name, size_t index, Type *type, const int64_t *element) {
                env_ = saved;
                for (size_t j = 0; j < stateCount; ++j) {
                    env_[node->staticLoopStateName(j)] = state[j];
                }
                bindRoundValue(valueName, name, index, byIndices, element);
                if (!typeName.empty() && type != nullptr) {
                    typeEnv_[typeName] = type;
                }
                RoundGuard round(*this, node, index);
                const data_ptr_t value = eval(node->staticLoopBody());
                if (stateCount == 1) {
                    state[0] = value;
                    values.push_back(value);
                    return;
                }
                const auto tuple = std::dynamic_pointer_cast<TupleData>(value);
                if (tuple == nullptr || tuple->raw().size() != stateCount) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "the body of a 'static loop' with several states is not a tuple of them");
                }
                TupleDataFactory factory;
                for (size_t j = 0; j < stateCount; ++j) {
                    state[j] = tuple->raw()[j];
                    if (state[j] == nullptr) {
                        fail(
                            EvalProblem::Construct,
                            {},
                            "a state of a 'static loop' with several states has no value");
                    }
                    factory.add(state[j]);
                }
                values.push_back(factory.build());
            });
        env_     = saved;
        typeEnv_ = savedTypes;
        // The recorded type says the sequence's element type; a fold the checker has not recorded
        // (a node the build made for itself) takes the values' own.
        Type *written = nullptr;
        if (const GCT::Tree *tree = GCT::Tree::of(node); tree != nullptr) {
            const GCT::Tree::NodeId id = tree->idOf(node);
            if (id != GCT::Tree::kInvalidNodeId) {
                if (const auto *instance =
                        camel::compile::typecheck::currentInstanceRecordOf(tree, id);
                    instance != nullptr) {
                    const auto *record =
                        camel::compile::typecheck::instanceTyped(*instance, tree, id, round());
                    written = record != nullptr ? record->type : nullptr;
                } else {
                    written = tree->typed().typeOf(id);
                }
            }
        }
        const auto *arrayType = written != nullptr ? asArrayType(bound(written)) : nullptr;
        if (arrayType == nullptr) {
            Type *elementType = nullptr;
            if (stateCount == 1) {
                elementType = state[0] != nullptr ? state[0]->type() : nullptr;
            } else {
                std::vector<Type *> parts;
                bool complete = true;
                for (size_t j = 0; j < stateCount; ++j) {
                    Type *part = state[j] != nullptr ? state[j]->type() : nullptr;
                    complete   = complete && part != nullptr;
                    parts.push_back(part);
                }
                elementType = complete ? TupleType::create(parts) : nullptr;
            }
            if (elementType != nullptr) {
                arrayType = ArrayType::create(elementType);
            }
        }
        if (arrayType == nullptr) {
            if (values.empty()) {
                return nullptr;
            }
            fail(EvalProblem::Construct, {}, "the sequence of a 'static loop' has no element type");
        }
        return arrayFromValues(arrayType, values);
    }

    data_ptr_t evalBranch(const GCT::node_ptr_t &node) {
        const GCT::BranchKind kind = node->branchKind();
        if (kind == GCT::BranchKind::LogicalAnd || kind == GCT::BranchKind::LogicalOr) {
            bool left = false;
            if (!asBool(eval(node->at(0)), left)) {
                throw EvalFailure{
                    EvalProblem::Effects,
                    {},
                    "the left side of a logical operator is not a bool"};
            }
            if (kind == GCT::BranchKind::LogicalAnd && !left) {
                return makeBool(false);
            }
            if (kind == GCT::BranchKind::LogicalOr && left) {
                return makeBool(true);
            }
            for (size_t i = 1; i < node->size(); ++i) {
                const GCT::node_ptr_t &arm = node->at(i);
                const bool wanted          = kind == GCT::BranchKind::LogicalAnd
                                                 ? arm->caseType() == GCT::CaseType::True
                                                 : arm->caseType() == GCT::CaseType::Else;
                if (wanted) {
                    return eval(arm->size() > 0 ? arm->at(0) : nullptr);
                }
            }
            throw EvalFailure{
                EvalProblem::Construct,
                {},
                "a logical branch has no arm for the side taken"};
        }
        if (kind == GCT::BranchKind::Cond) {
            bool test = false;
            if (!asBool(eval(node->at(0)), test)) {
                fail(EvalProblem::Construct, {}, "the condition of an 'if' is not a bool");
            }
            for (size_t i = 1; i < node->size(); ++i) {
                const GCT::node_ptr_t &arm = node->at(i);
                const bool wanted          = test ? arm->caseType() == GCT::CaseType::True
                                                  : arm->caseType() == GCT::CaseType::Else;
                if (wanted) {
                    return eval(arm->size() > 0 ? arm->at(0) : nullptr);
                }
            }
            return nullptr;
        }
        fail(
            EvalProblem::Construct,
            {},
            "it branches on a value this build-time evaluation cannot compare");
    }

    data_ptr_t evalCall(const GCT::node_ptr_t &node) {
        const GCT::node_ptr_t &callee = node->at(0);
        GCT::node_ptr_t head          = callee;
        while (head != nullptr && head->type() == GCT::NodeKind::WITH) {
            head = head->at(0);
        }
        // A callee that names a value the evaluation already holds -- a local function value or a
        // function literal written in place -- is called through that value. A name that may be a
        // declaration is left to the builder's resolver below.
        std::shared_ptr<ClosureData> closure;
        if (head != nullptr && head->type() == GCT::NodeKind::DREF) {
            if (const auto found = env_.find(head->name()); found != env_.end()) {
                closure = std::dynamic_pointer_cast<ClosureData>(found->second);
            }
        } else if (head != nullptr && head->type() == GCT::NodeKind::FUNC) {
            closure = std::dynamic_pointer_cast<ClosureData>(eval(head));
        }
        const std::string name =
            callee->type() == GCT::NodeKind::DREF
                ? plainName(callee->name())
                : (callee->type() == GCT::NodeKind::TAPP && callee->size() > 0 &&
                           callee->at(0)->type() == GCT::NodeKind::DREF
                       ? plainName(callee->at(0)->name())
                       : std::string{});
        std::vector<data_ptr_t> args;
        for (size_t i = 1; i < node->size(); ++i) {
            args.push_back(eval(node->at(i)));
        }
        if (closure != nullptr) {
            std::vector<data_ptr_t> withArgs;
            for (GCT::node_ptr_t at = callee; at != nullptr && at->type() == GCT::NodeKind::WITH;
                 at                 = at->at(0)) {
                for (size_t i = 1; i < at->size(); ++i) {
                    withArgs.push_back(eval(at->at(i)));
                }
            }
            try {
                return runClosure(closure, args, withArgs);
            } catch (const EvalFailure &failure) {
                // The callee is a function value the build knows, but its body may still read a
                // value the build does not: a name the closure captured at run time. That is not
                // an effect of the call and not a bad argument, but a body the build cannot read,
                // so it is reported as such rather than as an effect or an argument that is not
                // constant. A failure that already says which construct it stopped at is kept.
                if (failure.kind == EvalProblem::NameNotConstant) {
                    throw EvalFailure{
                        EvalProblem::Construct,
                        name,
                        "the callee is a function value whose body reads '" +
                            (failure.call.empty() ? std::string("a name") : failure.call) +
                            "', which is not a compile-time constant"};
                }
                throw;
            }
        }
        if (scope_ != nullptr) {
            std::vector<data_ptr_t> withArgs;
            for (GCT::node_ptr_t at = callee; at != nullptr && at->type() == GCT::NodeKind::WITH;
                 at                 = at->at(0)) {
                for (size_t i = 1; i < at->size(); ++i) {
                    withArgs.push_back(eval(at->at(i)));
                }
            }
            // The call site gives the name the call writes and the record its selection made; the
            // evaluator selects nothing itself and runs the checked body that record names.
            return evaluateCall(
                node,
                name,
                recordOf(*scope_, node),
                args,
                withArgs,
                *scope_,
                roundPath_,
                effectiveBindings(),
                depth_,
                runtime_,
                scope_->allowComposite);
        }
        fail(
            EvalProblem::Construct,
            name,
            "it calls '" + (name.empty() ? std::string("an expression") : name) +
                "', which this build-time evaluation cannot read");
    }

    /// `.[key]` on a comprehension this evaluation built: the element at the field name (a
    /// struct) or the position (a tuple). The comprehension itself was not a constant; the
    /// element it selects is.
    data_ptr_t evalStaticAccess(const GCT::node_ptr_t &node) {
        const GCT::node_ptr_t &target = node->staticAccessTarget();
        const data_ptr_t key          = eval(node->staticAccessKey());
        const EvalComposite *built    = nullptr;
        data_ptr_t targetData         = nullptr;
        if (target != nullptr && target->type() == GCT::NodeKind::SCOMP) {
            eval(target);
            const auto found = composites_.find(target);
            if (found == composites_.end()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it reads an element of a comprehension that has no value here");
            }
            built = &found->second;
        } else {
            targetData = eval(target);
        }
        if (key == nullptr || key->type() == nullptr) {
            fail(EvalProblem::Construct, {}, "the key of the access is not a constant");
        }
        std::optional<size_t> index;
        if (key->type()->code() == TypeCode::String) {
            const std::string &text = std::dynamic_pointer_cast<StringData>(key)->data();
            if (built != nullptr) {
                for (size_t i = 0; i < built->names.size(); ++i) {
                    if (built->names[i] == text) {
                        index = i;
                        break;
                    }
                }
            }
            if (!index.has_value()) {
                uint32_t parsedIndex = 0;
                const char *begin    = text.data();
                const char *end      = begin + text.size();
                const auto parsed    = std::from_chars(begin, end, parsedIndex);
                if (parsed.ec == std::errc() && parsed.ptr == end) {
                    index = parsedIndex;
                }
            }
        } else if (key->type()->code() == TypeCode::Int64) {
            index =
                static_cast<size_t>(std::dynamic_pointer_cast<PrimaryData<int64_t>>(key)->data());
        } else if (key->type()->code() == TypeCode::Int32) {
            index =
                static_cast<size_t>(std::dynamic_pointer_cast<PrimaryData<int32_t>>(key)->data());
        }
        if (!index.has_value()) {
            fail(EvalProblem::Construct, {}, "the key of the access is not a name or an index");
        }
        if (built != nullptr) {
            if (*index >= built->values.size()) {
                fail(EvalProblem::Construct, {}, "the key of the access is out of range");
            }
            return built->values[*index];
        }
        if (const auto array = std::dynamic_pointer_cast<ArrayData>(targetData)) {
            if (!array->resolved() || array->isRankZero()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it reads a position of an array that has no resolved value here");
            }
            const auto *arrayType = array->type() != nullptr ? asArrayType(array->type()) : nullptr;
            if (arrayType == nullptr || arrayType->anyRank() || arrayType->rank() != 1) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it reads a position of an array of rank greater than one");
            }
            if (*index >= array->raw().size()) {
                fail(EvalProblem::Construct, {}, "the key of the access is out of range");
            }
            return array->raw()[*index];
        }
        const auto tuple = std::dynamic_pointer_cast<TupleData>(targetData);
        if (tuple == nullptr) {
            fail(
                EvalProblem::Construct,
                {},
                "it reads an element of a value of type '" +
                    (targetData != nullptr && targetData->type() != nullptr
                         ? targetData->type()->toString()
                         : std::string("unknown")) +
                    "', and this build-time evaluation does not read that");
        }
        if (*index >= tuple->size()) {
            fail(EvalProblem::Construct, {}, "the key of the access is out of range");
        }
        return tuple->get(*index);
    }

    /// A repetition over known elements: `each for x in ... do ...` and the list comprehension
    /// `[e for x in ...]`. The space is the array or range whose elements are known, the rounds
    /// are evaluated one by one with the element name bound, and the kept results are the array
    /// the repetition gives.
    data_ptr_t evalEach(const GCT::node_ptr_t &node) {
        if (node->eachNameCount() != 1) {
            fail(
                EvalProblem::Construct,
                {},
                "a repetition over several names is not a value this evaluation reads");
        }
        const std::string name = node->eachElementName();
        // `a..b` is the interval spelling: GCT carries it as the compiler's composition call,
        // which the checker does not select as a call, so reading it through the call path asks
        // for a selection that does not exist. The sequence reader a `static loop` uses reads the
        // two bounds and builds the integers the interval names, constants and known names alike.
        const GCT::node_ptr_t spaceNode = node->eachSpace();
        std::optional<StaticSequence> sequence;
        std::shared_ptr<ArrayData> arraySpace;
        std::optional<RangeRounds> rangeRounds;
        size_t roundCount = 0;
        if (isIntervalExpr(spaceNode)) {
            SequenceAdapter adapter(*this);
            sequence = staticLoopSequenceOf(spaceNode, adapter);
            if (!sequence.has_value() || sequence->byElements()) {
                fail(
                    EvalProblem::ArgumentNotConstant,
                    {},
                    "the interval a repetition walks has no known integer ends");
            }
            roundCount = sequence->rounds();
        } else {
            const data_ptr_t space = eval(spaceNode);
            if (space == nullptr) {
                fail(EvalProblem::Construct, {}, "the space of a repetition has no known value");
            }
            if (const auto array = std::dynamic_pointer_cast<ArrayData>(space)) {
                const auto *arrayType =
                    array->type() != nullptr ? asArrayType(array->type()) : nullptr;
                if (!array->resolved() || array->isRankZero() || arrayType == nullptr ||
                    arrayType->anyRank() || arrayType->rank() != 1) {
                    fail(
                        EvalProblem::ArgumentNotConstant,
                        {},
                        "the space of a repetition is not a resolved one-dimensional array");
                }
                arraySpace = array;
                roundCount = array->raw().size();
            } else if (const auto range = std::dynamic_pointer_cast<StructData>(space)) {
                const auto *rangeType =
                    range->type() != nullptr && range->type()->code() == TypeCode::Struct
                        ? tt::as_ptr<StructType>(range->type())
                        : nullptr;
                if (rangeType == nullptr || rangeType->size() != 3) {
                    fail(
                        EvalProblem::ArgumentNotConstant,
                        {},
                        "the space of a repetition is not a resolved array or range");
                }
                int64_t ends[3] = {0, 0, 0};
                for (size_t i = 0; i < 3; ++i) {
                    const data_ptr_t field = range->get(std::string(rangeType->fieldName(i)));
                    const std::optional<literal::Value> literal = literalOf(field);
                    const std::optional<int64_t> integer =
                        literal.has_value() ? literal->asInt64() : std::nullopt;
                    if (!integer.has_value()) {
                        fail(
                            EvalProblem::ArgumentNotConstant,
                            {},
                            "the range a repetition walks has no integer ends and step");
                    }
                    ends[i] = *integer;
                }
                if (ends[2] == 0) {
                    fail(
                        EvalProblem::Construct,
                        {},
                        "the range a repetition walks has a step of 0");
                }
                rangeRounds = rangeRoundValues(ends[0], ends[1], ends[2]);
                roundCount  = rangeRounds->size();
            } else {
                fail(
                    EvalProblem::ArgumentNotConstant,
                    {},
                    "the space of a repetition is not a resolved array or range");
            }
        }
        // One limit for every ahead-of-time loop, read where the loop is about to run. The rounds
        // are produced one at a time below; a ten-billion-round range is a count until it is
        // refused here, never a list of ten billion values.
        checkRoundLimit(roundCount);
        const auto elementAt = [&](size_t index) -> data_ptr_t {
            if (sequence.has_value()) {
                return sequence->valueAt(index);
            }
            if (rangeRounds.has_value()) {
                return std::make_shared<PrimaryData<int64_t>>(rangeRounds->at(index));
            }
            return arraySpace->raw()[index];
        };

        Type *elementType = nullptr;
        // The repetition node's own type is recorded beside the tree; its payload holds the
        // element names, not a `TYPE` node, so `node->dataType()` would read those names as a
        // type. A repetition the front end leaves untyped carries no record; the values its
        // rounds give say what the array's elements are then.
        Type *written = nullptr;
        if (const GCT::Tree *tree = GCT::Tree::of(node); tree != nullptr) {
            const GCT::Tree::NodeId id = tree->idOf(node);
            if (id != GCT::Tree::kInvalidNodeId) {
                // A node of an instance's checked copy: its record is read through the instance
                // table's accessor (the current instance entry names the copy); a read outside
                // every instance entry keeps reading the declaration tree.
                if (const auto *instance =
                        camel::compile::typecheck::currentInstanceRecordOf(tree, id);
                    instance != nullptr) {
                    const auto *record =
                        camel::compile::typecheck::instanceTyped(*instance, tree, id, round());
                    written = record != nullptr ? record->type : nullptr;
                } else {
                    written = tree->typed().typeOf(id);
                }
            }
        }
        if (written != nullptr) {
            if (Type *resultType = bound(written);
                resultType != nullptr && resultType->code() == TypeCode::Array) {
                const auto *arrayType = asArrayType(resultType);
                if (arrayType != nullptr && arrayType->elemType() != nullptr &&
                    arrayType->elemType()->code() != TypeCode::Void &&
                    !containsTypeVar(arrayType->elemType())) {
                    elementType = arrayType->elemType();
                }
            }
        }
        ArrayDataFactory factory;
        if (elementType != nullptr) {
            factory.setElemType(elementType);
        }
        const GCT::node_ptr_t condition = node->eachCondition();
        const GCT::node_ptr_t body      = node->eachBody();
        const auto saved                = env_;
        const auto savedTypes           = typeEnv_;
        size_t produced                 = 0;
        try {
            for (size_t round = 0; round < roundCount; ++round) {
                const data_ptr_t element = elementAt(round);
                env_                     = saved;
                env_[name]               = element;
                if (condition != nullptr) {
                    bool holds = false;
                    if (!asBool(eval(condition), holds)) {
                        fail(
                            EvalProblem::Construct,
                            {},
                            "the condition of a repetition is not a bool");
                    }
                    if (!holds) {
                        continue;
                    }
                }
                data_ptr_t value = nullptr;
                try {
                    value = eval(body);
                } catch (const EarlyReturn &early) {
                    value = early.value;
                }
                if (value == nullptr || value->type() == nullptr) {
                    fail(EvalProblem::Construct, {}, "a round of the repetition gives no value");
                }
                factory.add(value);
                ++produced;
            }
        } catch (...) {
            env_     = saved;
            typeEnv_ = savedTypes;
            throw;
        }
        env_     = saved;
        typeEnv_ = savedTypes;
        // A repetition's value has the rank its position states; an open rank-one position takes
        // the extent the rounds it kept gave, and an untyped repetition is rank one with that
        // extent. A fold over a repetition needs the concrete shape its value actually has.
        const auto *resultArray = written != nullptr ? asArrayType(written) : nullptr;
        std::vector<int64_t> extents;
        if (resultArray == nullptr || resultArray->anyRank() || resultArray->rank() == 1) {
            extents.push_back(static_cast<int64_t>(produced));
        } else if (!resultArray->extents().empty()) {
            bool allConstant = true;
            for (const ExtentForm &extent : resultArray->extents()) {
                allConstant = allConstant && extent.isConstant();
            }
            if (allConstant) {
                extents.reserve(resultArray->extents().size());
                for (const ExtentForm &extent : resultArray->extents()) {
                    extents.push_back(extent.constant());
                }
            }
        }
        if (!extents.empty()) {
            factory.setExtents(extents);
        }
        return factory.build();
    }

    /// A comprehension built here: a tuple of the values its rounds produced, with the field
    /// names of a struct comprehension. The value itself is not a constant.
    data_ptr_t evalComprehension(const GCT::node_ptr_t &node) {
        const GCT::node_ptr_t &generator = node->comprehensionGenerator();
        if (generator == nullptr || generator->type() != GCT::NodeKind::SFOR) {
            fail(
                EvalProblem::Construct,
                {},
                "it builds a comprehension this evaluation cannot fill");
        }
        EvalComposite built;
        const std::string valueName = generator->staticForValueName();
        const std::string typeName  = generator->staticForTypeName();
        const bool byIndices        = generator->staticForIndices();
        const auto saved            = env_;
        const auto savedTypes       = typeEnv_;
        walkRounds(
            generator->staticForOperand(),
            byIndices,
            false,
            [&](const std::string &name, size_t index, Type *type, const int64_t *) {
                env_ = saved;
                bindRoundValue(valueName, name, index, byIndices);
                if (!typeName.empty() && type != nullptr) {
                    typeEnv_[typeName] = type;
                }
                built.names.push_back(name);
                RoundGuard round(*this, generator, index);
                built.values.push_back(eval(generator->staticForBody()));
            });
        env_              = saved;
        typeEnv_          = savedTypes;
        composites_[node] = std::move(built);
        return nullptr;
    }

    GCT::node_ptr_t expression_;
    camel::core::type::type_bindings_t vars_;
    std::unordered_map<std::string, data_ptr_t> env_;
    std::unordered_map<std::string, Type *> typeEnv_;
    /// The stage's scope: the names, local constants and records the stage already holds.
    std::shared_ptr<const ConstEvalScope> scope_;
    /// Stands the evaluator in one round of a static expansion while it evaluates that round's
    /// body: the round path a call inside it reads its record by, and the path a nested
    /// evaluation starts from.
    struct RoundGuard {
        ConstantEvaluator &self;
        RoundGuard(ConstantEvaluator &evaluator, const GCT::Node *owner, size_t index)
            : self(evaluator) {
            self.roundPath_.push_back(
                GCT::TypedTree::TypeOfRound{owner, static_cast<uint32_t>(index)});
        }
        ~RoundGuard() { self.roundPath_.pop_back(); }
        RoundGuard(const RoundGuard &)            = delete;
        RoundGuard &operator=(const RoundGuard &) = delete;
    };
    /// The round path the evaluation stands in: the stage's path when it started, with each
    /// static round the evaluator itself enters, and each arm of a `match type` it takes.
    GCT::TypedTree::TypeOfRoundPath roundPath_;
    const GCT::TypedTree::TypeOfRoundPath &round() const { return roundPath_; }
    /// The runtime context whose executor holds an operator's kernel; null when this evaluation
    /// has no runtime context, and then an operator call is not read.
    ConstEvalRuntime runtime_;
    size_t depth_ = 0;
    /// How many EXECs enclose the expression being evaluated: 1 is the body itself, more is a
    /// block nested in it, whose `return` gives the block's value.
    size_t execDepth_ = 0;
    /// The comprehensions this evaluation built, by node: an element read from one is a value.
    std::unordered_map<const GCT::Node *, EvalComposite> composites_;
};

inline std::optional<literal::Value>
ConstantEvaluator::SequenceAdapter::literalOf(const GCT::node_ptr_t &expr) {
    if (expr == nullptr || expr->type() != GCT::NodeKind::DATA) {
        return std::nullopt;
    }
    const literal::Value *written = GCT::Tree::of(expr)->literalValueOf(expr);
    return written != nullptr ? std::optional<literal::Value>(*written) : std::nullopt;
}

inline std::optional<data_ptr_t>
ConstantEvaluator::SequenceAdapter::constantNamed(const std::string &name) {
    const auto at = evaluator_.env_.find(name);
    if (at != evaluator_.env_.end()) {
        return at->second != nullptr ? std::optional<data_ptr_t>(at->second) : std::nullopt;
    }
    if (data_ptr_t value = evaluator_.scopeValueNamed(name)) {
        return value;
    }
    return std::nullopt;
}

inline std::optional<data_ptr_t>
ConstantEvaluator::SequenceAdapter::constantValueOf(const GCT::node_ptr_t &expr) {
    try {
        return evaluator_.eval(expr);
    } catch (const EvalFailure &) {
        return std::nullopt;
    }
}

inline Type *ConstantEvaluator::SequenceAdapter::boundType(Type *type) {
    return evaluator_.bound(type);
}

inline Type *ConstantEvaluator::SequenceAdapter::typeOfNode(const GCT::node_ptr_t &node) {
    return node != nullptr ? evaluator_.bound(node->dataType()) : nullptr;
}

inline bool ConstantEvaluator::SequenceAdapter::restTupleNamed(
    const std::string &, Type *&, std::vector<gir::node_handle_t> &) {
    return false;
}

inline void
ConstantEvaluator::SequenceAdapter::onRangeStepZero(std::uint64_t, const GCT::node_ptr_t &) {
    ConstantEvaluator::fail(EvalProblem::Construct, {}, "the step of its 'range' is zero");
}

inline void ConstantEvaluator::SequenceAdapter::onUnknownCall(const GCT::node_ptr_t &) {}

} // namespace camel::compile::const_eval
