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
void encodeToRuntimeProgram(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds                                       = nullptr,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys = nullptr,
    const std::vector<graph_ptr_t> &extraRoots                                       = {},
    const camel::runtime::EnvTable *functionTable                                    = nullptr);

} // namespace camel::compile::gir
