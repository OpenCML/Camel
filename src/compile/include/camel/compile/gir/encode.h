// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Compile-side graph -> frozen graph export entrypoints.
 *
 * Runtime graph materialization is a compile-side responsibility. Keep the
 * API here rather than on `Graph` itself so the mutable compile graph object
 * does not own runtime-export behavior.
 */

#pragma once

#include "types.h"

#include <string>
#include <unordered_map>

namespace camel::runtime {
class Program;
class GraphIdAllocator;
class EnvTable;
class GCGraph;
}

namespace camel::compile::gir {

const void *compileGraphOpaque(const graph_ptr_t &graph);
/// Encodes the graphs reachable from `rootGraph` into runtime graphs and binds them in
/// `program`, with the entry as its root. A runtime graph has the GraphId of the compile graph it
/// comes from; with `freshIds` it takes a new one from there instead, for a second encoding of
/// compile graphs that a program holds already (the definition graphs of operators), so that
/// one program never holds two graphs of an id. `directCalleeKeys` maps a compile graph's runtime
/// id to the encoded environment-table key of its top-level function or instance; a direct FUNC
/// call to such a graph is written by name. A graph id absent from the map is not a table entry
/// and its direct calls stay by value. `extraRoots` are compile graphs the program holds besides
/// what the root reaches (a unit's declared functions, which the environment tables name whether
/// or not anything calls them); each is encoded with its reachable closure, at its own id or a
/// fresh one as above, and none of them becomes the program's root.
///
/// `preloaded` names graphs the caller has already bound into `program` from the bodies of units
/// the cache served (a program of its own -- a rule instance's, a definition's, a pass's -- gets
/// the graphs its roots reach from the containers before the encode, see
/// `Builder::encodeOwnProgramRoots` and `loadCachedUnitBodies`): the encode of such a graph is
/// that bound graph, at the number the caller gave it, and nothing is built for it from its
/// compile graph (the declaration graph is a placeholder the hit left without a body). Every
/// graph the encode reaches through such a graph's compile-graph closure or through a call target
/// is either preloaded too or encoded as usual.
///
/// A declaration graph a cache hit left a placeholder may be encoded only by the entry program's
/// own encode, whose bodies are loaded into the program afterwards at the declarations' numbers
/// (`placeholderBodiesLoadLater`). Every other encode is a program of its own: its bodies are
/// loaded before the encode and the encode takes them from `preloaded`, so a placeholder reached
/// outside `preloaded` is the compiler's own error and is reported as one.
void encodeToRuntimeProgram(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds                                       = nullptr,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys = nullptr,
    const std::vector<graph_ptr_t> &extraRoots                                       = {},
    const camel::runtime::EnvTable *functionTable                                    = nullptr,
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded =
        nullptr,
    bool placeholderBodiesLoadLater = false);

} // namespace camel::compile::gir
