// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_resolver.h"

#include "candidate_source.h"
#include "condition_oracle.h"
#include "const_eval.h"
#include "const_oracle.h"
#include "name_table.h"
#include "type_oracle.h"

#include "camel/compile/gct/argument_entering.h"
#include "camel/compile/gct/literal_entering.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typevar.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace camel::compile::typecheck {

namespace {

using camel::compile::name::Declaration;
using camel::compile::name::ModuleNames;
using camel::core::type::bindTypeVars;
using camel::core::type::containsTypeVar;
using camel::core::type::findTypeBinding;
using camel::core::type::FunctionType;
using camel::core::type::StaticFuncTypeResolver;
using camel::core::type::substituteFunctionType;
using camel::core::type::substituteTypeVars;
using camel::core::type::Type;
using camel::core::type::type_bindings_t;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;
using camel::core::type::unifyTypeVars;

bool isConcrete(Type *type) {
    return type != nullptr && !containsTypeVar(type) &&
           !camel::core::type::containsTypeCall(type) && !gct::hasTypeOfPlaceholder(type);
}

FunctionType *asFunction(const Type *type) {
    return type == nullptr ? nullptr : camel::core::type::asFunctionType(const_cast<Type *>(type));
}

FunctionType *signatureOf(const Candidate &candidate) {
    return candidate.signature == nullptr
               ? nullptr
               : camel::core::type::asFunctionType(
                     const_cast<Type *>(static_cast<const Type *>(candidate.signature)));
}

bool genericNode(const gct::Node *node, const gct::Tree *tree, FunctionType *signature) {
    if (node == nullptr) {
        return false;
    }
    if (tree != nullptr && tree->headTypeParamsOf(node) != nullptr) {
        return true;
    }
    return signature != nullptr && (signature->hasRest() || signature->hasConstas() ||
                                    signature->hasWithRest() || containsTypeVar(signature));
}

std::vector<std::string> typeParametersOf(const Candidate &candidate, FunctionType *signature) {
    std::vector<std::string> names = candidate.headParams;
    if (signature != nullptr) {
        std::vector<std::string> fromSignature;
        gct::collectTypeVarsWithoutPlaceholders(signature, fromSignature);
        for (const std::string &name : fromSignature) {
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
    }
    return names;
}

bool sameCandidate(const Candidate &a, const Candidate &b) {
    if (a.declaration != nullptr || b.declaration != nullptr) {
        return a.declaration == b.declaration;
    }
    if (a.nativeRule != nullptr || b.nativeRule != nullptr) {
        return a.nativeRule == b.nativeRule && a.ruleUri == b.ruleUri;
    }
    return a.node != nullptr && a.node == b.node;
}

Candidate candidateFromNode(const gct::Node *node, const ResolveEnv &env, int layer) {
    Candidate candidate;
    if (node == nullptr || node->type() != gct::NodeKind::FUNC || node->name().empty()) {
        return candidate;
    }
    FunctionType *signature =
        node->size() > 0 && node->at(0) != nullptr ? asFunction(node->at(0)->dataType()) : nullptr;
    const gct::Tree *tree = gct::Tree::of(node);
    const bool generic    = genericNode(node, tree, signature);
    candidate.form       = generic ? Candidate::Form::CamelGeneric : Candidate::Form::CamelFunction;
    candidate.node       = node;
    candidate.module     = env.user;
    candidate.moduleName = env.user != nullptr ? env.user->name() : std::string();
    candidate.signature  = signature;
    candidate.layer      = layer;
    candidate.genericTemplate = generic;
    candidate.native          = node->nativeDeclaration();
    candidate.decorated       = node->size() > 2;
    if (tree != nullptr) {
        if (const auto *head = tree->headTypeParamsOf(node); head != nullptr) {
            candidate.headParams = *head;
        }
        candidate.when     = tree->whenOf(node);
        candidate.defaults = tree->parameterDefaultsOf(node);
    }
    if (signature != nullptr) {
        candidate.restParams    = signature->hasRest();
        candidate.constasParams = signature->hasConstas();
        candidate.withRest      = signature->hasWithRest();
    }
    return candidate;
}

Candidate
candidateFromDeclaration(const Declaration &declaration, const ResolveEnv &env, int layer) {
    Candidate candidate;
    if (declaration.operatorGroup || declaration.pass) {
        return candidate;
    }
    if (declaration.kind != camel::compile::NameKind::Function &&
        declaration.kind != camel::compile::NameKind::Generic &&
        declaration.kind != camel::compile::NameKind::Decorated) {
        return candidate;
    }
    FunctionType *signature = declaration.signature == nullptr
                                  ? nullptr
                                  : asFunction(static_cast<const Type *>(declaration.signature));
    if (signature == nullptr && declaration.node != nullptr &&
        declaration.node->type() == gct::NodeKind::FUNC && declaration.node->size() > 0 &&
        declaration.node->at(0) != nullptr) {
        signature = asFunction(declaration.node->at(0)->dataType());
    }
    if (signature == nullptr) {
        return candidate;
    }
    const gct::Tree *tree = declaration.node != nullptr ? gct::Tree::of(declaration.node) : nullptr;
    const bool generic    = declaration.kind == camel::compile::NameKind::Generic ||
                            genericNode(declaration.node, tree, signature);
    candidate.form = generic ? Candidate::Form::CamelGeneric : Candidate::Form::CamelFunction;
    candidate.declaration = &declaration;
    candidate.node        = declaration.node;
    candidate.module      = declaration.module;
    candidate.moduleName =
        declaration.module != nullptr ? declaration.module->name() : std::string();
    candidate.signature       = signature;
    candidate.layer           = layer;
    candidate.genericTemplate = generic;
    candidate.native   = declaration.node != nullptr && declaration.node->nativeDeclaration();
    candidate.when     = declaration.when;
    candidate.defaults = declaration.defaults;
    if (candidate.when == nullptr && tree != nullptr) {
        candidate.when = tree->whenOf(declaration.node);
    }
    if (candidate.defaults == nullptr && tree != nullptr) {
        candidate.defaults = tree->parameterDefaultsOf(declaration.node);
    }
    if (tree != nullptr && declaration.node != nullptr) {
        if (const auto *head = tree->headTypeParamsOf(declaration.node); head != nullptr) {
            candidate.headParams = *head;
        }
    }
    if (env.names != nullptr && declaration.module != nullptr && !declaration.name.empty()) {
        if (const ModuleNames *names = env.names->find(declaration.module);
            names != nullptr && names->decoratedNames.contains(declaration.name)) {
            candidate.decorated = true;
        }
    }
    if (declaration.kind == camel::compile::NameKind::Decorated) {
        candidate.decorated = true;
    }
    candidate.restParams    = signature->hasRest();
    candidate.constasParams = signature->hasConstas();
    candidate.withRest      = signature->hasWithRest();
    return candidate;
}

std::vector<Candidate> collectCandidates(const UseSite &site, const ResolveEnv &env) {
    std::vector<Candidate> out;
    const auto add = [&](Candidate candidate) {
        if (site.kind != UseSiteKind::Operator && !site.operatorSite &&
            (candidate.form == Candidate::Form::OperatorRule ||
             candidate.form == Candidate::Form::OperatorGroup)) {
            // Operator candidates are the Operator use site's business; the ordinary paths never
            // take one.
            return;
        }
        if (candidate.node == nullptr && candidate.declaration == nullptr &&
            candidate.nativeRule == nullptr) {
            return;
        }
        if (candidate.declaration != nullptr || candidate.nativeRule != nullptr ||
            candidate.node != nullptr) {
            for (const Candidate &seen : out) {
                if (sameCandidate(seen, candidate)) {
                    return;
                }
            }
        }
        out.push_back(std::move(candidate));
    };

    if (site.kind == UseSiteKind::Operator || site.operatorSite) {
        // Operators gather every layer of their group, not the first row that holds the name.
        // Local operator declarations (when the checker found any) and the declaration/entity
        // source's own, imported and prelude candidates form one set.
        for (const gct::Node *node : site.localCandidates) {
            add(candidateFromNode(node, env, 0));
        }
        if (env.candidates != nullptr && env.user != nullptr) {
            for (Candidate &candidate : env.candidates->operatorCandidates(*env.user, site.name)) {
                add(std::move(candidate));
            }
        }
        return out;
    }

    if (!site.localCandidates.empty()) {
        for (const gct::Node *node : site.localCandidates) {
            add(candidateFromNode(node, env, 0));
        }
    } else {
        for (const Declaration *declaration : site.row.declarations) {
            if (declaration != nullptr) {
                add(candidateFromDeclaration(*declaration, env, 0));
            }
        }
    }

    // A local scope or a top-level expression block's shadow answers for the name on its own;
    // a native entity of the module or a later import layer is not a candidate then.
    if (site.localCandidates.empty() && env.candidates != nullptr && env.user != nullptr &&
        !site.name.empty()) {
        const bool askImported = site.row.imported;
        const bool askBuiltin  = site.row.builtin;
        const bool askOwn      = site.row.own;
        if (askImported || askBuiltin || askOwn) {
            for (Candidate &candidate :
                 env.candidates->nameCandidates(*env.user, site.name, askImported, askBuiltin)) {
                add(std::move(candidate));
            }
        }
    }
    return out;
}

struct Fit {
    enum class State : std::uint8_t { No, Yes, Undecided };
    State state = State::No;
    type_bindings_t bindings;
    std::vector<std::string> typeNames;
    bool generic          = false;
    bool conditionFailed  = false;
    bool conditionUnknown = false;
    std::string conditionText;
    /// A native operator rule whose result the rule computed from the argument types (no fixed
    /// signature): the resolved signature and its exit type, when the rule stated them.
    FunctionType *nativeSignature = nullptr;
    Type *nativeResult            = nullptr;
};

enum class ConditionAnswer : std::uint8_t { Holds, Fails, Unknown };

/// Put the written `with` arguments in parameter order. A named argument chooses the parameter
/// that carries its name; an unnamed one takes its written place. False when a name is unknown,
/// the same parameter is given twice, or an argument has no parameter to stand in for.
bool mapWithArguments(
    const FunctionType *signature, const UseSite &site, std::vector<const ArgView *> &ordered,
    bool &missing) {
    if (signature == nullptr) {
        return false;
    }
    const size_t withCount = signature->withTypesCount();
    ordered.assign(withCount, nullptr);
    missing = false;
    for (size_t i = 0; i < site.withArgs.size(); ++i) {
        const ArgView &arg = site.withArgs[i];
        size_t slot        = i;
        if (arg.name.has_value()) {
            if (!signature->hasArgNames()) {
                return false;
            }
            bool found = false;
            for (size_t parameter = 0; parameter < withCount; ++parameter) {
                if (std::string(signature->argNameAt(parameter)) == *arg.name) {
                    slot  = parameter;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return false;
            }
        }
        if (slot >= withCount || ordered[slot] != nullptr) {
            return false;
        }
        ordered[slot] = &arg;
    }
    for (const ArgView *arg : ordered) {
        if (arg == nullptr) {
            missing = true;
        }
    }
    return true;
}

/// The type bindings and literal `constas` values a condition may read for one candidate.
ConstantBindings
knownFor(const Candidate &candidate, const Fit &fit, const UseSite &site, const ResolveEnv &env) {
    ConstantBindings known;
    known.types             = fit.bindings;
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr || !signature->hasArgNames()) {
        return known;
    }
    const size_t withCount = signature->withTypesCount();
    std::vector<const ArgView *> orderedWith;
    bool withMissing = false;
    if (!mapWithArguments(signature, site, orderedWith, withMissing) || withMissing) {
        return known;
    }
    const auto addValue = [&](const ArgView &arg, Type *parameter, size_t argumentNameIndex) {
        ConstValue value = arg.value;
        if (!value.known && env.constants != nullptr) {
            if (const auto read = env.constants->valueOf(arg.node, parameter); read.has_value()) {
                value = *read;
            }
        }
        if (value.known) {
            const std::string_view name = signature->argNameAt(argumentNameIndex);
            if (!name.empty()) {
                known.values.emplace_back(std::string(name), value);
            }
        }
    };
    // A `with` parameter is the call's compile-time input: a literal written for it is known to a
    // `when` condition whether or not the declaration marks it `constas`. An ordinary parameter is
    // known only where the declaration takes it as `constas`.
    for (size_t i = 0; i < withCount; ++i) {
        addValue(*orderedWith[i], signature->withTypeAt(i), i);
    }
    for (size_t i = 0; i < site.normArgs.size() && i < signature->normTypesCount(); ++i) {
        if (signature->normIsConstasAt(i)) {
            addValue(site.normArgs[i], signature->normTypeAt(i), withCount + i);
        }
    }
    return known;
}

ConditionAnswer checkWhen(
    const Candidate &candidate, const ResolveEnv &env, const ConstantBindings &known, Fit &fit) {
    if (candidate.when == nullptr || candidate.when->condition == nullptr) {
        return ConditionAnswer::Holds;
    }
    const OracleAnswer answer =
        env.conditions != nullptr
            ? env.conditions->condition(candidate.when->condition, &candidate, &known)
            : OracleAnswer::Unknown;
    if (answer == OracleAnswer::Holds) {
        return ConditionAnswer::Holds;
    }
    if (answer == OracleAnswer::Fails) {
        fit.conditionFailed = true;
        fit.conditionText   = candidate.when->text;
        return ConditionAnswer::Fails;
    }
    fit.conditionUnknown = true;
    return ConditionAnswer::Unknown;
}

bool explicitTypeArguments(
    const UseSite &site, const Candidate &candidate, const ResolveEnv &env, Fit &fit,
    bool requireExplicit) {
    const bool given = !site.explicitTypes.types.empty() || !site.explicitTypes.withTypes.empty() ||
                       site.explicitTypes.named;
    if (!given) {
        if (requireExplicit) {
            // A type application with no type argument still needs a generic declaration to
            // apply to; it is not an ordinary value.
            if (!fit.generic) {
                return false;
            }
        }
        return true;
    }
    if (site.explicitTypes.named || !site.explicitTypes.withTypes.empty()) {
        fit.state = Fit::State::Undecided;
        return false;
    }
    if (!fit.generic) {
        return false;
    }
    fit.typeNames = typeParametersOf(candidate, signatureOf(candidate));
    if (site.explicitTypes.types.size() != fit.typeNames.size()) {
        return false;
    }
    for (size_t i = 0; i < site.explicitTypes.types.size(); ++i) {
        Type *written = site.explicitTypes.types[i];
        Type *resolved =
            env.types != nullptr ? env.types->resolveType(written, site.callee) : written;
        if (!isConcrete(resolved)) {
            fit.state = Fit::State::Undecided;
            return false;
        }
        fit.bindings.emplace_back(fit.typeNames[i], resolved);
    }
    return true;
}

bool parameterTypesConcrete(FunctionType *signature) {
    if (containsTypeVar(signature)) {
        for (size_t i = 0; i < signature->normTypesCount(); ++i) {
            if (containsTypeVar(signature->normTypeAt(i))) {
                return false;
            }
        }
        for (size_t i = 0; i < signature->withTypesCount(); ++i) {
            if (containsTypeVar(signature->withTypeAt(i))) {
                return false;
            }
        }
    }
    return true;
}

bool valueFitsParameter(Type *parameter, Type *actual) {
    if (parameter == nullptr || actual == nullptr) {
        return false;
    }
    if (containsTypeVar(parameter)) {
        return true;
    }
    return parameter->assignableFrom(actual) ||
           (camel::core::type::isNumericScalar(parameter->code()) &&
            camel::core::type::isNumericScalar(actual->code()));
}

Fit fitCall(const UseSite &site, const Candidate &candidate, const ResolveEnv &env) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    if (candidate.decorated || candidate.form == Candidate::Form::OperatorGroup ||
        (candidate.form == Candidate::Form::OperatorRule && site.kind != UseSiteKind::Operator &&
         !site.operatorSite)) {
        return fit;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return fit;
    }
    if (signature->hasWithRest() || signature->hasRest()) {
        // A `with` pack and a rest pack are the binding stage's work.
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (!explicitTypeArguments(site, candidate, env, fit, false)) {
        return fit;
    }
    for (const ArgView &arg : site.normArgs) {
        if (arg.name.has_value() || arg.left || arg.missing) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    if (fit.generic) {
        fit.typeNames = typeParametersOf(candidate, signature);
    }
    const size_t withCount = signature->withTypesCount();
    const size_t normCount = signature->normTypesCount();
    std::vector<const ArgView *> orderedWith;
    bool withMissing = false;
    if (!mapWithArguments(signature, site, orderedWith, withMissing)) {
        return fit;
    }
    for (const ArgView *arg : orderedWith) {
        if (arg != nullptr && (arg->left || arg->missing)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    if (withMissing) {
        // A `with` parameter left out takes a default, which the binding stage completes; a
        // required one the call does not give makes the candidate not fit.
        bool allDefaulted =
            candidate.defaults != nullptr && candidate.defaults->with.size() >= withCount;
        for (size_t i = 0; i < withCount && allDefaulted; ++i) {
            if (orderedWith[i] == nullptr && (i >= candidate.defaults->with.size() ||
                                              candidate.defaults->with[i].expr == nullptr)) {
                allDefaulted = false;
            }
        }
        if (allDefaulted) {
            fit.state = Fit::State::Undecided;
        }
        return fit;
    }
    if (site.normArgs.size() != normCount) {
        if (site.normArgs.size() < normCount && candidate.defaults != nullptr &&
            !candidate.defaults->norm.empty()) {
            fit.state = Fit::State::Undecided;
        }
        return fit;
    }
    // Bind the template's type variables from the argument types before checking the signature.
    if (fit.generic && site.explicitTypes.types.empty()) {
        for (size_t i = 0; i < withCount; ++i) {
            const ArgView &arg = *orderedWith[i];
            if (!isConcrete(arg.type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            Type *pattern = signature->withTypeAt(i);
            if (signature->withIsConstasAt(i) || !containsTypeVar(pattern)) {
                continue;
            }
            if (!bindTypeVars(pattern, arg.type, fit.bindings)) {
                return fit;
            }
        }
        for (size_t i = 0; i < normCount; ++i) {
            const ArgView &arg = site.normArgs[i];
            if (!isConcrete(arg.type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            Type *pattern = signature->normTypeAt(i);
            if (signature->normIsConstasAt(i) || !containsTypeVar(pattern)) {
                continue;
            }
            if (!bindTypeVars(pattern, arg.type, fit.bindings)) {
                return fit;
            }
        }
    }
    for (const ArgView *arg : orderedWith) {
        if (!isConcrete(arg->type)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    for (const ArgView &arg : site.normArgs) {
        if (!isConcrete(arg.type)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    FunctionType *resolved = signature;
    if (fit.generic) {
        resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved == nullptr) {
            return fit;
        }
    }
    if (!parameterTypesConcrete(resolved)) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (resolved->hasConstas()) {
        for (size_t i = 0; i < withCount; ++i) {
            const ArgView &arg = *orderedWith[i];
            Type *parameter    = resolved->withTypeAt(i);
            if (resolved->withIsConstasAt(i)) {
                if (!arg.literalData || arg.node == nullptr ||
                    arg.node->type() != gct::NodeKind::DATA) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (!valueFitsParameter(parameter, arg.type)) {
                return fit;
            }
        }
        for (size_t i = 0; i < normCount; ++i) {
            const ArgView &arg = site.normArgs[i];
            Type *parameter    = resolved->normTypeAt(i);
            if (resolved->normIsConstasAt(i)) {
                if (!arg.literalData || arg.node == nullptr ||
                    arg.node->type() != gct::NodeKind::DATA) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (!valueFitsParameter(parameter, arg.type)) {
                return fit;
            }
        }
    } else {
        type_vec_t withActual;
        withActual.reserve(withCount);
        for (const ArgView *arg : orderedWith) {
            withActual.push_back(arg->type);
        }
        type_vec_t actual;
        actual.reserve(normCount);
        for (const ArgView &arg : site.normArgs) {
            actual.push_back(arg.type);
        }
        if (!StaticFuncTypeResolver(resolved).resolve(withActual, actual).has_value()) {
            return fit;
        }
    }
    const ConditionAnswer answer =
        checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == ConditionAnswer::Fails) {
        return fit;
    }
    if (answer == ConditionAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

bool exactFunctionType(const FunctionType *signature, const FunctionType *expected) {
    if (signature == nullptr || expected == nullptr || !expected->hasExitType() ||
        !signature->hasExitType()) {
        return false;
    }
    if (signature->withTypesCount() != expected->withTypesCount() ||
        signature->normTypesCount() != expected->normTypesCount() || signature->hasRest() ||
        signature->hasConstas() || signature->hasWithRest() || expected->hasRest() ||
        expected->hasConstas() || expected->hasWithRest()) {
        return false;
    }
    for (size_t i = 0; i < signature->withTypesCount(); ++i) {
        if (signature->withIsVarAt(i) != expected->withIsVarAt(i) ||
            !signature->withTypeAt(i)->equals(expected->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        if (signature->normIsVarAt(i) != expected->normIsVarAt(i) ||
            !signature->normTypeAt(i)->equals(expected->normTypeAt(i))) {
            return false;
        }
    }
    return signature->exitType()->equals(expected->exitType());
}

/// Stage-0 applicability of an operator candidate. A program operator is an ordinary function
/// or generic template and follows the call path. A native rule with a fixed signature follows
/// that path as well; a rule whose result the type layer computes is asked directly with the
/// concrete argument types, and only when it answers does it apply.
Fit fitOperator(const UseSite &site, const Candidate &candidate, const ResolveEnv &env) {
    if (candidate.form != Candidate::Form::OperatorRule) {
        return fitCall(site, candidate, env);
    }
    if (candidate.nativeRule == nullptr || candidate.operGroup == nullptr) {
        return Fit{};
    }
    if (signatureOf(candidate) != nullptr) {
        return fitCall(site, candidate, env);
    }
    Fit fit;
    if (candidate.decorated || site.explicitTypes.named || !site.explicitTypes.withTypes.empty()) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    for (const ArgView &arg : site.normArgs) {
        if (arg.name.has_value() || arg.left || arg.missing || !isConcrete(arg.type)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    for (const ArgView &arg : site.withArgs) {
        if (arg.name.has_value() || arg.left || arg.missing || !isConcrete(arg.type)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    type_vec_t withActual;
    for (const ArgView &arg : site.withArgs) {
        withActual.push_back(arg.type);
    }
    type_vec_t normActual;
    for (const ArgView &arg : site.normArgs) {
        normActual.push_back(arg.type);
    }
    type_vec_t explicitTypes;
    for (Type *written : site.explicitTypes.types) {
        Type *resolved =
            env.types != nullptr ? env.types->resolveType(written, site.callee) : written;
        if (!isConcrete(resolved)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        explicitTypes.push_back(resolved);
    }
    const auto *resolver =
        static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
    const auto resolved = resolver->resolveForCall(
        explicitTypes,
        site.expected,
        withActual,
        normActual,
        camel::core::type::static_args_t{});
    if (!resolved.has_value() || *resolved == nullptr) {
        return fit;
    }
    fit.state           = Fit::State::Yes;
    fit.nativeSignature = *resolved;
    fit.nativeResult    = (*resolved)->hasExitType() ? (*resolved)->exitType() : nullptr;
    return fit;
}

Fit fitValue(const UseSite &site, const Candidate &candidate, const ResolveEnv &env) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    if (candidate.decorated || candidate.form == Candidate::Form::OperatorRule ||
        candidate.form == Candidate::Form::OperatorGroup) {
        return fit;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr || !isConcrete(site.expected)) {
        return fit;
    }
    FunctionType *expected = asFunction(site.expected);
    if (expected == nullptr || !expected->hasExitType()) {
        return fit;
    }
    if (!fit.generic && candidate.when != nullptr) {
        return fit;
    }
    if (fit.generic) {
        fit.typeNames = typeParametersOf(candidate, signature);
        if (!bindTypeVars(signature, expected, fit.bindings)) {
            return fit;
        }
        FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved == nullptr || containsTypeVar(resolved)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        if (!exactFunctionType(resolved, expected)) {
            return fit;
        }
    } else if (!exactFunctionType(signature, expected)) {
        return fit;
    }
    const ConditionAnswer answer =
        checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == ConditionAnswer::Fails) {
        return fit;
    }
    if (answer == ConditionAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

Fit fitTypeApplication(const UseSite &site, const Candidate &candidate, const ResolveEnv &env) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    if (candidate.decorated || candidate.form == Candidate::Form::OperatorRule ||
        candidate.form == Candidate::Form::OperatorGroup) {
        return fit;
    }
    if (!fit.generic) {
        return fit;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return fit;
    }
    if (signature->hasConstas()) {
        // A `constas` function is applied at a call, where its value arguments are written.
        return fit;
    }
    if (signature->hasRest() || signature->hasWithRest() || signature->withTypesCount() > 0) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (!explicitTypeArguments(site, candidate, env, fit, true)) {
        return fit;
    }
    if (!site.explicitTypes.types.empty() || !site.explicitTypes.withTypes.empty()) {
        // `explicitTypeArguments` bound every written type; a generic name without written types
        // still needs all of its type parameters to be given by this application.
        if (fit.typeNames.empty() && fit.bindings.empty()) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
    if (resolved == nullptr || containsTypeVar(resolved)) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    const ConditionAnswer answer =
        checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == ConditionAnswer::Fails) {
        return fit;
    }
    if (answer == ConditionAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

bool predicateArgumentFits(Type *declared, Type *actual, type_bindings_t &bindings) {
    if (declared == nullptr || actual == nullptr || !isConcrete(actual)) {
        return false;
    }
    Type *pattern = substituteTypeVars(declared, bindings);
    if (pattern == nullptr || !unifyTypeVars(pattern, actual, bindings)) {
        return false;
    }
    Type *solved = substituteTypeVars(declared, bindings);
    return solved != nullptr && (containsTypeVar(solved) || solved->assignableFrom(actual));
}

Fit fitPredicate(const UseSite &site, const Candidate &candidate, const ResolveEnv &env) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    if (candidate.decorated || !fit.generic || candidate.form == Candidate::Form::OperatorRule ||
        candidate.form == Candidate::Form::OperatorGroup) {
        return fit;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr || signature->withTypesCount() != 0 || signature->hasWithRest() ||
        signature->hasRest()) {
        return fit;
    }
    if (site.explicitTypes.named || !site.explicitTypes.withTypes.empty()) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.typeNames = typeParametersOf(candidate, signature);
    if (site.explicitTypes.types.size() != fit.typeNames.size()) {
        return fit;
    }
    for (size_t i = 0; i < site.explicitTypes.types.size(); ++i) {
        Type *resolved = env.types != nullptr
                             ? env.types->resolveType(site.explicitTypes.types[i], site.callee)
                             : site.explicitTypes.types[i];
        if (!isConcrete(resolved)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        fit.bindings.emplace_back(fit.typeNames[i], resolved);
    }
    if (site.normArgs.size() != signature->normTypesCount()) {
        return fit;
    }
    for (size_t i = 0; i < site.normArgs.size(); ++i) {
        const ArgView &arg = site.normArgs[i];
        if (arg.name.has_value() || arg.left || arg.missing) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        if (!arg.literalData || !isConcrete(arg.type)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        Type *declared = signature->normTypeAt(i);
        if (signature->normIsConstasAt(i)) {
            // A `constas` predicate argument is a literal value, already read as one.
        }
        if (!predicateArgumentFits(declared, arg.type, fit.bindings)) {
            return fit;
        }
    }
    if (containsTypeVar(substituteFunctionType(signature, fit.bindings))) {
        FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved == nullptr || !parameterTypesConcrete(resolved)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    const ConditionAnswer answer =
        checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == ConditionAnswer::Fails) {
        return fit;
    }
    if (answer == ConditionAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

bool resultTypeKnown(
    const UseSite &site, const Candidate &candidate, const Fit &fit, const ResolveEnv &env) {
    if (isConcrete(fit.nativeResult)) {
        return true;
    }
    if (fit.nativeSignature != nullptr && fit.nativeSignature->hasExitType() &&
        isConcrete(fit.nativeSignature->exitType())) {
        return true;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return false;
    }
    FunctionType *resolved =
        fit.generic ? substituteFunctionType(signature, fit.bindings) : signature;
    if (site.kind == UseSiteKind::ExplicitTypeApplication) {
        return resolved != nullptr && isConcrete(resolved);
    }
    if (resolved != nullptr && resolved->hasExitType() && isConcrete(resolved->exitType())) {
        return true;
    }
    if (env.exitTypeOf != nullptr && isConcrete(env.exitTypeOf(env.exitContext, candidate))) {
        return true;
    }
    return false;
}

Type *selectedResultType(
    const UseSite &site, const Candidate &candidate, const Fit &fit, const ResolveEnv &env) {
    if (site.kind == UseSiteKind::Value) {
        return site.expected != nullptr && isConcrete(site.expected) ? site.expected : nullptr;
    }
    if (isConcrete(fit.nativeResult)) {
        return fit.nativeResult;
    }
    if (fit.nativeSignature != nullptr && fit.nativeSignature->hasExitType() &&
        isConcrete(fit.nativeSignature->exitType())) {
        return fit.nativeSignature->exitType();
    }
    FunctionType *signature = signatureOf(candidate);
    if (site.kind == UseSiteKind::ExplicitTypeApplication) {
        FunctionType *resolved =
            fit.generic ? substituteFunctionType(signature, fit.bindings) : signature;
        return resolved != nullptr && isConcrete(resolved) ? resolved : nullptr;
    }
    if (fit.generic) {
        FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved != nullptr && resolved->hasExitType() && isConcrete(resolved->exitType())) {
            return resolved->exitType();
        }
        return nullptr;
    }
    if (env.exitTypeOf != nullptr) {
        Type *exit = env.exitTypeOf(env.exitContext, candidate);
        if (isConcrete(exit)) {
            return exit;
        }
    }
    if (signature != nullptr && signature->hasExitType() && isConcrete(signature->exitType())) {
        return signature->exitType();
    }
    return nullptr;
}

gct::EnteringEvidence enteringEvidenceFor(const ArgView &arg, const ResolveEnv &env) {
    gct::EnteringEvidence evidence;
    if (arg.value.known && arg.value.data != nullptr && env.tree != nullptr) {
        const gct::Node *dataNode = arg.value.data;
        const gct::Tree *tree     = env.tree;
        evidence.literalValue     = [dataNode, tree]() -> std::optional<literal::Value> {
            const literal::Value *value = tree->literalValueOf(dataNode);
            if (value == nullptr) {
                return std::nullopt;
            }
            return *value;
        };
    }
    // Only a constant composite that was fully written is a literal the builder enters through
    // the position (Builder::compositeLiteralEntersIn); a computed composite keeps its own type.
    if (arg.node != nullptr && arg.node->type() == gct::NodeKind::DATA) {
        const gct::data_ptr_t data = arg.node->data();
        if (data != nullptr && data->type() != nullptr &&
            camel::core::type::isComposite(data->type()->code())) {
            const auto composed = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
            if (composed != nullptr && composed->resolved()) {
                const gct::node_ptr_t origin = arg.node;
                evidence.compositeEnters     = [data, origin](Type *wanted, Type *) {
                    return gct::compositeEntersIn(data, wanted, origin);
                };
                evidence.streamElementEnters = [data, origin](Type *element) {
                    return gct::compositeEntersIn(
                        data,
                        camel::core::type::ArrayType::create(element),
                        origin);
                };
            }
        }
    }
    return evidence;
}

// Enter one call candidate's arguments into its declared parameters without writing the entered
// types back to the typed tree: the builder converts the argument where it links it, and the
// recorded argument type stays the one the argument was written with.
void enterCallCandidate(
    const UseSite &site, const Candidate &candidate, const ResolveEnv &env, int stage,
    UseSite &enteredSite) {
    enteredSite             = site;
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return;
    }
    const bool streamsEnter = stage == 2;
    const size_t withCount  = std::min(site.withArgs.size(), signature->withTypesCount());
    for (size_t i = 0; i < withCount; ++i) {
        ArgView &arg     = enteredSite.withArgs[i];
        Type *param      = signature->withTypeAt(i);
        const bool isVar = signature->withIsVarAt(i);
        arg.type         = gct::enteringArgumentType(
            param,
            arg.type,
            isVar,
            true,
            streamsEnter,
            enteringEvidenceFor(arg, env));
        arg.type = gct::declaredArgumentType(param, arg.type, arg.node);
    }
    const size_t normCount = std::min(site.normArgs.size(), signature->normTypesCount());
    for (size_t i = 0; i < normCount; ++i) {
        ArgView &arg     = enteredSite.normArgs[i];
        Type *param      = signature->normTypeAt(i);
        const bool isVar = signature->normIsVarAt(i);
        arg.type         = gct::enteringArgumentType(
            param,
            arg.type,
            isVar,
            false,
            streamsEnter,
            enteringEvidenceFor(arg, env));
        arg.type = gct::declaredArgumentType(param, arg.type, arg.node);
    }
}

struct OperandAdaptation {
    bool applicable = false;
    bool rejected   = false;
    type_vec_t types;
};

// The pure type part of Builder::adaptLiteralOperands: the reader of the literal value and the
// representability check are the shared gct helper, and a value the builder would refuse is
// reported as rejected so the checking stage never selects a candidate the builder cannot build.
OperandAdaptation adaptOperatorOperands(
    const std::vector<ArgView> &args, const ResolveEnv &env, bool anyOperatorCall) {
    OperandAdaptation result;
    result.types.reserve(args.size());
    for (const ArgView &arg : args) {
        result.types.push_back(arg.type);
    }
    if (args.size() < 2) {
        return result;
    }
    std::vector<gct::LiteralOperand> operands;
    operands.reserve(args.size());
    for (const ArgView &arg : args) {
        gct::LiteralOperand operand;
        operand.type = arg.type;
        if (arg.value.known && arg.value.data != nullptr && env.tree != nullptr) {
            if (const literal::Value *value = env.tree->literalValueOf(arg.value.data);
                value != nullptr) {
                operand.value = *value;
            }
        }
        operands.push_back(std::move(operand));
    }
    result.applicable = true;
    gct::LiteralOperandAdaptation adapted =
        gct::adaptLiteralOperandTypes(operands, anyOperatorCall);
    if (adapted.rejected.has_value()) {
        result.rejected = true;
        return result;
    }
    result.types = std::move(adapted.types);
    return result;
}

bool sameOperandTypes(const type_vec_t &a, const type_vec_t &b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
}

// The pure type part of Builder::enteredFormTypes: a parameter that writes `T?` / `T!` states the
// form its payload enters, from the signatures of the operator group's rules. A position that
// wrote a constant keeps the type it wrote, as it does in the builder.
bool enterOperatorForms(
    const Resolution &resolution, const std::vector<ArgView> &args, type_vec_t &entered) {
    entered.clear();
    entered.reserve(args.size());
    for (const ArgView &arg : args) {
        entered.push_back(arg.type);
    }
    bool changed = false;
    for (size_t i = 0; i < entered.size(); ++i) {
        if (entered[i] == nullptr || asTagged(entered[i]) != nullptr) {
            continue;
        }
        if (i < args.size() && (args[i].value.known || args[i].literalData)) {
            continue;
        }
        for (const Candidate &candidate : resolution.candidates) {
            FunctionType *signature = signatureOf(candidate);
            if (signature == nullptr || i >= signature->normTypesCount()) {
                continue;
            }
            Type *param = signature->normTypeAt(i);
            if (param == nullptr || asTagged(param) == nullptr ||
                !entersImplicitly(param, entered[i])) {
                continue;
            }
            entered[i] = param;
            changed    = true;
            break;
        }
    }
    return changed;
}

Resolution undecidedResolution(std::vector<Candidate> candidates, std::uint8_t stage) {
    Resolution resolution;
    resolution.status     = Resolution::Status::Undecided;
    resolution.candidates = std::move(candidates);
    resolution.stage      = stage;
    return resolution;
}

} // namespace

Resolution resolveStage(const UseSite &site, const ResolveEnv &env, int stage) {
    Resolution resolution;
    resolution.stage = static_cast<std::uint8_t>(stage);
    // `x != y` is `x == y` followed by `!` on the result; selection names the equality operator
    // and records that the call negates its result. The condition oracle reads that flag and
    // never decides a negated operator from the written group name.
    UseSite effectiveSite = site;
    bool negated          = false;
    if (site.kind == UseSiteKind::Operator && camel::core::isInequalityOperatorGroup(site.name)) {
        effectiveSite.name = std::string(camel::core::equalityOperatorGroup());
        negated            = true;
    }
    resolution.candidates = collectCandidates(effectiveSite, env);

    std::vector<Fit> fits;
    fits.reserve(resolution.candidates.size());
    for (const Candidate &candidate : resolution.candidates) {
        UseSite candidateSite = effectiveSite;
        if (stage != 0 && effectiveSite.kind == UseSiteKind::Call) {
            enterCallCandidate(effectiveSite, candidate, env, stage, candidateSite);
        }
        Fit fit;
        if (effectiveSite.kind == UseSiteKind::Value) {
            fit = fitValue(effectiveSite, candidate, env);
        } else if (effectiveSite.kind == UseSiteKind::ExplicitTypeApplication) {
            fit = fitTypeApplication(effectiveSite, candidate, env);
        } else if (effectiveSite.kind == UseSiteKind::Predicate) {
            fit = fitPredicate(effectiveSite, candidate, env);
        } else if (effectiveSite.kind == UseSiteKind::Operator) {
            fit = fitOperator(effectiveSite, candidate, env);
        } else {
            fit = fitCall(candidateSite, candidate, env);
        }
        if (fit.conditionFailed) {
            resolution.unmetConditions.push_back(
                fit.conditionText.empty() && candidate.when != nullptr ? candidate.when->text
                                                                       : fit.conditionText);
        }
        if (fit.state == Fit::State::Undecided) {
            resolution.undecided.push_back(fits.size());
        }
        fits.push_back(std::move(fit));
    }

    std::vector<size_t> applicable;
    auto anyGenericUndecided = false;
    for (size_t i = 0; i < fits.size(); ++i) {
        if (fits[i].state == Fit::State::Yes) {
            applicable.push_back(i);
        } else if (fits[i].state == Fit::State::Undecided && resolution.candidates[i].isGeneric()) {
            anyGenericUndecided = true;
        }
    }

    if (!resolution.unmetConditions.empty() && applicable.empty() && resolution.undecided.empty()) {
        resolution.status = Resolution::Status::UnmetCondition;
    }
    if (!resolution.undecided.empty()) {
        resolution.status = Resolution::Status::Undecided;
    }
    // An operator group's rules are one candidate to the call: a built-in or C++ group answers
    // with one rule, and the rules of all such groups are merged into one set (Builder::
    // operatorOverloadsOf). A program overload exactly matching the arguments wins over a built-in
    // or generic one when no built-in rule is exact, and a built-in exact rule is not displaced
    // (Builder::chooseOperatorOverload). This only sharpens which declaration a record names; a
    // choice the rules above leave unclear stays ambiguous or undecided.
    const auto exactForSignature = [&](const FunctionType *signature) {
        if (signature == nullptr || signature->normTypesCount() != effectiveSite.normArgs.size()) {
            return false;
        }
        for (size_t i = 0; i < effectiveSite.normArgs.size(); ++i) {
            if (signature->normTypeAt(i) != effectiveSite.normArgs[i].type) {
                return false;
            }
        }
        return true;
    };
    std::vector<size_t> logical = applicable;
    if (effectiveSite.kind == UseSiteKind::Operator && applicable.size() > 1) {
        std::vector<size_t> rules;
        std::vector<size_t> others;
        for (size_t index : applicable) {
            if (resolution.candidates[index].form == Candidate::Form::OperatorRule) {
                rules.push_back(index);
            } else {
                others.push_back(index);
            }
        }
        if (!rules.empty()) {
            bool builtinExact = false;
            for (size_t index : rules) {
                const Candidate &candidate = resolution.candidates[index];
                if (candidate.signature != nullptr && exactForSignature(candidate.signature)) {
                    builtinExact = true;
                }
            }
            logical = others;
            logical.push_back(rules.front());
            std::ranges::sort(logical);
            if (!builtinExact) {
                std::vector<size_t> exact;
                for (size_t index : logical) {
                    const Candidate &candidate = resolution.candidates[index];
                    if (candidate.form != Candidate::Form::OperatorRule && !candidate.isGeneric() &&
                        exactForSignature(candidate.signature)) {
                        exact.push_back(index);
                    }
                }
                if (exact.size() == 1) {
                    logical = std::move(exact);
                }
            }
        }
    }
    if (logical.size() > 1) {
        resolution.status = Resolution::Status::Ambiguous;
        for (size_t index : logical) {
            const Candidate &candidate = resolution.candidates[index];
            std::string label          = candidate.ruleUri;
            if (label.empty() && candidate.declaration != nullptr) {
                label = candidate.declaration->name;
            } else if (label.empty() && candidate.node != nullptr) {
                label = candidate.node->name();
            }
            if (!candidate.moduleName.empty() && !label.empty()) {
                label = candidate.moduleName + "::" + label;
            }
            resolution.ambiguity.push_back(std::move(label));
        }
    } else if (logical.size() == 1 && resolution.undecided.empty()) {
        resolution.status   = Resolution::Status::Selected;
        resolution.selected = static_cast<int>(logical.front());
    } else if (logical.size() == 1 && !resolution.undecided.empty()) {
        resolution.status = Resolution::Status::Undecided;
    } else if (
        logical.empty() && resolution.undecided.empty() && resolution.unmetConditions.empty()) {
        resolution.status = Resolution::Status::NoMatch;
    } else if (logical.empty() && !resolution.unmetConditions.empty()) {
        resolution.status = Resolution::Status::UnmetCondition;
    }

    if (resolution.selected >= 0) {
        const Candidate &candidate = resolution.candidates[resolution.selected];
        Fit &fit                   = fits[static_cast<size_t>(resolution.selected)];
        if (fit.generic) {
            resolution.typeBindings.reserve(fit.typeNames.size());
            bool missingBinding = false;
            for (const std::string &name : fit.typeNames) {
                Type *bound = findTypeBinding(fit.bindings, name);
                resolution.typeBindings.push_back(bound);
                if (!isConcrete(bound)) {
                    missingBinding = true;
                }
            }
            const bool missingResult = !resultTypeKnown(effectiveSite, candidate, fit, env);
            resolution.pending       = missingBinding || missingResult;
        } else {
            resolution.pending = false;
        }
        resolution.resultType = selectedResultType(effectiveSite, candidate, fit, env);
        if (effectiveSite.kind == UseSiteKind::Operator) {
            gct::TypedTree::ResolvedOperator identity;
            identity.group     = candidate.operGroup;
            identity.ruleIndex = candidate.ruleIndex;
            identity.uri       = candidate.ruleUri;
            identity.oper      = candidate.operGroup != nullptr
                                     ? candidate.operGroup->operAt(candidate.ruleIndex)
                                     : camel::core::kNoOper;
            identity.funcType =
                fit.nativeSignature != nullptr ? fit.nativeSignature : signatureOf(candidate);
            if (fit.generic && identity.funcType != nullptr) {
                FunctionType *bound = substituteFunctionType(
                    const_cast<FunctionType *>(identity.funcType),
                    fit.bindings);
                if (bound != nullptr) {
                    identity.funcType = bound;
                }
            }
            identity.ruleEntity         = candidate.nativeRule;
            identity.declaration        = candidate.declaration;
            identity.native             = candidate.form == Candidate::Form::OperatorRule;
            identity.negated            = negated;
            resolution.resolvedOperator = identity;
        }
    } else {
        resolution.pending = anyGenericUndecided;
    }
    return resolution;
}

namespace {

bool operatorRangeCouldEnter(const Resolution &resolution, const std::vector<ArgView> &args) {
    // The range's own type is read by the graph builder from the prelude declaration it converts
    // through; this stage has no pure query for it. A rule that writes an array position for an
    // argument that is a struct could be that entrance, so the form retry after it is left for
    // the stage that has that reading rather than guessing the form answer in its place.
    for (const Candidate &candidate : resolution.candidates) {
        FunctionType *signature = signatureOf(candidate);
        if (signature == nullptr) {
            continue;
        }
        for (size_t i = 0; i < args.size() && i < signature->normTypesCount(); ++i) {
            Type *param = signature->normTypeAt(i);
            if (param != nullptr && param->code() == TypeCode::Array && args[i].type != nullptr &&
                args[i].type->code() == TypeCode::Struct) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

Resolution resolveOverload(const UseSite &site, const ResolveEnv &env) {
    Resolution resolution = resolveStage(site, env, 0);
    if (site.kind != UseSiteKind::Call && site.kind != UseSiteKind::Operator) {
        return resolution;
    }
    if (site.kind == UseSiteKind::Call) {
        // Entering is tried only after the written types leave a definite no-match: a stage that
        // selects, is ambiguous, or cannot decide stops the stages, and an undecided candidate
        // never falls through to the next stage.
        if (resolution.status != Resolution::Status::NoMatch &&
            resolution.status != Resolution::Status::UnmetCondition) {
            return resolution;
        }
        Resolution stage1 = resolveStage(site, env, 1);
        if (stage1.status != Resolution::Status::NoMatch) {
            return stage1;
        }
        Resolution stage2 = resolveStage(site, env, 2);
        if (stage2.status != Resolution::Status::NoMatch) {
            return stage2;
        }
        return resolution;
    }

    UseSite effectiveSite = site;
    if (camel::core::isInequalityOperatorGroup(site.name)) {
        effectiveSite.name = std::string(camel::core::equalityOperatorGroup());
    }
    UseSite workingSite = site;
    bool initialChanged = false;
    if (site.withArgs.empty() && site.normArgs.size() == 2 &&
        camel::compile::const_eval::isFoldedOperator(effectiveSite.name)) {
        OperandAdaptation initial = adaptOperatorOperands(site.normArgs, env, false);
        if (initial.applicable) {
            if (initial.rejected) {
                return undecidedResolution(resolution.candidates, 0);
            }
            if (!sameOperandTypes(initial.types, [&]() {
                    type_vec_t current;
                    for (const ArgView &arg : workingSite.normArgs) {
                        current.push_back(arg.type);
                    }
                    return current;
                }())) {
                for (size_t i = 0; i < initial.types.size(); ++i) {
                    workingSite.normArgs[i].type = initial.types[i];
                }
                initialChanged = true;
                resolution     = resolveStage(workingSite, env, 0);
            }
        }
    }
    if (resolution.status == Resolution::Status::Selected) {
        resolution.initialAdapted = initialChanged;
        return resolution;
    }
    if (resolution.status != Resolution::Status::NoMatch &&
        resolution.status != Resolution::Status::UnmetCondition) {
        return resolution;
    }

    // A failed operator call is asked again with a literal operand in the other operand's type.
    // The retry is a whole resolution, so a candidate it selects is the record; a retry that
    // leaves a condition unmet falls through, as the builder's does.
    UseSite literalSite              = workingSite;
    OperandAdaptation retriedLiteral = adaptOperatorOperands(literalSite.normArgs, env, true);
    if (retriedLiteral.applicable) {
        if (retriedLiteral.rejected) {
            return undecidedResolution(resolution.candidates, 0);
        }
        type_vec_t current;
        for (const ArgView &arg : literalSite.normArgs) {
            current.push_back(arg.type);
        }
        if (!sameOperandTypes(retriedLiteral.types, current)) {
            for (size_t i = 0; i < retriedLiteral.types.size(); ++i) {
                literalSite.normArgs[i].type = retriedLiteral.types[i];
            }
            Resolution retried = resolveStage(literalSite, env, 0);
            if (retried.status != Resolution::Status::NoMatch &&
                retried.status != Resolution::Status::UnmetCondition) {
                return retried;
            }
        }
    }

    // A range position is tried by the builder before a form position. This stage cannot read
    // the range's type yet, so where that entrance may apply the form retry is left undecided
    // rather than answered as if the range entrance had not happened.
    if (operatorRangeCouldEnter(resolution, workingSite.normArgs)) {
        return resolution;
    }
    type_vec_t formTypes;
    if (enterOperatorForms(resolution, workingSite.normArgs, formTypes)) {
        UseSite formSite = workingSite;
        for (size_t i = 0; i < formTypes.size(); ++i) {
            formSite.normArgs[i].type = formTypes[i];
        }
        Resolution retried = resolveStage(formSite, env, 0);
        if (retried.status != Resolution::Status::NoMatch &&
            retried.status != Resolution::Status::UnmetCondition) {
            return retried;
        }
    }
    return resolution;
}

} // namespace camel::compile::typecheck