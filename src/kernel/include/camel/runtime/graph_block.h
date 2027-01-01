// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One frozen graph as a block of bytes: what a unit body carries and what a loader turns back into
 * a graph of a target program.
 *
 * The block is self-describing and versioned. Version 3.2 freezes the columns a GCGraph has
 * today: a 28-byte node record without a tangent-argument mask, the four input groups Norm, With,
 * Sync and Order, 8-byte payload words, the permission, attribute and region columns, and a static
 * area that holds object constants by type. It is deliberately not the target layout of the
 * graph model's section 4.1 (a 16-byte node, Norm/With and 4-byte payload words): that layout
 * is the graph model's step 3 and is not the storage this tree has. A tree that stores graph
 * blocks under the target layout writes a later version.
 *
 * The format is a header, a section table and named sections, all little-endian. Each section is a
 * single byte string whose length the table states; counts are checked against the section before
 * anything is allocated. A section is not a C++ object: no pointer is written. The one cached
 * operator pointer a GCOperBody can hold is a scheduler cache, not part of the node, and is written
 * as zero. The call signature and every other payload field are written as they are. An operator
 * id is written as it is for a bare block; a unit body's blocks write the operator's local index
 * in the body's operator URI table, so the block carries no process-local id (the writer and reader
 * get that assignment from `operatorIndex` and `operatorTable`). The body's reader always reads
 * that local index: an empty table carries no operator, so a body whose block names one is refused
 * rather than read as a bare block.
 *
 * References
 * ----------
 * A graph's reference table is a list of roles (callee, static constant, rule; a by-value entry
 * carries no role), one per entry. The block stores only the roles. Which graph an entry names is
 * the unit body's business (`UnitBodyGraph::callees`), because a program graph number is not stable
 * across loads; the loader hands the resolved graph ids to `loadGraphBlock` in that same order. A
 * graph's owner, its type-specialization root and an inline region's source graph are not entries
 * of that table: the block stores them as a unit-local graph id, the unit-root sentinel, or none.
 *
 * A loader that has no unit root yet (a program that loads a unit's function graphs before its
 * top-level segment exists) passes `kInvalidGraphId` as the unit root. A graph whose owner is the
 * unit root then arrives without an owner; the canonical form of a graph does not read the owner.
 * A graph whose owner is a local graph of the unit is linked to that graph's target id. A graph
 * whose owner, type-specialization root or inline source is outside both is refused rather than
 * silently left unresolved.
 *
 * The block carries no checksum and no authentication of its own: the container that stores it owns
 * those. It also
 * carries no source origins, node names, parameter names or value-move records; those are cold and
 * are not part of the canonical form. A region's origin column is written as 0 for the same
 * reason: a unit body carries its region origins as its own list, and a load with body origins
 * ignores this column. A graph's function signature is stored as the index of its
 * closed interned form (`FunctionType::closed`) in its unit body's type table: a `TypeId` is a
 * process-local handle and is never written. Every type a block names -- a node's type, a function
 * or closure type, a region's parameter type, a frame slot, the static data type and an operator's
 * chosen signature in its payload -- is written as such a local index, 0 meaning no type. The unit
 * body carries the table itself as stable descriptions (`camel/core/type/stable.h`); a reader
 * interns the entries into its own type table and hands the block the local-index-to-`TypeId` map.
 * A block cannot be read or written without that map. Graph names, the mangled name, capture
 * names, the implementation kernel URI and the declaration facts are kept in the block's metadata.
 * Capture names are text, as the graph's name is: version 3.0 wrote them as symbol ids of the
 * writing process, which name unrelated symbols in the process that reads the block.
 *
 * The declaration facts are written as their entries -- the key's identity and the name a reader
 * shows (`attr::keyIdentity`, `attr::keyName`), and the value's kind and content (unit, flags,
 * integer, float, symbol, a tuple of values, or a graph reference) -- not as a set number (version
 * 3.6; before it a block wrote the writing process's interned set number, which names no set in
 * the reader's process, so a loaded graph read no declaration tags at all). A graph with no facts
 * writes a count of 0 and nothing more, the word the format wrote before. A graph reference in a
 * value names a graph of the unit by its unit-local reference token, or a graph the target
 * program's environment tables name by its environment-table key; a reader interns the keys and
 * values into its own registry and rebuilds the set, taking the unit-local graph the load placed
 * and the table entry's graph number -- which the tables name before that graph is bound. A value
 * whose graph is neither a graph of the unit nor named by the tables refuses the encoding, and a
 * value whose table key the target program does not know refuses the load. A load with no
 * `resolveFunctionName` -- a trial load that checks the block in a scratch program holding no
 * tables -- leaves a table-keyed value's graph unnamed; the load a hit uses names it.
 *
 * Node and region attribute sets are written the same way (version 3.7): the ATTR section begins
 * with the count of distinct sets the block's nodes and regions use, then each set as its entries,
 * then -- when the block has the attr flag -- the node column, one index per node, zero meaning no
 * attributes. A region's attr record holds its set's index in that table. Before 3.7 the node
 * column and the region record held the writing process's interned set number, which named no set
 * in the reader's process; a reader now interns the sets again in its own process.
 *
 * The static area
 * ---------------
 * The STAT section names the static data type as a local type index, then the slot count, then one
 * value per slot. A slot whose type is a scalar is the eight-byte word itself. Any other slot
 * begins with a one-byte tag; an empty slot is tag 0, and it is written and read before the slot's
 * type is asked about (version 3.5): an empty slot is no value of its type (units.cn.md section
 * 3.1), so the slot's type may be any type at all, including a type the format does not encode,
 * while a non-empty value of such a type refuses the encoding. Otherwise the slot holds an object
 * constant of the kind its type names: tag 1 a string (its length and bytes); tag 2 a complex
 * number (two IEEE doubles); tags 3 and 4 an array (its rank, its extents, then for 3 the byte
 * count and the compact element bytes, for 4 one value per element); tag 5 a tuple or tag 6 a
 * struct (one value per member, read by the member type); tag 7 a function value (version 3.3):
 * the index of the graph's reference entry that holds the graph the value names, then the closure
 * type index, which is 0: a function constant carries no captured values, and a non-zero closure
 * index refuses the load; tag 8 an enum value (version 3.5): its variant as a 32-bit index, then
 * one value per field of that variant, read by the field's type. The slot's type says the
 * declaration and its arguments; an enum constant whose type's variants are not known, whose
 * variant index is out of range or whose field count differs from the variant's refuses the
 * encoding. A value of an object type nested in another is written the same
 * way, by its member's or element's type. The target of a function value is the graph of the
 * reference entry: a graph the encoder named by value, never by name and never outside the unit,
 * because a value's graph has to be bound when the value is built and the names of a unit's
 * references are resolved only after its bodies are loaded. Version 3.4 lets the entry be a
 * by-name static reference instead: the value is then a function constant written by its
 * environment-table key (`Function::nameSym()`), and the target program resolves the key from the
 * graph's reference entry at `refIndex` -- the entry whose name the load's `refNames` states. The
 * key names a graph of the target program, which the load resolves through the caller's resolver
 * (`GraphBlockLoadContext::resolveFunctionName`); a key the resolver does not know refuses the
 * load naming the key, and a key whose graph is not bound yet leaves the value to be made once the
 * program has its graphs and tables.
 *
 * What encoding refuses, instead of dropping it: the unit root graph itself (a graph with no
 * owner), a graph in the non-executable state (one that has writings), an object constant of a
 * type this format does not encode (anything outside scalars, strings, complex numbers, arrays,
 * tuples, structs, function values and enum values), an enum constant whose type's variants are
 * not known or whose variant index or field count disagrees with its variant, a graph-scoped
 * reference outside the unit and its root, and a function value that captures values, names a
 * graph by name the holding graph has no by-name static reference entry for, or names a graph by
 * value the holding graph does not reference by value. A named function value may name a graph of
 * another unit: its holding graph's reference table carries the key, and the target program
 * resolves it at load. A type with no stable description refuses the unit before its static area
 * is reached, like any other type the block's type table cannot name; an open function type is
 * one, because the table names a function type by its closed, interned form. Loading refuses the
 * same non-executable state, an object constant of a type the format does not encode, an enum
 * constant whose type's variants are not known or whose variant index or field count disagrees
 * with its variant, an external reference, a missing local reference, a by-name function constant
 * whose key the resolver does not know, a function value whose closure type index is not 0, and a
 * function value whose target is not bound yet and whose loader offers no deferral. A load that
 * offers a deferral
 * (`deferFunctionTarget`) stops before it binds anything and answers `deferred` when a function
 * value names a target the target program does not hold yet, so the caller can load the block
 * again once more graphs are bound. A by-name function constant whose key the resolver knows but
 * whose graph the target program does not hold yet is deferred the same way when the loader offers
 * no name resolver or answers pending; a key the resolver does not know is refused, naming the
 * key. The slice that loads a unit's function graphs does not link the unit root.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/runtime/graph.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::core::type {
class StableTypeTableWriter;
}

namespace camel::runtime {

/// The block's eight-byte magic: a byte no text format starts with, then "CGB".
inline constexpr std::string_view kGraphBlockMagic = "\x89"
                                                     "CGB"
                                                     "\r\n\x1a\n";

/// The block format this build writes and reads. Version 3.8 is the current-column block
/// described above; it is not the target block of the graph model's section 4.1. It names types by
/// local index in its unit body's type table and captures as text. A block written for a unit body
/// also names its operators by local index in the body's operator URI table; a bare block keeps
/// the process-local operator id. Version 3.8 writes each node's chain predecessor (the recorded
/// place in its block's chain, kInvalidNodeRef when none), so a reader no longer infers the place
/// from the sync edges; before it the node record carried only the sync predecessor counts.
/// Version 3.7 writes the node and region attribute sets as their key/value entries and names a set
/// by its index in the block's set table, so a reader rebuilds the set in its own process; version
/// 3.6 wrote the declaration facts the same way, with graph references as unit-local tokens or
/// environment-table keys; before it a block wrote the writing process's interned set number.
/// Version 3.5 added the enum constant (tag 8) and wrote an empty slot (tag 0) before the slot's
/// type is read, so an empty slot of any type is carried; version 3.4 let a function constant
/// (tag 7) name its graph by a by-name static reference entry (its
/// environment-table key) instead of a by-value entry; version 3.3 added the function constant,
/// version 3.2 wrote the static area without function values, version 3.1 wrote the static area
/// as scalar slots only and refused every object constant, version 3.0 wrote captures as
/// process-local symbol ids, version 2 wrote the tangent-argument mask, and version 1 wrote raw
/// process TypeIds.
inline constexpr std::uint16_t kGraphBlockMajorVersion = 3;
inline constexpr std::uint16_t kGraphBlockMinorVersion = 8;

/// A graph-scoped reference in the block's metadata: a local graph of the unit, the unit root, or
/// no graph.
inline constexpr std::uint32_t kGraphBlockRefNone     = 0xFFFFFFFFu;
inline constexpr std::uint32_t kGraphBlockRefUnitRoot = 0xFFFFFFFEu;
/// Reserved for a graph outside the unit. Encoders refuse it; a reader refuses it rather than
/// treating it as no graph.
inline constexpr std::uint32_t kGraphBlockRefExternal = 0xFFFFFFFDu;

/// The graphs one encoding call may name. `unitGraphs` assigns the unit-local ids in order; every
/// graph the block names must be one of them or `unitRoot`. `unitRoot` is the shared root graph
/// the unit's top-level functions are owned by, or null when the caller has none.
struct GraphBlockEncodeContext {
    std::span<const GCGraph *const> unitGraphs;
    const GCGraph *unitRoot = nullptr;
    /// The writer of the unit body's type table. Every type the block names gets its local index
    /// from here; an id the writer's table does not hold and a type the stable description cannot
    /// state refuse the encoding.
    camel::core::type::StableTypeTableWriter *typeTable = nullptr;
    /// Assigns each operator the block names its local index in the unit body's operator table.
    /// When empty, the block stores the operator id itself; when set, the block stores the index
    /// and an operator the assignment refuses makes the encoding fail.
    std::function<std::optional<std::uint32_t>(std::uint32_t)> operatorIndex;
    /// What a function-typed static slot holds: the graph a function value names, the closure
    /// tuple it was made with, the environment-table key it was made under (`kEmptySym` for a
    /// value made by value), or a reason the value cannot be written. The block encoder looks the
    /// value up among the graph's reference entries by value (a value with no name: an entry that
    /// holds the target graph) or by name (a value with a name: a by-name entry with that name and
    /// the static role), and a closure with members refuses the encoding (this format writes no
    /// capture values). Empty, or false for a value, refuses every non-null function constant of
    /// the static area; a slot with no value stays an empty slot.
    std::function<bool(
        camel::core::rtdata::Object *value, const camel::core::type::Type *type,
        const GCGraph *&target, const camel::core::type::TupleType *&closure,
        camel::core::SymId &name, std::string &detail)>
        functionConstant;
    /// What the block writes for each capture name, by the graph's capture ordinal: the capture's
    /// name as text, or empty to keep the name the graph itself carries. The block stores a capture
    /// name as text and leaves what the name means to the caller; a unit body uses this to write a
    /// capture's declaration identity instead of the name a program shows.
    std::function<std::string(const GCGraph &graph, std::size_t capture, std::string_view name)>
        captureText;
    /// The environment-table key under which the target program's tables name the graph: what a
    /// declaration fact or a node or region attribute writes for a graph reference that is not a
    /// graph of the unit or its root (the graph of a rule another unit declares, say). Empty when
    /// no table names the graph; a value that names such a graph refuses the encoding rather than
    /// writing the writer's number.
    std::function<std::string(camel::runtime::GraphId)> factGraphKey;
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

/// What `GraphBlockLoadContext::resolveFunctionName` answers for a by-name function constant's
/// environment-table key.
struct GraphNameTarget {
    /// The graph the key names in the target program, when known and resolved.
    GraphId graph = kInvalidGraphId;
    /// False when the resolver knows no table entry for the key: the load refuses, naming the key.
    bool known = false;
    /// True when the key is a table entry whose graph the target program does not hold yet: the
    /// value waits (`GraphBlockLoad::deferredFunctionValues`) and the key is resolved again once
    /// the program has its graphs and tables. A key known and neither pending nor resolved is a
    /// graph the target program does not hold: the load refuses, naming the key.
    bool pending = false;
    /// The target program's graph number the key stands for, when the tables name one, even while
    /// the graph is not bound yet (`kInvalidGraphId` when the resolver knows no number for the
    /// key). A declaration fact's graph reference is written as the table key, and the set is
    /// rebuilt as the block is read, before a same-unit or later target is bound: the fact names
    /// this number. A function constant keeps resolving through `graph` and `pending`.
    GraphId number = kInvalidGraphId;
};

/// What loading one block needs. `refs` are the target program's graph ids for the block's
/// reference table, in the same order and the same length; `refNames` is aligned with it and
/// carries the interned encoded key of each by-name entry, kEmptySym for a by-value entry. A
/// by-name entry has no graph id. `resolveLocal` turns a unit-local graph id the block names (an
/// owner, a specialization root or an inline source) into a target graph id, or `kInvalidGraphId`
/// when the unit does not hold it. `unitRoot` is the target id of the unit root, or
/// `kInvalidGraphId` when this load has no unit root yet.
///
/// A caller that only wants to know whether a block can be rebuilt -- before it commits to a cache
/// hit -- sets `preflightOnly`: the block is decoded and checked by the same reader as a load, and
/// the answer names no graph because nothing is bound or created.
struct GraphBlockLoadContext {
    // program-holder-exempt: borrow-or-foreign-type -- the target program of the load; the caller
    // holds it for the whole load and the context does not outlive the call.
    Program *program = nullptr;
    GraphId id       = kInvalidGraphId;
    std::span<const GraphId> refs;
    std::span<const camel::core::SymId> refNames;
    std::function<GraphId(std::uint32_t)> resolveLocal;
    GraphId unitRoot = kInvalidGraphId;
    /// The unit body's type table interned in this process: local index 1..n maps to the TypeId
    /// now; index 0 means no type. Every local index a block names must be one of these entries.
    std::span<const camel::core::type::TypeId> typeTable;
    /// The unit body's operator table interned in this process: local index i maps to the operator
    /// id this process gave that URI. When `operatorsFromBody` is true, an operator node names a
    /// local index and it must be one of these entries; an empty table therefore holds no operator
    /// and refuses any block that names an operator node.
    std::span<const std::uint32_t> operatorTable;
    /// True when operator nodes in the block name local operator indices rather than ids of this
    /// process. The loader of a unit body sets it for every body, table or no table; only a caller
    /// that loads a bare block, whose ids are those its writer wrote, leaves it false.
    bool operatorsFromBody = false;
    /// Decode and check the block, but create and bind no graph. The target program is read only
    /// for the id-collision check; the load's `id`, `refs`, `resolveLocal` and `unitRoot` must
    /// still be shaped like the real load's.
    bool preflightOnly = false;
    /// True when this load carries the unit body's source origins (version 6). The block itself
    /// is origin-free; `nodeOrigins` has one body-origin index per node and `regionOrigins` one
    /// per region, in the block's order. An index is 0 for no origin or 1..n naming `originIds`,
    /// which maps a body-origin index to the origin id this process gave that record. When this
    /// is true the two arrays must have exactly the block's node and region counts; when it is
    /// false the block loads as before (no node origins, region origins as the block wrote them).
    bool originsFromBody = false;
    std::span<const std::uint32_t> originIds;
    std::span<const std::uint32_t> nodeOrigins;
    std::span<const std::uint32_t> regionOrigins;
    /// Called when a function constant names a reference whose target graph is not bound in the
    /// target program yet. The load then parses and checks the rest of the block, binds nothing
    /// and answers `deferred`, so the caller can load the block again once more graphs exist.
    /// Empty: an unbound target refuses the load. (A by-name function constant whose key resolves
    /// to a graph the program does not hold yet does not defer the load: its slot waits for
    /// `deferredFunctionValues` and is filled once the program holds the graph; see
    /// `resolveFunctionName`.)
    std::function<void()> deferFunctionTarget;
    /// Resolves a by-name function constant's environment-table key to the graph it names in the
    /// target program (see `GraphNameTarget`), or says the key's graph is not bound yet and the
    /// value waits. Empty: every by-name function constant waits (`GraphBlockLoad::
    /// deferredFunctionValues`), which is what a trial load that only checks the block wants. A
    /// key the resolver does not know refuses the load, naming the key. A declaration fact's graph
    /// reference uses the same resolver and takes the graph when it is bound or the target
    /// program's number for the key while the graph is not; a key the resolver knows no number
    /// for refuses the load, naming the key. With no resolver, the facts of a table-keyed graph
    /// are checked for their form and the graph is left unnamed (the trial's graphs are never
    /// read); the load a hit uses resolves them.
    std::function<GraphNameTarget(camel::core::SymId)> resolveFunctionName;
    /// The table a function value of this block carries when the target program maps neither the
    /// value's graph nor the slot-holding graph to one. Every function value is born carrying the
    /// table of the graph that holds it; a protocol that loads a block into a program with no
    /// tables yet (a unit body is loaded before its program's tables are built) leaves the
    /// function constants of the block to be made later: it leaves `functionTable` null, the
    /// load answers `deferredFunctionValues` and the caller fills them once the program holds its
    /// tables (see `fillGraphBlockFunctionValues`). A caller whose program has one table for all
    /// its graphs (a bare block in a test) passes it here and the values are made at once.
    const EnvTable *functionTable = nullptr;
};

/// A function value of a loaded block that waits for the program's tables. The slot keeps
/// `NullSlot` until `fill` is called; `fill` takes the table to use when the program maps neither
/// the value's graph nor its slot-holding graph to a table (only a program with a root table can
/// need one), and returns false with `detail` when no table can be chosen. A by-name value whose
/// key was pending when the block was read (a later graph of the same unit, or a load with no name
/// resolver) is filled the same way: `fill` asks the load's name resolver again and creates the
/// value with the graph the key then names, or fails naming the key when the target program does
/// not hold it.
struct GraphBlockDeferredFunctionValue {
    GCGraph *graph     = nullptr;
    std::uint32_t slot = 0;
    std::function<bool(const EnvTable *fallback, std::string &detail)> fill;
};

/// A graph bound into the target program, or the reason none was bound.
struct GraphBlockLoad {
    bool loaded = false;
    /// The block names a function value whose target graph is not bound in the target program
    /// yet (see `GraphBlockLoadContext::deferFunctionTarget`). Nothing was bound or created.
    bool deferred = false;
    std::string detail;
    GCGraph *graph = nullptr;
    /// The function values of this block that wait for the target program's tables, in the order
    /// of their slots: a load with no `functionTable` leaves each top-level static slot that
    /// holds a function value empty and records how to fill it
    /// (`fillGraphBlockFunctionValues`). Empty when every slot was built by the load.
    std::vector<GraphBlockDeferredFunctionValue> deferredFunctionValues;
};

/// Fills the deferred function values of a loaded block once the program holds its tables, with
/// `fallback` (the program's root table when null) for a value neither graph maps to a table, and
/// runs the call validation on every graph whose slot was filled. Empty answer: every slot is
/// filled. A non-empty answer is the reason the first value could not be made; the slots after
/// it stay empty.
std::string fillGraphBlockFunctionValues(
    const Program &program, std::span<const GraphBlockDeferredFunctionValue> values,
    const EnvTable *fallback = nullptr);

/// Decodes and binds one graph into `context.program`. The caller validates the bound graph once
/// every graph its checks may name is bound; this function binds before it returns and does not run
/// the whole-program validators.
GraphBlockLoad loadGraphBlock(std::string_view block, const GraphBlockLoadContext &context);

} // namespace camel::runtime