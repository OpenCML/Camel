// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a graph's reference table and its static function values are described with: the role bits
 * of a reference-table entry (`GCGraphRefRole`), an entry a builder supplies (`GCGraphRef`), and
 * the answer `GCGraph::staticFunctionGraphOf` gives (`GCStaticFunctionAnswer`), with the target a
 * function value names (`GCStaticFunctionTarget`). A reader of one of these is not a reader of
 * the graph layout, so they live outside graph.h, which forward-declares them.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/core/symbol.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

class Function;

namespace camel::runtime {

class GCGraph;

/// The roles of an entry of a graph's reference table (bit flags; one graph can have several).
/// A by-value entry no role names is a graph this one holds as a value (a lambda, a branch arm, a
/// nested declaration): the table says what it refers to, and "which one is a subgraph" is read
/// from the graph's cold record (`subGraphs`), not from a role.
enum GCGraphRefRole : uint8_t {
    kGraphRefCallee = 1 << 0, // a dependency: called by a FUNC node, a BIND target, or recorded
    kGraphRefStatic = 1 << 2, // the graph of a function constant of the static area
    kGraphRefRule   = 1 << 3, // the graph a declaration tag of the graph names (a derivative rule)
};

/// One entry of a graph's reference table as a builder supplies it. A by-value entry names the
/// graph by its id; a by-name entry names an environment-table entry by its encoded key, interned
/// as a symbol, and has no graph id. The two are distinct references even when the name currently
/// resolves to the same graph. A direct call, a bind's target, a function constant, a recorded
/// dependency and a declaration tag's rule that name a graph the environment tables hold are
/// written by name; a graph the tables do not name (a lambda, a nested graph, a transform's graph)
/// stays by value.
struct GCGraphRef {
    GraphId id              = kInvalidGraphId;
    camel::core::SymId name = camel::core::kEmptySym;
    uint8_t roles           = 0;

    bool byName() const { return name != camel::core::kEmptySym; }
};
static_assert(std::is_trivially_copyable_v<GCGraphRef>);

/// What `GCGraph::staticFunctionGraphOf` answered: the graph a function constant names, or the
/// reason it named none. The reason is empty exactly when a graph was answered, so a caller cannot
/// read a graph and a reason at once.
struct GCStaticFunctionAnswer {
    const GCGraph *graph    = nullptr;
    std::string_view reason = {};

    bool hasGraph() const { return graph != nullptr; }
    /// `graph=<id>`, or `none reason=<why>`.
    std::string describe() const;
};

/// The graph a function value names, as far as it is still there. It lives in the graph space,
/// which Count mode marks from the graph-space roots: a function value a static area holds is a
/// pool constant and is not a root by itself, so a target that only the value names can be swept
/// while the value is still in the static area. `GCGraphManager` roots the values held outside the
/// pools (collectExternalValueRoots) and marks the closure they reach; a value that did not escape
/// has its target rooted by whoever still holds the graph that owns the static area, and a reader
/// that would dereference the target asks here first. A target that is gone reads as absent; the
/// value keeps what it named.
struct GCStaticFunctionTarget {
    const GCGraph *graph = nullptr;
    GraphId id           = kInvalidGraphId;
};

GCStaticFunctionTarget staticFunctionTargetOf(const ::Function &value);

} // namespace camel::runtime
