// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The binding stage's shapes: one plan for a use site's argument names and defaults, and the
 * completed argument list a candidate gets after the plan is applied.
 *
 * The plan is made once per call site; completion per candidate fills only defaults the selected
 * declaration writes, so a later stage never reads names or defaults again. Nothing here is a
 * record of its own: completed arguments go into the existing UseSite and ArgView shapes.
 */

#pragma once

#include "overload.h"

#include <cstddef>
#include <vector>

namespace camel::compile::typecheck {

/// One call argument list after binding: the parameter positions in order, defaults completed, and
/// (for a rest parameter) the pack arguments after the fixed ones. A pack is the arguments beyond
/// the fixed positions; it is not a parameter of its own.
struct BoundArguments {
    std::vector<ArgView> normArgs;
    std::vector<ArgView> withArgs;
    bool filledOrdinaryDefault = false;
    bool filledWithDefault     = false;
};

/// The call-site-wide result of binding names to positions. Binding happens once, before any
/// candidate is fitted, over the whole candidate set; only a default is per declaration and is
/// completed after the declaration is selected by the fit. This keeps names from being decided
/// differently by each candidate and leaves applicability and `when` to the overload stages.
struct BindingPlan {
    bool applies    = false; // the site has argument lists to bind (Call or Operator)
    bool named      = false; // the call writes at least one argument by name
    bool unresolved = false; // a name, order or gap the binding cannot place; record Undecided
    bool setPath    = false; // named call of several readable declarations (the set path)
    bool ordinaryDefaults = false; // an ordinary default may be completed (single declaration)
    bool hasRest          = false; // some candidate has an ordinary or `with` rest parameter
    bool hadOrdinaryDefaultFill = false;
    bool hadWithDefaultFill     = false;
    /// Each slot holds the index in the site's argument list that fills it, or -1 for a gap that a
    /// default may complete. Positions are numbered from 0 within each list.
    struct Slot {
        int source = -1;
    };
    std::vector<Slot> normSlots;
    std::vector<Slot> withSlots;
};

/// Plan the binding of a call site's arguments. `candidates` is the site's collected candidates;
/// names are resolved across all readable declarations and checked for agreement. It records
/// Undecided in `unresolved` instead of diagnosing, so the old builder keeps its diagnostics.
BindingPlan planBinding(const UseSite &site, const std::vector<Candidate> &candidates);

/// Complete one candidate's arguments: fixed positions from the plan, defaults from that
/// candidate's declaration, rest arguments as a pack after the fixed positions. Returns false when
/// the candidate has no default for a gap or cannot take the arguments at the fixed/pack
/// positions (the fit then records NoMatch). Never decides applicability or `when`. A declaration
/// that writes no result type states it by its body; competition between candidates does not place
/// its arguments (`requireExit`), while a caller that walks that body (the rest-call check) needs
/// the placement alone.
bool completeForCandidate(
    const BindingPlan &plan, const UseSite &site, const Candidate &candidate, BoundArguments &out,
    bool requireExit = true);

/// Whether a candidate's declaration names every parameter, so a name can mark a position (the
/// builder's `readable`). Rest signatures are not readable; a `with` rest is not an ordinary rest.
bool signatureNamesReadable(const camel::core::type::FunctionType *signature);

} // namespace camel::compile::typecheck