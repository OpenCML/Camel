// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program snapshot (docs/design/graph-model/storage.cn.md, 4): a table from GraphId to the
 * current version of that graph. The pipeline hands a Program from pass to pass, a Context holds
 * the one that is installed, and a function value names the Program it was made in and holds its
 * graph directly; the value's `updateRefs` trace keeps that Program (S4: the trace is kept,
 * S5 removes it), it is not a count on the Program.
 *
 * A Program is built once, while the encoder or a commit is still producing the graphs it
 * holds (bind, setRoot), and is not changed after it is published; a rewrite makes a new one.
 * A Program is an object of the graph space, like the graphs: it traces the graphs of its
 * table and its two transitional table indices (`envTables_`, `graphTables_`), a function value
 * traces the Program it was made in and the environment table it carries, and what no root, no
 * external value and no running call reaches is freed (graph.h, GCGraphManager). A graph version
 * lives as long as some Program or function value holds it. Graphs a transform creates while the
 * program runs (the gradient of a function) form a Program of their own on top of the one they
 * were made over.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/core/rtdata/base.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/specializations.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::runtime {

class GCGraphManager;
class Program;
/// The graph a function value of `node` names statically (runtime/resources.cpp).
const camel::graph::Graph *
functionValueTarget(const Program &program, const camel::graph::Graph &graph, std::uint32_t node);
/// The kind of edge one graph has to another; `graphEdges` below is their one listing.
enum GraphEdgeKind : std::uint8_t {
    kEdgeCall,
    kEdgeCallValue,
    kEdgeFunctionValue,
    kEdgeStatic,
    kEdgeRule,
    kEdgeDecl,
    kEdgeLineage,
};
struct GraphEdge {
    GCGraph *target;
    GraphEdgeKind kind;
    std::uint8_t roles;
};
/// The edges of `graph` whose kind is in `kinds`: the reference-table entries once in table order
/// (kind is the first role: kEdgeStatic, kEdgeRule or kEdgeDecl for none; `roles` has them all),
/// then each live node's call (kEdgeCall by name, kEdgeCallValue for its by-value callee) and the
/// function value it holds (kEdgeFunctionValue), in node order, then the lineage edges
/// `resolveLineage` gives; `resolveCall` resolves a by-name call, and `program` may be null if
/// nothing asked needs it. `run` (graph_walk.h#forEachRunTarget) takes kEdgeStatic, kEdgeCall,
/// kEdgeCallValue, kEdgeFunctionValue; `keep` (reachableFrom, collectReachableGraphs, the closure
/// walk) also takes kEdgeRule, kEdgeDecl; kEdgeLineage is the closure walk's alone.
template <class ResolveCall = std::nullptr_t, class ResolveLineage = std::nullptr_t>
std::vector<GraphEdge> graphEdges(
    const Program *program, const GCGraph &graph, std::initializer_list<GraphEdgeKind> kinds,
    ResolveCall &&resolveCall = nullptr, ResolveLineage &&resolveLineage = nullptr);

/// The process-wide generation of the environment-table bindings: every time a program installs
/// a different table set, by-name resolutions may answer differently. A cached consumer of such
/// a resolution -- a version's borrowed execution plan, the bytecode a back end compiled from it
/// -- compares this number with the one it recorded and rebuilds when it moved. Seeing a change
/// is enough; the table set itself stays the authority.
std::uint64_t environmentTableEpoch();
/// Records that a table set was installed (called by `Program::setEnvTables`).
void noteEnvironmentTablesChanged();

class Program final : public camel::core::rtdata::Object {
  public:
    Program() = default;
    /// A copy holds the same graphs; it is the manager's only when the caller reserved it (a
    /// session's work table is a Program of the context's, so that what it binds is freed).
    Program(const Program &other)
        : camel::core::rtdata::Object(), byId_(other.byId_), own_(other.own_),
          satellite_(other.satellite_), version_(other.version_), count_(other.count_),
          root_(other.root_), specializations_(other.specializations_), context_(other.context_),
          envTables_(other.envTables_), graphTables_(other.graphTables_),
          graphTableModules_(other.graphTableModules_) {}
    /// Assigning replaces the table and keeps whose program this is.
    Program &operator=(const Program &other) {
        GUARD(
            !queryable_ && !factsVisible_,
            "A finished program is read-only; it cannot be assigned.");
        // An assigned program is a draft (a working table, a satellite, a commit's whole-program
        // copy): it is not in the manager's query list, and only the thread that builds it writes
        // this table. A reader of `programOf` reaches only published programs, which are immutable;
        // the collector's own trace is taken by the graph space with the mutators stopped. So the
        // manager's lock is not what makes this write safe.
        byId_            = other.byId_;
        own_             = other.own_;
        satellite_       = other.satellite_;
        version_         = other.version_ + 1;
        count_           = other.count_;
        root_            = other.root_;
        specializations_ = other.specializations_;
        context_         = other.context_;
        // The tables belong to the load that made the other program; an assigned copy is a
        // different program and attaches its own when (if) it is loaded.
        envTables_ = nullptr;
        graphTables_.clear();
        graphTableModules_.clear();
        // A copy is a new program and made nothing itself: the commit that produces one records
        // that it recorded made graphs (`recordMadeCommit`). Carrying the source's record would
        // let a work table or a satellite claim graphs it did not make. What the graphs
        // themselves carry (`GCGraph::madeByPass`) is the graph value's own and stays with
        // them.
        madeRecorded_ = false;
        if (manager_ != nullptr) {
            noteAll();
        }
        return *this;
    }

    // Object: the collector traces the graphs of the table and the program this one copies.
    bool equals(
        const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
        bool deep = false) const override {
        (void)type;
        (void)deep;
        return other == this;
    }
    camel::core::rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;

    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;

    /// The version of graph `id` this program holds; nullptr when it holds none. A graph id that
    /// names no graph (GraphId::Invalid) is never held.
    GCGraph *graph(GraphId id) const {
        if (!isValid(id)) {
            return nullptr;
        }
        const size_t index = toValue(id);
        return index < byId_.size() ? byId_[index] : nullptr;
    }
    /// Whether this program holds a version under `id`; the version itself is `graph(id)`.
    bool holdsId(GraphId id) const {
        if (!isValid(id)) {
            return false;
        }
        const size_t index = toValue(id);
        return index < byId_.size() && byId_[index] != nullptr;
    }
    /// The version under `graph`'s id this program holds; nullptr when it holds none. The answer
    /// need not be `graph` itself: the table holds one version for an id.
    GCGraph *versionOf(const GCGraph &graph) const {
        if (!isValid(graph.id())) {
            return nullptr;
        }
        const size_t index = toValue(graph.id());
        return index < byId_.size() ? byId_[index] : nullptr;
    }
    /// The graphs a graph refers to, read in this program (graph.h, GCGraph::refs): the graph
    /// of FUNC node `ref`, and the graph a graph is written in. A loop names no graph -- it is its
    /// regions (design principles 4.3). nullptr where the id names no graph of the program.
    ///
    /// `graph` is the graph **as a value**: the identity a reader holds (`camel::graph::Graph`,
    /// what a `CalleeRef` names and what a fact is anchored on), not a representation. The program
    /// finds the version it holds of that value (`holds`) and reads the call out of it; a value the
    /// program does not hold -- a draft, a graph of another program -- answers nullptr rather than
    /// naming a graph by a number or by an address. This is the one place a reader hands over a
    /// graph and gets a graph back without knowing which representation either one is.
    /// The module table a graph of this program belongs to, when this program version's table set
    /// maps it. A holder passes its own table to the resolution below; a caller that has no holder
    /// (a reader that receives only a program and a graph) asks this index for the table and still
    /// resolves through the table, never through the program's name lookup.
    const EnvTable *tableForGraph(const GCGraph *graph) const {
        if (graph == nullptr) {
            return nullptr;
        }
        if (const EnvTable *mapped = tableForGraph(graph->id())) {
            return mapped;
        }
        if (envTables_ == nullptr || !graph->hasNodePayload()) {
            return nullptr;
        }
        // An entry names the graph it holds, so a graph the index missed can still find the table
        // that owns it.
        for (const EnvTable *table : envTables_->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const EnvEntry &entry : table->entries()) {
                if (entry.graph == graph) {
                    return table;
                }
            }
        }
        // A graph a compile or transform made after the module map was built has no index entry;
        // the caller then has no holder and selects the owning table by the key it asks for.
        return nullptr;
    }
    const EnvTable *tableForGraph(GraphId graph) const {
        const auto found = graphTables_.find(graph);
        return found != graphTables_.end() ? found->second : nullptr;
    }
    /// Records the table `graph` reads its names in. The table is recorded once, by the party that
    /// takes the graph into this program: a graph belongs to one table of the program that holds
    /// it, and every reader asks this record instead of deriving a table from the graph.
    void recordGraphTable(GCGraph *graph, const EnvTable *table) {
        if (graph == nullptr || table == nullptr) {
            return;
        }
        const GraphId id    = graph->id();
        const EnvTable *old = tableForGraph(id);
        GUARD(
            !queryable_ || graphTables_.empty() || old == table,
            "A published program is read-only; its graph table record cannot be changed.");
        graphTables_[id] = table;
    }
    /// Checks the one record this program holds for `graph` against `expected`: a graph has one
    /// table in the program that holds it, and every later writer must agree with the creator's
    /// record rather than choose a table again. A missing record is an error too: the graph's
    /// creator should have recorded it when the graph was made.
    void assertGraphTable(const GCGraph *graph, const EnvTable *expected, const char *site) const {
        if (graph == nullptr) {
            return;
        }
        const EnvTable *recorded = tableForGraph(graph->id());
        const char *rootName     = root_ != nullptr ? root_->name().c_str() : "<none>";
        const char *where        = site != nullptr ? site : "<unknown>";
        GUARD(
            recorded != nullptr,
            std::format(
                "Internal error: graph '{}' (#{}) has no table recorded in program '{}' at {}; "
                "the table is recorded by the party that made the graph, and this reader expected "
                "'{}'.",
                graph->name(),
                toValue(graph->id()),
                rootName,
                where,
                expected != nullptr ? expected->moduleKey() : std::string("<none>")));
        GUARD(
            expected == nullptr || recorded == expected,
            std::format(
                "Internal error: graph '{}' (#{}) has two tables in program '{}' at {}: "
                "recorded '{}', expected '{}'.",
                graph->name(),
                toValue(graph->id()),
                rootName,
                where,
                recorded->moduleKey(),
                expected->moduleKey()));
    }
    /// The table recorded for `graph` when it was taken into this program, or nullptr when no
    /// table was recorded. This is the one record a reader of a graph of this program asks.
    const EnvTable *recordedTable(const GCGraph *graph) const {
        return graph == nullptr ? nullptr : tableForGraph(graph->id());
    }
    const EnvTable *tableForGraph(const camel::graph::Graph &graph) const {
        return tableForGraph(dynamic_cast<const GCGraph *>(&graph));
    }
    /// The table of the program's root graph. A value made for the root and a generated graph
    /// whose caller is the root function take this table; the holder carries it from there. A
    /// module root is no entry of its own table, so its declarations name the table it resolves
    /// on: they are entries of the module's table, and the root is their caller.
    const EnvTable *rootTable() const { return tableForGraph(root_); }
    /// The table a function value made for `graph` in this program carries: the module table the
    /// graph belongs to, or the root table for a graph no module table holds -- the root. A value
    /// made before the program attached its tables carries none.
    const EnvTable *valueTable(const GCGraph *graph) const {
        if (const EnvTable *table = tableForGraph(graph)) {
            return table;
        }
        return rootTable();
    }
    /// The graph a by-name callee names: looked up in the environment table the caller holds by
    /// the encoded key the reference stores. A miss in that table -- a graph the loader mapped to
    /// its module's table, calling a name an inlined or generated body acquired from another
    /// module -- selects the table that owns the key, and still answers only through that
    /// exact encoded key. A name no table holds answers nullptr; it is never guessed.
    GCGraph *calleeOfName(const EnvTable *table, camel::core::SymId name) const {
        if (name == camel::core::kEmptySym) {
            return nullptr;
        }
        const std::string_view key = camel::core::symbolText(name);
        if (table == nullptr && envTables_ != nullptr) {
            table = envTables_->tableForEntry(key);
        }
        const EnvEntry *entry = table != nullptr ? table->lookup(key) : nullptr;
        if (entry == nullptr && envTables_ != nullptr) {
            if (const EnvTable *owner = envTables_->tableForEntry(key);
                owner != nullptr && owner != table) {
                entry = owner->lookup(key);
            }
        }
        return entry != nullptr ? entry->graph : nullptr;
    }
    GCGraph *
    calleeOf(const EnvTable *table, const camel::graph::Graph &graph, gc_node_ref_t ref) const {
        const GCGraph *held = heldGraphOf(graph);
        if (held == nullptr) {
            return nullptr;
        }
        // A direct call names an environment-table entry. The encoded key carries its module, so
        // the caller's table finds it without this program guessing a module or a graph id.
        if (const camel::core::SymId name = held->calleeNameOf(ref);
            name != camel::core::kEmptySym) {
            return calleeOfName(table, name);
        }
        return const_cast<GCGraph *>(held->calleeGraphOf(ref));
    }
    /// True when `graph` is one of the graphs this program holds -- by the identity it names, so a
    /// draft and a value of another program answer false whatever their addresses are. A graph
    /// whose id is invalid is held by no program.
    bool holds(const camel::graph::Graph &graph) const { return heldGraphOf(graph) != nullptr; }
    GCGraph *outerOf(const GCGraph &graph) const { return this->graph(graph.outerGraphId()); }
    /// The graphs `ids` name that the program holds, in order.
    std::vector<GCGraph *> resolve(std::span<const GraphId> ids) const {
        std::vector<GCGraph *> graphs;
        graphs.reserve(ids.size());
        for (GraphId id : ids) {
            if (GCGraph *found = this->graph(id)) {
                graphs.push_back(found);
            }
        }
        return graphs;
    }
    /// Views of the reference table of `graph` by role (GCGraphRefRole). A direct call by name is
    /// a callee too: its reference entry holds no graph, so the environment table is what turns the
    /// name into the graph, and a walk that stops at the held graphs would leave it out.
    std::vector<GCGraph *> dependencies(const GCGraph &graph) const {
        std::vector<GCGraph *> resolved = graph.dependencies();
        if (!graph.hasNodePayload()) {
            return resolved;
        }
        for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
            if (graph.calleeNameOf(it.ref()) == camel::core::kEmptySym) {
                continue;
            }
            GCGraph *callee = calleeOf(tableForGraph(graph), graph, it.ref());
            if (callee != nullptr &&
                std::find(resolved.begin(), resolved.end(), callee) == resolved.end()) {
                resolved.push_back(callee);
            }
        }
        return resolved;
    }
    std::vector<GCGraph *> subGraphs(const GCGraph &graph) const { return graph.refsWithRole(0); }
    std::vector<GCGraph *> staticGraphRefs(const GCGraph &graph) const {
        return graph.staticGraphRefs();
    }
    /// Calls `visitor` for every graph `graph` reaches: its reference-table entries (a nested entry
    /// to the body of an `#impl` function skipped, design principles 8.8), then each live node's
    /// callee. A static, callee or named-call entry to the body still reaches it.
    template <typename Visitor> void traceGraphs(const GCGraph &graph, Visitor &&visitor) const {
        for (const GraphEdge &edge : graphEdges(this, graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
            if (edge.roles != 0 || !edge.target->isImplBody()) {
                visitor(edge.target);
            }
        }
        for (const GraphEdge &edge : graphEdges(this, graph, {kEdgeCall})) {
            visitor(edge.target);
        }
    }
    /// Every graph these roots reach: the references of a graph (every role: a function value a
    /// node holds, a nested body's entry, a declaration tag), the rule sides a declaration tag
    /// names, and each live node's callee: what would execute from these roots, rule sides included
    /// (a rule's condition and actions run when it is applied), not the `forEachRunTarget`
    /// question. The root set is the parameter (`collectEffects`: the entry alone,
    /// src/kernel/execute/pass.cpp; `keptGraphs`: entry and declarations); `followRules = false`
    /// skips a reference to a rule side and a rule-role-only entry.
    std::vector<GCGraph *>
    reachableFrom(std::span<GCGraph *> roots, bool followRules = true) const {
        std::vector<GCGraph *> graphs;
        std::unordered_set<const GCGraph *> seen;
        std::vector<GCGraph *> worklist(roots.begin(), roots.end());
        while (!worklist.empty()) {
            GCGraph *graph = worklist.back();
            worklist.pop_back();
            if (graph == nullptr || !seen.insert(graph).second) {
                continue;
            }
            graphs.push_back(graph);
            for (const GraphEdge &edge :
                 graphEdges(this, *graph, {kEdgeStatic, kEdgeRule, kEdgeDecl})) {
                if (!followRules &&
                    (edge.target->ruleSide() != GraphRuleSide::None ||
                     ((edge.roles & kGraphRefRule) != 0 && (edge.roles & ~kGraphRefRule) == 0))) {
                    continue;
                }
                worklist.push_back(edge.target);
            }
            if (followRules) {
                for (const GraphEdge &edge : graphEdges(this, *graph, {kEdgeStatic, kEdgeRule})) {
                    if ((edge.roles & kGraphRefRule) != 0) {
                        worklist.push_back(edge.target);
                    }
                }
            }
            for (const GraphEdge &edge : graphEdges(this, *graph, {kEdgeCall, kEdgeCallValue})) {
                worklist.push_back(edge.target);
            }
        }
        return graphs;
    }
    /// Every graph `root` reaches through the walk above. `traceGraphs` is the walk an ordinary
    /// pass takes and it skips the nested entry that leads to the body of an `#impl` function; a
    /// program that holds such a body holds what the body refers to (design principles 8.8), so
    /// the question "what does this graph hold" is asked with this walk.
    std::vector<GCGraph *> heldGraphs(GCGraph *root) const {
        if (root == nullptr) {
            return {};
        }
        const std::span<GCGraph *> roots(&root, 1);
        return reachableFrom(roots);
    }
    /// Every graph the program keeps: what its entry and its declarations reach (`holders`).
    /// A declaration is a root -- the module declares the function, so the graph is part of the
    /// program whether or not anything calls it, and a rewrite that walks the last caller out of it
    /// leaves it in the program. Only deleting the declaration takes it away.
    std::vector<GCGraph *> keptGraphs() const {
        std::vector<GCGraph *> roots = holders();
        return reachableFrom(roots);
    }
    /// True when `graph` is the version this program holds of its graph.
    bool contains(const GCGraph *graph) const {
        return graph != nullptr && this->graph(graph->id()) == graph;
    }
    /// The entry of the program: the graph the pipeline starts from. A program made by a
    /// rewrite of a function that is not the program's entry (a function being exported) is
    /// rooted at that function's new version.
    GCGraph *root() const { return root_; }
    /// Every graph of the program, in the order of their ids.
    std::vector<GCGraph *> graphs() const {
        std::vector<GCGraph *> graphs;
        graphs.reserve(count_);
        for (GCGraph *graph : byId_) {
            if (graph != nullptr) {
                graphs.push_back(graph);
            }
        }
        return graphs;
    }
    size_t size() const { return count_; }
    /// The semantic bodies of the program's `#impl` functions (GCGraph::isImplBody): the graphs
    /// an expansion reads, in the order of their ids. An ordinary call of such a function is a
    /// call of its kernel operator, so these graphs are usually not reachable from the root and
    /// a dump of the root does not show them (design principles 8.8).
    std::vector<GCGraph *> implBodies() const {
        std::vector<GCGraph *> bodies;
        for (GCGraph *graph : byId_) {
            if (graph != nullptr && graph->isImplBody()) {
                bodies.push_back(graph);
            }
        }
        return bodies;
    }
    /// The graphs that hold what this program holds: its root, the graphs the module declares
    /// inside that root, the semantic body of each `#impl` function, the graph of each type
    /// specialization, and the graphs a static entry table names. A graph only one of these reaches
    /// is still read on demand (design principles 8.8), so this is the one list of holders -- a
    /// commit asks each of them whether it reaches a graph before taking it away, and a consumer
    /// that looks inside a graph reads what they hold here.
    ///
    /// A declaration of the module is a graph of its own that nothing has to call: the module holds
    /// it because the module wrote it. The compiler makes every top-level function graph inside the
    /// module root and registers it there as a nested graph of that root (`createCompileGraph`,
    /// src/compile/src/gir/builder_helpers.h), so the root's nested graphs are the module's
    /// declarations -- the entry is one of them, and a function no call reaches (`fault_case` in
    /// mm/writings) is another. Reading them off the root rather than off a call walk is what makes
    /// a declaration a root of what the program keeps: only deleting the declaration takes it away.
    std::vector<GCGraph *> holders() const {
        std::vector<GCGraph *> holders;
        std::unordered_set<const GCGraph *> seen;
        const auto add = [&](GCGraph *graph) {
            if (graph != nullptr && seen.insert(graph).second) {
                holders.push_back(graph);
            }
        };
        add(root_);
        if (root_ != nullptr) {
            for (GCGraph *declared : subGraphs(*root_)) {
                add(declared);
            }
        }
        for (GCGraph *graph : byId_) {
            if (graph == nullptr) {
                continue;
            }
            if (graph->isImplBody() || graph->typeSpecializationRoot() != kInvalidGraphId) {
                add(graph);
            }
            for (GCGraph *entry : staticGraphRefs(*graph)) {
                add(entry);
            }
        }
        // A table entry names a graph the module declares or an instance of one of its templates.
        // The table is a resolution index, not an owner: a graph it names is held where a call or
        // a declaration reaches it (this walk follows a by-name direct callee too), and an entry
        // no held graph reaches does not become a pass root merely because the table lists it.
        return holders;
    }
    /// One more than the largest id the table has room for.
    size_t tableSize() const { return byId_.size(); }
    /// Advances with every bind: equal versions of one program mean the same table.
    uint64_t version() const { return version_; }
    /// One explicit root of this program, for a holder the collector cannot see through the heap
    /// (a handle of a published program). `pinHolder` adds one root in the graph manager's rooted
    /// set and `unpinHolder` gives it back; a program is a graph-space root while any holder keeps
    /// one. A copy is a different program and starts with none.
    void pinHolder() const;
    void unpinHolder() const;
    /// A satellite is a program made outside a commit (makeProgram, a draft group): the graphs
    /// of the program it was made over, so that every id resolves, and the ones it adds. What it
    /// owns is what it adds and what it takes in (bindTaken) -- a graph another program made and
    /// this one adopted, or one a session encoded for it. The others are the versions the base had
    /// then, which a later commit may have replaced and freed; those it only holds. A program
    /// that is not a satellite owns all it holds: no commit has moved past it.
    bool owns(GraphId id) const {
        if (!isValid(id)) {
            return false;
        }
        if (!satellite_) {
            return graph(id) != nullptr;
        }
        const size_t index = toValue(id);
        return index < own_.size() && own_[index] != 0;
    }
    /// Binds `graph` as one the satellite adds. A graph this program adds is one it made, and that
    /// record is set on the graph itself (`GCGraph::madeByPass`): a session that adopts the graph
    /// hands it on with the record, so a pass that adopts a graph another program made is not
    /// refused for a graph it did not introduce. `bind` records nothing -- the encoder of a library
    /// or definition program uses it -- which is what keeps a real adoption refused and named.
    void bindOwn(GraphId id, GCGraph *graph) {
        satellite_ = true;
        bind(id, graph);
        markOwn(id, kOwnAddedHere);
        if (graph != nullptr) {
            graph->recordMadeByPass();
        }
    }
    /// Binds `graph` as one the satellite takes in rather than inherits: a graph it adopted from
    /// another program, or one a session encoded for it. It is not a version the base had, so
    /// handing it on to a third program is as safe as handing on one it adds -- and that is what
    /// carries a chain of programs (a cut of a cut, a gradient of a gradient) the whole way down.
    /// A program that is not a satellite owns everything it holds already, and taking a graph in
    /// must not turn it into one that owns only part of its table. `made` says the graph is the
    /// pass's own edit (the record the graph carries, see `GCGraph::madeByPass`): it is set on the
    /// graph, so the program that takes it in holds it as made too.
    void bindTaken(GraphId id, GCGraph *graph, bool made = false) {
        bind(id, graph);
        if (satellite_) {
            markOwn(id, kOwnTakenIn);
        }
        if (made && graph != nullptr) {
            graph->recordMadeByPass();
        }
    }
    /// Takes `graph` in unless the table already holds a version under its id: a version already
    /// held keeps its place. `made` means what it does in `bindTaken`.
    void bindTakenIfMissing(GCGraph *graph, bool made = false) {
        if (graph == nullptr || holdsId(graph->id())) {
            return;
        }
        bindTaken(graph->id(), graph, made);
    }
    /// Binds `graph` when the table has no version under its id, and returns the version the
    /// table holds then (the one it already held, or `graph`); `bound` says whether this call
    /// bound it. A null `graph` binds nothing and answers nullptr.
    GCGraph *bindIfMissing(GCGraph *graph, bool *bound = nullptr) {
        if (bound != nullptr) {
            *bound = false;
        }
        if (graph == nullptr) {
            return nullptr;
        }
        if (GCGraph *held = this->graph(graph->id())) {
            return held;
        }
        bind(graph->id(), graph);
        if (bound != nullptr) {
            *bound = true;
        }
        return graph;
    }
    /// Makes the program a satellite of what it holds.
    void makeSatellite() {
        GUARD(!queryable_, "A published program is read-only; it cannot become a satellite.");
        satellite_ = true;
    }
    /// Construction; see the file comment. The id is the graph's allocated GraphId; a graph is
    /// never bound under GraphId::Invalid (0), which is not a key, in any build.
    void bind(GraphId id, GCGraph *graph) {
        GUARD(
            isValid(id),
            "A graph was bound under GraphId::Invalid (0); a bind needs an allocated graph id.");
        GUARD(!queryable_, "A published program is read-only; a graph cannot be bound into it.");
        if (manager_ != nullptr && graph != nullptr) {
            note(graph, id);
        }
        // This program is a draft: the manager registers it with the collector at `reserve`, but
        // only `publish`, once the tables, graphs and root are complete, makes it an answer to
        // `programOf`. A published program is immutable and a reader that finds it through
        // `programOf` reads its table without another writer; a draft is written only by the thread
        // that builds it, and the collector traces it with the mutators stopped. So no manager
        // lock is taken around this write. The note above must still come first: telling the facts
        // store about a graph takes that store's lock and may wait on a facts reader.
        ++version_;
        const size_t index = toValue(id);
        if (index >= byId_.size()) {
            byId_.resize(index + 1, nullptr);
        }
        GCGraph *old = byId_[index];
        if (old == nullptr && graph != nullptr) {
            ++count_;
        } else if (old != nullptr && graph == nullptr) {
            --count_;
        }
        byId_[index] = graph;
    }
    void setRoot(GCGraph *root) {
        GUARD(!queryable_, "A published program is read-only; its root cannot be set.");
        root_ = root;
    }
    /// Gives up a construction that failed half way (the encoder ran out of memory or a check
    /// refused the graphs): the program holds no graph afterwards. Every graph it had was built
    /// and is already noted by the manager, so the collector frees the ones nothing else holds;
    /// memory the encoder allocated and never built was never in the table, and the encoder gives
    /// it back itself.
    void abandonConstruction();

    /// Whether the commit that produced this program recorded made graphs at all. A graph a commit
    /// made carries the record on itself (`GCGraph::madeByPass`): it is the graph value a pass may
    /// find in the table it hands back beside the ones the program it was given held. This bit
    /// says a commit was in a position to know: a program that no commit produced has no record,
    /// and a reader that needs `made` must say it cannot see rather than take `produced - given`
    /// for it -- that difference would make "nothing was introduced" true by construction
    /// (src/kernel/execute/pass.cpp, `introducedGraphsViolation`). The graph's flag moves with the
    /// graph value, so the copy this commit encoded carries it and the graph is made in the program
    /// that holds it.
    ///
    /// The flag is set by the graph space only: `bindOwn` (a satellite program adds the graph),
    /// `bindTaken(..., made)` (a session adopted a graph a program that made it declared made) and
    /// a session's note for a graph it encoded itself (`RuntimeGraphDraftSession::adoptGraph`).
    /// `bind` sets none of them: a library or definition program is encoded with `bind`, so it
    /// declares no made graph and adopting its graphs is still the violation the boundary names.
    bool hasMadeRecord() const { return madeRecorded_; }
    /// Called by the commit that produces this program once it has encoded its graphs.
    void recordMadeCommit() {
        GUARD(!queryable_, "A published program is read-only; its made record cannot be set.");
        madeRecorded_ = true;
    }

    /// The specializations made over the graphs of this program (specializations.h): copied
    /// with the program, so a rewrite that carries a program forward carries what it already
    /// made.
    const RuntimeSpecializationTable &specializations() const { return specializations_; }
    RuntimeSpecializationTable &specializations() { return specializations_; }

    /// The context this program is of. A rewrite re-infers the types of the nodes it touches with
    /// the rules of that context -- a rule's signature names the nominal types that context's
    /// declarations wrote -- so the program carries it (non-owning, `Context::handle`) and a
    /// reader of a draft asks it rather than the process's operator table. Null for a program made
    /// outside a context.
    const std::shared_ptr<camel::core::context::Context> &context() const { return context_; }
    void setContext(const std::shared_ptr<camel::core::context::Context> &context) {
        GUARD(!queryable_, "A published program is read-only; its context cannot be set.");
        context_ = context;
    }

    /// The environment tables of the load that made this program (env_table.h): one table per
    /// module, shared within the load, built from the compile side's rows after every unit --
    /// including a cache hit -- is loaded. The program version keeps its table set as the
    /// transition's index; a by-name reference resolves through the table its holder carries
    /// (`Function::envTable()`), and a caller without a holder selects the table by
    /// `tableForGraph` and still answers only through the table. The set and its tables are
    /// objects of the graph space; this Program traces the set and the graph index, and the
    /// manager's sweep frees what nothing marks.
    const EnvTableSet *envTables() const { return envTables_; }
    /// The program that attached the environment table set `table` is in (`setEnvTables`): the
    /// program a value carrying that table was made in. A table names no program of its own; the
    /// record is the graph manager's, and this is a reader of it. The answer is nullptr when no
    /// program attached the set, and the returned program may have been freed since (a table
    /// outlives its program): compare the pointer, or ask the graph space before reading it.
    const Program *environmentTableOwner(const EnvTable *table) const;
    void setEnvTables(const EnvTableSet *tables) {
        // A definition library is finished and published before the entry program's tables exist;
        // its one table is attached when they do. Every other write to a published program is
        // refused, and a second table cannot replace the first.
        GUARD(
            !queryable_ || envTables_ == nullptr || envTables_ == tables,
            "A published program's table can be attached once; it cannot be replaced.");
        if (tables != nullptr) {
            // A table set belongs to one program: the manager records the program that attaches
            // it (a table names no program of its own), and a second program that needs the same
            // names builds a set of its own (`copyEnvTableSet`). Attaching one set to a second
            // program is an internal error.
            GUARD(
                manager_ == nullptr || manager_->envTableSetOwner(tables) == nullptr ||
                    manager_->envTableSetOwner(tables) == this,
                "An environment table set belongs to one program; it cannot be attached to a "
                "second one.");
        }
        // A program that is still being built attaches its tables before it becomes readable: the
        // attach is finished when it is published, and that is the moment the bindings its
        // readers answer from move (`GCGraphManager::publishLocked`). A program already readable
        // attaches a table once (`attachModuleTable`): its graphs' names resolve now.
        if (envTables_ != tables && queryable_) {
            noteEnvironmentTablesChanged();
        }
        envTables_ = tables;
        if (manager_ != nullptr && envTables_ != nullptr) {
            manager_->noteEnvTableSet(envTables_, this);
        }
    }
    /// A working copy of another program holds the same graphs and the same names: a session's
    /// work table answers a by-name call through the tables of the program it copies, exactly as
    /// that program does, in a table set of its own (`copyEnvTableSet`): a set belongs to one
    /// program, and the copy is a different program.
    void adoptEnvironmentTables(const Program &other);

    /// Makes this a satellite over the closure of a function value: the value's graph is the
    /// root, every graph the value reaches through its graph and its table is held, and the tables
    /// its names resolve in are indexed by graph. The closure is determined by the pair (graph
    /// version, table): its tables are rebuilt from the value's own table and what that table
    /// imports (`copyEnvTableClosure`), and every graph it holds is reached from that pair. A
    /// graph the value reaches through a by-name call resolves in the table that owns it as an
    /// entry, else in the table it was reached with; a primal a lifted graph names is taken from
    /// the value's own tables (reachable.cpp, walkFunctionGraphs). No program the value might
    /// have been made in is read, held or pinned, and this program holds the versions it reaches
    /// and takes none in. A value made over the closure carries the closure's table and belongs
    /// to the closure.
    void holdClosureOf(const Function &function);

    /// The graph to module-table index of this program version. It selects the table a caller
    /// without a holder function value resolves through; the lookup itself is `EnvTable::lookup`.
    const std::unordered_map<GraphId, const EnvTable *> &graphEnvTables() const {
        return graphTables_;
    }
    void setGraphEnvTables(std::unordered_map<GraphId, const EnvTable *> tables) {
        // The one late table attachment of a definition library (see setEnvTables) also fills its
        // graph index; after that the index is read-only with the rest of the program.
        GUARD(
            !queryable_ || graphTables_.empty(),
            "A published program is read-only; its graph table index cannot be set.");
        graphTables_ = std::move(tables);
    }
    /// The module whose table the graph's body reads its names in, carried with the graph when it
    /// was encoded into this program and recorded before the table set is built. It is the
    /// creator's record for building the table, not a second table record: the table itself is
    /// recorded by `recordGraphTable`.
    const std::unordered_map<GraphId, std::string> &graphTableModules() const {
        return graphTableModules_;
    }
    void recordGraphTableModule(GraphId graph, std::string module) {
        if (!module.empty()) {
            graphTableModules_[graph] = std::move(module);
        }
    }

  private:
    friend class GCGraphManager;
    /// The representation a value has, when it is this program's: a value that is not one of the
    /// runtime's graphs (a draft, a view of another kind) names nothing the table can hold, and
    /// nullptr is the answer. The id is read off the representation to reach its cell, and the cell
    /// is compared by identity: the representation of a value and the value are one object.
    const GCGraph *heldGraphOf(const camel::graph::Graph &graph) const {
        const auto *runtime = dynamic_cast<const GCGraph *>(&graph);
        return runtime != nullptr ? heldGraph(*runtime) : nullptr;
    }
    /// The graph this program holds that *is* `graph`: a graph's identity is the value itself
    /// (design principles 2.3), and `byId_` is "the graph this program holds sits at the value of
    /// its own id". So the answer is one cell of the table and one pointer comparison -- not a
    /// scan, and not the id alone: a graph of another program, a draft, or a version a commit
    /// replaced holds a cell that is empty or holds a different value, and nullptr is the answer
    /// those are owed, which is a real answer and not a miss to be searched for.
    const GCGraph *heldGraph(const GCGraph &graph) const {
        if (!isValid(graph.id())) {
            return nullptr;
        }
        const size_t index = toValue(graph.id());
        return index < byId_.size() && byId_[index] == &graph ? &graph : nullptr;
    }
    void note(GCGraph *graph, GraphId id);
    void noteAll();
    /// What own_ records of a graph a satellite owns: it adds it, or it took it in.
    static constexpr uint8_t kOwnAddedHere = 1;
    static constexpr uint8_t kOwnTakenIn   = 2;
    /// Records that the satellite owns `graph` (own_ is indexed like byId_).
    void markOwn(GraphId id, uint8_t how) {
        const size_t index = toValue(id);
        if (index >= own_.size()) {
            own_.resize(index + 1, 0);
        }
        own_[index] = how;
    }
    GCGraphManager *manager_ = nullptr; // set for a program the manager owns
    std::vector<GCGraph *> byId_; // indexed by the value of the GraphId; nullptr where absent
    // Satellite: 1 where the graph is one it adds, 2 where it took it in, 0 where it inherited it.
    std::vector<uint8_t> own_;
    bool satellite_          = false;
    uint64_t version_        = 0;
    size_t count_            = 0;
    GCGraph *root_           = nullptr;
    RuntimeSpecializationTable specializations_;
    /// The context this program is of (context(), non-owning): the rules a rewrite types a node
    /// through are that context's, and they go out of the world with it.
    std::shared_ptr<camel::core::context::Context> context_;
    /// The environment tables of this load (envTables()). The load attaches them; a copy is a
    /// different program and carries none. The tables are immutable; the set and the tables are
    /// graph-space objects the manager's sweep frees, and this program is one of the roots that
    /// keeps them (the transitional index).
    const EnvTableSet *envTables_ = nullptr;
    std::unordered_map<GraphId, const EnvTable *> graphTables_;
    std::unordered_map<GraphId, std::string> graphTableModules_;
    /// Whether the commit that produced this program recorded made graphs (see hasMadeRecord); the
    /// record of a single graph is the graph's own flag (`GCGraph::madeByPass`).
    bool madeRecorded_ = false;
    /// Whether the manager published this program: its tables, graphs and root were complete when
    /// it entered the query list, and it has been read-only since. A draft is false; a copy made
    /// from a published program is a new draft and is false too.
    bool queryable_ = false;
    /// Whether the manager lets the facts store read this program for its graphs after it is
    /// finished: a transform's encoded group program and a closure program are read-only then, but
    /// they are not committed and are not answers to `programOf`. The facts store still has to
    /// resolve their graphs (their callees and sequence facts) in the program that holds them; a
    /// session's working table is never marked, so facts on a committed graph it copies keep
    /// answering the committed program.
    bool factsVisible_ = false;
    /// Whether this program is a closure program (made by closureProgramFor over one function
    /// value): it is a lookup over a value, not a program the value was made in, so a lookup
    /// that answers the program a closure is built from skips it and the answer does not move
    /// from one closure program to the next.
    bool closureProgram_ = false;
};
template <class ResolveCall, class ResolveLineage>
std::vector<GraphEdge> graphEdges(
    const Program *program, const GCGraph &graph, std::initializer_list<GraphEdgeKind> kinds,
    ResolveCall &&resolveCall, ResolveLineage &&resolveLineage) {
    std::vector<GraphEdge> edges;
    const auto wants = [&](GraphEdgeKind kind) {
        return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
    };
    const auto add = [&](GCGraph *target, GraphEdgeKind kind, std::uint8_t roles) {
        if (target != nullptr && wants(kind)) {
            edges.push_back(GraphEdge{target, kind, roles});
        }
    };
    const auto refs = graph.refs();
    for (size_t i = 0; i < refs.size(); ++i) {
        const std::uint8_t roles = graph.refRoles(i);
        add(refs[i],
            (roles & kGraphRefStatic) != 0 ? kEdgeStatic
            : (roles & kGraphRefRule) != 0 ? kEdgeRule
                                           : kEdgeDecl,
            roles);
    }
    if (graph.hasNodePayload() &&
        (wants(kEdgeCall) || wants(kEdgeCallValue) || wants(kEdgeFunctionValue))) {
        for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
            const gc_node_ref_t ref = it.ref();
            if (graph.calleeNameOf(ref) != camel::core::kEmptySym) {
                if (wants(kEdgeCall)) {
                    GCGraph *target = nullptr;
                    if constexpr (std::is_null_pointer_v<std::decay_t<ResolveCall>>) {
                        target = program != nullptr
                                     ? program->calleeOf(program->tableForGraph(graph), graph, ref)
                                     : nullptr;
                    } else {
                        target = resolveCall(graph, ref);
                    }
                    add(target, kEdgeCall, 0);
                }
            } else if (wants(kEdgeCallValue)) {
                // The graph a by-value callee names is the call's own target whether or not this
                // program holds it; a walk over a generated graph of another program still reaches
                // the version the graph carries.
                GCGraph *target = program != nullptr
                                      ? program->calleeOf(program->tableForGraph(graph), graph, ref)
                                      : nullptr;
                if (target == nullptr) {
                    target = const_cast<GCGraph *>(graph.calleeGraphOf(ref));
                }
                add(target, kEdgeCallValue, 0);
            }
            if (wants(kEdgeFunctionValue) && program != nullptr) {
                const auto *target = dynamic_cast<const GCGraph *>(
                    functionValueTarget(*program, graph, static_cast<std::uint32_t>(ref)));
                add(const_cast<GCGraph *>(target), kEdgeFunctionValue, 0);
            }
        }
    }
    if constexpr (!std::is_null_pointer_v<std::decay_t<ResolveLineage>>) {
        resolveLineage(graph, [&](GCGraph *target) { add(target, kEdgeLineage, 0); });
    }
    return edges;
}

/// The closure program of `function`: the program whose root is the value's graph and whose
/// tables are the closure of its environment table. The program is determined by the pair
/// (graph version, environment table), is built once by the first ask for that pair and is kept
/// by the graph version itself, which traces it and frees it with the version; a value with the
/// same graph and table gets the same program. `function` is updated to where the collector put
/// the value while the closure was built.
const Program *closureProgramFor(camel::core::context::Context &context, Function *&function);

/// A program of its own, owned by `context`, for graphs created while the program runs and
/// belonging to no commit (the gradient of a function, an outlined region): the graphs of
/// `base` and `graphs`, the first of them its root. The graphs are rooted for the context's
/// lifetime.
const Program *makeProgram(
    camel::core::context::Context &context, const Program *base, std::span<GCGraph *const> graphs);

/// Makes the function values the static slots of `graphs` hold name the graph `program` holds.
///
/// A function value names the graph of the program it was made in (`Function::graph`, func.h), and
/// what it names has to be the version that program holds: the back end places a graph by asking
/// the program for its id. A value can name a version the program no longer holds when it was
/// cloned while the commit was still making the versions (a graph of the closure allocated after
/// the holder), or when it was made by an encode whose graph bodies were installed afterwards (a
/// unit read from the module cache, whose graph numbers held placeholders at the encode). This
/// rebinds each value whose graph id `program` holds a version at -- in the slots of `graphs` and
/// of the closures the values capture -- to the version `program` holds, and makes the value name
/// `program`. A value still naming `previous`, the program a commit replaced, follows the new
/// program the same way: an entry value the root carries, and a value the commit cloned over a
/// graph the commit's program holds (`freshFunctions`, the values the commit's encode cloned). A
/// value the commit kept on `previous` follows only where the graph holding it names its graph in
/// its reference table. A value with no table yet follows when its graph is one of the program's
/// module graphs (a module function's value made before the tables were attached); a transform's
/// value over a graph no module table names keeps the program its graph was made in. A value
/// naming another program keeps what it names, and a value naming a graph `program` holds nothing
/// at is left as it is.
void rebindProgramFunctionValues(
    Program &program, std::span<GCGraph *const> graphs, const Program *previous = nullptr,
    const std::unordered_set<const ::Function *> *freshFunctions = nullptr);
/// The same over every graph `program` holds.
void rebindProgramFunctionValues(Program &program);

/// Whether `value` is a value of `program`. A value names the program it belongs to through the
/// environment table it carries: a table set is attached to one program, and the graph manager
/// records which program attached it (`Program::environmentTableOwner`), so the table, not the
/// graph, tells two versions apart -- they share the graph values a commit did not replace, and a
/// pass that hands back a value it was given keeps the value on the program it came from. A value
/// with no table yet -- a body encoded before its load attached the tables, a value built without
/// one -- names its graph only: it belongs to `program` when `program` holds that graph and its
/// module tables name it. A transform's value made over a graph of its own names a graph no
/// module table of this program names; it keeps belonging to the program its graph was made in,
/// even while this program holds the adopted graph.
bool valueBelongsToProgram(const Program &program, const Function &value);

/// Gives a published program the module table its values resolve names in: the table the program
/// that built the rule's sides attached, handed over with the instance as it was made. A program
/// built while its module is still compiling has no table yet and takes it when it is first read.
/// The pinned program holds that set, so the set stays alive as long as the program can be read;
/// the graph index names every graph of the program, including the lambdas and helpers a transform
/// built beside it, so all of them resolve their names in that module's table. Nothing is done
/// for a null program, an empty module key, a null table, or a program that already carries a
/// table or a graph index.
void attachModuleTable(
    camel::core::context::Context &context, const Program *program, const std::string &moduleKey,
    const camel::runtime::EnvTable *table);

/// Makes the by-value references of every graph `program` holds name the graph `program` holds.
///
/// A reference table entry holds the graph itself (`GCGraph::refs`, graph.h), and the program's
/// table can hold another version at the same id than the one the reference was made to: a graph
/// encoded while the graph numbers of a unit read from the module cache held placeholders resolved
/// its references to those placeholders, which the unit body then replaced, and a reference the
/// loader bound before another unit's body was installed names what the table held then. This
/// rebinds each by-value reference that names a graph whose id `program` holds another graph at
/// to the graph `program` holds; a by-name entry holds no graph and is left as it is, and a
/// reference whose graph the space no longer holds is left as it is too.
void rebindProgramGraphRefs(Program &program);

} // namespace camel::runtime
