// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The loading half of a unit body: turn the graph blocks a body carries into graphs of a program.
 *
 * This is the core the cache's read path can call once the rest of a load exists. It is not wired
 * into the module cache yet: `unitBodyLoadable()` still answers false, a container that carries a
 * body is still read as its record and the unit is still compiled from source. What this file
 * decides is only how the blocks of one body become graphs:
 *
 *  - every graph block is decoded by the runtime graph block format and bound under the program
 *    number its unit-local id has in this load (`firstGraphId + localId`);
 *  - a callee of the unit is resolved through the unit's own number table, never through a number
 *    frozen into the body; a callee of another unit, an object constant, a graph outside the unit,
 *    the unit root and a graph that is not executable are refused;
 *  - the target program is the one the caller names, and it is expected to be a context's reserved
 *    program: binding a graph into a manager-owned program gives that graph the context's fact
 *    store, and validation derives the graph's control regions through it. A `Program` made outside
 *    any context has no fact store; validation refuses a graph with no tree rather than skipping
 *    the check. The graphs are validated after every one is bound, because the call, edge and port
 *    checks read the callees.
 *
 * A load does not link the unit root: the function graphs a unit body carries have the unit root
 * as their owner, and the slice that loads them leaves that owner invalid. The canonical form does
 * not read the owner; a later slice that builds a unit's top-level segment binds the root and
 * passes its number here so the owner can be linked. A block whose type-specialization root or
 * inline source is the unit root is refused until that slice exists.
 *
 * Failure leaves the target program as it was before this call started, apart from graphs this
 * call already bound: `Program` has no unbind operation. A caller that treats a failed load as a
 * miss therefore discards the program it was loading into.
 */

#pragma once

#include "camel/compile/cache/unit_body.h"
#include "camel/core/graph_id.h"

#include <string>
#include <vector>

namespace camel::runtime {
class Program;
class GCGraph;
} // namespace camel::runtime

namespace camel::compile::cache {

struct UnitBodyLoadResult {
    bool loaded = false;
    /// One line saying which graph and field refused the load, or the validator's sentence.
    std::string detail;
    /// The graphs bound into the target program, indexed by the body's unit-local graph id. Empty
    /// when the body has no graphs; filled only when `loaded` is true.
    std::vector<camel::runtime::GCGraph *> graphs;
};

/// Loads every graph of `body` into `program`, numbering the unit's graphs from `firstGraphId`:
/// graph `localId` takes `firstGraphId + localId`. `firstGraphId` must be a valid graph number and
/// the body's local ids must be 0..count-1 in order (the canonical form `decodeUnitBody` produces).
///
/// The body's interface bytes and its segment count are not read here. A graph must name a segment
/// the body has, and every graph block must be a function graph of this slice's format.
UnitBodyLoadResult loadUnitBodyIntoProgram(
    const UnitBody &body, camel::runtime::GraphId firstGraphId, camel::runtime::Program &program);

} // namespace camel::compile::cache