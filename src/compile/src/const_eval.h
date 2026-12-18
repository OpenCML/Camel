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
#include "camel/compile/literal.h"
#include "gct/const_value.h"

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
    Construct,
};

struct EvalFailure {
    EvalProblem kind = EvalProblem::Construct;
    /// The call the refusal is about, when it is a nested one; empty for the call being folded.
    std::string call;
    std::string why;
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

using EvalDataResolver = std::function<data_ptr_t(const std::string &)>;
using EvalCallResolver = std::function<data_ptr_t(
    const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
    const std::vector<data_ptr_t> &arguments,
    const std::function<data_ptr_t(const GCT::node_ptr_t &)> &evalArgument,
    const camel::core::type::type_bindings_t &vars, size_t depth)>;
/// How the evaluator works out the sequence of a `static loop` whose head writes one out
/// (`for i in 0..5`). It is the same reading the graph builder
/// uses (`Builder::staticLoopIntSequenceOf`, the `int` half of `Builder::staticLoopSequenceOf`,
/// which has no room for a type or for another element type), passed in as a callback because
/// the evaluator is a helper that holds no builder: a `when` predicate and the expansion must
/// agree on the elements a head names, and a sequence the compiler cannot work out comes back
/// as nothing.
using EvalSequenceResolver =
    std::function<std::optional<std::vector<int64_t>>(const GCT::node_ptr_t &)>;
/// The name an operator was written under, without the builtin prefix.
std::string plainName(const std::string &written);
data_ptr_t makeBool(bool value);
bool asBool(const data_ptr_t &data, bool &value);
/// Whether a value of this type can be a compile-time constant at all: a number, a bool or a
/// string. A composite, a function or a handle cannot (nothing would hold its identity).
bool isConstantKind(Type *type);
/// A tag argument is a place (`Place`) or another closed value of the design: a struct or a
/// tuple of constant leaves. Only the tag-argument evaluation opts into this; a `when` condition
/// and a constant call still read a scalar.
bool isCompositeConstantKind(Type *type);
/// The exact value of a typed constant, and the text of a string constant.
std::optional<literal::Value> literalOf(const data_ptr_t &data);
std::optional<std::string> stringOf(const data_ptr_t &data);

bool isArithmeticOperator(const std::string &name);
bool isOrderingOperator(const std::string &name);
/// The operators the evaluator computes itself: a comparison, a logical operator, arithmetic.
bool isBuiltinOperatorName(const std::string &name);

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
/// The exact value of an expression written of literals only, or nothing when it is not one (a
/// name, a call, an operator the program overloads). `hasProgramOverloads` says whether the
/// program declares its own operator of that group, which the folder must leave alone.
std::optional<literal::Value> foldLiteralExpression(
    const GCT::node_ptr_t &gct,
    const std::function<bool(const std::string &)> &hasProgramOverloads);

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
    static data_ptr_t runFunction(
        const GCT::node_ptr_t &func, const camel::core::type::type_bindings_t &vars,
        const std::vector<data_ptr_t> &args, const std::vector<data_ptr_t> &withArgs,
        EvalDataResolver dataResolver, EvalCallResolver callResolver,
        EvalSequenceResolver sequenceResolver, size_t depth) {
        ConstantEvaluator evaluator(func->at(1), vars);
        evaluator.dataResolver_     = std::move(dataResolver);
        evaluator.callResolver_     = std::move(callResolver);
        evaluator.sequenceResolver_ = std::move(sequenceResolver);
        evaluator.depth_            = depth;
        FunctionType *type          = asFunctionType(func->at(0)->dataType());
        const size_t withCount      = type->withTypesCount();
        for (size_t i = 0; i < withCount && i < withArgs.size(); ++i) {
            if (withArgs[i] != nullptr) {
                evaluator.env_[std::string(type->argNameAt(i))] = withArgs[i];
            }
        }
        for (size_t i = 0; i < type->normTypesCount() && i < args.size(); ++i) {
            if (args[i] != nullptr) {
                evaluator.env_[std::string(type->argNameAt(withCount + i))] = args[i];
            }
        }
        return evaluator.run();
    }

    /// Evaluates one expression: the argument of a call being folded, or a `when` condition's
    /// value.
    static data_ptr_t runExpression(
        const GCT::node_ptr_t &expression, const camel::core::type::type_bindings_t &vars,
        EvalDataResolver dataResolver, EvalCallResolver callResolver,
        EvalSequenceResolver sequenceResolver, size_t depth) {
        ConstantEvaluator evaluator(expression, vars);
        evaluator.dataResolver_     = std::move(dataResolver);
        evaluator.callResolver_     = std::move(callResolver);
        evaluator.sequenceResolver_ = std::move(sequenceResolver);
        evaluator.depth_            = depth;
        return evaluator.run();
    }

    /// The value of a built-in operator over constants (an arithmetic operator, a comparison, a
    /// logical operator): the same computation a body's operator expression gets.
    static data_ptr_t
    runBuiltinCall(const std::string &name, const std::vector<data_ptr_t> &arguments) {
        ConstantEvaluator evaluator(nullptr, {});
        return evaluator.evalBuiltinCall(name, arguments);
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
        if (composite == nullptr || composite->resolved()) {
            return data;
        }
        const auto resolveElement = [&](const data_ptr_t &element) -> data_ptr_t {
            if (element == nullptr) {
                return nullptr;
            }
            if (const auto ref = std::dynamic_pointer_cast<RefData>(element)) {
                const auto found = env_.find(ref->ref());
                if (found == env_.end()) {
                    fail(
                        EvalProblem::NameNotConstant,
                        ref->ref(),
                        "it reads '" + ref->ref() + "', which is not a compile-time constant");
                }
                return resolveData(found->second);
            }
            return resolveData(element);
        };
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
        case Kind::DATA:
            return resolveData(node->data());
        case Kind::TYPE:
            return nullptr;
        case Kind::DREF: {
            const auto found = env_.find(node->name());
            if (found != env_.end()) {
                return found->second;
            }
            if (dataResolver_ != nullptr) {
                if (data_ptr_t data = dataResolver_(node->name())) {
                    return data;
                }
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
        case Kind::LINK:
            return evalCall(node);
        case Kind::TAPP:
            fail(
                EvalProblem::Construct,
                {},
                "it applies type arguments to a function outside a call");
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
        if (subject == nullptr || containsTypeVar(subject)) {
            // Not known yet: the `_` arm is not the answer for a type nobody has bound.
            fail(
                EvalProblem::TypeNotConcrete,
                {},
                "it asks a 'match type' about " +
                    (subject != nullptr ? subject->toString() : std::string("an unknown type")) +
                    ", which still has a type variable");
        }
        uint16_t shape = 0;
        if (subject->code() == TypeCode::Struct) {
            shape = GCT::typeCaseBit(GCT::TypeCaseKind::Struct);
        } else if (subject->code() == TypeCode::Tuple && tree::isInternal(subject)) {
            shape = GCT::typeCaseBit(GCT::TypeCaseKind::Tuple);
        }
        // Nothing is added for the types that are neither: being a leaf is a tag a declaration
        // states, and a case that names one is asked about the declaration there (design
        // principles 6.2). This fold holds no builder and so cannot read a declaration, which is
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
        for (size_t i = 1; i < node->size(); ++i) {
            const GCT::node_ptr_t &arm = node->at(i);
            bool selected = (arm->typeCasePatterns() & (shape | wildcard | extra)) != 0;
            for (size_t k = 0; !selected && k < arm->typeCaseTypeCount(); ++k) {
                Type *pattern = bound(arm->typeCaseTypeAt(k));
                selected =
                    pattern != nullptr && !containsTypeVar(pattern) && typeEquals(subject, pattern);
            }
            if (selected) {
                return eval(arm->size() > 0 ? arm->at(0) : nullptr);
            }
        }
        fail(
            EvalProblem::Construct,
            {},
            "no case of its 'match type' matches " + subject->toString());
    }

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
            const std::optional<std::vector<int64_t>> elements =
                sequenceResolver_ ? sequenceResolver_(operand) : std::nullopt;
            if (!elements.has_value()) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "the sequence of its 'static loop' is not known when it is compiled");
            }
            for (size_t i = 0; i < elements->size(); ++i) {
                const int64_t element = (*elements)[i];
                round(std::to_string(element), i, Type::Int64(), &element);
            }
            return;
        }
        if (byIndices) {
            const data_ptr_t data = eval(operand);
            const auto tuple      = std::dynamic_pointer_cast<TupleData>(data);
            if (tuple == nullptr) {
                fail(
                    EvalProblem::Construct,
                    {},
                    "it walks 'indices' of a value that is not a tuple");
            }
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
                eval(node->staticForBody());
            });
        env_     = saved;
        typeEnv_ = savedTypes;
        return nullptr;
    }

    data_ptr_t evalStaticLoop(const GCT::node_ptr_t &node) {
        if (node->staticLoopStateCount() != 1) {
            fail(
                EvalProblem::Construct,
                {},
                "a 'static loop' with several states is not evaluated here");
        }
        const std::string valueName = node->staticLoopValueName();
        const std::string typeName  = node->staticLoopTypeName();
        const bool byIndices        = node->staticLoopIndices();
        const bool bySequence       = node->staticLoopSequence();
        const auto saved            = env_;
        const auto savedTypes       = typeEnv_;
        data_ptr_t state            = eval(node->staticLoopInitial(0));
        walkRounds(
            node->staticLoopOperand(),
            byIndices,
            bySequence,
            [&](const std::string &name, size_t index, Type *type, const int64_t *element) {
                env_                               = saved;
                env_[node->staticLoopStateName(0)] = state;
                bindRoundValue(valueName, name, index, byIndices, element);
                if (!typeName.empty() && type != nullptr) {
                    typeEnv_[typeName] = type;
                }
                state = eval(node->staticLoopBody());
            });
        env_     = saved;
        typeEnv_ = savedTypes;
        return state;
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

    data_ptr_t evalBuiltinCall(const std::string &name, const std::vector<data_ptr_t> &args) {
        if (name == "__eq__" || name == "__ne__" || name == "__neq__") {
            if (args.size() != 2) {
                fail(EvalProblem::Construct, name, "a comparison does not have two sides");
            }
            const bool equal = args[0] != nullptr && args[1] != nullptr && args[0]->equals(args[1]);
            return makeBool(name == "__eq__" ? equal : !equal);
        }
        if (name == "__not__") {
            bool value = false;
            if (args.size() != 1 || !asBool(args[0], value)) {
                fail(
                    EvalProblem::Construct,
                    name,
                    "'!' is applied to something that is not a bool");
            }
            return makeBool(!value);
        }
        if (name == "__and__" || name == "__or__") {
            bool left = false, right = false;
            if (args.size() != 2 || !asBool(args[0], left) || !asBool(args[1], right)) {
                fail(EvalProblem::Construct, name, "a logical operator is not applied to bools");
            }
            return makeBool(name == "__and__" ? left && right : left || right);
        }
        if (isOrderingOperator(name)) {
            if (args.size() != 2) {
                fail(EvalProblem::Construct, name, "a comparison does not have two sides");
            }
            int order        = 0;
            const auto left  = literalOf(args[0]);
            const auto right = literalOf(args[1]);
            if (left.has_value() && right.has_value()) {
                order = left->compare(*right);
            } else {
                const auto leftText  = stringOf(args[0]);
                const auto rightText = stringOf(args[1]);
                if (!leftText.has_value() || !rightText.has_value()) {
                    fail(
                        EvalProblem::Construct,
                        name,
                        "its operands are not values this evaluation can compare");
                }
                order = *leftText < *rightText ? -1 : (*leftText > *rightText ? 1 : 0);
            }
            const bool value = name == "__lt__"   ? order < 0
                               : name == "__le__" ? order <= 0
                               : name == "__gt__" ? order > 0
                                                  : order >= 0;
            return makeBool(value);
        }
        if (name == "__add__") {
            const auto left  = stringOf(args[0]);
            const auto right = stringOf(args[1]);
            if (left.has_value() && right.has_value()) {
                return std::make_shared<StringData>(*left + *right);
            }
        }
        if (isArithmeticOperator(name)) {
            const size_t wanted = name == "__neg__" ? 1 : 2;
            if (args.size() != wanted) {
                fail(EvalProblem::Construct, name, "it does not have the operands it needs");
            }
            const auto left = literalOf(args[0]);
            if (!left.has_value()) {
                fail(EvalProblem::Construct, name, "its operand is not a number");
            }
            // The operator over exact values is the component's one dispatch: the folder of
            // literal expressions and this walk compute with the same operations.
            std::vector<literal::Value> operands{*left};
            if (name != "__neg__") {
                const auto right = literalOf(args[1]);
                if (!right.has_value()) {
                    fail(EvalProblem::Construct, name, "its operand is not a number");
                }
                operands.push_back(*right);
            }
            const std::optional<literal::Value> value = applyExactOperator(name, operands);
            if (!value.has_value()) {
                fail(
                    EvalProblem::Construct,
                    name,
                    "the operation has no value at build time (a division by zero, a result "
                    "that runs away)");
            }
            Type *type = args[0]->type();
            if (type == nullptr) {
                fail(EvalProblem::Construct, name, "its operand has no type");
            }
            const auto data = value->toData(type);
            if (!data.has_value()) {
                fail(
                    EvalProblem::Construct,
                    name,
                    "the result does not fit '" + type->toString() + "'");
            }
            return *data;
        }
        fail(
            EvalProblem::Construct,
            name,
            "it calls an operator this build-time evaluation does not read");
    }

    data_ptr_t evalCall(const GCT::node_ptr_t &node) {
        const GCT::node_ptr_t &callee = node->at(0);
        const std::string name =
            callee->type() == GCT::NodeKind::DREF ? plainName(callee->name()) : std::string{};
        std::vector<data_ptr_t> args;
        for (size_t i = 1; i < node->size(); ++i) {
            args.push_back(eval(node->at(i)));
        }
        if (!name.empty() && (name == "__eq__" || name == "__ne__" || name == "__neq__" ||
                              name == "__not__" || name == "__and__" || name == "__or__" ||
                              isOrderingOperator(name) || isArithmeticOperator(name))) {
            return evalBuiltinCall(name, args);
        }
        if (callResolver_ != nullptr) {
            return callResolver_(
                node,
                callee,
                args,
                [this](const GCT::node_ptr_t &expression) { return eval(expression); },
                effectiveBindings(),
                depth_);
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
    EvalDataResolver dataResolver_;
    EvalCallResolver callResolver_;
    /// How a `static loop`'s written sequence is read (`Builder::staticLoopIntSequenceOf`); null
    /// when the caller has no builder to ask, and then a sequence is not a sequence the compiler
    /// knows.
    EvalSequenceResolver sequenceResolver_;
    size_t depth_ = 0;
    /// How many EXECs enclose the expression being evaluated: 1 is the body itself, more is a
    /// block nested in it, whose `return` gives the block's value.
    size_t execDepth_ = 0;
    /// The comprehensions this evaluation built, by node: an element read from one is a value.
    std::unordered_map<const GCT::Node *, EvalComposite> composites_;
};

} // namespace camel::compile::const_eval
