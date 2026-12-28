// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The link table of the units a program has loaded, and the step that links a read-back unit to it.
 *
 * Loading a body's graphs (`unit_body_load.h`) gives a program graphs but not a program: a graph of
 * the unit is owned by the unit's top-level segment, and a callee of another unit has to land on
 * the graph that unit got in this program. This file is where those two links are made:
 *
 *  - the unit's graphs are numbered at the final program numbers their load reserved, and the
 *    unit root, which the caller already holds in the program, becomes their owner;
 *  - a callee of the unit lands on one of those numbers, and a callee of another unit is resolved
 *    through the table of the units the program already holds;
 *  - after a successful link the unit is in the table, under its module key, with the program
 *    numbers its graphs took. A later unit that calls it resolves through that row.
 *
 * The table is on the program's side, not in a body: a body is a value that outlives no program in
 * particular, while the numbers in a row belong to one program, and a second program loading the
 * same body gives it other numbers in a table of its own.
 *
 * The unit's exports are part of the table's row: they are filled from the interface bytes the
 * body carries, with each entry's local graph id resolved to the program number that graph took in
 * this row. A body with no interface is refused. A link does not read the unit's top-level
 * segment: the root it is given already exists in the program. The slice that builds that segment
 * will call this with the root it built. Until then a unit whose top-level holds values needs that
 * other slice, and this one links a unit's function graphs to an existing root.
 */

#pragma once

#include "camel/compile/cache/unit_body.h"
#include "camel/core/graph_id.h"
#include "camel/runtime/graph_block.h"

namespace camel::core::type {
struct StableTypeContext;
}

#include <cstdint>
#include <functional>
#include <map>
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

namespace camel::compile::cache {

/// One unit whose graphs the program holds: the numbers its graphs took, and the exports whose
/// graphs the interface names. `graphs` is indexed by the unit-local id of its declared graphs and
/// `firstGraphId` is the base those numbers start at; `instanceGraphNumbers` holds one program
/// number per instance graph (segment 1, by ordinal). An instance's number is the instance table's,
/// so it can lie outside the declared range and another unit's row can name the same number for the
/// same instance.
struct LoadedUnit {
    std::string moduleKey;
    std::uint32_t graphCount             = 0;
    camel::runtime::GraphId firstGraphId = camel::runtime::kInvalidGraphId;
    std::vector<camel::runtime::GraphId> graphs;
    std::vector<std::uint32_t> instanceGraphNumbers;
    /// The interface's key for an export -- its module, qualified name and signature -- to the
    /// program graph it names. Filled from the interface the body carries.
    std::map<std::string, camel::runtime::GraphId> exports;
};

/// The units a program has linked, by module key. The table outlives one unit's load: a unit links
/// after the units it calls have linked, and the next unit resolves through the rows already here.
class LoadedUnits {
  public:
    /// The row for `moduleKey`, or null when the program holds no such unit.
    const LoadedUnit *find(std::string_view moduleKey) const;

    /// Adds a row. Refuses an empty key, a row already present, a count that disagrees with the
    /// ids, a non-contiguous id range, an instance number that is zero, repeats or lies in the
    /// declared range, and an export naming no valid graph or a graph outside this row. On refusal
    /// the table is unchanged.
    bool add(LoadedUnit unit, std::string &detail);

    /// The rows as the numberings `resolveUnitBody` reads, one per unit in key order.
    std::vector<UnitNumbering> numberings() const;

    std::size_t size() const { return units_.size(); }
    bool empty() const { return units_.empty(); }

  private:
    std::map<std::string, LoadedUnit, std::less<>> units_;
};

/// The result of linking one body. `graphs` is indexed by the body's unit-local graph id. On a
/// refusal the table is unchanged; a `Program` has no unbind operation, so a caller that treats a
/// failed link as a miss discards the program it was linking into, together with any graphs the
/// load already bound.
struct UnitLinkResult {
    bool linked = false;
    std::string detail;
    /// The row this link added. Empty when the link refused.
    LoadedUnit unit;
    std::vector<camel::runtime::GCGraph *> graphs;
    /// The function values of the linked blocks that wait for the target program's tables (see
    /// `UnitBodyLoadResult::deferredFunctionValues` and `fillGraphBlockFunctionValues`). Filled
    /// only when `linked` is true.
    std::vector<camel::runtime::GraphBlockDeferredFunctionValue> deferredFunctionValues;
};

/// Links `body` into `program`, numbering its declared graphs from `firstGraphId` and giving them
/// `unitRoot` as their owner. `unitRoot` must already be a graph of `program`; `firstGraphId`'s
/// range must be free in `program` and its ids must not collide with another row of `loaded`. The
/// body's instance graphs take the numbers `instancePlacements` gives them, one placement per
/// segment-1 graph in ordinal order: a free number is bound with the body's graph, a held one must
/// already be a graph of `program` -- the copy of the same instance another unit built or loaded --
/// and the body's copy is not bound. A body with instance graphs and no placements, or with a
/// placement on the wrong slot, is refused before a graph is bound.
///
/// `loaded` holds the units already linked in this program. `otherUnits` names units the program
/// holds that were not loaded through this table (a unit built from source in the same program);
/// their rows are used to resolve the body's callees and are not changed here. The body's own
/// module key is added as its row only after every graph is loaded and validated, so a refused
/// link leaves no row behind.
///
/// A callee of the body's unit lands on its declared graph's number (`firstGraphId + localId`), on
/// the instance graph's placed number, or on the nested graph's `nestedGraphNumbers` entry; a
/// callee of another unit lands on the target's number from the unit's row. A callee of a unit
/// neither table nor `otherUnits` holds is refused before a graph is bound. A function value in a
/// static area of a graph of this unit is written by its environment-table key when the value
/// names its graph by name (a top-level function or a generic instance of the program's tables),
/// and by value otherwise (a lambda, a transform's graph, a runtime-built graph); an object
/// constant the block carries is rebuilt by the reader from the static area's bytes. A by-name
/// value may name another unit's graph: its key is resolved through `envNameNumber`, and the target
/// program has to hold the graph the key names by the time the value is made (after this link, or
/// the link's caller fills the deferred value once the program holds its graphs). A by-value value
/// of another unit's graph is not carried by the block format and the unit compiles from source.
///
/// `nestedGraphNumbers` holds one program number per nested graph of the body, in the body's
/// unit-local order; the caller allocates them the way it allocates an instance graph's number.
/// The row this link adds holds the unit's declared and instance graphs; the nested graphs are
/// returned in `UnitLinkResult::graphs` (indexed by unit-local id) and are not part of the row.
///
/// `originIds` is the body's source-origin table materialized in this process (index 0 none), as
/// `loadUnitBodyIntoProgram` takes it; the loaded graphs bind their node and region origins to
/// these ids. The caller that also wants the graph entities' own origins registers them from the
/// flat graph list after the link.
///
/// `envNameNumber` resolves a by-name function constant's environment-table key to its program
/// graph number, as `loadUnitBodyIntoProgram` takes it: the manifest rows the tables are built
/// from (`environmentFunctionNumbers`).
UnitLinkResult linkUnitBodyIntoProgram(
    const UnitBody &body, camel::runtime::GraphId firstGraphId, camel::runtime::GraphId unitRoot,
    camel::runtime::Program &program, LoadedUnits &loaded,
    std::span<const UnitNumbering> otherUnits                                   = {},
    const camel::core::type::StableTypeContext *typeContext                     = nullptr,
    std::span<const std::uint32_t> originIds                                    = {},
    std::span<const UnitBodyInstancePlacement> instancePlacements               = {},
    std::span<const std::uint32_t> nestedGraphNumbers                           = {},
    const camel::runtime::EnvTable *functionTable                               = nullptr,
    std::function<std::optional<std::uint32_t>(std::string_view)> envNameNumber = {});

} // namespace camel::compile::cache