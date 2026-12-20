// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_resolver.h"

#include "candidate_source.h"
#include "condition_oracle.h"
#include "const_oracle.h"
#include "name_table.h"
#include "type_oracle.h"

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/module/module.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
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
        if (candidate.form == Candidate::Form::OperatorRule ||
            candidate.form == Candidate::Form::OperatorGroup) {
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
    if (candidate.decorated || candidate.form == Candidate::Form::OperatorRule ||
        candidate.form == Candidate::Form::OperatorGroup) {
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

} // namespace

Resolution resolveOverload(const UseSite &site, const ResolveEnv &env) {
    Resolution resolution;
    resolution.candidates = collectCandidates(site, env);

    std::vector<Fit> fits;
    fits.reserve(resolution.candidates.size());
    for (const Candidate &candidate : resolution.candidates) {
        Fit fit;
        if (site.kind == UseSiteKind::Value) {
            fit = fitValue(site, candidate, env);
        } else if (site.kind == UseSiteKind::ExplicitTypeApplication) {
            fit = fitTypeApplication(site, candidate, env);
        } else if (site.kind == UseSiteKind::Predicate) {
            fit = fitPredicate(site, candidate, env);
        } else if (site.kind == UseSiteKind::Operator) {
            // Operator rules are resolved by the operator path.
        } else {
            fit = fitCall(site, candidate, env);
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
    if (applicable.size() > 1) {
        resolution.status = Resolution::Status::Ambiguous;
        for (size_t index : applicable) {
            const Candidate &candidate = resolution.candidates[index];
            resolution.ambiguity.push_back(
                candidate.signature != nullptr
                    ? std::string(candidate.moduleName) + "::" + candidate.ruleUri
                    : candidate.ruleUri);
        }
    } else if (applicable.size() == 1 && resolution.undecided.empty()) {
        resolution.status   = Resolution::Status::Selected;
        resolution.selected = static_cast<int>(applicable.front());
    } else if (applicable.size() == 1 && !resolution.undecided.empty()) {
        resolution.status = Resolution::Status::Undecided;
    } else if (
        applicable.empty() && resolution.undecided.empty() && resolution.unmetConditions.empty()) {
        resolution.status = Resolution::Status::NoMatch;
    } else if (applicable.empty() && !resolution.unmetConditions.empty()) {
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
            const bool missingResult = !resultTypeKnown(site, candidate, fit, env);
            resolution.pending       = missingBinding || missingResult;
        } else {
            resolution.pending = false;
        }
        resolution.resultType = selectedResultType(site, candidate, fit, env);
    } else {
        resolution.pending = anyGenericUndecided;
    }
    return resolution;
}

} // namespace camel::compile::typecheck