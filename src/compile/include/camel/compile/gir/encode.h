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

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <cstdint>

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
/// call, a BIND's target, a function constant and a recorded dependency of such a graph are written
/// by name. A graph id absent from the map is not a table entry and the references to it stay by
/// value. `rootModule` names the module whose declarations the entry program's root keeps in its
/// subgraph list (`GCGraph::subGraphs`): the root's list drops a subgraph another module's
/// environment row names, which that module's table holds, and keeps a graph no row names (a graph
/// the root wrote at its top level). No encode of a program of its own passes it: such an encode's
/// roots are functions, whose subgraphs are the graphs written inside them. `extraRoots` are
/// compile graphs the program holds besides
/// what the root reaches (a unit's declared functions, which the environment tables name whether
/// or not anything calls them); each is encoded with its reachable closure, at its own id or a
/// fresh one as above, and none of them becomes the program's root.
///
/// `preloaded` names graphs the caller has already bound into `program` from the bodies of units
/// the cache served (a program of its own -- a rule instance's, a definition's, a pass's -- gets
/// the graphs its roots reach from the containers before the encode, see
/// `Builder::encodeOwnProgramRoots` and `Builder::loadUnitBodies`): the encode of such a graph is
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
///
/// A static function value this encode makes carries the table the program derives for its graph
/// (`Program::enclosingTable`) from the set the program has; a program whose tables are attached
/// after its graphs are built uses the deferring form below and makes those values once the tables
/// are in.
void encodeToRuntimeProgram(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds                                       = nullptr,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys = nullptr,
    const std::vector<graph_ptr_t> &extraRoots                                       = {},
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded =
        nullptr,
    bool placeholderBodiesLoadLater                                      = false,
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers     = nullptr,
    const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers = nullptr);

/// The function values of a program's static areas, left for after the program's tables exist.
/// This encode builds the graphs with those static slots null; the program's tables are built
/// from the graphs the program holds (a cache hit's bodies included), and
/// `materializeDeferredFunctionValues` then makes each value with the table of the graph that
/// holds its graph. The set must outlive the encode it came from and be materialized before the
/// program is read.
class DeferredFunctionValues {
  public:
    DeferredFunctionValues();
    ~DeferredFunctionValues();
    DeferredFunctionValues(const DeferredFunctionValues &)            = delete;
    DeferredFunctionValues &operator=(const DeferredFunctionValues &) = delete;

    struct Impl;

  private:
    friend std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
        const graph_ptr_t &rootGraph, camel::runtime::Program &program,
        const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
        const std::vector<graph_ptr_t> &extraRoots,
        std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers,
        const std::string *rootModule, const std::vector<graph_ptr_t> *rootSubGraphs);
    friend std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
        const std::vector<graph_ptr_t> &roots, camel::runtime::Program &program,
        camel::runtime::GraphIdAllocator *freshIds,
        const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
        const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded,
        bool placeholderBodiesLoadLater, std::vector<camel::runtime::GCGraph *> *encodedRoots,
        std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers,
        const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers);
    friend void materializeDeferredFunctionValues(
        const camel::runtime::Program &program, DeferredFunctionValues &deferred);
    std::unique_ptr<Impl> impl_;
};

/// `rootSubGraphs` is the root's own subgraph list when the root is shared with other programs:
/// only those subgraphs are reached, so a declaration another program laid on the root is not
/// encoded into this one. Null reads the root's own list.
std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
    const graph_ptr_t &rootGraph, camel::runtime::Program &program,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys = nullptr,
    const std::vector<graph_ptr_t> &extraRoots                                       = {},
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers                 = nullptr,
    const std::string *rootModule                                                    = nullptr,
    const std::vector<graph_ptr_t> *rootSubGraphs                                    = nullptr);

/// The same deferred encode for a program of its own with its own graph numbers: each root is
/// encoded as `encodeToRuntimeProgram` would encode it, with `preloaded` bodies and the tables
/// the caller attaches after the encode. When `encodedRoots` is given, each non-null root's
/// runtime graph is appended to it in the order the roots were given.
std::unique_ptr<DeferredFunctionValues> encodeToRuntimeProgramDeferringFunctionValues(
    const std::vector<graph_ptr_t> &roots, camel::runtime::Program &program,
    camel::runtime::GraphIdAllocator *freshIds,
    const std::unordered_map<camel::runtime::GraphId, std::string> *directCalleeKeys,
    const std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded,
    bool placeholderBodiesLoadLater, std::vector<camel::runtime::GCGraph *> *encodedRoots = nullptr,
    std::unordered_map<std::uint32_t, std::uint32_t> *encodedNumbers     = nullptr,
    const std::unordered_map<std::uint32_t, std::uint32_t> *fixedNumbers = nullptr);

/// Makes the static function values `deferred` holds, with the tables the program now has.
void materializeDeferredFunctionValues(
    const camel::runtime::Program &program, DeferredFunctionValues &deferred);

} // namespace camel::compile::gir
