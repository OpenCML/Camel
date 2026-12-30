// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key. The declaration-side type
 * checker and the graph builder both call these: the checker asks for an instance before walking
 * its body, the builder asks for the same key when it builds the instance's graph. The text the
 * manifest row carries and the text the table is keyed by come from this one place.
 */

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/data/base.h"
#include "camel/core/type/typevar.h"

#include "generics.h"

namespace camel::compile::typecheck {

using camel::core::data::data_ptr_t;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::core::type::type_bindings_t;

/// The value of a `constas` constant as an instance key carries it: strings quoted, so that
/// `f("w")` is `f<"w">`; a float is its bits in hex; a tuple, struct or array is the text of its
/// members by the same rule, so two values that differ are two texts at every depth. The same
/// text is written for a constant wherever a key carries one
/// (`camel/compile/gir#Builder::templateInterfaceFacts`).
std::string constasTextOf(const data_ptr_t &data);

/// The same value as a person reads it in an instance name and a report: a float is the shortest
/// decimal that reads back as the same value of its own type, and a value built from values is
/// the text of its members by that rule; no key is made from this text.
std::string constasDisplayTextOf(const data_ptr_t &data);

/// The type parameters of a declaration in the order it writes them: its head (`::<...>`) names,
/// then the type variables only its signature names, in the order the signature writes them. This
/// is the list an instance's type arguments and the arguments a written `::<...>` binds follow.
std::vector<std::string>
declarationTypeParametersOf(const std::vector<std::string> &headParams, FunctionType *funcType);

/// The same list for a template the checker holds, read from its declaration.
inline std::vector<std::string> declarationTypeParametersOf(const Template &tmpl) {
    return declarationTypeParametersOf(tmpl.headParams, tmpl.funcType);
}

/// The instance's own bindings in the order the declaration writes its arguments: its type
/// parameters first, in declaration order (`declarationTypeParametersOf`), then the template and
/// resource bindings its parameters name, in parameter order (`with` parameters first, then the
/// ordinary ones), then any other own binding the current rule keeps. A binding of an enclosing
/// instance (an outer binding) and a dependent-value binding are not arguments. The instance's
/// name, its diagnostic label, its key and the manifest row all list the bindings in this order.
std::vector<std::pair<std::string, Type *>> instanceOrderedBindings(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings);

/// The instance's own type bindings (not the outer bindings of an enclosing instance, and not a
/// dependent-value binding) and its `constas` values in the order the declaration writes them
/// (`instanceOrderedBindings`; `typeParameterNames` is `declarationTypeParametersOf`). Each type
/// argument is the binding's identity text (`typeIdentityText`, or `resourceBindingIdentityText`
/// for a resource position): the type's cross-process name, so two modules' same-named types are
/// two arguments. The texts are what the key is made from and what the manifest row carries.
void instanceArgumentsOf(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings,
    const std::map<std::string, data_ptr_t> *constas, std::vector<std::string> &typeArgs,
    std::vector<std::string> &constArgs);

/// The same type bindings as a report or an instance name shows a reader: the printed spelling of
/// each binding (`toString`, or `resourceBindingText` for a resource position), in the same order
/// `instanceArgumentsOf` lists them. No key is made from these texts; an instance's name and a
/// diagnostic's label are.
void instanceDisplayArgumentsOf(
    const FunctionType *funcType, const std::vector<std::string> &typeParameterNames,
    const type_bindings_t &outerBindings, const type_bindings_t &bindings,
    std::vector<std::string> &typeArgs);

/// The full key of one instance: its canonical text and the argument texts the text was made
/// from. `moduleIdentity` is the declaration module's identity; `qualifiedName` its template's
/// qualified name inside the module; `funcType` its declared signature; `overload` its ordinal.
/// The type arguments are identity texts (`instanceArgumentsOf`). The declared signature stays the
/// printed spelling: the key already names the template's module, and within one module the
/// overload ordinal is the template's place among same-name, same-signature declarations, so the
/// signature distinguishes nothing across modules here; it is read by readers of the row.
/// `declarationIdentity` and `enclosingInstance` are the two extra fields of a template written in
/// a body (see `encodeInstanceKey`), empty for a module's top-level template.
InstanceKey instanceKeyOf(
    std::string_view moduleIdentity, std::string_view qualifiedName, const FunctionType *funcType,
    std::string_view overload, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    const std::vector<std::string> &typeParameterNames, std::string_view declarationIdentity = {},
    std::string_view enclosingInstance           = {},
    const std::vector<std::string> *expandedArgs = nullptr);

/// The concrete signature of one rest/with-rest call expansion: the declaration's parameters at
/// the call's types, each pack replaced by the tuple of the types its arguments took -- the same
/// tuple the argument type table of the instance key lists. `withPackTypes` and `restPackTypes`
/// are the types the `with` pack's and the rest pack's arguments took, in argument order (empty
/// for the pack the declaration does not have). `constas` names the compile-time parameters the
/// call fixes (the values are already in `bindings`/`extents`). Null when a parameter type is not
/// concrete or a `constas` value is missing: the call cannot be expanded at these types.
camel::core::type::OpenFunctionType *restCallSignature(
    const FunctionType *signature, const type_bindings_t &bindings,
    const camel::core::type::ExtentValues &extents,
    const std::vector<camel::core::type::Type *> &withPackTypes,
    const std::vector<camel::core::type::Type *> &restPackTypes,
    const std::map<std::string, data_ptr_t> &constas, camel::core::type::Type *exitType);

/// Which side asked the instance table for a body. The checker may ask for a generic call's
/// instance before walking the call; the builder's requests are the fallback for everything the
/// checker leaves to it.
enum class InstanceRequestOrigin : std::uint8_t { Gir, Checker };

/// The origin of the instance request running on this thread. Text outside an
/// `InstanceRequestScope` reads as the builder's.
InstanceRequestOrigin currentInstanceRequestOrigin();

/// Marks the instance requests made while this object is alive as the checker's.
class InstanceRequestScope {
  public:
    explicit InstanceRequestScope(InstanceRequestOrigin origin);
    ~InstanceRequestScope();
    InstanceRequestScope(const InstanceRequestScope &)            = delete;
    InstanceRequestScope &operator=(const InstanceRequestScope &) = delete;

  private:
    InstanceRequestOrigin previous_;
};

/// False when the key is already open on this thread, its template already has eight instances
/// open, or the walk is 128 deep; such a request is left for the builder.
bool canWalkInstance(const std::string &key, const camel::compile::Template *tmpl);

/// Holds one instance open for the life of a checker-triggered walk.
class InstanceWalkScope {
  public:
    InstanceWalkScope(const std::string &key, const camel::compile::Template *tmpl);
    ~InstanceWalkScope();
    InstanceWalkScope(const InstanceWalkScope &)            = delete;
    InstanceWalkScope &operator=(const InstanceWalkScope &) = delete;

  private:
    std::string key_;
    const camel::compile::Template *tmpl_;
};

} // namespace camel::compile::typecheck