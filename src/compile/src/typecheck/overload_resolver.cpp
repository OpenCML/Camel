// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_resolver.h"

#include "../name_resolver.h"
#include "body_reader.h"
#include "candidate_source.h"
#include "checker_helpers.h"
#include "condition_oracle.h"
#include "const_eval.h"
#include "const_oracle.h"
#include "generic_function_value.h"
#include "name_table.h"
#include "overload_binding.h"
#include "type_oracle.h"

#include "camel/compile/gct/argument_entering.h"
#include "camel/compile/gct/literal_entering.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/types.h"
#include "camel/compile/gct/value_type_functions.h"
#include "camel/compile/rule_match_table.h"
#include "camel/compile/template.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/composite.h"
#include "camel/core/data/primary.h"
#include "camel/core/mm.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/members.h"
#include "camel/core/type/other.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <bit>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace camel::compile::typecheck {

namespace {

// A declared function standing where a function type is stated: the declaration's parameters
// beyond the type are its trailing ones -- the `with` parameters after the ones the value binds,
// then the ordinary parameters -- and where each has a written default the position states the
// value that passes them (`docs/reference/expressions.cn.md` 6.1: a function type filled by the
// declaration's defaults, the same as a hand-written forwarding lambda). `fills` receives one
// slot per filled parameter, the `with` list then the ordinary one. False when a parameter left
// out has no default -- `refusal` names it -- or a parameter the type keeps is not the
// declaration's. `hasDefault` answers for one parameter of the declaration, by its list and
// index: the checker reads the declaration's written defaults, the builder the defaults it
// evaluated.
template <typename HasDefault>
bool fillsDefaults(
    const camel::core::type::FunctionType *signature, size_t bound,
    const camel::core::type::FunctionType *expected, HasDefault hasDefault,
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> &fills,
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> *refusal) {
    if (signature == nullptr || expected == nullptr || !signature->hasExitType() ||
        !expected->hasExitType() || signature->hasRest() || signature->hasConstas() ||
        signature->hasWithRest() || expected->hasRest() || expected->hasConstas() ||
        expected->hasWithRest() || bound > signature->withTypesCount() ||
        expected->withTypesCount() > signature->withTypesCount() - bound ||
        expected->normTypesCount() > signature->normTypesCount()) {
        return false;
    }
    const size_t withEnd = bound + expected->withTypesCount();
    const size_t normEnd = expected->normTypesCount();
    if (!signature->exitType()->equals(expected->exitType())) {
        return false;
    }
    for (size_t i = 0; i < expected->withTypesCount(); ++i) {
        if (signature->withIsVarAt(bound + i) != expected->withIsVarAt(i) ||
            !signature->withTypeAt(bound + i)->equals(expected->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < normEnd; ++i) {
        if (signature->normIsVarAt(i) != expected->normIsVarAt(i) ||
            !signature->normTypeAt(i)->equals(expected->normTypeAt(i))) {
            return false;
        }
    }
    // The parameters left out, in the order a call writes them: the first one the declaration
    // gives no default for is the one the position cannot fill, and the report names it.
    for (size_t i = withEnd; i < signature->withTypesCount(); ++i) {
        if (!signature->withIsVarAt(i) && hasDefault(true, i)) {
            continue;
        }
        if (refusal != nullptr) {
            *refusal = gct::TypedTree::ResolutionRecord::FilledDefault{
                true,
                static_cast<std::uint32_t>(i),
                nullptr};
        }
        return false;
    }
    for (size_t i = normEnd; i < signature->normTypesCount(); ++i) {
        if (!signature->normIsVarAt(i) && hasDefault(false, i)) {
            continue;
        }
        if (refusal != nullptr) {
            *refusal = gct::TypedTree::ResolutionRecord::FilledDefault{
                false,
                static_cast<std::uint32_t>(i),
                nullptr};
        }
        return false;
    }
    for (size_t i = withEnd; i < signature->withTypesCount(); ++i) {
        fills.push_back({true, static_cast<std::uint32_t>(i), nullptr});
    }
    for (size_t i = normEnd; i < signature->normTypesCount(); ++i) {
        fills.push_back({false, static_cast<std::uint32_t>(i), nullptr});
    }
    return true;
}

} // namespace

bool functionTypeFillsDefaults(
    const camel::core::type::FunctionType *signature, size_t bound,
    const camel::core::type::FunctionType *expected, const gct::Tree::ParameterDefaults *defaults,
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> &fills,
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> *refusal) {
    const auto hasDefault = [defaults](bool isWith, size_t index) {
        if (defaults == nullptr) {
            return false;
        }
        const auto &list = isWith ? defaults->with : defaults->norm;
        return index < list.size() && list[index].expr != nullptr;
    };
    if (!fillsDefaults(signature, bound, expected, hasDefault, fills, refusal)) {
        return false;
    }
    // The record keeps the written default of each filled slot beside its position.
    for (auto &fill : fills) {
        const auto &list = fill.isWith ? defaults->with : defaults->norm;
        fill.value       = list[fill.index].expr;
    }
    return true;
}

bool functionTypeFillsDefaults(
    const camel::core::type::FunctionType *signature, size_t bound,
    const camel::core::type::FunctionType *expected, const DefaultPresence &defaults,
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> &fills,
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> *refusal) {
    const auto hasDefault = [&defaults](bool isWith, size_t index) {
        const auto &list = isWith ? defaults.with : defaults.norm;
        return index < list.size() && list[index];
    };
    return fillsDefaults(signature, bound, expected, hasDefault, fills, refusal);
}

/// An array parameter whose element the declaration leaves to a type variable takes a range
/// written in its position. The range's array stands in for the argument while the type
/// variables are bound and while the parameter is checked (an array of unknown size, the array
/// the range answers with, design principles 7.4); a fixed length, a fixed rank or another
/// element type is a different entrance and not this one. The resolver's entering check and the
/// graph builder's operator call ask this one rule.
bool rangeEntersArray(
    camel::core::type::Type *param, camel::core::type::Type *value,
    camel::core::type::Type *rangeValue, camel::core::type::Type *rangeArray) {
    if (param == nullptr || value == nullptr || rangeValue == nullptr || rangeArray == nullptr ||
        param->code() != camel::core::type::TypeCode::Array || !value->equals(rangeValue)) {
        return false;
    }
    if (param->assignableFrom(rangeArray)) {
        return true;
    }
    const auto *array = dynamic_cast<const camel::core::type::ArrayType *>(param);
    if (array == nullptr || array->anyRank() || array->rank() > 1) {
        return false;
    }
    if (array->rank() == 1 && !array->extents().front().isUnknown()) {
        return false;
    }
    camel::core::type::Type *element = array->elemType();
    return element != nullptr && element->code() == camel::core::type::TypeCode::TypeVar;
}

namespace {

namespace sem = camel::core::sem;

/// A written type argument is resolved at the TYPE node that wrote it, so the checker's answer
/// lands where the graph builder reads it; a site with no node keeps the callee.
const camel::compile::gct::Node *explicitTypeWrittenAt(const UseSite &site, size_t index) {
    return index < site.explicitTypes.writtenAt.size() ? site.explicitTypes.writtenAt[index]
                                                       : site.callee;
}

using camel::compile::name::Declaration;
using camel::compile::name::ModuleNames;
using camel::core::data::ArrayData;
using camel::core::data::BoolData;
using camel::core::data::DoubleData;
using camel::core::data::FloatData;
using camel::core::data::IntData;
using camel::core::data::LongData;
using camel::core::type::ArrayType;
using camel::core::type::bindTypeVars;
using camel::core::type::containsTypeVar;
using camel::core::type::findTypeBinding;
using camel::core::type::FunctionType;
using camel::core::type::isUntypedArrayType;
using camel::core::type::StaticFuncTypeResolver;
using camel::core::type::substituteFunctionType;
using camel::core::type::substituteTypeVars;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::type_bindings_t;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCallType;
using camel::core::type::TypeCode;
using camel::core::type::TypeValue;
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
    if (signature == nullptr) {
        return false;
    }
    if (signature->hasRest() || signature->hasConstas() || signature->hasWithRest() ||
        containsTypeVar(signature)) {
        return true;
    }
    if (node->type() != gct::NodeKind::FUNC && node->type() != gct::NodeKind::DECL) {
        return false;
    }
    if (node->name().empty() || node->nativeDeclaration() ||
        (node->type() == gct::NodeKind::FUNC &&
         (node->ruleBinding() || node->ruleSide() != gct::RuleSide::None))) {
        return false;
    }
    return camel::compile::isResourceGenericTemplate(node, signature, false);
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
    if (generic) {
        camel::utils::phase::count("typecheck.candidates.generic.from_declaration", 1);
    }
    candidate.node       = node;
    candidate.module     = env.user;
    candidate.moduleName = env.user != nullptr ? env.user->name() : std::string();
    candidate.signature  = signature;
    candidate.layer      = layer;
    candidate.genericTemplate = generic;
    candidate.native          = node->nativeDeclaration();
    candidate.decorated       = node->size() > 2;
    if (env.templateOf != nullptr && node->type() == gct::NodeKind::FUNC) {
        candidate.templateDecl = env.templateOf(env.templateContext, node);
    }
    if (generic && candidate.templateDecl == nullptr) {
        camel::utils::phase::count("typecheck.candidates.generic.template_missing", 1);
    }
    if (tree != nullptr) {
        if (const auto *head = tree->headTypeParamsOf(node); head != nullptr) {
            candidate.headParams = *head;
        }
        candidate.when     = tree->whenOf(node);
        candidate.defaults = tree->parameterDefaultsOf(node);
    }
    if (signature != nullptr) {
        candidate.restParams    = signature->hasRest();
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
    if (generic) {
        camel::utils::phase::count("typecheck.candidates.generic.from_declaration", 1);
    }
    candidate.declaration = &declaration;
    candidate.node        = declaration.node;
    candidate.module      = declaration.module;
    candidate.moduleName =
        declaration.module != nullptr ? declaration.module->name() : std::string();
    candidate.signature       = signature;
    candidate.layer           = layer;
    candidate.genericTemplate = generic;
    candidate.native   = declaration.node != nullptr && declaration.node->nativeDeclaration();
    candidate.templateDecl    = declaration.templateDecl;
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
    candidate.withRest      = signature->hasWithRest();
    return candidate;
}

std::vector<Candidate> collectCandidatesFromSource(const UseSite &site, const ResolveEnv &env) {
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
        out.push_back(std::move(candidate));
    };
    // A rule and its declaration are one candidate; the source that reads them says how.
    const auto settled = [&](std::vector<Candidate> candidates) {
        return env.candidates != nullptr
                   ? env.candidates->mergeRuleDeclarations(std::move(candidates))
                   : std::move(candidates);
    };

    if (site.kind == UseSiteKind::Operator || site.operatorSite) {
        // Operators gather every layer of their group, not the first row that holds the name.
        // Local operator declarations (when the checker found any) and the declaration/entity
        // source's own, imported and prelude candidates form one set.
        for (const gct::Node *node : site.localCandidates) {
            add(candidateFromNode(node, env, 0));
        }
        if (site.localCandidates.empty() && !camel::core::isOverloadableOperatorGroup(site.name) &&
            !camel::core::isInequalityOperatorGroup(site.name)) {
            // A native group name like `len` is also an ordinary name: the prelude's and
            // imports' ordinary declarations of it (`len(r: Range)`, a module's generic `sum`)
            // are candidates of the call just as the group's rules are. A local declaration of
            // the name shadows that row, as it does for an ordinary call. A written operator
            // group's declarations already come from the group's rules and overloads; adding
            // its row declarations as well would list the same rule twice and make the call
            // ambiguous.
            for (const Declaration *declaration : site.row.declarations) {
                if (declaration != nullptr) {
                    add(candidateFromDeclaration(*declaration, env, 0));
                }
            }
        }
        if (env.candidates != nullptr && env.user != nullptr) {
            camel::core::type::type_vec_t withTypes;
            withTypes.reserve(site.withArgs.size());
            for (const ArgView &arg : site.withArgs) {
                withTypes.push_back(arg.type);
            }
            camel::core::type::type_vec_t normTypes;
            normTypes.reserve(site.normArgs.size());
            for (const ArgView &arg : site.normArgs) {
                normTypes.push_back(arg.type);
            }
            for (Candidate &candidate : env.candidates->operatorCandidates(
                     *env.user,
                     site.name,
                     withTypes,
                     normTypes,
                     env.declaringModules,
                     site.operatorRef)) {
                add(std::move(candidate));
            }
            // A call in a `view`/`edit` block names the operator of the block head's module: the
            // row that holds the name is the head's (`graph`), and that module need not be one the
            // program imported, so its own name layer is asked here for the head's group.
            if (site.row.owner != nullptr && site.row.owner != env.user) {
                for (Candidate &candidate : env.candidates->operatorCandidates(
                         *site.row.owner,
                         site.name,
                         withTypes,
                         normTypes,
                         false,
                         std::nullopt)) {
                    add(std::move(candidate));
                }
            }
        }
        return settled(std::move(out));
    }

    // A call through a name bound to an overloaded name (`let f = lib::bump; f(4)`) reads the
    // names the bound value was written with: the same row and the same import and built-in
    // layers a call written with that name asks.
    const std::string &sourceName = site.boundName.empty() ? site.name : site.boundName;
    if (!site.localValueDeclarations.empty()) {
        for (const Declaration *declaration : site.localValueDeclarations) {
            if (declaration == nullptr) {
                continue;
            }
            Candidate candidate  = candidateFromDeclaration(*declaration, env, 0);
            candidate.localValue = true;
            add(std::move(candidate));
        }
    } else if (!site.localCandidates.empty()) {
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
    // A function-typed local value (`let f = ...`, a function parameter) is one function: the
    // type its binding writes. Its binding shadows any name row, so it is the only candidate.
    // The expected type of the position, when there is one, is applied by the fit as for any
    // other candidate.
    if (out.empty() && site.localValueSignature != nullptr &&
        site.localValueDeclaration != nullptr) {
        Candidate candidate;
        candidate.form       = Candidate::Form::CamelFunction;
        candidate.localValue = true;
        candidate.node       = site.localValueDeclaration;
        candidate.signature  = site.localValueSignature;
        candidate.module     = env.user;
        candidate.moduleName = env.user != nullptr ? env.user->name() : std::string();
        candidate.restParams = site.localValueSignature->hasRest();
        candidate.withRest   = site.localValueSignature->hasWithRest();
        add(std::move(candidate));
    }

    // A local scope or a top-level expression block's shadow answers for the name on its own;
    // a native entity of the module or a later import layer is not a candidate then.
    if (site.localCandidates.empty() && site.localValueDeclarations.empty() &&
        env.candidates != nullptr && env.user != nullptr && !sourceName.empty()) {
        bool askImported  = site.row.imported;
        bool askBuiltin   = site.row.builtin;
        const bool askOwn = site.row.own;
        // A name the row table does not hold can still be an import or a built-in the graph
        // builder finds through an entity (a native generic such as `ones`, `sum`). So can a name
        // opened by `using namespace`: the opened row holds it without saying which module, and
        // the built-in layer still answers when no opened namespace declares it. A held row that
        // answers with a value of its own (a local or module value binding, a decorated name) is
        // not such a name: its binding shadows the import and prelude layers, as it does for a
        // name read.
        if (!site.row.held || site.row.opened) {
            askImported = true;
            askBuiltin  = true;
        }
        if (askImported || askBuiltin || askOwn) {
            for (Candidate &candidate :
                 env.candidates->nameCandidates(*env.user, sourceName, askImported, askBuiltin)) {
                add(std::move(candidate));
            }
        }
    }
    return settled(std::move(out));
}

/// The candidates a use site reads: from the check's operator sets
/// (`overload_resolver.h#OperatorCandidateSets`) for an operator site whose shape the check has
/// read, from `collectCandidatesFromSource` otherwise. Every site of one shape reads the same
/// declarations, name tables and exports (design principles 14.1), so the source is asked once
/// for that shape and every later site reads the set the check kept.
std::vector<Candidate> collectCandidates(const UseSite &site, const ResolveEnv &env) {
    OperatorCandidateSets *const sets = env.operatorSets;
    const bool operatorSite           = site.kind == UseSiteKind::Operator || site.operatorSite;
    if (sets == nullptr || env.declaringModules || !operatorSite || !site.localCandidates.empty()) {
        return collectCandidatesFromSource(site, env);
    }
    OperatorCandidateSets::Key key;
    key.user        = env.user;
    key.owner       = site.row.owner;
    key.group       = site.name;
    key.operatorRef = site.operatorRef;
    key.declarations.assign(site.row.declarations.begin(), site.row.declarations.end());
    for (const ArgView &arg : site.withArgs) {
        key.withTypes.push_back(arg.type);
    }
    for (const ArgView &arg : site.normArgs) {
        key.normTypes.push_back(arg.type);
    }
    const auto found = sets->sets.find(key);
    if (found != sets->sets.end()) {
        return found->second;
    }
    std::vector<Candidate> gathered = collectCandidatesFromSource(site, env);
    sets->sets.emplace(std::move(key), gathered);
    return gathered;
}

struct Fit {
    enum class State : std::uint8_t { No, Yes, Undecided };
    State state = State::No;
    type_bindings_t bindings;
    std::vector<std::string> typeNames;
    bool generic          = false;
    bool conditionFailed  = false;
    bool conditionUnknown = false;
    /// The candidate takes the arguments only after they enter its parameters (the written
    /// pass's retry): the written pass counts it only when no candidate takes them as written.
    bool enteredOnly = false;
    std::string conditionText;
    /// A native operator rule whose result the rule computed from the argument types (no fixed
    /// signature): the resolved signature and its exit type, when the rule stated them.
    FunctionType *nativeSignature = nullptr;
    Type *nativeResult            = nullptr;
    /// A partial application's resulting function type: the remaining `with` parameters then the
    /// ordinary ones, built by the same factory the builder uses.
    FunctionType *partialResult = nullptr;
    /// The parameter slots the declaration's written defaults filled for the call that left them
    /// out (the `with` list, else the ordinary one; the position and the default's expression).
    std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> defaultFills;
    /// The value position could not be filled: the parameter the declaration leaves without a
    /// default, recorded by the same fit that fills so the report reads it from the record.
    std::optional<gct::TypedTree::ResolutionRecord::FilledDefault> fillRefusal;
    /// What the condition oracle found wrong with this candidate's `when` condition, when the
    /// condition is a declaration error rather than one it can decide.
    gct::TypedTree::ResolutionRecord::ConditionProblem conditionProblem;
    /// The position this candidate's declaration states for each argument at the moment the
    /// argument is checked: the declared parameter type with the type variables bound before
    /// this argument substituted. Null is an expectation stated as none.
    std::map<gct::Node *, Type *> argumentExpectations;
};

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
    const bool withPack    = signature->hasWithRest();
    const size_t fixedWith = withPack && withCount > 0 ? withCount - 1 : withCount;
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
            for (size_t parameter = 0; parameter < fixedWith; ++parameter) {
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
        if (withPack && slot >= fixedWith) {
            // A `with` argument past the fixed prefix is a pack argument, not a parameter.
            if (arg.name.has_value() || arg.left || arg.missing) {
                return false;
            }
            continue;
        }
        if (slot >= withCount || ordered[slot] != nullptr) {
            return false;
        }
        ordered[slot] = &arg;
    }
    for (size_t i = 0; i < fixedWith; ++i) {
        if (ordered[i] == nullptr) {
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
    const bool withPack    = signature->hasWithRest();
    const size_t fixedWith = withPack && withCount > 0 ? withCount - 1 : withCount;
    const size_t normCount = signature->normTypesCount();
    const size_t fixedNorm =
        withPack ? normCount : (signature->hasRest() && normCount > 0 ? normCount - 1 : normCount);
    std::vector<const ArgView *> orderedWith;
    bool withMissing = false;
    if (!mapWithArguments(signature, site, orderedWith, withMissing) || withMissing) {
        return known;
    }
    const auto addValue = [&](const ArgView &arg, Type *parameter, size_t argumentNameIndex) {
        ConstValue value = arg.value;
        // A completed default is known to a condition only when the default expression itself is
        // a DATA literal; a computed one would need constant folding, which this stage does not do.
        if (!value.known && !arg.fromDefault && env.constants != nullptr) {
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
    for (size_t i = 0; i < fixedWith; ++i) {
        if (orderedWith[i] != nullptr) {
            addValue(*orderedWith[i], signature->withTypeAt(i), i);
        }
    }
    for (size_t i = 0; i < fixedNorm && i < site.normArgs.size(); ++i) {
        if (signature->normIsConstasAt(i)) {
            addValue(site.normArgs[i], signature->normTypeAt(i), withCount + i);
        }
    }
    return known;
}

/// A `constas` argument is known when it is a DATA literal the program wrote, or a constant the
/// walk already holds for it (a `constas` parameter of the body being checked, passed on by name).
bool knownConstas(const ArgView &arg) {
    const bool literal =
        arg.literalData && arg.node != nullptr && arg.node->type() == gct::NodeKind::DATA;
    return literal || (arg.value.known && arg.value.value != nullptr);
}

OracleAnswer checkWhen(
    const Candidate &candidate, const ResolveEnv &env, const ConstantBindings &known, Fit &fit) {
    if (candidate.when == nullptr || candidate.when->condition == nullptr) {
        return OracleAnswer::Holds;
    }
    const OracleAnswer answer =
        env.conditions != nullptr
            ? env.conditions->condition(candidate.when->condition, &candidate, &known)
            : OracleAnswer::Unknown;
    if (answer == OracleAnswer::Holds) {
        return OracleAnswer::Holds;
    }
    if (answer == OracleAnswer::Fails) {
        fit.conditionFailed = true;
        fit.conditionText   = candidate.when->text;
        return OracleAnswer::Fails;
    }
    fit.conditionUnknown = true;
    if (env.conditions != nullptr) {
        gct::TypedTree::ResolutionRecord::ConditionProblem problem;
        if (env.conditions->takeConditionProblem(problem)) {
            fit.conditionProblem = std::move(problem);
        }
    }
    return OracleAnswer::Unknown;
}

/// The type a written type argument states, resolved as far as this stage can. A part that
/// needs a compile-time value the checker does not hold (`Match<rules>` whose rule set is a
/// value) leaves the type as it was written: what the type is outside that part is still stated
/// (`Match<rules>[]` is an array), so the application is decided on it. A type whose outside is
/// a type variable or an unevaluated application is not stated at all and leaves the candidate
/// undecided.
Type *statedTypeArgument(const ResolveEnv &env, Type *written, const gct::Node *writtenAt) {
    Type *resolved = env.types != nullptr ? env.types->resolveType(written, writtenAt) : nullptr;
    if (resolved == nullptr) {
        resolved = written;
    }
    return typeOutsideStated(resolved) ? resolved : nullptr;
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
        Type *resolved =
            statedTypeArgument(env, site.explicitTypes.types[i], explicitTypeWrittenAt(site, i));
        if (resolved == nullptr) {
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

gct::EnteringEvidence
enteringEvidenceFor(const ArgView &arg, const ResolveEnv &env, bool writtenLiteralsOnly = false);

// Whether one written argument fits a parameter in an entering pass. This is the pure part of
// the builder's entering check (implicit numeric entrance, a literal entering the parameter type,
// a written composite literal entering it); it is used where the static signature resolver cannot
// state the answer (rest calls and partial applications).
bool argumentFitsParameter(
    Type *parameter, const ArgView &arg, const ResolveEnv &env, bool entering,
    bool numericEnters = true) {
    if (parameter == nullptr || arg.type == nullptr) {
        return false;
    }
    if (parameter->assignableFrom(arg.type)) {
        return true;
    }
    if (!entering) {
        return false;
    }
    // A partial application's `with` argument is a value the program wrote elsewhere: a name
    // never converts to a numeric parameter (`scale<n>` with an int `n` does not choose an f32
    // or float overload). Only a literal or a composite literal enters; the builder's old fit
    // read the same relation.
    if (numericEnters ? valueFitsParameter(parameter, arg.type)
                      : camel::core::type::entersImplicitly(parameter, arg.type)) {
        return true;
    }
    const gct::EnteringEvidence evidence = enteringEvidenceFor(arg, env, !numericEnters);
    if (!evidence.literalValue && !evidence.compositeEnters) {
        return false;
    }
    if (evidence.literalValue) {
        const std::optional<literal::Value> value = evidence.literalValue();
        if (value.has_value() && literal::kindEnters(*value, parameter)) {
            return true;
        }
    }
    return evidence.compositeEnters && evidence.compositeEnters(parameter, arg.type);
}

/// Whether the lambda writes its exit type. The type a lambda declares is its own: an exit it
/// leaves out is the one the position it enters states, and the body may state a type there
/// (`(x: int) => void`), so a lambda the position has an exit for is still waiting for its
/// function type whatever exit the body was read with.
bool lambdaWritesExit(const ArgView &arg) {
    if (arg.node == nullptr || arg.node->type() != gct::NodeKind::FUNC || arg.node->size() == 0 ||
        arg.node->at(0) == nullptr || arg.node->at(0)->type() != gct::NodeKind::TYPE) {
        return false;
    }
    const auto *declared = camel::core::type::asFunctionType(arg.node->at(0)->dataType());
    return declared != nullptr && declared->hasExitType();
}
/// A lambda argument whose parameter types are not written yet (`fold<func (acc, x) ...>`): its
/// type is filled from the selected signature after the call is chosen, so it neither binds nor
/// decides a candidate's type variables here. The graph builder's generic fitting read the same
/// argument as "waiting for its types"; the checker must do the same once it is the one choosing.
bool deferredLambdaArgument(const ArgView &arg, const ResolveEnv &env) {
    if (arg.fromDefault || arg.node == nullptr || arg.node->type() != gct::NodeKind::FUNC) {
        return false;
    }
    if (arg.type != nullptr && isConcrete(arg.type)) {
        // A lambda's written parameter types make its kind concrete, but an exit type it does
        // not write is the one the position it enters states; the body is typed against that
        // expected result when the call is built. It is still waiting for its function type.
        const auto *function = camel::core::type::asFunctionType(arg.type);
        if (function == nullptr || lambdaWritesExit(arg)) {
            return false;
        }
        return true;
    }
    const gct::Tree *tree = env.tree;
    if (tree == nullptr) {
        return false;
    }
    const auto *unwritten = tree->unwrittenParamsOf(arg.node);
    return unwritten != nullptr && !unwritten->empty();
}

/// A lambda whose parameters are written but whose exit type is not has a function type with an
/// open result. It still states its parameter types, so it takes the candidate's exit type here:
/// that is the function type the position gives it, and the fit then decides on the parameters.
/// Null when the lambda writes no parameters yet; that one takes the candidate's whole type.
FunctionType *deferredLambdaMatchType(const ArgView &arg, const FunctionType *parameter) {
    if (parameter == nullptr || !parameter->hasExitType()) {
        return nullptr;
    }
    const auto *function = asFunction(arg.type);
    if (function == nullptr || function->hasRest() || function->hasWithRest() ||
        function->hasConstas()) {
        return nullptr;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (!isConcrete(function->withTypeAt(i))) {
            return nullptr;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (!isConcrete(function->normTypeAt(i))) {
            return nullptr;
        }
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.setExitType(parameter->exitType());
    factory.setResources(function->resources());
    const size_t withCount = function->withTypesCount();
    for (size_t i = 0; i < withCount; ++i) {
        const std::string name =
            i < function->argNamesCount() ? std::string(function->argNameAt(i)) : std::string();
        factory.addWithArg(
            name,
            function->withTypeAt(i),
            function->withIsVarAt(i),
            function->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        const size_t index     = withCount + i;
        const std::string name = index < function->argNamesCount()
                                     ? std::string(function->argNameAt(index))
                                     : std::string();
        factory.addNormArg(name, function->normTypeAt(i), function->normIsVarAt(i));
    }
    return factory.build();
}

/// An argument whose type still names a type variable of the generic body this call stands in
/// (`fold` inside `sum::<T>`): it is a type the checker can bind a candidate's variable to, but
/// cannot compare with a concrete parameter until the body is instantiated.
bool openTypeArgument(const ArgView &arg) {
    // A `with` value the checker has not walked yet (the initial `T(0)` of `fold` inside a
    // generic body) has no type at this point, exactly like an argument naming an outer type
    // variable; the builder types it when it builds the call and binds what it gives.
    return arg.type == nullptr || camel::core::type::containsTypeVar(arg.type);
}

/// An array argument whose rank or an extent is open cannot be compared with an array parameter
/// that states it: the builder's native result inference may refine the shape from the call that
/// made the value (`zeros::<f32>([n, 1])` is a rank-2 tensor there). The checker leaves the fit
/// undecided; the builder's shape-aware fit answers the call.
bool openArrayArgument(Type *parameter, const ArgView &arg) {
    if (arg.type == nullptr || arg.type->code() != TypeCode::Array || parameter == nullptr ||
        parameter->code() != TypeCode::Array) {
        return false;
    }
    const auto *actual = camel::core::type::asArrayType(arg.type);
    const auto *wanted = camel::core::type::asArrayType(parameter);
    if (actual == nullptr || wanted == nullptr || actual->elemType() == nullptr ||
        wanted->elemType() == nullptr || !wanted->elemType()->assignableFrom(actual->elemType())) {
        return false;
    }
    if (actual->anyRank()) {
        return !wanted->anyRank();
    }
    if (wanted->anyRank() || actual->rank() != wanted->rank()) {
        return false;
    }
    const auto actualExtents = actual->extents();
    const auto wantedExtents = wanted->extents();
    for (size_t i = 0; i < actualExtents.size(); ++i) {
        if (actualExtents[i].isUnknown() && !wantedExtents[i].isUnknown()) {
            return true;
        }
    }
    return false;
}

/// Bind the variables the pattern writes, including from an argument whose type still holds a
/// handle's own open value type. `unifyTypeVars` will not bind to a type that contains a variable,
/// which is right for a type variable the enclosing body owns, but a handle's unresolved value
/// type is part of the argument's type, not a variable this call has to solve: `flatten` over
/// `Node[][]` fixes its element to `Node`.
void bindHandleTypeVars(Type *pattern, Type *actual, type_bindings_t &bindings) {
    if (pattern == nullptr || actual == nullptr) {
        return;
    }
    if (pattern->code() == TypeCode::TypeVar) {
        const auto *var = static_cast<const camel::core::type::TypeVarType *>(pattern);
        if (findTypeBinding(bindings, var->name()) == nullptr) {
            bindings.emplace_back(var->name(), actual);
        }
        return;
    }
    if (pattern->code() != actual->code()) {
        return;
    }
    switch (pattern->code()) {
    case TypeCode::Array:
        bindHandleTypeVars(
            static_cast<camel::core::type::ArrayType *>(pattern)->elemType(),
            static_cast<camel::core::type::ArrayType *>(actual)->elemType(),
            bindings);
        break;
    case TypeCode::Stream: {
        auto *want = static_cast<camel::core::type::StreamType *>(pattern);
        auto *have = static_cast<camel::core::type::StreamType *>(actual);
        bindHandleTypeVars(want->elemType(), have->elemType(), bindings);
        if (want->terminalType() != nullptr && have->terminalType() != nullptr) {
            bindHandleTypeVars(want->terminalType(), have->terminalType(), bindings);
        }
        break;
    }
    case TypeCode::Tuple: {
        const auto want = static_cast<camel::core::type::TupleType *>(pattern)->types();
        const auto have = static_cast<camel::core::type::TupleType *>(actual)->types();
        for (size_t i = 0; i < want.size() && i < have.size(); ++i) {
            bindHandleTypeVars(want[i], have[i], bindings);
        }
        break;
    }
    default:
        break;
    }
}

} // namespace

// The type variables a declaration's leading parameters and exit take from a position whose type
// is the declaration's with trailing parameters left out (expressions 6.1): the shape
// `functionTypeFillsDefaults` reads. The parameters the position keeps are the declaration's
// leading ones, so the variables are read from those pairs.
bool bindTypeVarsForFilledPosition(
    const camel::core::type::FunctionType *signature, size_t bound,
    const camel::core::type::FunctionType *expected, camel::core::type::type_bindings_t &bindings) {
    if (signature == nullptr || expected == nullptr || bound > signature->withTypesCount() ||
        expected->withTypesCount() > signature->withTypesCount() - bound ||
        expected->normTypesCount() > signature->normTypesCount()) {
        return false;
    }
    for (size_t i = 0; i < expected->withTypesCount(); ++i) {
        if (!camel::core::type::bindTypeVars(
                signature->withTypeAt(bound + i),
                expected->withTypeAt(i),
                bindings)) {
            return false;
        }
    }
    for (size_t i = 0; i < expected->normTypesCount(); ++i) {
        if (!camel::core::type::bindTypeVars(
                signature->normTypeAt(i),
                expected->normTypeAt(i),
                bindings)) {
            return false;
        }
    }
    if (!signature->hasExitType() || !expected->hasExitType()) {
        return true;
    }
    return camel::core::type::bindTypeVars(signature->exitType(), expected->exitType(), bindings);
}

namespace {

/// The type an argument is compared with at a candidate position: a deferred lambda keeps its
/// written parameters and takes the candidate's exit; one whose parameters are not written takes
/// the candidate's parameter type whole.
Type *argumentMatchType(const ArgView &arg, Type *parameter, const ResolveEnv &env) {
    if (deferredLambdaArgument(arg, env)) {
        if (FunctionType *filled = deferredLambdaMatchType(arg, asFunction(parameter));
            filled != nullptr) {
            return filled;
        }
        return parameter;
    }
    if (openTypeArgument(arg)) {
        return parameter;
    }
    // A function value whose own result the checker has not recorded (`let build = func (...) { ...
    // }` read before the bound name stated its result): its written parameters are what the
    // argument states, and the position states the exit, exactly as for a lambda written with its
    // result unwritten. The result variable the position's exit names is then left to the builder,
    // which binds the instance from the argument's own type.
    if (const FunctionType *value = asFunction(arg.type);
        value != nullptr && !value->hasExitType()) {
        if (FunctionType *filled = deferredLambdaMatchType(arg, asFunction(parameter));
            filled != nullptr) {
            return filled;
        }
    }
    // A declared function standing at a function-typed position states the filled value of the
    // position's type: the declaration's trailing parameters that have written defaults are
    // filled (expressions 6.1), so the argument fits the position as the value it stands for.
    // The declaration's own type variables (`simplify::<F>`) take the position's types first.
    if (const FunctionType *value = asFunction(arg.type);
        value != nullptr && arg.defaults != nullptr) {
        if (const FunctionType *position = asFunction(parameter); position != nullptr) {
            const FunctionType *declared = value;
            type_bindings_t bindings;
            FunctionType *resolved = nullptr;
            if (containsTypeVar(const_cast<FunctionType *>(declared))) {
                if (!bindTypeVarsForFilledPosition(declared, 0, position, bindings)) {
                    return arg.type;
                }
                resolved = substituteFunctionType(const_cast<FunctionType *>(declared), bindings);
                if (resolved == nullptr || containsTypeVar(resolved)) {
                    return arg.type;
                }
                declared = resolved;
            }
            std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> fills;
            if (functionTypeFillsDefaults(declared, 0, position, arg.defaults, fills)) {
                return parameter;
            }
        }
    }
    return arg.type;
}

/// Whether a written composite literal argument takes the type its position states. The graph
/// builder builds a written literal at the parameter's type while it makes the value
/// (`Builder::compositeWithHolesInType`, `literalDataInType`). A composite literal takes the
/// position when the position already holds the type of its value, or when its length or its
/// fields are the position's and every element enters the type the position gives that element: an
/// element that is already a value of a type enters by ordinary assignment, whether it was written
/// as a constant or computed, and a constant written out enters by its value. A literal of
/// constants enters by the shared rule (`gct::literalEntersPosition`); a literal with computed
/// elements by the checker's answer for the fill the build makes
/// (`env.computedLiteralAtPosition`).
bool writtenCompositeTakesPosition(const ArgView &arg, Type *parameter, const ResolveEnv &env) {
    if (arg.fromDefault || arg.node == nullptr || parameter == nullptr) {
        return false;
    }
    gct::node_ptr_t value = arg.node;
    if (value->type() != gct::NodeKind::DATA) {
        // A literal with computed elements is lowered as the operand block whose last child is
        // the literal's DATA (`GCT::computedCompositeLiteral`); a literal of constants is its DATA.
        if (!gct::computedCompositeLiteral(value)) {
            return false;
        }
        while (value != nullptr && value->type() == gct::NodeKind::EXEC && !value->empty()) {
            value = value->at(value->size() - 1);
        }
    }
    if (value == nullptr || value->type() != gct::NodeKind::DATA || value->data() == nullptr ||
        value->data()->type() == nullptr) {
        return false;
    }
    const gct::data_ptr_t &data = value->data();
    if (!camel::core::type::isComposite(data->type()->code()) ||
        data->type()->code() != parameter->code()) {
        return false;
    }
    const gct::Tree *tree = gct::Tree::of(value);
    const auto *spreads   = tree->spreadItemsOf(data);
    const auto composed   = std::dynamic_pointer_cast<camel::core::data::CompositeData>(data);
    const bool computed =
        (composed != nullptr && !composed->resolved()) || (spreads != nullptr && !spreads->empty());
    if (computed) {
        // The checker answers whether the fill the build makes takes the position's type.
        return env.computedLiteralAtPosition != nullptr &&
               env.computedLiteralAtPosition(env.computedLiteralContext, value, parameter);
    }
    if (gct::literalEntersPosition(value, parameter)) {
        return true;
    }
    // A resolved literal whose elements need entering (an `int` and a `null` into `(int?)[]`)
    // does not enter by the shared constant rule alone; the checker's answer for the fill the
    // build makes covers the element-by-element entrance the build performs.
    return env.computedLiteralAtPosition != nullptr &&
           env.computedLiteralAtPosition(env.computedLiteralContext, value, parameter);
}

// ---- A function value at a bounded position --------------------------------------------------
//
// A position that states a bound on resources (`pure`, `uses only [...]`) takes a value whose
// body writes what the bound allows and no more. The graph builder measures the body it builds
// (`Builder::accepts`), so a value whose own clause is open -- a name, a lambda, a value a `let`
// named -- is decided there by what the body does. The candidate fit asks the same question
// here, so one declaration's type has one reading: a body that provably writes what the position
// does not allow refuses the candidate, and a body the walk cannot read to the end leaves the
// candidate undecided for the builder's fit.

/// Whether a bounded position takes the function value an argument carries.
enum class FunctionValueFit : std::uint8_t { Conforms, Refuses, Undecided };

/// Whether a bounded function position takes the value an argument carries, read from the value's
/// body. A position that states no bound, a value whose own clause is already concrete (the
/// written fit compared it), and a value the walk cannot follow are left to the fit as written.
FunctionValueFit
functionValueFitsPosition(Type *positionType, const ArgView &arg, const ResolveEnv &env) {
    const auto *position = asFunction(positionType);
    if (position == nullptr || arg.fromDefault || arg.node == nullptr) {
        return FunctionValueFit::Conforms;
    }
    const sem::ResourceSignature &bound = position->resources();
    if (bound.mode != sem::ResourceSignature::Mode::Concrete || !(bound.pure() || bound.onlySet)) {
        return FunctionValueFit::Conforms;
    }
    const auto *value = asFunction(arg.type);
    if (value == nullptr || value->resources().mode != sem::ResourceSignature::Mode::Generic) {
        return FunctionValueFit::Conforms;
    }
    const gct::Node *func = bodyFunctionOf(env.tree, arg.node, env.recordOf, env.recordContext);
    if (func == nullptr) {
        return FunctionValueFit::Undecided;
    }
    BodyReader reader(env.tree, env.recordOf, env.recordContext);
    if (!reader.read(func)) {
        return FunctionValueFit::Undecided;
    }
    if (bound.onlySet) {
        if (!reader.complete() || reader.writes() || !reader.reached().captures.empty()) {
            return FunctionValueFit::Undecided;
        }
        return sem::covers(bound, reader.reached()) ? FunctionValueFit::Conforms
                                                    : FunctionValueFit::Refuses;
    }
    if (reader.writes() || sem::writesSomething(reader.reached())) {
        return FunctionValueFit::Refuses;
    }
    return reader.complete() ? FunctionValueFit::Conforms : FunctionValueFit::Undecided;
}

Fit fitCall(
    const UseSite &inputSite, const Candidate &candidate, const ResolveEnv &env,
    bool rangesEnter = true, bool positionsArguments = false, bool soleCandidate = false) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    // The three fitting rules besides plain type compatibility, stated here once by rule and
    // not by declaration; each is spelled out where it is about a position:
    //   ① 先绑有名类型 (named types first): a type variable written at an unnamed-struct position
    //     and at a named one takes the named position's type (the binding loop's four passes).
    //   ② 缺省的 `with` 参数 (a defaulted `with` parameter): a `with` parameter the call leaves
    //     out takes the default its declaration writes; a position with no default refuses the
    //     candidate (the `withMissing` block below).
    //   ③ 大小未知的数组 (an array of unknown extent): a range handed to an array parameter binds
    //     as the array the range answers with while variables bind and the parameter is
    //     checked (`rangeEntersArray`), and only where no candidate takes the range itself
    //     (`map(r: Range)` beside `map(xs: T[])`): the selection step retries with this rule
    //     after every candidate refused the call as written.
    // The arguments the fit reads are this call's own copy: a `with` parameter the call leaves
    // out is completed here by the default its declaration writes (rule ②), and the binding, the
    // fit and the condition all read the one completed list.
    UseSite site = inputSite;
    // A composite literal written at a position the call states is typed by that position
    // (design principles 5.1): the elements it wrote take the position's element type and the
    // element it computes is checked against that type. The graph builder builds the literal at
    // the parameter's type when the call names one declaration, and the literal has no type of
    // its own before that (a constant one is of its written elements' type, a computed one of
    // none), so the position is the type this fit reads it with.
    const auto writtenCompositeLiteral = [](const ArgView &arg) {
        if (arg.fromDefault || arg.node == nullptr) {
            return false;
        }
        if (arg.node->type() == gct::NodeKind::DATA) {
            return arg.node->data() != nullptr && arg.node->data()->type() != nullptr &&
                   camel::core::type::isComposite(arg.node->data()->type()->code());
        }
        return gct::computedCompositeLiteral(arg.node);
    };
    // An operator's written arguments can be untyped while the checker walks a generic or
    // lambda body: a receiver parameter (`y + 1`, `v * 2`) has no type until the call supplies
    // it, and the graph builder reads the call with the concrete types. Only an argument with no
    // type at all is left open: a `void` operand is the type the written form states for an
    // argument the call leaves out of an optional position (`__slice__`'s `end`), and the graph
    // builder asks the rule with the same `void` actual, so the rule reads it here as it reads
    // it there.
    if (site.kind == UseSiteKind::Operator || site.operatorSite) {
        const auto untyped = [](Type *type) { return type == nullptr; };
        for (const ArgView &arg : site.normArgs) {
            if (!arg.fromDefault && untyped(arg.type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
        }
        for (const ArgView &arg : site.withArgs) {
            if (!arg.fromDefault && untyped(arg.type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
        }
    }
    if (candidate.form == Candidate::Form::OperatorGroup ||
        (candidate.form == Candidate::Form::OperatorRule && site.kind != UseSiteKind::Operator &&
         !site.operatorSite)) {
        // A group reached by an ordinary call may take parameters the call leaves to a default
        // its declaration writes (`debug::print(5)`'s `place`, `error(kind)`'s `message`,
        // `slice(...)`'s `step`). A rule whose missing slots are all declared defaults is the
        // candidate the fit below completes; a short call whose missing slot has no declared
        // default, and a group with no default to fill, are not candidates of an ordinary call.
        // No candidate here stays undecided: the declaration states the defaults the call may
        // omit, and the fit below judges the call with them.
        if (candidate.form != Candidate::Form::OperatorRule) {
            return fit;
        }
        const FunctionType *asked = signatureOf(candidate);
        if (asked == nullptr) {
            return fit;
        }
        const size_t normCount = asked->normTypesCount();
        const size_t fixedNorm = asked->hasRest() && normCount > 0 ? normCount - 1 : normCount;
        const size_t withCount = asked->withTypesCount();
        const size_t fixedWith = asked->hasWithRest() && withCount > 0 ? withCount - 1 : withCount;
        const bool shortWith   = site.withArgs.size() < fixedWith;
        const bool shortNorm   = site.normArgs.size() < fixedNorm;
        if (!shortWith && !shortNorm) {
            return fit;
        }
        if (candidate.defaults == nullptr) {
            return fit;
        }
        for (size_t i = site.withArgs.size(); shortWith && i < fixedWith; ++i) {
            if (i >= candidate.defaults->with.size() ||
                candidate.defaults->with[i].expr == nullptr) {
                return fit;
            }
        }
        for (size_t i = site.normArgs.size(); shortNorm && i < fixedNorm; ++i) {
            if (i >= candidate.defaults->norm.size() ||
                candidate.defaults->norm[i].expr == nullptr) {
                return fit;
            }
        }
        // Every missing slot is a declared default: the fit below completes and judges the call.
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return fit;
    }
    // A generic call's `[]` argument (or a state that starts empty) carries no element type of
    // its own. It contributes no binding for T, and once T is bound by the other arguments it
    // takes the array position it is passed to, just as a literal does: that is the position's
    // element type, not a fact this argument states. A non-generic call keeps its entering rules.
    const auto untypedArrayFits = [&](Type *parameter, Type *actual) {
        return fit.generic && parameter != nullptr && actual != nullptr &&
               parameter->code() == TypeCode::Array && actual->code() == TypeCode::Array &&
               isUntypedArrayType(actual);
    };
    // A `var` argument is a variable cell; a parameter reads the value the cell holds
    // (`valueTypeOf`), as the rule resolvers and the builder's generic path do. Binding a
    // type variable to the cell instead (`T` = `int[3]&` for `commit(r: T&, v: T)`) makes the
    // ordinary position of the same call fail to match the same `T`.
    const auto valueOfArg    = [](const ArgView &arg) { return valueTypeOf(arg.type); };
    // Rule ③ at an array position (`sort(0..200000)` with `xs: T[]`): a range stands in as the
    // array of its element type while the variables are bound and the parameter is checked. The
    // range's value type and array type are the candidate source's, as the builder's are.
    // `rangesEnter` is the retry the selection step makes only after every candidate refused the
    // call as written: a Range in an array position enters the array only where no candidate
    // takes the Range itself (`map(r: Range)` is the direct reading beside the array form), or
    // every Range call with both forms would be ambiguous.
    Type *rangeValue       = env.candidates != nullptr ? env.candidates->rangeValueType() : nullptr;
    Type *rangeArray       = env.candidates != nullptr ? env.candidates->rangeArrayType() : nullptr;
    const auto rangeActual = [&](Type *parameter, Type *actual) -> Type * {
        return rangesEnter && rangeEntersArray(parameter, actual, rangeValue, rangeArray)
                   ? rangeArray
                   : actual;
    };
    const auto fitsParameter = [&](Type *parameter, Type *actual) {
        return (parameter != nullptr && parameter->assignableFrom(actual)) ||
               untypedArrayFits(parameter, actual);
    };
    const auto fitsArg = [&](Type *parameter, const ArgView &arg) {
        return fitsParameter(parameter, rangeActual(parameter, valueOfArg(arg)));
    };
    // The type relation is asked of the parameter the declaration's variables were substituted
    // into, while whether a Range enters is asked of the parameter as the declaration wrote it
    // (`rangeEntersArray`): a position written as a type variable (`fold`'s `initial: U`) is not an
    // array position, whatever type another argument binds `U` to, so the range does not enter it.
    const auto fitsWrittenArg = [&](Type *parameter, Type *written, const ArgView &arg) {
        return fitsParameter(parameter, rangeActual(written, valueOfArg(arg)));
    };
    const auto argumentForCheck = [&](Type *parameter, Type *actual) -> Type * {
        return untypedArrayFits(parameter, actual) ? parameter : actual;
    };
    // The position a written argument is checked at: the declaration's own parameter, with only
    // the type variables the call has written or this fit has bound before this argument. The
    // argument's own type is not substituted into its position (`f(300, xs)` with `T` read from
    // `xs`); a position still holding a variable states none. The fit records each argument once,
    // at the pass that checks it, so a later pass binding `T` does not rewrite an earlier
    // argument's position.
    const auto captureArgumentExpectation = [&](const ArgView &arg, Type *declared) {
        if (arg.node == nullptr) {
            return;
        }
        if (fit.argumentExpectations.contains(arg.node)) {
            return;
        }
        // A default is the declaration's value and takes no position. A lambda the position
        // completes is read against that position: when the declaration states it already it
        // is recorded here, and when it mentions a variable this pass has not bound the call
        // settles it later (fillArgumentExpectation). Recording "none" now would leave the
        // lambda without the function type its body is read against. A lambda that writes its
        // whole function type keeps the position its declaration states.
        if (arg.fromDefault) {
            fit.argumentExpectations.emplace(arg.node, nullptr);
            return;
        }
        Type *position = nullptr;
        if (declared != nullptr) {
            Type *substituted =
                containsTypeVar(declared) ? substituteTypeVars(declared, fit.bindings) : declared;
            if (isConcrete(substituted)) {
                position = substituted;
            }
        }
        if (deferredLambdaArgument(arg, env) && declared != nullptr && position == nullptr) {
            return;
        }
        fit.argumentExpectations.emplace(arg.node, position);
    };
    if (!explicitTypeArguments(site, candidate, env, fit, false)) {
        return fit;
    }
    const size_t withCount = signature->withTypesCount();
    const size_t normCount = signature->normTypesCount();
    const bool withPack    = signature->hasWithRest();
    const bool hasRest     = signature->hasRest();
    const size_t fixedWith = withPack && withCount > 0 ? withCount - 1 : withCount;
    // A signature may have both a `with` pack and an ordinary rest (`fill::<T, ...F>(template: T,
    // ...fields: ...F)`): each pack takes its own side's arguments, so an ordinary rest keeps
    // its last parameter out of the fixed count even when the `with` side also has a pack.
    const size_t fixedNorm = hasRest && normCount > 0 ? normCount - 1 : normCount;
    for (const ArgView &arg : site.normArgs) {
        if (arg.name.has_value() || (!arg.fromDefault && (arg.left || arg.missing))) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    for (const ArgView &arg : site.withArgs) {
        if (arg.name.has_value() || (!arg.fromDefault && (arg.left || arg.missing))) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    if (fit.generic) {
        fit.typeNames = typeParametersOf(candidate, signature);
    }
    std::vector<const ArgView *> orderedWith;
    bool withMissing = false;
    if (!mapWithArguments(signature, site, orderedWith, withMissing)) {
        return fit;
    }
    // Rule ② at a `with` parameter: a `with` parameter the call leaves out is completed by the
    // default its declaration writes, the declaration's own value taking its parameter's type;
    // the position is skipped in binding and is checked as the argument the default gives. A
    // position the declaration gives no default refuses the candidate: the argument list does
    // not take this overload. The same rule holds for a native declaration: the declaration is
    // the one statement of which slots a call may leave out, so a missing slot with no declared
    // default is a NoMatch, not an open candidate. Such a candidate reads its own `when` again
    // only after the arguments bind its variables, which is what the fit below does.
    std::vector<ArgView> completedWith;
    if (withMissing) {
        bool allDefaulted =
            candidate.defaults != nullptr && candidate.defaults->with.size() >= fixedWith;
        for (size_t i = 0; i < fixedWith && allDefaulted; ++i) {
            if (orderedWith[i] == nullptr && (i >= candidate.defaults->with.size() ||
                                              candidate.defaults->with[i].expr == nullptr)) {
                allDefaulted = false;
            }
        }
        if (!allDefaulted) {
            return fit;
        }
        completedWith.reserve(fixedWith);
        for (size_t i = 0; i < fixedWith; ++i) {
            if (orderedWith[i] != nullptr) {
                continue;
            }
            const gct::Tree::ParameterDefault &value = candidate.defaults->with[i];
            ArgView completed;
            completed.node = value.expr;
            completed.type = signature->withTypeAt(i);
            completed.literalData =
                value.expr != nullptr && value.expr->type() == gct::NodeKind::DATA;
            completed.value.known = completed.literalData;
            completed.value.data  = completed.literalData ? value.expr : nullptr;
            completed.value.value = completed.literalData ? value.expr->data() : nullptr;
            completed.fromDefault = true;
            completedWith.push_back(completed);
            orderedWith[i] = &completedWith.back();
            fit.defaultFills.push_back({true, static_cast<std::uint32_t>(i), value.expr});
        }
        withMissing = false;
    }
    // Rule ④ at an ordinary parameter: the default rule ② states for `with` holds for the
    // ordinary parameters as well (design principles 6.4: one rule for both lists). A native
    // declaration fills each missing ordinary slot it writes a default for; a missing slot it
    // writes no default for refuses the candidate (NoMatch, not undecided: the declaration is
    // the one statement of what a call may omit). A program rule's short call stays undecided
    // here, as it always was: a name whose program declarations the builder fits itself leaves
    // the ordinary default to the builder.
    const auto completeNormDefaults = [&]() -> bool {
        const bool nativeForm = candidate.native || candidate.nativeRule != nullptr;
        if (!nativeForm) {
            // A short call of a declaration the builder completes is left undecided only where
            // every missing fixed position actually writes a default. A missing required
            // position is the ordinary no-match, decided here.
            if (candidate.defaults != nullptr) {
                bool everyMissingDefaulted = candidate.defaults->norm.size() >= fixedNorm;
                for (size_t i = site.normArgs.size(); everyMissingDefaulted && i < fixedNorm; ++i) {
                    everyMissingDefaulted = candidate.defaults->norm[i].expr != nullptr;
                }
                if (everyMissingDefaulted) {
                    fit.state = Fit::State::Undecided;
                }
            }
            return false;
        }
        if (candidate.defaults == nullptr || candidate.defaults->norm.size() < fixedNorm) {
            return false;
        }
        for (size_t i = site.normArgs.size(); i < fixedNorm; ++i) {
            if (candidate.defaults->norm[i].expr == nullptr) {
                return false;
            }
        }
        for (size_t i = site.normArgs.size(); i < fixedNorm; ++i) {
            const gct::Tree::ParameterDefault &value = candidate.defaults->norm[i];
            ArgView completed;
            completed.node = value.expr;
            completed.type = signature->normTypeAt(i);
            completed.literalData =
                value.expr != nullptr && value.expr->type() == gct::NodeKind::DATA;
            completed.value.known = completed.literalData;
            completed.value.data  = completed.literalData ? value.expr : nullptr;
            completed.value.value = completed.literalData ? value.expr->data() : nullptr;
            completed.fromDefault = true;
            site.normArgs.push_back(completed);
            fit.defaultFills.push_back({false, static_cast<std::uint32_t>(i), value.expr});
        }
        return true;
    };
    if (!hasRest && !withPack) {
        if (site.normArgs.size() < normCount) {
            if (!completeNormDefaults()) {
                return fit;
            }
        } else if (site.normArgs.size() > normCount) {
            return fit;
        }
    } else {
        if (site.normArgs.size() < fixedNorm) {
            if (!(candidate.native || candidate.nativeRule != nullptr)) {
                // A program rule's rest call is the builder's to expand; a missing fixed slot
                // leaves it undecided, as it always was.
                fit.state = Fit::State::Undecided;
                return fit;
            }
            if (!completeNormDefaults()) {
                return fit;
            }
        }
        if (site.normArgs.size() > fixedNorm && withPack && !hasRest) {
            // With only a `with` rest the variable tail is the `with` pack; no extra ordinary
            // arguments. A signature with its own ordinary rest takes them there instead.
            return fit;
        }
    }
    // Bind the template's type variables from the argument types before checking the signature.
    // A default-completed argument takes its declaration's parameter type and does not take part
    // in inference: its type is the pattern, not an argument type the call wrote.
    if (fit.generic && site.explicitTypes.types.empty()) {
        // A written literal or composite argument takes its type from the position it enters; it
        // must not decide a template variable another argument already fixes (`append<4.0>(xs)`
        // with `xs: f32[]` is `T = f32`, and the literal enters that type). Arguments whose type
        // the call wrote bind the variables first; a written form then binds only what is still
        // free, and a conflict with an existing binding leaves the binding to the fit check.
        // The written form is the node itself: a literal, including a composite literal whose
        // elements are computed. A known value does not make an argument written: a name a `let`
        // bound to a constant, or a `constas` parameter forwarded by name, is a value of its type.
        const auto writtenForm = [&](const ArgView &arg) {
            return arg.literalData ||
                   (arg.node != nullptr && (arg.node->type() == gct::NodeKind::DATA ||
                                            gct::computedCompositeLiteral(arg.node)));
        };
        // Rule ① at a variable that occurs at an unnamed-struct position and at a named one: it
        // takes the named type. An argument whose value is an unnamed struct (`{ w: Tensor,
        // b: Tensor }`, the shape a `tree_map` result has) binds after the arguments whose type
        // is a named one: `update(opt, qd, g, t)` with `params: P` and `state: AdamState<P>`
        // binds `P = Tensors` from `t` and not from the written-out form. The written forms
        // (literals) bind after both: `append<4.0>(xs)` keeps `T = f32` from `xs`.
        const auto unnamedStructArgument = [](const ArgView &arg) {
            Type *actual = valueTypeOf(arg.type);
            return actual != nullptr && actual->code() == TypeCode::Struct &&
                   !static_cast<const camel::core::type::StructType *>(actual)->named();
        };
        for (int pass = 0; pass < 4; ++pass) {
            const bool writtenPass = pass >= 2;
            const bool unnamedPass = pass == 1 || pass == 3;
            if (writtenPass && site.expected != nullptr && isConcrete(site.expected) &&
                signature->hasExitType()) {
                // The position the call stands at solves a variable its result names, before a
                // literal written for it takes its default type: the same reading the instance
                // builder states (a `T?` position determines the payload `T`). A signature whose
                // own exit is already tagged keeps the whole position: the form is the call's.
                Type *exit     = signature->exitType();
                Type *position = asTagged(exit) == nullptr
                                     ? camel::core::type::determinedByPosition(site.expected)
                                     : site.expected;
                if (position != nullptr) {
                    unifyTypeVars(exit, position, fit.bindings);
                }
            }
            const auto bindOne = [&](const ArgView &arg, Type *pattern) {
                if (arg.fromDefault || pattern == nullptr || !containsTypeVar(pattern)) {
                    return true;
                }
                if (writtenForm(arg) != writtenPass || unnamedStructArgument(arg) != unnamedPass) {
                    return true;
                }
                if (camel::core::type::containsTypeCall(pattern)) {
                    // A parameter written through a type function of a variable (`fold`'s
                    // `FoldItem<T>`) cannot be matched until that variable is bound by the
                    // other positions; the variables it states beside the type function
                    // (`f`'s `acc: U`) bind from the argument here, as a call binds the `with`
                    // positions in the declaration's order: a later position written as the
                    // same variable (`initial: U`) is then read as the type the function's
                    // own parameter gives, not as the type of the value written at it. The
                    // expanded signature is checked after the other positions have bound
                    // their variables.
                    Type *actual = rangeActual(pattern, valueOfArg(arg));
                    if (isConcrete(actual)) {
                        bindTypeVars(pattern, actual, fit.bindings);
                    }
                    return true;
                }
                const auto before = fit.bindings;
                if (!bindTypeVars(pattern, rangeActual(pattern, valueOfArg(arg)), fit.bindings)) {
                    if (writtenPass) {
                        fit.bindings = before;
                        return true;
                    }
                    return false;
                }
                return true;
            };
            for (size_t i = 0; i < fixedWith; ++i) {
                const ArgView &arg = *orderedWith[i];
                if (arg.fromDefault || (writtenForm(arg) == writtenPass &&
                                        unnamedStructArgument(arg) == unnamedPass)) {
                    captureArgumentExpectation(arg, signature->withTypeAt(i));
                }
                if (!arg.fromDefault && !isConcrete(arg.type)) {
                    if (deferredLambdaArgument(arg, env)) {
                        continue;
                    }
                    if (!openTypeArgument(arg) &&
                        !camel::core::type::containsGraphHandle(arg.type)) {
                        fit.state = Fit::State::Undecided;
                        return fit;
                    }
                }
                if (signature->withIsConstasAt(i) || !bindOne(arg, signature->withTypeAt(i))) {
                    if (!signature->withIsConstasAt(i)) {
                        if (openTypeArgument(arg)) {
                            fit.bindings.clear();
                            fit.state = Fit::State::Undecided;
                            return fit;
                        }
                        return fit;
                    }
                }
            }
            for (size_t i = 0; i < fixedNorm; ++i) {
                const ArgView &arg = site.normArgs[i];
                if (arg.fromDefault || (writtenForm(arg) == writtenPass &&
                                        unnamedStructArgument(arg) == unnamedPass)) {
                    captureArgumentExpectation(arg, signature->normTypeAt(i));
                }
                if (!arg.fromDefault && !isConcrete(arg.type)) {
                    if (deferredLambdaArgument(arg, env)) {
                        continue;
                    }
                    if (!openTypeArgument(arg) &&
                        !camel::core::type::containsGraphHandle(arg.type)) {
                        fit.state = Fit::State::Undecided;
                        return fit;
                    }
                }
                if (signature->normIsConstasAt(i) || !bindOne(arg, signature->normTypeAt(i))) {
                    if (!signature->normIsConstasAt(i)) {
                        if (openTypeArgument(arg)) {
                            fit.bindings.clear();
                            fit.state = Fit::State::Undecided;
                            return fit;
                        }
                        return fit;
                    }
                }
            }
            // A `with` parameter written through a type function of a variable (`fold`'s
            // `FoldItem<T>`) waits for the ordinary arguments to bind that variable. Now they
            // have: bind the other variables the function type still states (`accumulator: U`),
            // so the initial value and the selected signature are read against the type the
            // function's own parameter types give, not against the initial value alone. The
            // type function itself is then expanded and checked by the signature check.
            for (size_t i = 0; i < fixedWith; ++i) {
                const ArgView &arg = *orderedWith[i];
                Type *pattern      = signature->withTypeAt(i);
                if (arg.fromDefault || pattern == nullptr ||
                    !camel::core::type::containsTypeCall(pattern) ||
                    deferredLambdaArgument(arg, env) || openTypeArgument(arg)) {
                    continue;
                }
                bindTypeVars(pattern, valueOfArg(arg), fit.bindings);
            }
            // A type variable that only appears where the argument is a handle does not bind
            // through `bindTypeVars` (a handle determines no type parameter, design principles
            // 7.9), while the instance builder's unification reads the same argument and solves
            // it (`unifyTypeVars` step 2). Fill only variables left open, and only from values
            // that carry a type of their own: a literal takes the position it is written at.
            const auto unifyUnbound = [&](const ArgView &arg, Type *pattern) {
                if (arg.fromDefault || arg.literalData || pattern == nullptr) {
                    return;
                }
                Type *actual = rangeActual(pattern, valueOfArg(arg));
                if (actual == nullptr) {
                    return;
                }
                if (camel::core::type::containsTypeVar(actual)) {
                    if (camel::core::type::containsGraphHandle(actual)) {
                        bindHandleTypeVars(pattern, actual, fit.bindings);
                    }
                    return;
                }
                unifyTypeVars(pattern, actual, fit.bindings);
            };
            for (size_t i = 0; i < fixedWith; ++i) {
                unifyUnbound(*orderedWith[i], signature->withTypeAt(i));
            }
            for (size_t i = 0; i < fixedNorm; ++i) {
                unifyUnbound(site.normArgs[i], signature->normTypeAt(i));
            }
        }
        // A type pack variable takes the pack of the arguments past the fixed positions. The
        // ordinary rest's pack is read from the ordinary arguments, whichever side also carries
        // a `with` pack.
        if (Type *pack = signature->restPack()) {
            const std::vector<ArgView> &packArgs = hasRest ? site.normArgs : site.withArgs;
            const size_t packStart               = hasRest ? fixedNorm : fixedWith;
            type_vec_t packTypes;
            for (size_t i = packStart; i < packArgs.size(); ++i) {
                if (!isConcrete(packArgs[i].type)) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
                packTypes.push_back(packArgs[i].type);
            }
            fit.bindings.emplace_back(
                static_cast<camel::core::type::TypeVarType *>(pack)->name(),
                camel::core::type::TypeCallType::makePack(packTypes));
        }
    }
    // A candidate that binds no variable (and an explicitly instantiated one) has no pass that
    // reads its arguments one by one; record the declaration's positions now. A generic candidate
    // without written type arguments has already recorded each argument at its own pass: what is
    // still missing is a default, or a position the declaration could not make concrete before
    // this argument. A default takes none; a position the declaration could not make concrete
    // before the argument does not get bindings settled later. A lambda the position completes
    // is the exception: it has no function type of its own until the position fills it, so the
    // call's final bindings are the ones that settle its position.
    const auto fillArgumentExpectation = [&](const ArgView &arg, Type *declared, bool useBindings) {
        if (arg.node == nullptr || fit.argumentExpectations.contains(arg.node)) {
            return;
        }
        if (arg.fromDefault) {
            fit.argumentExpectations.emplace(arg.node, nullptr);
            return;
        }
        const bool deferred = deferredLambdaArgument(arg, env);
        Type *position      = nullptr;
        if (declared != nullptr) {
            Type *substituted = (useBindings || deferred) && containsTypeVar(declared)
                                    ? substituteTypeVars(declared, fit.bindings)
                                    : declared;
            if (isConcrete(substituted)) {
                position = substituted;
            }
        }
        fit.argumentExpectations.emplace(arg.node, position);
    };
    const bool fillWithBindings = !fit.generic || !site.explicitTypes.types.empty();
    for (size_t i = 0; i < fixedWith; ++i) {
        fillArgumentExpectation(*orderedWith[i], signature->withTypeAt(i), fillWithBindings);
    }
    for (size_t i = 0; i < fixedNorm; ++i) {
        fillArgumentExpectation(site.normArgs[i], signature->normTypeAt(i), fillWithBindings);
    }
    for (size_t i = fixedWith; i < site.withArgs.size(); ++i) {
        captureArgumentExpectation(site.withArgs[i], nullptr);
    }
    for (size_t i = fixedNorm; i < site.normArgs.size(); ++i) {
        captureArgumentExpectation(site.normArgs[i], nullptr);
    }
    for (size_t i = 0; i < fixedWith; ++i) {
        const ArgView &arg = *orderedWith[i];
        if (!arg.fromDefault && !isConcrete(arg.type) && !deferredLambdaArgument(arg, env) &&
            !openTypeArgument(arg) && !fitsArg(signature->withTypeAt(i), arg)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    for (size_t i = 0; i < fixedNorm; ++i) {
        const ArgView &arg = site.normArgs[i];
        if (positionsArguments && writtenCompositeLiteral(arg) &&
            writtenCompositeTakesPosition(arg, signature->normTypeAt(i), env)) {
            // The call's one declaration gives the literal its type: the position is the type it
            // is written for, so it is not left open for the builder to type.
            Type *written = signature->normTypeAt(i);
            if (written != nullptr && camel::core::type::isComposite(written->code())) {
                continue;
            }
        }
        if (!arg.fromDefault && !isConcrete(arg.type) && !deferredLambdaArgument(arg, env) &&
            !openTypeArgument(arg) && !fitsArg(signature->normTypeAt(i), arg)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    if (hasRest || withPack) {
        const auto checkPack = [&](const std::vector<ArgView> &packArgs, size_t packStart) {
            for (size_t i = packStart; i < packArgs.size(); ++i) {
                if (!isConcrete(packArgs[i].type)) {
                    fit.state = Fit::State::Undecided;
                    return false;
                }
            }
            return true;
        };
        if (hasRest && !checkPack(site.normArgs, fixedNorm)) {
            return fit;
        }
        if (withPack && !checkPack(site.withArgs, fixedWith)) {
            return fit;
        }
    }
    FunctionType *resolved = signature;
    if (fit.generic) {
        resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved == nullptr) {
            return fit;
        }
        // A parameter type written with a type function (`fold`'s `FoldItem<T>`) is the type the
        // bound arguments make it; the same expansion the graph builder applies when it
        // instantiates the call states it here, so the fit checks the real parameter.
        Type *expanded = camel::core::type::expandTypePacks(resolved);
        if (expanded == nullptr || expanded->code() != TypeCode::Function) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        resolved = static_cast<FunctionType *>(expanded);
    }
    if (!parameterTypesConcrete(resolved)) {
        // A parameter type that still names a type function whose argument is an open variable of
        // the generic body this call stands in (`fold`'s `FoldItem<T>` inside `sum::<T>`) is not
        // the checker's uncertainty: every type variable this call can fix is bound, and the
        // instance builder resolves the function once the body's variables have their types.
        const bool hasOpenWithValue = std::ranges::any_of(orderedWith, [&](const ArgView *arg) {
            return deferredLambdaArgument(*arg, env) || openTypeArgument(*arg);
        });
        std::vector<std::string> withVars;
        for (size_t i = 0; i < resolved->withTypesCount(); ++i) {
            camel::core::type::collectTypeVars(resolved->withTypeAt(i), withVars);
        }
        // A deferred lambda argument whose exit the call's result reads (`timed(func (x: int) { ...
        // }, x)`, the lambda written with no exit clause): its type is the position's function
        // type, and the result type variable is the lambda's own exit, which the selected call
        // settles when the lambda's body is walked. The entry is decided by the candidate's
        // parameters, as the builder's generic fit decided it; the body's exit is not known before
        // it is walked.
        std::vector<std::string> lambdaExitVars;
        for (size_t i = 0; i < fixedNorm && i < site.normArgs.size(); ++i) {
            const ArgView &arg        = site.normArgs[i];
            const FunctionType *value = asFunction(arg.type);
            const bool openResult =
                deferredLambdaArgument(arg, env) || (value != nullptr && !value->hasExitType());
            if (!openResult) {
                continue;
            }
            if (const FunctionType *position = asFunction(resolved->normTypeAt(i));
                position != nullptr && position->hasExitType() && position->exitType() != nullptr) {
                camel::core::type::collectTypeVars(position->exitType(), lambdaExitVars);
            }
        }
        bool awaitInstance = camel::core::type::containsTypeCall(resolved) || hasOpenWithValue ||
                             !lambdaExitVars.empty();
        for (const std::string &name : fit.typeNames) {
            if (findTypeBinding(fit.bindings, name) != nullptr) {
                continue;
            }
            // A variable only the not-yet-built `with` values can bind (the accumulator of
            // `fold` whose initial value is an un-walked `T(0)`) is bound in the builder when it
            // types those values; the checker still decides the entry by its condition. The same
            // holds for the exit a deferred lambda's body settles.
            const bool inWith = hasOpenWithValue &&
                                std::find(withVars.begin(), withVars.end(), name) != withVars.end();
            const bool inLambdaExit =
                std::find(lambdaExitVars.begin(), lambdaExitVars.end(), name) !=
                lambdaExitVars.end();
            if (!inWith && !inLambdaExit) {
                awaitInstance = false;
                break;
            }
        }
        if (!awaitInstance) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    if ((hasRest || withPack)) {
        // A rest call is expanded by the builder, so its fixed arguments are checked here; the
        // pack arguments are checked by their own element type when one is written. Entering is
        // the caller's stage (a rest pack enters at its element type only in the builder), so a
        // written pack element may enter here.
        for (size_t i = 0; i < fixedWith; ++i) {
            const ArgView &arg = *orderedWith[i];
            if (arg.fromDefault) {
                continue;
            }
            if (deferredLambdaArgument(arg, env)) {
                continue;
            }
            Type *parameter = resolved->withTypeAt(i);
            if (resolved->withIsConstasAt(i)) {
                if (!knownConstas(arg)) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (openTypeArgument(arg)) {
                continue;
            }
            if (!fitsWrittenArg(parameter, signature->withTypeAt(i), arg)) {
                return fit;
            }
        }
        for (size_t i = 0; i < fixedNorm; ++i) {
            const ArgView &arg = site.normArgs[i];
            if (arg.fromDefault || deferredLambdaArgument(arg, env) || openTypeArgument(arg)) {
                continue;
            }
            Type *parameter = resolved->normTypeAt(i);
            if (resolved->normIsConstasAt(i)) {
                if (!knownConstas(arg)) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (!fitsWrittenArg(parameter, signature->normTypeAt(i), arg)) {
                return fit;
            }
        }
        if (withPack) {
            Type *element = resolved->withRestType();
            for (size_t i = fixedWith; element != nullptr && i < site.withArgs.size(); ++i) {
                const ArgView &arg = site.withArgs[i];
                if (arg.fromDefault || deferredLambdaArgument(arg, env)) {
                    continue;
                }
                if (!fitsWrittenArg(element, signature->withRestType(), arg) &&
                    !argumentFitsParameter(element, arg, env, true)) {
                    return fit;
                }
            }
        }
    } else if (resolved->hasConstas()) {
        for (size_t i = 0; i < withCount; ++i) {
            const ArgView &arg = *orderedWith[i];
            if (arg.fromDefault || deferredLambdaArgument(arg, env) || openTypeArgument(arg)) {
                continue;
            }
            Type *parameter = resolved->withTypeAt(i);
            if (resolved->withIsConstasAt(i)) {
                if (!knownConstas(arg)) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (!fitsWrittenArg(parameter, signature->withTypeAt(i), arg) &&
                !valueFitsParameter(parameter, arg.type)) {
                return fit;
            }
        }
        for (size_t i = 0; i < normCount; ++i) {
            const ArgView &arg = site.normArgs[i];
            if (arg.fromDefault || deferredLambdaArgument(arg, env) || openTypeArgument(arg)) {
                continue;
            }
            Type *parameter = resolved->normTypeAt(i);
            if (resolved->normIsConstasAt(i)) {
                if (!knownConstas(arg)) {
                    fit.state = Fit::State::Undecided;
                    return fit;
                }
            }
            if (!fitsWrittenArg(parameter, signature->normTypeAt(i), arg) &&
                !valueFitsParameter(parameter, arg.type)) {
                return fit;
            }
        }
    } else {
        // An ordinary argument whose type this stage has not stated (`print(len(1..4))`, the
        // `len` call being one the operator rules leave undecided) fits no parameter yet:
        // comparing it as the parameter's type made a fixed-arity candidate applicable and let
        // it win over the generic one the builder can still resolve from its own argument
        // types. The record stays undecided and the builder's own reading answers the call.
        // A composite literal at a position the call's one declaration states takes the
        // parameter's type (design principles 5.1) only where the build gives it that type: a
        // literal the position does not take keeps the type its own elements give it, and the
        // candidate fits it as that type or not at all.
        const auto atPosition = [&](size_t i) {
            Type *parameter = resolved->normTypeAt(i);
            return positionsArguments && writtenCompositeLiteral(site.normArgs[i]) &&
                   parameter != nullptr && camel::core::type::isComposite(parameter->code()) &&
                   writtenCompositeTakesPosition(site.normArgs[i], parameter, env);
        };
        for (size_t i = 0; i < normCount; ++i) {
            const ArgView &arg = site.normArgs[i];
            if (!arg.fromDefault && arg.type == nullptr && !deferredLambdaArgument(arg, env) &&
                !atPosition(i) && !soleCandidate) {
                fit.bindings.clear();
                fit.state = Fit::State::Undecided;
                return fit;
            }
        }
        // An untyped lambda argument has no written type: the position's function type fills its
        // parameter types (design principles 5.9), so a candidate whose fit needs that fill is a
        // fit by entering, not a written one -- two overloads take such a call as ambiguous and
        // the lambda's parameter is reported.
        bool deferredLambda = false;
        type_vec_t withActual;
        withActual.reserve(withCount);
        for (const ArgView *arg : orderedWith) {
            const size_t index = withActual.size();
            Type *parameter    = resolved->withTypeAt(index);
            Type *given        = argumentMatchType(*arg, parameter, env);
            if (deferredLambdaArgument(*arg, env)) {
                deferredLambda = true;
            }
            if (arg->fromDefault && given != nullptr) {
                // A completed default was created with the declaration's parameter type, the
                // template's variables unbound: the position's type is what the call bound them to.
                if (Type *bound = camel::core::type::substituteTypeVars(given, fit.bindings);
                    bound != nullptr) {
                    given = bound;
                }
            }
            withActual.push_back(argumentForCheck(
                parameter,
                arg->fromDefault ? given : rangeActual(signature->withTypeAt(index), given)));
        }
        type_vec_t actual;
        actual.reserve(normCount);
        for (size_t i = 0; i < normCount; ++i) {
            Type *parameter = resolved->normTypeAt(i);
            if (deferredLambdaArgument(site.normArgs[i], env)) {
                deferredLambda = true;
            }
            actual.push_back(argumentForCheck(
                parameter,
                rangeActual(
                    signature->normTypeAt(i),
                    atPosition(i) ? parameter
                                  : argumentMatchType(site.normArgs[i], parameter, env))));
        }
        if (!StaticFuncTypeResolver(resolved).resolve(withActual, actual).has_value()) {
            // The builder tries the call a second time with the arguments that enter their
            // parameter: a value into a `T?`/`T!` position (the one relation, `entersImplicitly`,
            // design principles 7.1), a literal at the parameter's numeric type, a composite
            // literal at the stated array, an array at a stream position. The type relation
            // above sees none of those, so a candidate that only fits after entering is still a
            // candidate here. Only the written evidence enters beyond `entersImplicitly`
            // (`valueFitsParameter` alone would admit a variable of another numeric type, which
            // the language refuses).
            const auto enters = [&](Type *parameter, Type *written, const ArgView &arg) {
                if (arg.fromDefault) {
                    return true;
                }
                Type *actual = rangeActual(written, arg.type);
                // A value a tagged position takes by its form enters it as well: a nullable
                // parameter takes the value itself and a `null` written for it (design principles
                // 3.7, 7.2). The written evidence below states the numeric and composite
                // entrance; the form of the parameter states the tagged one.
                if (parameter->assignableFrom(actual) ||
                    camel::core::type::entersImplicitly(parameter, actual)) {
                    return true;
                }
                const gct::EnteringEvidence evidence = enteringEvidenceFor(arg, env);
                if (evidence.literalValue) {
                    if (const std::optional<literal::Value> value = evidence.literalValue();
                        value.has_value() && literal::kindEnters(*value, parameter)) {
                        return true;
                    }
                }
                return evidence.compositeEnters && evidence.compositeEnters(parameter, arg.type);
            };
            bool entered = true;
            for (size_t i = 0; i < withCount && entered; ++i) {
                Type *parameter = resolved->withTypeAt(i);
                if (deferredLambdaArgument(*orderedWith[i], env)) {
                    FunctionType *filled =
                        deferredLambdaMatchType(*orderedWith[i], asFunction(parameter));
                    if (filled == nullptr) {
                        continue;
                    }
                    ArgView effective = *orderedWith[i];
                    effective.type    = filled;
                    entered           = enters(parameter, signature->withTypeAt(i), effective);
                } else {
                    entered = enters(parameter, signature->withTypeAt(i), *orderedWith[i]);
                }
            }
            // A group rule's ordinary arguments reach its resolver as written, with one entrance
            // the rule and the builder both state: after the declaration's type variables are
            // bound from the written arguments (`state::set::<T>(r: T&, v: T)` binds `T` to the
            // reference's content `int?`), a value enters the `T?`/`T!` position the parameter
            // then names. A call that states a declaration's type variable itself (its `::<...>`
            // or the position's expected type) states the parameter the literal enters there
            // (`full::<f32>([2], 0.0)`, `let x: f32[2] = full([2], 0.0)`): the variable is not
            // the rule's own concrete parameter, so the entrance does not let a literal choose a
            // rule (`f32(0)`, an int literal among `itof`'s overloads). Numeric and composite
            // entrances are still not admitted where the rule writes the parameter itself: an
            // int literal must not choose `itof`, and the rule's own argument reading decides
            // them. The group's rules are matched as written, whatever name the call reached them
            // by (`f32(0)`, `slice<...>(xs)`, a written operator), except for those entrances.
            const bool operatorRuleSite =
                (site.kind == UseSiteKind::Operator || site.operatorSite) &&
                (candidate.form == Candidate::Form::OperatorRule ||
                 candidate.form == Candidate::Form::OperatorGroup);
            for (size_t i = 0; i < normCount && entered; ++i) {
                Type *parameter = resolved->normTypeAt(i);
                if (deferredLambdaArgument(site.normArgs[i], env)) {
                    FunctionType *filled =
                        deferredLambdaMatchType(site.normArgs[i], asFunction(parameter));
                    if (filled == nullptr) {
                        continue;
                    }
                    ArgView effective = site.normArgs[i];
                    effective.type    = filled;
                    if (operatorRuleSite) {
                        entered = parameter != nullptr && parameter->assignableFrom(effective.type);
                    } else {
                        entered = enters(parameter, signature->normTypeAt(i), effective);
                    }
                } else if (operatorRuleSite) {
                    Type *written = site.normArgs[i].type;
                    entered = parameter != nullptr && written != nullptr &&
                              (parameter->assignableFrom(written) ||
                               (asTagged(parameter) != nullptr && asTagged(written) == nullptr &&
                                camel::core::type::entersImplicitly(parameter, written)));
                    Type *declared = signature->normTypeAt(i);
                    if (!entered && declared != nullptr && declared != parameter &&
                        declared->code() == camel::core::type::TypeCode::TypeVar) {
                        // The call states the declaration's type variable at this position: a
                        // literal written there enters the parameter type the call bound it to
                        // (`full::<f32>([2], 0.0)`). A name bound to a constant is a value of its
                        // own type -- the builder's literal folder does not fold it -- so `T`
                        // refuses it as the declaration says (`full::<f32>([2], v)` of a `float`).
                        const ArgView &arg = site.normArgs[i];
                        if (arg.node != nullptr && arg.node->type() == gct::NodeKind::DATA &&
                            arg.literalData) {
                            const gct::EnteringEvidence evidence =
                                enteringEvidenceFor(arg, env, true);
                            if (evidence.literalValue) {
                                const std::optional<literal::Value> value = evidence.literalValue();
                                entered =
                                    value.has_value() && literal::kindEnters(*value, parameter);
                            }
                        }
                    }
                } else {
                    entered = enters(parameter, signature->normTypeAt(i), site.normArgs[i]);
                }
            }
            if (!entered) {
                // An array argument with an open rank or an open extent is the builder's
                // shape-aware fit to answer; the written fit leaves that call undecided.
                const auto openArray = [&]() {
                    for (size_t i = 0; i < withCount; ++i) {
                        if (!orderedWith[i]->fromDefault &&
                            openArrayArgument(resolved->withTypeAt(i), *orderedWith[i])) {
                            return true;
                        }
                    }
                    for (size_t i = 0; i < normCount; ++i) {
                        if (!site.normArgs[i].fromDefault &&
                            openArrayArgument(resolved->normTypeAt(i), site.normArgs[i])) {
                            return true;
                        }
                    }
                    return false;
                };
                if (openArray()) {
                    fit.state = Fit::State::Undecided;
                }
                return fit;
            }
            fit.enteredOnly = true;
        }
        if (deferredLambda) {
            fit.enteredOnly = true;
        }
    }
    // A bounded function position (`pure`, `uses only [...]`) takes a value whose body writes
    // what the bound allows. The written fit compared the value's own clause, which is open for a
    // name or a lambda until its body is read: a value whose body provably writes what the
    // position does not allow is no candidate for it, and one whose body cannot be read to the
    // end leaves the candidate to the builder's fit. The builder measures the same body when it
    // builds the argument, so the two readings of the declaration agree.
    for (size_t i = 0; i < orderedWith.size(); ++i) {
        const ArgView *arg = orderedWith[i];
        if (arg == nullptr || arg->fromDefault) {
            continue;
        }
        const FunctionValueFit verdict =
            functionValueFitsPosition(resolved->withTypeAt(i), *arg, env);
        if (verdict == FunctionValueFit::Conforms) {
            continue;
        }
        fit.bindings.clear();
        if (verdict == FunctionValueFit::Undecided) {
            fit.state = Fit::State::Undecided;
        }
        return fit;
    }
    // A rest parameter's pack arguments are the builder's to expand (`fitCall` above checks the
    // fixed prefix only), so a call can carry fewer ordinary arguments than the signature names:
    // the arguments written are the ones this reads.
    for (size_t i = 0; i < normCount && i < site.normArgs.size(); ++i) {
        const ArgView &arg = site.normArgs[i];
        if (arg.fromDefault) {
            continue;
        }
        const FunctionValueFit verdict =
            functionValueFitsPosition(resolved->normTypeAt(i), arg, env);
        if (verdict == FunctionValueFit::Conforms) {
            continue;
        }
        fit.bindings.clear();
        if (verdict == FunctionValueFit::Undecided) {
            fit.state = Fit::State::Undecided;
        }
        return fit;
    }
    const OracleAnswer answer = checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == OracleAnswer::Fails) {
        return fit;
    }
    if (answer == OracleAnswer::Unknown) {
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

/// The compile-time slot of a literal argument, in the type the rule is asked with. The builder
/// hands a rule the constant slot of every literal (`staticArgOf`); a rule such as `tensor`'s
/// arithmetic reads it to tell a literal scalar from a value whose type is its own, so a rule
/// asked without the slots refuses a call the builder accepts (`(bool[] === x) * 1.0`). A value
/// that is not a scalar literal has no slot here: its argument stays statics-free, as it does
/// when a pass builds the call.
std::optional<slot_t> staticSlotOf(const ConstValue &value, Type *type) {
    if (!value.known || value.value == nullptr || type == nullptr) {
        return std::nullopt;
    }
    std::optional<double> number;
    std::optional<int64_t> integer;
    std::optional<bool> boolean;
    if (const auto d = std::dynamic_pointer_cast<camel::core::data::DoubleData>(value.value)) {
        number  = d->data();
        integer = static_cast<int64_t>(d->data());
    } else if (
        const auto f = std::dynamic_pointer_cast<camel::core::data::FloatData>(value.value)) {
        number  = static_cast<double>(f->data());
        integer = static_cast<int64_t>(f->data());
    } else if (const auto i = std::dynamic_pointer_cast<camel::core::data::IntData>(value.value)) {
        integer = i->data();
        number  = static_cast<double>(i->data());
    } else if (const auto l = std::dynamic_pointer_cast<camel::core::data::LongData>(value.value)) {
        integer = l->data();
        number  = static_cast<double>(l->data());
    } else if (
        const auto u = std::dynamic_pointer_cast<camel::core::data::UInt32Data>(value.value)) {
        integer = static_cast<int64_t>(u->data());
        number  = static_cast<double>(u->data());
    } else if (
        const auto u = std::dynamic_pointer_cast<camel::core::data::UInt64Data>(value.value)) {
        integer = static_cast<int64_t>(u->data());
        number  = static_cast<double>(u->data());
    } else if (const auto b = std::dynamic_pointer_cast<camel::core::data::BoolData>(value.value)) {
        boolean = b->data();
        integer = b->data() ? 1 : 0;
        number  = b->data() ? 1.0 : 0.0;
    } else {
        return std::nullopt;
    }
    switch (type->code()) {
    case TypeCode::Float32:
        return number ? std::optional<slot_t>(std::bit_cast<uint32_t>(static_cast<float>(*number)))
                      : std::nullopt;
    case TypeCode::Float64:
        return number ? std::optional<slot_t>(std::bit_cast<uint64_t>(*number)) : std::nullopt;
    case TypeCode::Int32:
        return integer
                   ? std::optional<slot_t>(static_cast<uint32_t>(static_cast<int32_t>(*integer)))
                   : std::nullopt;
    case TypeCode::Int64:
        return integer ? std::optional<slot_t>(static_cast<uint64_t>(*integer)) : std::nullopt;
    case TypeCode::UInt32:
        return integer ? std::optional<slot_t>(static_cast<uint32_t>(*integer)) : std::nullopt;
    case TypeCode::UInt64:
        return integer ? std::optional<slot_t>(static_cast<uint64_t>(*integer)) : std::nullopt;
    case TypeCode::Bool:
        return boolean ? std::optional<slot_t>(*boolean ? 1u : 0u)
                       : (integer ? std::optional<slot_t>(*integer != 0 ? 1u : 0u) : std::nullopt);
    default:
        return std::nullopt;
    }
}

/// The compile-time facts of one written argument: a scalar's slot, or the elements of an array
/// written in place (`reshape<[2, 3]>(x)`: the rule's inference reads the target's extents).
camel::core::type::StaticArg staticArgOf(const ConstValue &value, Type *type) {
    camel::core::type::StaticArg arg;
    if (const std::optional<slot_t> slot = staticSlotOf(value, type); slot.has_value()) {
        arg.value = *slot;
    }
    const camel::core::type::ArrayType *arrayType =
        type != nullptr ? camel::core::type::asArrayType(type) : nullptr;
    if (arrayType == nullptr || value.value == nullptr) {
        return arg;
    }
    const auto array = std::dynamic_pointer_cast<camel::core::data::ArrayData>(value.value);
    if (array == nullptr) {
        return arg;
    }
    Type *elemType = arrayType->elemType();
    std::vector<std::optional<slot_t>> elements(array->raw().size());
    for (size_t i = 0; i < elements.size(); ++i) {
        const auto &element = array->raw()[i];
        if (!element || elemType == nullptr || element->type() != elemType) {
            continue;
        }
        if (const auto l = std::dynamic_pointer_cast<camel::core::data::LongData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(l->data());
        } else if (const auto n = std::dynamic_pointer_cast<camel::core::data::IntData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(n->data());
        } else if (
            const auto d = std::dynamic_pointer_cast<camel::core::data::DoubleData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(d->data());
        } else if (
            const auto f = std::dynamic_pointer_cast<camel::core::data::FloatData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(f->data());
        } else if (const auto b = std::dynamic_pointer_cast<camel::core::data::BoolData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(b->data());
        }
    }
    arg.elements = std::move(elements);
    return arg;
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
    const auto *resolver =
        static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
    // A rule whose own layer computes its signature (no fixed one) cannot be judged by the
    // written signature alone: the written form can accept a type the rule itself refuses
    // (`operator ==::<T>` is written over one `T` but takes only arrays, tuples and structs of
    // comparable parts). Ask the rule itself with the concrete arguments; no answer means the
    // arguments are not concrete enough to ask, or a rule with no written signature has no answer
    // at a position that states no type and names no refusal. `std::nullopt` is "not askable",
    // false "refused".
    const auto askRuleResolver =
        [&](Fit &target,
            const Fit *written  = nullptr,
            bool enterArguments = true,
            std::vector<gct::TypedTree::ResolutionRecord::FilledDefault> *fillsOut =
                nullptr) -> std::optional<bool> {
        // The declaration's written defaults complete the call before its rule is asked (the
        // same rule ② and ④ the fit above applies): a native declaration fills each missing slot
        // it writes a default for, and refuses the candidate where it writes none -- the
        // declaration is the one statement of what a call may omit. A program rule's short call
        // is still the builder's to answer here, so it stays undecided.
        UseSite askedSite = site;
        if (candidate.native || candidate.nativeRule != nullptr || candidate.defaults != nullptr) {
            const FunctionType *asked =
                candidate.signature != nullptr ? candidate.signature : signatureOf(candidate);
            if (asked != nullptr) {
                const size_t withCount = asked->withTypesCount();
                const size_t normCount = asked->normTypesCount();
                const size_t fixedWith =
                    asked->hasWithRest() && withCount > 0 ? withCount - 1 : withCount;
                const size_t fixedNorm =
                    asked->hasRest() && normCount > 0 ? normCount - 1 : normCount;
                const bool shortWith = askedSite.withArgs.size() < fixedWith;
                const bool shortNorm = askedSite.normArgs.size() < fixedNorm;
                if (shortWith || shortNorm) {
                    if (!(candidate.native || candidate.nativeRule != nullptr)) {
                        return std::nullopt;
                    }
                    if (candidate.defaults == nullptr) {
                        return false;
                    }
                    if (candidate.defaults->with.size() != asked->withTypesCount() ||
                        candidate.defaults->norm.size() != asked->normTypesCount()) {
                        // A rule's signature can fold its declaration's `with` parameters into its
                        // ordinary list (`slice`'s rules: `slice<0, 1, 3>(xs)` is asked as
                        // `(xs, 0, 1, 3)`), so the written default table names other slots than
                        // this signature's. The declaration's defaults cannot fill a slot this
                        // signature asks for: leave the short call to the builder, which reads
                        // the rule's own arguments and defaults, as it did before.
                        return std::nullopt;
                    }
                    for (size_t i = askedSite.withArgs.size(); shortWith && i < fixedWith; ++i) {
                        if (i >= candidate.defaults->with.size() ||
                            candidate.defaults->with[i].expr == nullptr) {
                            return false;
                        }
                    }
                    for (size_t i = askedSite.normArgs.size(); shortNorm && i < fixedNorm; ++i) {
                        if (i >= candidate.defaults->norm.size() ||
                            candidate.defaults->norm[i].expr == nullptr) {
                            return false;
                        }
                    }
                    // The default's value is asked at its parameter's declared type, the type
                    // the fit above gave the completed argument.
                    for (size_t i = askedSite.normArgs.size(); i < fixedNorm; ++i) {
                        ArgView completed;
                        completed.node        = candidate.defaults->norm[i].expr;
                        completed.type        = asked->normTypeAt(i);
                        completed.fromDefault = true;
                        askedSite.normArgs.push_back(completed);
                        if (fillsOut != nullptr) {
                            fillsOut->push_back(
                                {false,
                                 static_cast<std::uint32_t>(i),
                                 candidate.defaults->norm[i].expr});
                        }
                    }
                    for (size_t i = askedSite.withArgs.size(); i < fixedWith; ++i) {
                        ArgView completed;
                        completed.node        = candidate.defaults->with[i].expr;
                        completed.type        = asked->withTypeAt(i);
                        completed.fromDefault = true;
                        askedSite.withArgs.push_back(completed);
                        if (fillsOut != nullptr) {
                            fillsOut->push_back(
                                {true,
                                 static_cast<std::uint32_t>(i),
                                 candidate.defaults->with[i].expr});
                        }
                    }
                }
            } else if (candidate.defaults != nullptr) {
                // A native resolver that computes its signature has no written parameter list
                // here, so the declaration's own default table is the only statement of which
                // arguments the call may leave out (`error(kind)`'s message). The rule is still
                // asked with the written call; a slot the rule would fill stays its question.
                for (size_t i = site.withArgs.size(); i < candidate.defaults->with.size(); ++i) {
                    if (candidate.defaults->with[i].expr != nullptr) {
                        return std::nullopt;
                    }
                }
                for (size_t i = site.normArgs.size(); i < candidate.defaults->norm.size(); ++i) {
                    if (candidate.defaults->norm[i].expr != nullptr) {
                        return std::nullopt;
                    }
                }
            }
        }
        // A `void` argument is the type the written form states for an argument the call leaves
        // out of an optional position (`__slice__`'s `end`): the graph builder asks the same rule
        // with the same `void` actual (`Builder`'s operator group path passes the call's argument
        // types straight to `resolve`), so the rule reads it here as it reads it there.
        for (const ArgView &arg : askedSite.normArgs) {
            if (arg.name.has_value() || arg.left || arg.missing || !isConcrete(arg.type)) {
                return std::nullopt;
            }
        }
        for (const ArgView &arg : askedSite.withArgs) {
            if (arg.name.has_value() || arg.left || arg.missing || !isConcrete(arg.type)) {
                return std::nullopt;
            }
        }
        // The rule is asked with the types the call wrote first. A rule that takes the call as
        // written answers it with those types, and the record then holds the written types:
        // `slice` reads its constant bounds as the `int` they are written as, so the graph keeps
        // the value the call wrote instead of entering it. Only a rule that refuses the written
        // types is asked with the entered instance: a written signature that fit after an
        // argument entered its parameter -- a value into a `T?`/`T!` position, a literal into the
        // parameter's numeric type, a composite literal into the stated array -- enters each such
        // position to the parameter type and reads that position's constant in the type it
        // entered (`append<4.0>(xs: f32[])` is asked as `(f32[], f32)`, the call the builder's
        // literal retry makes, not as `(f32[], float)`, which the rule rightly refuses). The
        // instance the record holds states which positions entered: the ones whose parameter type
        // the written type is not assignable to. The graph builder asks no rule of its own for a
        // selected rule; it builds the call with the instance the record holds, and the call's
        // own argument conversion enters a value the parameter takes by its form.
        FunctionType *writtenResolved = nullptr;
        if (written != nullptr && signatureOf(candidate) != nullptr) {
            writtenResolved = substituteFunctionType(signatureOf(candidate), written->bindings);
        }
        const auto enteredType = [&](const ArgView &arg, Type *parameter) -> Type * {
            if (!enterArguments || parameter == nullptr || arg.type == nullptr ||
                parameter->assignableFrom(arg.type)) {
                return arg.type;
            }
            // The same entrance the call fit reads (design principles 7.1): a `T?`/`T!` parameter
            // takes the value it wraps, as an ordinary argument and as a `with` argument alike.
            if (camel::core::type::entersImplicitly(parameter, arg.type)) {
                return parameter;
            }
            const gct::EnteringEvidence evidence = enteringEvidenceFor(arg, env);
            if (evidence.literalValue) {
                if (const std::optional<literal::Value> value = evidence.literalValue();
                    value.has_value() && literal::kindEnters(*value, parameter)) {
                    return parameter;
                }
            }
            if (evidence.compositeEnters && evidence.compositeEnters(parameter, arg.type)) {
                return parameter;
            }
            return arg.type;
        };
        type_vec_t explicitTypes;
        for (Type *written : askedSite.explicitTypes.types) {
            Type *resolved =
                env.types != nullptr ? env.types->resolveType(written, askedSite.callee) : written;
            if (!isConcrete(resolved)) {
                return std::nullopt;
            }
            explicitTypes.push_back(resolved);
        }
        // The rule reads the constant arguments the builder reads: without their slots a rule
        // such as `tensor:multiply` sees `1.0` as a value whose type is its own and refuses a
        // call the builder accepts. Each slot is read in the type the rule is asked with: a
        // literal that entered an `f32` position has an `f32` slot, as the builder's literal
        // retry makes it, and a value that entered a `T?`/`T!` position has the tagged word the
        // position reads (`enteredStaticArg`, the builder's own conversion). The `with`
        // arguments' compile-time values follow the ordinary ones, the order the builder's call
        // statics use: a native operator's result inference reads its axis and `keepdims` there
        // (`sum<axis, true>` keeps the operand's extents).
        const auto resolveWith = [&](bool enter,
                                     type_vec_t &withActual,
                                     type_vec_t &normActual,
                                     std::vector<camel::core::type::StaticArg> &statics) {
            withActual.clear();
            normActual.clear();
            statics.clear();
            withActual.reserve(askedSite.withArgs.size());
            for (size_t i = 0; i < askedSite.withArgs.size(); ++i) {
                Type *parameter =
                    writtenResolved != nullptr && i < writtenResolved->withTypesCount()
                        ? writtenResolved->withTypeAt(i)
                        : nullptr;
                withActual.push_back(
                    enter ? enteredType(askedSite.withArgs[i], parameter)
                          : askedSite.withArgs[i].type);
            }
            normActual.reserve(askedSite.normArgs.size());
            for (size_t i = 0; i < askedSite.normArgs.size(); ++i) {
                Type *parameter =
                    writtenResolved != nullptr && i < writtenResolved->normTypesCount()
                        ? writtenResolved->normTypeAt(i)
                        : nullptr;
                normActual.push_back(
                    enter ? enteredType(askedSite.normArgs[i], parameter)
                          : askedSite.normArgs[i].type);
            }
            statics.reserve(askedSite.normArgs.size() + askedSite.withArgs.size());
            for (size_t i = 0; i < askedSite.normArgs.size(); ++i) {
                Type *written = askedSite.normArgs[i].type;
                Type *asked   = i < normActual.size() ? normActual[i] : written;
                statics.push_back(
                    gct::enteredStaticArg(
                        staticArgOf(askedSite.normArgs[i].value, written),
                        written,
                        asked));
            }
            for (size_t i = 0; i < askedSite.withArgs.size(); ++i) {
                Type *written = askedSite.withArgs[i].type;
                Type *asked   = i < withActual.size() ? withActual[i] : written;
                statics.push_back(
                    gct::enteredStaticArg(
                        staticArgOf(askedSite.withArgs[i].value, written),
                        written,
                        asked));
            }
            // The written fit states the declaration's variables: where it bound them, the
            // call's instance is that fit's, and the position states the result only when the
            // fit left its variables open (`full([2], 3.0)` at a `float[2]` position binds no
            // variable from the literal; `let a: f32[2] = full([2], v)` of a `float` binds
            // `T = float` and its result is not the position's `f32[2]`).
            Type *expectedForResolver = askedSite.expected;
            if (written != nullptr && signatureOf(candidate) != nullptr) {
                if (FunctionType *instance =
                        substituteFunctionType(signatureOf(candidate), written->bindings);
                    instance != nullptr && instance->hasExitType()) {
                    const auto *exit = camel::core::type::asArrayType(instance->exitType());
                    if (exit != nullptr && exit->elemType() != nullptr &&
                        exit->elemType()->code() != camel::core::type::TypeCode::TypeVar) {
                        expectedForResolver = instance->exitType();
                    }
                }
            }
            return resolver->resolveForCall(
                explicitTypes,
                expectedForResolver,
                withActual,
                normActual,
                statics);
        };
        type_vec_t withActual;
        type_vec_t normActual;
        std::vector<camel::core::type::StaticArg> statics;
        // The written types first: the rule takes the call as written, or it does not.
        auto resolved = resolveWith(false, withActual, normActual, statics);
        if (!resolved.has_value() || *resolved == nullptr) {
            // The written types were refused; the entered instance is asked instead.
            auto entered = resolveWith(true, withActual, normActual, statics);
            if (!entered.has_value() || *entered == nullptr) {
                // A rule with no written signature that does not answer the call here and names
                // no refusal for these arguments has not refused it: its result can depend on
                // what the position states (a tensor dtype the call names or the position gives),
                // which the checker holds only where the position states a type. At a position
                // that states none, that call is undecided, not a no-match; the builder asks the
                // rule again with the position type it has there.
                if (candidate.signature == nullptr && askedSite.expected == nullptr &&
                    !resolver
                         ->explainCallRejection(
                             explicitTypes,
                             askedSite.expected,
                             withActual,
                             normActual,
                             statics)
                         .has_value()) {
                    return std::nullopt;
                }
                return false;
            }
            resolved = std::move(entered);
        }
        target.nativeSignature = *resolved;
        target.nativeResult    = (*resolved)->hasExitType() ? (*resolved)->exitType() : nullptr;
        return true;
    };
    if (signatureOf(candidate) != nullptr) {
        Fit bySignature = fitCall(site, candidate, env);
        if (bySignature.conditionFailed || bySignature.conditionUnknown) {
            // The written signature fit and the rule's `when` decided the call; a resolver that
            // would refuse the concrete arguments after the condition already failed must not
            // turn the unmet condition into a plain no-match (`edit d from 5`).
            return bySignature;
        }
        // A subscript rule writes its receiver as an array of the element; a receiver of open
        // rank leaves that written form undecided because the shape is the builder's to fit.
        // The read's element type is not: the rule states it, so let the resolver below ask the
        // rule and record the result the builder would get for the same call. Every other fit
        // that is not No keeps its written answer.
        const bool askRuleForSubscript =
            bySignature.state == Fit::State::Undecided && site.subscriptRead;
        if (bySignature.state != Fit::State::No && !askRuleForSubscript) {
            if (bySignature.state == Fit::State::Yes && candidate.genericTemplate) {
                // The written form binds a generic rule's variables; whether the rule itself
                // takes these concrete arguments is the rule's answer, and a rule that refuses
                // them is not a candidate even when its written form fits.
                const std::optional<bool> accepted = askRuleResolver(bySignature, &bySignature);
                if (accepted.has_value() && !*accepted) {
                    return Fit{};
                }
            }
            return bySignature;
        }
        // A native rule's declared signature can still carry the type variables its resolver
        // computes from the actual arguments (`ones::<T>(shape: int[]) => T[...]`, `sum`). The
        // ordinary signature match does not bind those as a generic call's; the resolver below
        // answers with the concrete signature when it can, and a condition it cannot read
        // leaves the candidate undecided rather than rejected.
    }
    Fit fit;
    if (candidate.decorated || !site.explicitTypes.withTypes.empty()) {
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
    for (size_t i = 0; i < site.explicitTypes.types.size(); ++i) {
        if (statedTypeArgument(env, site.explicitTypes.types[i], explicitTypeWrittenAt(site, i)) ==
            nullptr) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
    }
    const std::optional<bool> accepted = askRuleResolver(fit, nullptr, true, &fit.defaultFills);
    if (!accepted.has_value()) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (!*accepted) {
        return fit;
    }
    const OracleAnswer answer = checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == OracleAnswer::Fails) {
        return fit;
    }
    if (answer == OracleAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

// The builder's partialApplicationOf builds the value a bound `with` expression stands for:
// the remaining `with` parameters, then every ordinary parameter, with the callee's exit type
// and a resource signature whose bound parameters became captures. A value the position fills
// from the declaration's defaults keeps fewer parameters still: the `with` ones it binds and the
// ones the type states, and the ordinary ones the type states.
FunctionType *partialResultType(
    FunctionType *resolved, size_t bound, size_t keptWith = static_cast<size_t>(-1),
    size_t keptNorm = static_cast<size_t>(-1)) {
    if (resolved == nullptr || !resolved->hasExitType()) {
        return nullptr;
    }
    const size_t withCount = resolved->withTypesCount();
    const size_t normCount = resolved->normTypesCount();
    if (keptWith == static_cast<size_t>(-1)) {
        keptWith = withCount - bound;
    }
    if (keptNorm == static_cast<size_t>(-1)) {
        keptNorm = normCount;
    }
    if (keptWith > withCount - bound || keptNorm > normCount) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.setExitType(resolved->exitType());
    const auto nameAt = [&](size_t argIndex, const char *prefix, size_t i) {
        return argIndex < resolved->argNamesCount() && !resolved->argNameAt(argIndex).empty()
                   ? std::string(resolved->argNameAt(argIndex))
                   : std::format("{}{}", prefix, i);
    };
    for (size_t i = bound; i < bound + keptWith; ++i) {
        factory.addWithArg(
            nameAt(i, "__w", i),
            resolved->withTypeAt(i),
            false,
            resolved->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < keptNorm; ++i) {
        factory.addNormArg(
            nameAt(withCount + i, "__n", i),
            resolved->normTypeAt(i),
            resolved->normIsVarAt(i));
    }
    const sem::ResourceSignature &sig = resolved->resources();
    if (sig.mode == sem::ResourceSignature::Mode::Concrete) {
        bool expressible                = sig.captures.empty();
        sem::ResourceSignature remapped = sig;
        remapped.params.clear();
        for (const auto &use : sig.params) {
            if (use.index < bound) {
                expressible = false;
                break;
            }
            sem::ResourceSignature::ParamUse moved = use;
            if (use.index < withCount) {
                if (use.index >= bound + keptWith) {
                    expressible = false;
                    break;
                }
                moved.index = static_cast<uint8_t>(use.index - bound);
            } else {
                moved.index = static_cast<uint8_t>(keptWith + (use.index - withCount));
            }
            remapped.params.push_back(std::move(moved));
        }
        if (expressible) {
            factory.setResources(remapped);
        }
    }
    return factory.build();
}

bool partialExpectedMatches(FunctionType *resolved, size_t bound, FunctionType *expected) {
    if (resolved == nullptr || expected == nullptr || !expected->hasExitType()) {
        return false;
    }
    if (resolved->withTypesCount() - bound != expected->withTypesCount() ||
        resolved->normTypesCount() != expected->normTypesCount()) {
        return false;
    }
    for (size_t i = 0; i < expected->withTypesCount(); ++i) {
        if (!resolved->withTypeAt(bound + i)->equals(expected->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < expected->normTypesCount(); ++i) {
        if (!resolved->normTypeAt(i)->equals(expected->normTypeAt(i))) {
            return false;
        }
    }
    return true;
}

// A value made by binding `with` arguments: `f<w>`. It is a function value, not a call: no `when`
// condition is asked, no default is filled (the function value carries what it was given), and a
// generic name is excluded unless the expression explicitly instantiated it. Exact bound types are
// tried before entering ones; the expected function type, when the position gives one, settles the
// candidate as it does for the builder.
Fit fitPartial(
    const UseSite &site, const Candidate &candidate, const ResolveEnv &env, bool entering) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    if (candidate.decorated || candidate.form == Candidate::Form::OperatorGroup) {
        return fit;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return fit;
    }
    if (candidate.form == Candidate::Form::OperatorRule && !signature->hasExitType()) {
        return fit;
    }
    FunctionType *resolved = signature;
    bool genericWithValue  = false;
    if (fit.generic) {
        // A generic name with no explicit type application stands for a function value only when
        // the position gives its type variables: here, a concrete function type with every `with`
        // parameter already bound by the value. The variables are read from the signature left
        // after those bindings, and the selected declaration stays a template for the builder,
        // which instantiates it from this record and then binds the same `with` arguments as the
        // ordinary partial application the value is.
        if (site.explicitTypes.types.empty()) {
            if (site.explicitTypes.named || !site.explicitTypes.withTypes.empty()) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            const size_t boundWith = site.withArgs.size();
            if (signature->hasWithRest() || signature->withTypesCount() == 0 ||
                boundWith != signature->withTypesCount() || site.expected == nullptr ||
                !isConcrete(site.expected)) {
                return fit;
            }
            FunctionType *expected = asFunction(site.expected);
            if (expected == nullptr || !expected->hasExitType() || expected->hasRest() ||
                expected->hasWithRest()) {
                return fit;
            }
            FunctionType *remaining = functionTypeAfterBoundWith(signature, boundWith);
            if (remaining == nullptr || remaining->withTypesCount() != 0) {
                return fit;
            }
            fit.typeNames = typeParametersOf(candidate, signature);
            if (!bindTypeVars(remaining, expected, fit.bindings) &&
                !bindTypeVarsForFilledPosition(signature, boundWith, expected, fit.bindings)) {
                return fit;
            }
            resolved = substituteFunctionType(signature, fit.bindings);
            if (resolved == nullptr || containsTypeVar(resolved)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            genericWithValue = true;
        } else {
            if (!explicitTypeArguments(site, candidate, env, fit, true)) {
                return fit;
            }
            resolved = substituteFunctionType(signature, fit.bindings);
            if (resolved == nullptr || containsTypeVar(resolved)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            // The explicit application produced one function value with no open type variables;
            // it is not a pending generic value.
            fit.generic = false;
        }
    } else if (
        !site.explicitTypes.types.empty() || site.explicitTypes.named ||
        !site.explicitTypes.withTypes.empty()) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (resolved->hasRest() || resolved->hasWithRest()) {
        // The builder's partial application does not build a rest function value; a rest value's
        // binding is left for the stage that can state it.
        fit.state = Fit::State::Undecided;
        return fit;
    }
    if (site.normArgs.size() != 0) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    const size_t bound = site.withArgs.size();
    if (resolved->withTypesCount() < bound) {
        return fit;
    }
    const bool namedBound =
        std::any_of(site.withArgs.begin(), site.withArgs.end(), [](const ArgView &arg) {
            return arg.name.has_value();
        });
    if (namedBound && genericWithValue) {
        // A generic template value may bind its `with` parameters by name (generics 5.2); when
        // the position fixes the type variables and every `with` parameter is written, the
        // template is specialized to an ordinary function value. The names choose the parameter
        // while it is still a template; the ordinary partial application the builder makes from
        // the instance sees only positional bindings.
        std::vector<const ArgView *> orderedWith;
        bool missingWith = false;
        if (!mapWithArguments(resolved, site, orderedWith, missingWith) || missingWith) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        for (size_t i = 0; i < resolved->withTypesCount(); ++i) {
            const ArgView *arg = orderedWith[i];
            if (arg == nullptr || arg->left || arg->missing || !isConcrete(arg->type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            if (!argumentFitsParameter(resolved->withTypeAt(i), *arg, env, entering, false)) {
                return fit;
            }
        }
    } else {
        for (size_t i = 0; i < bound; ++i) {
            const ArgView &arg = site.withArgs[i];
            if (arg.name.has_value()) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            if (arg.left || arg.missing || !isConcrete(arg.type)) {
                fit.state = Fit::State::Undecided;
                return fit;
            }
            // A `var` context parameter still chooses by its type; the graph builder refuses the
            // binding of one as its own rule (`VarContextParameterCannotBeBound`), and that report
            // names the argument and the parameter it was handed to.
            if (!argumentFitsParameter(resolved->withTypeAt(i), arg, env, entering, false)) {
                return fit;
            }
        }
    }
    FunctionType *expected = nullptr;
    if (site.expected != nullptr) {
        if (!isConcrete(site.expected)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        expected = asFunction(site.expected);
        if (expected == nullptr || !expected->hasExitType() || expected->hasRest() ||
            expected->hasWithRest()) {
            if (expected != nullptr) {
                fit.state = Fit::State::Undecided;
            }
            return fit;
        }
        if (!partialExpectedMatches(resolved, bound, expected) && !functionTypeFillsDefaults(
                                                                      resolved,
                                                                      bound,
                                                                      expected,
                                                                      candidate.defaults,
                                                                      fit.defaultFills,
                                                                      &fit.fillRefusal)) {
            return fit;
        }
    }
    // A value the position fills keeps the parameters the position states; a `with` binding
    // whose type states every remaining parameter keeps them all.
    FunctionType *result = expected != nullptr && !fit.defaultFills.empty()
                               ? partialResultType(
                                     resolved,
                                     bound,
                                     expected->withTypesCount(),
                                     expected->normTypesCount())
                               : partialResultType(resolved, bound);
    if (result == nullptr || containsTypeVar(result)) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.partialResult = result;
    fit.state         = Fit::State::Yes;
    return fit;
}

Fit fitValue(
    const UseSite &site, const Candidate &candidate, const ResolveEnv &env, bool partialEntering) {
    Fit fit;
    fit.generic = candidate.isGeneric();
    // A value made by binding `with` arguments is a partial application; an ordinary function
    // value has no `with` arguments. Both carry `with` arguments only through the WITH node.
    if (!site.withArgs.empty() && site.normArgs.empty()) {
        return fitPartial(site, candidate, env, partialEntering);
    }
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
            fit.bindings.clear();
            if (!bindTypeVarsForFilledPosition(signature, 0, expected, fit.bindings)) {
                return fit;
            }
        }
        FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved == nullptr || containsTypeVar(resolved)) {
            fit.state = Fit::State::Undecided;
            return fit;
        }
        if (candidate.templateDecl != nullptr &&
            camel::compile::isResourceGenericTemplate(*candidate.templateDecl)) {
            // A resource-generic function value takes the callback resources of the position it
            // enters. The binding name is the one the direct call fills, so the builder specializes
            // the same instance from a stored or passed value.
            FunctionType *filled =
                camel::core::type::fillOpenResourceParameters(resolved, expected);
            if (filled != resolved) {
                const size_t count = resolved->withTypesCount() + resolved->normTypesCount();
                for (size_t i = 0; i < count; ++i) {
                    const size_t withCount = resolved->withTypesCount();
                    Type *before           = i < withCount ? resolved->withTypeAt(i)
                                                           : resolved->normTypeAt(i - withCount);
                    Type *after =
                        i < withCount ? filled->withTypeAt(i) : filled->normTypeAt(i - withCount);
                    if (before == after) {
                        continue;
                    }
                    const std::string name(resolved->argNameAt(i));
                    if (!name.empty()) {
                        fit.bindings.emplace_back("$resources:" + name, after);
                    }
                }
                resolved = filled;
            }
        }
        if (!exactFunctionType(resolved, expected) && !functionTypeFillsDefaults(
                                                          resolved,
                                                          0,
                                                          expected,
                                                          candidate.defaults,
                                                          fit.defaultFills,
                                                          &fit.fillRefusal)) {
            return fit;
        }
    } else if (
        !exactFunctionType(signature, expected) && !functionTypeFillsDefaults(
                                                       signature,
                                                       0,
                                                       expected,
                                                       candidate.defaults,
                                                       fit.defaultFills,
                                                       &fit.fillRefusal)) {
        return fit;
    }
    const OracleAnswer answer = checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == OracleAnswer::Fails) {
        return fit;
    }
    if (answer == OracleAnswer::Unknown) {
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
    if (signature->hasRest() || signature->hasWithRest()) {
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
    const OracleAnswer answer = checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == OracleAnswer::Fails) {
        return fit;
    }
    if (answer == OracleAnswer::Unknown) {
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
        Type *resolved =
            statedTypeArgument(env, site.explicitTypes.types[i], explicitTypeWrittenAt(site, i));
        if (resolved == nullptr) {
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
    const OracleAnswer answer = checkWhen(candidate, env, knownFor(candidate, fit, site, env), fit);
    if (answer == OracleAnswer::Fails) {
        return fit;
    }
    if (answer == OracleAnswer::Unknown) {
        fit.state = Fit::State::Undecided;
        return fit;
    }
    fit.state = Fit::State::Yes;
    return fit;
}

bool resultTypeKnown(
    const UseSite &site, const Candidate &candidate, const Fit &fit, const ResolveEnv &env) {
    if (typeStageStated(fit.nativeResult)) {
        return true;
    }
    if (typeStageStated(fit.partialResult)) {
        return true;
    }
    if (fit.nativeSignature != nullptr && fit.nativeSignature->hasExitType() &&
        typeStageStated(fit.nativeSignature->exitType())) {
        return true;
    }
    FunctionType *signature = signatureOf(candidate);
    if (signature == nullptr) {
        return false;
    }
    FunctionType *resolved =
        fit.generic ? substituteFunctionType(signature, fit.bindings) : signature;
    if (site.kind == UseSiteKind::ExplicitTypeApplication) {
        return resolved != nullptr && typeStageStated(resolved);
    }
    if (site.kind == UseSiteKind::Value) {
        return resolved != nullptr && typeStageStated(resolved);
    }
    if (resolved != nullptr && resolved->hasExitType() && typeStageStated(resolved->exitType())) {
        return true;
    }
    if (env.exitTypeOf != nullptr && typeStageStated(env.exitTypeOf(env.exitContext, candidate))) {
        return true;
    }
    return false;
}

Type *selectedResultType(
    const UseSite &site, const Candidate &candidate, const Fit &fit, const ResolveEnv &env) {
    const gct::Node *binding = ruleBindingFunctionOf(candidate.node);
    if (binding != nullptr && fit.partialResult != nullptr &&
        fit.partialResult->withTypesCount() == 0 && fit.partialResult->normTypesCount() == 0) {
        // The use leaves no parameter: the value is the rule (`ruleBindingValueType`), not a
        // function value of no parameters. A use that leaves one states nothing here.
        Type *rule = ruleBindingValueType(binding, fit.partialResult);
        return rule != nullptr && typeStageStated(rule) ? rule : nullptr;
    }
    if (typeStageStated(fit.partialResult)) {
        return fit.partialResult;
    }
    if (site.kind == UseSiteKind::Value) {
        if (typeStageStated(site.expected)) {
            return site.expected;
        }
        FunctionType *value = signatureOf(candidate);
        if (fit.generic) {
            value = substituteFunctionType(value, fit.bindings);
        }
        return typeStageStated(value) ? value : nullptr;
    }
    if (typeStageStated(fit.nativeResult)) {
        return fit.nativeResult;
    }
    if (fit.nativeSignature != nullptr && fit.nativeSignature->hasExitType() &&
        typeStageStated(fit.nativeSignature->exitType())) {
        return fit.nativeSignature->exitType();
    }
    FunctionType *signature = signatureOf(candidate);
    if (site.kind == UseSiteKind::ExplicitTypeApplication) {
        FunctionType *resolved =
            fit.generic ? substituteFunctionType(signature, fit.bindings) : signature;
        return resolved != nullptr && typeStageStated(resolved) ? resolved : nullptr;
    }
    if (fit.generic) {
        FunctionType *resolved = substituteFunctionType(signature, fit.bindings);
        if (resolved != nullptr && resolved->hasExitType() &&
            typeStageStated(resolved->exitType())) {
            return resolved->exitType();
        }
        return nullptr;
    }
    if (env.exitTypeOf != nullptr) {
        Type *exit = env.exitTypeOf(env.exitContext, candidate);
        if (typeStageStated(exit)) {
            return exit;
        }
    }
    if (signature != nullptr && signature->hasExitType() &&
        typeStageStated(signature->exitType())) {
        return signature->exitType();
    }
    return nullptr;
}

gct::EnteringEvidence
enteringEvidenceFor(const ArgView &arg, const ResolveEnv &env, bool writtenLiteralsOnly) {
    gct::EnteringEvidence evidence;
    // A name bound to a literal is still a value of its own type; the builder's literal folder
    // does not fold it. A partial application's `with` argument is written elsewhere and keeps
    // that reading: only a written literal enters, not a name any constant binding answers for.
    const bool literalEvidence =
        arg.value.known && arg.value.data != nullptr && (!writtenLiteralsOnly || arg.literalData);
    if (literalEvidence && env.tree != nullptr) {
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
    const size_t withCount   = signature->withTypesCount();
    const bool withPack      = signature->hasWithRest();
    const size_t fixedWith   = withPack && withCount > 0 ? withCount - 1 : withCount;
    const size_t enteredWith = std::min(site.withArgs.size(), fixedWith);
    for (size_t i = 0; i < enteredWith; ++i) {
        ArgView &arg = enteredSite.withArgs[i];
        if (arg.fromDefault) {
            // A completed default already has its parameter's type.
            continue;
        }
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
    const size_t normCount = signature->normTypesCount();
    const bool hasRest     = signature->hasRest();
    const size_t fixedNorm   = hasRest && normCount > 0 ? normCount - 1 : normCount;
    const size_t enteredNorm = std::min(site.normArgs.size(), fixedNorm);
    for (size_t i = 0; i < enteredNorm; ++i) {
        ArgView &arg = enteredSite.normArgs[i];
        if (arg.fromDefault) {
            continue;
        }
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
        if (arg.literalData && arg.value.known && arg.value.data != nullptr &&
            env.tree != nullptr) {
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

// The form entrance of an operator call: a parameter that writes `T?` / `T!` states the form its
// payload enters, from the signatures of the operator group's rules. A position that wrote a
// constant keeps the type it wrote, as it does in the builder.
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

// A rule written `with <tile: int> rule tile_scale(x: T)` is a function of its `with` parameters
// (`Node::ruleBinding`): a use of its name as a value binds or defaults them and is the call that
// gives the `Rule`. The name table keeps the rule's DECL, which does not carry the mark; the FUNC
// the DECL declares does, and is found the way the graph builder finds it (`isRuleSideNode`): by
// name and stated type among the module's functions. The checker's name type and the resolver's
// use type both read this one function and the one value type below, so the two cannot disagree
// about which function a rule's name is or what type its value has.
const gct::Node *ruleBindingFunctionOf(const gct::Node *node) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->type() == gct::NodeKind::FUNC) {
        return node->ruleBinding() ? node : nullptr;
    }
    if (node->type() != gct::NodeKind::DECL || node->size() == 0 || node->at(0) == nullptr) {
        return nullptr;
    }
    const gct::Tree *tree = gct::Tree::of(node);
    if (tree == nullptr || tree->root() == nullptr) {
        return nullptr;
    }
    const Type *declared = node->at(0)->dataType();
    for (size_t i = 0; i < tree->root()->size(); ++i) {
        const gct::node_ptr_t child = tree->root()->at(i);
        if (child == nullptr || child->type() != gct::NodeKind::FUNC || !child->ruleBinding() ||
            child->name() != node->name() || child->size() == 0 || child->at(0) == nullptr) {
            continue;
        }
        Type *signature = child->at(0)->dataType();
        // The declaration's type node is a copy of the function's, and two copies of one
        // signature are one signature; their printed text is not the identity (a copy can print
        // its parameter names where the other does not).
        if (declared == nullptr || signature == nullptr || declared == signature ||
            signature->equals(const_cast<Type *>(declared))) {
            return child;
        }
    }
    return nullptr;
}

/// A function type with the same ordinary parameters, result and resource clause and no `with`
/// parameter: the type a rule binding's function has once its `with` parameters are completed.
/// Null when the signature has a pack or a `constas` parameter, which a rule value does not
/// carry, or when what is left is not concrete.
FunctionType *functionTypeWithoutWith(const FunctionType *source) {
    if (source == nullptr || source->hasRest() || source->hasConstas() || source->hasWithRest()) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.setHasCompileInfo(source->hasArgNames());
    factory.setResources(source->resources());
    if (source->hasExitType()) {
        factory.setExitType(source->exitType());
    }
    const size_t withCount = source->withTypesCount();
    for (size_t i = 0; i < source->normTypesCount(); ++i) {
        const size_t index = withCount + i;
        const std::string name =
            index < source->argNamesCount() ? std::string(source->argNameAt(index)) : std::string();
        factory.addNormArg(name, source->normTypeAt(i), source->normIsVarAt(i));
    }
    FunctionType *built = factory.build();
    return built != nullptr && isConcrete(built) ? built : nullptr;
}

/// The type of the value a rule binding answers. A rule whose `with` parameters are all given or
/// defaulted is the rule the completed call gives: the exit type of the binding function, not a
/// function value of no parameters (design principles 7.5). `signature` is the binding
/// function's signature with its `with` parameters present (the declaration's; the tree's
/// defaults fill them), or with none left (the resolver's fit, which bound them from the use).
/// Null when a parameter is left, a `with` parameter has no default, or `func` is not a rule
/// binding's function.
Type *ruleBindingValueType(const gct::Node *func, const FunctionType *signature) {
    if (func == nullptr || func->type() != gct::NodeKind::FUNC || !func->ruleBinding() ||
        signature == nullptr) {
        return nullptr;
    }
    if (signature->withTypesCount() != 0) {
        const gct::Tree *owner = gct::Tree::of(func);
        const gct::Tree::ParameterDefaults *defaults =
            owner != nullptr ? owner->parameterDefaultsOf(func) : nullptr;
        if (defaults == nullptr || defaults->with.size() < signature->withTypesCount()) {
            return nullptr;
        }
        // Rule ② of the checker's selection step: the `with` parameter the declaration gives
        // a default is completed by it, so the position is not one the value leaves open.
        for (size_t i = 0; i < signature->withTypesCount(); ++i) {
            if (defaults->with[i].expr == nullptr) {
                return nullptr;
            }
        }
        signature = functionTypeWithoutWith(signature);
        if (signature == nullptr) {
            return nullptr;
        }
    }
    if (signature->normTypesCount() != 0 || !signature->hasExitType()) {
        return nullptr;
    }
    Type *rule = signature->exitType();
    return isConcrete(rule) ? rule : nullptr;
}

/// A type this stage can state. This is `isConcrete` except that a handle's own unresolved value
/// type is part of the handle, not an open inference: a call whose result is `Node[][]` states
/// that result even though the element handle's value type is not written at the call. Without
/// it, a call used as another call's argument (`flatten(gs->map<nodes>)`) is handed on without a
/// type, and the outer call cannot choose the overload the checker already could. The checker uses
/// the same rule to record a value whose type names a handle, so a callback written by name keeps
/// its declared function type when the call around it reads it.
bool typeStageStated(Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (isConcrete(type)) {
        return true;
    }
    if (camel::core::type::containsTypeVar(type)) {
        return false;
    }
    return camel::core::type::containsGraphHandle(type);
}

/// The argument's type as the graph reads it: a function value whose declaration wrote no
/// resource clause carries the clause its own body reaches (`BodyReader`, the reading the
/// function-value fit and a rule side already use). The graph builder measures the same body,
/// so the resolver's answer for the call reads the value with the resources the graph will have.
Type *graphArgumentType(const ArgView &arg, const ResolveEnv &env) {
    if (arg.type == nullptr) {
        return nullptr;
    }
    Type *type = arg.type;
    // An argument that is itself a call reaches the enclosing graph with the result its own
    // record's graph signature states, not with the checker's fit when that fit left a shape open
    // and the call's rule states it (`zeros::<f32>(shape(x)) + x`). The builder builds the inner
    // call first and sees its graph type; the enclosing signature is the one that graph reads.
    if (arg.node != nullptr) {
        const gct::Node *call = arg.node;
        for (int step = 0; step < 3 && call != nullptr; ++step) {
            if (call->type() != gct::NodeKind::NREF && call->type() != gct::NodeKind::CAST) {
                break;
            }
            call = call->size() == 1 ? call->at(0) : nullptr;
        }
        if (call != nullptr && call->type() == gct::NodeKind::LINK) {
            if (env.recordOf != nullptr) {
                if (const gct::TypedTree::TypedNode *record = env.recordOf(env.recordContext, call);
                    record != nullptr) {
                    const FunctionType *graph = record->selected.graphSignature;
                    if (graph != nullptr && graph->exitType() != nullptr) {
                        type = graph->exitType();
                    }
                }
            }
        }
    }
    const auto *function = camel::core::type::asFunctionType(type);
    if (function == nullptr ||
        function->resources().mode != camel::core::sem::ResourceSignature::Mode::Generic ||
        arg.node == nullptr) {
        return type;
    }
    const gct::Node *body = bodyFunctionOf(env.tree, arg.node, env.recordOf, env.recordContext);
    if (body == nullptr) {
        return type;
    }
    BodyReader reader(env.tree, env.recordOf, env.recordContext);
    if (!reader.read(body) || !reader.complete() || reader.writes()) {
        return type;
    }
    if (FunctionType *closed =
            checker_helpers::functionTypeWithResources(function, reader.reached());
        closed != nullptr) {
        return closed;
    }
    return type;
}

/// The record the checker wrote for a node, when this resolution runs inside its walk.
const gct::TypedTree::TypedNode *typedRecordOfNode(const ResolveEnv &env, const gct::Node *node) {
    return env.recordOf != nullptr && node != nullptr ? env.recordOf(env.recordContext, node)
                                                      : nullptr;
}

camel::core::type::StaticArg
foldedStaticOfNode(const gct::Node *node, const ResolveEnv &env, int depth);

/// A constant element of an array written in place, in the slot form an operator's type folder
/// reads. The constant elements are the literal's own; a hole is the element its computed
/// expression gives, and that expression's own folded value is read the way the builder reads it.
camel::core::type::StaticArg
arrayStaticsOfNode(const gct::Node *node, Type *arrayType, const ResolveEnv &env, int depth) {
    camel::core::type::StaticArg result;
    if (node == nullptr || depth > 8) {
        return result;
    }
    if (node->type() == gct::NodeKind::NREF || node->type() == gct::NodeKind::CAST) {
        return node->size() == 1 ? arrayStaticsOfNode(node->at(0), arrayType, env, depth + 1)
                                 : result;
    }
    if (const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, node);
        record != nullptr && record->staticArg.has_value() &&
        record->staticArg->elements.has_value()) {
        return *record->staticArg;
    }
    const gct::Node *literalNode = nullptr;
    if (node->type() == gct::NodeKind::DATA) {
        literalNode = node;
    } else if (node->type() == gct::NodeKind::EXEC) {
        for (size_t i = 0; i < node->size(); ++i) {
            const gct::Node *child = node->at(i);
            if (child != nullptr && child->type() == gct::NodeKind::DATA &&
                child->data() != nullptr && child->data()->type() != nullptr &&
                child->data()->type()->code() == TypeCode::Array) {
                literalNode = child;
                break;
            }
        }
    }
    if (literalNode == nullptr || literalNode->data() == nullptr ||
        literalNode->data()->type() == nullptr ||
        literalNode->data()->type()->code() != TypeCode::Array) {
        return result;
    }
    const auto array = std::dynamic_pointer_cast<ArrayData>(literalNode->data());
    if (array == nullptr) {
        return result;
    }
    Type *elemType = arrayType != nullptr && arrayType->code() == TypeCode::Array
                         ? static_cast<ArrayType *>(arrayType)->elemType()
                         : static_cast<ArrayType *>(literalNode->data()->type())->elemType();
    // An array whose holes are unresolved references has element type `ref` until the element
    // types are known; a constant that fills a hole supplies the value and its own type.
    const bool elemOpen = elemType == nullptr || elemType->code() == TypeCode::Ref;
    std::vector<std::optional<slot_t>> elements(array->raw().size());
    for (size_t i = 0; i < elements.size(); ++i) {
        const auto &element = array->raw()[i];
        if (element == nullptr || element->type() != elemType) {
            continue;
        }
        if (auto l = std::dynamic_pointer_cast<LongData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(l->data());
        } else if (auto n = std::dynamic_pointer_cast<IntData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(n->data());
        } else if (auto d = std::dynamic_pointer_cast<DoubleData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(d->data());
        } else if (auto f = std::dynamic_pointer_cast<FloatData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(f->data());
        } else if (auto b = std::dynamic_pointer_cast<BoolData>(element)) {
            elements[i] = camel::core::rtdata::toSlot(b->data());
        }
    }
    const std::vector<size_t> holes = array->holes();
    if (!holes.empty()) {
        const std::vector<std::string> refs = array->refs();
        std::vector<const gct::Node *> written;
        if (node->type() == gct::NodeKind::EXEC) {
            for (size_t i = 0; i < node->size(); ++i) {
                const gct::Node *child = node->at(i);
                if (child == nullptr || child == literalNode ||
                    (child->type() == gct::NodeKind::DATA && child->data() != nullptr &&
                     child->data()->type() != nullptr &&
                     child->data()->type()->code() == TypeCode::Array)) {
                    continue;
                }
                written.push_back(child);
            }
        }
        for (size_t h = 0; h < holes.size() && holes[h] < elements.size(); ++h) {
            const gct::Node *expr = nullptr;
            if (h < refs.size()) {
                for (const gct::Node *child : written) {
                    if (child->type() == gct::NodeKind::NREF && child->name() == refs[h]) {
                        expr = child;
                        break;
                    }
                }
            }
            if (expr == nullptr && h < written.size()) {
                expr = written[h];
            }
            if (expr != nullptr) {
                const camel::core::type::StaticArg folded =
                    foldedStaticOfNode(expr, env, depth + 1);
                const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, expr);
                Type *exprType = record != nullptr ? record->type : nullptr;
                if (folded.value.has_value() && (elemOpen || exprType == elemType)) {
                    elements[holes[h]] = *folded.value;
                    continue;
                }
            }
            // A hole a `constas` parameter of the body names has no expression node of its own:
            // the value the instance carries is the element.
            if (env.constantOfName == nullptr || h >= refs.size()) {
                continue;
            }
            const camel::core::data::data_ptr_t constant =
                env.constantOfName(env.constantContext, refs[h]);
            if (constant == nullptr || (!elemOpen && constant->type() != elemType)) {
                continue;
            }
            const camel::core::type::StaticArg slot =
                staticArgOf(ConstValue{true, nullptr, constant}, constant->type());
            if (slot.value.has_value()) {
                elements[holes[h]] = *slot.value;
            }
        }
    }
    result.elements = std::move(elements);
    return result;
}

/// What the compiler knows about one argument when the checker asks an operator's declaration
/// resolver: the literal's own constants, plus the result of an operator whose type folder folds
/// its arguments (a shape, an extent) and the constant elements of an array written in place.
/// A nested call or array carries its own answer in its record, so its argument is read there
/// and the expression is not folded again.
camel::core::type::StaticArg augmentedStaticArg(const ArgView &arg, const ResolveEnv &env) {
    if (const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, arg.node);
        record != nullptr && record->staticArg.has_value()) {
        return *record->staticArg;
    }
    camel::core::type::StaticArg statics = staticArgOf(arg.value, arg.type);
    if (arg.node == nullptr) {
        return statics;
    }
    if (arg.node->type() == gct::NodeKind::LINK) {
        const camel::core::type::StaticArg folded = foldedStaticOfNode(arg.node, env, 0);
        if (folded.value.has_value()) {
            statics.value = folded.value;
        }
    }
    if (arg.node->type() == gct::NodeKind::EXEC || arg.node->type() == gct::NodeKind::DATA) {
        camel::core::type::StaticArg array = arrayStaticsOfNode(arg.node, arg.type, env, 0);
        if (array.elements.has_value()) {
            statics.elements = std::move(array.elements);
        }
    }
    return statics;
}

/// The type a call argument was built with, read from the record the checker wrote, or the
/// selected signature's parameter when the record states none (a literal element has its DATA
/// value's own type).
Type *callArgumentType(
    const ResolveEnv &env, const gct::Node *node, const camel::core::type::FunctionType *signature,
    size_t index, bool with) {
    if (const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, node);
        record != nullptr && record->type != nullptr) {
        return record->type;
    }
    if (node != nullptr && node->type() == gct::NodeKind::DATA && node->data() != nullptr) {
        return node->data()->type();
    }
    if (signature != nullptr) {
        const size_t count = with ? signature->withTypesCount() : signature->normTypesCount();
        if (index < count) {
            return with ? signature->withTypeAt(index) : signature->normTypeAt(index);
        }
    }
    return nullptr;
}

/// The value a call's operator type folder fixes, read from the call's operator URI and the
/// signature the checker selected. The constants are the written arguments' own; a nested call
/// brings its recorded value and is not folded again.
camel::core::type::StaticArg foldedStaticOfCall(
    const gct::Node *node, const ResolveEnv &env, const std::string &uri,
    const camel::core::type::FunctionType *signature, int depth) {
    camel::core::type::StaticArg result;
    if (node == nullptr || depth > 8) {
        return result;
    }
    if (node->type() == gct::NodeKind::NREF || node->type() == gct::NodeKind::CAST) {
        return node->size() == 1 ? foldedStaticOfCall(node->at(0), env, uri, signature, depth + 1)
                                 : result;
    }
    if (node->type() != gct::NodeKind::LINK || node->size() == 0) {
        return result;
    }
    const gct::Node *callee   = node->at(0);
    const gct::Node *withNode = nullptr;
    if (callee != nullptr) {
        if (callee->type() == gct::NodeKind::WITH) {
            withNode = callee;
        } else if (
            callee->type() == gct::NodeKind::TAPP && callee->size() > 0 &&
            callee->at(0) != nullptr && callee->at(0)->type() == gct::NodeKind::WITH) {
            withNode = callee->at(0);
        }
    }
    const auto *folder = camel::core::OperatorTable::instance().typeFolder(uri);
    if (folder == nullptr) {
        return result;
    }
    const size_t normCount = node->size() - 1;
    const size_t withCount = withNode != nullptr && withNode->size() > 0 ? withNode->size() - 1 : 0;
    if (signature != nullptr &&
        (signature->normTypesCount() != normCount || signature->withTypesCount() != withCount)) {
        signature = nullptr;
    }
    type_vec_t foldTypes;
    type_vec_t normTypes;
    foldTypes.reserve(normCount);
    for (size_t i = 0; i < normCount; ++i) {
        const gct::Node *child = node->at(i + 1);
        Type *type             = callArgumentType(env, child, signature, i, false);
        if (type == nullptr || child == nullptr) {
            return result;
        }
        normTypes.push_back(type);
    }
    type_vec_t withTypes;
    withTypes.reserve(withCount);
    for (size_t w = 0; w < withCount; ++w) {
        const gct::Node *child = withNode->at(w + 1);
        Type *type             = callArgumentType(env, child, signature, w, true);
        if (type == nullptr || child == nullptr) {
            return result;
        }
        withTypes.push_back(type);
    }
    type_vec_t foldWithTypes = withTypes;
    foldTypes                = normTypes;
    camel::core::joinKernelArguments(uri, foldTypes, foldWithTypes);
    if (!foldWithTypes.empty()) {
        return result;
    }
    std::vector<camel::core::type::StaticArg> statics;
    statics.reserve(normCount + withCount);
    for (size_t i = 0; i < normCount; ++i) {
        const gct::Node *child = node->at(i + 1);
        statics.push_back(staticArgOf(ConstValue{}, normTypes[i]));
        if (child->type() == gct::NodeKind::DATA) {
            ConstValue value;
            value.known    = true;
            value.value    = child->data();
            statics.back() = staticArgOf(value, normTypes[i]);
        } else if (child->type() == gct::NodeKind::LINK) {
            const camel::core::type::StaticArg folded = foldedStaticOfNode(child, env, 1);
            if (folded.value.has_value()) {
                statics.back().value = folded.value;
            }
        } else if (child->type() == gct::NodeKind::EXEC || child->type() == gct::NodeKind::DATA) {
            const camel::core::type::StaticArg folded =
                arrayStaticsOfNode(child, normTypes[i], env, 1);
            if (folded.elements.has_value()) {
                statics.back().elements = folded.elements;
            }
        }
    }
    for (size_t w = 0; w < withCount; ++w) {
        const gct::Node *child = withNode->at(w + 1);
        statics.push_back(staticArgOf(ConstValue{}, withTypes[w]));
        if (child->type() == gct::NodeKind::DATA) {
            ConstValue value;
            value.known    = true;
            value.value    = child->data();
            statics.back() = staticArgOf(value, withTypes[w]);
        } else if (child->type() == gct::NodeKind::LINK) {
            const camel::core::type::StaticArg folded = foldedStaticOfNode(child, env, 1);
            if (folded.value.has_value()) {
                statics.back().value = folded.value;
            }
        }
    }
    std::optional<slot_t> value;
    try {
        value = (*folder)(foldTypes, statics, camel::core::mm::autoSpace());
    } catch (const std::exception &) {
        value = std::nullopt;
    }
    if (value.has_value()) {
        result.value = *value;
    }
    return result;
}

/// The type folder of a call the checker recorded: the call's operator URI and the signature it
/// reads (the graph signature when the checker asked one, otherwise the selected or open-native
/// signature), together with the constants the fold reads. A nested call carries its own folded
/// value in its record, so it is read there and not folded again; a call with no record is left
/// unfolded rather than guessed from the written name.
camel::core::type::StaticArg
foldedStaticOfNode(const gct::Node *node, const ResolveEnv &env, int depth) {
    camel::core::type::StaticArg result;
    if (node == nullptr || depth > 8) {
        return result;
    }
    if (node->type() == gct::NodeKind::NREF || node->type() == gct::NodeKind::CAST) {
        return node->size() == 1 ? foldedStaticOfNode(node->at(0), env, depth + 1) : result;
    }
    const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, node);
    if (record != nullptr && record->staticArg.has_value() &&
        record->staticArg->value.has_value()) {
        result.value = record->staticArg->value;
        return result;
    }
    if (node->type() != gct::NodeKind::LINK || node->size() == 0) {
        return result;
    }
    std::string uri;
    const camel::core::type::FunctionType *signature = nullptr;
    if (record != nullptr) {
        uri       = record->selected.resolvedOperator.uri;
        signature = record->selected.graphSignature != nullptr ? record->selected.graphSignature
                                                               : record->selected.signature;
        if (signature == nullptr) {
            signature = record->selected.resolvedOperator.graphSignature != nullptr
                            ? record->selected.resolvedOperator.graphSignature
                            : record->selected.resolvedOperator.funcType;
        }
        if (uri.empty()) {
            uri = record->selected.nativeUri;
        }
        if (uri.empty() && record->resolution != nullptr &&
            record->resolution->openNative.has_value()) {
            uri       = record->resolution->openNative->uri;
            signature = record->resolution->openNative->signature;
        }
    }
    if (uri.empty()) {
        return result;
    }
    return foldedStaticOfCall(node, env, uri, signature, depth);
}

bool ruleSetShapesOfData(
    const camel::core::data::data_ptr_t &data, const camel::core::module::Module *module,
    std::vector<const camel::compile::RuleMatchShape *> &shapes) {
    if (data == nullptr || data->type() == nullptr || data->type()->code() != TypeCode::Array) {
        return false;
    }
    const auto array = std::dynamic_pointer_cast<ArrayData>(data);
    if (array == nullptr) {
        return false;
    }
    const std::vector<std::string> refs = array->refs();
    if (refs.empty() || refs.size() != array->raw().size()) {
        return false;
    }
    std::vector<const camel::compile::RuleMatchShape *> resolved;
    resolved.reserve(refs.size());
    for (const std::string &name : refs) {
        const camel::compile::RuleMatchLookup found =
            module != nullptr ? ruleShapeInScope(*module, name) : camel::compile::RuleMatchLookup{};
        const auto *shape = found.shape;
        if (shape == nullptr) {
            return false;
        }
        resolved.push_back(shape);
    }
    shapes.insert(shapes.end(), resolved.begin(), resolved.end());
    return true;
}

/// The rule names a `with` value gives when it is known at compile time: a literal rule name or
/// literal array, a top-level constant, or a `concat` of such values. The checker records the
/// value on the argument; the graph builder reads that answer to resolve a declaration's
/// `Match<rules>` types.
bool ruleSetShapesOfExpr(
    const gct::Node *expr, const ResolveEnv &env,
    std::vector<const camel::compile::RuleMatchShape *> &shapes, int depth) {
    if (expr == nullptr || depth > 8) {
        return false;
    }
    if (expr->type() == gct::NodeKind::NREF || expr->type() == gct::NodeKind::CAST) {
        return expr->size() == 1 && ruleSetShapesOfExpr(expr->at(0), env, shapes, depth + 1);
    }
    if (expr->type() == gct::NodeKind::DATA) {
        return ruleSetShapesOfData(expr->data(), env.user, shapes);
    }
    if (expr->type() == gct::NodeKind::DREF) {
        const camel::compile::RuleMatchLookup found =
            env.user != nullptr ? ruleShapeInScope(*env.user, expr->name())
                                : camel::compile::RuleMatchLookup{};
        const auto *shape = found.shape;
        if (shape == nullptr) {
            return false;
        }
        shapes.push_back(shape);
        return true;
    }
    if (expr->type() == gct::NodeKind::EXEC) {
        bool sawArray       = false;
        const size_t before = shapes.size();
        for (size_t i = 0; i < expr->size(); ++i) {
            const gct::Node *child = expr->at(i);
            if (child == nullptr) {
                return false;
            }
            if (child->type() == gct::NodeKind::DATA && child->data() != nullptr &&
                child->data()->type() != nullptr &&
                child->data()->type()->code() == TypeCode::Array) {
                sawArray = true;
                continue;
            }
            if (child->type() == gct::NodeKind::DREF) {
                const camel::compile::RuleMatchLookup found =
                    env.user != nullptr ? ruleShapeInScope(*env.user, child->name())
                                        : camel::compile::RuleMatchLookup{};
                const auto *shape = found.shape;
                if (shape == nullptr) {
                    return false;
                }
                shapes.push_back(shape);
                continue;
            }
            if (child->type() == gct::NodeKind::EXEC || child->type() == gct::NodeKind::NREF ||
                child->type() == gct::NodeKind::CAST) {
                if (!ruleSetShapesOfExpr(child, env, shapes, depth + 1)) {
                    return false;
                }
                continue;
            }
            return false;
        }
        return sawArray && shapes.size() > before;
    }
    if (expr->type() == gct::NodeKind::LINK) {
        if (expr->size() != 3) {
            return false;
        }
        // One spelling can name several operators (`concat` is an array join and a tensor join),
        // so the written head does not say which one joined the rule sets. The call's own record
        // names the operator it selected; only the array join carries rule sets.
        const gct::TypedTree::TypedNode *record = typedRecordOfNode(env, expr);
        if (record == nullptr) {
            return false;
        }
        const std::string_view uri = !record->selected.resolvedOperator.uri.empty()
                                         ? std::string_view(record->selected.resolvedOperator.uri)
                                         : std::string_view(record->selected.nativeUri);
        if (uri != camel::core::kConcatArrOperatorUri) {
            return false;
        }
        std::vector<const camel::compile::RuleMatchShape *> left;
        std::vector<const camel::compile::RuleMatchShape *> right;
        if (!ruleSetShapesOfExpr(expr->at(1), env, left, depth + 1) ||
            !ruleSetShapesOfExpr(expr->at(2), env, right, depth + 1)) {
            return false;
        }
        shapes.insert(shapes.end(), left.begin(), left.end());
        shapes.insert(shapes.end(), right.begin(), right.end());
        return true;
    }
    return false;
}

/// Whether a type still carries a `Match<rules>` whose rule set the call did not settle. The
/// checker resolves the rule set of a call whose graph-visible result is such a record, so the
/// recorded result type is the list of matches the runtime reads.
bool hasDeferredMatch(Type *type, int depth = 0) {
    if (type == nullptr || depth > 16) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Array:
        return hasDeferredMatch(static_cast<ArrayType *>(type)->elemType(), depth + 1);
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (Type *member : tuple->types()) {
            if (hasDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (Type *member : function->withTypesSpan()) {
            if (hasDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        for (Type *member : function->normTypesSpan()) {
            if (hasDeferredMatch(member, depth + 1)) {
                return true;
            }
        }
        return function->hasExitType() && hasDeferredMatch(function->exitType(), depth + 1);
    }
    default:
        break;
    }
    if (type->code() == TypeCallType::typeCode()) {
        const auto *call = static_cast<const TypeCallType *>(type);
        for (const TypeValue &value : call->valuesSpan()) {
            if (value.isParam()) {
                return true;
            }
        }
        for (Type *argument : call->paramsSpan()) {
            if (hasDeferredMatch(argument, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

/// The rule set a written `with` argument names, when the checker can state it: the shapes the
/// constant's data or the written expression gives, and a `Match` record for them (one is built
/// when the module writes `Match<rule>` or `Match<[rule, ...]>`). Null for anything else.
std::optional<TypeValue> ruleSetValueOfArg(const ArgView &arg, const ResolveEnv &env) {
    std::vector<const camel::compile::RuleMatchShape *> shapes;
    if (!ruleSetShapesOfExpr(arg.node, env, shapes, 0) || shapes.empty()) {
        return std::nullopt;
    }
    std::vector<std::string> ruleNames;
    std::vector<std::string> ruleElements;
    for (const auto *shape : shapes) {
        ruleNames.push_back(shape->name);
        ruleElements.push_back(gct::ruleSetNameOf(*shape));
    }
    std::string display;
    if (ruleNames.size() == 1) {
        display = ruleNames.front();
    } else {
        display = "[";
        for (size_t at = 0; at < ruleNames.size(); ++at) {
            display += (at == 0 ? "" : ", ") + ruleNames[at];
        }
        display += "]";
    }
    // The value names the rule set alone; the record a use asks for is the one the compile's own
    // context built, looked up in that context's table and not one another context of this process
    // built for a module of the same identity.
    camel::core::context::Context *context =
        env.user != nullptr ? env.user->context().get() : nullptr;
    const TypeValue value = gct::ruleSetValue(ruleElements, ruleElements.size() == 1, display);
    if (gct::findMatchType(value, context) == nullptr) {
        return std::nullopt;
    }
    return value;
}

/// The selected signature with the rule sets its `with` arguments write filled in. A rule set is
/// a compile-time value only for the forms the builder can read; a `Match` record must exist for
/// it (it is built when the module writes `Match<rule>` or `Match<[rule, ...]>`).
FunctionType *
applyRuleSetValues(FunctionType *signature, const UseSite &site, const ResolveEnv &env) {
    if (signature == nullptr || !hasDeferredMatch(signature->exitType())) {
        return signature;
    }
    std::map<std::string, TypeValue> values;
    for (size_t i = 0; i < site.withArgs.size() && i < signature->withTypesCount(); ++i) {
        const ArgView &arg = site.withArgs[i];
        std::string name;
        if (arg.name.has_value()) {
            name = *arg.name;
        } else if (signature->hasArgNames()) {
            name = std::string(signature->argNameAt(i));
        }
        if (name.empty()) {
            continue;
        }
        if (const std::optional<TypeValue> value = ruleSetValueOfArg(arg, env); value) {
            values[name] = *value;
        }
    }
    if (values.empty()) {
        return signature;
    }
    camel::core::context::Context *context =
        env.user != nullptr ? env.user->context().get() : nullptr;
    FunctionType *result = signature;
    for (size_t i = 0; i < signature->withTypesCount(); ++i) {
        Type *next = camel::core::type::substituteTypeValues(
            signature->withTypeAt(i),
            values,
            true,
            nullptr,
            context);
        if (next != signature->withTypeAt(i)) {
            result = result->withWithTypeAt(i, next);
        }
    }
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        Type *next = camel::core::type::substituteTypeValues(
            signature->normTypeAt(i),
            values,
            true,
            nullptr,
            context);
        if (next != signature->normTypeAt(i)) {
            result = result->withNormTypeAt(i, next);
        }
    }
    if (signature->hasExitType()) {
        Type *next = camel::core::type::substituteTypeValues(
            signature->exitType(),
            values,
            true,
            nullptr,
            context);
        if (next != signature->exitType()) {
            result = result->withExitType(next);
        }
    }
    return result;
}

void fillCallFacts(const UseSite &site, const ResolveEnv &env, Resolution &resolution) {
    resolution.normStatics.clear();
    resolution.withStatics.clear();
    resolution.withRuleSets.clear();
    resolution.normStatics.reserve(site.normArgs.size());
    resolution.withStatics.reserve(site.withArgs.size());
    resolution.withRuleSets.reserve(site.withArgs.size());
    for (const ArgView &arg : site.normArgs) {
        resolution.normStatics.push_back(augmentedStaticArg(arg, env));
    }
    for (const ArgView &arg : site.withArgs) {
        resolution.withStatics.push_back(augmentedStaticArg(arg, env));
        resolution.withRuleSets.push_back(ruleSetValueOfArg(arg, env));
    }
    resolution.staticArg.reset();
    const Candidate *candidate = resolution.selectedCandidate();
    const auto candidateUri    = [](const Candidate &one) {
        return one.form == Candidate::Form::OperatorRule && !one.ruleUri.empty() ? one.ruleUri
                                                                                 : one.nativeUri;
    };
    std::string uri;
    if (candidate != nullptr) {
        uri = candidateUri(*candidate);
        if (uri.empty()) {
            uri = resolution.resolvedOperator.uri;
        }
    } else {
        // The fit left the native candidate open: where every candidate names one operator, the
        // call's identity is still known even though its overload is not chosen here. The folded
        // value lets a later read (an array element, an outer call's argument) use the record.
        if (resolution.status != Resolution::Status::Undecided &&
            resolution.status != Resolution::Status::Ambiguous) {
            return;
        }
        for (const Candidate &one : resolution.candidates) {
            const std::string oneUri = candidateUri(one);
            if (oneUri.empty() || (!uri.empty() && uri != oneUri)) {
                return;
            }
            uri = oneUri;
        }
    }
    if (uri.empty()) {
        return;
    }
    const FunctionType *signature = resolution.graphSignature != nullptr
                                        ? resolution.graphSignature
                                        : resolution.selectedSignature;
    if (signature == nullptr) {
        signature = resolution.resolvedOperator.graphSignature != nullptr
                        ? resolution.resolvedOperator.graphSignature
                        : resolution.resolvedOperator.funcType;
    }
    const camel::core::type::StaticArg folded =
        foldedStaticOfCall(site.node, env, uri, signature, 0);
    if (folded.value.has_value()) {
        resolution.staticArg = folded;
    }
}

namespace {

/// The call's arguments as the graph reads them, with the constants the written arguments carry.
struct GraphAsk {
    type_vec_t with;
    type_vec_t norm;
    std::vector<camel::core::type::StaticArg> statics;
};

bool graphAskOf(const UseSite &site, const ResolveEnv &env, GraphAsk &ask) {
    ask.with.reserve(site.withArgs.size());
    ask.norm.reserve(site.normArgs.size());
    ask.statics.reserve(site.normArgs.size() + site.withArgs.size());
    for (const ArgView &arg : site.normArgs) {
        if (arg.type == nullptr) {
            return false;
        }
        ask.norm.push_back(graphArgumentType(arg, env));
    }
    for (const ArgView &arg : site.withArgs) {
        if (arg.type == nullptr) {
            return false;
        }
        ask.with.push_back(graphArgumentType(arg, env));
    }
    for (const ArgView &arg : site.normArgs) {
        ask.statics.push_back(augmentedStaticArg(arg, env));
    }
    for (const ArgView &arg : site.withArgs) {
        ask.statics.push_back(augmentedStaticArg(arg, env));
    }
    return true;
}

/// Enter the arguments into the positions the selected signature states. A position that enters a
/// narrower type carries the argument's constant into that type, so a type folder reads the value
/// the graph sees; a position that already accepts the argument leaves both as written.
void enterGraphAsk(GraphAsk &ask, const UseSite &site, const FunctionType *selectedSignature) {
    for (size_t n = 0; n < ask.norm.size(); ++n) {
        Type *entered = selectedSignature->normTypeAt(n);
        if (entered == nullptr || entered->assignableFrom(ask.norm[n])) {
            continue;
        }
        if (n < ask.statics.size()) {
            ask.statics[n] = gct::enteredStaticArg(ask.statics[n], ask.norm[n], entered);
        }
        ask.norm[n] = entered;
    }
    for (size_t w = 0; w < ask.with.size(); ++w) {
        Type *entered = selectedSignature->withTypeAt(w);
        if (entered == nullptr || entered->assignableFrom(ask.with[w])) {
            continue;
        }
        const size_t at = site.normArgs.size() + w;
        if (at < ask.statics.size()) {
            ask.statics[at] = gct::enteredStaticArg(ask.statics[at], ask.with[w], entered);
        }
        ask.with[w] = entered;
    }
}

/// The effect arguments a resource-generic template call gives its open parameters, recorded in
/// the instance's bindings. A parameter the body reads and the call's value fixes carries
/// `$resources:<name>` with the filled parameter type, so the instance identity and name the
/// checker records already state the callback's resources. The builder builds the instance from
/// these bindings; it does not compute the effect arguments again.
void recordResourceEffectBindings(
    const UseSite &site, const BindingPlan *plan, const Candidate &candidate,
    Resolution &resolution, const ResolveEnv &env) {
    if (site.kind != UseSiteKind::Call || plan == nullptr || candidate.templateDecl == nullptr ||
        !camel::compile::isResourceGenericTemplate(*candidate.templateDecl)) {
        return;
    }
    const camel::core::type::FunctionType *declared = resolution.selectedSignature;
    if (declared == nullptr) {
        return;
    }
    const auto add = [&](Type *before, Type *actual, size_t at) {
        if (before == nullptr || actual == nullptr) {
            return;
        }
        Type *filled = fillOpenResources(before, actual);
        if (filled == before) {
            return;
        }
        const std::string name(declared->argNameAt(at));
        if (name.empty() || !bodyReadsParameter(candidate.templateDecl->func, name)) {
            return;
        }
        const std::string binding = "$resources:" + name;
        if (findTypeBinding(resolution.instanceBindings, binding) != nullptr) {
            return;
        }
        resolution.instanceBindings.emplace_back(binding, filled);
    };
    for (size_t at = 0; at < declared->withTypesCount(); ++at) {
        const int source = at < plan->withSlots.size() ? plan->withSlots[at].source : -1;
        if (source < 0 || static_cast<size_t>(source) >= site.withArgs.size()) {
            continue;
        }
        add(declared->withTypeAt(at),
            graphArgumentType(site.withArgs[static_cast<size_t>(source)], env),
            at);
    }
    for (size_t at = 0; at < declared->normTypesCount(); ++at) {
        const int source = at < plan->normSlots.size() ? plan->normSlots[at].source : -1;
        if (source < 0 || static_cast<size_t>(source) >= site.normArgs.size()) {
            continue;
        }
        add(declared->normTypeAt(at),
            graphArgumentType(site.normArgs[static_cast<size_t>(source)], env),
            declared->withTypesCount() + at);
    }
}

} // namespace

/// The graph signature a selected native call answers with. An operator rule is asked with the
/// call's own instance, entering each argument into its position and carrying the argument's
/// constant into the entered type; a native generic declaration is asked the same way only when
/// its arguments carry a constant its result reads, and keeps the checker's selected signature
/// when they do not, when its resolver is absent, or when an argument is a stream or a generic
/// function value read as a value position. A form this helper does not hold, or a call the
/// declaration completes with defaults or a dependent signature, records the selected signature
/// instead. The checker asks it once for a recorded call; the graph builder reads the recorded
/// answer.
FunctionType *graphSignatureForSelectedCall(
    const UseSite &site, const Candidate &candidate, const Fit &fit,
    FunctionType *selectedSignature, const ResolveEnv &env) {
    const bool nativeGeneric = candidate.form == Candidate::Form::NativeGeneric;
    if (selectedSignature == nullptr ||
        (!nativeGeneric && candidate.form != Candidate::Form::OperatorRule)) {
        return nativeGeneric ? selectedSignature : nullptr;
    }
    if (nativeGeneric) {
        if (candidate.signature == nullptr || !fit.defaultFills.empty()) {
            return selectedSignature;
        }
    } else if (candidate.nativeRule == nullptr || !fit.defaultFills.empty()) {
        return nullptr;
    }
    GraphAsk ask;
    if (!graphAskOf(site, env, ask)) {
        return nativeGeneric ? selectedSignature : nullptr;
    }
    const camel::core::type::FuncTypeResolver *resolver = nullptr;
    if (nativeGeneric) {
        // A generic function value leaves the bindable type variables it stands at unbound, as the
        // declaration resolver reads them: the call is not one its resolver answers.
        const auto genericFunctionValue = [](Type *actual) {
            const auto *functionType =
                dynamic_cast<const camel::core::type::TypeFunctionType *>(actual);
            return functionType != nullptr && functionType->functionValue();
        };
        const auto leavesBindableUnbound = [&](Type *declared, Type *actual) {
            if (declared == nullptr || actual == nullptr || !genericFunctionValue(actual)) {
                return false;
            }
            std::vector<std::string> declaredVars;
            camel::core::type::collectTypeVars(declared, declaredVars);
            return std::any_of(
                declaredVars.begin(),
                declaredVars.end(),
                [&](const std::string &name) {
                    return std::find(fit.typeNames.begin(), fit.typeNames.end(), name) !=
                           fit.typeNames.end();
                });
        };
        for (size_t n = 0; n < ask.norm.size(); ++n) {
            const size_t declaredAt =
                selectedSignature->hasRest() && selectedSignature->normTypesCount() > 0
                    ? std::min(n, selectedSignature->normTypesCount() - 1)
                    : n;
            if (declaredAt >= selectedSignature->normTypesCount() ||
                leavesBindableUnbound(candidate.signature->normTypeAt(declaredAt), ask.norm[n])) {
                return nullptr;
            }
        }
        for (size_t w = 0; w < ask.with.size(); ++w) {
            const size_t declaredAt =
                selectedSignature->hasWithRest() && selectedSignature->withTypesCount() > 0
                    ? std::min(w, selectedSignature->withTypesCount() - 1)
                    : w;
            if (declaredAt >= selectedSignature->withTypesCount() ||
                leavesBindableUnbound(candidate.signature->withTypeAt(declaredAt), ask.with[w])) {
                return nullptr;
            }
        }
        const auto streamWhereAValueIsRead = [&](const type_vec_t &actuals, bool with) {
            const size_t count = with ? candidate.signature->withTypesCount()
                                      : candidate.signature->normTypesCount();
            for (size_t i = 0; i < actuals.size() && i < count; ++i) {
                Type *position =
                    with ? candidate.signature->withTypeAt(i) : candidate.signature->normTypeAt(i);
                if (camel::core::type::streamInValuePosition(
                        camel::core::type::valueTypeOf(actuals[i]),
                        position) != nullptr) {
                    return true;
                }
            }
            return false;
        };
        if (streamWhereAValueIsRead(ask.with, true) || streamWhereAValueIsRead(ask.norm, false)) {
            return nullptr;
        }
        bool hasStatic = false;
        for (const camel::core::type::StaticArg &arg : ask.statics) {
            hasStatic = hasStatic || arg.value.has_value() || arg.elements.has_value();
        }
        if (!hasStatic) {
            return applyRuleSetValues(selectedSignature, site, env);
        }
        if (candidate.nativeRule != nullptr) {
            resolver =
                static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
        } else if (
            !candidate.nativeUri.empty() && env.user != nullptr && env.user->context() != nullptr) {
            // A selected native generic declaration names its rule by URI; its resolver is the
            // one the context registered under it.
            if (const auto shared = env.user->context()->resolverOf(candidate.nativeUri);
                shared != nullptr) {
                resolver = shared.get();
            }
        }
        if (resolver == nullptr) {
            return applyRuleSetValues(selectedSignature, site, env);
        }
    } else {
        resolver = static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
    }
    if (selectedSignature->withTypesCount() != site.withArgs.size() ||
        selectedSignature->normTypesCount() != site.normArgs.size()) {
        return nativeGeneric ? applyRuleSetValues(selectedSignature, site, env) : nullptr;
    }
    enterGraphAsk(ask, site, selectedSignature);
    type_vec_t explicitTypes;
    explicitTypes.reserve(site.explicitTypes.types.size());
    for (Type *written : site.explicitTypes.types) {
        if (written == nullptr) {
            return nativeGeneric ? applyRuleSetValues(selectedSignature, site, env) : nullptr;
        }
        explicitTypes.push_back(written);
    }
    const auto result =
        resolver->resolveForCall(explicitTypes, site.expected, ask.with, ask.norm, ask.statics);
    if (result.has_value()) {
        return applyRuleSetValues(*result, site, env);
    }
    return nativeGeneric ? applyRuleSetValues(selectedSignature, site, env) : nullptr;
}

Resolution resolveStage(
    const UseSite &site, const ResolveEnv &env, int stage,
    const std::vector<Candidate> *prepared = nullptr, const BindingPlan *plan = nullptr,
    bool partialEntering = false, bool rangesEnter = true) {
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
    resolution.candidates = prepared != nullptr ? *prepared : collectCandidates(effectiveSite, env);

    std::vector<Fit> fits;
    fits.reserve(resolution.candidates.size());
    bool unmetProgram = false;
    // A call of a name that carries one declaration gives its arguments that declaration's
    // parameter positions (the graph builder's `signatureForArgumentContext`): a written
    // composite literal is built at the parameter's type. A name with several declarations says
    // nothing about which position the call means, and the literal keeps its written type.
    const bool positionsArguments = effectiveSite.kind == UseSiteKind::Call &&
                                    !effectiveSite.operatorSite &&
                                    resolution.candidates.size() == 1;
    for (const Candidate &candidate : resolution.candidates) {
        UseSite candidateSite = effectiveSite;
        if (plan != nullptr && plan->applies && !plan->unresolved) {
            BoundArguments bound;
            if (!completeForCandidate(*plan, effectiveSite, candidate, bound)) {
                // A rule with no written signature (a native rule whose result follows its
                // arguments) has no parameter list to bind names or defaults against. A generic
                // whose result is inferred from its body has a signature but no declared exit
                // yet, and completion does not place a call it cannot state the result of; its
                // parameters still fit, so it keeps the written site like a rule. Only a
                // signature that places the call but fails to complete it is a binding refusal.
                // The binding plan only places arguments the call wrote. A rule whose ordinary
                // defaults live with its declaration (a native rule's, kept by the builder under
                // its URI, not in the tree) cannot be completed here: the fit below must read the
                // written call and leave the short call to the builder, not reject it as a
                // mismatch. A candidate with no signature to bind keeps its site for the same
                // reason (the fit reads names and arity as it did before binding).
                if (candidate.signature == nullptr || !candidate.signature->hasExitType() ||
                    candidate.native || candidate.defaults != nullptr) {
                    // Keep the original site for this candidate.
                } else {
                    fits.push_back(Fit{});
                    continue;
                }
            } else {
                candidateSite.withArgs = std::move(bound.withArgs);
                candidateSite.normArgs = std::move(bound.normArgs);
            }
        }
        if (stage != 0 && (effectiveSite.kind == UseSiteKind::Call ||
                           effectiveSite.kind == UseSiteKind::Operator)) {
            UseSite entered;
            enterCallCandidate(candidateSite, candidate, env, stage, entered);
            candidateSite = std::move(entered);
        }
        Fit fit;
        if (effectiveSite.kind == UseSiteKind::Value) {
            fit = fitValue(effectiveSite, candidate, env, partialEntering);
        } else if (effectiveSite.kind == UseSiteKind::ExplicitTypeApplication) {
            fit = fitTypeApplication(effectiveSite, candidate, env);
        } else if (effectiveSite.kind == UseSiteKind::Predicate) {
            fit = fitPredicate(effectiveSite, candidate, env);
        } else if (
            effectiveSite.kind == UseSiteKind::Operator || effectiveSite.operatorSite ||
            (candidate.form == Candidate::Form::OperatorRule && candidate.native)) {
            // A native module function declared as its module's operator group (`graph::exit`,
            // `graph::name`, `array::append_arr`) is an ordinary call as well as a group rule;
            // the rule's own resolver answers it, as the builder's group path always did.
            fit = fitOperator(candidateSite, candidate, env);
        } else {
            fit = fitCall(
                candidateSite,
                candidate,
                env,
                rangesEnter,
                positionsArguments && candidate.form == Candidate::Form::CamelFunction &&
                    !candidate.isGeneric() && !candidate.decorated,
                resolution.candidates.size() == 1);
        }
        if (fit.conditionFailed) {
            const std::string text = fit.conditionText.empty() && candidate.when != nullptr
                                         ? candidate.when->text
                                         : fit.conditionText;
            // A failed condition is recorded as the candidate the report names and the condition
            // it wrote, never as one joined display string. The graph builder's program and group
            // paths both read these two fields; the generic call path reads them the same way.
            FunctionType *declared = fit.nativeSignature != nullptr
                                         ? fit.nativeSignature
                                         : (candidate.signature != nullptr
                                                ? const_cast<FunctionType *>(candidate.signature)
                                                : nullptr);
            const std::string signature =
                declared != nullptr
                    ? declared->toString()
                    : (candidate.ruleUri.empty() ? candidate.nativeUri : candidate.ruleUri);
            std::string name = candidate.node != nullptr ? candidate.node->name() : "";
            if (name.empty() && candidate.declaration != nullptr) {
                name = candidate.declaration->name;
            }
            std::string candidateText;
            if (name.empty()) {
                candidateText = signature;
            } else if (signature.empty()) {
                candidateText = name;
            } else {
                candidateText = name + ": " + signature;
            }
            if (effectiveSite.kind == UseSiteKind::Operator || effectiveSite.operatorSite) {
                // The graph builder names a failed operator condition by the declaration that
                // wrote it: the rule's signature and its condition, or a generic candidate's name,
                // signature and condition. The program path carries the latter; the group path
                // the former.
                if (candidate.form != Candidate::Form::OperatorRule) {
                    unmetProgram = true;
                    resolution.unmetConditions.emplace_back(std::move(candidateText), text);
                } else {
                    resolution.unmetConditions.emplace_back(signature, text);
                }
            } else {
                resolution.unmetConditions.emplace_back(std::move(candidateText), text);
            }
        }
        if (fit.state == Fit::State::Undecided) {
            resolution.undecided.push_back(fits.size());
            // The fit's bindings are the types the arguments it read fixed, even where a
            // condition it waits on leaves the candidate undecided: a lambda argument that is
            // still waiting for the call takes its parameters from the instantiated signature.
            FunctionType *declared = signatureOf(candidate);
            if (declared != nullptr && fit.generic) {
                if (FunctionType *bound = substituteFunctionType(declared, fit.bindings)) {
                    declared = bound;
                }
            }
            resolution.undecidedSignatures.push_back(declared);
        }
        fits.push_back(std::move(fit));
    }

    if (stage == 0 && effectiveSite.kind == UseSiteKind::Call && !effectiveSite.operatorSite) {
        // The written pass admits the arguments' own types; a candidate that takes them only
        // after they enter its parameters (the retry in the fit) belongs to the entering pass
        // when some candidate takes them as written. The builder's written pass reads them so:
        // the written match wins over one that would only hold after entering.
        const bool writtenTakes = std::ranges::any_of(fits, [](const Fit &fit) {
            return fit.state == Fit::State::Yes && !fit.enteredOnly;
        });
        if (writtenTakes) {
            for (Fit &fit : fits) {
                if (fit.state == Fit::State::Yes && fit.enteredOnly) {
                    fit.state = Fit::State::No;
                }
            }
        }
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

    // A condition the checker cannot decide (or an argument whose type it does not yet know)
    // leaves a candidate undecided, not applicable. When no candidate applies and every
    // undecided candidate's result type is already fixed and the same, the call's result type is
    // still known; the candidate choice stays for the builder. This is a result type, not a
    // selection: the builder still decides which candidate the arguments and conditions name.
    Type *provisionalResult = nullptr;
    bool provisional        = false;
    if (applicable.empty() && !resolution.undecided.empty() &&
        (effectiveSite.kind == UseSiteKind::Call ||
         effectiveSite.kind == UseSiteKind::ExplicitTypeApplication ||
         effectiveSite.kind == UseSiteKind::Operator)) {
        bool agreed = true;
        for (size_t index : resolution.undecided) {
            Type *result =
                selectedResultType(effectiveSite, resolution.candidates[index], fits[index], env);
            if (result == nullptr || !isConcrete(result)) {
                agreed = false;
                break;
            }
            if (provisionalResult == nullptr) {
                provisionalResult = result;
            } else if (!provisionalResult->equals(result)) {
                agreed = false;
                break;
            }
        }
        provisional = agreed && provisionalResult != nullptr;
    }

    if (!resolution.unmetConditions.empty() && applicable.empty() && resolution.undecided.empty()) {
        resolution.status = Resolution::Status::UnmetCondition;
    }
    if (!resolution.undecided.empty()) {
        resolution.status = Resolution::Status::Undecided;
    }
    // An operator group's rules are one candidate to the call: a built-in or C++ group answers
    // with one rule, and the rules of all such groups are merged into one set (Builder::
    // operatorOverloadsOf). A program overload that takes the operands as written (it does not
    // need them entered into its parameters) is more specific than a built-in rule that takes
    // them only as members of a type family; it wins when no built-in rule is exact, and a
    // built-in exact rule is not displaced. This is now the one operator choice; a choice the
    // rules above leave unclear stays ambiguous or undecided.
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
    bool operatorProgram        = false;
    bool groupRuleAmbiguity     = false;
    if (effectiveSite.kind == UseSiteKind::Value && logical.size() > 1) {
        // A name taken as a value where a function type is stated: a declaration the position
        // takes as written is preferred to one it takes only by filling the declaration's
        // defaults, and the filling declarations are read only when none fits as written
        // (expressions 6.1). Two declarations that both need filling stay ambiguous.
        std::vector<size_t> asWritten;
        for (size_t index : logical) {
            if (fits[index].defaultFills.empty()) {
                asWritten.push_back(index);
            }
        }
        if (!asWritten.empty() && asWritten.size() < logical.size()) {
            logical = std::move(asWritten);
        }
    }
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
            if (others.empty()) {
                // The group's own rules: the first rule that fits takes the call unless more than
                // one of them writes a `when` that holds. That is the one case the graph
                // builder's grouped path reports as ambiguous; two rules without conditions are
                // settled by their order, not reported.
                const size_t conditional = std::ranges::count_if(rules, [&](size_t index) {
                    return resolution.candidates[index].when != nullptr;
                });
                if (conditional > 1) {
                    logical            = applicable;
                    groupRuleAmbiguity = true;
                } else {
                    logical = {rules.front()};
                }
            } else {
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
                    // The program overloads that take the operands as written: an operand that only
                    // enters a parameter (`T?`, `T!`, a literal at another numeric type) is not
                    // the parameter's type, so it is not the more specific one. A generic one
                    // whose type parameters the operands bind is as written as a plain one.
                    std::vector<size_t> exact;
                    for (size_t index : logical) {
                        const Candidate &candidate = resolution.candidates[index];
                        if (candidate.form != Candidate::Form::OperatorRule &&
                            !fits[index].enteredOnly) {
                            exact.push_back(index);
                        }
                    }
                    if (exact.size() == 1) {
                        logical = std::move(exact);
                    }
                }
            }
        }
    }
    if (logical.size() > 1) {
        // A function whose written parameter types are exactly the arguments is more specific
        // than a generic or rest form of the same name (`print(r: Range)` beside
        // `print::<T>(x: T, ...rest)`); the exact one is called, as the language's overload rule
        // says. A name that reaches its operator group by name (`with_probe<1>([5, 6])` beside
        // `with_probe::<T>(x: T)`) is an ordinary call (design principles 14.2), so its fixed
        // declarations are preferred the same way. A written operator keeps the group's own
        // order-based rule above, as before.
        const bool hasGroupRule = std::ranges::any_of(logical, [&](size_t index) {
            return resolution.candidates[index].form == Candidate::Form::OperatorRule;
        });
        if (!hasGroupRule || effectiveSite.kind != UseSiteKind::Operator) {
            std::vector<size_t> exact;
            for (size_t index : logical) {
                const Candidate &candidate = resolution.candidates[index];
                if (!candidate.isGeneric() && exactForSignature(candidate.signature)) {
                    exact.push_back(index);
                }
            }
            if (exact.size() == 1) {
                logical = std::move(exact);
            } else if (hasGroupRule && effectiveSite.kind != UseSiteKind::Operator) {
                // A fixed declaration is more specific than a generic one, and a call that both
                // accept reaches the fixed one (`with_probe<1>([5, 6])` reaches the `xs: int[]`
                // declaration beside `with_probe::<T>(x: T)`): the declarations a name gathers
                // from its operator group are declarations like any other.
                std::vector<size_t> fixed;
                for (size_t index : logical) {
                    if (!resolution.candidates[index].isGeneric()) {
                        fixed.push_back(index);
                    }
                }
                if (fixed.size() == 1 && fixed.size() < logical.size()) {
                    logical = std::move(fixed);
                }
            }
        }
    }
    if (logical.size() > 1 && effectiveSite.kind != UseSiteKind::Operator) {
        // An array argument given to a stream parameter (`s: T..`) is an entry into the stream
        // the parameter states; a candidate that takes the array as the array it is (`xs: T[]`)
        // is the direct reading, as the builder's candidate check always had it. Keep the
        // candidates that ask for no such entry where one exists.
        const auto entersStream = [&](size_t index) {
            const FunctionType *signature = resolution.candidates[index].signature;
            if (signature == nullptr) {
                return false;
            }
            for (size_t i = 0; i < effectiveSite.normArgs.size() && i < signature->normTypesCount();
                 ++i) {
                Type *parameter = signature->normTypeAt(i);
                Type *actual    = effectiveSite.normArgs[i].type;
                if (parameter != nullptr && actual != nullptr &&
                    parameter->code() == TypeCode::Stream && actual->code() == TypeCode::Array) {
                    return true;
                }
            }
            return false;
        };
        std::vector<size_t> direct;
        for (size_t index : logical) {
            if (!entersStream(index)) {
                direct.push_back(index);
            }
        }
        if (!direct.empty() && direct.size() < logical.size()) {
            logical = std::move(direct);
        }
    }
    if (logical.size() > 1 && effectiveSite.kind != UseSiteKind::Operator) {
        // A rest form takes the call only where no fixed-arity form does: a rest template is
        // expanded at the call, and two readings of one argument list that both fit (the array
        // and the pack) are not an ambiguity the language leaves open. This is the reading the
        // builder's template choice always had, now stated by the checker.
        std::vector<size_t> fixedArity;
        for (size_t index : logical) {
            const FunctionType *signature = resolution.candidates[index].signature;
            if (signature == nullptr || !signature->hasRest()) {
                fixedArity.push_back(index);
            }
        }
        if (!fixedArity.empty() && fixedArity.size() < logical.size()) {
            logical = std::move(fixedArity);
        }
    }
    if (logical.size() > 1 && effectiveSite.kind != UseSiteKind::Operator) {
        // A name's layers are not merged (design principles 14.2): a declaration of this module
        // (`print` in `debug`) shadows the ambient prelude's several forms. Choose among the
        // nearest layer that offers a fitting declaration; only two in that one layer remain an
        // ambiguity.
        int nearest = resolution.candidates[logical.front()].layer;
        for (size_t index : logical) {
            nearest = std::min(nearest, resolution.candidates[index].layer);
        }
        std::vector<size_t> atNearest;
        for (size_t index : logical) {
            if (resolution.candidates[index].layer == nearest) {
                atNearest.push_back(index);
            }
        }
        if (atNearest.size() == 1) {
            logical = std::move(atNearest);
        }
    }
    if (!logical.empty() && !resolution.undecided.empty()) {
        // A nearer layer's declaration whose fit the type layer leaves open is the one the name
        // means: a prelude form that fits is not selected past the module's own `print`, whose
        // `with` form the checker cannot settle. Leaving the call Undecided hands it to the
        // builder's group resolution, which resolves that nearer rule.
        int nearestApplicable = resolution.candidates[logical.front()].layer;
        for (size_t index : logical) {
            nearestApplicable = std::min(nearestApplicable, resolution.candidates[index].layer);
        }
        int nearestUndecided = resolution.candidates[resolution.undecided.front()].layer;
        for (size_t index : resolution.undecided) {
            nearestUndecided = std::min(nearestUndecided, resolution.candidates[index].layer);
        }
        if (nearestUndecided < nearestApplicable) {
            logical.clear();
        }
    }
    if (logical.size() > 1) {
        resolution.status = Resolution::Status::Ambiguous;
        if (effectiveSite.kind == UseSiteKind::Operator) {
            bool programPath = false;
            if (!groupRuleAmbiguity) {
                for (size_t index : logical) {
                    if (resolution.candidates[index].form != Candidate::Form::OperatorRule) {
                        programPath = true;
                        break;
                    }
                }
            }
            operatorProgram            = programPath;
            std::vector<size_t> listed = logical;
            if (programPath) {
                // The program path lists every built-in rule whose condition held, not only the
                // first of them; the group is one candidate to the count but every rule to the
                // report.
                for (size_t index : applicable) {
                    if (resolution.candidates[index].form == Candidate::Form::OperatorRule &&
                        std::ranges::find(listed, index) == listed.end()) {
                        listed.push_back(index);
                    }
                }
                std::ranges::sort(listed);
            }
            for (size_t index : listed) {
                const Candidate &candidate    = resolution.candidates[index];
                const FunctionType *signature = fits[index].nativeSignature != nullptr
                                                    ? fits[index].nativeSignature
                                                    : candidate.signature;
                if (programPath) {
                    if (candidate.form == Candidate::Form::OperatorRule) {
                        resolution.ambiguity.push_back(
                            std::format(
                                "the built-in or module operator <{}>: {}",
                                candidate.ruleUri,
                                signature != nullptr ? signature->toString() : std::string()));
                    } else {
                        const bool own = env.user != nullptr && candidate.module == env.user;
                        const std::string where =
                            candidate.moduleName.empty() || own
                                ? std::string(" (this module)")
                                : std::format(" (module '{}')", candidate.moduleName);
                        resolution.ambiguity.push_back(
                            std::format(
                                "{}: {}{}",
                                camel::core::displayNameOf(effectiveSite.name),
                                signature != nullptr ? signature->toString() : std::string(),
                                where));
                    }
                } else {
                    resolution.ambiguity.push_back(
                        std::format(
                            "{} — when {}",
                            signature != nullptr ? signature->toString() : std::string(),
                            candidate.when != nullptr ? candidate.when->text : std::string()));
                }
            }
            if (!programPath) {
                std::ranges::sort(resolution.ambiguity);
                resolution.ambiguity.erase(
                    std::unique(resolution.ambiguity.begin(), resolution.ambiguity.end()),
                    resolution.ambiguity.end());
            }
        } else {
            // A name whose applicable declarations are the functions of the program alone (no
            // generic declaration among the name's candidates, and every applicable candidate a
            // plain function with a written signature): the report lists each as the graph
            // builder's plain call path always did -- its written signature, and the condition it
            // wrote when every one of them wrote one, the conditioned list sorted. The graph
            // builder prints this list. Every other set keeps the labels the generic and value
            // paths read.
            const bool plainCall =
                std::none_of(
                    resolution.candidates.begin(),
                    resolution.candidates.end(),
                    [](const Candidate &candidate) { return candidate.isGeneric(); }) &&
                std::all_of(logical.begin(), logical.end(), [&](size_t index) {
                    const Candidate &candidate = resolution.candidates[index];
                    return candidate.form == Candidate::Form::CamelFunction &&
                           candidate.signature != nullptr;
                });
            if (plainCall) {
                const bool allConditioned =
                    std::all_of(logical.begin(), logical.end(), [&](size_t index) {
                        return resolution.candidates[index].when != nullptr;
                    });
                for (size_t index : logical) {
                    const Candidate &candidate = resolution.candidates[index];
                    std::string label          = candidate.signature->toString();
                    if (allConditioned) {
                        label += " — when " + candidate.when->text;
                    }
                    resolution.ambiguity.push_back(std::move(label));
                }
                if (allConditioned) {
                    std::ranges::sort(resolution.ambiguity);
                }
            } else {
                for (size_t index : logical) {
                    const Candidate &candidate = resolution.candidates[index];
                    if (candidate.isGeneric() && candidate.signature != nullptr) {
                        // A generic call's report lists each applicable declaration as a candidate
                        // carries it: its name, its written signature and the condition it wrote.
                        // The graph builder's generic path reads this list to name the overloads
                        // that took the call (the same text its own candidate listing used).
                        std::string name;
                        if (candidate.node != nullptr) {
                            name = candidate.node->name();
                        } else if (candidate.declaration != nullptr) {
                            name = candidate.declaration->name;
                        }
                        std::string label = name + ": " + candidate.signature->toString();
                        if (candidate.when != nullptr) {
                            label += " — when " + candidate.when->text;
                        }
                        resolution.ambiguity.push_back(std::move(label));
                        continue;
                    }
                    std::string label = candidate.ruleUri;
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
            }
        }
    } else if (logical.size() == 1) {
        // One candidate is definitely applicable. Another candidate whose condition the type
        // layer cannot decide does not make the call undecided: the builder selected the
        // applicable one before (`name(Graph)` beside the condition-guarded `name::<F>(f)`).
        // Undecided stays for the call with no applicable candidate whose fit is still open.
        resolution.status   = Resolution::Status::Selected;
        resolution.selected = static_cast<int>(logical.front());
    } else if (
        logical.empty() && resolution.undecided.empty() && resolution.unmetConditions.empty()) {
        resolution.status = Resolution::Status::NoMatch;
    } else if (logical.empty() && !resolution.unmetConditions.empty()) {
        resolution.status = Resolution::Status::UnmetCondition;
    }
    if (logical.empty() && effectiveSite.kind == UseSiteKind::Call && !effectiveSite.operatorSite) {
        // A condition the checker read and found to be a declaration error (not a bool, an
        // ordinary name, a runtime value) is the call's answer when no candidate applies: the
        // record names the declaration, the outcome, the subject, the detail and the condition
        // node, so the builder only reports it. An undecided candidate for another reason keeps
        // the call Undecided for the stages that can decide it. Operators and value sites keep
        // their own selection paths.
        for (const size_t index : resolution.undecided) {
            if (fits[index].conditionProblem.outcome != gct::WhenOutcome::None) {
                resolution.conditionProblem = fits[index].conditionProblem;
                resolution.status           = Resolution::Status::ConditionError;
                break;
            }
        }
    }

    if (resolution.selected >= 0) {
        const Candidate &candidate = resolution.candidates[resolution.selected];
        Fit &fit                   = fits[static_cast<size_t>(resolution.selected)];
        if (!site.explicitTypes.types.empty() && signatureOf(candidate) != nullptr &&
            signatureOf(candidate)->withTypesCount() > 0) {
            camel::utils::phase::count("typecheck.overload.binding_with_type", 1);
        }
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
        if (candidate.templateDecl != nullptr && fit.generic) {
            resolution.instanceGeneric    = true;
            resolution.instanceBindings   = fit.bindings;
            const FunctionType *signature = signatureOf(candidate);
            if (signature != nullptr) {
                // The selected candidate's constas values include the defaults the binding plan
                // completes; the raw call site does not carry them yet.
                UseSite constSite = effectiveSite;
                if (plan != nullptr && plan->applies && !plan->unresolved) {
                    BoundArguments bound;
                    if (completeForCandidate(*plan, effectiveSite, candidate, bound)) {
                        constSite.withArgs = std::move(bound.withArgs);
                        constSite.normArgs = std::move(bound.normArgs);
                    }
                }
                const ConstantBindings known = knownFor(candidate, fit, constSite, env);
                for (const uint16_t index : signature->constasIndices()) {
                    const std::string name(signature->argNameAt(index));
                    if (name.empty()) {
                        continue;
                    }
                    for (const auto &[knownName, value] : known.values) {
                        if (knownName == name && value.known && value.value != nullptr) {
                            resolution.instanceConstas.emplace(name, value);
                            break;
                        }
                    }
                }
            }
        }
        resolution.resultType = selectedResultType(effectiveSite, candidate, fit, env);
        FunctionType *selectedSignature =
            fit.nativeSignature != nullptr ? fit.nativeSignature : signatureOf(candidate);
        if (fit.generic && selectedSignature != nullptr) {
            FunctionType *bound = substituteFunctionType(selectedSignature, fit.bindings);
            if (bound != nullptr) {
                selectedSignature = bound;
            }
        }
        resolution.selectedSignature = selectedSignature;
        // Every selected call records the signature the graph reads: the declaration resolver's
        // answer for a selected operator rule or native generic declaration (asked once here), the
        // selected signature for the other forms. The graph builder reads this record and asks no
        // resolver.
        resolution.graphSignature = selectedSignature;
        if (candidate.form == Candidate::Form::OperatorRule ||
            candidate.form == Candidate::Form::NativeGeneric) {
            FunctionType *graph = graphSignatureForSelectedCall(
                effectiveSite,
                candidate,
                fit,
                selectedSignature,
                env);
            if (candidate.form == Candidate::Form::NativeGeneric || graph != nullptr) {
                resolution.graphSignature = graph;
            }
            // A native declaration whose result is computed from its arguments (an autodiff
            // transform giving back the function it builds) is read by the graph through what its
            // arguments' bodies state. The result type is the exit of that same signature: the
            // fit's own result was computed before the arguments' effects were read and keeps their
            // clauses open, and a call through that value then finds no summary to read.
            if (candidate.form == Candidate::Form::NativeGeneric &&
                resolution.graphSignature != nullptr && resolution.graphSignature->hasExitType()) {
                Type *graphExit = resolution.graphSignature->exitType();
                if (typeStageStated(graphExit)) {
                    resolution.resultType = graphExit;
                }
            }
        }
        // A resource-generic template's instance identity (its effect arguments included) is
        // recorded here, from the values the call gives each open parameter. The builder builds
        // that identity and does not name the instance from its own reading of the arguments.
        recordResourceEffectBindings(effectiveSite, plan, candidate, resolution, env);
        resolution.filledDefaults = fit.defaultFills;
        // A call that reaches an operator group by its name (`print`, `slice`, `len`) records the
        // same group identity as an operator written as one: the graph builder's group path and
        // the shared evaluator read the selected rule through it. The site kind stays Call.
        if (effectiveSite.kind == UseSiteKind::Operator || effectiveSite.operatorSite) {
            gct::TypedTree::ResolvedOperator identity;
            identity.group     = candidate.operGroup;
            identity.ruleIndex = candidate.ruleIndex;
            identity.uri       = candidate.ruleUri;
            identity.oper      = candidate.operGroup != nullptr
                                     ? candidate.operGroup->operAt(candidate.ruleIndex)
                                     : camel::core::kNoOper;
            identity.funcType           = resolution.selectedSignature;
            identity.graphSignature     = resolution.graphSignature;
            identity.ruleEntity         = candidate.nativeRule;
            identity.declaration        = candidate.declaration;
            identity.native             = candidate.form == Candidate::Form::OperatorRule;
            identity.negated            = negated;
            resolution.resolvedOperator = identity;
        }
    } else {
        resolution.pending = anyGenericUndecided || provisional;
        if (provisional) {
            resolution.resultType = provisionalResult;
        }
    }
    // A program overload somewhere in the set makes the graph builder take its program-overload
    // path: when the arguments fit only built-in rules whose conditions all failed, that path is
    // what reports the unmet conditions (its wording names the rule, not the grouped call). The
    // ambiguity of two conditional group rules is the one report the grouped path keeps, so it
    // is not marked here.
    if (resolution.status == Resolution::Status::UnmetCondition) {
        for (const Candidate &candidate : resolution.candidates) {
            if (candidate.form != Candidate::Form::OperatorRule &&
                candidate.form != Candidate::Form::OperatorGroup) {
                resolution.operatorProgram = true;
                break;
            }
        }
    }
    resolution.operatorProgram = resolution.operatorProgram || operatorProgram || unmetProgram;
    // A value position a single declaration stands in and the fit could not fill: the record
    // states the parameter the declaration leaves without a default and the declaration it
    // belongs to, so the graph builder reports the position from the fit's own answer instead of
    // fitting it again (expressions 6.1; design principles 6.4). Only one candidate: several
    // declarations leave the report to the name's own reading.
    if (effectiveSite.kind == UseSiteKind::Value &&
        resolution.status == Resolution::Status::NoMatch && resolution.candidates.size() == 1 &&
        fits.size() == 1 && fits.front().fillRefusal.has_value()) {
        const Candidate &candidate = resolution.candidates.front();
        // A value the program bound (`let f = ...`, a parameter) has no declaration to fill:
        // only a written declaration or template fills from its defaults.
        if (candidate.declaration == nullptr && candidate.templateDecl == nullptr) {
            return resolution;
        }
        const FunctionType *declared =
            candidate.signature != nullptr
                ? candidate.signature
                : (candidate.templateDecl != nullptr ? candidate.templateDecl->funcType : nullptr);
        std::string declaration;
        if (candidate.declaration != nullptr) {
            declaration = candidate.declaration->name;
        }
        if (declaration.empty() && candidate.templateDecl != nullptr) {
            declaration = candidate.templateDecl->name;
        }
        if (declaration.empty()) {
            declaration = effectiveSite.name;
        }
        if (declared != nullptr && !declaration.empty()) {
            resolution.refusedFill = gct::TypedTree::ResolutionRecord::RefusedFill{
                *fits.front().fillRefusal,
                declared,
                declaration};
        }
    }
    if (resolution.selected >= 0) {
        resolution.argumentExpectations =
            fits[static_cast<size_t>(resolution.selected)].argumentExpectations;
        // The selected declaration's parameter types, with the instance's type variables solved,
        // are the positions each argument is wanted in. The fit captures a position while it is
        // still binding and therefore leaves an argument whose parameter mentions a variable that
        // a later argument solves without one; the selected instance states it. A value with a
        // more precise type of its own keeps that type: the cell says what the position wants and
        // the builder converts only where the argument's own type does not stand in it.
        const FunctionType *instance = resolution.selectedSignature;
        if (instance != nullptr) {
            const auto recordPositions =
                [&](const std::vector<ArgView> &args, bool with, size_t fixed, size_t nameBase) {
                    for (size_t index = 0; index < args.size(); ++index) {
                        const ArgView &arg = args[index];
                        // A default the declaration completed is the parameter's own value and
                        // takes no position: the call did not write it there.
                        if (arg.fromDefault) {
                            resolution.argumentExpectations[arg.node] = nullptr;
                            continue;
                        }
                        size_t slot = index;
                        if (arg.name.has_value()) {
                            if (!instance->hasArgNames()) {
                                continue;
                            }
                            bool found = false;
                            for (size_t p = 0; p < fixed; ++p) {
                                if (std::string(instance->argNameAt(nameBase + p)) == *arg.name) {
                                    slot  = p;
                                    found = true;
                                    break;
                                }
                            }
                            if (!found) {
                                continue;
                            }
                        } else if (index >= fixed) {
                            // A pack argument after the fixed parameters takes no position.
                            resolution.argumentExpectations[arg.node] = nullptr;
                            continue;
                        }
                        Type *position =
                            with ? instance->withTypeAt(slot) : instance->normTypeAt(slot);
                        const auto stated = resolution.argumentExpectations.find(arg.node);
                        // A written literal whose position was open when the call read it keeps
                        // its own default type: the instance can only restate the type that
                        // literal itself gave, and a position restating it would let the literal
                        // grow past the type it defaults to (`9223372036854775808` as an int).
                        // The fit's own cell is the position the call stated at that read.
                        if ((stated == resolution.argumentExpectations.end() ||
                             stated->second == nullptr) &&
                            arg.literalData && arg.type != nullptr && position != nullptr &&
                            isConcrete(arg.type) && position == arg.type) {
                            resolution.argumentExpectations[arg.node] = nullptr;
                            continue;
                        }
                        resolution.argumentExpectations[arg.node] =
                            position != nullptr && isConcrete(position) ? position : nullptr;
                    }
                };
            const size_t fixedWith = instance->hasWithRest() && instance->withTypesCount() > 0
                                         ? instance->withTypesCount() - 1
                                         : instance->withTypesCount();
            const size_t fixedNorm = instance->normTypesCount() - (instance->hasRest() ? 1 : 0) -
                                     instance->normConstasCount();
            recordPositions(effectiveSite.withArgs, true, fixedWith, 0);
            recordPositions(effectiveSite.normArgs, false, fixedNorm, instance->withTypesCount());
        }
    } else if (
        resolution.status == Resolution::Status::Undecided && !resolution.undecided.empty()) {
        // Every candidate still open is built for this call. An argument keeps a position only
        // where all of them state the same one; a position any candidate leaves open is none.
        const auto &first = fits[resolution.undecided.front()].argumentExpectations;
        for (const auto &[node, expected] : first) {
            bool agreed = true;
            for (const size_t index : resolution.undecided) {
                const auto &other = fits[index].argumentExpectations;
                const auto found  = other.find(node);
                if (found == other.end() || found->second != expected) {
                    agreed = false;
                    break;
                }
            }
            resolution.argumentExpectations.emplace(node, agreed ? expected : nullptr);
        }
    }
    return resolution;
}

namespace {

type_vec_t operatorRangeRetryTypes(
    const Resolution &resolution, const std::vector<ArgView> &args, Type *rangeValue,
    Type *rangeArray) {
    // The group's own rules are asked, as the graph builder's range retry asks them: a program
    // overload of the name is not part of this entrance. A declared array position whose element
    // is left open takes the array the range converts to; a body-less rule with no typed
    // declaration (the index/slice forms) states the same by its subscript form.
    if (rangeValue == nullptr || rangeArray == nullptr) {
        return {};
    }
    type_vec_t entered;
    bool changed = false;
    for (size_t i = 0; i < args.size(); ++i) {
        Type *type = args[i].type;
        entered.push_back(type);
        if (type == nullptr || !type->equals(rangeValue)) {
            continue;
        }
        for (const Candidate &candidate : resolution.candidates) {
            if (candidate.form != Candidate::Form::OperatorRule) {
                continue;
            }
            const FunctionType *declared = signatureOf(candidate);
            const auto *resolver =
                static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
            if (declared == nullptr && resolver != nullptr) {
                declared = resolver->declaredSignature();
            }
            if (declared == nullptr || i >= declared->normTypesCount()) {
                if (i != 0 || candidate.operGroup == nullptr) {
                    continue;
                }
                const std::optional<camel::core::OperId> rule =
                    camel::core::OperatorTable::instance().lookup(candidate.ruleUri);
                if (!rule.has_value()) {
                    continue;
                }
                const camel::ops::SubscriptForm form =
                    camel::core::OperatorTable::instance().subscriptFormOf(*rule);
                if (form == camel::ops::SubscriptForm::Index ||
                    form == camel::ops::SubscriptForm::Slice) {
                    entered[i] = rangeArray;
                    changed    = true;
                    break;
                }
                continue;
            }
            if (rangeEntersArray(declared->normTypeAt(i), type, rangeValue, rangeArray)) {
                entered[i] = rangeArray;
                changed    = true;
                break;
            }
        }
    }
    return changed ? entered : type_vec_t{};
}

} // namespace

Resolution resolveOverload(const UseSite &site, const ResolveEnv &env) {
    // A standalone value made by binding `with` arguments (`f<w>`) is a partial application. It
    // is not a call stage: its binding is one value, and its exact/entering passes are tried
    // inside the value's own candidate set.
    const bool partial =
        site.kind == UseSiteKind::Value && !site.withArgs.empty() && site.normArgs.empty();
    if (partial) {
        camel::utils::phase::count("typecheck.overload.binding_partial", 1);
        const std::vector<Candidate> candidates = collectCandidates(site, env);
        // A generic template value may name the `with` parameters it binds (generics 5.2). When
        // the position is a concrete function type and every `with` parameter is written, the
        // template is specialized to an ordinary function value; the name selects the parameter
        // while it is still a template. Every other named binding keeps the undecided record the
        // builder reports as WithArgumentInValue (an ordinary function value carries no names).
        bool namedTemplateValue =
            site.expected != nullptr && isConcrete(site.expected) && !candidates.empty();
        for (const Candidate &candidate : candidates) {
            namedTemplateValue = namedTemplateValue && candidate.isGeneric();
        }
        for (const ArgView &arg : site.withArgs) {
            if (arg.name.has_value() && !namedTemplateValue) {
                camel::utils::phase::count("typecheck.overload.undecided_binding", 1);
                return undecidedResolution(candidates, 0);
            }
        }
        Resolution exact = resolveStage(site, env, 0, &candidates, nullptr, false);
        if (exact.status == Resolution::Status::NoMatch) {
            Resolution entering = resolveStage(site, env, 0, &candidates, nullptr, true);
            if (entering.status != Resolution::Status::NoMatch) {
                exact = std::move(entering);
            }
        }
        if (exact.status == Resolution::Status::Undecided) {
            camel::utils::phase::count("typecheck.overload.undecided_binding", 1);
        }
        return exact;
    }
    if (site.kind != UseSiteKind::Call && site.kind != UseSiteKind::Operator) {
        return resolveStage(site, env, 0);
    }

    // Binding happens once, before the overload stages, over the whole candidate set: names choose
    // one position per argument and the plan records which positions each declaration's defaults
    // may complete. No candidate is selected and no diagnostic is produced here; an unplaceable
    // name is Undecided and the old builder keeps its own report.
    UseSite collectSite = site;
    if (site.kind == UseSiteKind::Operator && camel::core::isInequalityOperatorGroup(site.name)) {
        collectSite.name = std::string(camel::core::equalityOperatorGroup());
    }
    const std::vector<Candidate> candidates = collectCandidates(collectSite, env);
    BindingPlan plan                        = planBinding(site, candidates);
    // A name reached through `using namespace` has no declaration list here: the row is the
    // namespace row, and which module supplies the name is the graph builder's lookup. With no
    // candidates the checker has not answered the call, not answered "no match"; that stays
    // Undecided so the builder's own lookup resolves it.
    if (candidates.empty() && site.row.opened) {
        return undecidedResolution(candidates, 0);
    }
    if (plan.applies && plan.unresolved) {
        camel::utils::phase::count("typecheck.overload.undecided_binding", 1);
        return undecidedResolution(candidates, 0);
    }
    if (plan.applies) {
        if (plan.named) {
            camel::utils::phase::count("typecheck.overload.binding_named", 1);
        }
        if (plan.hadOrdinaryDefaultFill) {
            camel::utils::phase::count("typecheck.overload.binding_default", 1);
        }
        if (plan.hadWithDefaultFill) {
            camel::utils::phase::count("typecheck.overload.binding_with_default", 1);
        }
        if (plan.hasRest) {
            camel::utils::phase::count("typecheck.overload.binding_rest", 1);
        }
    }
    // Rule ③'s retry: a Range enters an array position only where no candidate takes the Range
    // itself. The first reading is the call as written (`rangesEnter` false); a call no candidate
    // takes at all is read again with a Range in an array position entering the array the range
    // answers with (`sort(0..n)` with `xs: T[]`), while a call a Range overload takes
    // (`map(r: Range)` beside `map(xs: T[])`) is already answered and is not tried both ways,
    // which would make every such call ambiguous.
    Resolution resolution = resolveStage(site, env, 0, &candidates, &plan, false, false);
    if (site.kind == UseSiteKind::Call &&
        (resolution.status == Resolution::Status::NoMatch ||
         resolution.status == Resolution::Status::UnmetCondition)) {
        Type *rangeValue = env.candidates != nullptr ? env.candidates->rangeValueType() : nullptr;
        const auto isRangeArg = [&](Type *type) {
            return rangeValue != nullptr && type != nullptr && type->equals(rangeValue);
        };
        bool hasRange = false;
        for (const ArgView &arg : site.normArgs) {
            hasRange = hasRange || isRangeArg(arg.type);
        }
        for (const ArgView &arg : site.withArgs) {
            hasRange = hasRange || isRangeArg(arg.type);
        }
        if (hasRange) {
            Resolution withRange = resolveStage(site, env, 0, &candidates, &plan, false, true);
            if (withRange.status != Resolution::Status::NoMatch &&
                withRange.status != Resolution::Status::UnmetCondition) {
                resolution = std::move(withRange);
            }
        }
        // A name that reaches an operator group by name (`(0 .. 10)->stream`, `range->len`) is an
        // ordinary call (design principles 14.2) whose group rules are asked by their own
        // resolvers, and those rules are not asked with a Range in an array position (`fitCall`
        // is not the path that answers them). The operator's own retry -- a Range in a position
        // the rule writes as an array enters the array it answers with -- is made here, as the
        // operator-written call makes it, after the literal and form retries that call gets
        // later in this function.
        if (site.operatorSite &&
            (resolution.status == Resolution::Status::NoMatch ||
             resolution.status == Resolution::Status::UnmetCondition) &&
            env.candidates != nullptr) {
            type_vec_t rangeTypes = operatorRangeRetryTypes(
                resolution,
                site.normArgs,
                env.candidates->rangeValueType(),
                env.candidates->rangeArrayType());
            if (!rangeTypes.empty()) {
                UseSite rangeSite = site;
                for (size_t i = 0; i < rangeTypes.size(); ++i) {
                    rangeSite.normArgs[i].type = rangeTypes[i];
                }
                Resolution retried = resolveStage(rangeSite, env, 0, &candidates, &plan);
                if (retried.status != Resolution::Status::NoMatch &&
                    retried.status != Resolution::Status::UnmetCondition) {
                    resolution = std::move(retried);
                }
            }
        }
    }
    if (site.kind == UseSiteKind::Call) {
        // Entering is tried only after the written types leave a definite no-match: a stage that
        // selects, is ambiguous, or cannot decide stops the stages, and an undecided candidate
        // never falls through to the next stage.
        if (resolution.status != Resolution::Status::NoMatch &&
            resolution.status != Resolution::Status::UnmetCondition) {
            return resolution;
        }
        Resolution stage1 = resolveStage(site, env, 1, &candidates, &plan);
        if (stage1.status != Resolution::Status::NoMatch) {
            // An entering stage that leaves only an open candidate and no failed condition reads
            // the written arguments more narrowly than the written stage did. The call still has
            // the conditions the written arguments failed (`array::sum` on non-numeric elements
            // beside its axis form, whose required `with` the call leaves out): report those
            // rather than an undecided call whose open candidate no argument fixes.
            if (stage1.status == Resolution::Status::Undecided &&
                resolution.status == Resolution::Status::UnmetCondition &&
                stage1.unmetConditions.empty()) {
                return resolution;
            }
            return stage1;
        }
        Resolution stage2 = resolveStage(site, env, 2, &candidates, &plan);
        if (stage2.status != Resolution::Status::NoMatch) {
            if (stage2.status == Resolution::Status::Undecided &&
                resolution.status == Resolution::Status::UnmetCondition &&
                stage2.unmetConditions.empty()) {
                return resolution;
            }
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
                // The builder repeats the adaptation to report the literal refusal, so the
                // record says the adaptation is this call's reading even though no candidate
                // could be selected.
                Resolution rejected     = undecidedResolution(resolution.candidates, 0);
                rejected.initialAdapted = true;
                return rejected;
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
                resolution     = resolveStage(workingSite, env, 0, &candidates, &plan);
            }
        }
    }
    resolution.initialAdapted = initialChanged;
    if (resolution.status == Resolution::Status::Selected) {
        return resolution;
    }
    if (resolution.status != Resolution::Status::NoMatch &&
        resolution.status != Resolution::Status::UnmetCondition) {
        return resolution;
    }

    // Entering an operator's arguments into the parameter positions the same way a call's are:
    // after the written types leave a definite no-match (`len('abc')`, `reinterp<...>(f)` where
    // the literal or the generic argument enters a parameter). The builder's old operator
    // selection tried the same entering pass for program overloads before its literal retry.
    for (const int stage : {1, 2}) {
        Resolution entered     = resolveStage(workingSite, env, stage, &candidates, &plan);
        entered.initialAdapted = initialChanged;
        if (entered.status != Resolution::Status::NoMatch) {
            return entered;
        }
    }

    // A failed operator call is asked again with a literal operand in the other operand's type.
    // The retry is a whole resolution, so a candidate it selects is the record; a retry that
    // leaves a condition unmet falls through, as the builder's does.
    UseSite literalSite              = workingSite;
    OperandAdaptation retriedLiteral = adaptOperatorOperands(literalSite.normArgs, env, true);
    if (retriedLiteral.applicable) {
        if (retriedLiteral.rejected) {
            Resolution rejected          = undecidedResolution(resolution.candidates, 0);
            rejected.initialAdapted      = initialChanged;
            rejected.literalRetryAdapted = true;
            return rejected;
        }
        type_vec_t current;
        for (const ArgView &arg : literalSite.normArgs) {
            current.push_back(arg.type);
        }
        if (!sameOperandTypes(retriedLiteral.types, current)) {
            for (size_t i = 0; i < retriedLiteral.types.size(); ++i) {
                literalSite.normArgs[i].type = retriedLiteral.types[i];
            }
            Resolution retried = resolveStage(literalSite, env, 0, &candidates, &plan);
            if (retried.status != Resolution::Status::NoMatch &&
                retried.status != Resolution::Status::UnmetCondition) {
                // Only a selected answer moves the builder's argument types with the retry: an
                // ambiguity reports the arguments the call wrote, as the builder's retry did.
                if (retried.status == Resolution::Status::Selected) {
                    retried.literalRetryAdapted = true;
                }
                retried.initialAdapted = initialChanged;
                return retried;
            }
        }
    }

    // A range in a position a rule writes as an array reaches that rule through the range's
    // conversion, after the literal retry and before the form retry, as the graph builder asks
    // it. The range's value and array types come from the prelude's own declarations through
    // the candidate source; the rules asked here are the operator group's, not a program
    // overload of the name.
    Type *rangeValue = env.candidates != nullptr ? env.candidates->rangeValueType() : nullptr;
    Type *rangeArray = env.candidates != nullptr ? env.candidates->rangeArrayType() : nullptr;
    type_vec_t rangeTypes =
        operatorRangeRetryTypes(resolution, workingSite.normArgs, rangeValue, rangeArray);
    if (!rangeTypes.empty()) {
        UseSite rangeSite = workingSite;
        for (size_t i = 0; i < rangeTypes.size(); ++i) {
            rangeSite.normArgs[i].type = rangeTypes[i];
        }
        Resolution retried = resolveStage(rangeSite, env, 0, &candidates, &plan);
        if (retried.status != Resolution::Status::NoMatch &&
            retried.status != Resolution::Status::UnmetCondition) {
            retried.initialAdapted = initialChanged;
            return retried;
        }
    }
    type_vec_t formTypes;
    if (enterOperatorForms(resolution, workingSite.normArgs, formTypes)) {
        UseSite formSite = workingSite;
        for (size_t i = 0; i < formTypes.size(); ++i) {
            formSite.normArgs[i].type = formTypes[i];
        }
        Resolution retried = resolveStage(formSite, env, 0, &candidates, &plan);
        if (retried.status != Resolution::Status::NoMatch &&
            retried.status != Resolution::Status::UnmetCondition) {
            retried.initialAdapted = initialChanged;
            return retried;
        }
    }
    return resolution;
}

} // namespace camel::compile::typecheck
