// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The loading half of a unit body: turn the graph blocks a body carries into graphs of a program.
 *
 * This is the core the graph builder calls when it takes a unit from the cache:
 * `unitBodyLoadable()` answers true, and a container that carries a body is a `Hit` when the
 * builder can load it. What this file decides is only how the blocks of one body become graphs:
 *
 *  - every graph block is decoded by the runtime graph block format and bound under the program
 *    number its unit-local id has in this load: a declared graph (segment 0) at `firstGraphId +
 *    localId`, an instance graph (segment 1) at the number its placement names. A placement that
 *    says the program already holds the instance's graph binds nothing for that graph: the copy the
 *    program holds is the instance, and the body's copy is not bound again;
 *  - a callee of the unit is resolved through the unit's own number table, never through a number
 *    frozen into the body. A callee of another unit is resolved only when the caller passes the
 *    targets that unit's table gave; without them an external callee is refused, as are an object
 *    constant, a graph outside the unit and a graph that is not executable;
 *  - the target program is the one the caller names, and it is expected to be a context's reserved
 *    program: binding a graph into a manager-owned program gives that graph the context's fact
 *    store, and validation derives the graph's control regions through it. A `Program` made outside
 *    any context has no fact store; validation refuses a graph with no tree rather than skipping
 *    the check. The graphs are validated after every one is bound, because the call, edge and port
 *    checks read the callees.
 *
 * The unit root is linked when the caller passes one: the function graphs a unit body carries have
 * the unit root as their owner, and a load that names the already-existing root binds them to it.
 * A load without one leaves that owner invalid, which is what a body loaded before its top-level
 * segment exists needs. The canonical form does not read the owner. A block whose
 * type-specialization root or inline source is the unit root is refused until a root is passed.
 *
 * Failure leaves the target program as it was before this call started, apart from graphs this
 * call already bound: `Program` has no unbind operation. A caller that treats a failed load as a
 * miss therefore discards the program it was loading into. A trial load (see the last parameter
 * of `loadUnitBodyIntoProgram`) is the exception the caller can undo: it clears those slots itself
 * with `Program::bind(id, nullptr)` and reuses the program the context reserved for it.
 */

#pragma once

#include "camel/compile/cache/unit_body.h"
#include "camel/core/graph_id.h"
#include "camel/runtime/graph_block.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime {
class Program;
class GCGraph;
class EnvTable;
} // namespace camel::runtime

namespace camel::core::type {
struct StableTypeContext;
}

namespace camel::compile::cache {

struct UnitBodyLoadResult {
    bool loaded = false;
    /// One line saying which graph and field refused the load, or the validator's sentence.
    std::string detail;
    /// The graphs bound into the target program, indexed by the body's unit-local graph id: the
    /// top-level graphs first (declared, then instance), then the nested graphs in pre-order. A
    /// nested graph under an instance the program already holds is not loaded and its entry is
    /// null. Empty when the body has no graphs; filled only when `loaded` is true.
    std::vector<camel::runtime::GCGraph *> graphs;
    /// The function values of the bound blocks that wait for the target program's tables (see
    /// `GraphBlockDeferredFunctionValue`): a load with no `functionTable` leaves every top-level
    /// static slot that holds a function value empty and records how to fill it once the program
    /// holds its tables (`fillGraphBlockFunctionValues`). Empty when every slot was built by the
    /// load.
    std::vector<camel::runtime::GraphBlockDeferredFunctionValue> deferredFunctionValues;
};

/// Loads every graph of `body` into `program`, numbering the unit's declared graphs from
/// `firstGraphId`: segment-0 graph `localId` takes `firstGraphId + localId`. `firstGraphId` must be
/// a valid graph number and each segment's graphs must be numbered from 0 without gaps, segment 0
/// first (the canonical form `decodeUnitBody` produces). `instancePlacements` holds one placement
/// per segment-1 graph, in ordinal order: the program number the instance table gave the instance
/// and whether the program already holds it. It must be empty for a body with no instance graph,
/// and one entry per instance graph otherwise; a placement of a held instance must name a graph the
/// program holds, and a placement of a new instance a free number. With no placements at all a body
/// with instance graphs is refused: nothing gives those graphs a program number.
/// `unitRoot`, when valid, must already be a graph of `program` -- unless this is a trial load
/// (`requireUnitRootInProgram` false), which only records the root number as the owner token; the
/// graphs the body owns through the unit root are linked to it. `kInvalidGraphId` leaves that
/// owner invalid.
///
/// `nestedGraphNumbers` holds one program number per nested graph of the body, in the body's
/// unit-local order (the nested graphs follow the top-level ones in pre-order, the same order
/// `resolveUnitBody` and `attachUnitBodyOrigins` use). It must be empty for a body with no nested
/// graph and one entry per nested graph otherwise. A nested graph is one of this unit's own: it is
/// neither a declared graph nor an instance, so nothing else places it -- the caller allocates its
/// number the way it allocates an instance's. A nested graph under an instance the program already
/// holds is not loaded: its number is ignored (it is zero), its slot in `graphs` is null, and the
/// graphs written inside the held instance are the ones the held graph already has.
///
/// `resolvedCallees`, when non-empty, holds one target list per graph, in the body's unit-local
/// order (declared, instance, then nested in pre-order), as `resolveUnitBody` produces it. It is
/// what lets a callee of another unit be loaded: the target's `programGraphNumber` is the graph
/// number the block's reference table entry takes. Empty keeps the unit-local-only load: a callee
/// of another unit is refused. A provided list must have one entry per graph, and every target
/// must agree with the callee it resolves. The callees of an instance graph the program already
/// holds are not read: the held graph keeps the callees it was built with, and a row of its body
/// (a nested graph under it took no number) is neither checked nor bound.
///
/// The body's interface bytes and its segment count are not read here. A graph must name a segment
/// the body has, and every graph block must be a function graph of this slice's format.
///
/// `typeContext`, when given, resolves the named struct and enum declarations the body's type
/// table describes. A named type with no resolver, or one the resolver cannot find, refuses the
/// load: the blocks cannot be rebuilt from a type the reader does not hold, and guessing one would
/// make a cached graph mean something else.
///
/// `originIds` is the body's source-origin table materialized in this process: index 0 is no
/// origin and `originIds[i]` is the origin id of the body's origin `i`, as
/// `materializeUnitBodyOrigins` returns it. A graph block carries no node origins, so a load with
/// `originIds` binds each node's and region's body-origin index to the id here; a load of a body
/// with an origin table and no ids refuses a graph whose origins name a record. A body with no
/// origins can be loaded with no ids as before.
///
/// `requireUnitRootInProgram` true is the load a hit uses: the root the caller names is a graph of
/// the program it is loading into, as the paragraphs above say. False is a trial load before the
/// program the hit will use exists: the root number is only the owner token the body's blocks
/// carry, and the checks these loads run do not read it, so the caller may try a body before it
/// binds its root. A trial load's target must still be a context-reserved program (see the file
/// comment). A failed trial leaves its graphs in the slots it bound; the caller clears them and
/// keeps the program.
///
/// `functionTable`, when given, is the table a function value of a block carries when the program
/// maps neither the value's graph nor the graph whose slot holds it to one. A load with none (a
/// unit body is loaded before the program's tables are built) leaves the static slots that hold
/// function values empty and returns how to fill them in `deferredFunctionValues`; the caller
/// fills them once the program holds its tables (`fillGraphBlockFunctionValues`).
///
/// `envNameNumber`, when given, resolves a by-name function constant's environment-table key to
/// the program number of the graph the key names (`environmentFunctionNumbers`, the manifest rows
/// the tables are built from). The block stores the key; the load resolves it, and a key whose
/// graph is not bound yet -- a graph of this unit not bound, or a graph another unit of the same
/// load binds later -- leaves the value waiting (`deferredFunctionValues`) for the key to resolve
/// once the program holds its graphs and tables. A key the resolver knows no number for leaves the
/// value waiting too, and the fill refuses it naming the key if the program still holds no graph
/// for it; a trial load passes no resolver at all and keeps every by-name value waiting. A
/// declaration fact that names a graph by a table key resolves through the same map; a trial load
/// leaves such a graph unnamed (the load a hit uses resolves every key).
UnitBodyLoadResult loadUnitBodyIntoProgram(
    const UnitBody &body, camel::runtime::GraphId firstGraphId, camel::runtime::Program &program,
    camel::runtime::GraphId unitRoot = camel::runtime::kInvalidGraphId,
    std::span<const std::vector<UnitBodyCalleeTarget>> resolvedCallees = {},
    const camel::core::type::StableTypeContext *typeContext            = nullptr,
    std::span<const std::uint32_t> originIds = {}, bool requireUnitRootInProgram = true,
    std::span<const UnitBodyInstancePlacement> instancePlacements               = {},
    std::span<const std::uint32_t> nestedGraphNumbers                           = {},
    const camel::runtime::EnvTable *functionTable                               = nullptr,
    std::function<std::optional<std::uint32_t>(std::string_view)> envNameNumber = {});

} // namespace camel::compile::cache