// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one spelling of a generic instance's argument texts and key. The declaration-side type
 * checker and the graph builder both call these: the checker asks for an instance before walking
 * its body, the builder asks for the same key when it builds the instance's graph. The text the
 * manifest row carries and the text the table is keyed by come from this one place.
 */

#pragma once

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
using camel::core::type::type_bindings_t;

/// The value of a `constas` constant as an instance name shows it: strings quoted, so that
/// `f("w")` is `f<"w">`.
std::string constasTextOf(const data_ptr_t &data);

/// The instance's own type bindings (not the outer bindings of an enclosing instance, and not a
/// dependent-value binding) and its `constas` values in the order the declaration writes them.
void instanceArgumentsOf(
    const FunctionType *funcType, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas,
    std::vector<std::string> &typeArgs, std::vector<std::string> &constArgs);

/// The full key of one instance: its canonical text and the argument texts the text was made
/// from. `moduleIdentity` is the declaration module's identity; `qualifiedName` its template's
/// qualified name inside the module; `funcType` its declared signature; `overload` its ordinal.
InstanceKey instanceKeyOf(
    std::string_view moduleIdentity, std::string_view qualifiedName, const FunctionType *funcType,
    std::string_view overload, const type_bindings_t &outerBindings,
    const type_bindings_t &bindings, const std::map<std::string, data_ptr_t> *constas);

} // namespace camel::compile::typecheck