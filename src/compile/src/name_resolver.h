// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The rows of precedence for a written name, for the two front ends that read names: the type
 * builder (`gct`) and the graph builder (`gir`). `name_layers.h` keeps the row order and the
 * several-candidates report; each chain answers a row from its own tables.
 */

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/core/source/ids.h"
#include "name_layers.h"

namespace camel::core::type {
class FunctionType;
}

namespace camel::compile {

/// What a declaration is, as a resolved name names it.
enum class NameKind : unsigned char {
    Unknown,
    Value,
    Function,
    Generic,
    Operator,
    Decorated,
    OverloadSet,
    Type,
    TypeFunction,
    Namespace,
};

/// The one walk of the name rows. Both chains use `resolve`; `name_layers.h` keeps the row order
/// and the several-candidates report.
class NameResolver {
  public:
    /// Asks the rows from `first` on, in `name_layers.h`'s order, and reports a name that means
    /// several things where the table decides it. A chain's probe answers a row from its own
    /// tables; it does not walk the rows or word an ambiguity.
    template <typename Result, typename Probe, typename Diags, typename Position>
    static RowAnswer<Result> resolve(
        NameRow first, Probe &&probe, Diags &diags, const std::string &written,
        Position &&position) {
        return answerOrReportAmbiguous(
            firstRowHolding<Result>(rowsFrom(first), std::forward<Probe>(probe)),
            diags,
            written,
            std::forward<Position>(position));
    }
};

/// `a::b` joined from a path and a name.
inline std::string
joinedName(const std::vector<std::string> &path, size_t depth, const std::string &name) {
    std::string out;
    for (size_t i = 0; i < depth; ++i) {
        out += path[i] + "::";
    }
    return out + name;
}

} // namespace camel::compile