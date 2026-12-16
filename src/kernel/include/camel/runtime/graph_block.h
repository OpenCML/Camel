// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One frozen graph as a block of bytes: what a unit body carries and what a loader turns back into
 * a graph of a target program.
 *
 * The block is self-describing and versioned. Version 1.0 freezes the columns a GCGraph has today:
 * a 28-byte node record, the four input groups Norm, With, Sync and Order, 8-byte payload words,
 * and the permission, attribute and region columns. It is deliberately not the target layout of the
 * graph model's section 4.1 (a 16-byte node, Norm/With/Ctrl and 4-byte payload words): that layout
 * is the graph model's step 3 and is not the storage this tree has. A block of version 1.x is
 * therefore a transitional format, and a tree that stores graph blocks under the target layout
 * writes version 2.
 *
 * The format is a header, a section table and named sections, all little-endian. Each section is a
 * single byte string whose length the table states; counts are checked against the section before
 * anything is allocated. A section is not a C++ object: no pointer is written. The one cached
 * operator pointer a GCOperBody can hold is a scheduler cache, not part of the node, and is written
 * as zero. The operator id, the call signature and every other payload field are written as they
 * are.
 *
 * References
 * ----------
 * A graph's reference table is a list of roles (callee, nested, static constant, rule, lineage),
 * one per entry. The block stores only the roles. Which graph an entry names is the unit body's
 * business (`UnitBodyGraph::callees`), because a program graph number is not stable across loads;
 * the loader hands the resolved graph ids to `loadGraphBlock` in that same order. A graph's owner,
 * its type-specialization root and an inline region's source graph are not entries of that table:
 * the block stores them as a unit-local graph id, the unit-root sentinel, or none.
 *
 * A loader that has no unit root yet (a program that loads a unit's function graphs before its
 * top-level segment exists) passes `kInvalidGraphId` as the unit root. A graph whose owner is the
 * unit root then arrives without an owner; the canonical form of a graph does not read the owner.
 * A graph whose owner is a local graph of the unit is linked to that graph's target id. A graph
 * whose owner, type-specialization root or inline source is outside both is refused rather than
 * silently left unresolved.
 *
 * The block carries no checksum and no signature: the container that stores it owns those. It also
 * carries no source origins, node names, parameter names or value-move records; those are cold and
 * are not part of the canonical form. A graph's function signature is stored as the `TypeId` of its
 * closed interned form (`FunctionType::closed`): the type table already holds parameter names and
 * resources in that identity, so a block names a type the process holds and is not a durable type
 * encoding by itself. Graph names, the mangled name, capture names, the implementation kernel URI
 * and the declaration facts are kept in the block's metadata.
 *
 * What encoding refuses, instead of dropping it: the unit root graph itself (a graph with no
 * owner), a graph in the non-executable state (one that has writings), an object constant in the
 * static area, and a graph-scoped reference outside the unit and its root. Loading refuses the
 * same non-executable state, any object constant, an external reference, and a missing local
 * reference. The slice that loads a unit's function graphs does not link the unit root.
 */

#pragma once

#include "camel/runtime/graph.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace camel::runtime {

/// The block's eight-byte magic: a byte no text format starts with, then "CGB".
inline constexpr std::string_view kGraphBlockMagic = "\x89"
                                                     "CGB"
                                                     "\r\n\x1a\n";

/// The block format this build writes and reads. Version 1.0 is the frozen current-column block
/// described above; it is not the target block of the graph model's section 4.1.
inline constexpr std::uint16_t kGraphBlockMajorVersion = 1;
inline constexpr std::uint16_t kGraphBlockMinorVersion = 0;

/// A graph-scoped reference in the block's metadata: a local graph of the unit, the unit root, or
/// no graph.
inline constexpr std::uint32_t kGraphBlockRefNone     = 0xFFFFFFFFu;
inline constexpr std::uint32_t kGraphBlockRefUnitRoot = 0xFFFFFFFEu;
/// Reserved for a graph outside the unit. Version 1.0 encoders refuse it; a reader refuses it
/// rather than treating it as no graph.
inline constexpr std::uint32_t kGraphBlockRefExternal = 0xFFFFFFFDu;

/// The graphs one encoding call may name. `unitGraphs` assigns the unit-local ids in order; every
/// graph the block names must be one of them or `unitRoot`. `unitRoot` is the shared root graph
/// the unit's top-level functions are owned by, or null when the caller has none.
struct GraphBlockEncodeContext {
    std::span<const GCGraph *const> unitGraphs;
    const GCGraph *unitRoot = nullptr;
};

/// A block, or the reason one cannot be written.
struct GraphBlockEncoding {
    bool encoded = false;
    std::string bytes;
    std::string detail;
};

/// Encodes one graph of a unit. The graph must be an executable function graph of the unit, not
/// the unit root; see the file comment for the other refusals.
GraphBlockEncoding encodeGraphBlock(const GCGraph &graph, const GraphBlockEncodeContext &context);

/// What loading one block needs. `refs` are the target program's graph ids for the block's
/// reference table, in the same order and the same length. `resolveLocal` turns a unit-local graph
/// id the block names (an owner, a specialization root or an inline source) into a target graph id,
/// or `kInvalidGraphId` when the unit does not hold it. `unitRoot` is the target id of the unit
/// root, or `kInvalidGraphId` when this load has no unit root yet.
struct GraphBlockLoadContext {
    Program *program = nullptr;
    GraphId id       = kInvalidGraphId;
    std::span<const GraphId> refs;
    std::function<GraphId(std::uint32_t)> resolveLocal;
    GraphId unitRoot = kInvalidGraphId;
};

/// A graph bound into the target program, or the reason none was bound.
struct GraphBlockLoad {
    bool loaded = false;
    std::string detail;
    GCGraph *graph = nullptr;
};

/// Decodes and binds one graph into `context.program`. The caller validates the bound graph once
/// every graph its checks may name is bound; this function binds before it returns and does not run
/// the whole-program validators.
GraphBlockLoad loadGraphBlock(std::string_view block, const GraphBlockLoadContext &context);

} // namespace camel::runtime