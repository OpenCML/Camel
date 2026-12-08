// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One reading of a resource clause (rebuild spec section 2.4): the text a function type or a
 * body-less declaration writes after its signature becomes the one representation of
 * camel/core/resource_set.h, and the same representation spells that text back. The parsers, the
 * formatters, code generation, `std::cml` printing and the pass-spec reader call this one place
 * instead of each deciding for itself what an entry means.
 *
 * What an entry means, read against the parameter list of the function type the clause is attached
 * to: a name that is one of those parameters is a resource variable (`ResourceKey::parameter`), and
 * any other name is a resource by the name it is written under (`ResourceKey::external`) --
 * resolving that name to what a declaration gave it belongs to the steps that read the
 * declarations, not here. An entry with `var` is a write and one without is a read. `pure` is the
 * shorthand for "only *", and a clause with neither `uses` nor `pure` is open.
 *
 * `panic` and `spelling` are written inside the same clause but are not accesses: a clause that
 * writes one of them and no `uses` promises nothing about resources, so it reads as open and the
 * two words are reported beside the clause rather than inside it.
 */

#pragma once

#include <span>
#include <string>
#include <string_view>

#include "camel/core/resource_set.h"

namespace camel::parse::ast {
class ResourceClauseLoad;
}

namespace camel::parse {

/// A clause as the one representation reads it, plus the two words that belong to the clause but
/// name no access (`panic`, `spelling`).
struct ClauseReading {
    core::sem::resource::ResourceClause clause;
    bool panic    = false;
    bool spelling = false;
};

/// Reads the clause of a function type or a body-less declaration into the one representation.
/// `written` is the clause the syntax made, or null when the type wrote none. `parameters` are the
/// parameter names of that function type, in order (`with` parameters first, then the ordinary
/// ones, the numbering a call uses): an entry naming one of them is a resource variable, any other
/// entry is a resource by the name it is written under. A clause that writes `pure` beside `uses`
/// is read as `pure` -- the two together are refused where the clause is declared, before this
/// reading.
ClauseReading readResourceClause(
    const ast::ResourceClauseLoad *written, std::span<const std::string_view> parameters);

/// The clause's text, from the same representation: nothing for an open clause, `pure`, or
/// `uses a, var b`. A `parameter` key is written with the name `parameters` gives it. An `only`
/// clause is written with the representation's own spellings of its selectors (`only [*]`), which
/// is the form the grammar reads back once it grows to the selector list.
std::string spellResourceClause(
    const core::sem::resource::ResourceClause &clause,
    std::span<const std::string_view> parameters);

} // namespace camel::parse