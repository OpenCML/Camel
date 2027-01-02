// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph builder of a program (design principles 14.1): one builder serves every module, and
 * this declares it. The types it is written in are `builder_types.h`.
 */

#pragma once

#include "builder_types.h"
#include "name_layers.h"
#include "name_resolver.h"
#include "name_table.h"

#include "src/compile/src/typecheck/generics.h"

#include "camel/compile/cache/unit_cache.h"
#include "camel/compile/cache/unit_interface.h"
#include "camel/compile/cache/unit_link.h"
#include "camel/compile/expression_depth.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gir/static_expand.h"
#include "camel/compile/template.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/rule_index.h"
#include "camel/core/type/members.h"
#include "camel/core/type/stable.h"
#include "camel/runtime/resources.h"
#include "const_eval_scope.h"
#include "const_eval_sequence.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {
class Program;
class GCGraph;
struct EnvEntryKey;
} // namespace camel::runtime

namespace camel::facts {
class Store;
} // namespace camel::facts

namespace camel::core::type {
struct StableTypeContext;
class StaticErrorType;
} // namespace camel::core::type
namespace camel::compile::const_eval {
struct EvalFailure;
}

namespace camel::compile::gir {

class OverloadCandidates;
class DeferredFunctionValues;

/// The source positions of a declaration's parameters, in the order their ports are made.
std::vector<camel::source::origin_id_t> parameterPortOrigins(
    const camel::core::context::context_ptr_t &context, const GCT::node_ptr_t &gct);

/// A body the hit accepted could not be bound after the program was encoded. The trial load in
/// `readUnitFromTheCache` decodes, binds and validates every block before the hit; this names the
/// remaining failure -- a check the target program's own state makes, or an origin input the
/// materialized source table only has after encoding -- and keeps the unit, graph and field the
/// link reported. It is not a cache miss the source can replace after the program exists: the
/// loader reports it as a compile diagnostic instead of letting it reach the CLI as a failure the
/// compiler has no answer for.
class CacheBodyLoadFailure : public std::runtime_error {
  public:
    CacheBodyLoadFailure(std::string unit, const std::string &why)
        : std::runtime_error(why), unit_(std::move(unit)) {}

    const std::string &unitName() const noexcept { return unit_; }

  private:
    std::string unit_;
};

/// Reports `failure` on `diagnostics` as a compile diagnostic and throws that diagnostic. The
/// cache entry passed the trial load, so the source cannot replace it after the program exists;
/// the report names the unit and the link's own detail.
[[noreturn]] void reportCacheBodyLoadFailure(
    const CacheBodyLoadFailure &failure, camel::core::error::Diagnostics &diagnostics);

/// The graph builder of a program (design principles 14.1, "模块"; the graph model,
/// docs/design/modules/units.cn.md 4). One builder serves every module of the program: the
/// functions of all modules are graphs of their own, hanging under the top graph of the unit
/// that declares them, and the values of the top level of every module are nodes of that unit's
/// top graph (`kUnitTopGraphIdBase`). The program's root graph holds the copies it splices from
/// the units' top graphs and, when the program is an entry program, the call of the entry
/// module's `main`. A function reaches a value of the top level of any module through a capture
/// port bound to that value's node (captureInto), never by looking up its name where the
/// function is called, so that a function keeps its meaning wherever it is used.
class Builder : public std::enable_shared_from_this<Builder> {
    friend class OverloadCandidates;

  public:
    struct UnitManifest;
    struct ProgramManifest;
    /// A builder that declares its modules into `exports`: the context's program export table
    /// (one table for every program the context compiles; other readers use it too).
    Builder(
        const camel::core::context::context_ptr_t &context,
        camel::core::module::ProgramExports &exports);

    /// The builder of the programs compiled on `context`, created on first use: the one builder
    /// of the context, which builds the entry program and every program of its own.
    static Builder &of(const camel::core::context::context_ptr_t &context);

    /// The entities the modules of this context export. One table for the context: a program of
    /// its own declares its module here too, and a module is declared once.
    camel::core::module::ProgramExports &exports() { return *program_->exports_; }
    const camel::core::module::ProgramExports &exports() const { return *program_->exports_; }

    /// The containers this context has read, one image per source: its bytes, its header fields and
    /// -- once a read asked for them -- its decoded record and body. The table is the context's
    /// (`Context::unitCacheImages`), so every program the context compiles shares it and two
    /// contexts share nothing; made on first use. Every read a unit's declaration, its imports and
    /// its adoption make asks this table, so the container is read from the file once and its
    /// record and body decoded once (`docs/design/modules/cache.cn.md` §4). A write through
    /// `writeUnitCache` that replaces a container drops that source's image, so a read after the
    /// write opens the file again without a call here.
    camel::compile::cache::UnitCacheImages &unitCacheImages();

    /// The context's registry of the drafts this builder and its unit builders made. The
    /// constructor makes this builder's registry the current one for its free helpers and
    /// restores the previous one when the builder is destroyed.
    DraftOwners &draftOwners() { return *draftOwners_; }
    const DraftOwners &draftOwners() const { return *draftOwners_; }

    /// The program's declaration-side generic instance state (the instance table the type
    /// checker fills and the graph builder reads), made on first use.
    camel::compile::typecheck::GenericsState *generics();

    // Loading is three steps (the graph model, 3.9.4): declare every module, build, link.

    /// Step one for the module `module`, whose construction tree is `tree`: makes the graphs
    /// of its functions (without bodies), registers its generic functions, its top-level
    /// values and its types, and fills its export table. Nothing of another module is looked
    /// at, so modules may import each other. Diagnostics go to `diags`. The tree must outlive
    /// the program's graphs: function bodies and generic instances are lowered from it.
    void declareModule(
        const camel::core::module::module_ptr_t &module, GCT::Tree &tree,
        camel::core::error::diagnostics_ptr_t diags);

    /// Whether this builder holds a unit for `module`: the module is declared here, so its
    /// declarations and its exports are this program's. A module is declared into a program's
    /// builder once; declaring it here again would declare its names twice, so a reader that
    /// only wants to know asks this.
    bool declaresModule(const camel::core::module::module_ptr_t &module) const {
        return program_ != nullptr && program_->units_.find(module.get()) != program_->units_.end();
    }

    /// The name phase of the module `module`: reads its construction tree into the program's
    /// name table -- its declarations and the one reading of its export list -- before the type
    /// check and before the module is declared. The table is built once for a program; a module
    /// already in it keeps the table it has.
    void declareNames(
        const camel::core::module::module_ptr_t &module, const camel::compile::gct::Tree &tree);

    /// The names of `module` as this program read them, or null when this program has no table
    /// for it (a module of another kind, or one not yet at its name phase).
    const camel::compile::name::ModuleNames *
    nameTableFor(const camel::core::module::Module &module) const;

    /// The name tables of this program, for a reader that answers an import row: the export set
    /// of the module a name is imported from, and the declarations it publishes.
    const camel::compile::name::NameTable &nameTables() const;

    /// One program's assembly, defined after `ModuleUnit` below.
    struct ProgramAssembly;
    /// Steps two and three for the closure of the module `module` (declared with declareModule
    /// on this builder): its unit and every unit it imports, directly or not. Builds the
    /// function bodies and the top-level values of the units, in the order of the imports, each
    /// one when it is first needed (so the top level of a module does not depend on the order it
    /// is written in); then links (captures, the summaries of effects and the warnings that need
    /// them).
    ///
    /// `assembly` is the program the build fills and links into: the entry program's (the
    /// context holds it; a program with `main`, or with `callEntry` false a library's build that
    /// only links into it), or a program of its own, which the caller made and holds. With
    /// `callEntry`, the root graph calls an entry function: `main` when `entryFunction` is null,
    /// for the program whose entry is `module`; the function `*entryFunction` for a library used
    /// as a program of its own (a pass written in Camel, run so by
    /// UserDefinedModule::compileAsProgram), whose root graph takes the function's type and holds
    /// the library's top-level values, so they are computed before the call, exactly as a
    /// program computes them before `main` (design principles 14.1); the function's captures
    /// are its value's closure, bound by that call. Without it this is a library's build: no
    /// entry call, no cache read (the definition libraries of operators are built so, by
    /// UserDefinedModule::compileAsLibrary). `expected` is the type of a generic entry function
    /// and `problem` receives why such an entry has no instance. False when a module is in error
    /// or a named entry has no graph.
    bool buildClosure(
        const camel::core::module::module_ptr_t &module, bool callEntry, ProgramAssembly &assembly,
        const std::string *entryFunction = nullptr, FunctionType *expected = nullptr,
        std::string *problem = nullptr);
    /// The assembly of the context's entry program: the one the context holds, made on first
    /// use and handed to the context once. Every program of the context is built by this one
    /// builder, so the context's own program lives here, not in the builder.
    ProgramAssembly &entryAssembly();

    /// The instance a host's call of the generic function(s) exported under `entryName` asks for,
    /// given the types its arguments have: the type parameters are fixed from those types alone
    /// (design principles 13.3 -- a host call has no expression to write type arguments or an
    /// expected result in), the instance's concrete function type is the template's with them
    /// substituted, and `instanceKey` is that instance's key in the compile-time table (design
    /// principles 14.3; modules/units 104: an instance is the same one wherever it is asked for).
    /// One candidate whose parameters take the types and whose `when` holds fixes the answer; the
    /// candidates that do not are skipped. When no candidate takes the call, or more than one
    /// does, the diagnostic a Camel call would report is reported into this builder's diagnostics
    /// at the declaration (`GenericArgumentsMismatch`, `WhenConditionUnmet`,
    /// `WithArgumentMissing`, the ambiguous call) and `BuildAbortException` is thrown.
    /// `resolved` is false for a name that is no type-parameter generic function at all -- the
    /// host calls it as an ordinary function then.
    struct HostCallResolution {
        bool resolved              = false;
        FunctionType *instanceType = nullptr;
        std::string instanceKey;
    };
    HostCallResolution
    resolveHostEntry(const std::string &entryName, const std::vector<Type *> &argumentTypes);

    /// The root graph of the program the build in progress works on: the top-level values of
    /// every unit the program holds are its nodes, and its exit is the call of the entry. Null
    /// between builds. A build's deep helpers read it through this; a reader outside a build
    /// names the program's assembly as a parameter.
    compile_graph_ptr_t rootGraph() const;
    /// The program the build in progress on this builder works on: the assembly its scope object
    /// set for the build, and restored when the build returns. A build's deep helpers read it
    /// through this; the encode, the manifests and the diagnostics name the assembly as a
    /// parameter.
    ProgramAssembly &programAssembly() const;
    /// The assembly a declaration of this builder belongs to: the program whose scope is current
    /// (a program of its own declaring its modules), or, outside any program's scope, the context's
    /// entry program's assembly. A declaration stands the builder in that assembly's root (so the
    /// block's ordinary function graphs are registered there before the declarations are walked),
    /// and its deep helpers read this assembly the way a build's read the program's.
    ProgramAssembly &declarationAssembly();
    /// The unit top node a handle names: the top node itself, or a root's copy of it from a
    /// program this builder built before. A unit's tables name one node for every program that
    /// shares the unit; a root's copy is the root's, so a lookup turns it back to the unit's node
    /// and the splice maps it into the root being built.
    node_handle_t canonicalTopNode(node_handle_t node) const;
    /// The units the program has linked from read-back bodies. A unit read back from the module
    /// cache is in this table after its graphs are in the program; the table is the program's, not
    /// a unit's, because the numbers in a row belong to this program.
    camel::compile::cache::LoadedUnits &loadedUnits() { return program_->loadedUnits_; }
    const camel::compile::cache::LoadedUnits &loadedUnits() const { return program_->loadedUnits_; }

    /// The in-memory manifests of the program's units, in declaration order. The program's
    /// assembly holds them; the rows are what the build installed and what each module's
    /// environment table holds, not an encoded body, and after a loaded body is linked the same
    /// rows name its installed graph ids. A unit whose row the build left for a reader is filled
    /// here, into the same assembly. `allUnits` reads the units declared in this builder
    /// (a foreign program's tables for a rule it runs), closure only otherwise. `assembly` is the
    /// program whose closure rows are read; a reader names it, and no reader falls back on a
    /// program the builder might be holding.
    std::vector<UnitManifest> unitManifests(const ProgramAssembly &assembly, bool allUnits = false);
    /// The same rows grouped into one table per module (an instance in its template's module),
    /// the program-wide instance table merged by instance key, and the program-wide
    /// module-to-unit map. `assembly` as for `unitManifests`.
    ProgramManifest programManifest(const ProgramAssembly &assembly, bool allUnits = false);
    /// Builds the environment tables from the unit manifests and the graphs the program holds,
    /// and attaches them to `program`: one table per loaded module, holding that module's
    /// top-level functions and the instances of its templates. A row whose graph the program
    /// does not hold is not an entry; an installed graph that still refers to such a row is
    /// refused. `allUnits` builds every declared unit's tables, for a program that runs a rule
    /// its builder declared without compiling its module. `assembly` is the program whose closure
    /// rows are read when not `allUnits`.
    void buildEnvTables(
        camel::runtime::Program &program, const ProgramAssembly &assembly, bool allUnits = false);
    /// The encoded environment-table key of each top-level function or generic instance the
    /// build has a graph for, by the graph id that graph has before the encoder runs. The encoder
    /// uses this to write a direct FUNC reference by name from the start; a graph id absent here
    /// is not a table entry and its direct reference stays by value. `allUnits` reads every unit
    /// the builder declared, for a program of its own whose bodies name keys of units outside the
    /// entry program's closure. `assembly` is the program whose closure rows are read.
    std::unordered_map<camel::runtime::GraphId, std::string>
    environmentKeysByGraph(const ProgramAssembly &assembly, bool allUnits = false);
    /// The top-level function and generic instance graphs the build has, by encoded
    /// environment-table key. With `tableEntriesOnly`, an instance is included only when a
    /// manifest row names it, as the tables will. `assembly` as for `environmentKeysByGraph`.
    std::unordered_map<std::string, DraftGraphBuilder *> environmentGraphsByKey(
        bool tableEntriesOnly, const ProgramAssembly &assembly, bool allUnits = false);
    /// The table rows the two lookups above read, in the order the program's units and instance
    /// records list them: the encoded key and the graph it names. `assembly` as for
    /// `environmentKeysByGraph`.
    std::vector<std::pair<std::string, DraftGraphBuilder *>>
    environmentRows(bool tableEntriesOnly, const ProgramAssembly &assembly, bool allUnits = false);
    /// Every encoded environment-table key the manifest rows name and the program graph number
    /// it names, read once from the rows the tables are built from: a top-level function row or a
    /// merged instance row whose graph the program places. A cached body's by-name function
    /// constants resolve through this map so the load keeps no builder alive. `assembly` is the
    /// program whose closure rows are read.
    std::shared_ptr<const std::unordered_map<std::string, std::uint32_t>>
    environmentFunctionNumbers(const ProgramAssembly &assembly);
    /// The declared graphs of the units this build compiles from source, in graph order, for the
    /// encoder to take as roots beside the entry graph. A unit's output is all its declared
    /// function graphs and the environment tables name every top-level function it declares,
    /// whether anything calls it or not: an imported module's unused function is encoded like a
    /// used one, so a cached body that names it by name and a cache write that carries its graph
    /// both find it in the program. A unit taken from the cache keeps its graphs for the load to
    /// lay in at the declared numbers, so its declaration graphs are not offered here.
    /// Before it answers, it freezes the slot layouts of the units this build compiles from source:
    /// each frame and static slot that declared an open signature records the closed signature of
    /// the same parts, once the unit's bodies have published their resources. This is the graph
    /// freeze the runtime graph makes for a node's type (`typeIdOf`), made for the slot lists at
    /// the one moment both the runtime program and the cache writer take the graph. `assembly` is
    /// the program whose closure units are offered and whose root's subgraphs are read.
    std::vector<compile_graph_ptr_t> unitGraphsToEncode(const ProgramAssembly &assembly);

    /// The program's top-level graphs: the graphs hanging directly from the root and from each of
    /// its units' top graphs. A unit's graphs stay under its own top graph; the root holds the
    /// spliced copies of the units' top-level values and the entry call. `assembly` is the program
    /// whose units are read.
    std::vector<compile_graph_ptr_t> programTopSubgraphs(const ProgramAssembly &assembly) const;

    /// Builds in this program every top-level function the bodies this program's cache hits hold
    /// name by environment-table key, and returns the compile graphs those keys name. A name in
    /// a cached body stands for a function the writer of that body built from source and whose
    /// graph has a body; a warm program that loads the body without building the named function
    /// would hold an empty declaration graph where the name points (an ambient prelude function
    /// the hit left to be built on demand). The name is read off the table rows, whose key
    /// signature is the declared signature and so does not move as the body is built. A name
    /// whose key names an instance graph, or a graph this program does not declare, is left to
    /// the loader and the tables. Every graph returned must be among the roots of the encode
    /// that follows. `assembly` is the program whose closure units are read.
    std::vector<compile_graph_ptr_t> buildNamedFunctionTargets(const ProgramAssembly &assembly);

    /// The same, for the bodies a program of its own loads: the graphs the names in `bodies`
    /// refer to, built where a name stands for a function only declared, in the order the bodies
    /// are met (deduplicated). `assembly` is the program whose closure rows are read.
    /// `loadUnitBodies` (a program of its own) hands back the answer for the units it loads, and
    /// the encode of that program takes each graph as a root.
    std::vector<compile_graph_ptr_t> namedFunctionTargetsOf(
        const std::vector<const camel::compile::cache::UnitBody *> &bodies,
        const ProgramAssembly &assembly);

    /// Closes the signature each frame and static slot of a source-built graph records, when its
    /// parts are settled: the result its body decided and the resource set the effect analysis
    /// published. A slot whose signature is still undecided, or whose type is a composite over an
    /// open signature, is left as it stands; a slot already closed is left untouched.
    void freezeStoredTypes();
    /// How a loaded body's instance graphs take their numbers in the program it is loaded into.
    enum class UnitBodyNumbering {
        /// The entry program's load: an instance graph the program already holds for the body's
        /// instance key (built there, or loaded for an earlier unit) is shared -- the body's copy
        /// is not bound and its key keeps the number of the graph the program holds -- and an
        /// instance the program holds none for takes a free number.
        Shared,
        /// A program of its own's load: every instance graph takes a free number and the body's
        /// instance keys resolve to the numbers this load places them at. A program of its own
        /// pins the entry program's tables and names the same graphs at the numbers it loads them
        /// at, so its instances stand apart from the entry program's.
        Fresh,
    };

    /// One load of cache bodies into a program: both programs the compiler builds load bodies
    /// through here. The entry program loads after its encode every hit unit whose record the
    /// program does not hold yet (`Shared` numbering, `roots` null): its declared graphs at the
    /// numbers its declarations hold, an instance the program already holds shared, and the loaded
    /// declarations bound back into the root. A program of its own loads before its encode the
    /// bodies of the hit units the graphs `roots` reach and of the units those bodies call
    /// (`Fresh` numbering): its declared graphs at the numbers its declarations hold, every
    /// instance and nested graph at a free number, and each reached placeholder's runtime graph
    /// reported in `preloaded`.
    struct UnitBodiesLoad {
        camel::runtime::Program *program = nullptr;
        /// The numbering the load gives a body's instance graphs; it also states which program the
        /// load serves (`Shared`: the entry program's load, `Fresh`: a program of its own).
        UnitBodyNumbering numbering = UnitBodyNumbering::Shared;
        /// A program of its own: the graphs whose reachable placeholders select the units to load.
        /// Null is the entry program's load, which loads every hit unit the program does not hold.
        const std::vector<compile_graph_ptr_t> *roots = nullptr;
        /// Out, a program of its own: the graphs the loaded bodies' by-name references name (see
        /// `namedFunctionTargetsOf`), built here when the name stands for a function only declared.
        /// The encode after this call takes them as roots.
        std::vector<compile_graph_ptr_t> *namedTargets = nullptr;
        /// Out, a program of its own: each placeholder compile graph of a reached unit and the
        /// runtime graph bound for it, the set `encodeToRuntimeProgram` takes.
        std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> *preloaded =
            nullptr;
        /// In/out, a program of its own: the map a by-name function constant of a loaded body
        /// resolves through when its graph is not bound at an entry-program number here: the
        /// caller fills it with the number each compile graph its encode builds took (the encoder
        /// takes it as `encodedNumbers`), and a name that names no loaded body's graph waits for
        /// the fill after that encode.
        std::shared_ptr<std::unordered_map<std::uint32_t, std::uint32_t>> encodedNumbers;
        /// Out: the function values of the loaded blocks that wait for the program's tables, to
        /// fill with `fillGraphBlockFunctionValues` once the tables are built.
        std::vector<camel::runtime::GraphBlockDeferredFunctionValue> *deferredFunctionValues =
            nullptr;
    };
    /// Loads the bodies `load` selects into `load.program` in the numbering `load.numbering`
    /// gives. False, with `why` and (when given) the name of the unit whose body was refused in
    /// `failedUnit`, when a unit's body cannot be loaded; the entry program's caller records the
    /// miss and reports the refusal, and a caller that drops a program of its own drops the graphs
    /// this call bound into it. `assembly` is the program the load belongs to: the entry program's
    /// load reads its closure units, its root and its entry from it; a program of its own's load
    /// reads the program's closure units and fills its manifests from it.
    bool loadUnitBodies(
        UnitBodiesLoad &load, const ProgramAssembly &assembly, std::string &why,
        std::string *failedUnit = nullptr);

    /// Encodes `roots` into `program`, a program of its own: one the context reserved for a rule
    /// instance (`publish`) or for a definition or pass library (`encodeProgram` with fresh
    /// numbers). The bodies of the hit units the roots reach are loaded into `program` before
    /// anything is encoded, so a declaration graph a cache hit left a placeholder is never
    /// encoded from its empty draft; `encoded` receives the runtime graph of each root in `roots`
    /// order. `assembly` is the program the instance is made from (the entry program's for a rule
    /// instance, the program of its own for a library or a definition). False, with `why` (and the
    /// unit whose body was refused, when one is named), when a reached unit's body cannot be
    /// loaded; nothing is encoded then. A placeholder the encode reaches outside the preloaded
    /// bodies is the compiler's own error. When `deferred` is given, the encode leaves the static
    /// function values for the caller to make after the program's tables are attached, with
    /// `materializeDeferredFunctionValues`.
    bool encodeOwnProgramRoots(
        camel::runtime::Program &program, const std::vector<compile_graph_ptr_t> &roots,
        const ProgramAssembly &assembly, std::vector<camel::runtime::GCGraph *> &encoded,
        std::string &why, std::string *failedUnit = nullptr,
        std::unique_ptr<DeferredFunctionValues> *deferred                            = nullptr,
        std::vector<camel::runtime::GraphBlockDeferredFunctionValue> *loaderDeferred = nullptr);

    /// Records on the graph the module whose table its body resolves its names in. The creator of a
    /// compile graph states it once here, when the graph is made: the graph reads its names in the
    /// table of the module being built, so a graph inside a lambda follows the enclosing body's
    /// module and a generic instance reads its names in the template's module.
    void noteGraphCreator(DraftGraphBuilder *graph);

    /// What the built program's nodes and root subgraphs belong to, as `reportUnitOwnership`
    /// prints it: how many each unit's build made, and the references that leave a unit's segment.
    /// Of each kind of disagreement only the first is kept, not a list.
    struct UnitOwnership {
        /// A root node, or a root subgraph, written in another module than the one that owns it.
        struct CrossUnit {
            /// The node's ref, or the graph's id.
            std::uint32_t id = 0;
            /// The module that owns it, and the path it is written in.
            std::string owner;
            std::string writtenIn;
            bool present = false;
        };
        /// A graph that names in its payload a graph of another unit's segment.
        struct CrossSegment {
            /// The graph that names another, and the module that owns it.
            std::uint32_t graph = 0;
            std::string from;
            /// The graph named, and the module that owns it.
            std::uint32_t referenced = 0;
            std::string to;
            bool present = false;
        };
        /// The root nodes: how many, how many no unit owns, how many the build made itself (a port,
        /// a constant folded out of one) and so have no file, and how many are written in another
        /// unit than the one that owns them.
        std::uint32_t nodes           = 0;
        std::uint32_t unownedNodes    = 0;
        std::uint32_t sourcelessNodes = 0;
        std::uint32_t crossUnitNodes  = 0;
        CrossUnit firstCrossNode;
        /// The root subgraphs, counted the same way, and how many of them are the graph of a
        /// generic instance -- with the units that asked for one, in the order the graphs were
        /// made.
        std::uint32_t graphs          = 0;
        std::uint32_t unownedGraphs   = 0;
        std::uint32_t crossUnitGraphs = 0;
        std::uint32_t instanceGraphs  = 0;
        std::vector<std::string> instanceOwners;
        CrossUnit firstCrossGraph;
        /// The segments: how many units have one, which they are, and the graphs they hold in all.
        std::uint32_t segments = 0;
        std::vector<std::string> segmentNames;
        std::uint32_t segmentGraphs = 0;
        /// The graph references the segments name, how many of them leave the segment that names
        /// them, and how many call sites the graphs have.
        std::uint32_t payloadGraphReferences = 0;
        std::uint32_t crossSegmentReferences = 0;
        std::uint32_t callSites              = 0;
        CrossSegment firstCrossSegmentReference;
    };

    /// The ownership `reportUnitOwnership` prints, as data: from the source each root node and root
    /// subgraph came from, read against the table that says which unit's build made it. Zeros when
    /// there is no root graph or no source context -- the two conditions the reading needs.
    UnitOwnership unitOwnership() const;

    /// The instance of one registered generic rule at `types`: its two sides and its condition,
    /// built here, in the builder the rule's templates belong to (where it was declared). Answers
    /// false with `why` when no instance can be made, and reports nothing on the way: a failed
    /// instantiation is quiet (the rule on
    /// `generic-rule-instantiation-set-and-predicate`), and only `why_not` repeats `why`.
    ///
    /// Public because the context's table of generic rules calls it where a rule is applied
    /// (rule_templates.cpp): the library was built long before, and an instance belongs to the
    /// builder that declared the rule.
    /// `baseOnly` says the ask is the rule's matching shell for a rule whose right side reads
    /// matched values: its left side and condition are built, and its right side is the left side
    /// as a placeholder (the engine replaces it by the bound instance's right side before it
    /// applies anything).
    bool instantiateRuleTemplates(
        const GenericRuleEntry &entry, const std::vector<Type *> &types,
        const RuleWithArguments &with, const StaticBindings &bindings, bool baseOnly,
        compile_graph_ptr_t &lhs, compile_graph_ptr_t &rhs, compile_graph_ptr_t &when,
        std::string &why);

    /// What the condition of a generic rule says about one type tuple, at compile time (`check`
    /// enumerates the instances of a generic rule over the registered types that its condition
    /// admits). The condition's type-level part alone is asked -- the type arguments of its
    /// predicate calls are bound to the tuple -- so nothing is instantiated and nothing is
    /// sampled: a conjunction answers as soon as one side settles it, and a condition that reads
    /// the values it matches is `ValueDependent`. Public for the same reason
    /// `instantiateRuleTemplates` is (rule_templates.cpp calls it where a rule is checked).
    RuleConditionAt ruleConditionVerdict(
        const GenericRuleEntry &entry, const std::vector<Type *> &types, std::string &why);

    /// Runs `body` with the state of `module`'s unit in force: the same state a top-level
    /// declaration of that module is built in (its diagnostics, its construction tree, its module
    /// and its scopes, `UnitContext`). An instance of a generic rule of that module is built this
    /// way, long after the module was built, because a body build resolves names as the module
    /// does. Answers false when this builder declared no such module; the state is restored
    /// whatever `body` does, exception or not. `diags`, when given, is the sink `body`'s reports
    /// go to instead of the unit's own: a host call's resolution reports into the call's
    /// diagnostics and leaves the module's own as they were.
    bool inModule(
        const camel::core::module::module_ptr_t &module, const std::function<void(Builder &)> &body,
        const camel::core::error::diagnostics_ptr_t &diags = nullptr);

  private:
    struct ModuleUnit;
    struct EffectAnalysis;
    struct GroupCaptures;

  public:
    /// Takes the interface the unit's declarations have, where the module's signatures are frozen
    /// and before any body is built: the exit type each declared function graph's declaration
    /// gives it, and the fingerprint of the interface the export surface names for this unit. The
    /// cache read compares a record's declared interface with that fingerprint and the cache write
    /// records it, so both sides read the same one reading.
    void freezeDeclaredInterface(ModuleUnit &unit);
    /// Takes the cache's answer for this unit, after the module is declared and its imports are
    /// known. A `Hit` is accepted only when the body names the unit's own declared function graphs
    /// and its interface is the one this source exports; the unit's function bodies are then not
    /// built and the body is loaded at the unit's graph numbers after the program is encoded. A
    /// unit whose top level holds values is taken too: the body carries its function graphs only,
    /// so the values are built from their declarations while the function bodies stay unbuilt.
    /// Returns true when the unit was taken from the cache. Opens the unit's `cache.*` row; a unit
    /// this slice does not cache says why in that row.
    bool readUnitFromTheCache(ModuleUnit &unit);
    /// Takes a unit's record at the end of its declaration, for a unit whose record carries no body
    /// graph: a unit of declarations only, like a module of types and templates or the ambient
    /// prelude declared and never built. The record is checked against the declaration just
    /// frozen -- its declared interface, its settled interface, its declared graphs' effects and
    /// the closure of its imports -- and a `cache.hit` row is recorded when they agree. A unit
    /// that declares no function graph is taken from the cache here; a unit whose declared graphs
    /// are built on demand is not, and its record is written again as before.
    bool readDeclarationRecord(ModuleUnit &unit);
    /// Notes that the source of `module` is about to be read. When it is the entry module of the
    /// program this context builds, the cache is in force from here: the records of the units
    /// the program imports are read before their source is parsed.
    void noteSourceRead(const camel::core::module::Module &module);
    /// Notes that a module is being compiled as a program of its own (`compileAsProgram`), or that
    /// that compile has returned. Such a program takes no body from a record at its build (see
    /// `buildClosure`), so while it compiles a record whose functions are its facts cannot declare
    /// the unit: the unit is declared from its source, where its functions have their bodies, as a
    /// record that states none of its function facts is.
    void noteOwnProgramCompiling(bool compiling);
    /// Notes that the cache declined to state `module`'s declarations, and at which stage: a key
    /// refused the container (`keymismatch`), the container could not be read or is not one this
    /// build reads (`unreadable`), the record's declaration facts declined (`facts`), or its
    /// declaration rows declined (`rows`). The last note before the module's source is read is
    /// what `noteCacheSourceFallback` counts; an empty stage (no container was there at all) is
    /// not recorded.
    void noteCacheDecline(const camel::core::module::Module &module, std::string_view why);
    /// The source of `module` is about to be read with the cache having declined its
    /// declarations: counts `cache.source.<why>` once for the stage the cache last declined at,
    /// and forgets it. Called by the source reader when both the record and the declaration rows
    /// left the module to its source; a module the cache was not asked about is not counted.
    void noteCacheSourceFallback(const camel::core::module::Module &module);
    /// Reads the record of a unit whose source has not been read yet and declares its module
    /// from the declarations the record carries, before any source is parsed: a unit whose
    /// declarations are a catalogue of keys is declared as those keys describe, a unit whose
    /// declarations are its tags alone is declared as the empty module with the record's tag
    /// declarations on it, and a unit with no declarations at all is declared as the empty
    /// module. True when the module is declared this way (`tree` is the tree its declarations
    /// were made from); false leaves the module to the source path, with nothing of the module
    /// changed. `typeCheck` is the check of the declarations the record states as facts; the rows
    /// a types-only unit's record leaves to its text are checked by `declarationCheck`, which
    /// `ensurePending` runs over the tree those rows are lowered into (units.cn.md 6).
    bool declareUnitBeforeParse(
        const camel::core::module::module_ptr_t &module,
        std::unique_ptr<camel::compile::gct::Tree> &tree,
        const std::function<bool(camel::compile::gct::Tree &)> &typeCheck,
        const std::function<bool(camel::compile::gct::Tree &)> &declarationCheck,
        const std::function<void()> &clearCheck);
    /// The one entry a lookup asks when a name of a module declared from its record is not
    /// declared yet: the record left rows without facts pending, and the unit's declaration rows
    /// are parsed from its record's slices and declared here. A name no pending row holds, and a
    /// unit already declared or being declared, is a no-op. The name tables and the export
    /// table's missing hook come here; nothing else calls it.
    void ensurePending(const camel::core::module::Module &module, const std::string &name);
    /// Reads every pending row of this program's units, one name at a time through
    /// `ensurePending`: a program of its own declares the context's modules from the trees the
    /// context's program filled, and a body it builds may name a row no lookup there asked for.
    void readPendingRows();
    /// Installs `ensurePending` as the export table's missing hook: a name lookup that finds
    /// nothing asks it and reads the table again. Called before a unit is declared from its
    /// record, so the hook is in place before any name the record left pending is read.
    void installPendingHook();
    /// Declares a unit whose declarations the record states as facts before any source is read:
    /// the record's rows carry a function's closed signature, a type's structure, a value's
    /// constant, an operator declaration's signature, and a tag or resource its places,
    /// parameters, modifiers and members, so the declaration tree is made from the rows and no
    /// declaration text is parsed. Only a unit whose every row states its facts is declared this
    /// way; the declarations are checked through `typeCheck` before the module is declared, so a
    /// checker error leaves the module to the rows or source path as a record that does not
    /// answer; true when the module is declared this way (`tree` is its declaration tree), false
    /// leaves the module to the source path, with nothing of the module changed. `clearCheck`
    /// drops the check's objects `typeCheck` made on the front end before the trial tree is
    /// released. A unit whose rows are all types and generic functions is declared with those
    /// rows pending, `declarationCheck` kept for the check `ensurePending` runs when a lookup
    /// reads them.
    bool declareUnitFromCatalogueFacts(
        const camel::core::module::module_ptr_t &module,
        const camel::compile::cache::UnitCacheReading &reading,
        std::unique_ptr<camel::compile::gct::Tree> &tree,
        const std::function<bool(camel::compile::gct::Tree &)> &typeCheck,
        const std::function<bool(camel::compile::gct::Tree &)> &declarationCheck,
        const std::function<void()> &clearCheck);
    /// The imports a record names, compiled to their declarations and checked against the closure
    /// the record states, their bindings noted on the module in the order they were written.
    /// `declareUnitFromCatalogueFacts` takes the record's imports this way. False leaves the
    /// module to the source path.
    bool adoptCatalogueImports(
        const camel::core::module::module_ptr_t &module,
        const camel::compile::cache::UnitRecord &record);
    /// The first half of `adoptCatalogueImports`: the imports are compiled to their declarations
    /// and the closure the record states is checked against the records they carry, nothing is
    /// noted on the module. A unit whose facts are read before its record is taken compiles its
    /// imports with this, so a record the read then declines leaves the module's import bindings
    /// to the path that takes it.
    bool prepareCatalogueImports(
        const camel::core::module::module_ptr_t &module,
        const camel::compile::cache::UnitRecord &record);
    /// The second half of `adoptCatalogueImports`: the record's import statements are replayed on
    /// the module in the order they were written, the bindings the construction tree would note.
    bool noteCatalogueImports(
        const camel::core::module::module_ptr_t &module,
        const camel::compile::cache::UnitRecord &record);
    /// Declares the tags and resources a unit's record states as facts: the declarations its
    /// catalogue rows carry outside their text. Called by the declaration of every unit whose
    /// record states them, after the root graph exists and before the module's names are read, and
    /// by the pending read before the slices are lowered, because a tag a declaration names
    /// and a resource an atomic clause touches are looked up there. A unit's rows are installed
    /// once; a second call for the same module declares nothing.
    void declareCatalogueAuxRows(const camel::core::module::module_ptr_t &module);
    /// Takes the hit body a unit's declarations carry in the context's program, for a program of
    /// its own: the context's program read the unit's record and took its function graphs from the
    /// body, so the construction tree this program declares the unit from states its declarations
    /// and not the graphs of its bodies. The unit's function declarations become placeholders and
    /// the body is loaded into this program when it is encoded (`encodeOwnProgramRoots`), at the
    /// declarations' numbers. Nothing is read from the cache and nothing is written to it for this
    /// program's own units. Called by `declareModule` after the declarations and their interface
    /// are frozen; false when there is no such hit, or for the context's own builder.
    bool takeContextUnitBodyHit(ModuleUnit &unit);

    /// Finishes a unit whose body `takeContextUnitBodyHit` took: builds its top-level values, the
    /// captures its cached graphs record, and files its rules, as a hit in the context's program
    /// does. Called by `buildFrom` before the unit's build; false when the unit takes no body from
    /// the context's program.
    bool buildUnitWithTakenBody(ModuleUnit &unit);
    /// Files the rule index of a unit's module: the rules the declarations state, the head each
    /// compiled to and the types it compiled to. `buildFrom` calls this after the body is built
    /// and `fileRulesOfCachedUnit` when the body came from the cache, so a cold build and a hit
    /// ask the same table.
    void fileRuleHeads(ModuleUnit &unit);
    /// Files the rule index for a unit whose body came from the cache: the rules and their heads
    /// were read with the module's declarations, so the pool holds them for a cached body as it
    /// does for a body built from source.
    void fileRulesOfCachedUnit(ModuleUnit &unit);
    /// Writes the bodies of the units that were built from source, once the encoded graphs exist:
    /// the body is the runtime graph blocks of the unit, its interface and its record.
    void writeUnitsToCache(const camel::runtime::Program &program, const ProgramAssembly &assembly);

  private:
    // ---- The modules of the program ----
    // What the builder keeps of one module: its tree, its diagnostics and the scopes of its
    // top level (the names it declares; its functions are graphs whose scopes are entered
    // from these). A function body of the module is built with these in force, whichever
    // module asks for it.
    class SpeculativeInstantiation;

    /// The declarations a unit's construction tree holds, read against the unit's scopes: its
    /// generic templates, its declarations, the rules of its catalogue operators, its kernels,
    /// its top-level values and functions, and its exports. The builder must be the unit's own
    /// (`builderFor`) and its scopes are entered here for the duration; diagnostics are the
    /// unit's. `declareModule` and the declaration of a unit whose pending rows were read later
    /// both come here: the one place the reading of a unit's declarations is written. The root's
    /// first `from` nodes are the declarations it already holds: a later call declares only the
    /// declarations the tree gained since, and the groups and exports the first call made stay.
    void declareUnitNodes(ModuleUnit &unit, GCT::Tree &tree, std::size_t from = 0);

    /// The name table of a unit whose pending rows were read after its declaration: the names
    /// the tree now holds are read into the table the module already has, in place. A lookup
    /// holds that table's address and the unit had no declarations before, so the addresses of
    /// the declarations it now names are the new ones and the table is the same one.
    void rebuildNamesInPlace(
        const camel::core::module::module_ptr_t &module, const camel::compile::gct::Tree &tree);

    /// Declares a unit whose declaration rows were left pending, on the unit's own builder: the
    /// rows were parsed into the unit's tree by the caller, which also read the unit's names
    /// (`rebuildNamesInPlace`); this lowers the declarations the tree now holds into the unit and
    /// exports them. The interface the unit froze when it was declared from the record stays as
    /// it is: the record states the interface the unit has, and its rows agree with it. The root's
    /// first `from` nodes are the declarations the unit already holds; only the ones the rows
    /// added are declared here.
    void declarePendingUnit(
        const camel::core::module::module_ptr_t &module, ModuleUnit &unit, std::size_t from = 0);

    /// The unit's interface and graph shape, once its body has been built (or, for a hit, once the
    /// cached interface has been checked): the fingerprint an importer keys on, and whether the
    /// unit's graphs are exactly its declared function graphs, which is what a body can carry.
    void finishUnitCache(ModuleUnit &unit);
    /// A unit's write-side refusals that are known before the entry program's encode gives its
    /// graphs their body shape: a declared function graph that was not built here, a function
    /// row the read left to the unit's text, and a tag declaration the record cannot carry.
    /// Returns the refusal text (after "Module '<name>' is not cached: "), empty when those
    /// pass. `tagRows` and `ruleRows`, when not null, receive the rows a written record carries.
    /// A unit is written whole or not at all: there is no record that carries a unit's
    /// declarations without the bodies of every function it declares. `writeUnitsToCache` asks
    /// this one question and writes a unit only when nothing is refused.
    std::string cacheRecordRefusal(
        const ModuleUnit &unit, std::vector<camel::compile::cache::UnitRecord::TagDecl> *tagRows,
        std::vector<camel::compile::cache::UnitRecord::RuleRow> *ruleRows);
    /// True when the writer would still write `unit` after the entry program's encode, as far
    /// as the record, the unit's build state and the program's modules decide it beforehand:
    /// the entry module, a unit already hit or written, an unfinished interface or effect fact
    /// and the record refusals all say the unit is not written.
    bool unitIsCacheWritable(const ModuleUnit &unit);
    /// Builds the unit's top-level values from their declarations, leaving its function graphs
    /// alone: the values a hit needs (a cached function's captures, another unit's reads) are
    /// program nodes the declarations make, and the body carries no top-level segment.
    void buildTopLevelValues(ModuleUnit &unit);
    /// Turns the capture names a hit read from a cached function graph into the entries its
    /// callers link as With inputs. Each name is the declaration identity of a top-level value
    /// (`moduleIdentity::name`, `declarationIdentityText`); a name with no identity is a value of
    /// the capturing module. The value is built if it is not. A graph that already holds captures
    /// (one whose body a caller built from source before the hit) keeps them.
    void restoreCachedCaptures(DraftGraphBuilder *callee);
    /// The graph ids of the unit's declarations that are function graphs, sorted by id.
    std::vector<camel::runtime::GraphId> declaredFunctionGraphs(const ModuleUnit &unit) const;
    /// The declared function graphs of `unit`: the graphs its declarations carry, in graph-number
    /// order, each graph once. The writer reads the facts the functions settle to from them and
    /// the reader checks the record's facts of those same graphs against them.
    static std::vector<compile_graph_ptr_t> declaredFunctionGraphsOf(const ModuleUnit &unit);
    /// The graphs the unit owns: the graphs hanging under its top graph (the unit top graph
    /// itself is the outermost of them and belongs to the unit), sorted by id. The entry unit also
    /// owns the root's subgraphs, which are the entry program's own.
    std::vector<const DraftGraphBuilder *> ownedGraphs(const ModuleUnit &unit) const;
    /// Checks the constants of the unit's output where the unit hands it over: every constant in
    /// the static area of a graph the unit owns is one the table in
    /// `camel/runtime/static_constant_table.h` names (docs/design/modules/units.cn.md, 3.1). A
    /// constant the table does not name is a defect of the compiler, reported as a warning naming
    /// the module, the declaration and the kind; the program still compiles and runs, and the
    /// check is made whatever the cache does with the unit (the entry module included).
    void checkUnitOutput(const ModuleUnit &unit);
    /// True when the unit's module declares rules at its name phase: a rule set (`declaresRuleSet`)
    /// or a rule head the declarations collected. A rule-declaring unit is cacheable: the record
    /// carries its rules by identity, and a hit re-registers those rules from the same declarations
    /// under the program's own numbers. What the cache still does not answer for such a unit is its
    /// declarations: the rule heads and the operator URIs they resolve to are read from the
    /// declarations, so it is declared from its source (`readDeclarationRecord` refuses it) and its
    /// body is the part the cache carries.
    bool unitDeclaresRules(const ModuleUnit &unit) const;
    /// The rules the unit's module declares, as the name phase collected them, each with the
    /// operator URIs its head resolves to now: one per operator for a single operator, the group's
    /// entries for a spelling that names several, `uriOfCallForm`'s operator for a call-form head,
    /// and the head as written when nothing places it. This is the resolution `fileRuleHeads` files
    /// the index under and the record writes the rule's identity from, so a cold build, a hit and
    /// a record's check all read the same answer.
    ///
    /// The answer is resolved once, when the module is declared (`registerDeclaredRules`), and kept
    /// on the unit: a rule's entry is registered with the head of its declaration at that same
    /// moment, before any body exists and the same for a cold build and for a cache hit.
    std::vector<camel::core::RuleObject> resolvedRuleHeads(const ModuleUnit &unit);
    /// The rule of `name` the module declares, with the head resolved as `resolvedRuleHeads` does,
    /// or null when the module declares no rule of that name.
    const camel::core::RuleObject *
    resolvedRuleHeadOf(const ModuleUnit &unit, std::string_view name);
    /// The resolution `resolvedRuleHeads` computes once for the unit: the rules of the module's
    /// pool, each with the operator URIs its head resolves to in this program.
    std::vector<camel::core::RuleObject> computeResolvedRuleHeads(const ModuleUnit &unit);
    /// Registers the entry of every rule of the module that is instantiated -- one whose head
    /// declares type parameters or `with` parameters, or whose right side reads a matched `const`
    /// parameter under a `static` step -- from its declaration: the entry is made once per module
    /// loaded, at the module's name phase, with the head, the sides and the family fact the
    /// declaration carries, before any body is built. The maker of such a rule names it by its
    /// module and its name; `settleGenericRuleMaker` finds this entry and writes no number of the
    /// rule table into the body, so a cached body is the same bytes in every program.
    void registerDeclaredRules(ModuleUnit &unit);
    /// The rule rows a record of this unit carries: one per declared rule, by identity (module key,
    /// name, head, operator-head flag, operand count, operator head URIs), sorted so two records of
    /// the same rules write the same bytes. Empty for a unit that declares none.
    std::vector<camel::compile::cache::UnitRecord::RuleRow> ruleRowsOf(const ModuleUnit &unit);
    /// Empty when the rules the record lists are the rules the module declares in this program;
    /// otherwise the sentence saying which rule the record lacks or lists that the module does not
    /// declare. The hit path asks this before it moves any state: a record whose rules are not the
    /// module's is a miss, never a hit whose body would run under another program's rule numbers.
    std::string
    ruleRecordDetail(const ModuleUnit &unit, const camel::compile::cache::UnitRecord &record);
    /// One unit a unit's imports reach: its module's name and source path, and the fingerprints
    /// of the interface and of the arrangement facts its program entry holds.
    struct ImportClosureRow {
        std::string name;
        std::string path;
        std::string interfaceKey;
        std::string arrangementKey;
    };
    /// The units this one imports, directly or through the imports of those units, sorted by
    /// name, interface key and arrangement key; false when one of their interfaces is not known
    /// yet. A module the compiler is built with has an identity of its own for its interface key
    /// and no arrangement key.
    bool importsClosureOf(const ModuleUnit &unit, std::vector<ImportClosureRow> &rows) const;
    /// The canonical fingerprint of the units this one imports, directly or through the imports
    /// of those units, or false when one of their interfaces is not known yet.
    bool importsFingerprintOf(const ModuleUnit &unit, std::string &fingerprint) const;
    /// The rows of the unit's imports closure that differ now from the rows its record names,
    /// in a short form for a miss's message: which member moved and which of its keys moved. A
    /// closure key that a build compares as one hash says only that "an imported unit's interface
    /// moved"; this names the unit. Empty when the closure is not known yet or agrees.
    std::string importsDriftDetail(
        const ModuleUnit &unit, const camel::compile::cache::UnitRecord &record) const;
    /// The unit's exported generic templates, each with the digest of its declaration as a
    /// name-resolved declaration and the interface facts of the unexported declarations its body
    /// reaches. The digest reads the graphs' signatures as they stand when it is taken: the
    /// declared ones before the bodies are built, the settled ones after, and
    /// `readUnitFromTheCache` and `finishUnitCache` each take it at their point.
    std::vector<camel::compile::cache::UnitInterfaceTemplate>
    templateInterfaceFacts(const ModuleUnit &unit, std::set<std::string> *reached = nullptr) const;
    /// Whether the declaration writes a default on one of its parameters. A parameter without one
    /// keeps its place in the list with a null expression, so the list being there says nothing.
    /// A function row cannot state a default, so such a function stays a plain row and is parsed
    /// from its text: the writer and the check that reads the rows' facts back agree by asking
    /// this.
    static bool
    writesParameterDefault(const camel::compile::gct::Tree::ParameterDefaults *defaults);
    /// The `def` fact of a declaration's parameter defaults: one item per defaulted parameter,
    /// `w<index>=<word>` for a `with` parameter and `n<index>=<word>` for an ordinary one, the word
    /// a scalar's data fact or `q` for a null; `-` when the declaration writes no default. False
    /// when a default is not a constant the fact states, in which case the row stays plain. The
    /// facts writer and the check that reads the rows' facts back agree by asking this.
    static bool
    defaultFactsOf(const camel::compile::gct::Tree::ParameterDefaults *defaults, std::string &out);
    /// The unit's declaration catalogue: one row for each top-level declaration the interface
    /// carries (an exported one, one a generic reaches, or one a load has to register), with its
    /// text's span and hash, its namespace and `using` bindings. The inferred facts are filled
    /// after the bodies are built (`inferredInterfaceFacts`).
    camel::compile::cache::UnitDeclarations
    declarationInterfaceFacts(const ModuleUnit &unit, bool settled);
    /// The interface the unit's declarations settle to, without the facts its function bodies
    /// settle to: the entries its exports give, the templates its exported generics state and the
    /// declaration catalogue with the inferred facts the declarations state. The writer records
    /// this interface -- as it stands for a declaration-only record, with the function facts added
    /// afterwards (`functionInterfaceFacts`) for a body record -- and the reader checks a record's
    /// declared interface against the same facts, so both assemble it here. False with `detail`
    /// when the exports do not read as an interface.
    bool settledInterfaceFacts(
        const ModuleUnit &unit, const std::string &moduleIdentity,
        const std::vector<camel::runtime::GraphId> &declared,
        camel::compile::cache::UnitInterface &iface, std::string &detail);
    /// Compares the facts the unit's operator and pass rows state with the declarations the unit's
    /// name table and construction tree hold, item by item: the URI, the signature's entry in the
    /// unit's type table (and whether the entry needs the unit's declarations to read: `sigctx`),
    /// the call form's counts, the declared parameter defaults (`def`), and a pass's condition.
    /// Called from the writer under `CAMEL_TEST_INTERFACE_ROWS`; a difference is thrown with the
    /// unit, the row and the two readings, and a clean unit prints its counts to the standard
    /// error.
    void checkInterfaceRowFacts(const ModuleUnit &unit);
    /// Compares the facts the unit's tag and resource rows state (the auxiliary rows) with the
    /// declarations the module holds, item by item: a tag's places, parameters, type parameters,
    /// function type parameters, aliases and condition, and a resource's modifiers and members.
    /// The written type text is no fact; a Value parameter names an entry of the unit's type
    /// table, compared as a signature index is. Called from the writer under
    /// `CAMEL_TEST_INTERFACE_ROWS` beside `checkInterfaceRowFacts`; a difference is thrown with
    /// the unit, the row and the two readings, and a clean unit prints its counts to the
    /// standard error.
    void checkInterfaceAuxFacts(const ModuleUnit &unit);
    /// The facts a function body settles to, keyed by the declaration row they belong to: the
    /// resources of its signature, whether a caller may arrange it freely, an inferred result
    /// type when the declaration wrote none, and the top-level names its graph captures.
    void functionInterfaceFacts(
        const ModuleUnit &unit, const std::vector<camel::compile::cache::UnitGraphEffect> &effects,
        const std::vector<compile_graph_ptr_t> &declaredGraphs,
        const std::vector<std::string> &declaredExitMangles, const std::vector<std::string> &rows,
        std::vector<std::string> &inferred);
    /// The cache is a feature of the context's own program: a program of its own numbers its
    /// graphs afresh and is not read back or written.
    bool cacheAppliesToThisBuilder() const;
    /// Resolves one R1 module identity of a cached body's origin table to the source file this
    /// program's module with that identity holds, for re-registering the body's origins. False
    /// when no module of this program has the identity or its file cannot be read.
    bool cachedOriginSource(
        std::string_view identity, std::string &path, std::string &content,
        std::string &detail) const;
    /// Tries a cached body in the context-reserved program this builder keeps, at the graph
    /// numbers its declarations gave it. The body is decoded, bound and validated by the same
    /// `loadUnitBodyIntoProgram` a hit uses; a refusal is not a hit. The trial leaves no graph
    /// bound in the scratch program. `captures` receives, per body graph in the body's order, the
    /// capture names the loaded graph holds: a hit needs them to restore the captures its callers
    /// pass, and a trial that fails leaves it empty. `types`, when given, resolves the body's
    /// named types: a unit's facts are tried before the unit is declared, against the types the
    /// rows describe; without it the program's units answer.
    bool trialLoadCachedBody(
        const camel::compile::cache::UnitBody &body, camel::runtime::GraphId firstGraphId,
        camel::runtime::GraphId unitRoot, std::vector<std::vector<std::string>> &captures,
        std::string &why, const camel::core::type::StableTypeContext *types = nullptr);
    /// Resolves the named struct and enum declarations a cached body's type table describes
    /// against the modules of this program.
    camel::core::type::StableTypeContext stableTypeContext() const;

    // A top-level declaration of a module that is built when first needed (step two): a value
    // declaration (`let`/`var`, one or several names) or a function.
    enum class BuildState { Declared, Building, Built, Failed };
    struct TopLevelDeclaration {
        GCT::node_ptr_t gct = {};
        ModuleUnit *unit    = nullptr;
        BuildState state    = BuildState::Declared;
        // The names a value declaration binds; the function's name for a function.
        std::vector<std::string> names;
        bool isVar = false;
        // The graph of a function (made when the module was declared).
        compile_graph_ptr_t graph;
        // A function's declared signature, as the declaration writes it, taken before its body is
        // built: the environment table names a function by module, qualified name and this
        // signature, so the name holds whether or not the body has been built (and its signature
        // settled) in this program. Empty for a value.
        std::string declaredSignature;
    };

    /// One top-level function of a unit as the environment table names it: the declaration, the
    /// signature the row reports, the signature the key names, and the ordinal among the module's
    /// functions of the same name and declared signature, in source order. The one walk that
    /// fixes a function row's identity: the unit manifest, the environment tables and the key a
    /// function value is written under all read it, so a key cannot be computed two ways and an
    /// overload's ordinal cannot be counted twice.
    struct FunctionRowIdentity {
        const TopLevelDeclaration *declaration = nullptr;
        std::string qualifiedName;
        /// The signature the build settled on: what the row reports.
        std::string signature;
        /// The signature the declaration writes, before the body settles resources: what the
        /// environment-table key names the function by.
        std::string declaredSignature;
        /// Same-signature overloads told apart only by `when` are "0", "1", ... in source order.
        std::string overload;
    };
    /// The top-level functions of one unit the environment tables name, in source order. A value
    /// declaration and a declaration whose graph has no id are not function rows.
    std::vector<FunctionRowIdentity> functionRowIdentities(const ModuleUnit &unit) const;
    /// The environment-table key of one plain function row: the one place its fields are set from
    /// the row identity and the module identity. The environment rows, the table entries and the
    /// number a by-name function value resolves at all take the key here.
    static camel::runtime::EnvEntryKey
    functionEntryKey(std::string_view moduleKey, const FunctionRowIdentity &row);

    /// The top-level value a cached function's capture name names: a value of the capturing
    /// module when the name has no module part, or a value of the module whose identity is written
    /// before `::` (the identity `declarationIdentityText` writes and `moduleIdentityText` answers;
    /// one lookup among the program's units). False with `detail` when this program has no such
    /// module or it declares no such value; the detail names the module by its name.
    bool cachedCaptureValue(
        const ModuleUnit &capturing, const std::string &name, TopLevelDeclaration *&declaration,
        std::string &detail) const;

  public:
    /// The manifest of one unit in one program: what the build installed for it and the tables its
    /// module keeps. The program's assembly holds it; nothing of it is encoded, and it is not the
    /// module cache's body. A row of a top-level value or a generic instance is a row of the
    /// loaded body too, so the same structure holds both what a source build wrote and what a
    /// body brought back.
    struct UnitManifest {
        struct GraphRow {
            std::uint32_t localId   = 0;
            std::uint32_t programId = 0;
            compile_graph_ptr_t graph;
            std::string name;
            /// `function`, `instance` or `lambda` (a graph a top-level value made by value).
            std::string kind;
            std::string ownerModule;
            std::string declaringModule;
            std::string templateModule;
            std::string signature;
            std::string closedSignature;
            std::vector<std::string> typeArgs;
            std::vector<std::string> constArgs;
            std::uint32_t parentProgramId = 0;
            bool rootSubgraph             = false;
            bool fromCache                = false;
            bool installed                = false;
            bool exported                 = false;
        };
        struct TableRow {
            /// The module identity of the row's table.
            std::string module;
            std::string qualifiedName;
            /// The signature the build settled on: what the row reports (`ManifestFunction`).
            std::string signature;
            /// The signature the declaration writes, before the body settles resources: the
            /// environment table's key names the function by this one, so a name does not move
            /// as bodies are built or left to a cache hit.
            std::string declaredSignature;
            /// The declaration's ordinal among this module's function rows with the same
            /// qualified name and declared signature, in source order; a unique row is `"0"` and
            /// same-signature overloads told apart only by `when` are `"0"`, `"1"`, ...
            std::string overload;
            std::string closedSignature;
            std::uint32_t localId   = 0;
            std::uint32_t programId = 0;
            compile_graph_ptr_t graph;
            bool installed = false;
            bool exported  = false;
        };
        struct InstanceRow {
            /// The table this row belongs to: the template's module identity, the owner of the
            /// environment.
            std::string module;
            /// The environment-table key: the template's module identity, qualified name, overload
            /// signature and template overload ordinal, its type and constant arguments (identity
            /// texts), the expanded argument list of a rest call expansion and the identity fields
            /// of a template written in a body when present, and its kind, length-prefixed.
            std::string key;
            std::string templateModule;
            /// The base name of the template, without its namespace.
            std::string templateName;
            /// The namespace path of the template, from the module outward.
            std::vector<std::string> templateNamespace;
            /// The template's qualified name inside its module (`Tools::choose`).
            std::string templateQualifiedName;
            /// The overload signature the template was declared with, before instantiation.
            std::string templateSignature;
            /// The template's ordinal among the templates of its group with the same name and
            /// declared signature, in declaration order; the identity of a same-signature `when`
            /// overload. It is part of the instance key.
            std::string templateOverload;
            /// The module identity whose unit owns the instance graph (the unit that asked for it).
            std::string ownerModule;
            std::string instanceName;
            std::string qualifiedName;
            std::string signature;
            std::string closedSignature;
            std::vector<std::string> typeArgs;
            std::vector<std::string> constArgs;
            /// The rest/with-rest call's expanded argument type table in the identity form: empty
            /// for every other instance. Part of the key (`encodeInstanceKey`).
            std::vector<std::string> expandedArgs;
            /// The two extra fields of a template written inside a body: the declaration node's
            /// identity and the key of the instance whose body it is written in. Empty for a
            /// module's top-level template.
            std::string declarationIdentity;
            std::string enclosingInstance;
            std::uint32_t localId   = 0;
            std::uint32_t programId = 0;
            compile_graph_ptr_t graph;
            /// The units that asked for the instance, first requester first, by module identity;
            /// one merged row names the one graph however many asked for it.
            std::vector<std::string> requesters;
        };
        struct TopValueRow {
            std::string module;
            std::string name;
            std::string qualifiedName;
            std::string type;
            std::uint32_t topNode  = 0;
            std::uint32_t rootNode = 0;
            node_handle_t node;
            bool exported = false;
        };
        struct CaptureRootRow {
            std::string graphModule;
            std::string graphName;
            std::uint32_t graphId      = 0;
            std::uint32_t graphLocalId = 0;
            compile_graph_ptr_t graph;
            std::uint32_t portLocalId = 0;
            std::uint32_t portId      = 0;
            node_handle_t port;
            std::string bindingModule;
            std::string bindingName;
            std::uint32_t targetRootNode = 0;
            node_handle_t target;
        };
        struct TopSegment {
            bool present                 = false;
            std::uint32_t topGraphId     = 0;
            std::uint32_t topNodes       = 0;
            std::uint32_t copied         = 0;
            std::uint32_t rootNodes      = 0;
            std::uint32_t totalRootNodes = 0;
            /// (top graph node, root node) for each node that is part of the segment.
            std::vector<std::pair<std::uint32_t, std::uint32_t>> nodeMap;
        };
        struct ModuleRef {
            /// The unit whose graph makes the reference, by module identity.
            std::string module;
            /// The module of the graph the reference names: the declaring module of a function,
            /// the template's module of an instance, and the module that actually holds a value
            /// reached through an alias or a re-export, by module identity.
            std::string targetModule;
            /// The module identity of the unit that holds the target; with one unit per module
            /// this follows the target module.
            std::string targetUnitModule;
            /// The referencing graph's program number for a graph reference; zero for a syntax
            /// import.
            std::uint32_t graphId = 0;
            bool syntaxImport     = false;
            /// A capture port binds a top-level value of another module.
            bool graphRef         = false;
            /// A graph names a top-level function or generic instance of another module.
            bool nameRef = false;
        };

        /// The unit's module identity: the load-visible name of where the unit came from, never a
        /// build-host path (`Context::moduleIdentity`).
        std::string moduleKey;
        std::uint32_t declarationOrder = 0;
        bool entry                     = false;
        bool hasSegment                = false;
        bool fromCache                 = false;
        TopSegment topSegment;
        std::vector<GraphRow> graphs;
        std::vector<TableRow> functionRows;
        std::vector<InstanceRow> instanceRows;
        std::vector<TopValueRow> topValues;
        std::vector<CaptureRootRow> captureRoots;
        std::vector<ModuleRef> imports;
    };

    struct ModuleTable {
        std::string module;
        std::vector<UnitManifest::TableRow> functions;
        std::vector<UnitManifest::InstanceRow> instances;
    };

    struct ProgramManifest {
        std::vector<UnitManifest> units;
        /// Each module's table, including the instances of its generic templates that another
        /// unit asked for.
        std::map<std::string, ModuleTable> moduleTables;
        /// The program-wide instance table after merging by key: key -> the first graph and all
        /// the units that asked for it.
        std::map<std::string, UnitManifest::InstanceRow> mergedInstances;
        /// Program-wide module key -> the module key of the unit that declares it.
        std::map<std::string, std::string> moduleUnits;
    };

  private:
    /// A unit top graph is compile-time only: its id is outside the program's graph numbering.
    static constexpr std::uint32_t kUnitTopGraphIdBase = 0x40000000u;
    /// The graph a declaration's default values are read in is compile-time only and emitted
    /// nowhere: it is not a unit top graph and takes no number of the program's own, so the
    /// numbers the program's graphs are named by are the ones they would have without it.
    static constexpr std::uint32_t kDefaultsGraphId = 0x3FFFFFFFu;

    struct ModuleUnit {
        camel::core::module::module_ptr_t module;
        GCT::Tree *tree = nullptr;
        camel::core::error::diagnostics_ptr_t diags;
        node_scope_ptr_t nodeScope;
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        // The types the module declares, for its exports.
        std::unordered_map<Reference, Type *> typeDecls;
        // Whether one of those types is a rule set: the declaration carries the standard
        // `#ruleset` tag, the mark a module writes to say its rules are one rule set rather than
        // values a transform is handed. Set from the construction tree before the body is built
        // (`ruleset_tag.h`, `program.cpp`); the rules registered while the body is built read it
        // from the unit.
        bool declaresRuleSet = false;
        // The rules the module declares with their heads resolved (`resolvedRuleHeads`), computed
        // once when the module is declared: registering its rules, writing a record's rule rows and
        // checking a record's rows against the module all read this one answer.
        mutable std::vector<camel::core::RuleObject> resolvedRules;
        mutable bool resolvedRulesDone = false;
        // The rules of the module that are instantiated (a type parameter, a `with` parameter, or
        // a side that is a template): the rules whose entry the module's declaration registers
        // (`registerDeclaredRules`), and the ones `fileRuleHeads` requires an entry for. A plain
        // rule's entry is registered beside its value (`settleRuleMaker`); a rule with a
        // condition and no template side is an ordinary rule whose value carries its sides, and
        // no table holds it.
        std::set<std::string> declaredRuleEntries;
        // Whether the module is the entry of the program.
        bool entry = false;
        // Its top-level declarations to build, in the order they are written, and the value
        // declaration of each name of its top level.
        std::vector<std::unique_ptr<TopLevelDeclaration>> declarations;
        std::unordered_map<std::string, TopLevelDeclaration *> values;
        // The values it exports (their entities point here); the export list itself is the name
        // table's, read once at the name phase.
        std::vector<std::unique_ptr<ExportedValue>> exportedValues;
        // Whether step two found it in error.
        bool failed = false;
        // Whether step two has settled the unit: its bodies, its top-level values, its declaration
        // checks and its record. A unit builds once, whichever program of the builder asks; a
        // unit with no declarations to show for it is no unit that has built.
        bool built = false;
        // Whether its bodies came from a record or a taken body. Such a unit is built already: its
        // measurements are the record's, so no inference is published or recorded for it.
        bool servedFromCache = false;
        // The body-less declarations of the module (step 1): per name, the
        // operator URI each rule declares and the rule itself. They are exported as one
        // operator group once every declaration of the module has been read.
        struct NativeOperators {
            std::string name;
            // Where the first declaration of the name is written, for a diagnostic about the
            // name itself (a declaration that collides with an entity the C++ module exports).
            camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
            std::vector<std::pair<std::string, camel::core::type::resolver_ptr_t>> rules;
            // Where each rule's declaration is written, in the order of `rules`. A unit's rules
            // are declared facts first and parsed rows later, so the group puts them back in the
            // order of the source they stand for before it is exported (exportNativeOperators).
            std::vector<std::size_t> ruleStarts;
        };
        std::vector<NativeOperators> nativeOperators;
        // The position of each name's group in `nativeOperators`, so a declaration finds the
        // group of its name without reading every group.
        std::unordered_map<std::string, size_t> nativeOperatorIndex;
        // The groups those declarations make, by name: the ones the module exports and the
        // private ones, which only its own bodies call. A module's
        // private operator is not an entity of the module.
        std::unordered_map<std::string, oper_group_ptr_t> nativeOperatorGroups;
        // The signature each body-less declaration was written with, by name. The rules a name
        // carries are cleared once its group is made, and no group is made at all for a name whose
        // operator no loaded module implements; a `#impl` tag compares the kernel's written
        // signature with the tagged function's, and that comparison needs neither.
        std::unordered_map<std::string, FunctionType *> nativeOperatorSignatures;
        // The body-less declaration itself, by name: a build-time evaluation that reads a native
        // function's value (the `range` a `map` walks) needs its declaration and signature, and
        // the graph table has no graph for a declaration with no body.
        std::unordered_map<std::string, GCT::node_ptr_t> nativeOperatorDeclarations;
        // The names of the body-less declarations of the module that declare a pass, not an
        // operator (design principles 10.1): `when is_function::<F>()` is the pass's
        // applicability. The pipeline reads the declaration from the module's `.cml` file and
        // resolves the kernel by module and name; no graph, no operator group and no export is
        // built for it.
        std::set<std::string> passDeclarations;
        // The declaration each of those names was written as: the export list decides whether the
        // name becomes an entity of the module, and a decision about a declaration is read off the
        // declaration (its type, its `when` clause, what it says it touches), not off the module
        // node the export list is walking.
        std::map<std::string, GCT::node_ptr_t> passDeclarationNodes;
        // The pass names whose declaration was read as an operator of the module. The export list
        // is walked twice (declarations, then bodies), and the declaration is read once.
        std::set<std::string> passOperatorDeclarations;
        // The names whose declaration is the built-in operator's own, not the module's entity: the
        // rules of a prelude `from` join the built-in group of the same name, and a rule a loaded
        // module already answers belongs to that module. The module exports no entity of its own
        // under such a name -- unless it also declares the name with a body, since the two
        // declarations of one name are one overload set (design principles 9.4) and the functions
        // of the name are still the module's to export. This is not `passDeclarations`: a name
        // here is not a pass, and a pass is never exported whatever else its name declares.
        std::set<std::string> operatorOnlyNames;
        // What the link step reports per module, collected while its bodies are built.
        std::vector<compile_graph_ptr_t> builtBodies;
        // The names the module's source declares anywhere: a function or a type declared, and the
        // NREF that binds a name in any body (`let`, `var`, a parameter). Read once, on the first
        // name the declaration-site check cannot resolve (resolveGenericTemplateNames); the module
        // is one scope, so a name a later declaration gives is not a misspelling.
        std::unordered_set<std::string> sourceNames;
        bool sourceNamesRead = false;
        // The unit's own top graph, every unit's including the entry's: the outermost graph of the
        // unit's functions and its top-level values, hanging from no program in particular. Each
        // program splices a copy of its nodes into its own root; the copies are the assembly's
        // (`rootTopNodes`, `topNodeRoots`).
        compile_graph_ptr_t topGraph;
        struct TopGraphInfo {
            bool present             = false;
            std::uint32_t topGraphId = 0;
        };
        TopGraphInfo topGraphInfo;
        // The import-graph component this module belongs to: its leader holds the group's one
        // effect analysis, and every member names that leader.
        ModuleUnit *groupLeader = nullptr;
        std::unique_ptr<EffectAnalysis> effects;
        // The capture sites and value sites of the group's members, linked once the group's
        // bodies are built by the group leader.
        std::unique_ptr<GroupCaptures> captures;
    };

  public:
    /// One program's assembly: the state a program's build makes and its encode, manifest,
    /// diagnostics and closure reads. The value is made and filled by the program's build
    /// (`assembleProgram`, `buildUnits`) and is held by whoever owns the program: the entry
    /// program's by the context (handed to it once, `Context::entryProgramAssembly`), a program of
    /// its own by the caller that made it (compileProgram returns it with the root). A reader
    /// takes it as a parameter, so two programs of the same builder (the entry program and a
    /// tool's, a rule instance's) each read their own. The builder holds none.
    struct ProgramAssembly {
        /// The manifest of each unit the program's build or a reader filled: the entry flag, the
        /// cache rows and the graph numbers a manifest states are this program's, so the program
        /// holds them and they end with it; a unit two programs share has one manifest in each.
        /// A unit present holds its final rows, and a reader that finds one absent fills it here.
        /// `mutable` because the readers that name the assembly take it as a constant and still
        /// settle a row the build left for them.
        mutable std::unordered_map<const ModuleUnit *, UnitManifest> manifests;
        /// The unit the program calls its entry (the entry module's unit, or the module whose
        /// function is a library program's entry); null until a program with an entry is assembled.
        ModuleUnit *entryUnit = nullptr;
        /// The root graph: the spliced copies of the units' top-level values and the entry call;
        /// the units' own graphs hang from their own top graphs, never from the root. Null until
        /// the program's declaration made it.
        compile_graph_ptr_t root;
        /// The entry function a library program runs; empty for a program whose entry is `main`.
        /// The encode of a library program of its own attaches the tables of the library's
        /// manifest, and nothing else makes tables for such a program.
        std::string entryFunction;
        /// The units the program holds, in build order (the entry unit's closure and the prelude),
        /// or empty when the builder's declared units stand for them (a build that has not linked a
        /// closure yet).
        std::vector<ModuleUnit *> units;
        /// The same units as a set, for the closure questions asked once per graph.
        std::unordered_set<const ModuleUnit *> unitSet;
        /// The unit whose top level put each node of the root on it, by node id. A node of the root
        /// that no unit owns is the entry call.
        std::vector<const ModuleUnit *> rootNodeOwners;
        /// The copies this program's root made of the units' top-level nodes: `rootTopNodes` maps
        /// each copy the root holds to the unit's own node, and `topNodeRoots` the unit's node to
        /// the copy. The units' graphs and the tables they share name the unit's node; only the
        /// root holds the copy, and a reader of this program that needs the root's node asks here.
        std::unordered_map<node_handle_t, node_handle_t> rootTopNodes;
        std::unordered_map<node_handle_t, node_handle_t> topNodeRoots;
    };

    /// One top-level value a rule declaration's templates read, as the rule value carries it: the
    /// declaration identity (the module it is declared in, the name it is declared with) and the
    /// value's node in the graph that read it.
    struct RuleCaptureRef {
        std::string module;
        std::string name;
        node_handle_t value = nullptr;
    };

    /// The top-level values the templates of one rule declaration read, each once, in the order
    /// they were found: what the templates' bodies read by name, directly and through the functions
    /// and generic functions they name (every overload). The value nodes are the module's own
    /// top-level nodes; the caller passes them to the rule's maker as the rule value's captures.
    std::vector<RuleCaptureRef> ruleCapturesOf(
        const std::vector<generic_template_ptr_t> &templates,
        const std::vector<compile_graph_ptr_t> &graphs);

    /// The declaration identity of each capture of `graph`, in capture order: the pair the rule
    /// value's captures answer with. A capture of a value that is not a module top-level value has
    /// no declaration identity and is left out.
    std::vector<std::pair<std::string, std::string>>
    captureIdentitiesOf(const compile_graph_ptr_t &graph) const;

    /// A program's assembly kept current while the build or the encode of it runs: the deep
    /// graph-building helpers (`ensureRootGraph`, `atTopLevel`, the bodies the encode builds for
    /// named function targets) read the program through `programAssembly()`, and the scope
    /// restores what the builder answered before when it ends. A scope surrounds each declaration,
    /// build, encode and rule instance; no reader outside such a scope reaches a program through
    /// the builder.
    class ProgramAssemblyScope {
      public:
        ProgramAssemblyScope(Builder &builder, ProgramAssembly &assembly);
        ~ProgramAssemblyScope();
        ProgramAssemblyScope(const ProgramAssemblyScope &)            = delete;
        ProgramAssemblyScope &operator=(const ProgramAssemblyScope &) = delete;

      private:
        Builder &builder_;
        ProgramAssembly *assembly_;
        ProgramAssembly *outer_;
    };

  private:
    /// The name of a graph inside its own unit: the unit that built it, and the id it holds there.
    ///
    /// A graph id comes from one counter per context (`context.graphIds()`), so two units' numbers
    /// cannot collide today. A compile per unit gives each unit its own counter (handoff section 6,
    /// step 2), and then the unit has to be part of the name or two units' 13 is one 13. Everything
    /// in one builder that keys on a graph id is keyed this way instead; the id a loaded program
    /// gives the graph is the one its build or its loaded body gave it, never here.
    struct UnitGraphKey {
        const ModuleUnit *unit = nullptr;
        uint32_t local         = 0;
        bool operator==(const UnitGraphKey &other) const {
            return unit == other.unit && local == other.local;
        }
    };
    struct UnitGraphKeyHash {
        std::size_t operator()(const UnitGraphKey &key) const {
            const std::size_t a = std::hash<const void *>{}(key.unit);
            const std::size_t b = std::hash<uint32_t>{}(key.local);
            return a ^ (b + static_cast<std::size_t>(0x9e3779b9U) + (a << 6) + (a >> 2));
        }
    };
    /// What the build of one unit keeps apart from the program: the unit itself, the graphs whose
    /// building was dropped, the graphs whose exit type was inferred and the speculative scope in
    /// force, if any, for the diagnostics of a body. One builder holds one of these per unit and
    /// `unitState_` names the one in force, so a unit's build never lends the state of the unit
    /// that asked for it. The container is the program's (`ProgramState::unitStates_`), one
    /// state per unit, because the unit builders all use the same one.
    struct UnitState {
        ModuleUnit *unit = nullptr;
        std::unordered_set<UnitGraphKey, UnitGraphKeyHash> droppedGraphs;
        std::unordered_set<UnitGraphKey, UnitGraphKeyHash> inferredExitGraphs;
        /// The speculative scope in force, if any: the only thing it changes is what a *body build*
        /// reports (`BodyDiagnostics`) and how a body that does not compile is answered
        /// (`instantiateGeneric` returns nullptr instead of aborting). Every other diagnostic goes
        /// to the module's own sink, scope or no scope.
        SpeculativeInstantiation *speculative = nullptr;
    };
    UnitState *unitState_ = nullptr;
    /// The unit whose state is in force, or null outside a unit's build.
    ModuleUnit *currentUnit() const { return unitState_ != nullptr ? unitState_->unit : nullptr; }
    /// The graphs of the unit in force whose building was dropped.
    std::unordered_set<UnitGraphKey, UnitGraphKeyHash> &droppedGraphs() {
        return unitState_->droppedGraphs;
    }
    const std::unordered_set<UnitGraphKey, UnitGraphKeyHash> &droppedGraphs() const {
        return unitState_->droppedGraphs;
    }
    /// The graphs of the unit in force whose exit type was inferred.
    std::unordered_set<UnitGraphKey, UnitGraphKeyHash> &inferredExitGraphs() {
        return unitState_->inferredExitGraphs;
    }
    const std::unordered_set<UnitGraphKey, UnitGraphKeyHash> &inferredExitGraphs() const {
        return unitState_->inferredExitGraphs;
    }
    /// The speculative scope in force for the unit in force, if any.
    SpeculativeInstantiation *speculative() const {
        return unitState_ != nullptr ? unitState_->speculative : nullptr;
    }
    /// The slot that holds the speculative scope of the unit in force; only a scope opened while
    /// that unit is being built writes it.
    SpeculativeInstantiation *&speculativeSlot();
    /// The state of `unit`, made on first use.
    UnitState &unitStateOf(ModuleUnit &unit);
    /// The unit a graph of this builder belongs to: the unit whose top graph is the outermost
    /// graph around it; the root belongs to the program's entry unit. Null for a graph no unit of
    /// this builder owns (a check graph, a default graph, another program's root).
    const ModuleUnit *ownerUnitOfGraph(const DraftGraphBuilder *graph) const;
    /// The key of a graph: the unit that owns it (`ownerUnitOfGraph`) and the id it was built with.
    UnitGraphKey unitGraphKeyOf(const compile_graph_ptr_t &graph) const;
    /// The units of the program `assembly` names, in the order `buildUnits` walks them: the entry
    /// unit's import closure and the prelude; a build that has not linked a closure yet leaves
    /// `assembly.units` empty and the declared units stand in. This is what "the program's
    /// graphs" reads: a unit declared into the same builder after the program's build is another
    /// program's.
    const std::vector<ModuleUnit *> &programUnits(const ProgramAssembly &assembly) const;
    /// Whether `unit` is one of the units `assembly` holds.
    bool isProgramUnit(const ModuleUnit *unit, const ProgramAssembly &assembly) const;
    /// A graph index no unit has, for a graph the walk did not build under one.
    static constexpr std::uint32_t kNoUnitIndex = 0xFFFFFFFFu;
    /// The index of `unit` in this program's unit order (`unitOrder_`): the name a table that
    /// outlives one unit's build uses (`DebugMap::unitGraphOrigin`), stable within the program and
    /// never written into a unit's output -- a cached unit carries its own ids, not the place it
    /// was loaded at.
    std::uint32_t unitIndexOf(const ModuleUnit *unit) const;
    std::uint32_t unitIndexOf(const DraftGraphBuilder *graph) const;
    std::uint32_t unitIndexOf(const compile_graph_ptr_t &graph) const {
        return unitIndexOf(graph.get());
    }
    /// Where `graph` is written, asked in the compile's own terms: `(unit index, the unit's own
    /// id)`.
    camel::source::origin_id_t graphOriginOf(const DraftGraphBuilder *graph) const;
    camel::source::origin_id_t graphOriginOf(const compile_graph_ptr_t &graph) const {
        return graphOriginOf(graph.get());
    }
    /// Which unit owns each graph the program holds and how many graphs each unit's segment holds:
    /// the claim walk the readings cut on. A graph belongs to the unit whose top graph encloses
    /// it (`ownerUnitOfGraph`); a body's inner function is its body's unit's.
    struct SegmentOutline {
        /// The graphs each unit's segment holds, by unit.
        std::unordered_map<const ModuleUnit *, std::uint32_t> graphs;
        /// The unit that owns the graph with an id, by that id.
        std::unordered_map<std::uint32_t, const ModuleUnit *> ownerOf;
    };
    SegmentOutline segmentOutline() const;

    // The full name of `name` of `unit`: `module::path::name`, without the module for the
    // entry module (design principles 14.2: the module is left out where it is not needed).
    static std::string qualifiedName(const ModuleUnit &unit, const std::string &name);
    // A body-less declaration that runs the semantics of an `#impl` function (design
    // principles 8.8): the operator's URI, and the group a direct call of the function
    // resolves in (one rule, the kernel's).
    struct ImplKernel {
        std::string name;
        std::string uri;
        oper_group_ptr_t group;
        // The type arguments of the instance, when the kernel's variable is stated by them alone
        // (`T[..]` only in the result): a direct call resolves the kernel with them.
        camel::core::type::type_vec_t types;
        // The module that declares the operator this call reaches: it is where `nondeterministic`
        // is written (design principles 8.8, contract 6), so the check reads the answer there
        // rather than carrying a copy of it into every record
        // (`checkNondeterministicImplementation`).
        camel::core::module::module_ptr_t declaringModule;
    };
    // The kernel a generic `#impl` function declares, by its template (rule impl-kernel-site;
    // design principles 8.8, one operator, per-type executors). A generic function's
    // instances have signatures of their own, so which rule of the kernel's declaration is the
    // executor is decided when the instance is built (adoptImplKernel); an instance whose types
    // no rule accepts keeps the body, which is the semantics.
    struct ImplTemplateKernel {
        std::string name;
        std::string uri;
        // The kernel's declaration as a whole: the rules an instance may adopt.
        oper_group_ptr_t group;
        // The module that declares the kernel: its declaration is where `nondeterministic` is
        // written, and every instance that adopts a rule of it asks there
        // (`ImplKernel::declaringModule`; `checkNondeterministicImplementation`).
        camel::core::module::module_ptr_t declaringModule;
    };
    // A non-generic `#impl` function's kernel as its declaration selected it (design principles
    // 8.8): the kernel name the function writes, the URI of the rule of the kernel's declaration
    // its signature selects, that rule's fixed signature (null when the rule is generic), the
    // identity of the module that declares the kernel, and whether that rule is the function's
    // executor -- a rule's condition may narrow it, leaving the function its body. The kernel is
    // an interface fact (units.cn.md 4.1): the row of the function states these, and a reader
    // declares the function's kernel from the row.
    struct ImplKernelDeclaration {
        std::string kernel;
        std::string uri;
        camel::core::type::FunctionType *signature = nullptr;
        std::string declaringModule;
        bool executor = false;
    };
    // The kernel a record states for a non-generic function of a unit declared from its
    // catalogue rows: the function's name and closed signature, and the declaration's kernel
    // facts. The record has no declaration text to write the tag in, so these facts stand for it;
    // `resolveImplDeclarations` registers the kernel with the executor the record states rather
    // than choosing one again.
    struct ImplKernelRecordFact {
        std::string function;
        std::string signature;
        ImplKernelDeclaration kernel;
    };
    // The applicability condition a rule of a body-less declaration was written with (design
    // principles 6.4: `when` says where a rule applies), by the rule's resolver. Its one reader
    // is the `#impl` machinery: for the kernel of an `#impl` function the condition is what says
    // which instances of that function the rule is the executor of, so an instance outside it
    // has no executor and runs the function's body (design principles 8.8). A rule without a
    // condition applies wherever its signature does.
    struct NativeRuleCondition {
        GCT::Tree::WhenClause clause;
        // The module that declares the rule: its condition's predicate is looked up there,
        // wherever the instance that selects the rule is built (evaluateWhenCondition).
        const ModuleUnit *unit = nullptr;
    };

    // Where the name being resolved is written: a diagnostic about what resolving it found
    // (a cycle, a late capture) is reported there.
    camel::source::origin_id_t refOrigin_ = camel::source::kInvalidOriginId;
    // ---- Names (names.cpp; design principles 14.2) ----
    // The namespace path of the top-level declaration being built (`A::B` for `A::B::f`; for
    // a generic instance, its template's): a name written in it is looked up there first.
    std::vector<std::string> namespacePath_;
    // The `using namespace` in force, one frame per block (the module's, the namespace blocks
    // of the declaration, the blocks of the body down to the current one).
    std::vector<const std::vector<Reference> *> usingFrames_;
    // What a name a `using namespace` brings stands for: a name of the module itself, or an
    // entity of an imported module; `shown` is the qualified name for diagnostics.
    struct UsingMatch {
        std::string ownName;
        std::optional<camel::core::module::entity> entity;
        std::string shown;
    };
    static bool isOperatorName(const std::string &name);
    static bool sameParameterTypes(FunctionType *a, FunctionType *b);
    // The unit of the module whose names are being resolved (module_).
    ModuleUnit *currentModuleUnit() const;
    // The name table of the module whose names are being resolved, or null when it has none.
    const camel::compile::name::ModuleNames *currentNames() const;
    // Reads `module`'s construction tree into a name table: the declarations of its top level
    // and the one reading of its export list.
    std::unique_ptr<camel::compile::name::ModuleNames> buildModuleNames(
        const camel::core::module::Module &module, const camel::compile::gct::Tree &tree);
    // Whether a function of `name` is declared at the module's top level (the name table) or in
    // a block below it (the graph scope entries the body holds).
    bool functionNameVisible(const std::string &name) const;
    // The same for a decorated function.
    bool decoratedNameVisible(const std::string &name) const;
    // The generic group of `name` when it is a template of the module's top level (the name
    // table) or of a block below it; the scope holds the templates themselves.
    std::optional<generic_ref_t> genericAt(const std::string &name) const;
    // Whether `name` is declared in a scope below the module's top level (layer 1).
    bool declaredLocally(const std::string &name) const;
    // Whether `name` (with its namespaces) is declared at the top level of `unit`.
    bool declaredAtTopLevel(const ModuleUnit &unit, const std::string &name) const;
    // The name to look up in the scopes for `written` (layers 1 and 2): `written` itself when
    // it is local or not the module's; else the module's name it stands for, from the
    // innermost namespace out, the module's own name stripped from it (N1, N7).
    std::string moduleLevelName(const std::string &written) const;
    // Layer 4: what the `using namespace` in force bring under the name `written`; null when
    // none does. Reports AmbiguousName at `at` when two bring things that cannot be told apart.
    std::optional<UsingMatch> throughUsing(const std::string &written, const GCT::node_ptr_t &at);
    // Enters the frame of `using namespace` of `node` (a block, a top-level declaration) for as
    // long as it lives.
    struct UsingScope {
        Builder &self;
        bool pushed = false;
        UsingScope(Builder &b, const std::vector<Reference> *usings) : self(b) {
            if (usings != nullptr) {
                self.usingFrames_.push_back(usings);
                pushed = true;
            }
        }
        ~UsingScope() {
            if (pushed) {
                self.usingFrames_.pop_back();
            }
        }
        UsingScope(const UsingScope &)            = delete;
        UsingScope &operator=(const UsingScope &) = delete;
    };
    // Switches the builder to the top level of a module for as long as it lives, and back.
    class UnitContext;
    friend class UnitContext;
    // Steps two and three from `entry` (the walk of `buildClosure`): every module it imports,
    // directly or not, then it; the call of the entry function only when `callEntry`. The outer
    // walk: it builds each unit through `buildFrom` (its top-level values into its own top
    // graph) and then assembles the units into the program.
    bool buildUnits(
        ModuleUnit &entry, bool callEntry, ProgramAssembly &assembly,
        const std::string *entryFunction, FunctionType *expected, std::string *problem);
    // The program's top graph assembled from its units: copies each closure unit's top graph into
    // the root in unit order (imports first, the entry last), links the captures the copied nodes
    // need, makes the exit call (`main`, or the library function a program of its own runs) when
    // `callEntry`, and returns the program's assembly. `entryFunction` names that library
    // function; null means the program's own `main`, or with `callEntry` false, a library build
    // that only links. `spliceUnits` is the unit order the splice walks (the closure units and the
    // prelude); `assembly` is filled and returned; `expected` is the type a generic entry function
    // is asked as and `problem` receives why it has no instance.
    ProgramAssembly &assembleProgram(
        ModuleUnit &entryUnit, const std::string *entryFunction, bool callEntry,
        const std::vector<ModuleUnit *> &spliceUnits, ProgramAssembly &assembly,
        FunctionType *expected, std::string *problem);
    // Step two for one module: its top-level declarations in the order they are written, and the
    // rule heads the build left for the index. Only this unit is built, with the unit's own
    // state in force for as long as the build runs.
    bool buildFrom(ModuleUnit &unit);
    // The declarations of one module in the order they are written, without the rule filing.
    void buildModuleBody(ModuleUnit &unit);
    // Builds the top-level value declaration `declaration` unless it is built: in its own
    // module's top level, wherever the builder is. A value already being built depends on
    // itself: ModuleValueCycle.
    void buildTopLevelValue(TopLevelDeclaration &declaration);
    // Reports TopLevelValueHasEffect for the first effect the initializer of a top-level value
    // makes: a module's top level declares values and constants, and a write outside the program
    // written there runs when the module is loaded, before `main` (design principles 14.1). Nodes
    // below `firstNode` belong to declarations built before this one, and a node a declaration
    // built inside this one reported is skipped, so one effect is reported once.
    void reportTopLevelValueEffect(
        const TopLevelDeclaration &declaration, size_t firstNode, const compile_graph_ptr_t &graph);
    // The unit's compile-time top graph: every unit has its own, the entry included, outside the
    // program's numbering. Made when the unit first needs it (a unit whose top level holds no
    // value never gets one); a top-level value's build stands in it.
    compile_graph_ptr_t ensureUnitTopGraph(ModuleUnit &unit);
    // Whether `graph` is a unit's compile-time top graph (the program root counts as one).
    bool isTopLevelGraph(const DraftGraphBuilder *graph) const;
    // Whether the builder stands in a module's top level: the root or a unit's top graph.
    bool atTopLevel() const;
    // Copies each closure unit's top graph into the root in `order` and records, on the assembly,
    // the copy of every unit top node. The units' graphs keep naming their own nodes; the root
    // holds the copies, and the entry call is built from the copies. Called by `assembleProgram`
    // once every unit is built.
    void spliceUnitTopGraphs(const std::vector<ModuleUnit *> &order);
    // The in-memory manifest of one unit in one program, filled once its graphs and the root's top
    // nodes are in their final places and kept on that program's assembly. Loading a cached body
    // changes none of its value fields -- the declared graphs' rows already say they come from the
    // cache and the instance rows name the records the build made -- so the load fills the row
    // again only for an instance it had not built. `assembly` is the program the manifest rows are
    // read for and the one that holds them (its entry and its root).
    void fillUnitManifest(const ModuleUnit &unit, const ProgramAssembly &assembly);
    // Fills the manifest from a module-name-to-identity map that the caller made once with
    // `moduleIdentitiesByName` for the units it fills: each module's identity is asked of its
    // module once per pass, not once per unit. The one-unit overload asks for it for the program.
    void fillUnitManifest(
        const ModuleUnit &unit,
        const std::unordered_map<std::string, std::string> &moduleIdentityByName,
        const ProgramAssembly &assembly);
    // Every module of the program by name, with the identity its module carries. Made for the one
    // fill pass that reads it and dropped with it: the identities themselves live on the modules.
    std::unordered_map<std::string, std::string> moduleIdentitiesByName() const;
    void fillUnitManifests(const std::vector<ModuleUnit *> &order, const ProgramAssembly &assembly);
    // The program-wide manifest reading at the manifest log level: each module table and the
    // merged instance table. Reads the same in-memory rows `programManifest()` returns.
    // `assembly` is the program read; a reader names it.
    void reportProgramManifest(const ProgramAssembly &assembly);
    // Builds the body of the top-level function `graph` unless it is built or being built (a
    // recursive call). An error in it is reported and leaves the caller's build going.
    void ensureFunctionBuilt(const compile_graph_ptr_t &graph);
    // When `name` names a top-level value of the current module not built yet: builds it and
    // returns true (nodeAt then finds it).
    bool buildTopLevelValueNamed(const std::string &name);
    // The node of a value another module exports, built if it is not.
    node_handle_t exportedValueNode(ExportedValue &value);
    // Reports ModuleValueCycle: `declaration` is asked for while it is being built.
    [[noreturn]] void reportValueCycle(const TopLevelDeclaration &declaration);
    // The namespaces a top-level declaration is built in: those of its name, or for an
    // operator overload those of the block it is written in (GCT::Tree::namespaceOf).
    std::vector<std::string> namespacesOf(const TopLevelDeclaration &declaration) const;
    // The name a top-level declaration is shown by in a diagnostic of the current module.
    std::string shownName(const TopLevelDeclaration &declaration) const;
    // Fills the export table of the current module from the entries the name phase read of its
    // export list: at step one everything but the functions with decorators, which exist once
    // their bodies are built (`decorated`). The forms are the name table's; this builds the
    // entities they name and decides nothing about the set again.
    void exportDeclarations(bool decorated);
    // A body-less declaration of the current module (design principles 9.4, step
    // 1): checked against the operator table and the loaded executors, then kept as a rule of
    // the operator group of its name. A body-less declaration with the pass applicability is a pass
    // (`isPassDeclaration`), and an operator as well when the module implements one for it
    // (`declarationHasOperator`).
    void declareNativeOperator(const GCT::node_ptr_t &gct);
    // Gives the rules of a unit's claimed prelude operators the facts the unit's record states
    // for them (the URI, the signature with its resources, the call form): the rows are not
    // declarations, so nothing of the unit's tree carries them. A unit declared from its source
    // has no such rows and this does nothing.
    void declareCatalogueNativeOperators(const ModuleUnit &unit);
    // Refuses the function-parameter uses a resource clause cannot state here: `var` written on
    // a function parameter, or a second function parameter beside the first. A clause naming one
    // function parameter (`uses f`) is kept; the function value's resources are read at the call.
    void checkFunctionParameterUses(const FunctionType *funcType, const GCT::node_ptr_t &gct);
    // Whether a body-less declaration declares a pass (design principles 10.1): its applicability
    // condition is `is_function::<T>()`, the same condition the pipeline reads from the module's
    // `.cml` file. A pass is a function the pipeline applies to the program; nothing of it is
    // compiled or exported as a function.
    bool isPassDeclaration(const GCT::node_ptr_t &gct);
    /// Whether the operator this body-less declaration names is the module's, implemented for it.
    bool declarationHasOperator(const GCT::node_ptr_t &gct);
    // Exports the operator groups of the body-less declarations of the current module, one group
    // per declared name, after its declarations were read. A name the module's export list does
    // not have (the name table's export set) stays private to the module.
    void exportNativeOperators();
    // The entity `ref` names in the module whose code is being built: one of its body-less
    // declarations (exported or private) or a name the C++ module it declares brings, before
    // what an import brings under the same name (design principles 14.1, 14.2).
    std::optional<camel::core::module::entity> ownNativeEntity(const Reference &ref);
    // The operator URI a body-less declaration names, from its `from '...'` clause when it has one.
    std::optional<std::string> nativeOperatorUri(const GCT::node_ptr_t &gct);
    // The signature a rule of a body-less declaration publishes: a native operator's C++ record
    // states the classes and the qualified names of the resources it touches, and the declaration
    // publishes the signature with the record's resources (declareNativeOperator); a pass's
    // signature carries the clause as written. The row states the written signature, which the
    // declaration check and the checker's candidate hold; a rule a reader builds from the row
    // publishes this one, as the source path publishes it. `resources` is the resources the
    // operator's record states, or null when it states none or the declaration is a pass; the
    // caller reads them before the rule's signature can be asked, because the operator table asks
    // it while it checks the rule's resolver and holds its own lock there.
    camel::core::type::FunctionType *publishedNativeSignature(
        camel::core::type::FunctionType *described,
        const camel::core::sem::ResourceSpec *resources);
    // Notes the nodes of the root graph added since `firstNode` as nodes of the module each one is
    // written in, and of the current module when it is written in no module's file (a port, a
    // constant the build made): the build does not make a node of one unit while it is being a
    // piece of another, so tracing the origin is the answer that stays right when the node is made
    // outside any unit's body. Used where the nodes are not made by one unit's build -- linking.
    void claimRootNodesFromSource(size_t firstNode);
    // Reads the two ownership tables against the source each root node and root subgraph came from,
    // and logs the counts. A root node whose owner module is not the module its origin is written
    // in names a piece of one unit that a build of another unit produced; the same for a subgraph.
    // That count is the reading a compile per unit starts from, and it is zero or the split is not
    // sound.
    void reportUnitOwnership() const;
    // Makes the root graph in the program's assembly the first time a module is declared or a
    // build starts. A declaration belongs to the context's entry program's assembly (the one the
    // context holds): a program of its own makes its assembly when it builds, after the modules it
    // names are declared.
    void ensureRootGraph(ProgramAssembly &assembly);
    // The exit of the root graph: the call of the entry function — `main` for a program, the
    // function `*entryFunction` for a library built as a program of its own (EntryModuleMissingMain
    // when a program has none). It takes the parameters that function takes, and the root graph's
    // type is that function's when the build is a library's (`buildClosure` with an entry
    // function), so that the program's root has the signature of its entry. `expected` is the type
    // a generic entry function is asked as, and `problem` receives why it has no instance.
    void
    buildEntryCall(const std::string *entryFunction, FunctionType *expected, std::string *problem);
    // The value of the top level of a module that a node of the root graph is: the module that
    // declares it and its name there (with the namespaces it is declared in). A capture of
    // such a node is a capture of that value; diagnostics name it so.
    struct TopLevelValue {
        const camel::core::module::Module *module = nullptr;
        std::string name;
    };
    // The effect nodes a top-level value's build reported (design principles 14.1). A value whose
    // initializer needs another top-level value builds it inside its own range, and the nested
    // declaration reports its effect: this set is what keeps the outer declaration from reporting
    // the same node a second time, under a name the write is not written under.

    // The tree of the module being built. Nodes the builder writes itself (a compound
    // assignment spelled out, the tag operators of `??`) are made by it.
    GCT::Tree *tree_ = nullptr;
    compile_graph_ptr_t currGraph_;

    node_scope_ptr_t nodeScope_;
    graph_scope_ptr_t graphScope_;
    decorated_scope_ptr_t decoratedScope_;
    /// The graphs `registerOrdinaryFunctionGraphs` made for the declarations of a block, by name
    /// and in the order the block writes them. Such a graph is a *placeholder*: it is made before
    /// the declarations are walked so that a default read at that registration finds the functions
    /// of its block (design principles 6.4), but the declaration itself is what decides which graph
    /// of a name it is, and what its function type is (the resources a body writes are known only
    /// when the body is built). The i-th declaration of a name takes the i-th placeholder of that
    /// name: the declaration keeps that graph when the two computed the same type, and a
    /// placeholder whose type the declaration no longer agrees with is not a graph of that
    /// declaration at all.
    std::unordered_map<std::string, std::vector<compile_graph_ptr_t>> preRegisteredGraphs_;

    camel::core::context::context_ptr_t context_;
    /// The context's draft registry, and the scope that makes it the current one for this
    /// builder's free helpers while the builder is alive. The scope is declared after the pointer
    /// so that it outlives it, and before the program's storage so that it is still current while
    /// the graphs that storage owns are destroyed.
    DraftOwners *draftOwners_ = nullptr;
    DraftOwnersScope draftOwnersScope_;
    /// The context's reserved program this builder tries a cached body in before accepting a hit
    /// (see trialLoadCachedBody); made on first use and kept for the builder's life.
    // program-holder-exempt: kept-by-another-root -- the context reserves it and keeps it for
    // this builder's trials (Context::reserveProgram, trialLoadCachedBody).
    camel::runtime::Program *trialProgram_ = nullptr;
    /// The program-level state this builder reads and writes: the one it made, for a builder of a
    /// program, or the program's, for a builder of one of its units. Its definition is at the end
    /// of this class, where the types it holds (the top-level values, the kernel and rule tables)
    /// are already declared.
    struct ProgramState;
    /// The builder of `unit`: one of its own, made the first time the unit's own work is done on
    /// it. It holds what that unit's build keeps (see ProgramState::unitBuilders_), so that the
    /// unit can be built without the builder of the unit that asked for it lending its state.
    Builder &builderFor(ModuleUnit &unit);
    /// A builder of one unit of `program` (see builderFor): it shares the program's state and its
    /// "where it is" is the unit's top level from the start.
    Builder(
        ProgramState &program, const camel::core::context::context_ptr_t &context,
        ModuleUnit &unit);
    /// Puts this builder at the top level of `unit`: its tree, diagnostics and scopes, the root
    /// graph as the graph being built, nothing of an enclosing construct in force, and the `using
    /// namespace` of the module's top level in force everywhere in it.
    void enterUnitTopLevel(ModuleUnit &unit);
    std::unique_ptr<ProgramState> programStorage_;
    ProgramState *program_ = nullptr;
    /// The assembly the build in progress on this builder works on: set by the scope object of
    /// `buildClosure` when the build starts and restored when it returns (an active reference to
    /// the value the caller holds; no program is swapped into it), so a helper deep in a unit
    /// build reads the assembly of the build that is running. Null outside a build: the builder
    /// holds no program of its own; the entry program's assembly belongs to the context and a
    /// program of its own to the caller that made it.
    ProgramAssembly *assembly_ = nullptr;
    // The module cache's two switches belong to the entry program's build, not to one builder:
    // each unit has a builder of its own and every one of them asks whether the unit may be read
    // from the cache. They live in ProgramState (`cacheReadEnabled_`, `cacheProgram_`) and the
    // aliases at the foot of the class reach them.
    camel::core::module::module_ptr_t module_;
    camel::core::error::diagnostics_ptr_t diags_;
    /// The modules the headed blocks whose bodies are being built read (design 15.1), innermost
    /// last: a name layer of those bodies only, pushed for a body and popped after it, so a name
    /// outside the body is not read from it (see `name_layers.h`, row `BlockHead`).
    std::vector<camel::core::module::module_ptr_t> blockHeadModules_;
    /// The same modules while a body is only being read for names and not built
    /// (`walkStaticBodyNames`): the declaration-site check of a generic template reads a body no
    /// instance has built, and a name of the head's module is in scope there as it is in the body
    /// the build would make, so that check reads the same layer the build does (design 15.1).
    std::vector<camel::core::module::module_ptr_t> staticBodyHeadModules_;
    /// Pushes one such module for the build of a body and pops it however the build ends: a body
    /// that does not compile is answered rather than fatal in a speculative instantiation, and the
    /// layer must not outlive the body either way.
    class BlockHeadModuleScope {
      public:
        BlockHeadModuleScope(
            std::vector<camel::core::module::module_ptr_t> &stack,
            camel::core::module::module_ptr_t module)
            : stack_(stack), pushed_(module != nullptr) {
            if (pushed_) {
                stack_.push_back(std::move(module));
            }
        }
        ~BlockHeadModuleScope() {
            if (pushed_) {
                stack_.pop_back();
            }
        }
        BlockHeadModuleScope(const BlockHeadModuleScope &)            = delete;
        BlockHeadModuleScope &operator=(const BlockHeadModuleScope &) = delete;

      private:
        std::vector<camel::core::module::module_ptr_t> &stack_;
        bool pushed_;
    };

    /// Whether the statement being built is one of a sync chain, and whether it varied (the two
    /// decide how a statement is chained, design principles 7.2). Initialized here and not left to
    /// the first writer: `UnitContext` saves them and its destructor puts them back
    /// (`program.cpp#UnitContext`), and the save is the *first* read of them in a program whose
    /// first context is built before any statement exists. UBSan reports that read as a load of a
    /// value that is not a `bool` (CI's sanitizer leg, the constructor's save of both members), and
    /// a save of garbage hands garbage back when the context ends: on a target whose freed heap is
    /// not zeroed, every later statement then believes it is in a sync chain. A boolean is a
    /// `bool` from its first read, not from its first write.
    bool synced_ = false;
    bool varied_ = false;
    // The numeric permissions in force where the builder is (design principles 8.5): those of
    // the nearest GCT EXEC, which already include every enclosing block and function
    // (GCT::Node::numericPermissions). Every OPER node made while they are in force gets them
    // (stampPermissions); a function's graph starts from those of its own body, whatever was
    // in force where it is built from.
    camel::core::sem::PermissionMask numericPermissions_ = 0;
    void stampPermissions(node_handle_t operNode) const;
    /// Sets numericPermissions_ for a scope and puts the previous value back at its end.
    struct NumericPermissionScope {
        camel::core::sem::PermissionMask &current;
        camel::core::sem::PermissionMask outer;
        NumericPermissionScope(
            camel::core::sem::PermissionMask &c, camel::core::sem::PermissionMask permissions)
            : current(c), outer(c) {
            current = permissions;
        }
        ~NumericPermissionScope() { current = outer; }
    };
    // The node attributes in force where the builder is (camel/core/node_attrs.h): those
    // decorators granted, as the program is built, to the functions
    // and decorated blocks the builder is in, lexically: a function built from elsewhere (a
    // top-level function referred to before its turn, an instance of a generic function)
    // starts from what was in force where it is written. Stamped with the permissions
    // (stampPermissions).
    camel::core::attr::AttrSetId currentAttrs_ = camel::core::attr::kNoAttrs;
    /// The EXEC that is the body of the function being built: its tags are the body region's
    /// (region 0), not a block region of their own.
    const GCT::Node *functionBody_ = nullptr;
    /// The EXEC whose statements are being built: the body itself, or a block written inside it.
    /// A `return` gives the value of the block it is written in (design principles 8.3), and only
    /// the body's own `return` writes the value the function hands on.
    const GCT::Node *currentBlock_ = nullptr;
    /// The functions whose bodies the builder is in, outermost first: a body whose declaration is
    /// written in one of them is written inside that body (`writtenInOpenBody`), the judgment the
    /// type checker makes too.
    std::vector<const GCT::Node *> openFunctions_;
    /// Whether the declaration of `func` is written in one of the bodies being built: the
    /// enclosing function the GCT builder recorded (`GCT::Tree::enclosingFunctionOf`) is one of
    /// the functions the builder is in. The one judgment about the compile-time names a body
    /// reads by where it is written (statements.cn.md:42), shared with the checker; the entry a
    /// body was reached by (a build asked for on demand, an instance, a rest expansion) does not
    /// decide it.
    bool writtenInOpenBody(const GCT::Node *func) const;
    /// Sets currentAttrs_ for a scope and puts the previous value back at its end.
    struct AttrScope {
        camel::core::attr::AttrSetId &current;
        camel::core::attr::AttrSetId outer;
        AttrScope(camel::core::attr::AttrSetId &c, camel::core::attr::AttrSetId attrs)
            : current(c), outer(c) {
            current = attrs;
        }
        ~AttrScope() { current = outer; }
    };
    /// The decorators of `func` that are applied to its function value, outermost first.
    std::vector<GCT::node_ptr_t> appliedDecoratorsOf(const GCT::node_ptr_t &func);
    /// A call of a decorated block (`@d { ... }`: a LINK of a FUNC with decoratedBlock()).
    node_handle_t visitDecoratedBlock(const GCT::node_ptr_t &link, bool unused);
    /// The names of the body around a decorated block that the block writes, in the order they are
    /// first written: the block takes each as a `var` parameter (a function value holds values, so
    /// the write is the block's result, and the call that runs the block rebinds the name).
    std::vector<std::string> outerNamesWrittenIn(const GCT::node_ptr_t &body);
    // The bodies whose value is dropped: a decorated block whose value nothing takes is a
    // function whose value is dropped, as a plain block drops the value of its last statement.
    // The node is a node of the tree being built, read while that tree is still being visited;
    // the set is emptied when a module's body begins, so a node of a finished module cannot be
    // mistaken for one of this module's at the same address.
    std::unordered_set<const GCT::Node *> droppedBodies_;
    // The bodies whose value the position they stand in drops: a function written at a parameter
    // that hands back nothing (`with <f: (item: int) => void>`) ends with a value nothing takes,
    // whether the body is sync or not -- the parameter's type says so, and it is the same rule a
    // body declared `: void` follows (design principles 14.5). The set is emptied when a module's
    // body begins, for the reason `droppedBodies_` is.
    std::unordered_set<const GCT::Node *> droppedByPosition_;
    /// The declaration facts of the named function whose body is being built, or `kNoAttrs`: a
    /// lambda written in the body of a `#macro` function is part of that function and is evaluated
    /// with it (`std::macro`), so it takes the `macro` fact of the declaration it is written in.
    camel::core::attr::AttrSetId enclosingDeclaration_ = camel::core::attr::kNoAttrs;
    // Inside a `var` declaration: the names it binds are variables.
    bool declaresVariable_ = false;

    // ---- Reporting several errors without their consequences ----
    // A statement that fails is skipped and the next one is checked (visitExecNode). What the
    // failed statement would have declared is then missing, and every use of it would be
    // reported as an unresolved reference: one mistake, many errors. So the names a failed
    // declaration would have bound are remembered here, by the scope of the declaration, and
    // a reference to one of them fails without a report of its own: the statement using it
    // is skipped (and what *it* declares is poisoned in turn).
    std::map<node_scope_ptr_t, std::unordered_set<std::string>> poisonedNames_;
    bool isPoisonedName(const std::string &name) const;

    // Names whose stream value carries a terminal the written `T..` type does not: the
    // annotation is a view of the same value, so its node keeps the terminal a later step
    // needs, while a read of the terminal through this name is refused. Kept by the scope that
    // bound the name, since another name of the same node may still hold the narrowed stream.
    std::map<node_scope_ptr_t, std::unordered_set<std::string>> terminalSealedNames_;
    bool isTerminalSealedName(const std::string &name) const;
    // Values a call returned through a declaration that left the stream's terminal out: the call
    // keeps the terminal its callee produced, while the terminal is not readable through the call's
    // result. A name bound to one of these carries the same refusal (terminalSealedNames_).
    std::unordered_set<node_handle_t> terminalSealedValues_;

    // ---- Facts for tools (camel/compile/semantic_recorder.h) ----
    // Null unless the context has a recorder; every report is guarded by it. The origin of
    // the declaration that bound each name, by the scope it was bound in, so that a reference
    // can report which declaration it resolved to. Filled only while recording.
    camel::compile::SemanticRecorder *recorder_ = nullptr;
    std::unordered_map<
        const node_scope_t *, std::unordered_map<std::string, camel::source::origin_id_t>>
        declOrigins_;
    // Reports that `decl` bound `name` (to `node`) in the current scope.
    void
    recordDeclaration(const std::string &name, node_handle_t node, const GCT::node_ptr_t &decl);
    // The declaration a reference to `name` from the current scope resolved to.
    camel::source::origin_id_t declarationOf(const std::string &name) const;
    // Reports the type of the value `res` that visiting `gct` produced.
    void recordResult(const GCT::node_ptr_t &gct, const std::any &res);
    // visit() without the report.
    std::any dispatch(const GCT::node_ptr_t &gct);
    // Functions whose body is in error. One declared without a return type then never gets
    // one, and a call of it would be reported as a call of an incomplete function.

    // An argument of a call: its value node and the expression it was written as. An argument
    // may be written by name (`f(1, by: 2)`, `f<rounds: 8>`, design principles 6.4); the name
    // is resolved against the callee when the call is bound (bindArguments).
    struct Argument {
        node_handle_t node;
        GCT::node_ptr_t expr = nullptr;
        std::optional<std::string> name;
        /// A position a call leaves out between arguments it names (`<out: p, target: 'cpu'>`
        /// with a defaulted parameter between them): it has no node, and the declaration the
        /// call turns out to mean gives it its default (completeWithFor).
        bool left = false;
    };


    // ---- Captures (the graph model, 3.7: a capture port is bound to what it captures) ----
    // A graph (function, lambda, loop part, ...) that uses a value of an enclosing graph
    // holds it in a capture port. The port is bound to the node it stands for, its origin:
    // a node of the enclosing graph the value is computed in, or, for a value of the top
    // level of a module, its node on the root graph. Wherever the graph is called or made a
    // function value, the caller supplies the value of that same origin, as the caller sees
    // it (captureInto): the origin itself when it is in the caller's graph, the caller's own
    // capture port of it otherwise. A name is never looked up again where a function is
    // used: before, `k` was resolved where a function capturing `k` was called, and a local
    // `k` of the caller, or another module's `k`, silently took the place of the right one.
    struct CapturedValue {
        node_handle_t origin;
        node_handle_t port;
        // The name the graph uses it by, for dumps and diagnostics.
        std::string name;
    };
    // The capture ports of each graph, in the order they were made: the order of the closure
    // ports, or, once the graph is called directly, of the with-ports after its declared ones.
    // The origin of each capture port, and the name each origin was first captured by (a
    // variable is named by it in diagnostics).
    // The construction node of each graph (the FUNC node it was written as), so that a capture can
    // ask whether the program wrote that block or the compiler made it for a body of its own.
    // Whether this graph is a block the program decorated rather than a closure it wrote: a
    // decorated block is the block as a function of no parameters, passed to its decorators and
    // called where it is written (docs/reference/tags.cn.md 1), so the write inside it is the
    // block's own write and not a write to a value the closure took. Which of the two a decorator
    // makes it is a question the design does not answer, and this rule does not answer it either:
    // it leaves the shape unreported.
    bool decoratedBlockGraph(const compile_graph_ptr_t &graph) const;
    // The cell of each `var` at the top level of a module, and the resource it is (the module and
    // the name, `counter::cnt`): a body that reads or writes the cell through a capture touches
    // that resource (builder_resources.cpp).
    // The value the port of a machine's region stands for: a round takes the sequence it iterates
    // and the states it starts from out of its ports, so the port is that value inside the round,
    // exactly as a capture port is what it captured (design principles 4.1, rule C1). The machine
    // records it here, where a capture origin is recorded, so one answer says what value a port is.
    //
    // It is a table of its own rather than `captureOriginOf_`, which also says what a WRITE to the
    // port writes (builder_expr.cpp, `recordWrite`): a write to a round's port writes the round's
    // state, not the value the state started from.
    // Graphs whose function value has been made (a DATA node of the function, or a BIND node of it
    // with its captures). A graph that has captures and a value made is called through the value:
    // the value holds the captures the graph had when it was made, and a direct call hands the
    // graph's captures as its trailing context inputs. A graph with no captures yet is still called
    // directly: its value takes the captures it makes later at the link step.
    // A direct call of a graph (a FUNC node): its captures are passed as With inputs after
    // the declared `with` arguments, in the order of the callee's capture ports. Each one is an
    // edge of the call from the moment it is made (`addCaptureSite`): the value a call is handed
    // is the call's `with` input, and not a node a table remembers, so the fold and the erasure
    // rewrite it like any other edge and nothing here has to keep a node alive.
    //
    // What the table still says is a question about the call, not about a value: which call is
    // still owed captures, and how many of its `with` inputs are captures. The captures a callee
    // makes after the call was built -- a recursive function that calls itself before it uses a
    // value -- are linked by the link step (`linkCaptureSites`) once the module is built, and the
    // captures made while the call was built are moved behind the call's declared `with` arguments
    // there, which its own arguments write after the callee is visited.
    struct CaptureSite {
        compile_graph_ptr_t caller;
        node_handle_t call;
        compile_graph_ptr_t callee = {};
        // How many of the call's `with` inputs are its captures: the last that many, once the
        // link step has placed them (`placed`).
        size_t linked = 0;
        // How many `with` inputs the call had when the captures were appended, so the link step
        // knows which ones to move behind the declared `with` arguments.
        size_t firstCapture = 0;
        // Whether the link step has placed those captures already.
        bool placed = false;
    };
    // A function value made of `target` in `owner`: a static function constant (a DATA node, when
    // the target has no captures) or a BIND node closed over them. Its inputs are the target's
    // capture ports in order: the captures the target had when the value was made, and the ones it
    // takes later. `linkCaptureSites` appends the later ones to the value's inputs, in the same
    // least fixpoint that passes a call its callee's later captures. A value made while its graph's
    // body is still being built is a BIND node from the start, since the captures may still grow;
    // a BIND node with none left at the end is the static function constant it would have been.
    struct ValueSite {
        compile_graph_ptr_t owner;
        node_handle_t node;
        compile_graph_ptr_t target = {};
        // How many of the target's captures are the node's inputs already.
        size_t linked = 0;
        // Whether the node is a static function constant: the first capture that arrives after it
        // was made turns it into a BIND node closed over the target's captures.
        bool constant = false;
    };
    // The capture sites of one import-graph component: the calls and function values its
    // members made while their bodies were being built, linked together once the component is
    // built. A component's leader owns the state; a builder outside every component keeps its own.
    struct GroupCaptures {
        std::vector<CaptureSite> sites;
        std::vector<ValueSite> values;
    };
    /// The value of `origin` as `graph` sees it: `origin` when it is a node of `graph`;
    /// otherwise the capture port of `graph` bound to it, made (with the ports of the graphs
    /// between `graph` and the origin's graph) when there is none yet. `name` is the name
    /// the new ports are shown with.
    ///
    /// `capturing` is the graph the capture is made *for*, carried through the walk up so that
    /// the report can name it: the outermost `graph` of this call, which is not `currGraph_`
    /// when the caller captures on a callee's behalf (`linkCaptureSites`), and it is the pair
    /// (capturing, origin's graph) that says which record was made of a value that graph cannot
    /// reach. The walk itself reads only `graph`.
    node_handle_t captureInto(
        const compile_graph_ptr_t &graph, node_handle_t origin, const std::string &name,
        DraftGraphBuilder *capturing = nullptr);
    /// Whether `id` is one of `graph`'s capture ports: a node the graph names on its own -- a
    /// closure or `with` port, named by `captureNames` and held in `capturedValues_` -- and not a
    /// node of a region. A round built twice (`buildCollectedLoop`) keeps these standing: the graph
    /// holds them outside the round, and the cache hands the same port to both builds.
    bool isCapturePortOf(DraftGraphBuilder *graph, draft_node_ref_t id) const;
    /// The name a capture of `origin` is shown with: the qualified name of a top-level value
    /// (with its module when it is not the current module's), `fallback` otherwise. A cache body
    /// writes the value's declaration identity (`declarationIdentityText`) instead of this shown
    /// name, so two modules of one name stay two values in it.
    std::string captureNameOf(node_handle_t origin, const std::string &fallback) const;
    /// Maps the nodes that stand for parameters to the origin of the parameter declaration, so
    /// a capture of a parameter can name the place the checker reports it at. A parameter port
    /// carries the origin of the value it receives, which is the caller's place; the checker
    /// reports the declaration. Scopes are pushed by the function body and rest expansion;
    /// capture ports keep their declaration origin after the scope ends.
    void pushCaptureCheckerOrigins(
        std::unordered_map<node_handle_t, camel::source::origin_id_t> origins);
    void popCaptureCheckerOrigins();
    std::vector<camel::source::origin_id_t>
    parameterCheckerOrigins(const GCT::node_ptr_t &gct) const;
    camel::source::origin_id_t captureCheckerOriginOf(node_handle_t origin) const;
    /// Design principles 3.5, "闭包不能给外面的名字赋值": a closure holds the VALUE a name had when
    /// it was made, not a place, so nothing inside the closure writes a name it captured from the
    /// body around it. The one write this refuses: the closure's own body writing the name (the
    /// cell is one of the graph's capture ports). A name of the top level of a module is left
    /// alone: its rule is the module `var`'s, not this one. The checker reports the refusal; the
    /// builder only refuses to build the write.
    void requireCapturedNameWritable(node_handle_t cell);
    /// Whether `node` is a name the closure being built captured from a body around it (design
    /// principles 3.5): the closure holds the value the name had when it was made, so nothing is
    /// written through it -- neither the name itself nor a path that starts at it. The closures the
    /// compiler makes for itself, a decorated block and a name of a module's top level are not
    /// asked about (`requireCapturedNameWritable` says why). The one answer both the capture rule's
    /// report and `isWritableNameRoot` read.
    bool closureCapturedName(node_handle_t node) const;
    /// Records that the port `port`, made by a machine for a region of a loop, stands for the
    /// value `origin` the machine was handed (the sequence it iterates, the state it starts
    /// from). Written where a capture origin is written, so one table says what value a port is
    /// (`machinePortOrigin_`).
    void noteMachinePortOrigin(node_handle_t port, node_handle_t origin);
    /// Registers the direct call `call` of `callee` in the current graph: each capture the callee
    /// has now is linked as one of the call's `with` inputs straight away (`captureValueOf`), so
    /// the value a call is handed is an edge of the graph from the start. The site that is kept is
    /// a question about the call -- which capture still has to be linked -- and names no value.
    void addCaptureSite(node_handle_t call, const compile_graph_ptr_t &callee);
    /// The value the call is handed for one capture of the callee, as the current graph sees it: a
    /// capture of a cell is that cell's nearest write (`valueVersionOf`), and a capture of a value
    /// is a read of the variable where the call stands, never the cell (design principles 3.5).
    node_handle_t captureValueOf(const CapturedValue &captured);
    /// The link step for captures: puts the captures a call was given while it was built behind its
    /// declared `with` arguments (the callee's with-ports in order), then passes every direct call
    /// the captures its callee made after the call was built, until nothing changes.
    void linkCaptureSites();
    /// Drops the captures of `graph` that no live node reads: a closure carries the names its body
    /// uses and no others (design principles 3.5; reference expressions, "a closure captures only
    /// the names its body uses"). `liveNodesOf` roots every capture port, so it cannot say whether
    /// a name is used; its readers do. Called once the body is built, while the graph's captures
    /// are the ones its body made; the calls and values the body made of itself (`CaptureSite`,
    /// `ValueSite`) lose the captures they were handed too.
    void pruneUnusedCaptures(const compile_graph_ptr_t &graph);
    // The decorated form of each function declared with decorators, by its own graph.
    // The functions that stand for library operators named as values (operatorValueGraphOf),
    // by operator URI and signature.
    // With-arguments bound to a callee by `f<a, b>`, consumed when the callee is invoked. Kept
    // beside the graph rather than as edges: the callee node is a value (a function literal, a
    // closure FILL whose with-inputs are its captures) that the binding must not alter.
    // The callee expression of such a binding, for the binding used as a value
    // (partialApplicationOf builds the call from it).
    // The `f<w>` expression that made the binding. Everything the partial application makes is
    // located there: the expression itself, not the statement it is written in (1.6).
    // The default of a parameter (design principles 6.4): the constant a call
    // fills in when it leaves the parameter out, and the expression it was written as (where a
    // diagnostic about it points). Evaluated once, where the declaration is, and the same value
    // goes into every call: a default is never evaluated at a call site, and it is not part of
    // the function's type, so a function value made from the declaration does not carry it.
    // Ordinary parameters and `with` parameters follow the same rule, each aligned with its own
    // parameter list.
    struct ParameterDefaultValue {
        data_ptr_t data;
        GCT::node_ptr_t expr;
    };
    struct DeclarationDefaults {
        std::vector<std::optional<ParameterDefaultValue>> with;
        std::vector<std::optional<ParameterDefaultValue>> norm;
    };
    // Keyed by the declaration's graph (an instance for a generic declaration) or by the
    // template of a generic declaration.
    /// A native operator's declaration has no graph of its own: a call reaches it through the
    /// operator group, whose rules name the declaration by its signature. The defaults of such a
    /// declaration (`from` with `with <p: int = 8>`) are kept under the published declaration's
    /// signature and, as the same value, under the closed copy its rule resolver hands out
    /// (`builder_modules.cpp`), so a rule finds its declaration's defaults by the signature it
    /// names and never by a URI or a name.
    /// A function value made by explicit type arguments (`f::<int>`) is instantiated where it is
    /// written, so the call cannot reach the declaration's graph: the defaults are kept under
    /// the value here. A value that is then bound to a name carries no defaults, as any function
    /// value does (design principles 6.4).
    /// The static node that carries a declaration's default into a graph, so that every call in
    /// that graph which leaves the parameter out reads the one node: the value is computed once,
    /// at the declaration, not once per call. Keyed by the graph, then by the default's
    /// expression (one per parameter of a declaration).
    /// What a `Scratch` trial arm records that would otherwise outlive it. A trial arm builds
    /// through the real draft -- the receiver it has to try is a node of that draft -- so the arm's
    /// nodes are deleted with the arm (`visitPipeLink`), and **a record that outlives the arm names
    /// a node the arm deletes**: the next build to ask for that record would read the type of a
    /// node its graph no longer holds. A record made while a trial is open goes into the trial's
    /// own layer, and the layer is dropped whole with the arm -- not entry by entry, because the
    /// arm's records are exactly the layer. Scanning the tables by node id afterwards cannot stand
    /// in for this: a handle a frame holds by reference (`pipe_->receiver`, the `Argument` vector
    /// being filled) is in no table at all, so the record layer is the side this has to be fixed
    /// on.
    struct ScratchLayer {
        /// The default's expression, within the graph the layer belongs to, to the static node that
        /// carries it. The graph is not part of the key: one trial is open on one graph.
        std::unordered_map<const void *, node_handle_t> defaultNodes;
    };
    std::vector<ScratchLayer> scratchLayers_;
    /// The static node that carries the default `expr` into this graph: the trial's record while a
    /// trial is open, the graph's own record otherwise. Null when neither has one.
    node_handle_t recordedDefaultNode(const GCT::node_ptr_t &expr) const;
    /// Records `node` as this graph's carrier of the default `expr`, in the trial's layer while a
    /// trial is open and in the graph's table otherwise.
    void recordDefaultNode(const GCT::node_ptr_t &expr, node_handle_t node);
    /// Evaluates the defaults `decl` writes and keeps them under `owner` (a graph or a generic
    /// template). `parametersInScope` is false when the declaration's own parameters are not
    /// names of the scope (a declaration at a module's top level): a default that reads one is
    /// then reported as not constant, not as an unknown name.
    void evaluateDefaults(
        const GCT::node_ptr_t &decl, FunctionType *funcType, const void *owner,
        bool parametersInScope);
    /// The defaults of a callee, when the callee is one declaration: its graph, or the template
    /// of a generic declaration. Null for a function value, an operator, or an overload set.
    const std::vector<std::optional<ParameterDefaultValue>> *
    defaultsOfCallee(node_handle_t callee, bool isWith) const;
    /// The static node one declaration default is carried by (shared by every call in the graph).
    node_handle_t defaultArgumentNode(const ParameterDefaultValue &value);
    /// Append the declaration's ordinary (norm) defaults to a call that leaves them out. A
    /// heterogeneous operator group has no single declaration for `defaultsOfCallee` to read;
    /// once the rule is known (a selected record or the fallback's own choice) its declaration
    /// signature is the one key its defaults are under. Types and (empty) static slots are
    /// appended; the caller appends the argument nodes once the chosen rule is known.
    bool completeNormDefaultsFor(
        FunctionType *declaration, camel::core::type::type_vec_t &normTypes,
        std::vector<camel::core::type::StaticArg> &statics) const;
    /// One declaration a name stands for: the names of its parameters -- `with` ones first, then
    /// the ordinary ones -- and the owner its parameter defaults are kept under (a graph, a
    /// generic template, or a native declaration's signature).
    struct CalleeDeclaration {
        const void *owner = nullptr;
        /// A native rule's URI, for a report that names its rule.
        std::string uri;
        std::vector<std::string> withNames;
        std::vector<std::string> normNames;
        /// Whether the declaration gives every parameter a name: one that does not is one a named
        /// argument cannot reach, and the call is refused rather than bound to a guess.
        bool readable = false;
    };
    /// The declarations a callee stands for and the name they are written under: a generic
    /// function's templates, the graphs of a name with several functions, or the rules of an
    /// operator group. Null for a value and for a name with one Camel declaration (whose call
    /// reads its signature).
    struct CalleeSet {
        std::string label;
        std::vector<CalleeDeclaration> declarations;
    };
    std::optional<CalleeSet> declarationsOfCallee(node_handle_t callee) const;
    /// Whether one of the declarations gives the parameter at `position` of `isWith`'s list a
    /// default. A call whose callee is several declarations fills no default (one declaration
    /// writes it), so it reports the parameter instead.
    bool anyDeclarationDefaults(const CalleeSet &set, size_t position, bool isWith) const;
    /// Binds the arguments written at a call to the callee's parameters: a name to the parameter
    /// it names, an omitted parameter to its default (design principles 6.4). Reports an unknown
    /// name, a parameter given twice, and a parameter left without a value. `isWith` selects the
    /// `with` parameters or the ordinary ones; the rule is one rule.
    ///
    /// The list comes back in the declaration's order and as long as the declaration's parameter
    /// list, which is the one order the call reads by index: `parameterOf(i)` in the deferred
    /// typing, the edges, and the types the call builds from them. `signature` is the callee's
    /// signature where the call knows it (the same one the caller computed): the names are
    /// resolved against it, and its absence is the unknown-callee report. The types are not
    /// filled here: they follow the nodes, in that same order, where the call builds them once
    /// the deferred arguments have their nodes.
    void bindArguments(
        std::vector<Argument> &inputs, node_handle_t callee, const GCT::node_ptr_t &call,
        FunctionType *signature, bool isWith);
    /// The `with` arguments of a call completed for one declaration of a set of overloads: the
    /// ones written, and the default the declaration registers for every parameter the call left
    /// out, at the end or between named ones. False when the declaration takes fewer parameters
    /// than the call writes, or has no default for a position the call leaves out: the declaration
    /// is then not one the call can mean (design principles 6.4: a parameter with a default may be
    /// left out). `types` is rebuilt from the completed arguments. `owner` is the declaration's
    /// graph, template, or signature (a native declaration's rule is keyed by its signature).
    bool completeWithFor(
        const void *owner, FunctionType *signature, std::vector<Argument> &inputs,
        camel::core::type::type_vec_t &types);
    /// `funcType` with the dependent types a call's compile-time `with` values decide
    /// (`Match<rules>`) resolved to their concrete record or enum. A value the program computes
    /// rather than writes as a rule set leaves its type as written; the call is refused at the use
    /// that needs the record. When `valueBindings` is given, it receives one binding per resolved
    /// value parameter: `$value:<name>` for the concrete type, and `$valuekey:<name>` for the
    /// canonical rule-set key, so two instances of a generic declaration that differ only in their
    /// rule set are two instances.
    FunctionType *resolveDependentSignature(
        FunctionType *funcType, const std::vector<Argument> &writtenWith,
        camel::core::type::type_bindings_t *valueBindings = nullptr);
    /// The signature a call is held to once its compile-time `with` values have instantiated the
    /// dependent types, shared by a generic function and a native operator's declaration: a
    /// `Match<rules>` position whose rule set this call leaves as a runtime value can hold only
    /// null, so a non-null metric there is refused by name (`MetricRuleSetNotKnown`) before the
    /// parameter is matched. A literal rule set the call writes resolves its record here, as in
    /// `resolveDependentSignature`; an omitted or null metric is legal.
    FunctionType *resolveDependentCallSignature(
        FunctionType *funcType, const std::vector<Argument> &writtenWith,
        const camel::core::type::type_vec_t &withTypes, const std::string &callee,
        const GCT::node_ptr_t &origin, camel::core::type::type_bindings_t *valueBindings = nullptr);
    /// The argument a declaration's default gives a call that leaves the parameter at `index`
    /// out: one static node holding the constant the declaration evaluated, shared by the calls
    /// of a graph that leave the same parameter out (design principles 6.4). False when the
    /// declaration writes no default there.
    bool defaultArgumentAt(
        const std::vector<std::optional<ParameterDefaultValue>> *defaults, size_t index,
        Argument &out);
    /// The arguments of a call completed up to the first ordinary parameter the call did not
    /// write, for a `constas` parameter whose declaration writes a default: a compile-time value
    /// is read from the argument at its position, and a call may leave a defaulted parameter out
    /// (design principles 6.4, 7.4). The read of the values by name then sees one on every
    /// declared `constas` parameter. A runtime parameter's default is completed where the call's
    /// arguments are bound (`bindArguments`), so only a `constas` one is filled here.
    void completeConstasDefaults(
        FunctionType *signature, const std::vector<std::optional<ParameterDefaultValue>> *defaults,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t *normTypes);
    /// Binds the named arguments of a call whose callee is several declarations, where no single
    /// signature answers for which parameter a name is (design principles 6.4). The parameter at a
    /// position carries the same name in every declaration of the set, so a name the call writes
    /// means one position there and the argument is placed at it; a name no declaration has, a
    /// name different declarations give to different positions, and a name at a position a
    /// declaration names differently are refused, as is a call that leaves a parameter of the set
    /// without a value (a default is written by one declaration, and the call does not say which
    /// one it means).
    void bindNamedArgumentsToDeclarations(
        std::vector<Argument> &inputs, const CalleeSet &set, const GCT::node_ptr_t &call,
        bool isWith);

    /// A `var` whose declaration is built as a value and not as a cell:
    /// the name is
    /// bound to the value in `nodeScope_`, an assignment rebinds the declaration
    /// (`ssaAssignmentOf`), and no cell is made, so nothing reads or writes one. The environment is
    /// one table -- a declaration is the unit, a region holds its declarations, and the
    /// value each stands for now is that declaration's (`ssa_env.h`); a write, a branch's JOIN and
    /// a loop head's phi all go through it, and no other table of SSA values exists.
    SsaEnv ssa_;
    /// Set while the link a compound assignment rebuilds (`a = a op b`) is being written, so that
    /// the write it performs is not reported as a value nobody reads.
    bool inCompoundAssignment_ = false;
    /// The write whose compound operator is being rebuilt (`a op= b` as `a = a op b`): the checker
    /// wrote the plain operator's resolution on that assignment node, so the rebuilt call reads it
    /// from here (`recordedCompoundOperator`).
    GCT::node_ptr_t compoundAssignmentSource_;
    /// What the value a callee name denotes is, as far as this layer can say before the call is
    /// built: a function of the program, whose signature the declaration carries; an operator
    /// group, whose type the arguments choose; or nothing this scan can name.
    ///
    /// A `var` position is a property of a function type, so the answer to "does this call write
    /// this argument back" is read off the value the name stands for -- its signature when it is a
    /// function, its kind when it is a set of overloads -- never off the spelling of the name. The
    /// spelling only says *which* value is meant (`calleeValueOf`), through the same layers
    /// `visitDRefNode` resolves them in.
    enum class CalleeValueKind : uint8_t { Unknown, Operator, Function };
    struct CalleeValue {
        CalleeValueKind kind = CalleeValueKind::Unknown;
        std::vector<const FunctionType *> signatures;
    };
    /// The value the callee node names: this module's own functions, then what its imports bring
    /// (design principles 14.2, layers 2 to 5), and the groups the compiler made for operators it
    /// knows by id. Answered `Unknown` for a name whose value this layer cannot see -- a generic, a
    /// decorated function, an exported value, or a name nothing declares.
    CalleeValue calleeValueOf(const GCT::Node *callee);
    /// Whether an argument at `index` of `call` stands at a `var` parameter, which writes the
    /// argument back: the callee's function type says, and a callee this scan cannot name is
    /// answered as one that may write (a write-back lost to a value is a wrong program, a cell
    /// costs one unit).
    bool argumentMayWriteBack(
        const GCT::Node *call, size_t index,
        const std::vector<std::unordered_map<std::string, const GCT::Node *>> &scopes);
    /// Whether `name` stands for a value built as SSA: such a name is not a constant the compiler
    /// knows, the same way the cell it stands for was not (what it holds may be another value by
    /// the time an unrolled loop or a static key runs).
    bool nameIsSsa(const std::string &name) const;
    /// `x = e` where `x` is SSA (NodeKind::ASSIGN, form Plain or Rebuilt): the write is the new
    /// value, and nothing is stored. Null when the node is not such a write.
    node_handle_t ssaAssignmentOf(const GCT::node_ptr_t &gct);

    /// Binds `name` to `node` in the innermost scope that has the name (a write rebinds it).
    void rebindNode(const std::string &name, node_handle_t node);
    /// The round's next value of each `var` a loop head carries, by the port it is carried in: the
    /// value the body's last write of the name gave.
    /// The `var`s the loop being built carries are the SSA environment's: the body's region binds
    /// the name to a port and `SsaEnv::Entry::port` holds it, so a write of the name there is the
    /// round's next state and nothing about the head is written on the side. The head's phi is that
    /// port: its two sources are the value the name had where the loop is written and the value the
    /// body's last round wrote. A write of such a name is a rebinding (`ssaAssignmentOf`) that is
    /// also the round's next value (`loopStateWrites_`), and after the loop the name is rebound to
    /// what the head hands out (`visitLoopNode`).
    /// A write of `name`, where a loop head of this build carries it: the round's next value is
    /// `value`. Does nothing when no loop head carries the name. Called from every place that
    /// rebinds the name, so that a write inside an arm of the body (a join) or inside a loop body
    /// of the body (its own head) reaches the head too.
    void noteLoopStateWrite(const std::string &name, node_handle_t value);
    /// A `var` a loop's body writes: the state the loop carries for it (design principles 3.5).
    struct LoopCarriedState {
        /// The value the loop starts from: the `var` as it stands where the loop is written.
        node_handle_t start = nullptr;
        std::string name;
        /// The body's port for the state, once the body's region declares it.
        node_handle_t port = nullptr;
    };
    /// The table a loop keeps for the `var`s its body writes, saved when the loop starts and put
    /// back when it is built: a loop written in a body of its own has its own. A record this loop
    /// wrote on an enclosing head's port is that head's next value, not this loop's -- the port
    /// outlives this loop -- so it goes back with the value the body wrote.
    class LoopStateTables {
      public:
        explicit LoopStateTables(Builder &self) : self_(self), outerWrites_(self.loopStateWrites_) {
            for (const node_handle_t port : self.ssa_.portsInScope(self.nodeScope_)) {
                enclosing_.insert(port);
            }
        }
        ~LoopStateTables() {
            for (const auto &entry : self_.loopStateWrites_) {
                if (!enclosing_.contains(entry.first)) {
                    continue;
                }
                outerWrites_[entry.first] = entry.second;
            }
            self_.loopStateWrites_ = std::move(outerWrites_);
        }
        LoopStateTables(const LoopStateTables &)            = delete;
        LoopStateTables &operator=(const LoopStateTables &) = delete;

      private:
        Builder &self_;
        std::unordered_map<node_handle_t, node_handle_t> outerWrites_;
        std::unordered_set<node_handle_t> enclosing_;
    };
    /// The access node of each part of a call's value made so far (callValuePartOf): a call of a
    /// function with `var` parameters hands on a tuple, its result first.
    /// The place each value handed back for a `var` argument stands for: the node the call received
    /// for that argument. A `var` parameter is a value handed in and handed back (design principles
    /// 3.5), so the part a call hands back is the caller's own place and not a value the callee
    /// made; a use through it is a use of the argument (placeOfHandedBack, builder_resources.cpp).
    // What the compiler knows about a node's value beyond static data, for operators whose
    // result type follows constant arguments (StaticArg). `typeFoldedValues_`: the value of an
    // operator result that its argument types fix (its type folder), e.g. the shape
    // of a tensor whose type carries it. `arrayElementStatics_`: for an array written in place
    // with some elements computed (`[n, 3]`), the elements that are constants. The graph is not
    // changed by either: the operator and the FILL stay, std::opt folds them later.
    camel::core::type::StaticArg staticArgOf(node_handle_t node) const;
    // The source text of the expression `expr` when it is short and on one line; empty
    // otherwise. For diagnostics that suggest source text.
    std::string sourceTextOf(const GCT::node_ptr_t &expr) const;
    // `type` as a diagnostic should name it: an application's values are the instance's, written
    // the way the source writes them (`Out2<int, const true>`), and a `typeof` placeholder the type
    // layer knows as the type variable `typeof#<n>` -- an internal number, which says nothing to
    // whoever wrote the program and, followed by the brackets of an enclosing array, reads as an
    // array of nothing -- is printed as `typeof(<the expression written there>)`. `written` is the
    // tree the type was written in; where the tree or the expression cannot be reached the number
    // stays, as `typeof(#<n>)`, and the brackets that remain are an enclosing array's own.
    // `bindingNote`, when given, receives the names whose value the instance settled and the values
    // themselves (`k = true`), or stays empty when the type holds nothing an instance answered:
    // reading `Out2<int, const true>` and `Out2<T, k>` in one report, a reader has to be told which
    // of the two is what.
    std::string describeTypeForReport(
        const Type *type, const GCT::Tree *written,
        const std::map<std::string, camel::core::type::TypeValue> &values,
        std::string *bindingNote = nullptr) const;
    // The position of the whole expression `expr`: its own span and those of everything below
    // it. A folded expression's own origin covers only its last operand, so a value it computes
    // to that does not fit its type is reported at the whole expression (design principles
    // 7.1). `expr->origin()` when no span can be made.
    camel::source::origin_id_t expressionPositionOf(const GCT::node_ptr_t &expr) const;
    // Reports SemanticDiag::LiteralNotRepresentable at `expr` for a literal (or a folded
    // expression of literals) whose value `type` cannot hold, and aborts: the literal as it is
    // written, the exact value when it was folded, the type, and why.
    [[noreturn]] void rejectLiteralValue(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &expr);
    // The same, for a literal whose value is the data `data` (a written literal the GCT
    // converted or kept): reported at `where` and aborted. `written` is the expression the
    // literal was written as, when it is at hand (its source text is quoted); `writtenAt` is
    // the element's own position, for an element of a composite literal whose GCT entry kept
    // it (the text quoted is then the element as written).
    [[noreturn]] void rejectLiteralData(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        camel::source::origin_id_t where, const GCT::node_ptr_t &written = nullptr,
        camel::source::origin_id_t writtenAt = camel::source::kInvalidOriginId,
        const std::string &reason            = {});

    // ---- The value of a body (design principles 7.1: a return position) ----
    // The last statement of a body is the value the body hands on, so it is a position with an
    // expected type: the body's declared type when it has one (`func f(): void! { if … }`), else
    // the type the place the body stands at asks for (a branch arm's `if`). A `return` written
    // in an arm of that statement takes the type from there, not from the function's declared
    // return type.
    Type *ownDeclaredExitType() const;
    Type *tailPositionType() const;
    // See the definition: the hint for a call that put with-arguments in the parentheses.
    std::string withArgumentsHint(
        const std::string &name, const std::vector<Argument> &arguments, size_t normCount) const;

    /// A branch arm: a region of the graph that has the branch (docs/design/graph-model/model.cn.md
    /// 6), built where it is written.
    struct ArmBuild {
        DraftGraphBuilder *graph = nullptr;
        uint32_t region          = 0;
        /// The arm's own name, given when it begins and never reused: what a map that outlives the
        /// arm keys it by (see BodyKey).
        std::size_t bodyId = 0;
        /// What the region is: a branch's arm, or the condition or the body of a loop. A loop's
        /// round regions are the ones that run again on every round, which is what a stream
        /// written outside the loop is consumed by.
        runtime::GCRegionKind kind = runtime::GCRegionKind::Arm;
        /// Where the region's own construct is written (the `if`, the loop).
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        /// The first node the draft had room for when the arm began.
        draft_node_ref_t firstNode = 0;
        /// The block whose `visitBodyNode` call builds this arm's body.
        const GCT::Node *bodyNode = nullptr;
        /// The checked type of that block, when the checking stage recorded one: the arm's value is
        /// the block's value, so `void` there wins over the type of the node the last statement
        /// built.
        camel::core::type::Type *recordedBlockType = nullptr;
        /// What the JOIN takes from the arm: its value, behind a GATE that waits for the
        /// arm's statements when it has any.
        node_handle_t output{};
        /// The value of the arm without that GATE.
        node_handle_t value{};
        /// The type of the value; void for an arm without one.
        camel::core::type::Type *type = nullptr;
        /// A `return` in the arm has given the value.
        bool returned = false;
        /// The `var` declarations the arm built as values, and the value each ended with, in the
        /// order they were first written there: what the branch's JOIN carries (one per
        /// join). The record is the arm's, because the arm is the region that wrote them; its type
        /// and the question the JOIN asks of it are the SSA environment's (`SsaEnv::ArmWrites`).
        SsaEnv::ArmWrites writes;
        /// The ports of the region (a loop's condition or body), in order: the element, then the
        /// values of the state.
        std::vector<node_handle_t> ports;
        camel::core::type::Type *exitType() const { return type; }
    };
    using arm_ptr_t = std::shared_ptr<ArmBuild>;
    /// The arms being built, outermost first.
    std::vector<ArmBuild *> armStack_;
    /// Hands out `ArmBuild::bodyId`: an arm's name that outlives the arm (see BodyKey).
    /// The `match type` arm being built: its cases are not regions (only one is selected),
    /// but a `return` written in the selected body still gives the value of the match, not of
    /// the function around it.
    struct StaticBodyScope {
        node_handle_t value{};
        bool returned = false;
    };
    StaticBodyScope *activeStaticBody_ = nullptr;
    /// The block a `static for` expands into. Its body is inline code at the `static for`
    /// position, so in a sync block it continues the chain instead of starting a plain block.
    const GCT::Node *syncedBlockOverride_ = nullptr;
    /// How many `match type` bodies are being built, to stop a pathological nesting early.
    size_t staticDepth_ = 0;
    /// How many expression nodes of the GCT are being visited on the way to the one at hand: the
    /// count `visit` refuses at `camel::compile::kMaxExpressionNestingDepth`. The wrappers a value
    /// is carried through are not layers (see `countsAsExpressionLayer` in `builder.cpp`).
    size_t expressionDepth_ = 0;
    /// The `n` of the `static for` bodies being built, innermost scope last. `n` is a
    /// compile-time string; it is not put in nodeScope_, so a body that only uses it as a key
    /// builds no node for it. For `indices`, the binding also carries the round's index as a
    /// value node: `j` is an ordinary `int`, so reading it as a value yields that node.
    struct StaticValueBinding {
        std::string name;
        std::string value;
        node_handle_t node{};
    };
    std::vector<std::vector<StaticValueBinding>> staticValueScopes_;
    /// The `Data` behind a static data node, when the builder made the node from one. A
    /// compile-time value handed on from node to node (a `constas` value passed to another
    /// `constas`, the `n` of a `static for`) has no `Data` of its own: it is encoded
    /// into a slot when its node was made, and the value is read back from here. A member read of
    /// a value that is already known (`tags.width.w`, over the tags the third name of `fields T`
    /// gives) carries the field's value here too: the read keeps its node, and what it reads is
    /// known at compile time.
    void rememberConstant(node_handle_t node, const data_ptr_t &data) {
        if (node != nullptr && data != nullptr) {
            constantNodes_[node] = data;
        }
    }
    /// The constant a static data node (or a COPY of one) was made from, or null. A CAST that
    /// only retypes a constant -- `null` into a `T?` -- is the constant of the type it retypes it
    /// to, and carries it too.
    data_ptr_t constantOfNode(node_handle_t node) const;
    /// Whether `expression` reads a name that is a compile-time value at this point: a `constas`
    /// value handed on (in an instance body, in an expansion), the `n` of a `static for`, the `j`
    /// of `indices`, or a field's tags, and not a binding of the same name that shadows it (a local
    /// value, function or template: `declaredLocally`). The builder also folds a local `let` into a
    /// constant node when it can; that is still a variable and a value argument must name the
    /// compile-time value itself (design principles 7.4, 7.6). False for every expression that is
    /// not a name read.
    bool compileTimeNameOf(const GCT::node_ptr_t &expression);
    /// The sequence a `static loop` walks when its head writes one out (`for i in <序列>`;
    /// and the rule on which `in` forms count). One rule draws the line:
    /// the expression after `in` is a sequence the compiler works out when it is built only from
    /// compile-time constants -- literals, names bound to constants, the rounds of an enclosing
    /// `static` expansion -- joined by operations that are pure and cannot fail (the predicate
    /// design principles 3.4 names). Then it is evaluated and unrolled where it stands. The
    /// rounds are values (`a..b`, `range(a, b, step)`, an array literal or a constant array), or
    /// the elements of a compile-time tuple (`for x in ts`, where `ts` is the tuple of values the
    /// expansion was given, a rest parameter included): there each round binds the element
    /// `ts.[i]` itself, whose type is the type at that position -- which is exactly what tells a
    /// `static loop` from an ordinary `loop` (the ordinary one binds an element of one type every
    /// round).
    /// The sequence of `for i in <序列>`, or nothing when the compiler cannot work it out. The
    /// operand is read, never built: a run-time expression leaves the number of rounds open, and
    /// the caller reports that (`SemanticDiag::StaticLoopSequenceNotKnown`). The two spellings
    /// the language refuses on their own -- the deleted two-argument `range(a, b)` and a `range`
    /// step of zero -- are reported here instead, where they are written.
    std::optional<const_eval::StaticSequence> staticLoopSequenceOf(const GCT::node_ptr_t &subject);
    class SequenceReadScope;
    /// The value of `expression` when the build-time evaluator works it out, else nothing: the
    /// evaluation the folding entry points use, with a refusal answered as "no value" rather than
    /// with a diagnostic, because the caller decides whether the place needs one.
    data_ptr_t constantValueOrNull(const GCT::node_ptr_t &expression);
    std::optional<std::string> staticValueNamed(const std::string &name) const {
        for (auto scope = staticValueScopes_.rbegin(); scope != staticValueScopes_.rend();
             ++scope) {
            for (auto binding = scope->rbegin(); binding != scope->rend(); ++binding) {
                if (binding->name == name) {
                    return binding->value;
                }
            }
        }
        return std::nullopt;
    }
    /// The node of the value bound to `name` by the nearest `indices` round, if that binding
    /// has one. Stops at the same binding as staticValueNamed, so a nearer `n` without a node
    /// hides an outer `j`.
    node_handle_t staticValueNodeNamed(const std::string &name) const {
        for (auto scope = staticValueScopes_.rbegin(); scope != staticValueScopes_.rend();
             ++scope) {
            for (auto binding = scope->rbegin(); binding != scope->rend(); ++binding) {
                if (binding->name == name) {
                    return binding->node;
                }
            }
        }
        return nullptr;
    }
    /// The arm whose code the builder is writing now, if it is in one: not a function or a
    /// lambda written inside it.
    ArmBuild *activeArm() const {
        return !armStack_.empty() && armStack_.back()->graph == currGraph_.get() ? armStack_.back()
                                                                                 : nullptr;
    }

    enum class BodyState { Open, Built };
    /// Registers a built body with the module that owns it, once: a graph built once is one body,
    /// and a pass that judges every built body (the stream rule) judges it once, counts its readers
    /// once and asks about its loops once.
    void registerBuiltBody(const compile_graph_ptr_t &graph);
    // The function bodies and arms of a module, in the order they were built, are in
    // ModuleUnit::builtBodies.
    //
    // The effect facts the build keeps while it runs -- what each body reaches, which bodies are
    // effectful, and what an atomic block locks -- are the program's effect analysis's
    // (`effect_analysis.cpp`), not this builder's.
    // The signature a declared function's values are made from, by the graph whose body was
    // declared for it: the one place a conflict between two occurrences of a type variable is
    // resolved back to a declaration, to report it there and to read the settled set from
    // (recordResourceConflict, checkInferredResources).
    // The pairs of types one occurrence of a type variable bound to different resources
    // (resource_conflict.h): recorded where they meet, judged once every body is measured, so that
    // the answer does not depend on which of the two bodies was built first. `unwritten` says the
    // side wrote no resource clause when the two met, which is where the repair is written.
    struct ResourceConflict {
        const camel::core::type::Type *left  = nullptr;
        const camel::core::type::Type *right = nullptr;
        bool leftUnwritten                   = false;
        bool rightUnwritten                  = false;
    };
    // The pairs already reported, by index in the effect analysis's conflict list: the check runs
    // once per module
    // unit, and a pair is one diagnostic.
    node_handle_t lastSyncedNode_{};
    size_t syntheticRefIndex_ = 0;

    // ---- Generic functions (design principles 7.5) ----
    //
    // A function whose signature declares its type parameters at its head is a subgraph template:
    // no graph is built for its declaration. Each direct call binds the variables from the
    // argument types and asks for the instance of those types, which is built once from the
    // function's GCT with the variables replaced (typeBindings_) wherever the body names a
    // type, and then called like any other function. So the body is typed and its overloads
    // are chosen at instantiation, and only concrete types reach a graph.
    //
    // A `constas` parameter binds a compile-time value the same way (design principles 7.4):
    // the value is given at the call, is part of the instance key, and is read by the body as
    // a static value. It is not a runtime argument, so the instance has no port for it.
    // Bounds on instantiation. A generic function that calls itself with ever larger types
    // (`f(x) = f([x])`) would never stop building instances, so the instances of ONE function
    // being built inside one another are limited; the number is small because such types
    // may double at every step (`f((x, x))`). A chain of different generic functions calling
    // each other is ordinary code and only meets the far larger overall bound.
    static constexpr size_t kMaxOpenInstancesOfOne = 8;
    static constexpr size_t kMaxInstantiationDepth = 128;

    template_scope_ptr_t templateScope_;
    // The type variables of the instance being built and their types; empty outside one.
    camel::core::type::type_bindings_t typeBindings_;
    // The `constas` values of the instance being built; empty outside one.
    camel::core::type::ExtentValues extentBindings_;
    // The `constas` values of the instance being built, by parameter name; empty outside one.
    ConstasValues constasBindings_;
    size_t instantiationDepth_ = 0;
    /// One open generic instance while its body is built, innermost last: the name the instance
    /// is reported by, the call that asked for it, and the static bindings its body is under (the
    /// round value of an enclosing `static for` / `static loop`). A `static error` reports this
    /// chain, innermost first: the bound names read as the path the error was reached by.
    struct InstanceFrame {
        std::string display;
        camel::source::origin_id_t callOrigin{};
        std::vector<std::pair<std::string, std::string>> bindings;
    };
    std::vector<InstanceFrame> instanceFrames_;
    /// Records a static binding (a round value of a `static for` / `static loop`) on the innermost
    /// open instance, for the chain a `static error` reports; nothing outside an instance.
    void recordStaticBinding(const std::string &name, const std::string &value);
    /// Where the innermost instance's bindings stood before a round added its own.
    size_t staticBindingMark() const;
    void restoreStaticBindings(size_t mark);
    /// The chain a `static error` carries: for each open instance, the instance name and the
    /// round bindings it is under; the outermost names the call it was instantiated by.
    void noteInstantiationChain(camel::core::error::DiagnosticBuilder &builder) const;
    /// Reports a type that evaluated to `static error` (`SemanticDiag::StaticError`) at `origin`:
    /// the library's message, one note for each type function whose evaluation reached it
    /// (`in Leaf<bool>`, innermost first), then the chain of the instances the build is in. Never
    /// returns: the graph cannot be built with a type that is no type.
    [[noreturn]] void reportStaticError(
        const camel::core::type::StaticErrorType *failure, camel::source::origin_id_t origin);
    // A declaration check builds the body of a resource-generic function once, in a graph of its
    // own, to report what its direct accesses reach beyond its clause and to infer an unwritten
    // one. `declarationCheckDepth_` is nonzero while such a graph is being built; the root is the
    // template whose body the check was asked for, and its graph is detached from the program.
    // Helper instances a checked body calls are detached too and kept in
    // `declarationCheckInstances_` only, never in the template's ordinary instance memo.
    size_t declarationCheckDepth_                        = 0;
    // A `when` or a `match type` guard answers by running its predicate's instance at the types it
    // asks about. That instance is the guard's compile-time answer, folded into the graph that
    // asked, not a graph the program holds: it is built detached like a declaration check's helper
    // and kept in `declarationCheckInstances_` only. Nonzero while a guard's condition is read.
    size_t conditionGuardDepth_ = 0;
    // The module whose table each graph this builder made reads its names in, recorded at the
    // graph's creation. A loaded body's graphs are not here; the manifest row names their table.
    const GenericTemplate *declarationCheckRootTemplate_ = nullptr;
    compile_graph_ptr_t declarationCheckRootGraph_;
    bool declarationCheckRootFailed_ = false;
    // Set while a module's top-level templates are being registered: their checks run after the
    // module body, when every top-level declaration has a template.
    bool declaringTopLevelTemplates_ = false;
    std::unordered_map<const GenericTemplate *, std::vector<GenericInstance>>
        declarationCheckInstances_;
    std::unordered_map<const DraftGraphBuilder *, const GenericTemplate *>
        declarationCheckRootGraphTemplates_;
    std::unordered_map<const DraftGraphBuilder *, const GenericTemplate *>
        declarationCheckGraphTemplates_;
    std::vector<compile_graph_ptr_t> declarationCheckGraphs_;
    std::unordered_set<const DraftGraphBuilder *> declarationCheckGraphsSet_;
    std::unordered_set<const GenericTemplate *> declarationCheckAttempted_;
    std::vector<generic_template_ptr_t> pendingDeclarationChecks_;
    // The real instance built to export a resource-generic template to the host: its callback
    // values reach every resource and its direct accesses are still the function's own.
    std::unordered_set<const DraftGraphBuilder *> hostGlobalInstanceGraphs_;
    std::unordered_map<const GenericTemplate *, compile_graph_ptr_t> hostGlobalInstanceOfTemplate_;
    bool isDeclarationCheckGraph(const DraftGraphBuilder *graph) const {
        return graph != nullptr && declarationCheckGraphsSet_.contains(graph);
    }
    bool isDeclarationCheckGraph(const compile_graph_ptr_t &graph) const {
        return graph != nullptr && isDeclarationCheckGraph(graph.get());
    }
    // Builds the check graph of `tmpl` and reports its accesses; the declaration is checked once.
    void buildDeclarationCheck(const generic_template_ptr_t &tmpl);
    void drainPendingDeclarationChecks();
    // Checks the resource-generic templates a module's top level declared, after its body.
    void buildModuleDeclarationChecks(ModuleUnit &unit);
    // One real instance of a resource-generic template with every open callback filled as the
    // host reads it: the callback may reach any resource. Returned from the export map afterwards.
    compile_graph_ptr_t ensureGlobalResourceTemplateInstance(const generic_template_ptr_t &tmpl);
    // Set while the callee of a call is visited: the one place the name of a generic function
    // may stand. The DREF nodes that name one, and the template each names.
    bool genericCalleeAllowed_ = false;
    // Set while the base of a subscript is visited for a container of generic function values:
    // the name is read for the list it holds, not for a value (which the list has none of).
    bool readingGenericFunctionContainer_ = false;
    // Set while the callee of a call is visited, when that callee is a `WITH`: the arguments
    // bound there are arguments of this call, so one whose parameter type is only known after
    // the ordinary arguments are typed can be built at the call instead (design principles 7.9:
    // a lambda's parameter types come from the parameter it is passed to, and `fold<f, 0>`
    // binds the element type from the array it reduces).
    bool withArgsOfCall_ = false;
    // The record of the call or `with` binding whose callee or target applies explicit type
    // arguments (`f::<T>(...)`, `f::<T><w>`, `f::<T><w>(...)`): the application takes from it the
    // overload the checker selected. A call's record is the one that counts when one is in hand,
    // because the arguments made that choice; the `with` member is kept for a value spelling.
    const GCT::TypedTree::TypedNode *typeApplicationCall_ = nullptr;
    const GCT::TypedTree::TypedNode *typeApplicationWith_ = nullptr;
    // The type arguments the callee of a call wrote (`f::<T>`), as written. A call's application
    // makes no instance itself: the call binds the instance with these types fixed, so the explicit
    // and the inferred spelling make one instance with one set of bindings
    // (`instantiateForCallBinding`). The declaration the call reaches names its type parameters, so
    // the bindings are formed where that declaration is known.
    struct WrittenTypeArguments {
        camel::core::type::type_vec_t types;
        std::vector<std::string> given;
        GCT::node_ptr_t writtenAt;
    };
    std::unordered_map<node_handle_t, WrittenTypeArguments> explicitCallTypeArguments_;
    /// Whether a callee or a `with` target applies explicit type arguments, directly (`f::<T>`) or
    /// under the `with` bindings written around them (`f::<T><w>`).
    static bool writesExplicitTypeArguments(const GCT::node_ptr_t &callee);
    // The type of the position the expression being built stands at: the value the expression
    // produces must be of this type (design principles 7.1). Every syntax position that knows
    // the type passes it down with an ExpectedValueScope or visitInPosition; checkValue applies
    // it to the finished value.
    Type *expectedValueType_ = nullptr;
    struct ExpectedValueScope {
        Type *&current;
        Type *outer;
        ExpectedValueScope(Type *&slot, Type *expected)
            : current(slot), outer(std::exchange(slot, expected)) {}
        ~ExpectedValueScope() { current = outer; }
    };
    std::unordered_map<node_handle_t, camel::core::type::type_vec_t> explicitOperatorTypes_;
    // The DREFs that are an edit block's commit (the graph's construction mark, `setBlockCommit`):
    // their call resolution states both type arguments itself -- the function the draft was opened
    // on (`Draft<F>`'s `F`) and the type the block declares -- so no name is read there. For a
    // `:=` write (`setBlockEdit` and `setReferenceWrite`) the edit call's source must be a
    // reference; it is checked before the operator overload set is looked at.
    std::unordered_set<node_handle_t> blockCommitTargets_;
    std::unordered_set<node_handle_t> referenceWriteTargets_;
    // The calls the compiler makes on operator groups of more than one rule (a tag test's
    // `__eq__`): no record is written for them, so a read of its record is skipped before the
    // instance copy's record is asked. `recordMadeCallOperator` files each one here.
    std::unordered_set<GCT::node_ptr_t> madeCallsWithoutRecord_;
    std::unordered_map<node_handle_t, generic_ref_t> genericDrefs_;
    // The containers of generic function values: an array literal whose elements are all generic
    // function values, by the node the literal stands for. The container is a compile-time list
    // of templates, not a value with elements at run time: an element is taken out where the
    // index fixes the template (a constant, or a `static for`/`static loop` round), and the
    // element is then the template's DREF, applied like any generic value (design principles
    // 7.5; generics 5.4).
    std::unordered_map<node_handle_t, std::vector<node_handle_t>> genericFunctionLists_;
    // A function value made from the empty instance of a resource-generic template, by the node
    // of the template it was made from. A call through the value is specialized again when the
    // call's own arguments fix resources the position that made the value left open (a name
    // annotated `uses f`): the value the name holds is the template's, so the call reaches the
    // instance its arguments ask for, as a direct call does. Values whose position already fixed
    // every resource are not recorded and keep the instance they were made from.
    std::unordered_map<node_handle_t, node_handle_t> genericTemplateValueOrigins_;
    // The templates of functions written in place (anonymousTemplateOf): nothing else owns
    // them.
    std::vector<generic_template_ptr_t> anonymousTemplates_;

    // A type read from the GCT, with the type variables and the named extents of the current
    // instance replaced.
    Type *boundType(Type *type) const {
        Type *substituted = camel::core::type::substituteTypeVars(type, typeBindings_);
        substituted       = camel::core::type::substituteExtentValues(substituted, extentBindings_);
        // A `match type` case a guard decides is selected inside `substituteTypeVars`, which asks
        // this build for the predicate's answer (typevar.h `typeCaseGuardEvaluator`). A type with
        // nothing left to bind is not substituted at all, so the last step is taken here: its
        // cases are settled, and no type leaves this builder with a selected-by-a-guard case still
        // undecided. Whether the type holds such a case is the type's own content, so the answer
        // does not depend on what this process built before it -- a program that writes no guard
        // pays the walk and not a flag test (design principles 7.5).
        if (camel::core::type::containsGuardedTypeMatch(substituted)) {
            substituted = camel::core::type::expandTypePacks(substituted);
            substituted = camel::core::type::substituteExtentValues(substituted, extentBindings_);
        }
        return substituted;
    }
    // Whether a declared function type is still generic under the current bindings.
    bool isGenericHere(Type *type) const {
        // A rest function is always a template: its arity is decided at each call, so no
        // graph is built for the declaration itself (design principles 7.5). A declaration
        // with a `constas` parameter is one too: its instance is fixed by the value at the
        // call, which is not a runtime argument (design principles 7.4).
        const bool rest    = type != nullptr &&
                             type->code() == camel::core::type::TypeCode::Function &&
                             static_cast<FunctionType *>(type)->hasRest();
        const bool constas = type != nullptr &&
                             type->code() == camel::core::type::TypeCode::Function &&
                             static_cast<FunctionType *>(type)->hasConstas();
        return rest || constas ||
               (camel::core::type::containsTypeVar(type) &&
                camel::core::type::containsTypeVar(boundType(type)));
    }
    // Whether `node` is a rule's generated side function (or its declaration): a use of such a
    // function is the rule machinery's, not a resource-generic template. A DECL does not carry
    // the rule mark itself; it is the declaration of the FUNC with the same name and signature.
    bool isRuleSideNode(const GCT::node_ptr_t &node) const {
        if (node == nullptr) {
            return false;
        }
        if (node->type() == GCT::NodeKind::FUNC) {
            return node->ruleSide() != GCT::RuleSide::None || node->ruleBinding();
        }
        if (node->type() != GCT::NodeKind::DECL) {
            return false;
        }
        const GCT::Tree *tree = GCT::Tree::of(node);
        if (tree == nullptr || tree->root() == nullptr || node->size() == 0 ||
            node->at(0) == nullptr) {
            return false;
        }
        const camel::core::type::Type *declared = node->at(0)->dataType();
        for (size_t i = 0; i < tree->root()->size(); ++i) {
            const GCT::node_ptr_t &child = tree->root()->at(i);
            if (child == nullptr || child->type() != GCT::NodeKind::FUNC ||
                child->name() != node->name() || child->size() == 0 || child->at(0) == nullptr ||
                (child->ruleSide() == GCT::RuleSide::None && !child->ruleBinding())) {
                continue;
            }
            const camel::core::type::Type *signature = child->at(0)->dataType();
            if (declared == nullptr || signature == nullptr ||
                declared->toString() == signature->toString()) {
                return true;
            }
        }
        return false;
    }
    // Whether the declaration `node` is a template: its head may declare type parameters that
    // its signature never writes (a predicate such as `is_plain::<T>()` matched in its body),
    // and those are bound by an explicit `::<...>` at the call all the same.
    bool isGenericHere(Type *type, const GCT::node_ptr_t &node) const {
        // The mark is one a FUNC carries (Node::ruleBinding asserts the kind, and a DECL of the
        // same name is what the module makes of it). A declaration is never a rule's binding
        // function, so the kind is asked first: asking a DECL for a FUNC's mark was an
        // assertion failure in a debug build.
        if (node != nullptr && node->type() == GCT::NodeKind::FUNC && node->ruleBinding()) {
            // The function a rule with `with` parameters is written as is not a template, even when
            // the declaration's head writes type parameters: those belong to the rule's sides, and
            // what the name stands for is the `Rule` calling it with values makes (design
            // principles 7.4, 7.5). A template would leave the name with no `Rule` at all.
            return false;
        }
        if (node != nullptr &&
            camel::compile::gct::Tree::of(node)->headTypeParamsOf(node) != nullptr) {
            return true;
        }
        // A pack among the `with` parameters (`with <..ws>`) decides the `with` arity at each call
        // exactly as a rest parameter decides the ordinary one, so a declaration with a body is a
        // template for the same reason: no graph is built for the declaration itself, and each
        // call expands the body where it is (design principles 7.5, applied to the pack rule of
        // 4.4 and 5.6). Both the declaration's own node and its function node answer here, or the
        // one that did not would be read as an ordinary function of the same name and refused as
        // a redeclaration. A declaration without a body is an operator implemented in C++, whose
        // resolver takes the arguments itself, and is not one. A lambda is not one either: it is a
        // value, and the pack it writes is bound to the `with` list of the position it stands in
        // (the completion the type-checking stage records), so the signature of a lambda never
        // keeps an unknown arity.
        if (node != nullptr && !node->nativeDeclaration() && !node->name().empty() &&
            type != nullptr && type->code() == camel::core::type::TypeCode::Function &&
            static_cast<FunctionType *>(type)->hasWithRest()) {
            return true;
        }
        // A resource-generic function: a named function with a body, no type variable, no rest,
        // `constas` or `with`-pack parameter, and a parameter whose type reaches an open resource
        // at any member position -- the callback itself, a stream, a field, an element or a
        // payload that carries one. The type-only reading below stays the ordinary one; the node
        // is what tells a declaration with a body from a native declaration or a rule's binding
        // function.
        if (node != nullptr && !isRuleSideNode(node) &&
            camel::compile::isResourceGenericTemplate(
                node,
                camel::core::type::asFunctionType(type),
                false)) {
            return true;
        }
        // A named declaration written under a generic template stays a template when the
        // enclosing instance binds every written type variable: its signature still comes from
        // the template, and its instance is built (with the enclosing bindings) when it is
        // called. A lambda is a value, not a declaration: the same written type in an unnamed
        // function node is concrete in the instance and is built as an ordinary function.
        if (node != nullptr && !node->name().empty() && !node->nativeDeclaration() &&
            camel::core::type::containsTypeVar(type) &&
            !camel::core::type::containsTypeVar(boundType(type))) {
            return true;
        }
        return isGenericHere(type);
    }
    // The type parameters of a template in declaration order: the head names first, then the
    // variables its signature writes that the head did not declare.
    std::vector<std::string> typeParameterNames(const generic_template_ptr_t &tmpl) const;
    /// The names of the `constas` parameters a template's functions declare, in the order the
    /// declaration writes them: a rule's `with` parameters are those, and every function the rule
    /// becomes takes one per parameter. Empty when the declaration does not declare `expected` of
    /// them, which is how the maker learns that the values it was given are not the ones the rule
    /// takes (design principles 7.4, 7.5).
    std::vector<std::string>
    constasParameterNames(const generic_template_ptr_t &tmpl, size_t expected) const;
    // Registers the generic functions declared directly in the block `exec`, before anything
    // in the block is built: a call may precede the declaration. The block's first `from`
    // declarations were registered before; only the ones after them are registered here.
    void registerGenericTemplates(const GCT::node_ptr_t &exec, std::size_t from = 0);
    // The instance of `tmpl` that the arguments of `call` ask for: binds the type variables,
    // checks every argument against its parameter, and builds the instance unless it exists.
    /// An error at `at` when `type` holds a Map or a Set whose key type is not allowed, which
    /// replacing a type variable can produce.
    void rejectInvalidCollectionKey(Type *type, const GCT::node_ptr_t &at);
    // An argument that names a generic function waits for the others: once they give the
    // parameter it is passed to a type, it is instantiated for that type and takes part like
    // any other argument (its node and type replace the name in `withInputs` / `normInputs`
    // and the type lists). Everything happens here, at the call; the graph only ever holds
    // the instances.
    compile_graph_ptr_t resolveGenericCall(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        Type *expectedResult                                    = nullptr,
        const camel::core::type::type_bindings_t &explicitTypes = {});
    /// A function with a `var` parameter given where the candidates call their function
    /// argument with values: the report is written at the argument, the same report for a name
    /// that carries one declaration and one that carries several. True when it wrote one, and
    /// the caller abandons the call.
    bool rejectVarFunctionArgument(
        const std::vector<generic_template_ptr_t> &candidates,
        const std::vector<Argument> &withInputs, const camel::core::type::type_vec_t &withTypes);
    /// A generic call the chosen declaration does not take: the call, the name, the arguments as
    /// a report writes them, why the declaration refused them, and the signature it refused them
    /// by. The chosen declaration is the checker's record or the one declaration a name carries;
    /// the builder does not ask another body before it reports this.
    struct GenericCallRejected {
        GCT::node_ptr_t call;
        std::string name;
        std::string arguments;
        std::string why;
        std::string signature;
    };
    /// The binding itself: the one declaration of the name against the arguments of the call,
    /// throwing `GenericCallRejected` where it does not hold.
    compile_graph_ptr_t instantiateForCallBinding(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &withTypes,
        camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call,
        Type *expectedResult                                    = nullptr,
        const camel::core::type::type_bindings_t &explicitTypes = {});
    /// Reads the values of the `constas` parameters of `signature` from the arguments of the call
    /// (each written at its parameter's position, in the angle brackets or the parentheses),
    /// removes them from `withInputs` and `normInputs` (and their types, when given), and records
    /// the integer ones as the extent bindings they stand for. `normTypes` may be null (a rest call
    /// has only the argument nodes).
    void takeConstasValues(
        FunctionType *signature, std::vector<Argument> &withInputs,
        camel::core::type::type_vec_t *withTypes, std::vector<Argument> &normInputs,
        camel::core::type::type_vec_t *normTypes, const GCT::node_ptr_t &call,
        ConstasValues &constas, camel::core::type::ExtentValues &extents);
    /// A function written in place whose type still holds a type variable (the element
    /// functions of a list comprehension): a template without a name, registered where it
    /// stands. Its marker node is what the name of a generic function gives.
    node_handle_t anonymousTemplateOf(const GCT::node_ptr_t &func);
    // ---- A generic function where a function is expected (design principles 7.5) ----
    /// The instance of `tmpl` that is a function of type `expected` (whose return type may
    /// still be open), or nullptr with the reason in `why`: the parameter types of `expected`
    /// fix the type variables, and the instance must then have exactly those parameters.
    compile_graph_ptr_t instantiateGenericAs(
        const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
        std::string &why);
    /// A generic function standing where the position states a function type shorter than the
    /// declaration's: the instance whose leading parameters are the position's, its trailing
    /// parameters filled from the declaration's written defaults, as a hand-written forwarding
    /// lambda gives (expressions 6.1). 0 when the position leaves out nothing, a parameter it
    /// leaves out has no default, or a type variable the instance needs stays open.
    node_handle_t filledGenericValueFor(
        const generic_template_ptr_t &tmpl, FunctionType *position, const gct::node_ptr_t &origin,
        std::string &why);
    /// The candidate choice of a function value: bind the type variables from `expected`, check
    /// the parameter types and the candidate's `when` against them, and stop before the body.
    /// Candidates are chosen by signature and `when` only; a chosen body that does not compile is
    /// this call's error, not a reason to try the next candidate (generics 6).
    bool bindGenericAs(
        const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
        std::string &why, camel::core::type::type_bindings_t &bindings);
    /// Instantiate the candidate the binding chose, with no trial of any other.
    compile_graph_ptr_t instantiateSelectedGeneric(
        const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
        const camel::core::type::type_bindings_t &bindings, std::string &why);
    // ---- A generic rule where a rule is expected (rewrite design 2 (second version) 8.5) ----
    /// `__rule_generic('name', two_way, needs, consts, <the sides>)`, the maker of a rule whose
    /// head declares type parameters: its sides are generic functions, and a generic function has
    /// no value to give. The maker takes their *templates* instead, which the declaration
    /// registered under the rule's own name (camel/compile/gir/rule_templates.h); the call becomes
    /// `__rule_generic('name', two_way, needs, consts, <the key of the declaring module>)` and
    /// resolves as the `Rule` it is, the rule value resolving the pair (module key, name) in the
    /// table of the program it runs in. No number of that table enters the graph. Does nothing
    /// when the call is not that shape, and the maker's own resolution reports it.
    void settleGenericRuleMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// `__rule('name', two_way, needs, consts, <the sides>)`, the maker of a rule whose head
    /// declares
    /// **no** type parameters: its sides are ordinary functions and have values, so the maker keeps
    /// taking them and the rule value is unchanged (id 0, an ordinary rule).
    ///
    /// It is registered in the table of rule templates all the same, with no type parameters and
    /// one instance already made from the two graphs. Before this, only a generic rule reached that
    /// table, so a transform that asks "which of this key's laws answers these operands" could not
    /// see a law written `jvp_float_from_int(x: int)` at all: the index named it and the table did
    /// not hold it (`the rule is named in the index but its templates are not registered`,
    /// `modules/transforms/jvp.cpp`). That is what the design asks for
    /// -- two laws of one key told apart by their parameter types instead of by `when` -- so a law
    /// that names a type has to be reachable.
    ///
    /// Does nothing when the call is not that shape (a side that is not a function value, a rule
    /// that declares `with` values -- those are the generic maker's), and nothing is reported: the
    /// maker's own resolution reports what it cannot do.
    void settleRuleMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// The maker of a fact whose head declares type parameters (`fact range::<T>(v: T)`): the
    /// functions the fact is made of are the generic ones the front end named, the type arguments
    /// are the ones the query's own instance was resolved with, and they name the fact
    /// (`range<int>`), because two instances at two types are two facts (rewrite design 7.5).
    void settleGenericFactMaker(
        std::vector<Argument> &normInputs, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    /// The instance of one registered generic rule at `types`: declared public (above), since the
    /// context's table of generic rules calls it.
    /// A body build inside a speculative scope: while this lives, what the body reports goes to the
    /// scope's sink. The body of a candidate is the only thing a search may hold back, and this is
    /// the only door into that sink.
    class BodyDiagnostics {
      public:
        explicit BodyDiagnostics(Builder &builder);
        ~BodyDiagnostics();

      private:
        Builder &self_;
        SpeculativeInstantiation *scope_ = nullptr;
        camel::core::error::diagnostics_ptr_t outer_;
    };
    /// The diagnostics of a body that does not compile for the types it was tried with, and the
    /// answer to them. A position that fixes the type variables of a generic name tries the
    /// candidates its name offers one after another, and a candidate whose *body* does not compile
    /// for those types is not the one the position wants: what its body said is about a function
    /// the program does not use, so it is held here instead of reported, and the attempt is
    /// answered with "no instance" (`instantiateGeneric` returns nullptr) rather than with an
    /// abort. The attempt that failed remembers the failure in its template
    /// (`GenericInstance::failed`, :77-78), so a second attempt at the same types makes no
    /// diagnostic and does not build the body again.
    ///
    /// Nothing else is held. The argument form of a call, a `constas` value that is not constant, a
    /// condition that cannot be answered, an incomplete return type and every other verdict of the
    /// program reach the sink in place the moment they are made, whether a scope is open or not: a
    /// search may skip a candidate, never a verdict. What is held is only ever the body of a
    /// candidate that may still turn out not to be the one wanted.
    ///
    /// A caller with no candidate left calls `attach()`, which adds those errors to the sink in
    /// place -- so the refusal that follows carries them, at the positions and with the labels the
    /// body gave them -- and ends the scope; a caller that found its instance lets the scope end,
    /// which drops them. The search that has no fallback does not use this at all: one candidate
    /// and no alternative is not speculative, and its diagnostics are the program's.
    class SpeculativeInstantiation {
      public:
        friend class BodyDiagnostics;
        explicit SpeculativeInstantiation(Builder &builder);
        ~SpeculativeInstantiation();
        /// Adds the errors of the bodies that did not compile to the sink in place, and ends the
        /// scope: from here the builder reports where it always did, so the diagnostic the caller
        /// is about to make is the program's, and it is preceded by what the bodies said.
        void attach();
        /// Ends the scope and reports nothing more: what the bodies said is dropped, for a caller
        /// that knows a candidate nobody chose is not the program's business (a rule's search for
        /// an instance for one type: the reason is remembered and reported only when the user
        /// asks).
        void close();
        /// What the bodies held back said, as one line: the first error's message, or empty when
        /// they said nothing (a search the caller skipped for its own reason, not the body's).
        /// Read before the scope ends, which is when the sink is dropped; a caller that remembers
        /// the attempt as one that did not come about keeps this as its reason, and `why_not` is
        /// where a reader gets it (nothing is reported where the body said it).
        std::string reason() const;
        /// Keeps the reason a body gave when it failed the first time, for a later ask at the same
        /// types that its template answers from the failure memo without building the body again.
        void noteFailedMemo(const std::string &why);
        /// The sink the user reads: the outermost sink this scope replaced. A verdict about the
        /// program itself is reported here even while a scope is open, so that holding what one
        /// attempt at one type tuple said cannot swallow it.
        camel::core::error::Diagnostics *sinkForTheProgram() const;

      private:
        Builder &self_;
        /// The scope this one replaced, so that scopes nest.
        SpeculativeInstantiation *previous_ = nullptr;
        camel::core::error::diagnostics_ptr_t outer_;
        camel::core::error::diagnostics_ptr_t inner_;
        std::string memoFailure_;
        bool settled_ = false;
    };
    /// The function value of the generic function `node` names, instantiated for the type
    /// the position expects; an error (GenericFunctionAsValue) that says which variables
    /// cannot be determined when `expected` is not a function type that fixes them. A generic
    /// function type expected here keeps the name as a value (design principles 7.5): its type
    /// parameters are applied where the value is used, not here. `allowBareBinding` is the
    /// direct `let g = f` slot, where no expected type fixes the template's own parameters either.
    node_handle_t genericValueFor(
        node_handle_t node, camel::core::type::Type *expected, const GCT::node_ptr_t &origin,
        bool allowBareBinding = false);
    /// A generic function value a call gives to a parameter whose type is a generic function type
    /// (`id` to `both`, `opt::inline<growth_budget: 0>` to `to_fixpoint`): the template the value
    /// names and the `with` parameters its value binds, by the template's declared names and the
    /// concrete types they take, in declaration order. Its applications in the receiver's body
    /// instantiate the template; the `with` values travel through the receiver call in a tuple.
    struct PassedTemplateArgument {
        generic_template_ptr_t tmpl;
        std::vector<std::string> withNames;
        std::vector<camel::core::type::Type *> withTypes;
        std::vector<node_handle_t> withValues;
    };
    /// Reads the generic function value at `node` for a position whose declared type is a generic
    /// function type: the template (from `tmpl` when the position's candidate is already chosen)
    /// and its bound `with` arguments. False when the node names no single template, or when a
    /// bound `with` argument is a `constas` one or its parameter's type is not concrete; the
    /// caller reports why.
    bool passedTemplateArgumentOf(
        node_handle_t node, const generic_template_ptr_t &tmpl, PassedTemplateArgument &out,
        std::string &why);
    /// A receiver parameter that carries a generic function value in one instance: the parameter's
    /// name, the template its applications instantiate, and the `with` parameters its value binds
    /// (the components the call packs into the parameter's tuple).
    struct GenericValueParameter {
        std::string name;
        generic_template_ptr_t tmpl;
        std::vector<std::string> boundWithNames;
        camel::core::type::Type *parameterType = nullptr;
    };
    /// Whether `node` is the container of generic function values an array literal made. Its node
    /// is a constant the program never reads as a value: a template is taken out of it where the
    /// index fixes which one (a constant, or a `static for`/`static loop` round).
    bool isGenericFunctionList(node_handle_t node) const {
        return genericFunctionLists_.contains(node);
    }
    /// `container[index]` where the container is a list of templates: the template at the index
    /// the program fixes, as the DREF its element was (with its bound `with` arguments), or null
    /// when this call is not such a read. A read the index does not fix is reported here: a
    /// container of generic function values has no runtime element to select (design principles
    /// 7.5; generics 5.4).
    node_handle_t genericFunctionFromContainer(const GCT::node_ptr_t &call);
    /// The type a container of generic function values has as a compile-time list: the array of
    /// the templates' value types, with the constant extent the list's length gives it. It is
    /// what `indices` walks and what a static expansion counts; the list has no value at run time
    /// (design principles 7.5; generics 5.4).
    Type *genericFunctionListTypeOf(node_handle_t node);
    /// The generic function type of a template: its own type parameters, the function type they
    /// shape, and the declaration's `when` condition (design principles 7.5).
    camel::core::type::TypeFunctionType *
    genericFunctionTypeOf(const generic_template_ptr_t &tmpl, size_t boundWithCount = 0) const;
    [[noreturn]] void rejectGenericValue(
        const generic_template_ptr_t &tmpl, const GCT::node_ptr_t &origin, const std::string &why);
    /// The generic functions the name of a generic DREF stands for: the single template, or the
    /// group of several overloads of one name.
    std::vector<generic_template_ptr_t> genericOverloadsOf(node_handle_t node) const;
    /// The generic declaration of a name's overloads that the checker's record on `typed`
    /// selected: the one declaration of the name when it has one, else the template the record
    /// names. nullptr when the record chose no template.
    generic_template_ptr_t selectedGenericTemplate(
        node_handle_t callee, const GCT::TypedTree::TypedNode *typed, const GCT::node_ptr_t &where);
    /// The bindings the type arguments written at `writtenAt` state for `tmpl`: by name each type
    /// parameter once in any order, or by position. A name or a count that does not fit is reported
    /// at the application.
    camel::core::type::type_bindings_t explicitTypeBindingsFor(
        const generic_template_ptr_t &tmpl, camel::core::type::type_vec_t types,
        const std::vector<std::string> &given, const GCT::node_ptr_t &writtenAt);
    /// The overloads of a name: the rules of its operator group and the declarations of it with a
    /// body (defined below, beside the resolution that gathers them).
    struct OperatorOverloads;
    /// An argument of a built-in operator that names a generic function. An operator's type
    /// rule is C++ code that needs the argument types, so it cannot say which function it
    /// expects; the instances the types of the other arguments suggest are tried (their
    /// element types first) and the one the operator accepts is taken. Replaces the name in
    /// `inputs` / `types`; an error when no instance is accepted.
    void settleGenericOperatorArguments(
        const oper_group_ptr_t &ops, const OperatorOverloads *overloads,
        std::vector<Argument> &withInputs, std::vector<Argument> &normInputs,
        camel::core::type::type_vec_t &withTypes, camel::core::type::type_vec_t &normTypes,
        const GCT::node_ptr_t &call);
    //  ---- Build-time tuples. ----
    // A tuple that is known while the graph is built: its type and its element nodes, without a
    // FILL node. A rest parameter's `ts` and a tuple comprehension are the two producers.
    // `indices` reads only the type, `ts.[j]` selects an element, and `..ts` splices the
    // elements; none of those builds a node for the tuple. A runtime use either materializes one
    // FILL (a comprehension is a value expression) or is refused (`ts` is not a value).
    struct StaticTuple {
        Type *type = nullptr; // TupleType of `elements`
        std::vector<node_handle_t> elements;
        /// A comprehension is a value and materializes when one is needed; a rest parameter's
        /// tuple is not a value and its escape is StaticTupleEscapes.
        bool materializable = true;
        /// The name the tuple was written with (`ts`), for the escape diagnostic.
        std::string name;
        /// Where the tuple was written, for the escape diagnostic and the materialized FILL.
        GCT::node_ptr_t origin = {};
    };
    //  ---- Rest parameters (design principles 7.5, step 6) ----
    // A rest function has no runtime arity, so it is never an instance: each direct call
    // expands its body into the caller's graph, with the fixed parameters bound to the argument
    // nodes and the rest parameter bound to the nodes the call's arguments leave over. The
    // expansion is built here, once per call; there is no call node and no tuple fill.
    struct RestBinding {
        std::string name;
        StaticTuple tuple; // the build-time tuple `ts`; not a value
        /// The graph the expansion was built into. Its members are nodes of that graph, so a
        /// function built while this binding is still in force -- a lambda in the expanded body --
        /// cannot name them: `Builder::restBindingNamed` answers nothing there rather than a tuple
        /// whose elements belong to another graph.
        const void *owner = nullptr;
    };
    struct RestBody {
        Type *exitType      = nullptr;
        node_handle_t value = nullptr;
        bool returned       = false;
    };
    /// The rest parameters in force while an expanded body is built (innermost last).
    std::vector<RestBinding> restBindings_;
    /// The expanded body whose `return` is being built, if any.
    RestBody *activeRestBody_ = nullptr;
    /// The rest binding of `name` that no local of the same name shadows.
    const RestBinding *restBindingNamed(const std::string &name) const;
    /// The FILL of a build-time tuple, built only when the tuple is used as a runtime value.
    node_handle_t materializeStaticTuple(const StaticTuple &tuple, const GCT::node_ptr_t &at);
    /// The nodes `..operand` stands for: the elements of a compile-time tuple, or the
    /// elements of the rest parameter it names.
    std::vector<node_handle_t> expandRestArgument(
        const GCT::node_ptr_t &operand, const std::string &written, const GCT::node_ptr_t &call);
    /// An array literal with an item written `...e`: the items around the spreads as arrays, joined
    /// left to right by `concat` with each spread's own value where it stands
    /// (docs/design-principles-log.cn.md). A spread whose value is not an array has no such join,
    /// so it is reported by name.
    node_handle_t visitArrayLiteralWithSpreads(const GCT::node_ptr_t &gct);
    /// Expands `tmpl`, a rest function, at `call`: binds its type variables and fixed
    /// parameters, checks the arguments, and builds its body in the caller's graph.
    node_handle_t inlineRestCall(
        const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
        std::vector<Argument> &normInputs, const GCT::node_ptr_t &call, Type *expectedResult);
    //  ---- Static call expansion (design principles 9.7) ---------------------------------------
    // A `static` call the build does not settle as a constant is expanded into the caller's graph:
    // the callee's body is built there with the arguments bound to its parameters, so an argument
    // the build does not know stays code and the parts it does know are computed. A function value
    // or a literal is the body it holds (a specialization); a marked step the build cannot do is a
    // compile-time error. A rule's right side is left for the rewrite engine, which has the values
    // the match gives and expands there.
    /// What a `static` call needs to build a function's body again in its caller's graph: the body
    /// the build kept, and the place and the names it was built in.
    struct StaticBody {
        GCT::node_ptr_t func; // the FUNC node; at(1) is the body
        camel::core::module::module_ptr_t module;
        std::vector<std::string> namespacePath;
        std::vector<const std::vector<Reference> *> usingFrames;
        node_scope_ptr_t bodyScope; // the scope of the body, the parameters' parent
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        camel::core::type::type_bindings_t typeBindings;
        ConstasValues constas;
        camel::core::type::ExtentValues extents;
        camel::core::attr::AttrSetId attrs           = camel::core::attr::kNoAttrs;
        camel::core::sem::PermissionMask permissions = 0;
    };
    std::unordered_map<DraftGraphBuilder *, StaticBody> staticBodies_;
    /// Whether the body being built is a rule's right side: its `static` calls are expanded where
    /// the rule is applied, by the rewrite engine, not here. A lambda written in the right side is
    /// part of it; a function it calls is its own body and is built as one.
    bool buildingRuleRightSide_ = false;
    bool buildingRuleRightSide() const { return buildingRuleRightSide_; }
    /// Whether the body being built is a rule's side (its left or right side): there a call may
    /// write a pack in the middle of its arguments (`h(first, ...xs, last)`), the fixed items
    /// matched from both ends of the target's argument list (rules.cn.md section 2). An ordinary
    /// call still writes its rest argument last.
    bool buildingRuleSide_ = false;
    bool buildingRuleSide() const { return buildingRuleSide_; }
    /// Whether the body being built is the declaration of a rule's right side that is not a
    /// template (an ordinary rule): a `static` step that cannot be done there is not an error --
    /// the application of the rule is void and `why_not` says why (principles 9.7; the reference,
    /// graph 3.5). Such a step leaves a value node that faults with the wording of the refusal
    /// (`staticRefusalNode`), and the engine reads the fault when the rule is applied. Inside an
    /// instance of a template the refusal stays the attempt's verdict (`SpeculativeInstantiation`).
    bool ruleRhsStaticRefusal_ = false;
    /// The value node a right side has where its build-time step cannot be done: a `fail` call
    /// whose message is the wording the refusal would be reported with. The node has type `never`,
    /// the type the step stands for, and nothing reads its value: its application raises the
    /// fault, which the rewrite engine takes as the application being void.
    node_handle_t staticRefusalNode(const GCT::node_ptr_t &at, const std::string &message);
    /// `(static loop …)->last_or<init>` on a rule's right side: the fold's sequence is consumed
    /// for its last state alone, so its rounds expand for the states they hand on and the last one
    /// stands where the call is. No sequence is built and the call runs nowhere (design principles
    /// 4.3; the reference, types 8.2: the states no one takes stay off the graph). The side's
    /// graph is read as a pattern and the pattern reader holds no call of a named function, so the
    /// state is taken where the side is built; a program's graph keeps the sequence and the
    /// optimizer answers the reader. `init` is the call's `with` argument, the expression of the
    /// value a fold with no round hands out; `loop` is the one static fold this fusion belongs to,
    /// so a fold built inside it for another call keeps its own answer.
    struct StaticLoopLastOnly {
        const GCT::Node *loop         = nullptr;
        const GCT::node_ptr_t *init   = nullptr;
        camel::core::type::Type *type = nullptr;
    };
    StaticLoopLastOnly staticLoopLastOnly_{};
    /// The value `(static loop …)->last_or<init>` has where its sequence is not built: the last
    /// round's state, or the call's `init` when the fold runs no round. Nothing when the call is
    /// not the prelude's `last_or` over a static fold.
    std::optional<node_handle_t> foldStaticLoopLastOr(const GCT::node_ptr_t &gct);
    /// The marked call whose body is being expanded where it stands (`expandStaticCall`), or
    /// nothing. While it is set, a call the evaluator can compute from values this build knows is
    /// computed where the graph is built: these are the known parts of the expanded body
    /// (design principles 9.7). A body of its own built on the way (an instance the expansion
    /// asks for, a lambda written in it) is not part of the expansion and clears it.
    ///
    /// Only `StaticExpansionScope` writes this state: it sets the call it is entered with and
    /// restores the enclosing one on every exit. Every path that starts a build context enters
    /// a scope explicitly (an expansion with its call, a function body and the top-level value
    /// with no call), so a read never depends on a member default.
    std::optional<GCT::node_ptr_t> staticExpansionCall_;
    /// The active `static` expansion for the build context a scope encloses. Reads of the
    /// current expansion go through `staticExpansionCall()`.
    class StaticExpansionScope {
      public:
        StaticExpansionScope(Builder &builder, GCT::node_ptr_t call)
            : builder_(builder), outer_(std::move(builder.staticExpansionCall_)) {
            builder.staticExpansionCall_ = std::move(call);
        }
        ~StaticExpansionScope() { builder_.staticExpansionCall_ = std::move(outer_); }
        StaticExpansionScope(const StaticExpansionScope &)            = delete;
        StaticExpansionScope &operator=(const StaticExpansionScope &) = delete;

      private:
        Builder &builder_;
        std::optional<GCT::node_ptr_t> outer_;
    };
    /// The call being expanded in the enclosing scope, or null outside an expansion.
    GCT::node_ptr_t staticExpansionCall() const { return staticExpansionCall_.value_or(nullptr); }
    /// Remembers the body being built and the place it is built in, for a later `static` call of
    /// it. Called by buildFuncBody for every body; a function that has no body of its own keeps
    /// nothing.
    void rememberStaticBody(const compile_graph_ptr_t &graph, const GCT::node_ptr_t &func);
    /// Expands a `static` call whose value the all-known fold did not settle. Null when the
    /// ordinary call stands: the caller then builds it as it always did. A marked step that cannot
    /// be done is reported here and throws.
    node_handle_t expandStaticCall(
        const GCT::node_ptr_t &call, node_handle_t callNode, node_handle_t calleeValue,
        const compile_graph_ptr_t &targetGraph, const oper_idx_ptr_t &targetOperator,
        const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
        FunctionType *calleeType, Type *expectedResult, bool negated);
    /// Reports a `static` call the build cannot do: the call and the reason it gives.
    [[noreturn]] void reportStaticCallFailure(
        const GCT::node_ptr_t &call, const std::string &callee, const std::string &reason);
    /// Reports a state the compiler's own records and the graph it is building disagree on:
    /// always the compiler's defect, never a language error. The message names the call, its
    /// argument types and the side of the disagreement the builder saw.
    [[noreturn]] void
    reportInternalError(const GCT::node_ptr_t &origin, const std::string &message);
    /// The leaves of a tree as one flat tuple: the one tree intrinsic still expanded here, because
    /// the result type is a concatenation of the leaves of every field (see tree.cpp).
    node_handle_t expandTreeCall(
        const oper_group_ptr_t &ops, const std::vector<Argument> &with,
        const std::vector<Argument> &norm, const GCT::node_ptr_t &call);
    /// The instance the checker selected for a call, when it made the instance's copy: the key
    /// the copy is checked and kept under, the concrete type the copy was checked at and the copy
    /// itself. A call the checker left to the builder, or an instance it checked without a copy,
    /// has no entry here: its instance is the builder's, from the bindings the call's record
    /// states or from the binding plan when the record states none.
    struct RecordedInstance {
        std::string key;                 ///< the checker's key for the copy
        FunctionType *type    = nullptr; ///< the concrete type the copy was checked at
        const GCT::Node *body = nullptr; ///< the checked copy of the body
        /// The receiver parameters' generic function values the copy was checked at: each
        /// parameter's name and the tuple of the passed template's bound `with` argument types
        /// its type takes in this instance. The builder overrides the same positions with these
        /// tuples; it does not derive them a second time.
        std::vector<std::pair<std::string, camel::core::type::Type *>> genericOverrides;
    };
    compile_graph_ptr_t instantiateGeneric(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &bindings,
        const camel::core::type::ExtentValues &extents, const ConstasValues &constas,
        const GCT::node_ptr_t &call,
        const std::vector<GenericValueParameter> *genericValueParameters = nullptr,
        const RecordedInstance *recordedInstance                         = nullptr);
    /// The type and `constas` argument texts of one instance, in the program manifest's order.
    /// The instance key and the manifest row's argument lists are built from this one helper.
    struct InstanceArguments {
        std::vector<std::string> typeArgs;
        std::vector<std::string> constArgs;
    };
    InstanceArguments instanceArgumentsOf(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &bindings,
        const ConstasValues *constas) const;
    /// The canonical key one instance's body is checked and kept under: the same text the
    /// program's instance manifest row carries for it. `expandedArgs` is the expanded argument
    /// type table of a rest/with-rest call expansion (null for an ordinary instance).
    std::string instanceKeyOf(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &bindings,
        const ConstasValues *constas, const std::vector<std::string> *expandedArgs = nullptr) const;
    /// The checked copy of a generic function's body for one instance, when the declaring tree's
    /// type checker supplies one; otherwise the template's own function node. `constas` are the
    /// values the instance's compile-time parameters take, null when the caller has none.
    GCT::node_ptr_t typedInstanceFunction(
        const generic_template_ptr_t &tmpl, camel::core::type::FunctionType *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const ConstasValues *constas) const;
    /// The checked copy of a rest/with-rest declaration's body for one call expansion, from the
    /// declaring tree's type checker, or null when no source holds one. `instanceType` is the
    /// expanded concrete signature (see `typecheck::restCallSignature`), `key` the instance key
    /// with its expanded argument type table, `constas` the call's compile-time values; `call`
    /// is the call node the expansion stands for, whose round the body's records are keyed by.
    GCT::node_ptr_t typedRestFunction(
        const generic_template_ptr_t &tmpl, camel::core::type::FunctionType *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const ConstasValues *constas, const GCT::node_ptr_t &call) const;
    /// While the graph builder consumes an instance's checked body (builds it as a graph, runs it
    /// as a predicate or folds it), the reads of the body copy go through the instance table's
    /// record for `key`: the entry sets the record it holds. One scope per instance entry point.
    struct InstanceReadScope {
        camel::compile::typecheck::InstanceScope scope;
        InstanceReadScope(Builder &builder, const std::string &key);
    };
    /// The bridge from a declaration template to the graph builder's template registered for its
    /// function node: the one transition until the builder side reads the declaration template
    /// itself. Every read is counted; a template with no builder template counts `unbridged` and
    /// answers null.
    generic_template_ptr_t girTemplateOf(const camel::compile::Template &tmpl) const;
    /// The graph builder's templates of a module entity's generic payload, in the payload order.
    std::vector<generic_template_ptr_t>
    girTemplatesOfEntity(const camel::core::module::Entity &entity) const;
    // Enters the scope of `graph`, an existing graph, as enterScope does for one it finds.
    void enterGraphScope(const compile_graph_ptr_t &graph, const std::string &name);
    // Builds the body of the function `gct` into `graph`, whose scope has been entered.
    // ---- Tags (design principles 9.2) -------------------------------------------------------
    // A `#` use written on a function, a type declaration, a field or a block adds facts
    // (camel/core/node_attrs.h): to the declaration it is written on (`on func`, `on type`,
    // `on field`) or to the nodes written below it (`on nodes`: the body of the function, the
    // statements of the block). The uses are on the GCT node (GCT::Tree::tagUsesOf), put there
    // by the GCT builder; they are resolved here, where imports and the module are known.
    struct TagFacts {
        camel::core::attr::AttrSetId declaration = camel::core::attr::kNoAttrs;
        camel::core::attr::AttrSetId nodes       = camel::core::attr::kNoAttrs;
        /// The numeric permissions the permission tags written here grant (design principles
        /// 8.2: a permission is a tag). They go to the node's permission column, never to the
        /// attribute set: one fact, one place.
        camel::core::sem::PermissionMask permissions = 0;
    };
    /// The facts of the tag uses written on `gct`, which is written at `at` (Func, Type or
    /// Nodes). Resolved once per node and remembered. Reports a use that is wrong and throws
    /// BuildAbortException.
    TagFacts tagFactsOf(const GCT::node_ptr_t &gct, camel::core::tag::Position at);
    /// What one namespace-tag scope gives the functions and the types written in it. A tag the
    /// declarations of the block cannot take is reported at the tag.
    struct NamespaceScopeFacts {
        TagFacts func;
        TagFacts type;
    };
    /// Resolves the tag uses of `scope` and records its facts, once.
    void ensureNamespaceScope(const GCT::Tree *tree, uint32_t scope);
    /// Resolves every namespace-tag scope of the module, so a hintless block still reaches its
    /// tag diagnostic.
    void validateNamespaceScopes();
    /// Which declaration kinds of a namespace block a tag use can be applied to.
    void tagUseKinds(
        const GCT::TagUse &use, std::unordered_set<camel::core::tag::TagId> &seen, bool &func,
        bool &type);
    /// Reports a namespace-block tag that no declaration of the block can take, at the tag.
    void reportNamespaceTagNotAtPosition(const GCT::TagUse &use, bool emptyBlock);
    /// The facts of a list of uses (the tags of a block, of a field), each written at `at`.
    /// `positionLabel` names the written position in the error; empty means `at`'s own name.
    TagFacts tagFactsOfList(
        const std::vector<GCT::TagUse> &uses, camel::core::tag::Position at,
        std::string_view positionLabel = {});
    /// Adds the facts of one use, expanding an alias group to its members.
    void addTagFacts(
        const GCT::TagUse &use, camel::core::tag::Position at, TagFacts &facts,
        std::unordered_set<camel::core::tag::TagId> &seen, std::string_view positionLabel = {});
    /// The tag the written name names here: declared by this module, then imported by name or
    /// through a module prefix. nullopt when there is none.
    std::optional<camel::core::tag::TagId> tagNamed(const std::string &written);
    /// The attribute value of the arguments of one use of `decl`; reports an argument that is
    /// not a compile-time value or that the tag cannot carry.
    camel::core::attr::AttrValueId tagValueOf(
        const camel::core::tag::Decl &decl, camel::core::tag::TagId tagId, const GCT::TagUse &use);
    /// The resolved parameter type of tag `tagId` at `index`, stored on the module that declares
    /// the tag and read along this module's declaration, the prelude, or its imports. The written
    /// type is never resolved here. A missing record is a compiler defect and is reported at `at`.
    const camel::core::tag::ParamType *tagParamType(
        const camel::core::tag::Decl &decl, camel::core::tag::TagId tagId, size_t index,
        camel::source::origin_id_t at);
    /// The value of a top-level constant named by a tag argument: this module's own, one its
    /// imports bring, or one the prelude provides. Null when the name is not a constant value.
    data_ptr_t tagTopLevelConstant(const std::string &written);
    /// The `#impl(f)` use written on `gct`, when it has one: the kernel's name as written and
    /// where the tag is. The tag is a declaration fact (`on func`); a use anywhere else is
    /// reported by tagFactsOf like any other misplaced tag.
    struct ImplTag {
        std::string kernel;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };
    std::optional<ImplTag> implTagOf(const GCT::node_ptr_t &gct);
    /// Resolves the `#impl` tags of the module whose declarations were just read (step one):
    /// checks each kernel and records the body graph it stands for, so a direct call of the
    /// function is a call of the kernel (visitDRefNode) while the graph stays the semantic body
    /// (the expansion a consumer uses). The first `from` declarations were resolved before; only
    /// the ones after them are resolved here.
    void resolveImplDeclarations(const GCT::node_ptr_t &root, std::size_t from = 0);
    /// Whether the body-less declaration `kernel` is the same function as `function`, for the
    /// non-generic case where one signature answers for all calls (design principles 8.8).
    static bool sameImplSignature(FunctionType *function, FunctionType *kernel);
    /// Registers the kernel a non-generic `#impl` function runs (design principles 8.8): the
    /// function's graph, the kernel's name and URI, the type arguments of an instance, the
    /// executor rule and the group of the kernel's declaration, and the module that declares it.
    /// A direct call of the function resolves in the kernel's one-rule group instead of the
    /// body. The declaration text and the record's facts both reach the registration here, so a
    /// kernel is recorded in one place (`units.cn.md` 4.1).
    void registerImplKernel(
        const compile_graph_ptr_t &body, const std::string &declaredName,
        const std::string &kernelName, const std::string &uri,
        const camel::core::type::type_vec_t &types,
        const camel::core::type::resolver_ptr_t &executor, const std::string &groupName,
        camel::core::module::module_ptr_t declaringModule);
    /// Declares the kernel of a non-generic `#impl` function of a unit whose declarations the
    /// record states as facts: the record says which rule of the kernel's declaration is the
    /// executor, so the registration takes it as stated and asks no condition (`units.cn.md`
    /// 4.1).
    void declareRecordedImplKernel(const GCT::node_ptr_t &child);
    /// Adopts the executor of the instance `graph` of the generic `#impl` function `tmpl`: the
    /// rule of the kernel's declaration that accepts `funcType`, if any. Chosen here, at
    /// instantiation, because that is when the instance's types are known (rule
    /// impl-kernel-site). An instance no rule accepts has no executor: it runs the body,
    /// which is the semantics, and gives the same result.
    /// `bindings` are the instance's type arguments: a kernel whose type variable only the result
    /// mentions (`T[..]`) is bound by them.
    void adoptImplKernel(
        const generic_template_ptr_t &tmpl, const compile_graph_ptr_t &graph,
        FunctionType *funcType, const camel::core::type::type_bindings_t &bindings = {});
    /// Whether the rule `rule` of a body-less declaration applies to an instance of these types:
    /// the condition the declaration wrote, answered for the instance's types (design principles
    /// 6.4), with the declaration's own type parameters bound by them. True when the rule has no
    /// condition. A condition that cannot be answered from the types alone is reported as the
    /// defect it is (reportWhenProblem).
    bool declaredRuleApplies(
        const camel::core::type::resolver_ptr_t &rule, const std::string &name,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes,
        const camel::core::type::type_vec_t &explicitTypes = {});
    /// What a body-less declaration's `when` says about a call whose arguments have these types
    /// (design principles 6.4). `declaredRuleApplies` answers the same question about an `#impl`
    /// instance, where only "this rule is the executor" and "it is not" exist; selecting among a
    /// call's candidates needs the third answer, because a rule whose condition is false is not
    /// one of the call's overloads at all (the call goes on to the other candidates, and a call
    /// no candidate takes reports the conditions as unmet). A rule with no condition always
    /// applies, and `conditionText`, when asked for, receives the condition as it was written.
    enum class RuleVerdict {
        Applies,        // no condition, or the condition holds for these arguments
        ConditionUnmet, // the signature takes the arguments, the condition does not
        NotThisRule,    // the declaration's own type parameters do not bind to these arguments
    };
    RuleVerdict ruleVerdictForCall(
        const camel::core::type::resolver_ptr_t &rule, const std::string &name,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, std::string *conditionText = nullptr,
        const camel::core::type::type_vec_t &explicitTypes = {});
    /// The two lists the resolver reads besides the argument types, taken for `target`: the
    /// constants among the arguments, and the explicit type arguments the call wrote.
    ///
    /// The with-arguments' constants follow the ordinary ones because an operator's kernel reads
    /// one list (kernelArgumentsOf). Taking the explicit type arguments **empties** the record for
    /// this call node: a call states them once, so the list is consumed here and nowhere else,
    /// which is also why this is asked at the resolution and not before it.
    struct CallResolutionInputs {
        std::vector<camel::core::type::StaticArg> statics;
        camel::core::type::type_vec_t explicitTypes;
    };
    CallResolutionInputs takeCallResolutionInputs(
        node_handle_t target, const std::vector<Argument> &withInputs,
        const std::vector<Argument> &normInputs);
    /// The result an edit block's commit hands back before the fault boundary. A position that
    /// states a function type gives the block its result (design `graph-editing` 2); a position
    /// that holds an unbound type variable states no type, and the block's result is the
    /// function its draft was opened on. `fallback` is that original function type.
    Type *editBlockResultType(Type *fallback) const;
    /// The root of a `:=` write must be a reference. The write is lowered to an edit block whose
    /// head calls `operator edit`; the source's own type is the thing the refusal is about, and it
    /// has to be asked before the operator overload set is even looked at -- otherwise a plain
    /// name's edit call fails as "no candidate applies", which says nothing about the missing box.
    void checkReferenceWriteSource(node_handle_t target, const std::vector<Argument> &normInputs);
    /// The explicit type arguments of `target`, **taken**: the record is emptied
    /// (`takeCallResolutionInputs`).
    camel::core::type::type_vec_t takeExplicitTypesOf(node_handle_t target);

    /// The call of the one rule the resolver selected: its URI, the group's rule identity and the
    /// signature the graph reads are taken from the typed record. This locates that rule in the
    /// group and returns the recorded signature, with a build-time `match type` guard answered by
    /// the build's own evaluators; it asks no resolver and keeps no candidate list.
    std::optional<oper_idx_ptr_t> resolveSelectedOperatorRule(
        const oper_group_ptr_t &ops, const GCT::node_ptr_t &origin,
        const gct::TypedTree::ResolvedOperator &selected);
    /// The rules of a group for a call the checker could not answer with a selected body: a call
    /// the compiler itself makes (`to_range`, the built-in checks) or one whose candidate carries
    /// a type-layer condition the checker leaves Undecided. Only such a call reaches this, because
    /// a call the checker selected, refused for its condition, or called ambiguous is answered by
    /// the record. The group's rules and their conditions are the builder's own reading, kept for
    /// these classes until the type-layer condition reading reaches the checker.
    std::optional<oper_idx_ptr_t> resolveUnrecordedGroupedCall(
        const oper_group_ptr_t &ops, const camel::core::type::type_vec_t &explicitTypes,
        Type *expectedResult, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes,
        camel::core::type::static_args_t normStatics,
        std::vector<std::pair<std::string, std::string>> &unmet,
        std::vector<std::string> *ambiguous, const std::vector<Argument> *withInputs,
        const GCT::node_ptr_t &origin);
    /// The `with` types of a call as one declared rule reads them: the ones written, and the type
    /// of the default the declaration registers for every parameter the call leaves out. Nothing
    /// when the declaration has no default for such a parameter (completeWithFor says the same of
    /// the arguments). `declaration` is the rule's declaration signature, the key its defaults are
    /// kept under.
    std::optional<camel::core::type::type_vec_t> withTypesCompletedFor(
        FunctionType *declaration, const camel::core::type::type_vec_t &withTypes,
        const std::vector<Argument> *withInputs) const;
    /// The type variable `ops` leaves without a type for these arguments, or an empty string when
    /// none is: an argument that states no element type (`[]`) cannot fix the variable of the
    /// parameter it stands at, so the call has a type argument nobody can infer (design
    /// principles 7.1, 7.2). Asked where a call reaches no candidate at all, to report it as that
    /// rather than as a mismatch of types.
    std::string unstatedBindingForCall(
        const oper_group_ptr_t &ops, const camel::core::type::type_vec_t &explicitTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The kernel of `graphs` when they are exactly the one `#impl` body: what a call of the
    /// function is, instead of a call of the body (design principles 8.8).
    std::optional<ImplKernel> implKernelOf(const graph_set_ptr_t &graphs) const;
    /// The kernel of the one graph `graph`, when it is an `#impl` body an executor was found
    /// for (a generic function's instance, adoptImplKernel).
    std::optional<ImplKernel> implKernelOfGraph(const compile_graph_ptr_t &graph) const;
    /// The kernel whose group is `ops`, when that group is an `#impl` function's: a call that
    /// resolves in the group reaches the kernel, and what the declaration grants is read from the
    /// record here (design principles 8.8).
    std::optional<ImplKernel> implKernelOfGroup(const oper_group_ptr_t &ops) const;
    /// Refuses `gct`, a call of `kernel`, when the kernel's declaration grants `nondeterministic`
    /// and the code the call is written in does not (design principles 8.8, contract 6): the tag
    /// grants to the code it marks (7.5). One question, asked wherever a call is bound to a
    /// kernel, so a generic instance and a non-generic function's direct call -- the same use of
    /// the permission -- are judged the same way. Does nothing inside an `#impl` body, whose calls
    /// stay calls of the semantic graph.
    void checkNondeterministicImplementation(const ImplKernel &kernel, const GCT::node_ptr_t &gct);
    /// The name the function of the `#impl` kernel group `ops` is declared under, or an empty
    /// string when `ops` is not such a group: what a message about a call that resolves in the
    /// kernel says, in place of the kernel's own name (design principles 8.8).
    std::string declaredNameOfKernelGroup(const oper_group_ptr_t &ops) const;
    /// How a message names the callee behind the operator `uri`: the name its function is
    /// declared under when the operator is an `#impl` kernel, the operator's own `<uri>`
    /// otherwise. The one place a message names a callee, so the hint of the call form and the
    /// list of overloads cannot disagree about it.
    std::string calleeNameForMessage(const std::string &uri) const;
    /// Whether the graph being built is an `#impl` body or nested in one (a lambda in the
    /// body). A call written there stays a call of the function's semantic graph, so that the
    /// body the expansion reads is the body without the tag; the kernel is for callers.
    bool insideImplBody() const;
    /// The tags written on the fields of the type declaration `decl` (its GCT node), recorded
    /// in the module with the declaration.
    void recordFieldTags(const GCT::node_ptr_t &decl);
    /// The facts of each tagged namespace block, by its tree and the id its tag uses carry;
    /// computed once. The id is unique only within one module's tree.
    /// The graph a `func`-valued tag argument names (design principles 9.2): a function of this
    /// block or module, a decorated function, or one an import brings. nullopt when the name
    /// does not name exactly one function (overloads, an operator group, a value, a name that is
    /// not declared).
    std::optional<compile_graph_ptr_t> functionGraphNamed(const std::string &written);
    /// Makes the graphs the declaration facts `set` name (a tag with a `func` parameter) rule
    /// references of `graph` (kGraphRefRule): the tag's fact is a graph reference, and the graph
    /// must be part of the program so that the tag's reader finds it in the frozen graph. The
    /// compile graph holds the rule target by value; the entry program's encode writes a rule
    /// argument the environment tables name by that key (`Program::ruleGraphs` resolves it), and
    /// the fact keeps the graph id, which the program the reading runs in pins to the same number.
    void attachRuleGraphs(const compile_graph_ptr_t &graph, camel::core::attr::AttrSetId set);
    /// The graphs named by `func`-valued tag arguments, by GraphId: attachRuleGraphs needs the
    /// graph, and the attribute value only keeps the id.

    /// `written` is the signature as the source wrote it, before a lambda's unwritten parameters
    /// were filled and its rest parameter expanded; it is where a rest parameter's own name and
    /// position are read from, since `funcType` holds the expanded parameters (`xs_0`, `xs_1`, ...)
    /// and no longer the one name the body writes. Null where the caller has none (a generic
    /// instance's own body), which only means no rest parameter can be expanded there.
    /// `bodyConstas` are the `constas` values the body reads as compile-time names, which are the
    /// body's own: a generic instance passes the values its instance was made with.
    ///
    /// A body written inside the body being built (a lambda, a function or a block declared in
    /// it) reads the enclosing body's compile-time names by where it is written -- the `n` of an
    /// enclosing `static for` round and the value of an enclosing `constas` parameter -- and a
    /// declaration it writes itself of a name stands over them (statements.cn.md:42, design
    /// principles 7.4). Whether it is written there is asked of where the declaration stands
    /// (`Builder::writtenInOpenBody`, from `GCT::Tree::enclosingFunctionOf`), the same judgment
    /// the type checker makes: the entry the body was reached by -- `visitFuncNode` building a
    /// declaration on demand, an instance, a rest expansion -- does not decide it, so a body
    /// reached from elsewhere reads only its own values.
    void buildFuncBody(
        const GCT::node_ptr_t &gct, const compile_graph_ptr_t &graph, FunctionType *funcType,
        const std::string &name, const TagFacts &bodyTags,
        const ConstasValues *bodyConstas                                 = nullptr,
        const std::vector<GenericValueParameter> *genericValueParameters = nullptr);

    /// Evaluates a declaration's `when` condition at one instantiation. `signature` is the
    /// declaration's signature with the instance's types bound, so the `with` parameter names
    /// are known; `bindings` substitutes the declaration's type variables in the condition's
    /// type arguments. `withValues` holds the call's `with` arguments that are compile-time
    /// constants, by parameter name. The condition is a bool expression over the compiler's
    /// type queries (`is_numeric`, `is_integer`, `is_float`, `is_ordered`, `is_function`,
    /// `is_string`, `is_bool`), `!`, `&&`, `||` and parentheses.
    /// A condition belongs to the declaration that writes it, and is answered in that module
    /// even when another one selects the declaration: `declaring` is the generic template, and
    /// `contextUnit` the module of a function that is not generic. Names are resolved there,
    /// as a call in the declaration's body would be.
    WhenResult evaluateWhenCondition(
        const GCT::node_ptr_t &condition, FunctionType *signature,
        const camel::core::type::type_bindings_t &bindings,
        const std::unordered_map<std::string, data_ptr_t> &withValues,
        const generic_template_ptr_t &declaring = nullptr, const ModuleUnit *contextUnit = nullptr);
    /// The guard of a `match type` case (`case p when c => ...`), read in the module that writes
    /// it. A guard has no signature of its own -- it is not a declaration, it is an expression of
    /// a case -- so it is read with nothing but the type arguments of the instance and the names
    /// the case's pattern bound. This is also what `typeCaseGuardEvaluator` calls: the type layer
    /// asks for the answer while it selects a case, and this reads the Camel predicate that
    /// answers it (design principles 7.5).
    WhenResult evaluateCaseGuard(
        const camel::core::type::TypeCaseGuard &guard,
        const camel::core::type::type_bindings_t &bindings);
    /// The guard a case writes, read where it is written: `moduleContext` is the module's own
    /// pointer (the compiler's, held opaquely in the guard) or null for a case of a value-level
    /// `match type`, whose guard is read where the match is. What the predicate may ask about is
    /// `bindings`: the type arguments of the instance and the names the case's pattern bound.
    WhenResult evaluateGuardNode(
        const GCT::Node *condition, const void *moduleContext,
        const camel::core::type::type_bindings_t &bindings);
    /// The answer of a case's guard for the type layer: true, false, or nothing when the predicate
    /// could not be settled. Installed for as long as this build compiles (GuardScope).
    std::optional<bool> caseGuardAnswer(
        const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard,
        camel::core::type::Type *subject, const camel::core::type::type_bindings_t &bindings) const;
    /// Whether the declaration of `type` carries the tag `tagId`: the fact is written where the
    /// type is declared, so a type declared in another module answers in that module's facts. A
    /// type with no declaration -- a builtin scalar, a tuple, an array -- carries no tag.
    bool typeCarriesTag(camel::core::type::Type *type, camel::core::tag::TagId tagId) const;
    /// The answer of a tag pattern for the type layer: true, false, or nothing when this build
    /// cannot say (a name it cannot resolve). Installed for as long as this build compiles
    /// (TagScope). The subject arrives substituted and with no type variable in it, so no bindings
    /// come with it (typevar.h `TypeCaseTagEvaluator`).
    std::optional<bool> caseTagAnswer(const std::string &tag, camel::core::type::Type *subject);
    /// Makes this builder the one the type layer asks whether a type carries a tag, and puts the
    /// previous one back when it goes out of scope. Beside GuardScope and for the same reason: the
    /// type layer selects a `match type` case with no builder in hand.
    class TagScope {
      public:
        explicit TagScope(Builder &self) : previous_(camel::core::type::typeCaseTagEvaluator()) {
            camel::core::type::typeCaseTagEvaluator() =
                [&self](const std::string &tag, camel::core::type::Type *subject) {
                    return self.caseTagAnswer(tag, subject);
                };
        }
        ~TagScope() { camel::core::type::typeCaseTagEvaluator() = previous_; }
        TagScope(const TagScope &)            = delete;
        TagScope &operator=(const TagScope &) = delete;

      private:
        camel::core::type::TypeCaseTagEvaluator previous_;
    };
    /// Makes this builder the one the type layer asks for case guards, and puts the previous one
    /// back when it goes out of scope. Nested builds (a predicate's instance inside the selection
    /// that asks for it) each answer for themselves.
    class GuardScope {
      public:
        explicit GuardScope(Builder &self)
            : previous_(camel::core::type::typeCaseGuardEvaluator()) {
            // The type layer selects a `match type` case deep inside `substituteTypeVars`, with no
            // builder in hand; this makes `self` the one it asks, and the case's own guard says
            // which module reads it (evaluateCaseGuard).
            camel::core::type::typeCaseGuardEvaluator() =
                [&self](
                    const std::shared_ptr<const camel::core::type::TypeCaseGuard> &guard,
                    camel::core::type::Type *subject,
                    const camel::core::type::type_bindings_t &bindings) {
                    return self.caseGuardAnswer(guard, subject, bindings);
                };
        }
        ~GuardScope() { camel::core::type::typeCaseGuardEvaluator() = previous_; }
        GuardScope(const GuardScope &)            = delete;
        GuardScope &operator=(const GuardScope &) = delete;

      private:
        camel::core::type::TypeCaseGuardEvaluator previous_;
    };
    /// The one line a reading of the counts reads: how many predicates ran for a guard, how many
    /// guard questions were answered from the cache, and how many distinct (function, type
    /// arguments) pairs those questions were about.
    void logPredicateCounts();
    /// Switches the builder to the module a condition is written in for as long as it lives:
    /// the search for a predicate is the declaration's, wherever the selection happens.
    class ConditionContext;
    /// The template a condition's call names where the declaration is written: the module's
    /// own generic functions first, then those its imports bring by name or through a module
    /// prefix, then the prelude. `problem` is set when the name exists but cannot be called at
    /// compile time (imported and not a generic function, or two imports that both bring it).
    /// nullopt with `problem` still NotEvaluable when the name is not found by those layers.
    /// `allTemplates` hands back every generic form of the name the layer resolves (`map` has
    /// three), for a call folded into a value; a condition's predicate takes the one it names.
    /// `held` says a layer above the prelude held the name even when it gave no generic.
    std::optional<generic_ref_t> whenPredicateNamed(
        const std::string &written, const GCT::node_ptr_t &at, WhenResult &problem,
        bool allTemplates = false, bool *held = nullptr);
    // ---- evaluateWhenCondition, in the steps it is made of ----
    /// What a condition is read against: the declaration's signature, the bindings of its type
    /// variables and the `with` values the call gave.
    struct WhenFrame {
        FunctionType *signature;
        const camel::core::type::type_bindings_t &bindings;
        const std::unordered_map<std::string, data_ptr_t> &withValues;
    };
    WhenResult whenOf(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `&&`, `||` and a conditional expression.
    WhenResult whenOfBranch(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `..pred::<A>()`: the condition holds for every member of the pack `A` is bound to (and of
    /// the other packs the frame binds, which must have the same length).
    WhenResult whenOfEvery(const WhenFrame &frame, const GCT::node_ptr_t &node);
    WhenResult whenOfCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// `p::<T>(...)`: a predicate of the library, resolved where the declaration is written.
    WhenResult whenOfPredicateCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// The answer of one chosen predicate: its instance's graph, or its body read over constants.
    WhenResult whenOfPredicateInstance(
        const generic_template_ptr_t &tmpl, const camel::core::type::type_bindings_t &callBindings,
        const std::vector<data_ptr_t> &valueArguments, const GCT::node_ptr_t &callee,
        const std::string &written);
    /// `!`, `&&`, `||` and an ordinary function of constants.
    WhenResult whenOfOperatorCall(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// A `with` parameter used as a bool.
    WhenResult whenOfParameter(const WhenFrame &frame, const GCT::node_ptr_t &node);
    /// The declaration of an overloaded predicate a call means, by its type arguments and the
    /// values it passes. `fitting` is how many declarations fit: none or several give nullptr.
    generic_template_ptr_t pickPredicateOverload(
        const generic_ref_t &named, const std::vector<camel::core::type::Type *> &typeArguments,
        const std::vector<data_ptr_t> &valueArguments, size_t &fitting);
    /// Whether two selective imports bring a predicate of the name, in which case `problem`
    /// says so and neither is chosen.
    bool whenPredicateAmbiguous(const std::string &written, WhenResult &problem);
    /// The module that declares a predicate called `written` when this module does not import
    /// it, for the "not imported" report; empty when no loaded module declares it.
    std::string whenPredicateElsewhere(const std::string &written) const;
    /// The module of a top-level function or of an instance of one, by its graph.
    const ModuleUnit *unitOfFunction(const compile_graph_ptr_t &graph) const;
    /// Reports why a condition is not applicable at `origin`, for the declaration named `name`.
    /// Never returns: every outcome except Holds is a diagnostic.
    [[noreturn]] void reportWhenProblem(
        const WhenResult &result, const std::string &name, const GCT::node_ptr_t &origin);
    /// The same report from a condition node the record carries as a plain pointer (the checker
    /// read the condition and stored its node in the call's record).
    [[noreturn]] void
    reportWhenProblemAt(const WhenResult &result, const std::string &name, const GCT::Node *origin);
    /// The predicate a case guard is waiting for, when one could not be settled: reported in
    /// place of "no case selects the type", which would be a wrong reason (the type may well be
    /// one the case's pattern reaches).
    mutable std::optional<WhenResult> pendingCaseGuardProblem_;
    /// The predicates already answered, by the function and the type arguments it was given, and
    /// the two counts the reading takes (predicateRuns, predicateCacheHits).
    /// The same counts for the questions a `match type` case guard asks, and only those: the whole
    /// library's declarations are checked while a program is built, so the totals are a reading of
    /// the build rather than of the guards. A question is answered once however many cases ask it,
    /// and the reading says so in its own terms (`logPredicateCounts`).
    /// How deep the condition of a `when`, or the predicate of a case, is being read: the
    /// outermost call is the one the guard asked, and the conditions a predicate's own body
    /// reaches on the way are the build's, not the guard's.
    mutable int predicateCallDepth_ = 0;
    mutable int guardAskDepth_      = 0;
    /// The `constas` values of the instance being built, by parameter name, while the type of a
    /// declaration that waits for one of them is computed: a case guard reads one as a name
    /// (`case _ when has_aux => ...`) exactly as a `when` condition reads a `with` value, and the
    /// answers are the values the call bound (design principles 7.4, 7.5). Empty away from such a
    /// computation, and each resolution puts back what was there before it.
    std::unordered_map<std::string, data_ptr_t> guardValueBindings_;
    /// Sets `guardValueBindings_` for as long as it lives (see `resolveConstasValueApplications`).
    class GuardValueScope {
      public:
        GuardValueScope(Builder &self, std::unordered_map<std::string, data_ptr_t> values)
            : self_(self), saved_(std::move(self.guardValueBindings_)) {
            self_.guardValueBindings_ = std::move(values);
        }
        ~GuardValueScope() { self_.guardValueBindings_ = std::move(saved_); }
        GuardValueScope(const GuardValueScope &)            = delete;
        GuardValueScope &operator=(const GuardValueScope &) = delete;

      private:
        Builder &self_;
        std::unordered_map<std::string, data_ptr_t> saved_;
    };
    /// The type a declaration's result waits for a call to compute: `type` with the `constas`
    /// parameters `constas` binds put in place of their names, and the applications computed then
    /// (`substituteTypeValues`). A case guard the application reads answers from the bound values
    /// while it runs (GuardValueScope), because that is the build that can read a Camel predicate.
    /// Returns `type` itself when nothing in it waited for a value.
    Type *resolveConstasValueApplications(
        Type *type, const ConstasValues &constas, const GCT::node_ptr_t &at);
    /// What a call's `constas` values are to the type layer: a number is the extent its name stands
    /// for, a bool is what a case's guard asks about. `forGuards`, when given, receives the data of
    /// the values a guard can read, beside the values themselves.
    std::map<std::string, camel::core::type::TypeValue> constasValueBindings(
        const ConstasValues &constas,
        std::unordered_map<std::string, data_ptr_t> *forGuards = nullptr) const;
    /// The graphs whose declaration has a `when` condition, with its source text.

    // ---- A call of a pure function with constant arguments is that constant ----
    // The same evaluator a `when` condition uses reads the call's body; a call in a place that
    // needs a compile-time constant is a diagnostic when it does not reduce to one.

    /// Why a call in a constant position did not become one. `NotAProgramCall` is not a
    /// refusal: the call is not one this evaluation knows (a function value, an operator, a
    /// name with several candidates), so the ordinary build decides and its diagnostics apply.
    enum class FoldRefusal {
        None,
        NotAProgramCall,
        ArgumentNotConstant,
        HasEffects,
        TooDeep,
        ResultNotConstantKind,
        NotEvaluable,
        TooManyRounds,
    };
    struct FoldedCall {
        FoldRefusal refusal = FoldRefusal::NotAProgramCall;
        data_ptr_t data;
        /// The call as written (`first_field`), for a diagnostic.
        std::string call;
        std::string reason;
        /// Set when refusal is TooManyRounds: the rounds the loop needs and the limit in effect.
        size_t rounds = 0;
        size_t limit  = 0;
    };
    /// How a failure of the one evaluator is told to the caller of a fold: a call whose body
    /// reads a name the build does not know is, in a fold that reads names in the declaring
    /// module's scope, a call with an argument the build does not know; the other folds keep the
    /// older reading, where such a body is one they leave to the ordinary build.
    static FoldRefusal refusalOf(const const_eval::EvalFailure &failure, bool lexicalScope);
    /// Where a build-time evaluation reads the names it meets: no names, the declaring module's
    /// top-level constants, the call site's known values, the local constants of an extent, or
    /// the names a static access key reads (the round and field names of an expansion plus those
    /// of the call site).
    enum class EvalNameSource {
        None,
        Declaring,
        Caller,
        Extent,
        Key,
    };
    class EvalView;
    /// Evaluates `call` as a constant when it is a call of a pure function whose arguments are
    /// constants. A composite result (a tuple or struct of constants) is read when
    /// `allowComposite` says the position takes one. `dataNames` answers the names the body
    /// reads; `argumentNames`, when given, answers the arguments the call writes (a value the
    /// build knows where the call stands, which the body's own scope does not hold); `lexicalScope`
    /// reads the body's names in the module that declared the function it belongs to. A marked
    /// `static` step (`staticStep`) is computed even when its operands hold no call of their own:
    /// an operator the call selected is computed by its kernel over the constants the step is
    /// given.
    FoldedCall foldConstantCall(
        const GCT::node_ptr_t &call, bool allowComposite = false,
        EvalNameSource dataNames = EvalNameSource::None, bool lexicalScope = false,
        EvalNameSource argumentNames = EvalNameSource::None, bool staticStep = false);
    /// The body an evaluation runs for a selection: the record's own checked body when it is a
    /// function with a body, else -- for a declaration the module cache declared from facts, whose
    /// function node in the unit's tree has no body -- the body read from the unit's own source,
    /// parsed and checked the way the module cache reads a row it left to the text, once per
    /// declaration. Null when the selection legitimately has no body here (a native function, an
    /// operator rule), when the declaration is not a top-level function the cache declared from
    /// facts, or when the source does not read back. The declaration's identity (its module, its
    /// ordinal, its node) is left as it is: the graph the unit's body mapped to it is not touched.
    const GCT::Node *evaluatedBodyOf(const GCT::TypedTree::ResolutionRecord &resolution);
    /// The body one of a unit's fact rows writes in the unit's source: the declaration text the
    /// row's span names, parsed into a tree of its own, checked on diagnostics of its own and kept
    /// with the unit's evaluation store. `what` names the reading in the phase counters and in
    /// the log: an evaluation's read or a rule condition's. Null when the text does not read back.
    GCT::node_ptr_t sourceBodyAtRow(
        ModuleUnit &unit, std::size_t rowIndex, const std::string &functionName, const char *what);
    /// The body a function's declaration writes in the unit's own source: the declaration's row,
    /// read as a row the cache left to its text, parsed, checked on diagnostics of its own and
    /// kept with the unit's evaluation store. The declaration's row is the one the declaration
    /// stands at; the facts tree of a unit the cache served has the row cells beside it. Null
    /// when the unit holds no such row or the text does not read back.
    GCT::node_ptr_t bodyFromSourceForDiagnostic(const TopLevelDeclaration &declaration);
    /// A function a rule's condition calls whose unit the cache served: the declaration graph the
    /// hit left without a body is answered with a body built from the function's declaration in
    /// its source, so that the report reads the write, the function it is in and its position as
    /// the cold compile reads them. The graph is a draft of its own: the hit's declaration graph
    /// stays without a body, and neither the unit's scopes nor its declarations take the draft.
    /// Null when the body cannot be read or built; the report then keeps the call node.
    compile_graph_ptr_t conditionCalleeBody(const compile_graph_ptr_t &placeholder);
    /// Builds the source body of one declaration the cache served into a draft of its own, named
    /// after the declaration's graph: the reading `conditionCalleeBody` makes once per callee.
    compile_graph_ptr_t
    buildConditionCalleeBody(const TopLevelDeclaration &declaration, const GCT::node_ptr_t &body);
    /// The drafts `conditionCalleeBody` made, by the placeholder they answer: a body read from
    /// source is one per callee for the program, as a cold body is.
    std::unordered_map<const void *, compile_graph_ptr_t> conditionCalleeBodies_;
    /// Settles a call the program marked `static` while the graph is built. A pure call whose
    /// arguments are all compile-time constants becomes a constant node; a call that keeps an
    /// effect, or has an argument the build does not know, keeps its ordinary build (the
    /// unknown part stays code). A marked step that cannot be done where every argument is
    /// known is reported as a compile-time error instead of staying a run-time call (design
    /// principles 9.7).
    node_handle_t foldStaticCall(const GCT::node_ptr_t &call);
    /// Computes one ordinary call inside the body of a `static` call being expanded, when every
    /// argument is a value the build knows and the call is one the one evaluator reads (a
    /// built-in operator, a declaration). A computation whose value the build cannot produce is
    /// reported where the marked call stands; a call that keeps an effect, or has an argument the
    /// build does not know, stays the code it was written as. Outside an expansion it is not
    /// called.
    node_handle_t foldKnownCallInStaticExpansion(const GCT::node_ptr_t &call, Type *expected);
    /// The view and scope of this builder's state for one evaluation, and the value of an
    /// expression the compiler can compute at build time. Throws when the expression has no
    /// compile-time value.
    const_eval::ConstEvalScope
    scopeFor(EvalNameSource names, const camel::core::type::ExtentValues *extent = nullptr);
    data_ptr_t compileTimeExpression(
        const GCT::node_ptr_t &expression, bool allowComposite = false,
        EvalNameSource dataNames                      = EvalNameSource::None,
        const camel::core::type::ExtentValues *extent = nullptr);
    /// The value of a tag argument written as an expression: the closed set of compile-time
    /// values (a struct or a tuple included) plus the top-level constants a tag argument may
    /// name. Null when the expression is not such a value.
    data_ptr_t tagArgumentConstant(const GCT::node_ptr_t &expression);
    /// The value of a call written in an extent (`conv_out(n, k, s, p)`) with the names it reads
    /// bound to `values`: the call is run at build time like any folded call. Nothing when the
    /// build-time evaluation refuses it.
    std::optional<int64_t>
    foldExtentCall(const GCT::node_ptr_t &call, const camel::core::type::ExtentValues &values);
    /// Reports a refusal at `origin`, naming `folded.call`. Never returns.
    [[noreturn]] void reportFoldRefusal(const FoldedCall &folded, const GCT::node_ptr_t &origin);

    std::optional<node_handle_t> nodeAt(const std::string &name) {
        EXEC_WHEN_DEBUG({
            std::stringstream ss;
            nodeScope_->dump(
                ss,
                [this](std::ostream &os, const std::string &key, const node_handle_t &value) {
                    os << "[" << key << "] ";
                    if (value == nullptr) {
                        os << "<invalid>";
                        return;
                    }
                    auto *graph = DraftGraphBuilder::fromRef(value, draftOwners());
                    os << (graph ? graph->name() : std::string{"<detached>"}) << "#" << value.id;
                });
            CAMEL_LOG_DEBUG_S("GIR Builder", "Accessing node '{}' from scope {}", name, ss.str());
        });
        auto found = nodeScope_->get(name);
        // A value of the top level written further down, or in a module not yet built: built
        // now (the top level does not depend on the order it is written in). Whether the name
        // is a value of the module's top level is the name table's answer; the scope holds the
        // node once it is built.
        const camel::compile::name::ModuleNames *names = currentNames();
        if (!found.has_value() && (names == nullptr || names->hasValue(name)) &&
            buildTopLevelValueNamed(name)) {
            found = nodeScope_->get(name);
        }
        if (found.has_value()) {
            found = canonicalTopNode(*found);
        }
        return found;
    }
    std::optional<graph_set_ptr_t> graphsAt(const std::string &name) {
        EXEC_WHEN_DEBUG({
            std::stringstream ss;
            graphScope_->dump(
                ss,
                [&](std::ostream &os,
                    const std::string &key,
                    const std::shared_ptr<graph_vec_t> &value) {
                    os << "[" << key << "]";
                    for (const auto &graph : *value) {
                        os << " " << (graph ? graph->name() : std::string{"<null>"});
                    }
                });
            CAMEL_LOG_DEBUG_S("GIR Builder", "Accessing graph '{}' from scope {}", name, ss.str());
        });
        // The scope holds the graphs; whether a name is a function of the module's top level
        // (or of a block inside the body) is the name table's answer.
        if (!functionNameVisible(name)) {
            return std::nullopt;
        }
        return graphScope_->get(name);
    }
    std::optional<compile_graph_ptr_t> decoratedGraphAt(const std::string &name) {
        if (!decoratedNameVisible(name)) {
            return std::nullopt;
        }
        return decoratedScope_ ? decoratedScope_->get(name) : std::nullopt;
    }

    bool insertNode(const std::string &name, node_handle_t node);
    bool insertGraph(const std::string &name, const compile_graph_ptr_t &graph);
    bool insertDecoratedGraph(const std::string &name, const compile_graph_ptr_t &graph);

    // Enters the scope of the function `name` whose declared type is the object `funcType`,
    // creating its graph the first time. Functions of one name in one block are overloads;
    // the declared type object identifies which one is meant. `parameterOrigins` are the
    // positions the parameters are written at, `with` ones first, by slot: the ports of the new
    // graph carry them.
    /// Registers every ordinary function of the block by name, so that a template's parameter
    /// defaults -- a compile-time constant expression read where the declaration is written --
    /// see the functions the block declares, as a body of the block sees them (design
    /// principles 6.4, 7.4). The graph is the one the declaration itself makes: `enterScope`
    /// looks it up by name and type before it makes one, so the later walk reuses it. The block's
    /// first `from` declarations were registered before; only the ones after them are here.
    void registerOrdinaryFunctionGraphs(const GCT::node_ptr_t &exec, std::size_t from = 0);
    compile_graph_ptr_t enterScope(
        FunctionType *funcType, const std::string &name = "",
        const std::vector<camel::source::origin_id_t> &parameterOrigins = {});
    // A second function of this name with the same parameter types in the same block, or an
    // ordinary declaration under a generic function of the name (`plain`): reports
    // Redeclaration at `gct` and abandons the declaration.
    void rejectRedeclaredFunction(
        const std::string &name, FunctionType *funcType, const GCT::node_ptr_t &gct,
        bool plain = false);
    // The declared types of the functions rejected so (the forward declaration reports, the
    // definition that follows is skipped quietly).
    void leaveScope();

    // Reports a name imported from two modules with the same signature (ImportNameConflict).
    void reportImportNameConflicts();
    // A use of the function `graph` in the current graph: its function value
    // (`callableAsResult`), or a direct call of it (`directCall`: a FUNC node). A direct call hands
    // the values of the graph's capture ports as With inputs after its declared `with` arguments;
    // the value is their BIND (a static function constant when the graph captures nothing).
    node_handle_t
    createFuncDataNode(const compile_graph_ptr_t &graph, bool callableAsResult, bool directCall);
    // The two nodes a function value of `graph` is: the static function constant (`owner` holds
    // it), and the BIND node closed over the captures `graph` has now, in the order of its capture
    // ports. The constant carries the graph alone; whether the encoded value is written by name
    // (the environment tables name the graph: a top-level function or generic instance) or by
    // value (a lambda, a nested graph, a transform's graph) is the encoder's to say, from the
    // program's final environment rows (graph_encode.cpp, `functionValueName`).
    node_handle_t
    staticFunctionValue(const compile_graph_ptr_t &owner, const compile_graph_ptr_t &graph);
    node_handle_t
    bindFunctionValue(const compile_graph_ptr_t &owner, const compile_graph_ptr_t &graph);
    // The FUNC node of a direct call of `callee` in the current graph: its type is the value
    // the call hands on, the callee's lowered exit.
    node_handle_t addCallNodeOf(const compile_graph_ptr_t &callee);
    // The type a call of `callee` hands on: its declared exit, with the returned stream's own
    // terminal when the declaration left the terminal out. `terminalSealed` says the declaration
    // is the boundary, so a terminal read through the call's result is refused.
    Type *callExitTypeOf(const compile_graph_ptr_t &callee, bool &terminalSealed);
    // The one place a CALL node is constructed: every construction site in the builder comes
    // through here and passes, as `exitType`, the type the call hands on exactly as that site
    // states it today -- the declared exit type at five of them, `pullType` (itself the exit type
    // of the step it calls) at the loop's pull. Unifying the construction is what gives a later
    // rule one place to stand; which of those answers a site asks for is a different change and
    // this one does not make it. The derivation the rule will ask for (`graphExitTypeOf`) is not
    // taken here: it answers a tuple for a signature that states a `var` parameter, while a call
    // still hands a bare value, so taking it at all five sites would break cases. The FUNC node of
    // a direct call is the other half and is already one place: `addCallNodeOf` above.
    node_handle_t addCallSite(const compile_graph_ptr_t &graph, Type *exitType);
    // The value node of a visited expression: a node as is, or a function literal (a graph) as
    // its callable function value.
    node_handle_t valueNodeOf(const std::any &res);
    // The value node of a call or with-argument: also lowers functions named as values.
    node_handle_t argumentNodeOf(const std::any &res, const GCT::node_ptr_t &origin);
    // `node` when it is a value; when it is the name of exactly one function (a DREF node),
    // that function's value. A name that stands for an operator or for several overloads has
    // no single value and is returned as it is.
    node_handle_t functionValueOf(node_handle_t node, const GCT::node_ptr_t &origin);
    // The value of the element `name` of the composite literal `literal`: a bound value, or
    // the value of the function of that name. With `keepGenericValue`, a generic function value
    // stays the template it is, with its type parameters open: an array literal whose elements
    // are generic function values is a container of templates, not an array of values (design
    // principles 7.5; generics 5.4).
    node_handle_t elementNodeOf(
        const std::string &name, const GCT::node_ptr_t &literal, bool keepGenericValue = false);
    /// The tags written on field `index` of the struct type `subject`, as a compile-time struct:
    /// the third thing the element of `fields T` gives, bound to the third name of `(n, F, tags)`.
    /// One field per tag, named by the tag (`width`), whose value is the record of that tag's
    /// arguments, one field per declared parameter (`{ width: { w: 8 } }` for `#width(8)`); a tag
    /// with no arguments is the empty record, and so is a field with no tags at all. Empty for a
    /// type that is not a named struct and for a type declared by another module (the facts of a
    /// field live in the module that declares the type).
    /// `head` is the `static` node the tags are read at: two tags of the field that are written
    /// with the same name, and an argument the reading cannot give as a value, are reported there.
    node_handle_t staticFieldTagsNode(
        Type *subject, size_t index, const GCT::node_ptr_t &where, const GCT::node_ptr_t &head);
    /// The record of a tag's arguments: one field per argument, named by the parameter it was
    /// written for (`w` for `#width(8)` under `tag width(w: int)`). A tag with no arguments is the
    /// empty record; several arguments were kept as a tuple and are separated here. `qualified` is
    /// the tag's qualified name, for a report that has no declaration to read.
    data_ptr_t tagArgumentsRecord(
        const camel::core::tag::Decl *decl, camel::core::tag::TagId tagId,
        const std::string &qualified, camel::core::attr::AttrValueId id,
        const GCT::node_ptr_t &head);
    /// One argument of a tag as the compile-time value the program reads it as: the type the tag's
    /// declaration gives that parameter decides the kind, never the kind the fact is stored as
    /// (`#width(true)` under `w: bool` reads back as a `bool`, not as the 1 the fact holds, and a
    /// real under `f32` as an `f32`). A parameter declared `func` has no value the compiler can
    /// give here yet: its fact is a graph reference, an internal number, so the reading is refused
    /// at `head` instead of giving that number as a string.
    data_ptr_t tagArgumentValue(
        const camel::core::tag::Decl *decl, camel::core::tag::TagId tagId,
        const std::string &qualified, size_t index, camel::core::attr::AttrValueId id,
        const GCT::node_ptr_t &head);
    // functionValueOf, and FunctionNameAsValue when `name` has no single function value. A
    // generic function value is kept open with `keepGenericValue` (see elementNodeOf).
    node_handle_t namedValueOf(
        node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin,
        bool keepGenericValue = false);
    // The node that stands where a value was dropped -- the tail of a block in a position whose
    // value nothing takes: a `: void` body's or arm's tail (`acceptsAsResult`), a statement whose
    // value the block drops (`{ len };` in a `sync` block, or in any block). A name there is not
    // used as a value and produces no node, so the null constant -- what a void graph exits at --
    // stands in its place. One rule, one function: every such position calls this.
    node_handle_t droppedValueAt(const GCT::node_ptr_t &last);
    // Reports FunctionNameAsValue at `origin` when `node` is still such a name (`name`) in
    // a place that needs a value.
    void rejectNameWithoutValue(
        node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin);
    // A function with the parameters of the operator `op` that calls it: what a library
    // operator named as a value (`xs->map<trim>`) stands for. Null when the operator has no
    // such function (it changes an argument in place).
    compile_graph_ptr_t
    operatorValueGraphOf(const oper_idx_ptr_t &op, const GCT::node_ptr_t &origin);
    /// A function of no parameters that gives `answer`: what a name whose call is already its own
    /// answer deserves when it is used as a value. Its body is the value itself -- there is no
    /// operator to call and no argument to read (`FuncTypeResolver::valueFromTypeArgs`).
    compile_graph_ptr_t
    answerValueGraphOf(Type *answerType, slot_t answer, const GCT::node_ptr_t &origin);
    /// The answer of a call that is a fact of the type arguments it names and of nothing a run
    /// reads, together with the type that answer has: the rule says both itself
    /// (`FuncTypeResolver::valueFromTypeArgs`, `FuncTypeResolver::resolveForCall`), and nothing
    /// here knows which rule it is.
    ///
    /// This is the whole of the rule, and it is asked by the three places a name of such a builtin
    /// can stand in: the call (`visitLinkNode`), the name of a position that states a function
    /// type (`overloadValueFor`) and the name of a position that states none
    /// (`functionValueOf`). Each of them builds what its position needs from the answer -- the
    /// call a constant node, a name a function of no parameters that gives it
    /// (`answerValueGraphOf`) -- so a second builtin whose value is a fact of its type arguments
    /// adds its own declaration and no branch here or there. `ruleUri` selects among the rules of
    /// `ops` where the call is already resolved to one ("" asks every rule in turn); `knownType`,
    /// when given, is the result type that resolution already answered.
    struct SettledAnswer {
        slot_t value;
        Type *type;
    };
    std::optional<SettledAnswer> settledAnswerOf(
        const oper_group_ptr_t &ops, const std::string &ruleUri,
        const camel::core::type::type_vec_t &types, Type *knownType = nullptr);
    // The function value of the name `node` (a DREF to several overloads or to an operator
    // group) in a position of `expected` type. A name of several ordinary functions is the
    // function the checker selected there and recorded (a Value use site; the record names
    // the declaration, whose written signature is the graph's); an operator group's rule is
    // the one rule whose condition holds and whose parameters and result fit `expected`;
    // null when none or several do.
    node_handle_t
    overloadValueFor(node_handle_t node, FunctionType *expected, const GCT::node_ptr_t &origin);
    /// `f<w>` used as a value (design principles 6.4): the function that calls `f` with the
    /// `with` arguments bound to `target` and takes the rest, as its function value. It is a
    /// closure: a graph of its own that captures the bound values, which enter it through
    /// ports like any captured name; no node kind is added. The checker's record selects the
    /// declaration and its signature; returns nullptr, leaving the binding in place, when the
    /// record did not select one.
    node_handle_t partialApplicationOf(node_handle_t target, const GCT::node_ptr_t &origin);
    /// The partial application of one selected function: `bound` are its bound `with` arguments,
    /// `calleeType` is the selected signature, and `instance` is either 0 (the callee is the name
    /// `target`) or the concrete function value the checker's record instantiated `target` to.
    node_handle_t partialApplicationValue(
        node_handle_t target, FunctionType *calleeType, const std::vector<Argument> &bound,
        const GCT::node_ptr_t &where, node_handle_t instance = 0,
        const std::vector<Argument> &filledWith = {}, const std::vector<Argument> &filledNorm = {});
    /// The declaration's parameter defaults: kept under its graph (a function with a body), under
    /// its published signature (a body-less declaration) or under its template (every instance).
    /// Null when it writes none.
    const DeclarationDefaults *
    defaultsOfDeclaration(const void *owner, FunctionType *signature) const;
    /// The value of a declared function written where a function type is stated: the declaration's
    /// trailing parameters the type leaves out are filled from its written defaults, and the value
    /// passes them (expressions 6.1). It is the forwarding function a hand-written lambda would
    /// be: one call of the declaration with the filled values and the value's own parameters.
    /// `target` is the name the value is written with, `instance` the function value the record
    /// instantiated it to (0 when the callee is `target` itself), and `filled` names the slots
    /// (the `with` ones, then the ordinary ones) the type leaves out.
    node_handle_t filledValue(
        node_handle_t target, node_handle_t instance, FunctionType *calleeType,
        const DeclarationDefaults *defaults,
        const std::vector<GCT::TypedTree::ResolutionRecord::FilledDefault> &filled,
        const GCT::node_ptr_t &where, const std::vector<Argument> &bound = {});
    /// The value of the declaration written at a function-typed position, built from the record
    /// the checker wrote for it: `fills` are the defaults the resolver's fit recorded and
    /// `selectedSourceSignature` is the declaration's written signature the fit selected, so the
    /// graph builder looks nothing up and fits nothing again (expressions 6.1). `node` is the
    /// declaration's function value or the name standing for it; `at` is the position's node.
    /// Null when the record names no function value this build holds.
    node_handle_t fillValueFor(
        node_handle_t node,
        const std::vector<GCT::TypedTree::ResolutionRecord::FilledDefault> &fills,
        const FunctionType *selectedSourceSignature, const GCT::node_ptr_t &at);
    /// The value of a declaration standing at a function-typed position, from the record of the
    /// use site: the resolver's fit recorded the defaults the position's type leaves out. Null
    /// when the position fills nothing.
    node_handle_t fillValueFromRecord(node_handle_t node, const GCT::node_ptr_t &at);
    /// A declared function named at a function-typed position the declaration cannot fill: the
    /// record of `at` names the parameter left without a value, and the report names it
    /// (expressions 6.1). Reports it at `at` and aborts the build; a position the resolver filled,
    /// or one it left without such a refusal, returns: the ordinary mismatches the position
    /// reports itself.
    void rejectFillWithoutDefault(const GCT::node_ptr_t &at) const;
    /// Reports the parameter a function-typed position leaves out that the declaration does not
    /// default, as the missing-argument diagnostic that names it (expressions 6.1).
    void reportFillMissingParameter(
        const GCT::TypedTree::ResolutionRecord::FilledDefault &refusal,
        const FunctionType *declared, const std::string &declaration,
        const GCT::node_ptr_t &at) const;
    /// A generic function whose `with` arguments are all bound and whose position expects a
    /// concrete function type: the checker derived its type variables from that type and wrote
    /// their bindings in the record. Instantiate the selected template from that record and bind
    /// the same `with` arguments to the instance as an ordinary partial application.
    node_handle_t genericPartialValueFor(
        node_handle_t node, FunctionType *expected, const GCT::node_ptr_t &origin,
        std::string &why);
    /// The top-level declaration `graph` is, when it is the function a rule with `with`
    /// parameters is written as (design principles 7.5); nullptr for every other graph. The mark
    /// is on the declaration's FUNC node, so a use above the declaration and an imported rule
    /// are both found.
    const TopLevelDeclaration *ruleBindingOf(const compile_graph_ptr_t &graph) const;
    /// The one graph a DREF of a declaration holds, whichever of the two shapes the reference
    /// target has; nullptr when the name is not one declaration (an operator group, or a name
    /// with several graphs).
    compile_graph_ptr_t singleGraphOfDref(const DraftGraphBuilder::DrefTarget &target) const;
    /// Whether `node` is a use of such a name. A call of it binds the rule's parameters and
    /// gives the `Rule`; a function value is not what the name stands for.
    bool isRuleBindingTarget(node_handle_t node) const;
    /// `name` or `name<value...>` where `name` is a rule's binding function: the call that
    /// gives the `Rule`. The values already bound (`boundWithArgs_`) are the `with` arguments,
    /// and the parameters left over are filled from their defaults; a parameter that has none is
    /// `RuleWithParameterUnbound`, reported at `at`.
    node_handle_t ruleBindingValueOf(node_handle_t target, const GCT::node_ptr_t &at);
    /// The compile-time value `argument` is, held to `declared`, the type of one `with` parameter
    /// of the rule `ruleName` (`paramName` is the parameter's name). A rule value is bound to
    /// values that are part of its instance key, so the value is a constant of a kind an instance
    /// can be keyed by; one that is not is refused where it is written
    /// (`RuleWithArgumentNotConstant`), and the attempt throws.
    data_ptr_t ruleWithArgumentValue(
        const Argument &argument, Type *declared, const std::string &ruleName,
        const std::string &paramName, const GCT::node_ptr_t &at);
    /// `a op= b` is `a = a op b` (design principles 6.2): the new value is computed and the
    /// variable bound to it. One rule for every type, whoever declared it: `a op b` must be
    /// defined for these operands and must give `a`'s own type, and the rebinding applies only
    /// then. `group` is the operator group of the compound assignment and `operands` its two
    /// operands, already built; `normTypes` their types, the ones the plain operator is
    /// resolved with. Returns nullptr when the form does not apply, so that the call reports
    /// the compound assignment it wrote.
    node_handle_t compoundAssignmentByRebinding(
        const std::string &group, const GCT::node_ptr_t &gct, const std::vector<Argument> &operands,
        const camel::core::type::type_vec_t &normTypes);
    /// Whether the plain operator `group` has an overload for the types of `operands` (design
    /// principles 6.3, 7.7): a built-in or a module's own rule is asked by type, one written in
    /// the program is matched where the operator is resolved. Asked before an operator DREF
    /// exists, for `+=`, which follows the plain operator
    /// (`compoundAssignmentByRebinding`).
    bool plainOperatorAvailableFor(
        const std::string &group, const std::vector<Argument> &operands,
        const camel::core::type::type_vec_t &normTypes);
    /// The checker's record of a compound write's plain operator (`a op= b` as `a = a op b`): the
    /// resolution it wrote at the assignment node for the group `group`, or nullptr when that
    /// record selected another group (the written `op=` group of a place the builder does not
    /// rebuild) or nothing at all. The rebuilt call reads this record instead of resolving `group`
    /// a second time.
    const GCT::TypedTree::TypedNode *
    recordedCompoundOperator(const GCT::node_ptr_t &source, const std::string &group) const;
    /// The parameter the checker's record of a compound write's plain operator gives operand
    /// `index` (zero-based, the target then the written value), or nullptr when the record names
    /// no such concrete parameter. `a op= b` is `a = a op b`: a value operand is built at that
    /// parameter, as it is in the written call -- a literal beside a tensor is read in the
    /// tensor's element type, not in its own.
    camel::core::type::Type *recordedPlainOperatorParameter(
        const GCT::node_ptr_t &source, const std::string &group, size_t index) const;
    /// Gives `call` the choice `record` states -- its resolution and selected declaration -- so
    /// the graph builder builds the call from the checker's answer. Used for a call the builder
    /// rebuilds out of a write (`a op= b`), whose own node the checker never walked.
    void
    attachRecordedOperator(const GCT::node_ptr_t &call, const GCT::TypedTree::TypedNode *record);
    /// An error at `origin` when `node` still carries `with` arguments no partial
    /// application could be made of (PartialApplicationRefused): the binding is never
    /// dropped without a word.
    void rejectUnappliedBinding(node_handle_t node, const GCT::node_ptr_t &origin);
    /// An error at `origin` when a call has several candidates in the pass it is making:
    /// the exact matches when there are any, otherwise the functions a literal enters
    /// (design principles 7.1). An ordinary call, an operator call and a partial
    /// application used as a value all report through this one, so they cannot drift.
    /// Declaration order never settles the choice; the candidates are listed and the help
    /// says how to choose one. Throws BuildAbortException.
    void rejectAmbiguousCall(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<std::string> &candidates, const GCT::node_ptr_t &origin);
    /// The same, located at an origin that is already the whole expression (a partial
    /// application's `f<w>` rather than the `<w>` its node spans).
    void rejectAmbiguousCallAt(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<std::string> &candidates, camel::source::origin_id_t origin);
    /// The same for candidates that are function types: their signatures are listed in the
    /// order they were written, which is all an ordinary call and a partial application
    /// have to show.
    void rejectAmbiguousCall(
        const std::string &name, const std::string &argumentTypes,
        const std::vector<camel::core::type::FunctionType *> &candidates,
        const GCT::node_ptr_t &origin);
    // The functions named `name` when `decorated` is one of several of that name (the set a
    // call chooses from); null when the decorated function is the only one.
    graph_set_ptr_t
    overloadsOfDecorated(const std::string &name, const compile_graph_ptr_t &decorated);
    // The function a decorated graph produces when its decorators run.
    node_handle_t lowerDecoratedGraphValue(
        const compile_graph_ptr_t &decoratedGraph, const GCT::node_ptr_t &origin);
    /// The last statement of a block, when that statement is an effect: every other effect of the
    /// same block is ordered before it, whatever order the node ids were recorded in. Per block,
    /// because an arm's last statement is the arm's, not the block's around it. Filled while a
    /// block is lowered and consumed by the ordering pass, which runs once the whole graph is
    /// built; emptied when that pass is done with the graph.
    // The cell of `origin` in `graph`, when `graph` already captured it: the port a read of the
    // variable there takes. Null when the graph has not captured it yet.
    node_handle_t capturedCellIn(DraftGraphBuilder *graph, node_handle_t origin) const;
    // The position in `graph`'s capture order of one of its capture ports: what a signature names
    // a capture by (`ResourceSignature::captures`). Nothing when `port` is not one of its captures.
    std::optional<uint8_t> capturePositionOf(DraftGraphBuilder *graph, node_handle_t port) const;
    // The graph of the function `node` stands for as a value: the body of a closure (a FILL of a
    // static function), a function value that captured nothing, or one behind a COPY. Null for a
    // value whose function is only known at run time (a parameter of the function being built, a
    // function value the program computes) -- nothing of it can be read where it is written.
    compile_graph_ptr_t functionValueGraphOf(node_handle_t node) const;
    // The owner a walk of a draft graph reads through: the graph's builder from the registry, a
    // call's target, the body under construction's live reach and the captures' cells, and the
    // program's footprint cache keyed by the revision of the closure read.
    runtime::ResourceOwner resourceOwner();
    // The one judgment of "does this graph have a body", read by the owner's `bodyFacts` hook,
    // `Resolver::callBodyFacts` and the atomic-reach walk alike (runtime::GraphBodyPlace): the
    // hit's placeholder reads its record; a body-less declaration -- a native function's
    // declaration or a rule's binding graph -- has no body anywhere and answers unknown; every
    // other graph is here and is read by walking it. Never by counting nodes: a declaration graph
    // carries a port node for every parameter, and a graph built from source is not a placeholder.
    runtime::GraphBodyPlace graphBodyPlace(const DraftGraphBuilder *graph) const;
    // The same owner for a reading that compares a body with a written clause: an ambient name the
    // signature or record publishes bare is read as the module whose clause is being checked names
    // it, so both sides state the resource they mean. Inferred signatures and runtime readings keep
    // the name as written.
    runtime::ResourceOwner resolvingResourceOwner();
    // The name a published signature or operator record states for a resource, resolved as this
    // module's imports read it: the module's own resource stays bare, one imported by name or
    // reached through an imported namespace is named through the module that declares it, and a
    // name this module has no binding for is kept as written. A reader of another module's
    // signature uses this before comparing it with the reading module's clause.
    std::string resolvedAmbientName(const std::string &name) const;
    // The access node of part `part` of the value a call hands on: the pack of a function with
    // `var` parameters, its result first.
    node_handle_t callValuePartOf(node_handle_t call, uint32_t part);
    // Whether running `node` of `graph` is an effect: the fact layer's answer for the node
    // (`runtime::nodeEffects`): an operator that is neither pure nor state-only, a call of a
    // function whose clause names a resource or whose body holds an effect, a loop's form, a
    // branch with such an arm. A `var` parameter is not one (design principles 3.1 and 3.5): what
    // it writes is handed back where the call stands. An assignment is that shape and is declared
    // state-only, for the same reason. A node the fact layer cannot answer for (no store, no
    // graph entry) is read as an effect.
    bool isEffectNode(DraftGraphBuilder *graph, node_handle_t node) const;
    // Whether running `node` of `graph` **writes**: the narrower question a module's top level asks
    // of its own initializers (design principles 14.1). It is the kernel's own "is this a write a
    // region owes" read over the node's footprint (`runtime::footprintOwesWrite`): a write of a
    // resource that reaches outside the program or of a `Handle`, and not a read, and not the
    // allocation of a fresh one. `state::ref` allocates and writes nothing, `state::get` reads, and
    // both pass; `state::set` writes the box and is refused. A loop, a branch or an each owns a
    // region: its footprint is the region's, so a write in an arm is the node's write.
    bool writesOutsideAtLoad(DraftGraphBuilder *graph, node_handle_t node) const;
    // Whether a call built as `node` is a statement of the `sync` block it is written in: the fact
    // layer's chain-place answer (`facts::isChainStatement`), with a direct call followed into the
    // body the resolver names (`draftCalleeReadyFor`): a callee that is not built yet, or that the
    // resolver cannot name, carries the chain. The clause on the declaration is the whole truth a
    // call site has (design principles 3.3); a body that holds an effect, may fault, or reaches
    // itself is a statement (3.4).
    bool callIsChainStatement(node_handle_t node);
    // Once the body of `graph` is built and the effect analysis has settled its facts: reports a
    // value nobody uses (a write to a `var` that no read takes, a `fail` on a line of its own).
    // The needed nodes and the effectful set are settled facts now; this report only reads them.
    // A statement that does not run is not reported at all: what a region writes is a root of that
    // region, so a call, a loop and a block run with it.
    void reportDroppedEffects(const compile_graph_ptr_t &graph);
    // Once the bodies' inferred resources have been measured: connects every write a region owes --
    // an operator whose declaration writes outside the program or to a handle -- and every branch
    // written as a statement, by a sync edge to the exit of the region it is written in
    // (a write reaches its region's exit by a sync edge
    // laid when the graph is built), in the order the statements are written, and only for a
    // region that runs. This is the half of 3.1 the graph can carry; "does this region run, and
    // which arm does this statement belong to" is the region's roots
    // (camel/runtime/region_roots.h).
    void layRegionWriteEdges(const std::vector<ModuleUnit *> &units);
    // Whether `node` of `graph` is a write the region that runs it owes, in the one sense the edge
    // below and the region's roots share: the node's footprint owes a write
    // (`runtime::footprintOwesWrite`). A write to a `var` is not one of them, and neither is a
    // call, a branch or a loop: what a *statement* runs is asked by the region's roots
    // (camel/runtime/region_roots.h), and an edge would run it instead.
    bool writesForRegionOf(DraftGraphBuilder *graph, node_handle_t node) const;
    // ---- The fact layer's answers while the program is built ----
    // The builder's drafts are read by one fact store, opened when the builder is made
    // (`openDraftFacts`) and told every draft as its constructor registers it
    // (`DraftOwners::setDraftFacts`, `DraftGraphBuilder`): its `callee` and `functionTarget` hooks
    // resolve a direct call through the drafts' owners (`DraftOwners::find`, `funcTarget`), one
    // resolver for both, and its `bodyAbsent` hook names a body the builder has not built. A
    // callee is answered by the target graph even before its body is built; the closure walk
    // anchors the target's revision, so the fact is computed again once the body is built.
    void openDraftFacts();
    // The target draft a direct call (or function value) at `node` of `body` names, or null when
    // the node names no draft this builder holds.
    const camel::graph::Graph *draftCalleeFor(const camel::graph::Graph &body, uint32_t node) const;
    // The same answer only while the target's body is ready to read; a caller that must not claim
    // anything about a body still being built (the chain's reader) gets null and reads the
    // conservative answer.
    const camel::graph::Graph *
    draftCalleeReadyFor(const camel::graph::Graph &body, uint32_t node) const;
    // Whether the draft `graph` names has no body to read: a cache hit's placeholder, or a body
    // the builder has not finished (`ProgramState::draftBodyReady`).
    bool draftBodyAbsent(const camel::graph::Graph &graph) const;
    // Whether the body of `callee` holds no chain statement (`facts::graphIsFreelyArranged`),
    // through the same ready-only resolver the chain's reader uses: the `freelyArranged` fact the
    // cache writes and checks. A body not built yet or recursive is not free.
    bool calleeIsFreelyArranged(DraftGraphBuilder *callee);
    // What one node's ordering keys came with: the resource a value access names
    // (`docs/design/evaluation/resources.cn.md` 1), the mode and the law the declaration wrote for
    // it (6.3), and the reference value it went through. A signature names resources by parameter
    // and carries no law, so the ordering reads these beside the reach: the keys, the law of each
    // key's access, the reference value of each key's access, and the law of each parameter the
    // reach names (in step with `reach.params`).
    struct NodeOrdering {
        std::vector<std::string> keys;
        std::vector<camel::core::sem::AccessMode> modes;
        std::vector<camel::core::sem::ResourceClass> classes;
        std::vector<camel::core::sem::ResourceModifiers> modifiers;
        // The reference value the access went through: the parameter or capture port, or the node
        // that made the handle; unset for an ambient resource and for a parameter the key already
        // names (one parameter is one reference value). Two accesses cover one another only
        // through one value (resources.cn.md 7: two same-typed references are not one).
        std::vector<std::optional<draft_node_ref_t>> roots;
        std::vector<camel::core::sem::ResourceModifiers> paramModifiers;
    };
    // One body's measurement as it is being walked: what it has been found to reach so far, which
    // parameter each of its ports is (the numbering a call uses), and whether a use was found that
    // the numbering cannot name at all. A body with such a use is recorded as reaching anything
    // rather than as reaching less than it does.
    struct BodyReach {
        camel::core::sem::ResourceSignature reach;
        // What the walk reached only through an open callback slot: the caller supplies that
        // value, so its resources are not part of the declaration's own promise. The direct
        // accesses stay in `reach`; the two join for a measured answer, while the own part is
        // kept for the declaration comparison and its origin search.
        camel::core::sem::ResourceSignature openCallbackReach;
        std::unordered_map<draft_node_ref_t, size_t> ports;
        // Values the function captured from the one around it: a `with` port its type does not
        // count, and the closure nodes. Their resources are that function's, not a parameter's.
        std::unordered_set<draft_node_ref_t> captured;
        // The position in the capture order of each of those ports: the way this body's own
        // signature names a capture (`ResourceSignature::captures`), so that a caller can read it
        // back through the value it holds.
        std::unordered_map<draft_node_ref_t, uint8_t> capturePositions;
        // The resources this reach names by value rather than by parameter
        // (docs/design/evaluation/resources.cn.md 1): a handle access is an access of the value
        // that names the handle, so two operations on one reference reach one resource. A value the
        // body received is keyed by its handle type rather than by its position (`handleKeyOf`):
        // two same-typed names may name one box and nothing in the body tells them apart, so they
        // are one resource; two handle types, and a value the body made itself, are provably
        // different. The keys are read by orderEffectsOnOneResourceIn alone; a signature names its
        // resources by parameter, and that is what `reach` above holds.
        std::vector<std::string> valueKeys;
        /// The access each key was named by, in step with `valueKeys`.
        std::vector<camel::core::sem::AccessMode> valueModes;
        /// The class of each key's resource, in step with `valueKeys`; a key the walk cannot pin
        /// to one value is an "any one of this class" access.
        std::vector<camel::core::sem::ResourceClass> valueClasses;
        /// The law of each key's access (6.3), in step with `valueKeys`: what a write covers
        /// (`overwriting`) is read from here.
        std::vector<camel::core::sem::ResourceModifiers> valueModifiers;
        /// The reference value each key's access went through, in step with `valueKeys`.
        std::vector<std::optional<draft_node_ref_t>> valueRoots;
        /// The law of each parameter the reach names, in step with `reach.params`.
        std::vector<camel::core::sem::ResourceModifiers> paramModifiers;
        bool unplaceable = false;
        // A call this walk measured whose callee has an open callback parameter: the callee's
        // unknown classes were replaced by the argument's resources, so this body's reach depends
        // on the value handed at that call.
        bool usedOpenCallback = false;
        // What the nodes walked touch, one entry per access, for the reader that needs to know
        // which resource and through which value (an `atomic` block, `checkAtomicBlocks`); the
        // measurement above reads none of it. `current` is the node being walked.
        struct Touch {
            camel::core::sem::ResourceClass cls = camel::core::sem::ResourceClass::Unknown;
            std::string name;
            camel::core::sem::AccessMode mode = camel::core::sem::AccessMode::ReadModifyWrite;
            camel::core::sem::ResourceModifiers modifiers;
            bool ambient = false;
            // The value that names the handle; unset for an ambient resource.
            std::optional<draft_node_ref_t> value;
            draft_node_ref_t node = 0;
        };
        std::vector<Touch> touches;
        // A node whose footprint cannot be told: an operator with no effect record, a call whose
        // callee names no clause, or a use the walk cannot place. `what` names it.
        struct Unknown {
            draft_node_ref_t node = 0;
            std::string what;
        };
        std::vector<Unknown> unknown;
        draft_node_ref_t current = 0;
    };
    // The program's effect analysis reads one node's resources through the runtime walk; these
    // keep the call sites that still ask a builder. The analysis answers them with the unit
    // builder whose build is asking.
    std::optional<camel::core::sem::ResourceSignature> nodeReachOf(
        DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only = std::nullopt,
        NodeOrdering *ordering                      = nullptr,
        std::optional<draft_node_ref_t> regionOwner = std::nullopt,
        bool withoutOpenCallback = false, const runtime::ResourceOwner *owner = nullptr) const;
    void resolveOpenReturnStream(const compile_graph_ptr_t &graph);
    // A return position whose type leaves a resource open takes it from the value the body
    // returns: the returned value's type fills every open member of the declared exit, through
    // the one member recursion. The body does not make an instance; the instance the call's
    // parameters chose carries the filled result type.
    void resolveOpenReturnMembers(const compile_graph_ptr_t &graph);
    void resolveRepetitionStreamResources(const compile_graph_ptr_t &graph, bool early = false);
    // Finishes a LOOP, EACH or JOIN's result type: writes it, then settles that node's stream
    // resources so a consumer written after it reads them; the body-end walk fills what is left.
    void writeRepetitionResultType(node_handle_t node, Type *type);
    // An `atomic` block built in some body (docs/design/evaluation/concurrency.cn.md 4): the region
    // it is, the list it wrote and the value built for each entry of it. What the block locks is
    // settled once the bodies it calls are measured (`checkAtomicBlocks`), because a call reaches
    // what its callee settled at.
    struct AtomicBlock {
        compile_graph_ptr_t graph;
        uint32_t region  = 0;
        ModuleUnit *unit = nullptr;
        // The entries as written; empty when the block locks its whole footprint.
        std::vector<GCT::AtomicLock> written;
        // The value built for each entry of `written` (null for a resource named by its key).
        std::vector<node_handle_t> values;
    };
    // Settles the `atomic` blocks of the module being reported: reads what each block touches,
    // refuses what cannot be locked, warns of a listed resource the block does not touch, and
    // writes the lock set into the block's region. Run once the bodies are measured and before
    // they are let go.
    void checkAtomicBlocks();
    // Once every body is built and measured: orders the effects that reach one resource by the
    // order they are written in (design principles 3.3, "同一资源自动有序"), with one order edge
    // between two adjacent effects on it. It runs after the effect analysis settles the inferred
    // resources because a call's
    // resources are the set its callee settled at (an operator's are its own declaration's), which
    // is not known while the caller is being built. Only the block an effect is written in is
    // ordered: an effect in an arm and one outside it are separated by a region, and the ordering
    // across a region is the branch's, not this pair's.
    void orderEffectsOnOneResource(const std::vector<ModuleUnit *> &units);
    void orderEffectsOnOneResourceIn(DraftGraphBuilder *graph);
    // Then holds each declaration of the current module to the clause it wrote: the clause names
    // what the body's own statements reach, and a body that reaches past it is
    // UsesPromiseViolated at the declaration (design principles 3.3: a read is a dependency, not an
    // effect). What a call through a function-typed parameter reaches is the argument's, checked
    // where the call is made (`checkFunctionArgumentPromises`); the declaration check reads the
    // body's own reach, also for an instance whose callback is concrete. Reported with the other
    // per-module diagnostics, while the bodies are still in hand.
    void checkInferredResources();
    // A graph whose construction node is a lambda -- its body's name is empty -- is written in
    // place: its signature is the one the position it stands in expects (design principles 7.9),
    // which it shares with the value constructed there and with any other graph built from the same
    // node, so an inferred set can not be written onto it as one function's signature. The
    // construction map is the one source, and it keeps every graph built from the node, including
    // a lambda that an instance or a second build made again from the same node.
    bool bodyWrittenInPlace(const DraftGraphBuilder *graph) const;
    // A function value handed to a call that wrote a promise has its own resources checked against
    // that promise at the argument. The declaration's body only calls the parameter; the argument
    // is what the caller supplies, so the refusal belongs at the call, not at the declaration.
    void checkFunctionArgumentPromises();
    // A written `pure` or `uses` annotation whose value's resources were still open when the
    // annotation was built (a later-built callee, a recursive body). Its comparison is completed
    // once every body has settled, never from the open reading at the annotation.
    struct PendingAnnotationResource {
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        node_handle_t value               = nullptr;
        camel::core::type::Type *declared = nullptr;
        bool function                     = false;
    };
    std::vector<PendingAnnotationResource> pendingAnnotationResources_;
    void checkPendingAnnotationResources();
    // Records one place where two occurrences of a type variable asked for one type and the two
    // types differed in their resources alone (resource_conflict.h): the type layer asks, while the
    // bodies are being built, and the pair is judged once every body is measured, so that the
    // answer does not depend on which of the two bodies happened to be built first. Answers false
    // when neither side is a declaration this build measured, which leaves the type layer the
    // reading it had.
    bool recordResourceConflict(
        const camel::core::type::Type &left, const camel::core::type::Type &right);
    // Makes this builder the one the type layer records such pairs with, and puts the previous one
    // back when it goes out of scope.
    class ResourceConflictScope {
      public:
        explicit ResourceConflictScope(Builder &self)
            : previous_(camel::core::type::resourceConflictSink()) {
            camel::core::type::resourceConflictSink() =
                [&self](const camel::core::type::Type &left, const camel::core::type::Type &right) {
                    return self.recordResourceConflict(left, right);
                };
        }
        ~ResourceConflictScope() { camel::core::type::resourceConflictSink() = previous_; }
        ResourceConflictScope(const ResourceConflictScope &)            = delete;
        ResourceConflictScope &operator=(const ResourceConflictScope &) = delete;

      private:
        camel::core::type::ResourceConflictSink previous_;
    };
    // Then holds every reference in the module to the content rule of `T&`:
    // a reference may hold any type but one that holds a reference, because
    // the boxes are reclaimed by counting the handles that point at them. The walk goes one layer
    // into what `T` holds -- a field, an element, a variant's payload, what a function takes or
    // returns, and the values a closure captured -- and the report is a RefContentHoldsRef at the
    // place the box is made or the value is written (builder_refs.cpp).
    void checkRefContents();
    // What a block's handles may do (docs/design/graph-editing/edit.cn.md 2 and 4): the scope each
    // body graph is written in decides it. `View` and `Edit` are the bodies of blocks, and a lambda
    // written in one is in the same scope. `Helper` is a function whose signature mentions a handle
    // type: it is a graph operator, run only where a block calls it. `Plain` is any other function.
    enum class HandleScope : uint8_t { Plain, Helper, View, Edit };
    std::vector<HandleScope> handleScopeStack_;
    // Reports a handle that leaves its block, a handle held outside every block, and an edit
    // operator written in a view block. A handle is a graph-module type, so the walk over the
    // bodies runs only when some body is written in a scope that names one.
    void checkHandleScopes();
    // The place a reference is reached at through the values `call` hands to a box of `content`:
    // a closure's captures are a fact about its graph and its type does not spell them, so the
    // walk follows the content into the value the call hands in -- a record's field, a tuple's
    // part, an array's element, however many layers down -- and opens the closures it finds there,
    // for as long as the graphs hold values it has not opened yet. `handle`, for a write, is the
    // reference being written into: it is the box, not a value the write hands in, and the walk
    // does not open it as content.
    std::optional<std::string> refInsideACapturedValue(
        node_handle_t call, camel::core::type::Type *content, node_handle_t handle = nullptr) const;
    // Every node of `graph` whose own reach the clause does not cover, in graph order.
    std::vector<camel::source::origin_id_t> unpromisedEffectOrigins(
        const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised,
        const runtime::ResourceOwner &owner) const;
    // The report of one declaration whose body reaches past the clause it wrote, at the use
    // `noteOrigin` names.
    void reportResourceViolation(
        const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised,
        const camel::core::sem::ResourceSignature &measured, camel::source::origin_id_t noteOrigin,
        const FunctionType *type);
    // The report of one body that reads the spelling of the program while its type does not write
    // `spelling` (design principles 10.4): anchored at the declaration, naming the type it wrote.
    void reportSpellingNotDeclared(const compile_graph_ptr_t &graph);
    // The report of one place where one type variable was asked for two function types that write
    // different resources (recordResourceConflict): anchored at the declaration of the side the
    // position may repair, naming both signatures. Reported with the other per-module diagnostics.
    void reportResourceConflict(
        const ResourceConflict &conflict, DraftGraphBuilder *leftOwner,
        DraftGraphBuilder *rightOwner);
    // Then warns for each body of the current module.
    void reportDroppedEffectsOfBodies();
    // Reports EffectInRuleCondition: a rule's condition is refused only when it writes. The
    // condition is evaluated by the rewrite engine while it holds a session on the program it is
    // rewriting, so a write in it would act inside that session; reading the graph or its facts is
    // a dependency and is allowed (see the diagnostic). The rule is a value of the module's top
    // level, whose maker call the condition (and any write in it) hangs below. Reported once per
    // module, like the warnings above, so that the position and the module are the ones the rule is
    // written in.
    void reportEffectfulConditions();
    // The condition graphs of the `rule ... when ...` declarations written in `graph`, with the
    // place each rule is written. A maker call the front end wrote for a rule whose head has no
    // type parameters carries its condition as a function value; a generic rule carries its
    // templates instead, and its condition is read from the template here and from the instance
    // where the tuple is known (`reportEffectInRuleInstance`). `ownedByUnit` reads only the values
    // of the current module, for the root graph, which holds the top levels of every module.
    struct RuleCondition {
        // The condition graph of an ordinary rule, null for a generic one.
        compile_graph_ptr_t graph;
        // Where the rule is written: the maker call of the declaration.
        camel::source::origin_id_t where = camel::source::kInvalidOriginId;
        // The templates of a generic rule, null for an ordinary one.
        const GenericRuleEntry *entry = nullptr;
        // The block of an action rule (`=> edit { … }`), null for every other rule. Its effect type
        // is checked at the definition: the block may write its own draft and observed resources,
        // and nothing outside the draft (graph-editing README 16.4).
        compile_graph_ptr_t action;
        // The rule's name as the declaration wrote it (the maker's name argument).
        std::string ruleName;
    };
    std::vector<RuleCondition> ruleConditionsIn(
        const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
        bool ownedByUnit) const;
    // The node of `graph` (or of a function it calls) that makes running the graph a write the
    // region owes, null when there is none. A read of an ambient resource or a handle is a
    // dependency, not an effect, so a pass reading the graph it was handed is no reason to refuse
    // the condition. `inside` names the function the node was found in, or the graph itself. A
    // call of a writing function is not the write: the write is what that function does, which is
    // what the report has to point at; a signature that promises a write without a body to show
    // it is reported at the call.
    node_handle_t effectOfGraph(
        const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
        compile_graph_ptr_t &inside);
    // What an effect of a generic rule's condition is, and where it is written: the body of a
    // template is built once per type tuple, so at the declaration only the tree the declaration
    // wrote can be read. `found` false: the rule's own writing has no effect, and only the
    // instance can still say (`reportEffectInRuleInstance`).
    struct TemplateEffect {
        bool found = false;
        std::string subject;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };
    TemplateEffect effectOfConditionTemplate(const GenericRuleEntry &entry);
    // Whether the name is a call of a generic function: its body exists per type tuple, and only
    // the type arguments of an instance say which candidate it takes.
    bool calleeIsGeneric(const std::string &name) const;
    // Whether an overload of the operator group `name` writes a resource its region owes. A read
    // is not a write; an operator whose signature leaves its function operand open is read
    // conservatively, since the template has no value to ask.
    bool operatorGroupWrites(const std::string &name) const;
    // The wording of the report: what the effect is and, when it was found in a function the
    // condition calls, which function that is.
    std::string
    describeEffect(const compile_graph_ptr_t &inside, node_handle_t effect, bool insideACall) const;
    // Reports EffectInRuleCondition for the condition of one instance of a generic rule, when the
    // type arguments are what revealed the effect (a call whose candidate the types decide). The
    // report is about the rule, not about the attempt at one tuple, so it goes to the sink the
    // user reads (`userSink`) and is made once for the rule. `module` declares the rule: the report
    // is named after it, which matters where the sink it reaches has no module of its own.
    void reportEffectInRuleInstance(
        const GenericRuleEntry &entry, const camel::core::module::module_ptr_t &module,
        const compile_graph_ptr_t &condition);
    // The sink the user reads, whatever speculative scope the compiler is in: a verdict about the
    // program itself goes here, so that a scope holding what one attempt said cannot swallow it.
    camel::core::error::Diagnostics *userSink();
    // The conditions already reported, so that a condition reached twice (through the root graph
    // and through the module that wrote it) is one error.
    // The conditions of generic rules already reported, by their template: an effect that only the
    // type arguments reveal is reported once for the rule, and a rule already reported where it is
    // written is not reported again where it is instantiated.
    compile_graph_ptr_t buildDecoratedGraph(
        const std::string &funcName, const compile_graph_ptr_t &rawGraph,
        const std::vector<GCT::node_ptr_t> &annoNodes);
    node_handle_t applyDecoratorAnno(const GCT::node_ptr_t &annoNode, node_handle_t funcValueNode);
    node_handle_t resolveNodeByRef(const std::string &name);
    /// The cell of another module's exported top-level `var`: the module exports the cell it
    /// declares, and the module that imports the name reads and writes that one place
    /// (design principles 14.1: a module exports a value, and a capture binds by module and name).
    /// Such a `var` has no export place of its own -- `graphsAt` gives nothing and `declaredTag`
    /// gives nothing -- because its export exit is `moduleVariableResources_`, the record
    /// program.cpp keeps of the cells a module's top level declares. Nullopt for every other
    /// name: a function, a tag, a constant, or a `var` of this module.
    std::optional<node_handle_t> importedModuleVariableCell(const std::string &name);
    /// A `var` parameter of the function being built: its port is the name's first value, and a
    /// write of the name is a rebinding like any other (`ssaAssignmentOf`).
    void bindVarParameter(node_handle_t port, Type *type);
    /// The value a function with `var` parameters hands back: `value` -- the function's own result,
    /// null for none -- and the final value of each `var` parameter, as one tuple of the pack the
    /// signature states (FunctionType::loweredExitType). `value` itself when the function has no
    /// `var` parameter.
    node_handle_t packVarResults(
        const compile_graph_ptr_t &graph, node_handle_t value, const GCT::node_ptr_t &origin);
    /// The node a tuple of `type` made of `members` is: the source itself when the members are the
    /// parts `0..n-1` of one node of that very type (a tuple rebuilt from its own parts is that
    /// tuple), null otherwise. What a function with `var` parameters hands on from a call it
    /// makes in tail position is then the call, not a copy of its parts.
    node_handle_t wholeOfParts(Type *type, const std::vector<node_handle_t> &members);
    /// A name declared with only its type, read before anything is written: a generator's local is
    /// read where its type is asked for (`typeof` of it), and the read stands for a value of the
    /// declared type that is never run.
    node_handle_t unassignedValueOf(const std::string &name);
    /**
     * `value` as a name of its own: the second name a binding makes, for
     * a value a name is bound to -- a state a loop head carries
     * (secondNameOfCarriedName). The value's storage is the resource (design principles 3.5), so
     * the value that has storage a write could reach leaves with its own (`:struct/copy_arr`, the
     * operator the loop rewrite already uses for a carried array); every other value, a scalar
     * above all, is handed out as it is.
     */
    node_handle_t secondNameOf(node_handle_t value);
    /**
     * `value`, read as it is by `initializer`, as a second name when `initializer` is a name the
     * loop head carries: a `let` binds the name to the value the round had at that statement, and
     * the name has to be one of that value's names, or the path write further down the body would
     * change what the name holds (valueOf, design principles 3.5). Any other initializer, and a
     * `var` (whose cell counts what it is given), come back unchanged.
     */
    node_handle_t secondNameOfCarriedName(const GCT::node_ptr_t &initializer, node_handle_t value);
    // An operand of a call. A variable named directly stays a variable: whether the callee
    // takes the variable or its value is only known once the callee is resolved.
    node_handle_t visitOperand(const GCT::node_ptr_t &expr, const GCT::node_ptr_t &call);
    // The node of the operator `oper` applied to `input` (one operand).
    node_handle_t variableOperator(camel::core::OperId oper, node_handle_t input);
    /// The group of an operator the compiler emits itself (`oper::EnumMake` and the like): the
    /// built-in module registered it; an id is fixed at start-up, the group when that module is
    /// loaded, which is before any module of a program is compiled.
    oper_group_ptr_t internalOperatorGroup(camel::core::OperId oper);
    /// The DREF of such an operator: the construction node carries the id, so the group is not
    /// looked up by a name the program could shadow (visitDRefNode).
    GCT::node_ptr_t internalOperatorDref(camel::core::OperId oper);
    // Whether a name can be stored back into through a path that starts at it: a variable, a `var`
    // the graph built as a value (`ssaAssignmentOf`), or a `var` a loop head carries as state
    // (`loopStateAssignmentOf`) -- and not a name the closure being built captured
    // (`closureCapturedName`). The path assignment and the `var` argument side ask this one
    // question (design principles 3.5).
    bool isWritableNameRoot(const std::string &name);
    // Refuses a `var` argument, or the target of a write, that starts at a name the program may not
    // write (`s`, `s.x`, `xs[i]` with `s`, `xs` bound by `let`; `isWritableNameRoot` says which
    // names may be written). A name a closure captured is answered by the capture rule
    // (`requireCapturedNameWritable`), any other by `ImmutablePassedToVarParam`. An expression that
    // starts at no name is left alone. Throws BuildAbortException after reporting.
    void requireWritableRoot(const GCT::node_ptr_t &expr, const std::string &callee);
    // The capture rules a name handed to a `var` parameter of a function is asked
    // (requireCapturedNameWritable), and the record that the name escapes to the callee.
    // The argument `argument`, written at position `at` of `call`, as the place it names: a path
    // handed to a parameter that may be a `var` (argumentMayWriteBack) has each of its indices
    // evaluated here, once, and named, so that the read the call is handed and the write-back after
    // the call address the same element even when the call writes a name an index reads (design
    // principles 3.5: the place is fixed where the call is written, as Swift's `inout` fixes
    // it). Any other argument is returned as it is.
    GCT::node_ptr_t argumentPlaceOf(
        const GCT::node_ptr_t &argument, const GCT::node_ptr_t &call, size_t at);
    // The write-back of a path handed to a `var` parameter (design principles 3.5): the
    // parameter's final value is what the callee left in `cell`, read after the call, and it is
    // assigned to `place` the way `place = value` is written (pathAssignmentOf, 3.5, 210), so the
    // whole variable the path starts at is rebound.
    /// `place = result`, as the program writes a path assignment: the final value a call handed
    /// back for a `var` argument that is a path.
    void writePathValue(node_handle_t result, const GCT::node_ptr_t &place);

    std::any visit(const GCT::node_ptr_t &gct);

    void_ptr_t visitDeclNode(const GCT::node_ptr_t &gct);
    compile_graph_ptr_t visitFuncNode(const GCT::node_ptr_t &gct);
    node_handle_t visitDataNode(const GCT::node_ptr_t &gct);
    Type *visitTypeNode(const GCT::node_ptr_t &gct);
    /**
     * The type a type expression denotes once its `typeof` placeholders are resolved: the type of
     * the value the expression has, read from the checker's node records. Any other type is bound
     * by `boundType`. A placeholder nested inside a larger type is
     * refused: `typeof` stands for a whole type.
     *
     * A placeholder is a type variable the front end made, named `typeof#<n>`; the expression it
     * stands for is the tree's, under that number (`GCT::Tree::makeTypeOfPlaceholder`), found
     * through `at`, the node the type was written at. The type layer holds no part of it.
     */
    Type *resolveTypeNode(Type *type, const GCT::node_ptr_t &at);
    node_handle_t visitNRefNode(const GCT::node_ptr_t &gct);
    /// A name: its value node, or the build-time tuple a rest parameter names (no node).
    std::any visitDRefNode(const GCT::node_ptr_t &gct);
    /// The resolution visitDRefNode wraps: the node the name stands for, before a name that is a
    /// rule's binding function is made the call that binds its parameters.
    std::any resolveDRefNode(const GCT::node_ptr_t &gct);
    /// A DREF is being visited as the callee of `name<...>` (`visitWithNode`) or of a call
    /// (`visitLinkNode`): the binding is made there, where the angled values are known, so the
    /// name itself stays the name.
    bool ruleBindingCallee_ = false;
    node_handle_t visitCastNode(const GCT::node_ptr_t &gct);
    node_handle_t visitVariNode(const GCT::node_ptr_t &gct);
    /// A write (NodeKind::ASSIGN): the three lowerings that make it not a store -- SSA, a loop
    /// head that carries the name, a rebinding to an in-place operator's result -- and, for the
    /// rest, the store itself, which is the call of the store operator with the cell and the
    /// value.
    node_handle_t visitAssignNode(const GCT::node_ptr_t &gct);
    /// The reference to the operator that writes the cell a write names (Plain and Rebuilt: the
    /// group of one overload per type, by name, the rebuild under the prefix that says the compiler
    /// made it; Compound: the compound group the node carries).
    GCT::node_ptr_t makeStoreOperator(const GCT::node_ptr_t &gct);
    /// The origin of that reference: the place of the operator (the token), not of the statement.
    camel::source::origin_id_t storeOperatorOrigin(const GCT::node_ptr_t &gct);
    /// A call. `store`, when it has a value, says this call is the store a write makes: the two
    /// arguments are the cell and the value, the result is the cell's new state, and what the
    /// call is worth differs from an ordinary call's (see the argument typing and the value a
    /// write gives).
    node_handle_t visitLinkNode(
        const GCT::node_ptr_t &gct, std::optional<GCT::AssignmentForm> store = std::nullopt);
    /// `a..b` (the GCT link of `kCompositionCall`) and `a <> b` (`kComposeCall`): the interval of
    /// two integers, or the composition of two functions (design principles 6.2). The token the
    /// program wrote decides which: `intervalOnly` is set for `..`, which is the interval and has
    /// no other reading; `<>` is the composition and nothing else. `expected` is the type of the
    /// position the whole expression stands in: for a composition, a function type there is the
    /// type the lambda `(x) => g(f(x))` would have and instantiates the operands (
    /// section generic-operands-of-composition).
    node_handle_t buildComposition(const GCT::node_ptr_t &gct, Type *expected, bool intervalOnly);
    /// The same, from two operands already built: the sequence position of a loop builds them
    /// itself, to know whether the interval is the loop's form before the rest of `..` is built.
    /// `opText` is the operator the program wrote, which the refusals name.
    node_handle_t buildCompositionWith(
        const GCT::node_ptr_t &gct, node_handle_t lhs, node_handle_t rhs, bool intervalOnly,
        std::string_view opText);
    /// Whether `expr` is an interval written with an end left out (`a..`, `..b`, `..`): the link
    /// of `kCompositionCall` with a `void` operand, the word a left-out end stands in. The value
    /// is a value all the same (design principles 6.2); the readers that count its ends refuse it
    /// where they read one, and this is the judgement they make.
    static bool isOpenIntervalExpr(const GCT::node_ptr_t &expr);
    /// The number a round counts from, read from one of a range's ends: the payload of the `int?`
    /// the end is, read the way `??` reads one (`tag_null_value`). A bound that is already an
    /// integer is itself. Reading the slot as an integer instead would count from the box.
    node_handle_t rangeBoundNumber(node_handle_t bound, const GCT::node_ptr_t &where);
    /// The composition `f <> g` as the lambda `(x) => g(f(x))`: a graph of one parameter whose body
    /// calls `f` and then `g`, both of them captures of it.
    node_handle_t composeFunctionValue(
        node_handle_t lhs, node_handle_t rhs, FunctionType *lhsType, FunctionType *rhsType,
        const GCT::node_ptr_t &gct);
    /// The interval as the range it is: the value of the library's type `Range`, which is
    /// `to_range(a, b, 1)` when both ends are written; the array of the same integers is
    /// `range(a, b, 1)` and is built only where one is asked for (design principles 6.2, 7.4).
    /// An end may be left out (`a..`, `..b`, `..`): the two ends are the record's `int?` fields,
    /// so such a value is the record itself, with the field a written end stands in given the type
    /// of its position and the field a left-out end stands in having no value. `openLeft` and
    /// `openRight` say which ends were left out. The form it is written in is `..` and nothing
    /// else: there is no two-parameter `range(a, b)` as the same operation.
    node_handle_t intervalValue(
        node_handle_t lhs, node_handle_t rhs, const GCT::node_ptr_t &gct, bool openLeft = false,
        bool openRight = false);
    node_handle_t visitWithNode(const GCT::node_ptr_t &gct);
    node_handle_t visitTypeApplication(const GCT::node_ptr_t &gct);
    /// The signature the arguments of a call take their expected types from. `withWritten` is the
    /// number of `with` arguments the call writes: an overload with fewer `with` parameters
    /// cannot be the one meant, so it does not keep the others from agreeing.
    FunctionType *signatureForArgumentContext(node_handle_t target, size_t withWritten = 0) const;
    node_handle_t visitAccsNode(const GCT::node_ptr_t &gct);
    node_handle_t visitPickNode(const GCT::node_ptr_t &gct);
    /// `match type`: selects a case from the shape of the subject type and builds only that
    /// case's body, in the current graph (no branch node).
    node_handle_t visitTypeMatchNode(const GCT::node_ptr_t &gct);
    /// `static for n, F in fields T`: the body is built once per field, in the current graph.
    /// With `values`, each round's value is collected instead of dropped (a comprehension); with
    /// `shape`, the type the fields were taken from is handed back for the caller to pack.
    node_handle_t visitStaticForNode(
        const GCT::node_ptr_t &gct, std::vector<node_handle_t> *values = nullptr,
        Type **shape = nullptr);
    /// `{ static for ... }` / `( static for ... )`: the rounds' values are packed into a struct or
    /// tuple of the same fields with one FILL; the comprehension leaves no node of its own.
    /// The packed struct, or the build-time tuple of a tuple comprehension (no node).
    std::any visitStaticComprehensionNode(const GCT::node_ptr_t &gct);
    /// `static loop s1 = a1, ..., sk = ak for n, F in fields T do body`: the body is built
    /// once per field, in the current graph, with the state names bound to the previous round's
    /// values; the value is the sequence of the states after the rounds (a tuple FILL per round
    /// when there are several), the initial value not among them and no round an empty sequence.
    /// Under `staticLoopLastOnly_` (a rule's right side) the sequence is not built: the last
    /// round's state is the value, or the call's `init` when no round ran.
    node_handle_t visitStaticLoopNode(const GCT::node_ptr_t &gct);
    /// The pack a `static for` over a struct or tuple makes: a static value of `values.size()`
    /// slots and a FILL whose type has the fields of `shape` (a tuple of the values' types when
    /// `shape` is not a struct). The origins are recorded against `origin` under `originKind`.
    node_handle_t packStaticValues(
        bool isStruct, Type *shape, const std::vector<node_handle_t> &values,
        const GCT::node_ptr_t &origin, const char *originKind);
    /// The FILL of `type` over `values`: what materializeStaticTuple and the tuple half of
    /// packStaticValues build.
    node_handle_t fillStaticValues(
        Type *type, const std::vector<node_handle_t> &values, const GCT::node_ptr_t &origin,
        const char *originKind);
    /// The compile-time key expression of `t.[key]` or `E::[key]`: the data it evaluates to,
    /// when the compiler knows it then (a literal, a `static for` binding, a constant name, a
    /// folded call). Nothing when it is not that kind of constant.
    std::optional<data_ptr_t> compileTimeKeyData(const GCT::node_ptr_t &keyNode);
    /// The text a compile-time key is compared by: a string's content or an integer's digits.
    /// Nothing for any other constant.
    std::optional<std::string> keyTextOfData(const data_ptr_t &data);
    /// `t.[key]`: the field or tuple element is chosen at compile time.
    node_handle_t visitStaticAccessNode(const GCT::node_ptr_t &gct);
    /// `static error "…"`: the library's own failure, reported with the chain of instances and
    /// static bindings it was reached through.
    node_handle_t visitStaticErrorNode(const GCT::node_ptr_t &gct);
    /// Whether the case `caseNode` selects `subject`: its shapes, the tags its declaration carries,
    /// and the types it names by identity. Reading a tag's name needs the module's imports, so this
    /// is not a const question even though it changes nothing.
    bool typeCaseMatches(Type *subject, const GCT::node_ptr_t &caseNode);

    /// Whether a name read in a case body that is not selected names something. It walks the
    /// same layers as visitDRefNode, but builds no node and checks no type (step 1, Q10).
    bool valueNameExists(const std::string &written, const GCT::node_ptr_t &gct);

    /// Resolve the names of a case body that is not selected: its own `let`/`var` names bind,
    /// and every other name must exist. No graph node is made and no type is checked.
    void resolveStaticBodyNames(const GCT::node_ptr_t &body);
    /// Resolve the names of a generic declaration where it is declared:
    /// the parameters bind, every other name its body writes must exist, and the declaration-site
    /// half of its `when` clause is answered. No graph node is made and no type is read, so what
    /// the check needs from the type parameters -- an operator overload, a field, the argument of
    /// a call -- stays with the instantiation. A name that is not one at all is reported here, on
    /// the declaration's line, and the module does not load.
    void resolveGenericTemplateNames(const generic_template_ptr_t &tmpl);
    /// The names a function's own parameters bind, for a body read where it is written: every
    /// parameter's name, and the names a parameter destructured as a tuple binds
    /// (`((a, b)) => ...`, builder.cpp declares them the same way).
    void insertParameterNames(
        const GCT::node_ptr_t &func, const FunctionType *signature,
        std::unordered_set<std::string> &into);
    /// Whether the module's source declares `written` anywhere: the fallback of the
    /// declaration-site check for a name a later declaration gives.
    bool moduleSourceDeclares(const std::string &written);
    void walkStaticBodyNames(
        const GCT::node_ptr_t &node, std::vector<std::unordered_set<std::string>> &locals,
        bool intoFunctions = false);
    static constexpr size_t kMaxStaticMatchDepth = 256;
    /// A loop (design principles 4.3; camel/runtime/loop.h): the first values and the array
    /// where the loop is, its condition and its body as regions of the current graph (built where
    /// they are written, like the arms of a branch), and one LOOP node that has them.
    node_handle_t visitLoopNode(const GCT::node_ptr_t &gct);
    /// An EACH node: one region for the rounds' body and, when the rounds are told apart, one for
    /// the condition that keeps a round.
    node_handle_t visitEachNode(const GCT::node_ptr_t &gct);
    /// A keyed EACH (`each … by`): one region for the key of each source, one for the condition of
    /// each source when the rounds are filtered, and one body region whose ports are the key and
    /// one whole-element substream per source. The pattern names are stateless projection loops
    /// over those substreams.
    node_handle_t visitKeyedEachNode(const GCT::node_ptr_t &gct);
    /// The EACH a value written as a conversion asks for (`x as T[]` over a stream of `T`): the
    /// space is the stream, the body is the round's element itself, and the value is the array the
    /// positions make once they are taken -- the one shape a space that is a stream hands to a
    /// value position, which is what the conversion is for (repetition 2.1, streams 1). It is built
    /// where every EACH is built, so the node has one construction whatever wrote it.
    node_handle_t
    buildEachValue(const GCT::node_ptr_t &gct, const node_handle_t &space, Type *resultType);
    /// A repetition whose rounds are not ordered has no state to leave a value in, so a round
    /// cannot assign to a name the body does not declare. This reports that write, naming the name
    /// and the statement that makes it (docs/design/structures/delivery.cn.md 3.2); the body
    /// is walked whole, a nested repetition or branch included.
    void reportEachRoundsWritingOutside(const GCT::node_ptr_t &gct);
    /// The variable an assignment writes: the root of its target's path, by `placeRootOf` -- the
    /// one walk from a place to the name it starts at. Null for a form that writes no name of the
    /// program's (a rebuild, a write through a call). Every reader that asks which name a statement
    /// writes asks this one: the repetition's write report and the loop's carried-state scan.
    const GCT::Node *writtenNameOf(const GCT::node_ptr_t &assign) const;
    /// The elements a repetition takes from `iterable`, whose type is `type`: an array's own
    /// elements along its first dimension, or the array a `__iter__` overload answers for a string,
    /// a map, a tensor or a value of a named type (design principles 4.3, 7.4, 7.7, 14.5).
    /// `iterable` is rewritten to the operator's answer where one is called, and `streamed` is set,
    /// with the element type returned, when the overload answers with a stream instead of an array.
    /// nullptr means nothing answers for this type (or the type is nullptr): the caller reports it,
    /// because a `for` and an `each` name the source differently. This is the one place both
    /// repetitions take their iteration space from, so the spaces they walk cannot drift apart.
    Type *iterableElements(
        node_handle_t &iterable, Type *type, const GCT::node_ptr_t &expr, node_handle_t &streamed,
        const char *originLabel);
    /// One read per counted component of a space written as several sequences, from the component's
    /// own value and the round's position, and the shortest of the components' counts -- the
    /// positions the components share. A stream component has no read and no count (`reads` keeps a
    /// null at its place) and the rounds of a space holding one end when a stream does. False means
    /// a component is read by none of the forms a round reads, and the caller reports it in its own
    /// words, because a `for` and an `each` name the space differently.
    bool tupleComponentCounts(
        node_handle_t space, const camel::core::type::TupleType *spaceTuple,
        const GCT::node_ptr_t &expr, const char *label,
        std::vector<std::function<node_handle_t(node_handle_t)>> &reads, node_handle_t &count);
    /// The LOOP a comprehension is built as: the arms are built once as the regions their ports and
    /// reports need, their regions end and the nodes they made go to the region around them (a
    /// region's kind cannot change once it is made), and the rounds run in the rounds' order, in
    /// the shape the join asks for. `collect` and `keep` collect the rounds' values into an array
    /// -- the shape `values.cml`'s non-conflicting entries keep, the one a `for` with
    /// `xs->append<v>` has (design principles 4.3, 6.2). A range's space is walked as the interval
    /// it is (design principles 6.2):
    /// the LOOP takes the pair its two bounds make as its first normal input and a round takes
    /// `from + round`, so no array of the range is ever built. The bounds are `intervalFrom` and
    /// `intervalTo`, read from the space's own normal inputs -- the same two facts the EACH form
    /// links -- and a range that has none to read is materialized as the array it stands for
    /// (`to_array`, the prelude's declaration) instead. `rangeValue` is the range's value when the
    /// space is a range that is a value (the rounds are `0 .. range_count(r)` and the element of
    /// round `k` is `range_nth(r, k)`), so the interval walked is the rounds' numbers and the name
    /// the arm writes is `range_nth` of the round; it is null when the space is an array, whose
    /// elements are the arm's own. `orderedAs` is the word the repetition was written as
    /// (`comprehension`); the LOOP carries it as `repetition.ordered` (a symbol), so a pass can
    /// tell a LOOP that collects a repetition's rounds from a loop the program wrote.
    ///
    /// `resultType` is null for a repetition whose body gives no value: such a walk keeps nothing,
    /// so the LOOP has no state and no slot for one, and its value is `void` -- the shape a `loop
    /// for` whose head declares no state makes. The rounds and their order are the same in both
    /// cases; only what the rounds' results become differs.
    node_handle_t buildCollectedLoop(
        const GCT::node_ptr_t &gct, node_handle_t sequence, node_handle_t rangeValue,
        node_handle_t intervalFrom, node_handle_t intervalTo, Type *elementType, Type *resultType,
        const arm_ptr_t &bodyPart, const arm_ptr_t &condPart, std::vector<draft_node_ref_t> &made,
        const std::string &orderedAs);
    /// The one place the written form of a repetition is mapped to the way its rounds join: `each`
    /// and the bracket comprehension collect by position (or keep, when a condition tells the
    /// rounds apart).
    struct EachCombiner {
        runtime::EachJoin join;
    };
    EachCombiner eachJoinOf(const GCT::node_ptr_t &gct);
    /// The value a LOOP hands the program, once the loop is built (visitLoopNode): the states its
    /// head declares, and nothing of the loop's own -- not the collection slots beside a state
    /// (collectLoopAppends), not the `var`s the body wrote. `states` are the
    /// declared states' types, in order, and `firstState` is the index of the first of them among
    /// the LOOP's With inputs. One state is its own value; several are a tuple whose FILL reads
    /// the state components and leaves what else the loop carries to autodiff and the exporter.
    node_handle_t attachVisibleLoopState(
        node_handle_t loopNode, const std::vector<camel::core::type::Type *> &states,
        uint32_t firstState, const GCT::node_ptr_t &gct);
    /// The value a delivering LOOP hands the program once its rounds are collected: the states
    /// after the rounds, in round order, one array per declared state -- not the state the last
    /// round left (visitLoopNode, collectLoopAppends). `states` are the declared states' types in
    /// order and `firstCollection` is where the first of their arrays sits among the LOOP's With
    /// inputs (after every state, the carried `var`s included). One state is its own array; several
    /// are a tuple of arrays.
    node_handle_t attachVisibleLoopSequence(
        node_handle_t loopNode, const std::vector<camel::core::type::Type *> &states,
        uint32_t firstCollection, const GCT::node_ptr_t &gct);
    /// The value of a loop whose round hands out a run (`...` where the body's value goes) and
    /// whose head declares no state: the one collection slot the runs are joined into, read as the
    /// array it is (`T[]`, not an array of the runs). `member` is that slot's position in the
    /// loop's value, which the plan's layout gives (`k == 0`, so the first collection slot).
    node_handle_t attachSpreadLoopSequence(
        node_handle_t loopNode, camel::core::type::Type *sequenceType, uint32_t member,
        const GCT::node_ptr_t &gct);
    /// The value a `...` read where a value goes was built as (its operand), kept for the one
    /// reader that needs it: a repetition's round whose body ends in a spread, where the body's
    /// value is the round's result -- the state tuple -- and the run is not part of it
    /// (visitLoopNode). The loop that reads it clears the field before it builds its body and puts
    /// the enclosing value back when it is done, so a spread written in a body does not stand for
    /// the outer one. No other position reads it: a rest argument and a `with` list read the node
    /// before a value is built for it.
    node_handle_t spreadValue_ = nullptr;
    /// The value a loop leaves each carried `var` with, once the loop is built: the component of
    /// the loop's value at the state's position among the loop's states (visitLoopNode). `states`
    /// are the loop's state types in order, so `firstState` is the index of the first carried `var`
    /// among them, and `firstMember` is where the first of them sits in the loop's value. `wrapped`
    /// says whether that value is a tuple of the states at all: a loop of several states has one. A
    /// loop of one state has the state itself as its value, and
    /// reading a component out of it would read a member of whatever that one value is. A `var` the
    /// body wrote a value for is a state of the head, so the name is rebound to what the head hands
    /// out and the write is recorded where the loop is written (noteLoopStateWrite); a `var` still
    /// held by a cell takes the value as its version.
    void handCarriedStatesOut(
        node_handle_t loopNode, const std::vector<LoopCarriedState> &carried,
        const std::vector<camel::core::type::Type *> &states, size_t firstState,
        uint32_t firstMember, bool wrapped, const GCT::node_ptr_t &gct,
        bool terminalIsStream = false);
    /// The tail every LOOP node shares once its node and its parts are built (visitLoopNode):
    /// the With inputs are the parts' results (the body's, then the condition's)
    /// and the slot the rounds are counted in, the parts are its regions, and running the loop is
    /// like entering an arm, so it uses every variable its parts used and writes those they wrote.
    /// What is left to report is a write by a callee the parts call to a variable that callee
    /// captured (design principles 3.1: a write to a `var` is a value, so what the body writes is
    /// the states the LOOP hands on, not an effect). The loop then takes the place of a statement
    /// of the block, like a call.
    void attachLoopParts(
        node_handle_t loopNode, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
        const GCT::node_ptr_t &gct, const arm_ptr_t &filterPart = nullptr);
    /// One part of the state a loop's struct state was split into (design principles 3.5): a leaf
    /// is a state of the loop, and an aggregate is rebuilt from its children where a round's value
    /// is one struct. `steps` are the part's indices from the state the loop declared, which is the
    /// path the graph and the diagnostics name it by; `bodyNodes`/`condNodes` are the reads of the
    /// old state this part replaces; `component` is a leaf's position among the loop's states.
    struct SplitPart {
        Type *type = nullptr;
        std::vector<size_t> steps;
        std::string name;
        bool split = false;
        std::vector<node_handle_t> bodyNodes;
        std::vector<node_handle_t> condNodes;
        std::vector<SplitPart> children;
        size_t component = 0;
    };
    /// Recognises a state that starts as an empty array and whose only use is appending one
    /// value per round, and gives the loop a collection slot for the appended values
    /// (design principles 4.3). The state itself stays: it is the value the program sees and
    /// the channel its gradient uses. The slot is an extra, internal output; a FILL (or an
    /// access, for one state) projects the loop's value back to the states alone. Must run
    /// before autodiff and before `std::opt`: both read the loop's shape. The body then gives
    /// the tuple of the next states and the appended values.
    ///
    /// `hasIterable` is the one fact of the loop the body's ports are read against: a `for` (or an
    /// ordered repetition) declares the round's element as its first port, a `while` does not, and
    /// the states follow it. `stateOrigin` is the source node the collection's FILL is filed under.
    /// The two together are what a caller that has no loop node yet -- the repetition built from
    /// an `each`-family node -- can give, so the recogniser has one caller shape, not two.
    ///
    /// `forceStates` is how many of the states the delivery reads as one row, and `rowRoot` is the
    /// tree those states were split out of: a head of several states hands out the tuple of them,
    /// and a struct state the struct itself, rebuilt from the parts a split made -- nesting
    /// included, which is why the tree is given and not the type alone. Only the caller knows what
    /// the program reads the loop as, so both are the caller's to give: the slot holds the round's
    /// value, and the parts alone would not be it.
    ///
    /// `noStateType` and `noStateValue` are the body's value for a head that declares no state: the
    /// positions it hands out are that value, and they make the one collection whose element it is.
    /// Null either way means the loop has no position to collect.
    std::vector<Type *> collectLoopAppends(
        const arm_ptr_t &body, bool hasIterable, const GCT::node_ptr_t &stateOrigin,
        const std::vector<Type *> &stateTypes, const std::vector<bool> &emptyInitial,
        size_t forceStates = 0, const SplitPart *rowRoot = nullptr,
        std::vector<bool> *sequenceFlags = nullptr, Type *noStateType = nullptr,
        node_handle_t noStateValue = nullptr);
    /// The PICK/JOIN pair of a branch on `condNode`. The arms come from the CASE children of
    /// `gct`, or, when `arms` is given, are those arms in order (built by buildArm).
    /// No arm is added to those the program wrote (design principles 4.1).
    /// `valueless` (with `arms`): the branch is an `if` without `else`, whose join takes no
    /// value from its arms.
    /// `firstCase`: the first CASE child the arms come from. The cases before it were already
    /// dispatched, so a guard that did not hold sends the value on to a branch over the cases
    /// from `firstCase` on, built exactly like this one.
    node_handle_t buildBranch(
        const GCT::node_ptr_t &gct, node_handle_t condNode,
        const std::vector<arm_ptr_t> *arms = nullptr, bool valueless = false);
    /// One case of a `match` whose cases carry guards: the form `buildCaseChain` lowers them
    /// in.
    struct CaseStep {
        GCT::node_ptr_t exec = {};       // the arm of the case: its region, and its body
        node_handle_t condition{};       // the test of its pattern, none for the case that ends
        GCT::node_ptr_t guard = nullptr; // its guard, when it has one
        std::function<void()> bind{};    // takes out the names its pattern binds, in the arm
    };
    /// Whether a CASE child of `gct`, from `first` on, carries a guard.
    bool hasGuardedCase(const GCT::node_ptr_t &gct, size_t first);
    /// The steps `steps` as one decision list, and the value of the `match`. A case is entered
    /// where the test of its pattern holds and, when it has one, its guard holds as well; the
    /// guard of a case whose pattern matched decides whether that case is taken at all, and the
    /// cases written after it are the `else` of its step, so a guard that does not hold leaves
    /// the value to them. The last step is the case
    /// that ends the list: it has no test of its own.
    node_handle_t buildCaseChain(std::vector<CaseStep> &steps, const GCT::node_ptr_t &origin);
    /// The general `match` `gct`, when its cases carry guards. It cannot be dispatched by case
    /// value alone -- the runtime branch takes the first arm whose case value matches and cannot
    /// be told to try the next when a guard refuses -- so it is one decision list over the cases
    /// in written order.
    node_handle_t buildGuardedMatch(const GCT::node_ptr_t &gct, node_handle_t condNode);
    /// The `bool` constant `value`, as a static data node registered against `origin`: the value
    /// a branch arm and a loop's condition both hand out where the program wrote none.
    node_handle_t staticBool(bool value, const GCT::node_ptr_t &origin);
    /// `!value`: a branch that gives true where the value is false, and false where it is true.
    node_handle_t negateCondition(node_handle_t value, const GCT::node_ptr_t &origin);
    /// Refuses the `match` `gct` when it can meet a value none of its cases matches: it has
    /// no `case _` and does not list both values of a bool (MatchWithoutDefault, an error).
    void requireMatchDefault(const GCT::node_ptr_t &gct, node_handle_t scrutinee);
    /// One branch arm, or the condition or the body of a loop (`kind`): a region of the current
    /// graph. Its body is the block `exec`, or what `body` builds (called inside the region's
    /// scope) when given; `exec` then only locates the region. `declare` is called first, inside
    /// the scope: a loop part declares its ports there.
    arm_ptr_t buildArm(
        const GCT::node_ptr_t &exec, const std::function<node_handle_t()> &body = {},
        runtime::GCRegionKind kind                     = runtime::GCRegionKind::Arm,
        const std::function<void(ArmBuild &)> &declare = {});
    /// The value a sync block hands back: a block that ends in a value gives it behind a `GATE`
    /// (visitExecNode), so the value the block is worth is the one the `GATE` forwards. Anything
    /// that is not a `GATE`, and a `GATE` with no input, is itself (design principles 3.4).
    node_handle_t behindSyncGate(node_handle_t value);
    /// Gives the arm `arm` the value `result` (the last expression of its body) unless a
    /// `return` has given one. `recordedType` is the checked type of the body's block when the
    /// checking stage recorded one; it is the block's value, so `void` there wins over the type of
    /// the node the last statement built (an assignment has no value).
    void setArmResult(ArmBuild &arm, node_handle_t result, Type *recordedType = nullptr);
    /// The arm enters the form `target` at its end (the `CAST` is part of the arm).
    void coerceArmExit(const arm_ptr_t &arm, Type *target, const GCT::node_ptr_t &origin);
    /// Gives arm `arm` the tuple its JOIN carries when the branch carries several declarations: the
    /// components in the join's order, filled in the arm's own region (the tuple is the arm's
    /// result, not a node of the branch's region).
    node_handle_t branchArmTuple(
        const arm_ptr_t &arm, Type *tupleType, const std::vector<node_handle_t> &components,
        const GCT::node_ptr_t &origin);
    /// Whether the branch `gct` stands where nothing takes its value: the statement whose value
    /// its block drops (visitExecNode), or a position written `void` (the value of a `return` in
    /// a function that returns nothing, the tail of such a body). A `let` without a type has no
    /// expected type either and does take the value, so a missing type is not this position.
    bool branchTakesNoValue(const GCT::node_ptr_t &gct) const;
    /// A statement whose parts are regions (a branch, a loop) takes its one place in the block's
    /// chain: it enters at `chainEntry` and the chain continues from `chainExit`.
    void chainStatement(node_handle_t chainEntry, node_handle_t chainExit);
    /// The names of a block that is not a graph (an arm).
    void enterBlockScope();
    void leaveBlockScope();

    // ---- The tagged forms `T?` and `T!` (design principles 3.7;
    // docs/design/evaluation/errors.cn.md 2). Each construct below is a branch on
    // the one-bit tag of a value; nothing here adds a node kind. ----
    /// `a ?? b`, `a !! b`.
    node_handle_t visitTaggedPickNode(const GCT::node_ptr_t &gct);
    /// `x!` (design principles 3.6): the value out, and the failure it carries raised as a fault.
    /// The tag `x` carries decides both the arm that raises the fault and the one that takes the
    /// value out, so both arms are made here.
    node_handle_t visitUnwrapPickNode(const GCT::node_ptr_t &gct);
    /// The fault `<kind>: <message>` of a value taken out by `!`: the call `fail(<kind>,
    /// <message>)` the program would write, built from the operands the branch already holds.
    /// `location` is the position the error value records, said beside the `!`; it is null where
    /// there is none, as when the taken value was `null`.
    node_handle_t faultNodeOf(
        node_handle_t kind, node_handle_t message, node_handle_t location,
        const GCT::node_ptr_t &origin);
    /// The value a declaration without a right side stands for: the C++ module's registered value.
    node_handle_t nativeValueNode(const GCT::node_ptr_t &gct, Type *declared);
    /// The pipe `x -> f` (design principles 3.6). The call is built with `x` as it is, and the
    /// overloads of `f` (their `when` conditions included) are asked first; when none takes it and
    /// `x` is a `T?` or a `T!`, the call takes the value out of `x` (peelPipeReceiver).
    ///
    /// Three builds of one call, told apart by `PipeState::mode`. `Detect` builds it as written and
    /// stops (PipeTagged) the moment its receiver turns out to be tagged, before any other argument
    /// is built. `Scratch` asks the overloads: the call is built in an arm that is dropped, so
    /// whatever the other arguments do is not done twice, and a refusal for want of an overload
    /// (PipeNoMatch) is the answer "no". `Direct` is the call built for real with the receiver as
    /// it is.
    class PipeNoMatch {};
    class PipeTagged {};
    enum class PipeMode : uint8_t { Detect, Scratch, Direct };
    struct PipeState {
        /// The call being built, the node standing for its receiver when the receiver has been
        /// taken apart (null before), and the receiver's node once it is built.
        GCT::node_ptr_t call        = nullptr;
        GCT::node_ptr_t replacement = nullptr;
        node_handle_t receiver      = nullptr;
        /// The receiver as the place it names (argumentPlaceOf), made with the receiver's node and
        /// handed on with it: its indices were evaluated then, and every build of the call reads
        /// them by name instead of evaluating them again.
        GCT::node_ptr_t place = nullptr;
        PipeMode mode               = PipeMode::Detect;
        PipeState *previous         = nullptr;
    };
    PipeState *pipe_ = nullptr;
    node_handle_t visitPipeLink(const GCT::node_ptr_t &call, const GCT::node_ptr_t &replacement);
    node_handle_t peelPipeReceiver(const GCT::node_ptr_t &call, node_handle_t receiver);
    /// Called where a call is refused for want of an overload (or of a `when` condition that
    /// holds): the pipe's call whose receiver is a tagged value does not report, it takes the
    /// receiver apart instead.
    void yieldToPipe(const GCT::node_ptr_t &call);
    /// `match x { case null => ..  case v => .. }` and `case error` / `case error e` over a tagged
    /// `x`.
    node_handle_t visitTaggedMatch(
        const GCT::node_ptr_t &gct, node_handle_t scrutinee, camel::core::type::TupleType *type);
    // ---- The enum (design principles 7.3). A value is a tag and the data of its variant; a
    // `match` reads the tag and takes the fields out in the arm of their variant. Nothing here
    // adds a node kind: the builder inserts the ordinary operators of operators/enum.h. ----
    /// The enum type a type name denotes: the declaration's own instance when the name is
    /// written without arguments. nullptr when the name denotes no enum.
    camel::core::type::EnumType *enumTypeOfName(const Reference &name);
    /// The enum type a written prefix names: a type the unit declares, or a type parameter of
    /// the generic instance being built, which its instantiation bound to an enum
    /// (`E::[v]` and `case E::[v]` in `func f::<E>(e: E)`).
    camel::core::type::EnumType *enumTypeOfPrefix(const std::string &written);
    /// The declaration, variant and tag that the written variant `Shape::Rect` names. False
    /// when the name is not a qualified name at all; an enum name whose variant does not
    /// exist is reported here.
    bool enumVariantOfName(
        const std::string &written, const GCT::node_ptr_t &origin,
        camel::core::type::EnumType *&type, size_t &tag);
    /// `Shape::Circle(1.0)`, `Shape::Rect { w: 1.0, h: 2.0 }`, `Shape::Empty`.
    node_handle_t visitEnumConstruction(
        const GCT::node_ptr_t &gct, camel::core::type::EnumType *type, size_t tag);
    /// `E::[key](p)`, `E::[key]()` and `E::[key]`: the variant is named by a compile-time key,
    /// and its payload is given whole. The enum path is `E`; the key is child 0 of the value
    /// (`E::[key]`), or of the call's callee (`E::[key](p)`).
    node_handle_t visitEnumVariantValue(const GCT::node_ptr_t &gct);
    /// The tail every variant construction shares, once its payload's fields are known: the
    /// instance type, the field types checked against the variant's, and the `oper::EnumMake`
    /// call. `display` is the variant as written, for the field-type diagnostic.
    node_handle_t finishEnumConstruction(
        const GCT::node_ptr_t &gct, camel::core::type::EnumType *type, size_t tag,
        const std::string &display, std::vector<node_handle_t> fields,
        std::vector<camel::core::type::Type *> fieldTypes);
    /// `match e { case Shape::Circle(r) => ... }`.
    node_handle_t visitEnumMatch(
        const GCT::node_ptr_t &gct, node_handle_t scrutinee, camel::core::type::EnumType *type);
    /// A call of the compiler's own operator `oper` over the given GCT operands (a DREF of the
    /// operator and the operands), built like any call. The operator is the built-in module's,
    /// found by the id the table fixed at start-up (there is no name lookup, so nothing the
    /// program declares under an internal name changes what the compiler emits).
    /// `typeArgument` is given as `f::<T>`, for an operator whose result type is decided by a
    /// type the program does not write. The operands are GCT nodes; the call is lowered as a
    /// written one would be.
    node_handle_t applyInternalOperator(
        camel::core::OperId oper, camel::core::type::Type *typeArgument,
        const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin);
    /// The same, for an operator group the program may overload (`__eq__`): the overloads of
    /// every layer are the ones a written call of the name would use (design principles 14.2).
    /// `operandTypes`, when given, is the type of each operand as the caller's own values know
    /// it (the operands of this call have no record of the checker's): the group of many rules is
    /// asked with them, and the rule it answers is written into the call.
    node_handle_t applyInternalOperator(
        const char *op, camel::core::type::Type *typeArgument,
        const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin,
        const camel::core::type::type_vec_t *operandTypes = nullptr);
    /// The call with the given callee DREF: what both applyInternalOperator forms make. `group`
    /// is the operator group the callee names, written into the call's record
    /// (`recordMadeCallOperator`).
    node_handle_t applyInternalOperatorCall(
        const GCT::node_ptr_t &callee, const oper_group_ptr_t &group,
        camel::core::type::Type *typeArgument, const std::vector<GCT::node_ptr_t> &operands,
        const GCT::node_ptr_t &origin, const camel::core::type::type_vec_t *operandTypes = nullptr);
    /// The type of a node whose value is of enum type: its result slot is of that type too
    /// (the operator's placeholder type is not what the value is kept as; a slot of a type
    /// the collector does not trace would hide the value's references from it).

    // ---- Conditions (design principles 3.7). `&&` and `||` are branches; a `T?` can
    // be compared with `null`; and where such a comparison is the condition (or an operand
    // `&&` joins in it), the name is a `T` in the arm that excludes null. Each is the
    // PICK/JOIN pair the equivalent `if` or `match` gives: nothing here adds a node kind. ----
    /// The branch of `a && b`, `a || b`, or of an `if` whose condition compares names with
    /// `null`. nullptr (nothing built) for any other branch, which visitPickNode builds.
    node_handle_t visitConditionPickNode(const GCT::node_ptr_t &gct);
    /// `x == null` / `x != null` (either order) whose record the checker wrote as the tag test:
    /// the test of the value's tag, a `bool`, negated when the written operator is `!=`. Where
    /// `x` has a type that is never null, the fixed result of the test, with a warning
    /// (NullTestNeverNull; design principles 3.7). nullptr when `gct` is not that call or its
    /// record does not name the tag test. A function of its own because the call it is asked
    /// from is the recursive step of a nested expression, whose frame must not grow.
    node_handle_t buildNullTest(
        const GCT::node_ptr_t &gct, const std::vector<Argument> &normInputs,
        const camel::core::type::type_vec_t &normInputTypes);
    /// The values a narrowing `if` binds its names to in the arm that excludes null: the name
    /// `x` in the then arm of `if x != null then ...` stands for one of these (design
    /// principles 3.7). A lookup that finds one of these nodes found a narrowed name;
    /// a declaration that shadows the name finds another node.
    /// Whether `expr` is a name narrowed to a `T` by an `if` around it (see narrowedValues_).
    bool isNarrowedName(const GCT::node_ptr_t &expr);
    /// `subject`, the left side `expr` of a construct written for a `T?` that cannot be null
    /// (a plain value, or the narrowed name of `isNarrowedName`), put back into `T?` so that
    /// the construct (`??`, a `match` with `case null`) applies to it exactly as it does to a
    /// `T?`, with a warning that its value is known not to be null (KnownNotNull; design
    /// principles 3.7). `construct` names the construct in the warning.
    node_handle_t reopenKnownNotNull(
        const GCT::node_ptr_t &expr, node_handle_t subject, const GCT::node_ptr_t &at,
        const char *construct);
    /// Warns about every `T!` that is evaluated in a body and that nothing takes
    /// (UnusedFallibleValue): a statement of a body, a block's statement, the arm of an `if`
    /// without `else`, and what a `main` without a declared return type ends with.
    void reportUnusedFallibleValues();
    /// Warns about every wait that nothing uses (UnusedWait): no value reads the moment it gives,
    /// and it is not a statement of a `sync` block, so by design principles 3.3 it is not executed.
    /// A wait is recognized by what its operator declares -- the result arrives later
    /// (`sem::OperatorSemantics::arrivesLater`) -- and not by the operator's name: `time:until` is
    /// the primitive a wait is written with and the first operator with the fact, and the `time`
    /// functions a program waits with are library functions on top of it.
    void reportUnusedWaits();
    /// Values dropped on purpose by `let _ = e`.
    /// The graph nodes that are stores, and which write each one is (AssignmentForm). Filled
    /// where a write's store is built: the report of a dropped value and the walk that runs after
    /// a body is built ask this, not the name of the operator the store calls.

    // ---- Operator overloads of the program (design principles 14.2) ----------------------
    //
    // `func operator +(a: V, b: V): V` declares a function under the operator's reserved name
    // (`__add__`). Unlike every other name, an operator does not take the first layer that has
    // it (local, this module, imported, built-in): its overloads from every layer are one set,
    // and a call takes the one overload of the set that accepts its arguments; two that do are
    // an error, as is an overload whose parameters a built-in or imported overload takes.

    /// The overloads of one operator visible at a use of it.
    struct OperatorOverloads {
        /// The program's own, from every enclosing scope and every module that exports some.
        std::vector<compile_graph_ptr_t> graphs;
        /// The generic ones (a head that declares type parameters), in this module and imported.
        std::vector<generic_template_ptr_t> templates;
        /// Those of the built-in module and of the C++ modules imported, one group.
        oper_group_ptr_t ops;
        /// The module each imported overload comes from, for diagnostics (absent: this one).
        std::unordered_map<const void *, std::string> moduleOf;
        /// The name the set is of: what the reports call it. A set gathered for a name can have
        /// no operator group (`count` is a function of a module and not an operator), and the
        /// name is then the only thing the set is known by.
        std::string name;
    };
    /// The DREF of an operator (`__add__`) whose set has overloads of the program, with that
    /// set. A DREF of an operator without any is an ordinary DREF to the operator group.
    /// The `!=` operators whose overloads (in operatorOverloads_) are those of `==`: an
    /// overload of `==` gives `!=`, the negation of its result (design principles 6.3).
    /// The generic overloads of an operator declared in this module, each with the scope it
    /// was declared in (visible from that scope and the scopes inside it).
    std::unordered_map<
        std::string, std::vector<std::pair<template_scope_ptr_t, generic_template_ptr_t>>>
        operatorTemplates_;
    /// Signatures already checked by rejectOperatorConflict (a function is declared ahead and
    /// then defined).

    /// Collects the overloads of the operator `group` visible here.
    OperatorOverloads operatorOverloadsOf(const std::string &group);
    /// The one overload set `name` stands for when a body-less `from` declaration of it and a
    /// declaration of it with a body are both THIS layer's (design principles 9.4): the rules of
    /// its operator group and the functions its body declarations make, as the candidates of one
    /// call. The two used to be two pools of which the name lookup kept the one it found first --
    /// a declaration with a body hid the operator group of the same name, so a call only the
    /// declaration took found no function at all.
    ///
    /// Only this module's layer is gathered: design principles 14.2 gives a name the first layer
    /// that has it, and the layers are not one set (an operator's is the exception, and
    /// `operatorDrefOf` takes every layer for it). A name of a layer below -- the prelude's
    /// `filter` and `map` among them -- answers only where this module has no such name.
    ///
    /// Nullopt when either side is absent: a name with no operator group is resolved as the
    /// functions it declares, exactly as before.
    std::optional<OperatorOverloads> mergedOverloadsNamed(const std::string &name);
    /// The overload set one layer's entity stands for: the entity a module exports under a name
    /// is one name's whole set (6.4; `ProgramExports::exportedEntity`), so it may carry the rules
    /// of a body-less `from` declaration and the functions of the same name with a body at once,
    /// and a call site that took one half of it was taking one half of the name.
    ///
    /// Nullopt when the entity carries one form only: the plain branches of `resolveDRefNode`
    /// resolve a group, a set of functions or a template on their own.
    std::optional<OperatorOverloads> overloadsOfLayer(const camel::core::module::entity &e);
    /// What one entity carries of a name, into a set being assembled: the rules of its body-less
    /// `from` declaration, the functions of the name with a body, the generic ones. Unlike
    /// `overloadsOfLayer` it asks for no completeness: a caller joining two halves of one layer
    /// needs each half as it is, and one half alone is what an entity of one form holds.
    void gatherOverloads(
        const camel::core::module::entity &e, OperatorOverloads &out, bool includeTemplates = true);
    /// Keeps an operator group the checker gathered its candidates from alive with the program:
    /// a typed call records the group it was resolved in, and a unit's body may be built after
    /// the check that typed it has been replaced (a pending read runs a check of its own).
    void keepCheckedOperatorGroup(const oper_group_ptr_t &group);
    /// The built-in layer's name, assembled from the two places its halves live: the rules of the
    /// built-in module's group of `name` and the functions the prelude declares under it. The
    /// prelude IS the built-in layer (design principles 14.2), and a `from` declaration of the
    /// prelude installs its rules into the built-in group rather than keeping them
    /// (`builder_modules.cpp`, the `preludeModule` branch), so `filter`, `map`, `len` and `fold`
    /// are one set here -- the array's function and the range's, not one of the two -- even
    /// though a lookup that reads one half alone reports the other's argument types as unfitted.
    ///
    /// `answered` is the entity the layer already answered with, so nothing that entity carries
    /// is lost; the prelude's and the built-in module's forms of the name are added to it.
    /// Nullopt when the assembled set has no rules to choose among or no function to choose.
    std::optional<OperatorOverloads>
    builtinLayerNamed(const std::string &name, const camel::core::module::entity &answered);
    /// The entity a name the current module imports stands for in this program
    /// (ProgramExports::importedEntity): the import bindings resolved against this program's
    /// exported entities. The same module in two programs may see different graphs (task).
    std::optional<camel::core::module::entity> importedEntity(
        const Reference &ref,
        camel::core::module::ImportLayer layer = camel::core::module::ImportLayer::All) {
        return program_->exports_->importedEntity(*module_, ref, layer);
    }
    /// A name the prelude exports, as the last layer carries it: the prelude is the built-in
    /// module's declaration file, and what it exports is what every module has unasked
    /// (design principles 14.2, layer 5). Null for a name the prelude does not export, for a
    /// tag (a tag does not enter the value namespace, 6.2), and inside the prelude itself,
    /// whose own names are layer 2.
    std::optional<camel::core::module::entity> preludeEntity(const std::string &name);
    /// What a value name stands for, before `resolveDRefNode` turns it into a DREF: the
    /// declaration the name names, and the form the DREF is built from. The rows of
    /// `name_layers.h` are read in `name_resolver.cpp`; this is the answer they return.
    struct ValueLookup {
        enum class Form : unsigned char {
            None,
            Node,
            Overloads,
            Generic,
            Decorated,
            Graphs,
            Native,
            Entity,
            Opened,
        };
        Form form = Form::None;
        /// `Node`: the node the local or top-level value binds (null when unassigned).
        node_handle_t node = nullptr;
        /// `Overloads`: the functions and rules one name stands for.
        std::optional<OperatorOverloads> overloads;
        /// `Generic`: the template, or the group of them.
        generic_ref_t generic;
        /// `Decorated`: the graph the decorators made.
        compile_graph_ptr_t decorated;
        /// `Graphs`: the function graphs the name stands for.
        graph_set_ptr_t graphs;
        /// `Native`: the C++ module's own entity (an operator group or a constant).
        camel::core::module::entity native;
        /// `Entity`: the import's entity (empty when the row holds the name but the module does
        /// not export it).
        std::optional<camel::core::module::entity> entity;
        /// `Opened`: a name of this module a `using namespace` opened.
        std::string openedName;
        /// Whether a row of the name order (an import) answered. `builtinLayer` says whether the
        /// row that answered is the built-in layer.
        bool importedName = false;
        bool builtinLayer = false;
    };
    /// The rows of `name_layers.h` in `name_resolver.cpp`: the scopes' own names, then the rows
    /// the table lists, answered in its order from this module's imports and `using` frames.
    ValueLookup resolveValueName(
        const std::string &written, const std::string &preludeName, const GCT::node_ptr_t &at);
    /// The type an imported name stands for. A type declaration is the module's own and the
    /// same in every program, so this does not consult the program's table.
    std::optional<Type *> importedType(
        const Reference &ref,
        camel::core::module::ImportLayer layer = camel::core::module::ImportLayer::All) {
        return module_->getImportedType(ref, layer);
    }
    /// The overloads of `group` the current module imported
    /// (ProgramExports::importedOperatorOverloads), the operator groups merged into one;
    /// computed once per module and operator (the module changes while an instance of an
    /// imported generic function is built).
    const OperatorOverloads &importedOperatorOverloadsOf(const std::string &group);
    /// The overloads of `group` the prelude declares with a body
    /// (ProgramExports::exportedOperatorOverloads of the ambient layer): the layer a name needs
    /// no import for, and the one the import sets do not bring. Computed once per operator: the
    /// prelude does not change while a program is built.
    const OperatorOverloads &
    preludeOperatorOverloadsOf(const std::string &group, bool fromInsidePrelude = false);
    /// The two types the range conversion is declared with, and the declaration itself, read once
    /// (`rangeValueType`).
    /// The prelude's `range_count(r)` and `range_nth(r, k)`: how many rounds a range value makes
    /// and the integer of round k. An EACH over a range that is not written `a .. b` takes both.
    /// The prelude's `shortest(a, b)`: of two counts, the shorter. A repetition whose space is a
    /// tuple of sequences runs as many rounds as its shortest component has elements, and that is
    /// the count this helper answers; a helper that answers nothing is retried until the prelude is
    /// read, as the range helpers above are.
    compile_graph_ptr_t shortestGraph();
    /// The nodes the interval reading of `a .. b` made (graph, node): the ones whose two bounds are
    /// the node's own inputs.
    /// The DREF for a use of the operator `group` (visitDRefNode).
    node_handle_t operatorDrefOf(const std::string &group, const GCT::node_ptr_t &gct);
    // ---- An operator of the module that declares the operand's type (design principles 7.7) --
    //
    // Names are looked up lexically where the expression is written; a value of a dependent
    // type variable is also operated on as its type's declaration means, so an instance looks
    // for the operator in the module that declares the operand's named type as well, not only
    // in the module the generic function is written in. What the caller imported is not looked
    // at. The types are concrete by the time an instance is built, so the modules are found
    // from the operand types.

    /// The modules whose overloads an operator call over these operand types may also use:
    /// for each named struct or enum type among the operand value types, the module that
    /// declares it (with the type's name as written), unless that is this module. Each module
    /// is the module itself, the one its declaration records (design principles 7.2), so no
    /// collection of loaded modules is searched by name to reach it. Empty outside a generic
    /// instance, and for anonymous, builtin and alias types, which have no declaring module.
    /// Duplicates (two operands of the same type) appear once.
    std::vector<std::pair<camel::core::module::Module *, std::string>> declaringModulesOf(
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The type of the elements a `for` over a value of `type` reads: an array's element type,
    /// else the element type of the stream the type's `__iter__` answers. This is the loop's own
    /// resolution asked for its answer alone (the loop builds the call it reads; this needs the
    /// type), and it is the one place the element type of a walked value is taken from -- a
    /// comprehension's element function and a call that applies a function to the elements both
    /// ask it, so neither says "the element is this" a second time. Null for a type nothing
    /// walks, and for a type that still has a type variable.
    camel::core::type::Type *walkedElementTypeOf(camel::core::type::Type *type);
    /// Adds what the declaring modules of the operands export as overloads of `group` to the
    /// set of `dref`, once each: an overload the module also imports (or one found by both
    /// routes) stays one candidate. `!=` takes the `==` overloads, as it does for the ones the
    /// program declares (design principles 6.3); `writtenGroup` is the group the program wrote,
    /// because the built-in rule's own group is already `==`'s and so does not say it by its
    /// name. Returns whether anything was added.
    bool addDeclaringModuleOverloads(
        node_handle_t dref, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, const std::string &writtenGroup);
    /// Whether a module that declares one of the operand types exports an overload of `group`
    /// (design principles 7.7). Asked before an operator DREF exists, for `+=`, which follows the
    /// plain operator (`compoundAssignmentByRebinding`) — together with the group's own rules
    /// and the program's, `plainOperatorAvailableFor`.
    bool hasDeclaringModuleOperator(
        const std::string &group, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// The scope the diagnostic names when no overload fits: the module the expression is
    /// written in, and the declaring modules of the operands. Empty when the declaring-module
    /// lookup does not apply, so that the diagnostic of an ordinary operator failure is
    /// unchanged.
    std::string operatorSearchScopeText(
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes);
    /// Whether the generic overload `tmpl` takes this call: its `with` parameters are supplied
    /// (or defaulted), its type variables bind to the arguments' types, every argument then fits
    /// its parameter, and its own `when` holds for the types those arguments bind. An argument
    /// that is a composite literal enters its parameter's type, as it does in a call (design
    /// principles 7.1). The operator path's fallback still reads this for a name it cannot settle
    /// from the record; the ordinary generic call path reads the checker's record instead.
    ///
    /// A false `when` makes this candidate inapplicable, not the call erroneous: the caller drops
    /// it and goes on to the others (design principles 6.4). The conditions it could not meet are
    /// appended to `unmetConditions`, which a caller that ends up with no candidate at all reports
    /// as what it filtered, rather than as a call that had none.
    ///
    /// When `rejectReason` is given, a candidate that does not bind writes there the sentence that
    /// says which argument (or with-argument) did not fit which parameter, with the bindings the
    /// candidate had reached, so a report of no candidate can carry the reason for each one.
    bool genericCandidateBinds(
        const generic_template_ptr_t &tmpl, const std::vector<Argument> &withInputs,
        const std::vector<Argument> &normInputs, const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, std::vector<std::string> *unmetConditions,
        camel::core::type::type_bindings_t *bound = nullptr, std::string *rejectReason = nullptr,
        bool rangesEnter = false);
    /// A candidate as a report names it: its name, its type, and the condition it wrote.
    std::string describeGenericCandidate(const generic_template_ptr_t &tmpl);
    /// OperatorOverloadConflict when the overload `funcType` of the operator `group` takes
    /// parameter types a built-in, C++ module or imported overload of it takes.
    void rejectOperatorConflict(
        const std::string &group, FunctionType *funcType, const GCT::node_ptr_t &gct);
    /// `export func operator ...`: exports the module's overloads of `group` (a generic one
    /// under `group#k`). Every module that imports this one, in any form, finds them there
    /// (Module::importedOperatorOverloads); they are not names an import lists.
    void exportOperatorOverloads(const std::string &group, camel::source::origin_id_t origin);
    /// True when the program has an overload of the operator `group` visible from `user`: the
    /// module's own declarations, the built scopes and templates, and the overloads its imports
    /// bring. The same question is asked before a graph is built (the type stage, with `user` the
    /// module being checked) and while it is built (the graph stage, with the current module).
    bool hasProgramOperatorOverloadsFor(
        const camel::core::module::Module &user, const std::string &group);
    /// True when the program has an overload of the operator `group` visible here.
    bool hasProgramOperatorOverloads(const std::string &group);

    // ---- Collections are not changed in place (design principles 14.5) --------------------

    /// The statement of the block being built whose value nothing takes: every statement but
    /// the last (which is the block's value), while it is visited. A call that is this
    /// statement may be a pure operation whose result is lost (rejectUnusedPureResult).
    const GCT::Node *unusedStatement_ = nullptr;

    //  ---- Comprehensions and static access (steps 3 and 4) ------------------------------
    //
    // `t.[n].[m]` inside a `static for` names the same parent once per inner round. The parent's
    // value does not change between the rounds of one expansion (the target is the same node:
    // a parameter or a `let`), so the second `t.[n]` would be a second ACCS on the same parent.
    // The access is remembered for the duration of the expansion and reused: a bound name and
    // the access written out build the same graph. Only an expansion reuses it; outside one the
    // cache is not consulted. Keyed by the target's draft node and the resolved field, both
    // already compared by identity; a target that makes a fresh node (a `var` read, a call)
    // therefore never matches an earlier round.
    size_t staticExpansionDepth_ = 0;
    /// The static expansion rounds the graph builder is in, outermost first: each static
    /// loop/`static for` round under its node, and each rest/with-rest expansion under its call
    /// node. A written `typeof` read while building a round is answered from the checker's record
    /// for this path (`TypedNode::typeofRoundTypes`), the same path the checker walked.
    std::vector<GCT::TypedTree::TypeOfRound> typeOfRounds_;
    /// The program's generics state, when the program has one; null before the first instance is
    /// asked for. The checker and the builder share it, and with it the round path a walk is in.
    camel::compile::typecheck::GenericsState *existingGenerics() const {
        return program_ != nullptr && program_->generics_ != nullptr ? program_->generics_.get()
                                                                     : nullptr;
    }
    /// The round path the current walk is in, held by the program's generics state; empty while
    /// the program has no generics state yet (and then there is no instance record to read).
    const GCT::TypedTree::TypeOfRoundPath &sharedRoundPath() const {
        static const GCT::TypedTree::TypeOfRoundPath none;
        const camel::compile::typecheck::GenericsState *state = existingGenerics();
        return state != nullptr ? state->roundPath : none;
    }
    struct TypeOfRoundScope {
        TypeOfRoundScope(Builder &builder, const GCT::node_ptr_t &node, uint32_t index)
            : builder_(builder), round{node, index} {
            builder_.typeOfRounds_.push_back(round);
            if (camel::compile::typecheck::GenericsState *state = builder_.existingGenerics();
                state != nullptr) {
                state->roundPath.push_back(round);
            }
        }
        ~TypeOfRoundScope() {
            if (camel::compile::typecheck::GenericsState *state = builder_.existingGenerics();
                state != nullptr) {
                state->roundPath.pop_back();
            }
            builder_.typeOfRounds_.pop_back();
        }
        Builder &builder_;
        GCT::TypedTree::TypeOfRound round;
    };
    /// An instance's own private records are keyed by the rounds of its body: the body the
    /// builder builds starts at its own root, not inside the round the call that asked for it
    /// stands in (the checker checks the copy the same way). The builder's stack and the shared
    /// program path are both put aside for the build and put back after it.
    struct InstanceRoundPathScope {
        Builder &builder_;
        std::vector<GCT::TypedTree::TypeOfRound> outerRounds;
        GCT::TypedTree::TypeOfRoundPath outerShared;
        explicit InstanceRoundPathScope(Builder &builder)
            : builder_(builder), outerRounds(builder.typeOfRounds_),
              outerShared(builder.sharedRoundPath()) {
            builder.typeOfRounds_.clear();
            if (camel::compile::typecheck::GenericsState *state = builder.existingGenerics();
                state != nullptr) {
                state->roundPath.clear();
            }
        }
        ~InstanceRoundPathScope() {
            if (camel::compile::typecheck::GenericsState *state = builder_.existingGenerics();
                state != nullptr) {
                state->roundPath = std::move(outerShared);
            }
            builder_.typeOfRounds_ = std::move(outerRounds);
        }
    };
    /// A path assignment (design principles 3.5): `v.f = e`, `v[i] = e`, `v[i].f += e`, any
    /// combination of fields and indices starting at a variable `v`. The whole value of `v` is
    /// rebound to a `set` chain:
    ///   ASSIGN(<path>, e)  ->
    ///   ASSIGN(Rebuilt, v,
    ///          LINK(__set_index__, v, i, LINK(__set_field__, v[i], f, e)))
    /// and nothing downstream learns that a field or an element was written. Returns nullptr when
    /// `gct` is not such a write.
    node_handle_t pathAssignmentOf(const GCT::node_ptr_t &gct);
    /// A write of a draft's own field (`d.exit = c`, `d.ports = ps`, `d.ports[i] = p`;
    /// `docs/design/graph-editing/edit.cn.md` 3): the draft is the `var` the edit block binds, the
    /// field is the member name written, and the write is the graph module's field operator
    /// (`draft_exit`/`draft_ports` read them, `set_draft_exit`/`set_draft_ports`/`set_draft_port`
    /// write them). The value enters the field's type (`Node`, `Node[]`), and a value of another
    /// type is refused with the write's own report. Returns nullptr when `gct` is not such a write
    /// (another target, a field of another type, a compound assignment).
    node_handle_t draftFieldAssignmentOf(const GCT::node_ptr_t &gct);
    /// The operator group the name `name` stands for here when it is an operator a module
    /// brings (the built-in module or an imported one) that nothing of the program shadows (the
    /// lookup order of visitDRefNode); nullptr otherwise.
    oper_group_ptr_t importedOperatorGroupNamed(const std::string &name);
    /// The built-in operator group `name` stands for, taken from the builtins module alone: the
    /// group the prelude's `from` rules joined (builder_modules.cpp, "the rules of the prelude join
    /// the built-in group of their name"). No scope is consulted, so no binding, parameter or
    /// import of the program can shadow it -- which is what a call the compiler wrote itself
    /// needs (`cast`, `copy`): the conversion a `var` binding makes is the language's, not the
    /// program's. nullptr when the builtins module exports no operator group under that name,
    /// which only a prelude missing its `from` declaration produces.
    oper_group_ptr_t builtinOperatorGroupNamed(const std::string &name);
    /// UnusedPureResult at the statement `stmt` when it is a call of an operator declared
    /// pure (`xs->append<5>` on its own line): the operation returns a new value and changes
    /// nothing, so the statement does nothing. `node` is what the statement built.
    void rejectUnusedPureResult(const GCT::node_ptr_t &stmt, node_handle_t node);
    /// The last statement of the body of each graph and the node it made: the value of the
    /// body. Where that value is dropped (a body declared `: void`, the element function of
    /// `foreach`, the arm of an `if` without `else`), rejectDiscardedValue checks it as a
    /// statement whose value nothing takes.
    ///
    /// The key names the body, not the address of the object that was the body: a loop's condition
    /// and body arms die when the loop is built, their addresses are handed to the bodies built
    /// after them, and an address-keyed map then read a dead body's last statement -- reporting a
    /// value the loop itself takes as one nobody took. An arm is named by `ArmBuild::bodyId` and a
    /// function body by its `GraphId`, which the program never reuses.
    struct BodyKey {
        bool arm               = false;
        const ModuleUnit *unit = nullptr; // the graph's unit; an arm's own bodyId needs none
        std::size_t id         = 0;
        bool operator==(const BodyKey &other) const {
            return arm == other.arm && unit == other.unit && id == other.id;
        }
    };
    struct BodyKeyHash {
        std::size_t operator()(const BodyKey &key) const {
            const std::size_t u = key.arm ? 0 : std::hash<const void *>{}(key.unit);
            return std::hash<std::size_t>{}(key.id * 2 + (key.arm ? 1 : 0)) ^ (u << 1);
        }
    };
    std::unordered_map<BodyKey, std::pair<GCT::node_ptr_t, node_handle_t>, BodyKeyHash>
        bodyValueStatement_;
    /// The last statement of the block visitExecNode finished most recently, and its node.
    std::pair<GCT::node_ptr_t, node_handle_t> lastBlockStatement_{};
    /// A `fail` written in a block with statements after it, and those statements (design
    /// principles 3.6): a `fail` never returns, so where it is
    /// executed nothing after it in the block is reached. Whether it is executed is decided when
    /// the body is complete, not where the block is built: a `fail` whose value nothing wants
    /// does not run, and the statements after it are reached then (FailNotExecuted and the walk
    /// over `needed` in reportDroppedEffects answer that question). Recorded per graph so that
    /// the decision reads the same walk.
    struct StatementsAfterFail {
        compile_graph_ptr_t graph;
        node_handle_t fail = nullptr;
        std::vector<camel::source::origin_id_t> statements;
    };
    std::vector<StatementsAfterFail> statementsAfterFail_;
    /// UnusedPureResult at the last statement of the body of `graph` when it is a call of a
    /// pure operator: the body's value is dropped where `graph` is used (see above).
    void rejectDiscardedValue(BodyKey body);
    /// The key of a body being built: the arm that is being built, else the graph of the function.
    BodyKey currentBodyKey() const;
    /// The key of a `DraftGraphBuilder`'s body.
    BodyKey bodyKeyOf(const DraftGraphBuilder *graph) const;
    /// The graph of each function written in place (a lambda), by its construction node.
    /// Binds `node` to a fresh name no program can write, so that arms can capture it.
    std::string bindTemporary(node_handle_t node);
    /// The call `oper(<name>)` of one of the built-in operators over tagged values, by the id of
    /// the compiler's own operator (`oper::TagIsNull` and the like; internalOperatorDref).
    node_handle_t applyTagOperator(
        camel::core::OperId oper, const std::string &name, const GCT::node_ptr_t &origin);
    /// The call `<op>(<name>)` of a group the program may overload (`__not__`).
    node_handle_t
    applyTagOperator(const char *op, const std::string &name, const GCT::node_ptr_t &origin);
    /// The call with the given callee DREF: what both applyTagOperator forms make. `group` is the
    /// operator group the callee names, written into the call's record (`recordMadeCallOperator`).
    node_handle_t applyTagOperatorCall(
        const GCT::node_ptr_t &callee, const oper_group_ptr_t &group, const std::string &name,
        const GCT::node_ptr_t &origin);
    /// Writes the operator a compiler-made call resolves to into the record of the call node.
    /// The node is made by the compiler, not written by the program, so the type-checking walk
    /// never reaches it and it has no record; the grouped call path would answer its selection a
    /// second time. The groups these calls name (a tag check, `to_range`, `fail`, a write's
    /// index) hold one rule each, so the rule is the answer and is written where the node is
    /// made. A group with any other shape states no answer here.
    void recordMadeCallOperator(const GCT::node_ptr_t &call, const oper_group_ptr_t &ops);
    /// Writes the function a compiler-made call resolves to into the record of the call node.
    /// A binding the checker decided (`f<w>` as a value, a rule name read as a value) builds a
    /// forwarding call the type-checking walk never reaches; the binding's own record decides it,
    /// and this call only carries that decision. `source` is the record of the binding's source
    /// expression, whose declaration identity the call's graph list is matched by; null when the
    /// name carries one graph. The forwarder passes every value it binds as an argument, so the
    /// record fills no default.
    void recordMadeCallSelection(
        const GCT::node_ptr_t &call, const GCT::TypedTree::TypedNode *source,
        const camel::core::type::FunctionType *signature = nullptr);
    /// A CAST of `value` to `target`, made by the compiler (no conversion rule is consulted).
    node_handle_t
    castNodeTo(node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// **Entering**: the step the compiler inserts to make two types meet, written as the operator
    /// it is (`enter::<T, U>` of the prelude). It always succeeds and it asks no safety table
    /// (design principles 7.1, "entering is not a conversion"); a conversion the *program* writes
    /// is `conversionNodeOf` below, which is `:op/cast` and does check the pair.
    ///
    /// The caller is `castNodeTo`, which first asks `Type::castEntersFrom` and refuses the program
    /// where the step could fail. Call this one only for a step that relation admits.
    ///
    /// `sourceType` names the type that enters where the node's value type is not the answer: a
    /// **cell** is not a value, so a `var` argument enters a `var` port as the cell it is
    /// (design principles 3.5). Left out, the source is the value type of `value`.
    node_handle_t enterNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin,
        camel::core::type::Type *sourceType = nullptr);
    /// A conversion written as the operator it is (`cast::<T, U>` of the prelude): an OPER
    /// node whose written type arguments are the operand's type and the target, and whose result
    /// type is the target. Where no declaration answers -- a program that shadows `cast` -- the
    /// call is still written, by its URI (`:op/cast`), which no name in scope can shadow.
    node_handle_t conversionNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// The shape check the compiler makes where a shape is not in the type (design principles 7.4):
    /// the value checked against the extents the call bound, or against the element of an open rank
    /// it is read as (`T[..]` -> `T`, where the rank is the value's), handed on when it has that
    /// shape and stopping the program where it does not. An OPER node of `:op/refine_extent`, an
    /// operator of the compiler's own -- no program declares or writes it -- and **not** a
    /// conversion: `:op/cast` is the one the program wrote, and a graph that holds this URI says
    /// the compiler put the check there. Its record states `panic`, so a reader of the graph sees
    /// that it can fail.
    node_handle_t refineExtentNodeOf(
        node_handle_t value, camel::core::type::Type *target, const GCT::node_ptr_t &origin);

    /// A construction written as the operator it is (`fill::<T, ...F>` of the prelude): an OPER
    /// node whose ordinary operands are the template the compiler made and then the values, in
    /// component order. Nothing about a construction configures the call -- `with` is what says
    /// which function this is -- so the whole call is ordinary parameters: the declaration says so,
    /// and the order the components are written in is the operand order. `target` is the type being
    /// made and the values' types are the declaration's `...F`. Falls back to the same call
    /// written by the operator alone (`GraphDraft::addConstruction`) where no declaration answers.
    node_handle_t fillNodeOf(
        node_handle_t tmpl, camel::core::type::Type *target,
        const std::vector<node_handle_t> &values,
        const std::vector<runtime::gc_slot_idx_t> &slots = {});
    /// A member read written as the operator it is (`access::<T, U>` by place, `access_key::<T, U>`
    /// by name, of the prelude): an OPER node whose first ordinary operand is the place or the name
    /// -- a constant of the program, so a DATA node -- and whose second is the value it reads,
    /// which is the order the declaration writes. `target` is the member's type and the value's
    /// type is the aggregate's; the two are the call's written type arguments. Falls back to
    /// `addMemberReadNode` where no declaration answers, so a read the rule does not cover keeps
    /// the node kind it had instead of disappearing.
    node_handle_t memberReadNodeOf(
        node_handle_t value, camel::core::type::Type *target, uint32_t at,
        const GCT::node_ptr_t &origin = nullptr);
    node_handle_t memberReadNodeOf(
        node_handle_t value, camel::core::type::Type *target, const std::string &key,
        const GCT::node_ptr_t &origin = nullptr);
    /// The range type and the array of integers it converts to, read from the one conversion the
    /// library declares for it (`to_array` in the prelude): the parameter type and the exit type
    /// of that declaration. A range is a value of its own type, and the array is what a position
    /// that expects it materializes (design principles 7.4: `let xs: int[] = 0..n`). null inside
    /// the prelude's own build -- the layer the answer comes from -- and for a program built
    /// without it.
    camel::core::type::Type *rangeValueType();
    camel::core::type::Type *rangeArrayType();
    /// Fills the two above from that declaration, once (`rangeTypesRead_`).
    void readRangeConversion();
    /// Whether a value of type `value` reaches the array `param` through that conversion: the
    /// question a call asks before its callee is known (builder_call.cpp, enteringTypes), the
    /// same one `coerceTo` answers with the conversion itself. `param` states the array the
    /// conversion makes (`int[]`), or an array whose element a variable still holds (`xs: T[]`),
    /// where the variable takes that element.
    bool rangeEntersArray(camel::core::type::Type *param, camel::core::type::Type *value);
    /// The range `node` materialized as its array, by that same conversion. The call is written
    /// the way a program writes it (`to_array(r)`) except that its callee is the declaration
    /// itself and not a name of the program.
    node_handle_t rangeArrayNode(node_handle_t node, const GCT::node_ptr_t &origin);
    /// A range read as the stream of its integers: the loop the prelude's `range_stream`
    /// declaration builds, called through its own graph. The call is written the way
    /// `rangeArrayNode` writes the conversion to an array.
    node_handle_t rangeStreamNode(node_handle_t node, const GCT::node_ptr_t &origin);
    /// What a spread operand contributes to its position: an array or a stream as written; a
    /// string and a finite range as the array of their elements; an open-ended range as the
    /// stream of its integers. `streams` is set when the piece delivers as a stream, so the
    /// literal that holds it delivers a stream too. nullptr when the operand is not a sequence
    /// this build can spread.
    node_handle_t spreadPieceOf(
        node_handle_t operand, camel::core::type::Type *type, const GCT::node_ptr_t &expr,
        bool &streams);
    /// `s->followed_by<f>`: the stream of what `f` answers for the terminal value of `s`, lowered
    /// to a two-segment JOIN. The terminal is the value of a gate the second segment reads: the
    /// JOIN writes the value the first segment ends with into that gate before the second segment
    /// runs. `callee` is the `WITH` node that names `followed_by` and holds `f`.
    node_handle_t visitFollowedBy(const GCT::node_ptr_t &gct, const GCT::node_ptr_t &callee);
    /// An array `node` as the stream a position of `T..` accepts (design principles 5.1;
    /// docs/reference/streams.cn.md 2): the array is first read in the element type the position
    /// states
    /// (`T[]`), then wrapped by the prelude's `stream` declaration (`std:op/stream`), the node an
    /// explicit `stream(xs)` builds. An array enters a stream position by this insertion, not by
    /// a conversion of the stream type (`StreamType` accepts streams only). nullptr when the
    /// array cannot be read in the element type or the declaration cannot be resolved.
    node_handle_t streamNodeOf(
        node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// The terminal of the stream `node` and the number of elements that consumption delivered:
    /// `ending` is the compiler's own operator, with the result type `(terminal, int)`, and
    /// running it is one consumption of `node`. A consumer of the terminal reads member 0; the
    /// delivered-element count, from which "at least one" is its being nonzero, is member 1.
    node_handle_t endingNodeOf(
        node_handle_t node, camel::core::type::Type *terminal, const GCT::node_ptr_t &origin);
    /// A call of one of the prelude's range helpers (`rangeCountGraph_`, `rangeNthGraph_`) on
    /// `args`, written the way `rangeArrayNode` writes its call.
    node_handle_t rangeHelperCall(
        const compile_graph_ptr_t &graph, const std::vector<node_handle_t> &args,
        const GCT::node_ptr_t &origin);
    /// `node` where a value of type `target` is expected (design principles 7.5): `node`
    /// itself when its type is assignable; otherwise the value put into `T?` / `T!` (one
    /// CAST per level), `null` as a `T?`, or the empty literal `[]` given the element type of
    /// `target`. A literal whose value the target type can hold takes the target type (design
    /// principles 7.1: `let x: float = 1`, `return 2` under `f32`), and so does an array or
    /// struct literal: its elements (fields) are positions with an expected type. An array in a
    /// stream position is that array as the stream position it stands in (`streamNodeOf`).
    /// nullptr when the value does not enter (camel::core::type::entersImplicitly).
    node_handle_t
    coerceTo(node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// Applies the expected type of a position to the value built there, in the one place it is
    /// done: a value that names a generic function is instantiated for `expected`, then the
    /// value takes the type (coerceTo: literals, empty arrays, struct copies, `T?` / `T!`).
    /// nullptr when the value does not enter the type; callers that can report it do.
    node_handle_t checkValue(
        node_handle_t node, camel::core::type::Type *expected, const GCT::node_ptr_t &origin);
    /// Builds `gct` in a position that expects `expected`: the type is in force while the
    /// expression is built (a generic function value reads it), and checkValue applies it to
    /// the result. `expected` may be nullptr (no position).
    node_handle_t visitInPosition(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// The type-checking record of `gct`'s node in its own tree, or nullptr when the stage has
    /// no record for it (a construct outside the stage's coverage, a node another tree made).
    /// A record written by the type-checking stage is the answer; a node without one is still
    /// the graph builder's to type.
    const GCT::TypedTree::TypedNode *typedRecordOf(const GCT::node_ptr_t &gct) const;
    camel::core::type::Type *typedTypeOf(const GCT::node_ptr_t &gct) const;
    camel::core::type::Type *typedExpectedOf(const GCT::node_ptr_t &gct) const;
    /// The type a record states, read at the value its position has published: a function type
    /// the record wrote no clause for takes the clause the published type carries at that
    /// position (`fillOpenResources`), which is what the old binding path reads from the actual
    /// argument's type. A position still open stays open -- a resource variable, which is legal.
    /// The one place a record's type is read (`Builder::recordedType`).
    camel::core::type::Type *
    recordedType(camel::core::type::Type *recorded, const camel::core::type::Type *publishedValue);
    /// The position a call recorded for this argument, or nullptr when the call records none (or
    /// no call recorded this node). A call argument is built at this position and at no other.
    camel::core::type::Type *typedArgumentExpectedOf(const GCT::node_ptr_t &gct) const;
    /// A syntax copy of `gct` in the builder's own tree that keeps the checker's records: a node
    /// the builder copies only to build the same expression again (the value of a write, the
    /// target of a store, a place a path rebuilds) is the same expression in the same context,
    /// and its copy is given the record of the node it copies. One helper for every such copy
    /// (typed_tree.h: only a syntax copy of the same expression in the same context is given
    /// the original's record, by `adopt`).
    GCT::node_ptr_t cloneWithRecords(const GCT::node_ptr_t &gct);
    /// The literal at `gct` built as `expected` while it is made, so that no literal of its own
    /// type is left unused in the graph; nullptr when `gct` is not a literal that takes the
    /// type or the literal already is of it. Used by visitInPosition.
    node_handle_t literalDataInType(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// `value` as the struct type `target`, field by field and by name: a real copy, made when
    /// the fields are the same but not in the same order, or when a field type is refined. No
    /// copy is made when the layouts already agree (that conversion is a CAST, CastSafety).
    /// nullptr when `value` is not a struct whose fields are the target's fields, by name and
    /// with a field-by-field conversion for each. A named struct type is a copy of its fields
    /// in the declaration's order (design principles 7.2); an unnamed value may enter it this
    /// way, and an explicit `as` may convert between two named types this way.
    node_handle_t convertStructValue(
        node_handle_t value, camel::core::type::StructType *target, const GCT::node_ptr_t &origin);
    /// The constant an array / struct literal written at `origin` becomes when the position
    /// gives its elements / fields the type `target` (design principles 7.1): `f([1, 2])` with
    /// `f(xs: float[])`, `return { a: 1 }` under `{ a: float }`. nullptr when `node` is not a
    /// literal of that shape, or when a part of it cannot take the type it is given (a literal
    /// the type cannot hold is reported here).
    node_handle_t compositeLiteralInType(
        node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// Whether the array / struct literal written at `origin` can be given `target` as its type,
    /// with the same walk as compositeLiteralInType but without building the converted value and
    /// without reporting: an argument enters its parameter's type while overloads are tried
    /// (design principles 7.1), and the conversion — which may report a value that does not fit
    /// — is made once the callee is known (coerceTo). A value of the right kind that is out of
    /// the type's range still enters: it is the conversion that refuses it. An element that is a
    /// name is a value of its own type and does not enter; neither does one of another kind.
    bool compositeLiteralEntersIn(
        node_handle_t node, camel::core::type::Type *target, const GCT::node_ptr_t &origin);
    /// `data` with every element (field) in `type`, recursively; nullptr when a part of it is
    /// not a value of the type. The exact value an element was written as, kept by the GCT for
    /// a composite literal, is used rather than the double it was lowered to, so an element is
    /// rounded once (design principles 7.1).
    camel::core::data::data_ptr_t compositeDataInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin);
    /// The same walk as compositeDataInType for a literal that is not one constant: some of its
    /// elements are computed (`refNames` / `refTypes` are the names the GCT gave them and the
    /// types of the nodes they stand for, in the literal's reference order), and the elements it
    /// did write take the types `position` states for them — a tuple, array or struct field the
    /// position does not reach otherwise (design principles 7.1). A computed element takes no
    /// type from the position: it is checked against the type the position gives it, and, at an
    /// array element, a tuple element or a struct field alike, one that is not of that type is
    /// reported at the element itself (`ElementTypeMismatch`) — the argument position, the
    /// declaration position and the receiver of `->` then name the element the literal computed
    /// instead of ending in a call without a matching function. A field the literal computed
    /// takes the same path as an element, and a field of a struct whose fields are all computed
    /// is judged like any other. nullptr when the position does not fit the literal in any other
    /// way: another kind or shape, a struct field the position does not name, or a field whose
    /// type it does not state — the literal then keeps the type its own elements give it, and the
    /// place it was written in reports the mismatch. The converted literal is a value of
    /// `position` itself, a named struct type included (design principles 7.2).
    /// `refHoles` is where the computed elements sit in the literal's own type, parallel to
    /// `refNames`; on success `holeSlots` holds where they sit in `position`, which is what the
    /// fill of the value reads. An array and a tuple are positional, so the indexes are the same;
    /// the fields of a struct are the same by name but a named type states its own order (design
    /// principles 7.2), so the slot of a computed field is the field of that name in `position`,
    /// not the index it had in the literal's type.
    camel::core::data::data_ptr_t compositeWithHolesInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *position,
        const GCT::node_ptr_t &origin, const std::vector<std::string> &refNames,
        const camel::core::type::type_vec_t &refTypes, const std::vector<size_t> &refHoles,
        std::vector<size_t> &holeSlots);
    /// One element (field) of a composite literal as a value of `type`: the value itself when
    /// the type accepts it, the exact conversion when it is a literal (`written` is the
    /// element as it was written, when the GCT kept it: its value and its position), nullptr
    /// for a type a literal cannot be given this way (`T?` / `T!`, a shape that does not
    /// match). A value the type cannot hold is reported at the element's own position,
    /// quoting it as written.
    camel::core::data::data_ptr_t literalElementInType(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin, const GCT::Tree::LiteralElement *written = nullptr);
    // ---- Literals: the value as written, until the context gives it a type (5.1) ----
    /// The exact value of the expression `expr` when it is a literal: a numeric literal
    /// written in the program, or an expression of literals only that folds to one. A name
    /// bound to a constant is NOT one: a variable keeps the type it has.
    std::optional<camel::compile::literal::Value> literalValueOfExpr(const GCT::node_ptr_t &expr);
    /// The exact value of `gct`, a literal of the construction tree, when it has one.
    static const camel::compile::literal::Value *literalValueOfGct(const GCT::node_ptr_t &gct);
    /// The value as a constant of `type`. Reports SemanticDiag::LiteralNotRepresentable at the
    /// whole expression (the literal, or the expression it was folded from) and aborts when the
    /// type cannot hold it (a literal that does not fit its context is an error, not a value
    /// cut to size).
    node_handle_t makeLiteralNode(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin);
    /// The value as a constant of `type`, or nullptr when it does not fit (nothing reported).
    node_handle_t literalInType(
        const camel::compile::literal::Value &value, camel::core::type::Type *type,
        const GCT::node_ptr_t &origin, bool report);
    /// The value of a literal-only operator expression, computed exactly; nothing when `gct`
    /// is not one (a name, a call of a function, an operator the program overloads, a
    /// division by zero, a string). Used to fold an expression and to know what an operand is
    /// worth before the operator picks its types.
    std::optional<camel::compile::literal::Value> foldedLiteralValue(const GCT::node_ptr_t &gct);
    /// The constant a literal-only operator expression computes to, or nullptr when `gct` is
    /// not one. The value takes the expected type when it is numeric, and otherwise the type
    /// the checker recorded for `gct` (design principles 7.1). A value the type cannot hold is
    /// reported at `gct` and aborts.
    node_handle_t foldLiteralCall(const GCT::node_ptr_t &gct, camel::core::type::Type *expected);
    /// The design principles 7.1 resolution order for the operands of an operator: a literal
    /// operand takes the type of the other operand when that one is numeric, and then the
    /// value is converted exactly (an operand that does not fit is reported). With
    /// `anyOperatorCall`, a named operator call (`add(x, 2.0)`) is adapted as well; without it
    /// only the infix operators whose operands are related that way.
    void adaptLiteralOperands(
        const std::string &group, std::vector<Argument> &inputs,
        camel::core::type::type_vec_t &types, const GCT::node_ptr_t &call,
        bool anyOperatorCall = false);
    /// The return type the function around the current position declares (looking out of
    /// branch arms), or nullptr when it declares none.
    camel::core::type::Type *declaredExitTypeHere() const;
    /// The type a `return` here is expected to have (design principles 7.1): the declared
    /// return type of the function, or, for a `return` in a branch arm, the type the arm's
    /// position expects (the branch's expected type; nullptr when nothing expects one, and
    /// then the other arms decide through the join). The declared return type of the function
    /// is not the expected type of an arm's `return`: the value of an arm is the branch's, and
    /// the declared type is checked where the function itself returns
    /// (docs/reference/statements.cn.md
    ///  5).
    camel::core::type::Type *expectedExitTypeHere() const;
    /// What `return value` / `throw value` hands back: the value put into the declared
    /// `T?` / `T!`, or the failed form of the declared `T!`.
    node_handle_t adaptExitValue(const GCT::node_ptr_t &gct, node_handle_t value);
    /// `file:line:column` of an origin, for the `location` of an error; empty when unknown.
    std::string sourceLocationOf(uint64_t origin) const;
    size_t tagTemporaries_ = 0;
    node_handle_t visitAnnoNode(const GCT::node_ptr_t &gct);
    node_handle_t visitExitNode(const GCT::node_ptr_t &gct);
    /// Builds the statements of a block. `tailExpected` is the type of the position the block's
    /// last value stands at (a body's value; see visitBodyNode), nullptr when nothing expects a
    /// value.
    node_handle_t
    visitExecNode(const GCT::node_ptr_t &gct, camel::core::type::Type *tailExpected = nullptr);
    // The body of a graph (function, lambda, branch arm): a block of its own, whatever block
    // the function or arm is written in.
    node_handle_t visitBodyNode(const GCT::node_ptr_t &gct);
    // Makes `result` the result of `graph` when its body set none with `return`. `bodyOrigin`
    // locates the body: a body that gives nothing is judged against the graph's declared type
    // there (SemanticDiag::BodyGivesNoValue); 0 leaves that judgement out (a body whose value was
    // dropped on purpose, which declares none). `recordedType` is the checked type of the body's
    // block when it recorded one; the block's value is that record, so `void` there is a body that
    // gives no value even when the node its last statement built has a type.
    void setBodyResult(
        const compile_graph_ptr_t &graph, node_handle_t result, uint64_t bodyOrigin = 0,
        Type *recordedType = nullptr);
    /// Reports SemanticDiag::ArgumentNeedsConversion (and aborts) when the arguments of `call`
    /// fit exactly one of `candidates` but for types that leave open what a parameter fixes,
    /// i.e. when writing `as` at those arguments makes the call compile. Returns otherwise.
    void reportConversionGaps(
        const std::vector<std::pair<std::string, camel::core::type::FunctionType *>> &candidates,
        const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, const GCT::node_ptr_t &call);
    /// Reports SemanticDiag::ReturnTypeMismatch when `graph` declares a return type that the
    /// value it returns cannot be assigned to (the rule arguments are held to:
    /// Type::assignableFrom, no numeric conversion), or SemanticDiag::ReturnNeedsConversion when a
    /// conversion written with `as` leads there. `origin` locates the returned expression, or 0 for
    /// the function; `value` is the returned expression when it is known (its text is quoted in the
    /// suggested conversion).
    void checkDeclaredReturn(
        const compile_graph_ptr_t &graph, camel::core::type::Type *resultType, uint64_t origin,
        const GCT::node_ptr_t &value = nullptr);
    /// The effect facts one unit keeps: what each body of the unit's import-graph component
    /// reaches, which of its graphs are effectful, what an atomic block locks, and the walk that
    /// answers those questions. One analysis belongs to one strongly connected component; every
    /// member's builder reaches it through the component's leader. What a caller outside the
    /// component reads -- effectful and freely arranged graphs, body facts a record left, unit
    /// footprints and the group table -- is published on the program's tables, so no group enters
    /// another's bodies. Temporary readings a build makes while a body is still open stay visible
    /// per builder; after the settle no temporary reading is read.
    struct EffectAnalysis {
        using InProgressMap =
            std::unordered_map<DraftGraphBuilder *, camel::core::sem::ResourceSignature>;

        explicit EffectAnalysis(ProgramState &program);

        Builder *host_ = nullptr;

        // Where the result of a graph a cache hit left without a body comes from, what it
        // allocates and whether it reaches an atomic region, as its record carries them: the body
        // facts a caller reads before the body is loaded. A hit installs an entry for every
        // declared graph its record named; a placeholder without one is the compiler's own
        // defect, reported where the facts are read. A graph with no body and no entry is a
        // native function's declaration, which answers unknown (never fresh).
        std::unordered_map<DraftGraphBuilder *, runtime::GraphBodyFacts> &bodyFactsGraphs_;
        // What each graph of a settled unit reaches, read by a caller in another unit instead of
        // entering a body that unit already measured. The group a unit belongs to says whether a
        // graph is a callee from outside its import component or a member still being measured
        // with the caller.
        std::unordered_map<DraftGraphBuilder *, runtime::GraphFootprint> &unitFootprints_;
        std::unordered_map<const ModuleUnit *, std::size_t> &unitGroupOf_;

        // The builders whose body is open right now, each with its own reading of the bodies it
        // has entered: a recursive build reads its cycle's current value, and two builders of two
        // units do not lend each other that reading. A settle clears only its own builder's map.
        std::unordered_map<const Builder *, InProgressMap> inProgressReachByHost_;
        std::unordered_set<DraftGraphBuilder *> inferredSignatures_;
        bool measuredThroughOpenCallee_ = false;
        std::vector<ResourceConflict> resourceConflicts_;
        // What each block's statements reach, by the graph that owns it and in the order the
        // statements are written: the ordering pass takes the last as the block's end, and a node
        // from another graph would order this one after something it does not hold.
        std::unordered_map<
            DraftGraphBuilder *, std::unordered_map<uint32_t, std::vector<runtime::gc_node_ref_t>>>
            blockTailEffectsByGraph_;
        // The nodes each graph's exit depends on, computed once and kept as a fact.
        std::unordered_map<DraftGraphBuilder *, std::unordered_set<draft_node_ref_t>> neededNodes_;

        EffectAnalysis &withHost(const Builder &host) {
            host_ = const_cast<Builder *>(&host);
            return *this;
        }
        InProgressMap &inProgressReachFor(const Builder &host) {
            return inProgressReachByHost_[&host];
        }
        InProgressMap &inProgressReach() { return inProgressReachFor(*host_); }
        bool &measuredThroughOpenCallee() { return measuredThroughOpenCallee_; }
        std::unordered_set<DraftGraphBuilder *> &inferredSignatures() {
            return inferredSignatures_;
        }
        std::vector<ResourceConflict> &resourceConflicts() { return resourceConflicts_; }
        std::unordered_map<uint32_t, std::vector<runtime::gc_node_ref_t>> &
        blockTailEffectsFor(DraftGraphBuilder *graph) {
            return blockTailEffectsByGraph_[graph];
        }

        // The place `value` stands for when it is a value handed back for a `var` argument
        // (handedBackPlaces_): followed to the end of the chain, because a call of a call hands
        // back the same place again. True when it is one of those, and `place` is then that place;
        // false and `place` unchanged for any other value.
        bool placeOfHandedBack(
            const runtime::GraphTransaction &transaction, draft_node_ref_t value,
            draft_node_ref_t &place);
        std::optional<std::string>
        moduleVariableOf(const runtime::GraphTransaction &transaction, draft_node_ref_t port);

        // The walk of one body, in the named steps it is made of: the body's ports, the uses one
        // node adds, and the three node kinds whose resources are not their own type's -- an
        // operator, a direct call and a call through a value. Each step says whether the node could
        // be placed. Every step reads the graph through the transaction that owns it, never the
        // storage by name.
        void numberBodyPorts(
            BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            const FunctionType &type);
        /// A write of the draft through a handle the body computed (see the definition).
        void addDraftUseThroughHandles(
            BodyReach &walk, const camel::runtime::GraphTransaction &transaction,
            camel::core::sem::AccessMode mode,
            const camel::core::sem::ResourceModifiers &modifiers);
        void addParamUse(
            BodyReach &walk, size_t index, camel::core::sem::ResourceClass cls,
            const std::string &name, camel::core::sem::AccessMode mode,
            const camel::core::sem::ResourceModifiers &modifiers);
        void addAmbientUse(
            BodyReach &walk, const std::string &name, camel::core::sem::AccessMode mode,
            const camel::core::sem::ResourceModifiers &modifiers = {});
        // Records one access of a node to a resource named by a value (`BodyReach::touches`).
        void noteValueTouch(
            BodyReach &walk, camel::core::sem::ResourceClass cls, const std::string &name,
            camel::core::sem::AccessMode mode, draft_node_ref_t value,
            const camel::core::sem::ResourceModifiers &modifiers);
        /// Reads one node's resolved resources from the runtime walker into this body's reach:
        /// places each access on a parameter, a capture or a value key, and keeps the result-side
        /// facts the declaration check, atomic-block check and ordering read.
        void recordNodeResources(
            BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            draft_node_ref_t id, const runtime::NodeResources &read);
        // The key of the resource a handle value names (docs/design/evaluation/resources.cn.md 1):
        // the value itself, read through the nodes that only name the same value again (a GATE, a
        // COPY, and a result the operator says is the operand it was handed). Two uses with one key
        // reach one resource; two uses with two keys do not, which is what makes two references two
        // resources and keeps two operations on one reference in the order they are written. False
        // when the value cannot be pinned to one handle, which the caller records as reaching any
        // resource. The key of a `kDraft` access is the draft the handle belongs to, not the
        // handle's value. A read or a write on a handle taken from a draft is an access to that
        // draft, so `erase(n)` inside a callback and `commit(d)` beside it name one resource and
        // are ordered by it. The draft is not a value this body can point at -- the handle a
        // statement took from it is a node handle, and the walk cannot prove which draft a node
        // handle came from once it has been through a callback's parameter -- so every `kDraft`
        // access in one body is read as that body's draft: one key, which can add an order edge
        // between two accesses to the draft and never drops one. Two drafts open in one body are
        // read as one; that is the conservative side, and the side an undeclared operator already
        // takes.
        bool draftKeyOf(
            BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            draft_node_ref_t value, std::string &key);
        /// The key of the handle `value` names; with `root`, also the node the handle comes from
        /// once the gates, copies and results that only hand it on are looked through.
        bool handleKeyOf(
            BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            draft_node_ref_t value, std::string &key, draft_node_ref_t *root = nullptr);
        // The key a handle access puts on its body: the key of the container the handle names
        // (`handleKeyOf`), and an empty key when the value cannot be pinned to one handle. A handle
        // taken from a draft is an access to the draft instead: its key is the draft's one
        // key (`draftKeyOf`), chosen by the resource the access names (`kDraftResourceName`). One
        // reader for both, so a call site names its resource and not which key function to call.
        void handleAccessKey(
            BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            draft_node_ref_t value, std::string_view resourceName,
            camel::core::sem::AccessMode mode,
            const camel::core::sem::ResourceModifiers &modifiers);
        // How a node's result relates to its operands' resources, read from the operator or the
        // callee the node names -- the reading handleKeyOf needs to see through a value handed
        // back.
        std::optional<camel::core::sem::ResultAlias> resultAliasOf(
            DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
            draft_node_ref_t id);
        // One node's reach (or the nodes of the regions `regionOwner` owns, through nested
        // regions), assembled from the runtime's per-node reading (`runtime::resourcesOf`): an
        // operator's own signature, a callee's, and the signature of the function value a call
        // goes through. `nullopt` when a node cannot be placed at all. With `only`, one node's own
        // reach, which is what tells apart a use the clause names from one it does not. With
        // `regionOwner`, the operations a repetition runs belong to the repetition's reach while
        // its own node says only what pulling its iterable reaches. With `withoutOpenCallback`, the
        // classes and external flag an open callback contributed are left out of the answer: the
        // declaration comparison and its origin search read that part. With `ordering`, the
        // resources the walk named by value and the laws and reference values they came with: the
        // ordering of one resource's effects reads what a signature does not name. A whole body is
        // read by `runtime::footprintOf`.
        std::optional<camel::core::sem::ResourceSignature> nodeReachOf(
            DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only = std::nullopt,
            NodeOrdering *ordering                      = nullptr,
            std::optional<draft_node_ref_t> regionOwner = std::nullopt,
            bool withoutOpenCallback = false, const runtime::ResourceOwner *owner = nullptr);
        // A function or generic instance whose exit type is an open stream
        // (docs/reference/streams.cn.md 4): its resource variable is resolved from the value it
        // returns, not from what defining the function reaches. A returned stream parameter or
        // already concrete stream carries its own resources; a returned `each`/`loop` stream is
        // measured at that node and in the regions it owns, because pulling it runs those
        // operations. A returned branch joins the resources of every arm, recursively through
        // nested joins, because the selector does not narrow what the chosen arm may reach. A value
        // whose own type is still open keeps the open signature.
        void resolveOpenReturnStream(const compile_graph_ptr_t &graph);
        // A repetition's delivered stream has the resources its space, body and condition reach:
        // pulling it runs all three. Its type is filled from that union once the body is built,
        // whether or not the function returns it. Only resources a stream type cannot name (a
        // parameter or a captured value) leave the stream open; named ambient resources and
        // classes are carried. A JOIN runs its segments, so it is measured by the same walk.
        // The early walk runs on the repetition just built through `writeRepetitionResultType`;
        // the walk at the end of the body runs for every function before its clause is checked.
        void resolveRepetitionStreamResources(const compile_graph_ptr_t &graph, bool early = false);
        // One just-built repetition node: settle its stream resources and write the filled result
        // type. `early` leaves a class open for the walk at the end of the body.
        bool settleRepetitionStreamNode(
            const compile_graph_ptr_t &graph, node_handle_t node, bool early);

        // A callee the compiler holds no recorded or measured summary for although its unit came
        // from the cache: an instance or subgraph of a hit unit, or a placeholder the record left
        // without facts. Its call is read as touching every resource, never as pure. Both readers
        // of the callee's summary ask this one question, and each ask counts under
        // `cache.hit.no-summary`: a record names every fact for every graph it carries, so a hit
        // program is expected to count none, and a count is a gap in the record to report.
        bool cachedGraphWithoutSummary(DraftGraphBuilder *callee);
        bool recordResourceConflict(
            const camel::core::type::Type &left, const camel::core::type::Type &right);

        // The nodes a graph's exit depends on through data, control and sync edges, computed once
        // and kept as a fact: the dropped-effect report reads it instead of walking the graph.
        const std::unordered_set<draft_node_ref_t> &neededNodesOf(DraftGraphBuilder *graph);
        /// Settles one atomic block of the unit being reported: the walk, its diagnostics and the
        /// lock set written into the block's region.
        void settleAtomicBlock(AtomicBlock &block);
        /// Whether a graph holds an atomic region, or a direct call of it names a function whose
        /// graph does (transitively). A hit leaves the callee's body unbuilt, so the fact its
        /// record carried answers for it (`bodyFactsGraphs_`); a placeholder without one is the
        /// compiler's own defect. A graph with no body and no record is a native function's
        /// declaration, which holds no atomic region of its own: the reading a cold compile gives
        /// a graph whose body does not exist when the caller is built. `settleAtomicBlock` and the
        /// record writer both ask this one question, so the diagnostic and the recorded fact agree.
        bool graphReachesAtomic(const compile_graph_ptr_t &graph) const;
        // Once a unit's bodies are built: reads each body's reach through the runtime's one walk
        // (`runtime::footprintOf`, over the bodies of this unit and the callees built before it)
        // and publishes it on the signature of a function that wrote no clause, so that the
        // signature stays the one place a function's resources are read from. A body that wrote a
        // clause keeps it; a reach the clause language cannot write (`anyOf`), or one that depends
        // on an open callback parameter, leaves the signature as it is. This reports nothing: it
        // runs before the module-by-module reporting begins.
        void publishInferredResources(ModuleUnit &unit);
        // Once a unit's effects have settled: keeps what each of its graphs reaches -- its
        // signature, result origin, allocation and atomic reach -- as the summary a caller in
        // another unit reads without walking the body again.
        void recordUnitFootprints(ModuleUnit &unit);
    };

    /// The state a program's build keeps, apart from the state of the unit being built: the modules
    /// of the program, the root graph their top graphs are assembled into, which unit owns which
    /// graph, the units the program holds, and the export table. A builder of a
    /// program holds exactly one of these; the units' builders of a compile per unit reach the same
    /// one, so what is true of the program is kept in one place and what is true of a unit is kept
    /// with the unit.
    struct ProgramState {
        explicit ProgramState(camel::core::module::ProgramExports *table) : exports_(table) {}
        // The scope trees keep their entered scopes and those scopes keep the trees, and generic
        // templates keep the scopes they were declared in; the unit builders hold the scopes while
        // they build. Once those builders are gone, the trees are released here.
        ~ProgramState();
        // ---- The modules of the program ----
        // The name tables of the program, read at each module's name phase: the declarations of
        // its top level and the one reading of its export set. The declaration and the build
        // read these tables for a name's form and where it comes from; the scopes hold handles.
        camel::compile::name::NameTable nameTable_;
        // The declaration templates of the program's modules, by function node: the name tables
        // name them and the graph builder pairs its own templates with them.
        camel::compile::TemplateStore templateStore_;
        // The operator groups the checker gathered its candidates from: a typed call records the
        // group it was resolved in, and a unit's body may be built after the check that typed it
        // has been replaced (a pending read runs a check of its own). The groups live as long as
        // the program whose units hold those typed trees.
        std::vector<oper_group_ptr_t> checkedOperatorGroups_;
        // The program's generic instances (the checked copies of generic bodies, one record per
        // canonical key). Made on first use; the table names declaration templates and outlives
        // nothing the program outlives, so it moves with the declaration-side program table.
        std::unique_ptr<camel::compile::typecheck::GenericsState> generics_;
        // The bridge from each declaration template to the graph builder's template registered
        // for its function node (the one transition until the builder reads the declaration side).
        std::unordered_map<const camel::compile::Template *, generic_template_ptr_t> girTemplates_;
        std::unordered_map<const camel::core::module::Module *, std::unique_ptr<ModuleUnit>> units_;
        // One build state per unit, made on first use and alive as long as the program: every
        // builder of the program reaches the same unit state.
        std::unordered_map<const ModuleUnit *, std::unique_ptr<UnitState>> unitStates_;
        // The modules in the order they were declared.
        std::vector<ModuleUnit *> unitOrder_;
        // The next id a compile-time unit top graph takes; its range is outside the program's.
        std::uint32_t nextUnitTopGraphId_ = kUnitTopGraphIdBase;
        // The top-level generic instances the build asked for, in the order they were made. A
        // unit's table row is read here; the body's rows are added to the same rows when it loads.
        struct GenericInstanceRecord {
            const ModuleUnit *owner                           = nullptr;
            const camel::core::module::Module *templateModule = nullptr;
            std::string templateName;
            std::vector<std::string> templateNamespace;
            std::string templateQualifiedName;
            std::string templateSignature;
            /// The template's ordinal among same-name, same-signature templates of its module.
            std::string templateOverload;
            std::string instanceName;
            std::string qualifiedName;
            std::string signature;
            std::string closedSignature;
            std::vector<std::string> typeArgs;
            std::vector<std::string> constArgs;
            /// The rest/with-rest call's expanded argument type table in the identity form: empty
            /// for every other instance. Part of the key (`encodeInstanceKey`).
            std::vector<std::string> expandedArgs;
            /// The two extra fields of a template written inside a body: the declaration node's
            /// identity and the key of the instance whose body it is written in. Empty for a
            /// module's top-level template. Part of the key (`encodeInstanceKey`).
            std::string declarationIdentity;
            std::string enclosingInstance;
            /// Every unit that asked for this instance, the owner first, by module identity.
            std::vector<std::string> requesters;
            compile_graph_ptr_t graph;
            bool named = false;
            /// An instance whose graph came from a cached unit's body: its graph is in the runtime
            /// program at this number, with no compile graph behind it. The template's module is
            /// named by the identity its instance key carries, which is a module this program may
            /// not hold; that text is what its manifest row names as the template's module.
            std::uint32_t loadedGraphNumber = 0;
            std::string loadedTemplateModuleKey;
        };
        std::vector<GenericInstanceRecord> genericInstances_;
        // ---- Which unit owns which graph ----
        // A graph belongs to the unit whose top graph encloses it: the unit top graph is its
        // outermost graph, and the root is the program's alone (the spliced copies of the units'
        // top-level values and the entry call). The ownership questions are answered by walking
        // the outer chain (`ownerUnitOfGraph`, `unitIndexOf`); no table repeats it.
        // The detached graph a declaration's default values are evaluated in (evaluateDefaults):
        // its nodes are dead after the one evaluation, and no emitted graph may carry them.
        compile_graph_ptr_t defaultsGraph_;
        // The top-level graphs that are instances of a generic function. Their body is the
        // template's, so the unit they belong to is the one that asked for the instance and the
        // file their nodes are written in is the template's: a reader that compares the two has to
        // know them apart from a graph a unit wrote.
        std::unordered_set<DraftGraphBuilder *> genericInstanceGraphs_;
        // Every graph built as an instance of a generic template, including the ones an ordinary
        // body asked for and that are nested in it. `genericInstanceGraphs_` holds only the
        // top-level ones whose ownership the root's manifest names; this set is the general
        // question "is this graph an instance's body?" for the checks that must treat one as the
        // template's body and not as a body its caller wrote.
        std::unordered_set<DraftGraphBuilder *> genericInstanceBodies_;
        // Every graph built as an instance of a generic function, normal and nested, by the
        // template it is an instance of. The check graphs of declaration checks are not here: they
        // are kept by their builder and reported through its root map.
        std::unordered_map<const DraftGraphBuilder *, const GenericTemplate *>
            genericInstanceTemplates_;
        // The origins of resource violations a check graph reported for a template. A concrete
        // instance of the same template reports an origin the declaration check already reported
        // only once; an origin only a concrete callback reaches is still reported here.
        std::unordered_map<const GenericTemplate *, std::unordered_set<camel::source::origin_id_t>>
            resourceViolationOrigins_;
        // The program's export table (see the constructor): the context's table, the one table of
        // the context's programs. Never at a module's table: that is the module's own (native)
        // declarations.
        camel::core::module::ProgramExports *exports_ = nullptr;
        // ---- The declarations the whole program shares: what its modules build ----
        // The top-level functions of every module by their graphs.
        std::unordered_map<DraftGraphBuilder *, TopLevelDeclaration *> topLevelFunctions_;
        // The fact store of the program's drafts (`Builder::openDraftFacts`): opened when the
        // first builder is made, told every draft as its constructor registers it, and asked for
        // the effects, arrangeable, chain place and footprint of the graphs being built. Its
        // `callee` and `functionTarget` hooks resolve a call through the drafts' owners, so the
        // graph a call names is answered before its body is built; `draftBodyAbsent` below says
        // that the body is not ready yet, and the closure walk anchors the target's revision so
        // the answer is computed again once it is built.
        std::shared_ptr<camel::facts::Store> draftFactsStore_;
        // Whether the body of a draft is done: a top-level function when its declaration is
        // `BuildState::Built`; any other body when its `bodyStates_` entry is `BodyState::Built`,
        // and a body with no entry here (a rule's draft, a graph built outside the walk) is ready
        // to read. A function being built (`Building`), or a declaration not built yet, is not.
        bool draftBodyReady(const DraftGraphBuilder *graph) const {
            if (graph == nullptr) {
                return false;
            }
            if (const auto known = topLevelFunctions_.find(const_cast<DraftGraphBuilder *>(graph));
                known != topLevelFunctions_.end()) {
                return known->second != nullptr && known->second->state == BuildState::Built;
            }
            const auto state = bodyStates_.find(const_cast<DraftGraphBuilder *>(graph));
            return state == bodyStates_.end() || state->second == BodyState::Built;
        }
        // The semantic bodies of the `#impl` functions of every module, by their graphs (design
        // principles 8.8): a direct call of the function is a call of the kernel instead; the
        // graph is kept for what asks to look inside (autodiff, fusion, export, a rule).
        std::unordered_map<DraftGraphBuilder *, ImplKernel> implKernels_;
        // The name the function of an `#impl` kernel is declared under, by the URI of the kernel
        // operator (`str:split` -> `split`): a message about a call that resolves in the kernel
        // says the declaration's name, because the kernel is private to the module that writes it
        // (design principles 8.8).
        std::unordered_map<std::string, std::string> implDeclaredNames_;
        std::unordered_map<const GenericTemplate *, ImplTemplateKernel> implTemplateKernels_;
        // The kernel facts the records state for non-generic `#impl` functions, by the unit whose
        // declaration rows state them: `resolveImplDeclarations` reads them when the unit is
        // declared from its record's facts (`builder_cache.cpp#declareUnitFromCatalogueFacts`).
        std::unordered_map<const camel::core::module::Module *, std::vector<ImplKernelRecordFact>>
            implKernelRecordFacts_;
        // The kernel facts each non-generic `#impl` function's declaration resolved, by the
        // function's graph: the row of the function states these
        // (`builder_declaration_facts.cpp#declarationInterfaceFacts`).
        std::unordered_map<DraftGraphBuilder *, ImplKernelDeclaration> implKernelDeclarations_;
        std::unordered_map<const camel::core::type::FuncTypeResolver *, NativeRuleCondition>
            nativeRuleConditions_;
        // The rules of the built-in operator groups the prelude's declarations claim, by group name
        // and then by URI: a group is read from the built-in module once, however many of its rules
        // the prelude declares.
        std::unordered_map<
            std::string,
            std::unordered_map<std::string, std::vector<camel::core::type::resolver_ptr_t>>>
            builtinRulesByName_;
        // What a declaration's condition answered for one set of type arguments, while declarations
        // are compared with the others of their name (declareNativeOperator): a condition is asked
        // once per type, however many declarations of its name it is held against. Keyed by the
        // condition node, the module it is read in and the bindings; only answers are kept, so a
        // condition that throws is asked again.
        std::map<
            std::tuple<const void *, const ModuleUnit *, camel::core::type::type_bindings_t>,
            WhenResult>
            declaredWhenAnswers_;
        std::unordered_map<node_handle_t, TopLevelValue> topLevelValues_;
        // What is being built on demand, outermost first: a top-level value or function. A value
        // asked for while it is in here depends on itself (ModuleValueCycle). It is the program's,
        // not a unit's: a value of one unit is built on demand while another unit's build asks for
        // it, so the stack a cycle shows up on crosses the units -- a per-unit stack would not see
        // the far end of such a cycle at all.
        std::vector<TopLevelDeclaration *> buildStack_;
        // ---- A builder per unit ----
        // What a unit's own build keeps is the unit's, not the program's: its tree, its
        // diagnostics, its scopes, the graph being built. A builder of its own holds exactly that,
        // so the unit's build never lends the state of the unit that asked for it. Made on first
        // use (builderFor) and alive as long as the program: a unit's graphs outlive the build that
        // made them.
        std::unordered_map<const ModuleUnit *, std::unique_ptr<Builder>> unitBuilders_;
        // ---- The units read back into this program ----
        // The link table of the units whose graphs came from a body. It is the program's, like the
        // ownership and numbering tables above; a unit's own row is in it after the link.
        camel::compile::cache::LoadedUnits loadedUnits_;
        // The runtime program whose loaded bodies are being linked, for the manifest's graph
        // reference rows when `loadUnitBodies` fills a unit again after the link (an instance the
        // build had not made). It is not a cache-body input: the rows read its graphs and are
        // thrown away; no manifest row is encoded.
        // program-holder-exempt: borrow-or-foreign-type -- names the runtime program the build in
        // progress is loading bodies into; the build owns it and clears the pointer when the load
        // ends.
        const camel::runtime::Program *runtimeProgram_ = nullptr;
        // The module cache belongs to the entry program's build: a library build or a program of
        // its own numbers its graphs afresh and is encoded without the entry program's numbers, so
        // it neither takes a body nor writes one. `cacheReadEnabled_` says a build of the entry
        // program is in progress; `cacheProgram_` says this program is the entry program's, which
        // is what lets the encoder load the accepted bodies and write the units it built. They are
        // program state because each unit is built by a builder of its own and every one of them
        // asks the cache, while the encoder asks from the entry builder.
        bool cacheReadEnabled_ = false;
        bool cacheProgram_     = false;
        // The entry program is being compiled: from the reading of its entry module's source to
        // the end of its build. Only then is a unit's record read before its source is parsed; a
        // library compiled afterwards, as a program of its own or into the program's tables,
        // reads its source as before.
        bool cacheEntryCompiling_ = false;
        // A program of its own is being compiled (compileAsProgram): the build that follows reads
        // no record, so a record whose functions are stated as facts cannot declare them its
        // functions have no declaration text. The unit is declared from its source instead.
        bool cacheOwnProgramCompiling_ = false;
        // Why a unit's declaration fell back to its source after the cache was asked, by the
        // stage that declined last (`cache.source.<why>`, cache.cn.md §4). Set by the declaration
        // readers and counted once when the source is read; a module no container answered for
        // (the entry, a first compile, the switch off) has no entry.
        std::unordered_map<const camel::core::module::Module *, std::string> cacheSourceWhys_;
        // The modules this program's source reads have rebuilt from their record's catalogue.
        std::unordered_set<const camel::core::module::Module *> catalogueDeclaredModules_;
        // The signature a catalogue operator row states. The rule made from the row and the
        // checker's candidate for it both ask this one cell, so the decode happens once, and the
        // counter `cache.claims.decoded` counts rows, not readers.
        struct CatalogueOperatorSignature {
            std::string encoded;
            // Set when the row's signature names a type of this program and was read while the row
            // was, with the unit's type table and declarations: the first question then answers
            // `value`, which is not null from the start.
            bool eager = false;
            std::once_flag once;
            camel::core::type::FunctionType *value = nullptr;
        };
        static camel::core::type::FunctionType *
        decodeCatalogueOperatorSignature(const std::shared_ptr<CatalogueOperatorSignature> &cell);
        // The prelude operator declarations a record states as facts: the row states the name, the
        // URI of the built-in operator it names, the encoded signature (resources included), the
        // operand counts and the row as written, and the declaration's text is neither parsed nor
        // lowered. The unit's declare gives the declaration its rule from here -- claiming a rule
        // of the built-in group when the group holds one for the URI, and being a rule of the
        // module's own group otherwise -- and the interface the unit writes back puts the row in
        // again as the record had it, so the declaration surface stays the one the record states.
        struct CatalogueOperatorFact {
            std::string name;
            std::string uri;
            std::size_t arity = 0;
            std::size_t with  = 0;
            std::string row;
            // Where the declaration sits in the module's source: the operator rows of the same
            // name the record writes as parsed and the source wrote before this row are
            // `parsedBefore`, and `sourceStart` is the offset the row's declaration begins at.
            // The rule of the fact joins the module's group of the name at that place, after
            // those parsed rules and after the facts whose declarations stand before it.
            std::size_t parsedBefore = 0;
            std::size_t sourceStart  = 0;
            // The row's signature, decoded the first time a rule made from the row or a checker
            // candidate for it asks; both read the one cell, so it is decoded once.
            std::shared_ptr<CatalogueOperatorSignature> signatureCell;
            // The declaration the row states, as a candidate identity: the record's rows are not
            // parsed into a declaration node, so the candidate names the declaration made here.
            // Made the first time a candidate asks for it; a row no site asks about makes none.
            std::shared_ptr<camel::compile::name::Declaration> declaration;
            // Whether the row declares a pass: a pass's rule publishes the signature the row
            // states as written, a native operator's the signature with its record's resources
            // (publishedNativeSignature).
            bool pass = false;
            // The signature the row states names a type of this program (`sigctx`): the row is
            // read with the unit's type table when the facts are declared.
            bool contextSignature = false;
            // The defaults the declaration writes, as the row states them (`-` when none): items
            // `w<index>=<word>` and `n<index>=<word>` in the parameter lists' order, the word a
            // scalar constant or `q` for a null. Read with the signature's parameter types when
            // the rule is made, and kept under the signature a call reads its defaults by.
            bool hasDefaults = false;
            std::string defaultFact;
            // The row's defaults as a checker candidate reads them: the declaration's nodes, made
            // once in a tree of the row's own (a fact row has no declaration node in a program's
            // tree), and the table candidate.defaults points at. Null until a candidate asks for
            // the row; a call that omits a defaulted slot is then judged as the declaration states
            // it, the way a source declaration's candidate is.
            std::shared_ptr<camel::compile::gct::Tree> defaultsTree;
            std::shared_ptr<camel::compile::gct::Tree::ParameterDefaults> defaults;
        };
        // One operator or pass row a record states as facts, made the same way by the rows path
        // and the facts path: the name, the URI of the built-in operator the row names, the
        // encoded signature entry in the cell its rule and a checker candidate for the row decode
        // once, the operand counts, the row as written and its place among the parsed rules of
        // its name. `Row` is the cache reader's catalogue row.
        template <typename Row>
        static CatalogueOperatorFact operatorFactOf(
            const Row &row, const std::string &entry, const std::string &declarationRow,
            std::size_t parsedBefore, std::size_t sourceStart) {
            CatalogueOperatorFact fact;
            fact.name                   = row.namesList.front();
            fact.uri                    = row.uri;
            fact.arity                  = row.arity;
            fact.with                   = row.with;
            fact.row                    = declarationRow;
            fact.parsedBefore           = parsedBefore;
            fact.sourceStart            = sourceStart;
            fact.signatureCell          = std::make_shared<CatalogueOperatorSignature>();
            fact.signatureCell->encoded = entry;
            fact.pass                   = row.kind == "pass";
            fact.contextSignature       = row.hasSigContext;
            fact.hasDefaults            = row.hasDefaults;
            fact.defaultFact            = row.defaultFact;
            return fact;
        }
        // The defaults a catalogue operator row states (`def`), read with the signature's
        // parameter types into the values a call fills an omitted parameter from: the item
        // `w<i>=<word>` is the i-th `with` parameter's and `n<i>=<word>` the i-th ordinary one's,
        // the word a scalar constant or `q` for null. The expression kept with each value is the
        // declaration's DATA node in `tree`, where a diagnostic about it and the value's origin
        // point. False when the fact names no value the parameter's type takes.
        static bool catalogueOperatorDefaults(
            const CatalogueOperatorFact &fact, camel::core::type::FunctionType *signature,
            GCT::Tree *tree, DeclarationDefaults &out);
        std::unordered_map<const camel::core::module::Module *, std::vector<CatalogueOperatorFact>>
            catalogueNativeOperators_;
        // The modules whose operator facts were declared: the facts are a unit declaration like
        // the nodes of its tree, read once, when the module is declared, however many times the
        // unit's declaration is added to afterwards.
        std::unordered_set<const camel::core::module::Module *> catalogueNativeOperatorsDeclared_;
        // The names a unit's pending rows share with its fact rows: the unit's declaration reads
        // their rows itself, before the interface it freezes and the hit row's rows are counted,
        // because a lookup of the name finds the fact declaration and never asks the pending store.
        std::unordered_map<const camel::core::module::Module *, std::vector<std::string>>
            eagerPendingNames_;
        // The rules made from such facts for the module's own operator group: they were checked
        // when the record was written, so the group takes them without asking their signatures
        // (OperatorGroup::addCachedRule).
        std::unordered_set<const camel::core::type::FuncTypeResolver *> cachedOperatorRules_;
        // The type table a unit's catalogue rows were read against, by module: a unit declared
        // from its record's rows keeps those rows as they were written, so the table their `sig`
        // indices name is carried into the unit's own table before anything new is added to it.
        std::unordered_map<const camel::core::module::Module *, std::vector<std::string>>
            catalogueTypeTables_;
        // The declarations rows a unit declared from its record's catalogue keeps, whether they
        // state its facts or its declaration text: the rows state the declarations themselves, so
        // the interface the declaration froze is already written from them and the unit's rows are
        // not read from its tree again.
        std::unordered_map<const camel::core::module::Module *, std::vector<std::string>>
            catalogueFactRows_;
        // The modules whose declaration catalogue was read from a record that states the
        // declarations as facts: their rows are the record's and none of them is parsed.
        std::unordered_set<const camel::core::module::Module *> catalogueFactModules_;
        // The declaration rows a unit declared from its record leaves to the unit's text, and
        // the declarations made from them so far: held by the module a lookup names the pending
        // name in (builder_cache.cpp, `PendingUnits`). The rows are the record's, carried as the
        // cache's own row type, which this header does not name.
        std::shared_ptr<void> pendingUnits_;
        // The trees an evaluation read a cached fact function's body into, each with the unit that
        // declared the function: a selected node in such a tree was written in that unit's module,
        // and the declaration-scope switch reads its names there as it does for a node of the
        // unit's own tree.
        std::unordered_map<const GCT::Tree *, const camel::core::module::Module *>
            evaluationTreeModules_;
        // The declared interface the record states for a unit whose declaration rows were left
        // pending (units.cn.md 6): the interface the unit froze while its rows are unread, so the
        // body build answers from the record's interface. The record's declared interface bytes
        // and fingerprint and the rows it states (the total the read-back reports), and the
        // settled interface and arrangement fingerprints the record carries: an importer's key
        // names the units its closure depends on by those two, and a pending unit publishes them
        // from its record as a declaration hit does.
        struct PendingDeclaredInterface {
            std::string bytes;
            std::string fingerprint;
            std::size_t rows = 0;
            // The rows of the record the unit is declared from so far: the fact rows and the
            // pending rows the lookups read (`decls=K/M`).
            std::size_t parsedRows = 0;
            std::string interfaceFingerprint;
            std::string arrangementFingerprint;
        };
        std::unordered_map<const camel::core::module::Module *, PendingDeclaredInterface>
            pendingDeclaredInterfaces_;
        // The record's own facts, decoded once per module when its record is first read in: the
        // rows, the types and signatures they state, the constants of the values, the defaults of
        // the rules, the tag and resource facts, and the reason the record does not read back
        // when one of its own parts fails. The facts read declares the unit from this decode and
        // the body read takes only a record decoded here; the structure is defined beside the
        // decode in builder_cache.cpp.
        struct DecodedRecord;
        std::unordered_map<const camel::core::module::Module *, std::shared_ptr<DecodedRecord>>
            recordDecodes_;
        // A tag or resource row a record states as facts: the declaration it stands for, in the
        // form its row gives. The rows are read before the module's names are read and their
        // declarations made there (`declareCatalogueAuxRows`), the place the source path makes
        // them; the tags and resources of a record are their rows alone.
        struct CatalogueAuxRow {
            std::string kind; // "tag" or "resource"
            std::string name;
            bool exported     = false;
            std::uint8_t on   = 0; // tag: the camel::core::tag::Positions bits
            std::uint8_t mods = 0; // resource: one bit per AST::kResourceModifierWords entry
            struct Param {
                std::string name;
                std::uint8_t kind             = 0;       // camel::core::tag::ParamTypeKind
                camel::core::type::Type *type = nullptr; // a Value parameter's type
            };
            std::vector<Param> params;
            std::vector<std::string> typeParams;
            std::vector<std::string> fparams;
            std::vector<std::string> aliases;
            std::vector<std::string> members;
            std::string when; // the tag's condition text; empty for none
        };
        std::unordered_map<const camel::core::module::Module *, std::vector<CatalogueAuxRow>>
            catalogueAuxRows_;
        // The modules whose tag and resource rows were declared from their record: the rows are
        // made once, and the declaration's own call to `declareCatalogueAuxRows` then finds the
        // module already holding them.
        std::unordered_set<const camel::core::module::Module *> catalogueAuxDeclared_;
        // The rows a unit's declaration catalogue is written from: a unit declared from its
        // record's facts writes the rows the record states, not rows read from its tree again.
        const std::vector<std::string> *
        catalogueStoredRows(const camel::core::module::Module &module) const {
            const auto found = catalogueFactRows_.find(&module);
            return found == catalogueFactRows_.end() ? nullptr : &found->second;
        }
        // ---- What is true of the program, kept once and reached by every unit builder ----
        // These are the build tables a graph, a declaration, a type or a body names: a unit's build
        // reads what another unit's build wrote and the link reads what every unit wrote, so they
        // live in the program's one state (the aliases at the foot of Builder reach them).
        // The facts a unit's effect analysis publishes for callers outside its import component:
        // what a cache record left for a graph, what a settled unit's graphs reach, and which
        // group each unit belongs to. They live here because they are the program's interface
        // between units, not one group's measurement; a unit's own needed nodes stay in its
        // analysis.
        std::unordered_map<DraftGraphBuilder *, runtime::GraphBodyFacts> bodyFactsGraphs_;
        std::unordered_map<DraftGraphBuilder *, runtime::GraphFootprint> unitFootprints_;
        std::unordered_map<const ModuleUnit *, std::size_t> unitGroupOf_;
        std::vector<ModuleUnit *> groupLeaders_;
        // The analysis of a builder that stands in no unit's context (a declaration check made
        // outside a unit): it reads and writes the same published tables and has no unit bodies.
        std::unique_ptr<EffectAnalysis> standaloneEffects_;
        // The capture sites of a builder outside every unit's context; a unit's sites live in its
        // group leader's capture state.
        std::unique_ptr<GroupCaptures> standaloneCaptures_;
        std::unordered_set<node_handle_t> topLevelEffectsReported_;
        std::unordered_set<const void *> failedBodies_;
        std::unordered_map<DraftGraphBuilder *, std::vector<CapturedValue>> capturedValues_;
        // A cached function graph's capture names, as its body recorded them (the declaration
        // identity of a top-level value, `moduleIdentity::name`), until the values they name are
        // built and the names become `capturedValues_` entries. Only a hit leaves names here;
        // `restoreCachedCaptures` takes them out.
        std::unordered_map<const DraftGraphBuilder *, std::vector<std::string>> cachedCaptureNames_;
        std::unordered_map<node_handle_t, node_handle_t> captureOriginOf_;
        std::unordered_map<node_handle_t, camel::source::origin_id_t> captureCheckerOrigins_;
        std::vector<std::unordered_map<node_handle_t, camel::source::origin_id_t>>
            captureCheckerOriginScopes_;
        std::unordered_map<DraftGraphBuilder *, const GCT::Node *> graphGctOf_;
        std::unordered_map<node_handle_t, std::string> originNames_;
        std::unordered_map<node_handle_t, std::string> moduleVariableResources_;
        std::unordered_map<node_handle_t, node_handle_t> machinePortOrigin_;
        std::unordered_map<DraftGraphBuilder *, compile_graph_ptr_t> decoratedOf_;
        std::unordered_map<std::string, compile_graph_ptr_t> operatorValueGraphs_;
        std::unordered_map<node_handle_t, std::vector<Argument>> boundWithArgs_;
        std::unordered_map<node_handle_t, GCT::node_ptr_t> boundWithCallee_;
        std::unordered_map<node_handle_t, GCT::node_ptr_t> boundWithOrigin_;
        std::unordered_map<const void *, DeclarationDefaults> defaults_;
        std::unordered_map<node_handle_t, DeclarationDefaults> defaultsOfValue_;
        std::unordered_map<const void *, std::unordered_map<const void *, node_handle_t>>
            defaultNodes_;
        std::unordered_map<node_handle_t, node_handle_t> loopStateWrites_;
        std::unordered_map<node_handle_t, std::vector<node_handle_t>> callParts_;
        std::unordered_map<node_handle_t, node_handle_t> handedBackPlaces_;
        std::unordered_map<node_handle_t, slot_t> typeFoldedValues_;
        std::unordered_map<node_handle_t, std::vector<std::optional<slot_t>>> arrayElementStatics_;
        std::deque<camel::core::mm::RootHandle> typeFoldedRoots_;
        std::unordered_map<node_handle_t, data_ptr_t> constantNodes_;
        std::size_t nextBodyId_ = 0;
        std::unordered_map<DraftGraphBuilder *, BodyState> bodyStates_;
        std::unordered_map<const camel::core::type::Type *, DraftGraphBuilder *> declaredFuncTypes_;
        std::unordered_set<size_t> reportedResourceConflicts_;
        std::unordered_map<const GCT::Node *, TagFacts> tagFacts_;
        std::map<std::pair<const GCT::Tree *, uint32_t>, NamespaceScopeFacts> namespaceScopeFacts_;
        std::set<std::pair<const GCT::Tree *, uint32_t>> namespaceScopeDone_;
        std::unordered_map<uint32_t, compile_graph_ptr_t> tagFunctionGraphs_;
        std::unordered_map<const DraftGraphBuilder *, GCT::Tree::WhenClause> whenClauses_;
        std::unordered_set<const DraftGraphBuilder *> brokenBodies_;
        std::unordered_set<FunctionType *> redeclaredFuncTypes_;
        std::vector<AtomicBlock> atomicBlocks_;
        std::unordered_map<const DraftGraphBuilder *, HandleScope> handleScopes_;
        std::unordered_set<const void *> conditionsReported_;
        std::unordered_set<const void *> templateConditionsReported_;
        std::unordered_map<node_handle_t, OperatorOverloads> operatorOverloads_;
        std::unordered_set<node_handle_t> negatedEqualities_;
        std::unordered_set<FunctionType *> checkedOperatorSignatures_;
        std::unordered_set<node_handle_t> narrowedValues_;
        std::unordered_set<node_handle_t> discardedValues_;
        std::unordered_map<node_handle_t, GCT::AssignmentForm> writeNodes_;
        std::map<std::pair<const void *, std::string>, OperatorOverloads> importedOperators_;
        std::map<std::string, OperatorOverloads> preludeOperators_;
        bool rangeTypesRead_                     = false;
        camel::core::type::Type *rangeValueType_ = nullptr;
        camel::core::type::Type *rangeArrayType_ = nullptr;
        compile_graph_ptr_t rangeConversionGraph_;
        compile_graph_ptr_t rangeCountGraph_;
        compile_graph_ptr_t rangeNthGraph_;
        compile_graph_ptr_t shortestHelperGraph_;
        std::set<std::pair<const void *, uint32_t>> intervalLiteralNodes_;
        std::map<std::pair<node_handle_t, std::string>, node_handle_t> staticAccessCache_;
        std::unordered_map<std::string, bool> predicateCache_;
        size_t predicateRuns_      = 0;
        size_t predicateCacheHits_ = 0;
        size_t guardAsks_          = 0;
        size_t guardRuns_          = 0;
        size_t guardHits_          = 0;
        std::unordered_map<std::string, bool> guardPairs_;
        // What the cache said about each unit: the keys it was asked under, the interface its
        // importers key on, whether a body was taken, and whether it was written. Kept per unit so
        // the builder can answer an importer before the unit is compiled and write once after the
        // program's graphs exist.
        struct CacheUnit {
            camel::compile::cache::UnitCacheKeys keys;
            std::string interfaceBytes;
            std::string interfaceFingerprint;
            /// The interface the unit's declarations had before their bodies were built: what a
            /// hit compares with, and the first half of what the writer stores. The exit type each
            /// declared graph had then is kept by its mangle (empty when it had none), so the
            /// writer can say whether a body moved it.
            std::string declaredInterfaceFingerprint;
            /// The declared interface's own bytes, as the writer records them so the read before
            /// the source is parsed can declare the module from its facts.
            std::string declaredInterfaceBytes;
            /// The unit's type table: the types its declaration rows state, in the order the rows
            /// name them, then the types its bodies name. The declared interface, the settled
            /// interface and the body write their indices into this one table, so a row's `sig`
            /// and an inferred type name entries of the body's table.
            std::shared_ptr<camel::core::type::StableTypeTableWriter> interfaceTypes;
            std::vector<std::string> declaredExitMangles;
            /// The body-derived arrangement facts importers key on: for every declared function
            /// graph, whether its body can be arranged freely. It is ready once all of the unit's
            /// declared function graphs have been built; an importer's key includes it, so a
            /// caller's graph cannot be reused under another answer.
            std::string arrangementFingerprint;
            /// What the bodies made of the exported graphs, one per interface entry, for the
            /// record a hit reads before it applies them to the declarations.
            std::vector<camel::compile::cache::UnitGraphEffect> effects;
            camel::compile::cache::UnitBody body;
            /// What each graph of the body captures, read by the trial that accepted the body at
            /// the unit's declaration: a build of a program of its own hands these names to the
            /// graphs the body loads into it.
            std::vector<std::vector<std::string>> takenCaptures;
            /// What stopped the writer from recording the unit, in its words: the export
            /// interface the unit's bodies leave (the interface a hit replays), the interface its
            /// declarations had before the bodies, and the recorded bodies' signatures and
            /// effects. Empty when the fact is ready or was not the one that stopped it.
            std::string interfaceDetail;
            std::string declaredDetail;
            std::string effectsDetail;
            bool declaredReady    = false;
            bool interfaceReady   = false;
            bool arrangementReady = false;
            bool effectsReady     = false;
            bool graphShape     = false;
            bool hit            = false;
            bool loaded         = false;
            bool written        = false;
            // The module was declared from its record before its source was read: the record's
            // declarations are this unit's, and the read at its declaration has nothing to ask.
            bool declaredFromRecord = false;
            // The module's declarations were rebuilt from the facts of its record's catalogue
            // rows, its source never parsed as a whole: its declaration is a hit, and a hit
            // writes nothing. A unit the program never builds keeps the record that declared it;
            // one whose body the program builds from its source writes the record then.
            bool declaredHit = false;
            // The module's declarations were rebuilt from its record's catalogue rows, its source
            // never parsed as a whole. A unit whose body the record carries the declaration stubs
            // of (the ambient prelude) is answered at its declaration from this: the rows are its
            // declarations, and no body is taken.
            bool declaredFromCatalogue = false;
            /// How many of the unit's declaration rows were parsed from its source text, and how
            /// many the record lists, as its `cache.hit` row says (`decls=K/M`). A unit declared
            /// from the record's catalogue parses its rows as slices except the rows that state
            /// their operator's facts; every other unit parses all its declarations from its
            /// source.
            std::size_t declarationsParsed = 0;
            std::size_t declarationsTotal  = 0;
        };
        std::unordered_map<const ModuleUnit *, CacheUnit> cacheUnits_;
    };

    /// The record's own facts decoded once per module, taken when the record is first read in:
    /// the rows as written, the types, signatures, constants, defaults and tag and resource facts
    /// they state, and the one reason the record does not read back when one of its own parts
    /// fails. Both reads take only a record decoded here; a bad record is a miss neither of them
    /// hits, the unit is compiled from its source and the record is written again. A record whose
    /// keys do not match is not read in at all and has no entry.
    const ProgramState::DecodedRecord &recordDecode(
        camel::core::module::Module &module,
        const camel::compile::cache::UnitCacheReading &reading);
    /// Decodes the record for `recordDecode`: fills `decoded` and answers the reason the record's
    /// own facts do not read back, empty when they do. Every check the facts read and the body
    /// read once made of the record's own parts is made here and nowhere else.
    std::string recordProblem(
        camel::core::module::Module &module, const camel::compile::cache::UnitCacheReading &reading,
        ProgramState::DecodedRecord &decoded);
    /// Whether the record does not read back, reporting the bad record the first time it is seen:
    /// the unit's declaration read then leaves the unit to its source and the body read misses the
    /// record on the same ground, so the miss is counted and logged once.
    bool recordBad(
        camel::core::module::Module &module,
        const camel::compile::cache::UnitCacheReading &reading);
    EffectAnalysis &effects() {
        // The analysis of the import-graph component the builder stands in. A builder that
        // stands in a unit without one keeps the analysis that reads only the published tables,
        // as does the builder of a program's root outside every unit's context.
        if (ModuleUnit *unit = currentUnit()) {
            if (unit->groupLeader != nullptr && unit->groupLeader->effects != nullptr) {
                return *unit->groupLeader->effects;
            }
        } else if (
            assembly_ != nullptr && assembly_->entryUnit != nullptr &&
            assembly_->entryUnit->groupLeader != nullptr &&
            assembly_->entryUnit->groupLeader->effects != nullptr) {
            return *assembly_->entryUnit->groupLeader->effects;
        }
        if (!program_->standaloneEffects_) {
            program_->standaloneEffects_ = std::make_unique<EffectAnalysis>(*program_);
        }
        return *program_->standaloneEffects_;
    }
    EffectAnalysis &effects() const { return const_cast<Builder *>(this)->effects(); }

    // ---- The program's tables, reached through the one state the builders share ----
    // Each is the member of the same name in ProgramState: a unit builder and the builder that
    // owns the program see one table, not a copy of it.
    std::unordered_set<node_handle_t> &topLevelEffectsReported_ =
        program_->topLevelEffectsReported_;
    std::unordered_set<const void *> &failedBodies_      = program_->failedBodies_;
    std::unordered_map<DraftGraphBuilder *, std::vector<CapturedValue>> &capturedValues_ =
        program_->capturedValues_;
    std::unordered_map<node_handle_t, node_handle_t> &captureOriginOf_ = program_->captureOriginOf_;
    std::unordered_map<DraftGraphBuilder *, const GCT::Node *> &graphGctOf_ = program_->graphGctOf_;
    std::unordered_map<node_handle_t, std::string> &originNames_ = program_->originNames_;
    std::unordered_map<node_handle_t, std::string> &moduleVariableResources_ =
        program_->moduleVariableResources_;
    std::unordered_map<node_handle_t, node_handle_t> &machinePortOrigin_ =
        program_->machinePortOrigin_;
    // A group's capture state is held by its leader; a builder outside every unit keeps its own.
    GroupCaptures &captures() {
        if (ModuleUnit *unit = currentUnit(); unit != nullptr && unit->groupLeader != nullptr) {
            ModuleUnit &leader = *unit->groupLeader;
            if (!leader.captures) {
                leader.captures = std::make_unique<GroupCaptures>();
            }
            return *leader.captures;
        }
        if (!program_->standaloneCaptures_) {
            program_->standaloneCaptures_ = std::make_unique<GroupCaptures>();
        }
        return *program_->standaloneCaptures_;
    }
    std::vector<CaptureSite> &captureSites() { return captures().sites; }
    std::vector<ValueSite> &valueSites() { return captures().values; }
    template <typename Body> void forEachGroupCaptures(Body &&body) {
        for (ModuleUnit *leader : program_->groupLeaders_) {
            if (leader != nullptr && leader->captures) {
                body(*leader->captures);
            }
        }
        if (program_->standaloneCaptures_) {
            body(*program_->standaloneCaptures_);
        }
    }
    std::unordered_map<DraftGraphBuilder *, compile_graph_ptr_t> &decoratedOf_ =
        program_->decoratedOf_;
    std::unordered_map<std::string, compile_graph_ptr_t> &operatorValueGraphs_ =
        program_->operatorValueGraphs_;
    std::unordered_map<node_handle_t, std::vector<Argument>> &boundWithArgs_ =
        program_->boundWithArgs_;
    std::unordered_map<node_handle_t, GCT::node_ptr_t> &boundWithCallee_ =
        program_->boundWithCallee_;
    std::unordered_map<node_handle_t, GCT::node_ptr_t> &boundWithOrigin_ =
        program_->boundWithOrigin_;
    std::unordered_map<const void *, DeclarationDefaults> &defaults_ = program_->defaults_;
    std::unordered_map<node_handle_t, DeclarationDefaults> &defaultsOfValue_ =
        program_->defaultsOfValue_;
    std::unordered_map<const void *, std::unordered_map<const void *, node_handle_t>>
        &defaultNodes_                                                 = program_->defaultNodes_;
    std::unordered_map<node_handle_t, node_handle_t> &loopStateWrites_ = program_->loopStateWrites_;
    std::unordered_map<node_handle_t, std::vector<node_handle_t>> &callParts_ =
        program_->callParts_;
    std::unordered_map<node_handle_t, node_handle_t> &handedBackPlaces_ =
        program_->handedBackPlaces_;
    std::unordered_map<node_handle_t, slot_t> &typeFoldedValues_ = program_->typeFoldedValues_;
    std::unordered_map<node_handle_t, std::vector<std::optional<slot_t>>> &arrayElementStatics_ =
        program_->arrayElementStatics_;
    std::deque<camel::core::mm::RootHandle> &typeFoldedRoots_       = program_->typeFoldedRoots_;
    std::unordered_map<node_handle_t, data_ptr_t> &constantNodes_   = program_->constantNodes_;
    std::size_t &nextBodyId_                                        = program_->nextBodyId_;
    std::unordered_map<DraftGraphBuilder *, BodyState> &bodyStates_ = program_->bodyStates_;
    std::unordered_map<const camel::core::type::Type *, DraftGraphBuilder *> &declaredFuncTypes_ =
        program_->declaredFuncTypes_;
    std::unordered_set<size_t> &reportedResourceConflicts_ = program_->reportedResourceConflicts_;
    std::unordered_map<const GCT::Node *, TagFacts> &tagFacts_ = program_->tagFacts_;
    std::map<std::pair<const GCT::Tree *, uint32_t>, NamespaceScopeFacts> &namespaceScopeFacts_ =
        program_->namespaceScopeFacts_;
    std::set<std::pair<const GCT::Tree *, uint32_t>> &namespaceScopeDone_ =
        program_->namespaceScopeDone_;
    std::unordered_map<uint32_t, compile_graph_ptr_t> &tagFunctionGraphs_ =
        program_->tagFunctionGraphs_;
    std::unordered_map<const DraftGraphBuilder *, GCT::Tree::WhenClause> &whenClauses_ =
        program_->whenClauses_;
    std::unordered_set<const DraftGraphBuilder *> &brokenBodies_ = program_->brokenBodies_;
    std::unordered_set<FunctionType *> &redeclaredFuncTypes_     = program_->redeclaredFuncTypes_;
    std::vector<AtomicBlock> &atomicBlocks_ = program_->atomicBlocks_;
    std::unordered_map<const DraftGraphBuilder *, HandleScope> &handleScopes_ =
        program_->handleScopes_;
    std::unordered_set<const void *> &conditionsReported_ = program_->conditionsReported_;
    std::unordered_set<const void *> &templateConditionsReported_ =
        program_->templateConditionsReported_;
    std::unordered_map<node_handle_t, OperatorOverloads> &operatorOverloads_ =
        program_->operatorOverloads_;
    std::unordered_set<node_handle_t> &negatedEqualities_ = program_->negatedEqualities_;
    std::unordered_set<FunctionType *> &checkedOperatorSignatures_ =
        program_->checkedOperatorSignatures_;
    std::unordered_set<node_handle_t> &narrowedValues_  = program_->narrowedValues_;
    std::unordered_set<node_handle_t> &discardedValues_ = program_->discardedValues_;
    std::unordered_map<node_handle_t, GCT::AssignmentForm> &writeNodes_ = program_->writeNodes_;
    std::map<std::pair<const void *, std::string>, OperatorOverloads> &importedOperators_ =
        program_->importedOperators_;
    std::map<std::string, OperatorOverloads> &preludeOperators_ = program_->preludeOperators_;
    bool &rangeTypesRead_                                       = program_->rangeTypesRead_;
    camel::core::type::Type *&rangeValueType_                   = program_->rangeValueType_;
    camel::core::type::Type *&rangeArrayType_                   = program_->rangeArrayType_;
    compile_graph_ptr_t &rangeConversionGraph_                  = program_->rangeConversionGraph_;
    compile_graph_ptr_t &rangeCountGraph_                       = program_->rangeCountGraph_;
    compile_graph_ptr_t &rangeNthGraph_                         = program_->rangeNthGraph_;
    compile_graph_ptr_t &shortestHelperGraph_                   = program_->shortestHelperGraph_;
    std::set<std::pair<const void *, uint32_t>> &intervalLiteralNodes_ =
        program_->intervalLiteralNodes_;
    std::map<std::pair<node_handle_t, std::string>, node_handle_t> &staticAccessCache_ =
        program_->staticAccessCache_;
    std::unordered_map<std::string, bool> &predicateCache_ = program_->predicateCache_;
    size_t &predicateRuns_                                 = program_->predicateRuns_;
    size_t &predicateCacheHits_                            = program_->predicateCacheHits_;
    size_t &guardAsks_                                     = program_->guardAsks_;
    size_t &guardRuns_                                     = program_->guardRuns_;
    size_t &guardHits_                                     = program_->guardHits_;
    std::unordered_map<std::string, bool> &guardPairs_     = program_->guardPairs_;
    bool &cacheReadEnabled_                                = program_->cacheReadEnabled_;
    bool &cacheProgram_                                    = program_->cacheProgram_;
    bool &cacheEntryCompiling_                             = program_->cacheEntryCompiling_;
    bool &cacheOwnProgramCompiling_                        = program_->cacheOwnProgramCompiling_;
};

} // namespace camel::compile::gir
