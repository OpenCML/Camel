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

    /// Operator candidates are not gathered yet: this returns no candidate and the operator path
    /// stays unwired until its own change wires it. The ordinary call, value and predicate paths
    /// above do not use it.
    virtual std::vector<Candidate>
    operatorCandidates(const camel::core::module::Module &user, const std::string &group) = 0;
};

} // namespace camel::compile::typecheck