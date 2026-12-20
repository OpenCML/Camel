// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Where the overload resolver gets the candidates a name's row does not spell as source
 * declarations: the native declarations of the module, the entities an import brings, and the
 * built-in layer's rules and functions.
 *
 * The source hands back declaration-level candidates only -- a declaration, a signature, a `when`
 * condition, an operator group or one of its rules. It never hands back a graph, and the checker
 * never asks it to build one. The graph builder's adapter is the one place that reads graphs, and
 * only to name the declaration a graph was made from.
 */

#pragma once

#include "overload.h"

namespace camel::compile::typecheck {

class OverloadCandidateSource {
  public:
    virtual ~OverloadCandidateSource() = default;

    /// The candidates an ordinary name has beyond what the name table's row spells:
    ///  - `imported`: the entity the module's imports bring under `name`;
    ///  - `builtin`: the built-in / prelude layer's functions and rules under `name`.
    /// The caller passes each flag only when the first row holding the name is that layer; with
    /// both false it asks for the current module's own native entity, which the row's ordinary
    /// declarations do not spell.
    virtual std::vector<Candidate> nameCandidates(
        const camel::core::module::Module &user, const std::string &name, bool imported,
        bool builtin) = 0;

    /// The candidates of one operator group: the current module's own declarations and native
    /// rules, the imported operator overloads, and the built-in / prelude layer, in that layer
    /// order. The source returns declarations, entities and rules only; the ordinary call, value
    /// and predicate paths do not ask it.
    virtual std::vector<Candidate>
    operatorCandidates(const camel::core::module::Module &user, const std::string &group) = 0;
};

} // namespace camel::compile::typecheck