// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The bytes a compiled unit's body is cached as: its graphs, the graphs they call, and the
 * interface its importers read.
 *
 * `unit_cache.h` owns the container, which is a text header of the keys a unit is valid under and
 * a record of what the unit is. What it does not own is the unit's own bytes, and this is their
 * format: `docs/design/graph-model/model.cn.md` says the container is a file header, the module's
 * interface, the graph blocks and the unit's own number table, and
 * `docs/design/modules/cache.cn.md` says what the body holds -- the unit's top-level segment
 * and function graphs, the generic instances it asked for, and one interface. This version writes
 * the function graphs and the interface; the top-level segment is not in it yet.
 *
 * A graph block is carried verbatim: the storage format of a frozen graph is the graph's own
 * business, and this format neither reads nor rewrites the block. What it does decide is how a
 * graph names the graphs it calls, because that is the one part of a body that ties it to a
 * program: a callee written as a program number would mean a different graph after a load that
 * numbered the units in another order, so a callee is written as the other unit's module key and
 * the graph's id inside that unit, and the load turns those into program numbers
 * (`resolveUnitBody`, and `docs/design/modules/cache.cn.md` on references to other units).
 *
 * The body also carries its unit's type table. A `TypeId` is a handle this process gave a type and
 * means nothing in another process, so a graph block names every type by its index in this table
 * (0 is no type) and the table holds the stable descriptions (`camel/core/type/stable.h`) a reader
 * interns again. The table has one entry per type the unit's declaration rows and its blocks name,
 * in the order the writer first met it; a reader builds its own index-to-`TypeId` map from the
 * entries and hands it to each block load and to the reader of a declaration row's signature.
 *
 * The format is canonical: every integer is little-endian (a count, id, index or flag is four
 * bytes; a source offset is eight), every string is a count and then its bytes, and the graphs are
 * written in ascending id order. Nothing is derived from another field and nothing is padded, so
 * encoding a body that was decoded from these bytes produces the same bytes -- which is what a
 * container's payload is checked against.
 *
 * A graph block is source-origin-free on purpose: origins are process-local handles, not graph
 * content. The body therefore carries the source origins its graphs' nodes, regions and graph
 * entities were made from, in a table of records that hold the R1 module identity of the file
 * instead of a host path. A reader registers those records again in its own source context, gets
 * new origin ids, and binds them to the freshly loaded graph; a cache hit therefore has the same
 * source positions as a cold compile. The table holds the transitive closure of the parent and
 * input origins, so every record a node names is present. The ids in the table are the body's own
 * indices and say nothing about the ids the reader will give the records.
 */
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::compile::cache {

/// The magic a unit body starts with, eight bytes of ASCII, then the format's version.
inline constexpr std::string_view kBodyMagic = "CAMELCMB";

/// The body format's version. Raised when a field changes meaning or the byte layout changes; a
/// body of another version is one this build does not read, which a reader answers as a miss.
/// Version 2 added the unit's interface bytes, one `unit_interface.h` interface; version 3 adds
/// the unit's type table and names types in graph blocks by its indices; version 4 gives a
/// function type's stable description its type function application; version 5 carries the unit's
/// function graphs as graph blocks, whose node records no longer store a tangent-argument mask
/// (the blocks carry a format version of their own); version 6
/// adds the source-origin table and the per-graph node, region and graph origin indices, so a
/// cache hit binds the same source positions as a cold compile; version 7 adds the encoded
/// environment-table key of a by-name callee to each reference entry, with the entry's graph id
/// and unit key absent, so a direct call names a table entry rather than a unit-local graph;
/// version 8 adds the unit's operator table and names operators in graph blocks by its indices,
/// so a body names an operator by the URI it was declared under rather than by a process-local
/// id. The loader of a body reads a block's operator nodes through those indices whatever the table
/// holds: an empty table names no operator, so a block that names an operator node is refused. No
/// body carries a top-level segment yet. Version 9 removes the result alias and the allocated
/// resource from a function or stream type's stable resources, since both are facts of the graph
/// and not of the type. Version 10 gives a body its two segments: segment 0 holds the graphs the
/// unit declares, in declaration order, and segment 1 holds the graphs of the generic instances the
/// unit built, each with the instance key its manifest row carries and the identity that row
/// prints. A graph's `localId` is its ordinal inside its own segment, and a callee names the
/// segment and the ordinal of the graph it calls. The instance identity of a declared graph is
/// empty, and a body whose segment 1 is empty is a one-segment body. Version 11 gives the body one
/// capture shape for the graphs it carries at the top: every graph in its top-level segments that
/// captures values takes them as With parameters (the shape a direct call gives a function graph),
/// never as closure ports; a body with a capturing top-level graph in the other shape is refused
/// by the reader, and a unit that has a function value of such a capturing graph is not written,
/// because that graph keeps the shape the value needs. Version 12 names the type arguments of an
/// instance key by the type's identity text
/// (`typeIdentityText`: a named type by its declaration's module identity and qualified name, not
/// its printed name), so a cached body's instance keys are the keys a build of this version
/// computes; a version 11 body names them by printed names and is refused. Version 13 names a unit,
/// its interface entries and the named declarations of its type table by the module's identity
/// (`Context::moduleIdentity`) rather than by the module's name, so two same-named modules are two
/// units and two declarations; a version 12 body names them by module name and is refused.
/// Version 14 carries the nested graphs a graph of the unit writes inside it: every
/// graph record holds the list of the graphs written inside it (a lambda or closure body, a branch
/// arm, a nested declaration, a generic instance built in its body), in the order the source built
/// them, each entry either a top-level graph of the body or a graph record of its own that the
/// record carries with it; a graph record carried inside another may carry graphs of its own the
/// same way. The unit numbers its graphs in this order: its declared graphs (segment 0), its
/// instance graphs (segment 1), and then the nested graphs in pre-order -- for each top-level graph
/// in body order, the graphs it writes and the graphs they write, before the next top-level graph.
/// A nested graph is numbered inside its owner's carry list (its ordinal among the entries the
/// owner carries); a callee that is a nested graph names segment 2, the unit-local id of the graph
/// it is written in (its owner: a top-level graph, or a nested graph before it) and its ordinal
/// inside that owner's carry list; a block names a nested graph like any other graph of its unit,
/// by its unit-local id. A nested graph
/// that captures values keeps its capture ports: the value that holds it (a BIND) supplies the
/// captured values in capture-port order and records nothing else, so the body carries their
/// types and their order in the graph's closure type and resolves no nested capture by name. Only
/// a capture of a top-level value by a top-level graph is named, by the module and the name the
/// manifest gives it. Version 15 names such a capture by the value's declaration identity
/// (`declarationIdentityText`: the module's identity and the value's name,
/// `@entry/one/lib.cml::bias`) instead of the name a program shows (`lib::bias`), so two modules of
/// one name are two values and a reader resolves the name with one lookup by module identity; a
/// version 14 body names them by the shown module name and is refused. Version 15 also lets a
/// function value in a graph's static area be written by name: the value is a function constant
/// written by its environment-table key (`Function::nameSym()`), the graph's reference table
/// carries that key as a by-name static reference entry, and the block format (3.4) names the entry
/// rather than a by-value one. A unit's function value may therefore name a graph of another unit,
/// which the target program resolves through the key; version 14 bodies write every function
/// constant by value and its block format has no by-name constant. Version 16 writes the captured
/// values of a function constant: the block format (3.5) carries the closure type and one value per
/// closure member after the reference entry; version 15 blocks write no non-empty closure.
inline constexpr std::uint32_t kBodyVersion = 16;

/// How deep one graph may write graphs inside graphs: a unit whose nesting goes deeper is refused
/// and compiles from source. The limit bounds the reader's recursion over the record; it is not a
/// limit of the language.
inline constexpr std::size_t kBodyNestingDepth = 64;

/// One graph a graph of this unit calls, as the reference table stores it.
///
/// A by-name entry is written as its encoded environment-table key; it names no graph id and no
/// unit, and the load resolves it through the target program's environment tables. A by-value
/// callee of this unit is written as the segment and the graph's ordinal inside that segment,
/// because both are this unit's own and the load only renumbers them. A by-value callee of another
/// unit is written as that unit's module key and the graph's id inside that unit's declared graphs:
/// the key is the unit's stable identity, and the id is meaningful only once the key names the unit
/// whose number table the id is read in. Another unit's instance graphs are reached through the
/// instance table, never as a callee of this body, so an external callee is always on segment 0.
struct UnitBodyCallee {
    /// Whether the callee is another unit's graph (by value only).
    bool external = false;
    /// The segment the callee's graph is in when `external` is false: 0 for a declared graph, 1 for
    /// an instance graph, 2 for a nested graph (a graph another graph of this unit writes inside
    /// it). Zero for an external or by-name callee.
    std::uint32_t segment = 0;
    /// The graph's ordinal inside `segment` when `external` is false, and inside the unit
    /// `moduleKey` names when it is true. For a nested graph (segment 2) it is the ordinal inside
    /// the nested list of the graph `nestedOwner` names. Zero for a by-name callee.
    std::uint32_t localId = 0;
    /// For a nested callee (segment 2): the unit-local id of the graph that writes it inside
    /// itself -- a top-level graph's body index, or the unit-local id of a nested graph earlier in
    /// the body's pre-order. Zero for every other callee, and for a by-name callee.
    std::uint32_t nestedOwner = 0;
    /// The unit the callee belongs to. Empty when `external` is false: a key here would be a
    /// second way to say "this unit", and the load would have to decide which one wins.
    std::string moduleKey;
    /// The encoded environment-table key when the reference is by name; empty for a by-value
    /// reference. A by-name entry names no graph id, unit key, segment or external flag.
    std::string name;
};

/// One source origin a graph's node, region or graph entity was made from.
///
/// A record is stored in the body's own origin table, in dependency order: `parent` and `inputs`
/// are indices earlier than this record's index (1 is the first record; 0 means none). `source`
/// is the R1 root-relative module identity of the file the primary span lies in -- never a host
/// path -- and is empty when the origin has no primary span. `stage` and `kind` are the numeric
/// values of `camel::source::OriginStage` and `OriginKind`.
struct UnitBodyOrigin {
    /// R1 module identity of the file of `primarySpan`; empty when no primary span.
    std::string source;
    /// Byte offsets of the origin's primary span in the source file, half-open.
    std::uint64_t startOffset = 0;
    std::uint64_t endOffset   = 0;
    /// Body-local index of the origin's main derivation source; 0 when none.
    std::uint32_t parent = 0;
    /// Numeric `camel::source::OriginStage` and `OriginKind`.
    std::uint32_t stage = 0;
    std::uint32_t kind  = 0;
    /// True when the origin is not directly present in source code.
    bool synthetic = false;
    /// Debug-friendly stage label.
    std::string label;
    /// Body-local indices of the extra source inputs, each earlier than this record.
    std::vector<std::uint32_t> inputs;
};

/// One entry of a graph's `subGraphs` list: a graph written inside another graph.
struct UnitBodySubGraph {
    /// 0 = a top-level graph of the body, named by `segment` (0 or 1) and `localId`; 1 = a nested
    /// graph of the owner's `nested` list, named by `localId` as its ordinal there (`segment` is
    /// 0).
    std::uint32_t kind    = 0;
    std::uint32_t segment = 0;
    std::uint32_t localId = 0;
};

/// One graph of the unit's body.
struct UnitBodyGraph {
    /// The graph's ordinal inside its segment: segment 0 holds the graphs the unit declares, in
    /// declaration order, and segment 1 holds the graphs of the unit's generic instances, in
    /// ascending instance-key order. A segment's graphs are numbered from 0 without gaps, which is
    /// what lets a callee name one by segment and count alone. A nested graph (segment 2) is
    /// numbered by its ordinal inside its owner's `nested` list.
    std::uint32_t localId = 0;
    /// The segment the graph belongs to: 0 for a declared function graph, 1 for an instance graph,
    /// 2 for a nested graph (one written inside another graph, held in that graph's `nested`
    /// list). A body's top-level `graphs` hold only segments 0 and 1; only nested records are on
    /// segment 2.
    std::uint32_t segment = 0;
    /// The instance's key, exactly the text the unit's manifest instance row carries
    /// (`encodeInstanceKey` over the template's identity and its type and constant arguments).
    /// Empty for a declared graph; required for an instance graph.
    std::string instanceKey;
    /// The instance's identity as the manifest row prints it: the template's base name and the
    /// parts of its namespace, the instance's name and qualified name, its concrete signature and
    /// its closed signature. Empty for a declared graph. The load fills the row's names from here,
    /// and the instance table's key from `instanceKey`.
    std::string templateName;
    std::vector<std::string> templateNamespace;
    std::string instanceName;
    std::string qualifiedName;
    std::string signature;
    std::string closedSignature;
    /// The graph block's own bytes, carried unchanged.
    std::string block;
    /// The graphs this one calls, in the order its reference table holds them.
    std::vector<UnitBodyCallee> callees;
    /// One origin-table index per node of the block, in the block's node order; 0 means none.
    std::vector<std::uint32_t> nodeOrigins;
    /// One origin-table index per region of the block, in the block's region order; 0 means none.
    std::vector<std::uint32_t> regionOrigins;
    /// Origin-table index of the graph entity's own source origin; 0 means none.
    std::uint32_t graphOrigin = 0;
    /// The graph's own list of the graphs written inside it, in the order the source built them:
    /// each entry is either a top-level graph of the body or one of the `nested` graphs below. The
    /// list names the graphs the body carries with this one and the order their numbers follow; a
    /// loaded graph answers `subGraphs()` from its block's role-0 references, as a source graph
    /// does. Empty for a graph that writes none.
    std::vector<UnitBodySubGraph> subGraphs;
    /// The graphs this one writes inside itself that the body carries with it, in the order
    /// `subGraphs` names them: each has segment 2 and `localId` equal to its position here,
    /// carries a block and callees of its own, and may carry nested graphs of its own. Empty for a
    /// graph that writes none, and a nested record's `instanceKey` and template fields are empty.
    std::vector<UnitBodyGraph> nested;
};

/// The body of one compiled unit.
struct UnitBody {
    /// The unit's module key: the module identity (`Context::moduleIdentity`), never its name, so
    /// two same-named modules are two units.
    std::string unit;
    /// The module's interface, as the bytes `unit_interface.h` writes: its exported function graphs
    /// by module, qualified name and signature, each with its local graph id.
    std::string interfaceBytes;
    /// How many top-level segments the body holds: 0 when it holds no graph, 1 when it holds only
    /// the unit's declared graphs, 2 when it also holds instance graphs. A segment named here is
    /// not empty.
    std::uint32_t segmentCount = 0;
    /// The unit's type table: index 0 is no type (not stored); entry `i` is the stable description
    /// of local type `i + 1`. Each block the body holds names its types by these indices.
    std::vector<std::string> typeTable;
    /// The unit's operator table: entry `i` is the URI of the operator a block names by local
    /// operator `i`, so a body carries no process-local operator id.
    std::vector<std::string> operatorTable;
    /// The source origins the graphs' nodes, regions and graph entities use, in dependency order:
    /// index 0 is no origin (not stored); entry `i` is body-local origin `i`. Every origin the
    /// graph maps below name, and their transitive parent/input closure, is in this table.
    std::vector<UnitBodyOrigin> origins;
    /// The body's top-level graphs: segment 0 in ascending `localId` order, then segment 1 in
    /// ascending `localId` order. The nested graphs are held by the graph that writes them inside
    /// it, and numbered after these, in pre-order (see `kBodyVersion`).
    std::vector<UnitBodyGraph> graphs;
};

/// One graph of the body in unit-local order: the top-level graphs in body order, then the nested
/// graphs in pre-order (for each top-level graph, the graphs it writes and the graphs they write,
/// before the next top-level graph). `owner` is the unit-local id of the graph this one is written
/// in (-1 for a top-level graph) and `ordinal` its position in that owner's nested list.
struct UnitBodyFlatGraph {
    const UnitBodyGraph *graph = nullptr;
    std::int64_t owner         = -1;
    std::uint32_t ordinal      = 0;
};

/// The body's graphs in unit-local order (`UnitBodyFlatGraph`). This is the one order every reader
/// of the body uses: the format check, the callee resolver, the origin binder, the loader and the
/// cache writer. False, with `detail`, when the body nests more graphs than `kBodyNestingDepth`
/// or carries more graphs than a body of this format counts.
bool flatGraphsOf(const UnitBody &body, std::vector<UnitBodyFlatGraph> &flat, std::string &detail);

/// For each graph of `flat`, the flat ids of the graphs it writes inside itself, in the order of
/// its `nested` list: `nestedOf[owner][ordinal]` is the flat id of the graph a nested callee
/// naming (owner, ordinal) means. `flat` is the result of `flatGraphsOf`.
std::vector<std::vector<std::size_t>> nestedFlatIdsOf(const std::vector<UnitBodyFlatGraph> &flat);

/// A body as bytes, or the reason it has none.
struct UnitBodyEncoding {
    bool encoded = false;
    std::string bytes;
    /// One line saying why the body cannot be encoded: an id that repeats or is out of order, a
    /// callee that names no unit, a key that an external callee must have. A caller that is about
    /// to write a container treats it as a reason to write no body at all.
    std::string detail;
};

/// The body as bytes, in the canonical form: segment 0 in ascending id order and then segment 1 in
/// ascending id order, every integer four bytes little-endian, every string a count and its bytes.
UnitBodyEncoding encodeUnitBody(const UnitBody &body);

/// The inverse of `encodeUnitBody`. False when `bytes` is not a body this format writes, with
/// `detail` naming the field that decided it; a caller treats that as a miss, never as a partial
/// body. Every count is checked against the bytes that remain before it is used, so a corrupt or
/// truncated body is refused rather than sized.
bool decodeUnitBody(std::string_view bytes, UnitBody &body, std::string &detail);

/// Where a unit's graphs sit in the program being assembled: the unit's key, how many declared
/// graphs it contributed, the program number its first declared graph took, and the program number
/// each of its instance graphs took (segment 1, by ordinal). A unit's declared graphs are one
/// stretch numbered from the base; an instance graph takes the number the instance table gave it,
/// which for a copy another unit already holds in the program is that copy's number. A program
/// numbers each unit's graphs from its own base, so the base is the only thing a load order decides
/// here.
struct UnitNumbering {
    std::string moduleKey;
    std::uint32_t graphCount       = 0;
    std::uint32_t firstGraphNumber = 0;
    std::vector<std::uint32_t> instanceGraphNumbers;
};

/// Where one of a body's instance graphs lands in the program being loaded into: the program number
/// the instance table gave the instance, and whether the program already holds a graph there.
/// `held` true is the instance another unit built or loaded first: the same instance, so the body's
/// copy is not bound again and a callee of it lands on the graph the program holds. `held` false
/// is a free number the body's own graph is bound at. A declared graph has no placement: it lands
/// at the unit's base plus its ordinal.
struct UnitBodyInstancePlacement {
    std::uint32_t programGraphNumber = 0;
    bool held                        = false;
};

/// A callee as the program knows it: the unit whose graph it is, the id inside that unit, and the
/// program number that pair resolves to; or a by-name callee, which resolves to no graph number
/// until the program's environment tables are attached.
struct UnitBodyCalleeTarget {
    std::string moduleKey;
    std::uint32_t localId            = 0;
    std::uint32_t programGraphNumber = 0;
    bool named                       = false;
    std::string name;
};

/// Resolves every graph's callee table against `units`, one list per graph of the body in its
/// unit-local order: the declared graphs (segment 0), the instance graphs (segment 1), and then
/// the nested graphs in pre-order (segment 2). `nestedGraphNumbers` holds one program number per
/// nested graph in that order (empty when the body carries none); a nested graph is one of this
/// unit's own and its number is placed by the caller, not by the unit's declared base or by an
/// instance's.
///
/// The identity a callee resolves to -- the unit's key and the graph's id inside it -- is the same
/// under every numbering; only the program number it lands on moves with the unit's base. That is
/// what lets a cached body be loaded into a program that imports the same libraries in another
/// order, and it is why the body stores the key rather than a number. A callee of this unit
/// resolves through this unit's own numbering: a declared graph to the base plus its ordinal, an
/// instance graph to the program number its instance took, a nested graph to the number its
/// placement names. A callee of another unit is always one of that unit's declared graphs.
///
/// A nested graph under an instance the program already holds takes no number (zero), and the
/// callee of that held instance graph which names it resolves to zero: the load does not read the
/// callees of a held instance graph, which keeps the callees it was built with.
///
/// False when a callee names a unit `units` does not hold, a nested owner its pre-order does not
/// place or an ordinal its numbering does not place, with `detail` naming the graph and the key.
bool resolveUnitBody(
    const UnitBody &body, std::span<const UnitNumbering> units,
    std::vector<std::vector<UnitBodyCalleeTarget>> &resolved, std::string &detail,
    std::span<const std::uint32_t> nestedGraphNumbers = {});

/// Whether this build can turn a body into the graphs a program runs as part of its cache read: it
/// can. The loading core is in `unit_body_load.h` and `unit_link.h` (it decodes the blocks, numbers
/// a unit's function graphs in a program, links them to an existing root and to the units already
/// loaded, and fills the unit's exports from its interface), and the graph builder takes a `Hit`
/// for a unit whose top level holds no values (the segment that carries top-level values is not in
/// this body yet). A unit with top-level values is not written as a body and is compiled from its
/// source.
bool unitBodyLoadable();

} // namespace camel::compile::cache