// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The checker's readings at a generic instance request: the declaration's module and body
 * identity, the constas values a call fixes, the key a request is made under, the type bindings
 * the key lists in declaration order, the candidate and signature shape a request covers, the
 * rest expansion's pack arguments, constas values, guard name and result type, the concrete
 * parameters the body is checked at, the checked copy the table is asked for, and the label an
 * instance's diagnostics carry. They hold no checker state; the instance table, the walk's constas
 * frames, the opened module and the tree are passed in.
 */

#pragma once

#include "checker_helpers.h"
#include "generics.h"
#include "instantiation.h"
#include "overload.h"

#include "../const_eval.h"
#include "camel/compile/gct/node.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/compile/template.h"
#include "camel/core/data/primary.h"
#include "camel/core/error/abort.h"
#include "camel/core/module/module.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/extent.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::FunctionType;
using camel::core::type::Type;

/// The two extra identity fields of a template written inside a body: the identity of its
/// declaration node, and the key of the instance whose body it is written in (empty when that
/// body is not an instance). A module's top-level template has neither. `table` is the program's
/// instance table and `constasFrames` the walk's frames, read for the functions they hold
/// innermost last; the frame type is the checker's own.
template <typename FrameRange>
inline void instanceIdentityFields(
    const camel::compile::Template *tmpl, const InstanceTable *table,
    const FrameRange &constasFrames, std::string &declarationIdentity,
    std::string &enclosingInstance) {
    if (tmpl == nullptr) {
        return;
    }
    // The instance is the one whose copy is that body: the record of the copy the walk is in,
    // when the declaration's enclosing body is a copy, or the record of the copy of a body the
    // declaration tree names, when the walk is in it.
    const gct::Tree *funcTree = tmpl->func != nullptr ? gct::Tree::of(tmpl->func) : nullptr;
    if (funcTree == nullptr) {
        return;
    }
    const gct::Node *declaringBody = funcTree->enclosingFunctionOf(tmpl->func);
    if (declaringBody == nullptr) {
        return;
    }
    declarationIdentity           = std::to_string(funcTree->idOf(tmpl->func));
    const InstanceRecord *ownBody = table->findByBody(funcTree, funcTree->idOf(declaringBody));
    if (ownBody != nullptr && ownBody->body == declaringBody) {
        enclosingInstance = ownBody->key.text;
        return;
    }
    for (auto frame = constasFrames.rbegin(); frame != constasFrames.rend(); ++frame) {
        if (frame->function == nullptr) {
            continue;
        }
        const gct::Tree *frameTree = gct::Tree::of(frame->function);
        if (frameTree == nullptr) {
            continue;
        }
        const InstanceRecord *enclosing =
            table->findByBody(frameTree, frameTree->idOf(frame->function));
        if (enclosing != nullptr && enclosing->body == frame->function &&
            enclosing->tmpl != nullptr && enclosing->tmpl->func == declaringBody) {
            enclosingInstance = enclosing->key.text;
            return;
        }
    }
}

/// The identity text of the module that declares `tmpl`: the instance key and the rest guard
/// name the declaration by it, not by the module's short name.
std::string declaringModuleIdentityOf(const camel::compile::Template *tmpl);

/// One `constas` parameter of an instance: the compile-time value the call fixes and the
/// integer extent an extent-valued parameter reads from it, recorded the same way for an
/// ordinary call and a rest expansion.
inline void noteConstasValue(
    const std::string &name, const camel::core::data::data_ptr_t &value,
    std::map<std::string, camel::core::data::data_ptr_t> &constas,
    camel::core::type::ExtentValues &extents) {
    if (auto integer = std::dynamic_pointer_cast<camel::core::data::PrimaryData<int64_t>>(value)) {
        extents[name] = integer->data();
    } else if (
        auto integer = std::dynamic_pointer_cast<camel::core::data::PrimaryData<int32_t>>(value)) {
        extents[name] = static_cast<int64_t>(integer->data());
    }
    constas.emplace(name, value);
}

/// The instance key one use asks for: the declaring module's identity, the template's
/// qualified name, signature, overload and outer bindings, the call's bindings and constas,
/// and the declaration and enclosing instance of a template written in a body; a rest
/// expansion adds the expanded argument type table (`expandedArgs`). `table` and `constasFrames`
/// are the program's instance table and the walk's constas frames, passed in.
template <typename FrameRange>
inline InstanceKey instanceKeyAtUse(
    const std::string &declaringModule, const camel::compile::Template *tmpl,
    const camel::core::type::type_bindings_t &fullBindings,
    const std::map<std::string, camel::core::data::data_ptr_t> &constas, const InstanceTable *table,
    const FrameRange &constasFrames, const std::vector<std::string> *expandedArgs = nullptr) {
    std::string declarationIdentity;
    std::string enclosingInstance;
    instanceIdentityFields(tmpl, table, constasFrames, declarationIdentity, enclosingInstance);
    return instanceKeyOf(
        declaringModule,
        tmpl->qualifiedName,
        tmpl->funcType,
        tmpl->overload,
        tmpl->outerBindings,
        fullBindings,
        &constas,
        declarationTypeParametersOf(*tmpl),
        declarationIdentity,
        enclosingInstance,
        expandedArgs);
}

/// Inserts a type binding where the graph builder binds it while it walks the parameters (the
/// `with` parameters, then the ordinary ones; a pattern's variables in the order the pattern
/// writes them): the instance key reads the bindings in that order, so the checker's key and
/// the builder's key carry the same argument list.
inline void insertTypeBindingInDeclarationOrder(
    camel::core::type::type_bindings_t &bindings, camel::core::type::FunctionType *signature,
    const std::string &name, camel::core::type::Type *type) {
    std::vector<std::string> order;
    const std::size_t withCount = signature->withTypesCount();
    for (std::size_t i = 0; i < withCount + signature->normTypesCount(); ++i) {
        camel::core::type::Type *pattern =
            i < withCount ? signature->withTypeAt(i) : signature->normTypeAt(i - withCount);
        std::vector<std::string> vars;
        camel::compile::gct::collectTypeVarsWithoutPlaceholders(pattern, vars);
        for (const std::string &var : vars) {
            if (std::find(order.begin(), order.end(), var) == order.end()) {
                order.push_back(var);
            }
        }
    }
    const auto at = std::find(order.begin(), order.end(), name);
    if (at == order.end()) {
        bindings.emplace_back(name, type);
        return;
    }
    for (auto it = bindings.begin(); it != bindings.end(); ++it) {
        const auto other = std::find(order.begin(), order.end(), it->first);
        if (other != order.end() && other > at) {
            bindings.insert(it, std::make_pair(name, type));
            return;
        }
    }
    bindings.emplace_back(name, type);
}

/// The type variables a template declares, in the order the resolver's type bindings follow:
/// the head parameters, then the variables its signature writes.
inline std::vector<std::string>
templateTypeVariableNames(const Candidate &candidate, const camel::compile::Template *tmpl) {
    std::vector<std::string> names = candidate.headParams;
    if (tmpl != nullptr && tmpl->funcType != nullptr) {
        std::vector<std::string> fromSignature;
        camel::compile::gct::collectTypeVarsWithoutPlaceholders(tmpl->funcType, fromSignature);
        for (const std::string &name : fromSignature) {
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
    }
    return names;
}

/// Ask the candidate source for the checked copy of one instance, under the checker's walk
/// scope, request origin and catch. The ordinary instance (built from the declaration's
/// signature and the call's bindings) and the rest expansion (built from the open call
/// signature) differ only in `request`; a throw answers no copy, and the caller decides what
/// that leaves unrecorded.
template <typename Request>
inline gct::node_ptr_t requestCheckedInstance(
    const camel::compile::Template *tmpl, const std::string &guardKey, gct::TypedBodySource *source,
    Request &&request) {
    try {
        InstanceRequestScope requestScope(InstanceRequestOrigin::Checker);
        InstanceWalkScope walkScope(guardKey, tmpl);
        return request(source);
    } catch (const camel::core::error::BuildAbortException &) {
        // The check reported what it refused and stopped this copy.
        return nullptr;
    } catch (const camel::compile::const_eval::EvalFailure &) {
        // A value the check cannot evaluate at build time settles nothing here.
        return nullptr;
    }
}

/// Whether a candidate is one this stage checks an instance copy of: a generic or ordinary Camel
/// function (not a native entity or an operator rule, not decorated), with the declaration's
/// function, written signature and module present.
inline bool
instanceCandidateCheckable(const Candidate &candidate, const camel::compile::Template *tmpl) {
    if ((candidate.form != Candidate::Form::CamelGeneric &&
         candidate.form != Candidate::Form::CamelFunction) ||
        candidate.native || candidate.decorated) {
        return false;
    }
    return tmpl->func != nullptr && tmpl->funcType != nullptr && tmpl->module != nullptr &&
           candidate.signature != nullptr;
}

/// Whether a signature carries a rest pack of either kind (an ordinary pack or a `with` pack).
inline bool hasRestShape(const FunctionType *signature) {
    return signature != nullptr && (signature->hasRest() || signature->hasWithRest());
}

/// Whether a call with these declared and fit signatures is a rest/with-rest expansion this stage
/// covers: both rest-shaped, not both an ordinary and a `with` pack, and no `constas` parameter
/// in the `with` pack.
inline bool restCallSupported(const FunctionType &signature, const FunctionType &fitSignature) {
    if (!hasRestShape(&signature) || !hasRestShape(&fitSignature) ||
        (signature.hasRest() && signature.hasWithRest())) {
        return false;
    }
    return signature.withConstasCount() == 0 && fitSignature.withConstasCount() == 0;
}

/// Whether the call's bindings carry a resource: a resource instance is the builder's to build.
inline bool bindsInstanceResources(const camel::core::type::type_bindings_t &instanceBindings) {
    for (const auto &[name, bound] : instanceBindings) {
        (void)bound;
        if (name.starts_with("$resources:")) {
            return true;
        }
    }
    return false;
}

/// Whether a selected call is a rest expansion this stage checks: a checkable candidate at its
/// first, unadapted resolution, not a pipe or `when` owner, with no outer bindings, both
/// signatures rest-shaped and no resource binding. Anything else is left to the builder, which
/// expands the rest call from the declaration's own body.
inline bool restRequestEligible(
    const UseSite &site, const Resolution &resolution, const Candidate &candidate,
    const camel::compile::Template *tmpl, const gct::Tree &tree) {
    if (site.node == nullptr || tree.isPipe(site.node) || site.whenOwner != nullptr) {
        return false;
    }
    if (resolution.stage != 0 || resolution.initialAdapted) {
        return false;
    }
    if (!tmpl->outerBindings.empty()) {
        return false;
    }
    if (!instanceCandidateCheckable(candidate, tmpl)) {
        return false;
    }
    return restCallSupported(*tmpl->funcType, *candidate.signature) &&
           !bindsInstanceResources(resolution.instanceBindings);
}

/// Where a rest/with-rest expansion's packs stand and the argument types they take: the fixed
/// counts before each pack and the types of the arguments the pack takes, in argument order. A
/// pack's members are the arguments from its position on; the other parameter list has no pack
/// and none are taken from it. The expanded argument type table of the instance key is the pack's
/// table: the `with` pack's when the declaration has one, otherwise the ordinary pack's.
struct RestPacks {
    bool withPack             = false;
    bool hasRest              = false;
    std::size_t fixedWith     = 0;
    std::size_t fixedOrdinary = 0;
    std::vector<Type *> withTypes;
    std::vector<Type *> restTypes;
    const std::vector<Type *> &expanded() const { return withPack ? withTypes : restTypes; }
};

/// The packs of a rest/with-rest call: where the fixed arguments end in each parameter list and
/// the types the completed arguments from there on take.
inline RestPacks restPacksOf(
    const FunctionType *signature, const std::vector<ArgView> &withArgs,
    const std::vector<ArgView> &normArgs) {
    RestPacks packs;
    const std::size_t withCount = signature->withTypesCount();
    const std::size_t normCount = signature->normTypesCount();
    packs.withPack              = signature->hasWithRest();
    packs.hasRest               = signature->hasRest();
    packs.fixedWith             = packs.withPack ? (withCount > 0 ? withCount - 1 : 0) : withCount;
    packs.fixedOrdinary =
        packs.withPack ? normCount : (packs.hasRest && normCount > 0 ? normCount - 1 : normCount);
    if (packs.withPack) {
        for (std::size_t k = packs.fixedWith; k < withArgs.size(); ++k) {
            packs.withTypes.push_back(withArgs[k].type);
        }
    }
    if (packs.hasRest) {
        for (std::size_t k = packs.fixedOrdinary; k < normArgs.size(); ++k) {
            packs.restTypes.push_back(normArgs[k].type);
        }
    }
    return packs;
}

/// The expanded argument type table of a rest/with-rest instance key: the identity texts of the
/// arguments the pack takes, in argument order.
inline std::vector<std::string> expandedArgumentTypes(const std::vector<Type *> &packTypes) {
    std::vector<std::string> expanded;
    expanded.reserve(packTypes.size());
    for (Type *type : packTypes) {
        expanded.push_back(camel::core::type::typeIdentityText(type));
    }
    return expanded;
}

/// The compile-time values a rest expansion's call fixes: each `constas` parameter's argument,
/// by name and integer extent, read from the completed ordinary arguments the same way an
/// ordinary call records them. False when a `constas` parameter stands in the `with` pack, writes
/// no name or has no argument, or its argument is not a literal value the call wrote (or a value
/// the walk holds for a name); entries noted before a false are the caller's to discard.
inline bool restConstasValues(
    const FunctionType *signature, const std::vector<ArgView> &normArgs,
    std::map<std::string, camel::core::data::data_ptr_t> &constas,
    camel::core::type::ExtentValues &extents) {
    const std::size_t withCount = signature->withTypesCount();
    for (const uint16_t index : signature->constasIndices()) {
        const std::string name(signature->argNameAt(index));
        if (index < withCount) {
            return false;
        }
        const std::size_t position = index - withCount;
        if (name.empty() || position >= normArgs.size()) {
            return false;
        }
        const ArgView &argument = normArgs[position];
        // A `constas` argument is a literal the call wrote or a value the walk holds for a
        // `constas` parameter the body passes on by name.
        if (!argument.value.known || argument.value.value == nullptr) {
            return false;
        }
        noteConstasValue(name, argument.value.value, constas, extents);
    }
    return true;
}

/// The result type a rest expansion is checked with: the resolver's concrete result, or the
/// instance's concrete exit when the resolver left it open. A declaration that writes no result
/// type (`tree_map`'s match over its shape) states it by its body at the call (`fromBody`), and a
/// written result the instance still leaves open is not guessed here.
struct RestExit {
    Type *type    = nullptr;
    bool fromBody = false;
};

/// The result type of a rest expansion: `resolved` is the resolution's result, `instanceType` the
/// declaration instantiated with the call's bindings and `signature` the declared signature.
inline RestExit
restExitOf(Type *resolved, const FunctionType *instanceType, const FunctionType *signature) {
    Type *exitType = resolved;
    if (exitType == nullptr || !checker_helpers::isConcrete(exitType)) {
        exitType =
            instanceType->hasExitType() && checker_helpers::isConcrete(instanceType->exitType())
                ? instanceType->exitType()
                : nullptr;
    }
    return {exitType, exitType == nullptr && !signature->hasExitType()};
}

/// The guard name a rest expansion is checked under: the declaration's module identity, qualified
/// name and overload, and the call's concrete declared signature, so two modules' same-named
/// types are two guards.
inline std::string restGuardKeyOf(
    const std::string &declaringModule, const camel::compile::Template *tmpl,
    const FunctionType *signature) {
    return "rest:" + declaringModule + ":" + tmpl->qualifiedName + "#" + tmpl->overload + ":" +
           camel::core::type::typeIdentityText(signature);
}

/// Whether every parameter of an instance is concrete: the `with` parameters, then the ordinary
/// ones. The parameters must be concrete before the body can be checked; the result type may
/// still be a `typeof` placeholder, a `match type` waiting for a value, or a result the body is
/// the one to settle. `instanceFunction` computes it from the checked copy.
inline bool parametersAreConcrete(const FunctionType *type) {
    if (type == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < type->withTypesCount(); ++i) {
        if (!checker_helpers::isConcrete(type->withTypeAt(i))) {
            return false;
        }
    }
    for (std::size_t i = 0; i < type->normTypesCount(); ++i) {
        if (!checker_helpers::isConcrete(type->normTypeAt(i))) {
            return false;
        }
    }
    return true;
}

/// The secondary location a diagnostic raised in an instance body carries: the instance's
/// name and arguments, at the call that asked for it. The builder writes this beside errors
/// its own instance walk reports; the checker writes it when its selection walk is the one
/// that reports a capture error in the body, so the error keeps the same location.
inline std::string instanceDiagnosticLabel(
    const camel::compile::Template *tmpl, const InstanceKey &key,
    const camel::core::type::type_bindings_t &bindings,
    const std::map<std::string, camel::core::data::data_ptr_t> &constas) {
    const auto joined = [](const std::vector<std::string> &parts) {
        std::string text;
        for (const std::string &part : parts) {
            text += (text.empty() ? "" : ", ") + part;
        }
        return text;
    };
    // The instance's name in the report is the printed spelling of its arguments, not the
    // identity texts its key is made from: a reader is shown `show<P>`, not the key's
    // `show<@entry/left.cml::P>`.
    std::vector<std::string> types;
    instanceDisplayArgumentsOf(
        tmpl->funcType,
        declarationTypeParametersOf(*tmpl),
        tmpl->outerBindings,
        bindings,
        types);
    types.insert(types.end(), key.constArgs.begin(), key.constArgs.end());
    const std::string instanceName = tmpl->name + "<" + joined(types) + ">";
    std::string bindingsText;
    for (const auto &[name, bound] : instanceOrderedBindings(
             tmpl->funcType,
             declarationTypeParametersOf(*tmpl),
             tmpl->outerBindings,
             bindings)) {
        bindingsText += (bindingsText.empty() ? "" : ", ") + name + " = " + bound->toString();
    }
    std::string constasText;
    if (tmpl->funcType != nullptr) {
        const std::size_t withParams = tmpl->funcType->withTypesCount();
        for (std::size_t i = 0; i < withParams + tmpl->funcType->normTypesCount(); ++i) {
            if (i < withParams ? !tmpl->funcType->withIsConstasAt(i)
                               : !tmpl->funcType->normIsConstasAt(i - withParams)) {
                continue;
            }
            const std::string name(tmpl->funcType->argNameAt(i));
            const auto found = constas.find(name);
            if (found == constas.end()) {
                continue;
            }
            constasText +=
                (constasText.empty() ? "" : ", ") + name + " = " + constasTextOf(found->second);
        }
    }
    const std::string instanceArguments = bindingsText.empty()  ? constasText
                                          : constasText.empty() ? bindingsText
                                                                : bindingsText + ", " + constasText;
    return std::format(
        "in the instance '{}' of the generic function '{}' with {}, instantiated by the call",
        instanceName,
        tmpl->name,
        instanceArguments);
}

} // namespace camel::compile::typecheck
