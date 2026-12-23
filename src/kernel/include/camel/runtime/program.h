// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program snapshot (docs/design/graph-store, 4.2): a table from GraphId to the current
 * version of that graph. The pipeline hands a Program from pass to pass, a Context holds the
 * one that is installed, and a function value holds the Program it was made in together with
 * the GraphId of its graph and finds the graph through the table.
 *
 * A Program is built once, while the encoder or a commit is still producing the graphs it
 * holds (bind, setRoot), and is not changed after it is published; a rewrite makes a new one.
 * A Program is an object of the graph space, like the graphs: it traces the graphs of its
 * table, a function value traces the Program it was made in, and what no root, no function
 * value and no running call reaches is freed (graph.h, GCGraphManager). A graph version lives
 * as long as some Program holds it. Graphs a transform creates while the program runs (the
 * gradient of a function) form a Program of their own on top of the one they were made over.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/core/rtdata/base.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/specializations.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::runtime {

class GCGraphManager;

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
          envTables_(other.envTables_), graphTables_(other.graphTables_) {}
    /// Assigning replaces the table and keeps whose program this is.
    Program &operator=(const Program &other) {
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
        envTables_.reset();
        graphTables_.clear();
        // A copy is a new program and made nothing itself: the commit that produces one records
        // what it made on it (setMadeGraphs). Carrying the source's record would let a work table
        // or a satellite claim graphs it did not make.
        made_.clear();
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
    /// regions (design principles 3.10). nullptr where the id names no graph of the program.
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
        for (const auto &table : envTables_->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const EnvEntry &entry : table->entries()) {
                if (entry.graph == graph) {
                    return table.get();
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
    const EnvTable *tableForGraph(const camel::graph::Graph &graph) const {
        return tableForGraph(dynamic_cast<const GCGraph *>(&graph));
    }
    /// The table of the program's root graph. A value made for the root and a generated graph
    /// whose caller is the root function take this table; the holder carries it from there.
    const EnvTable *rootTable() const { return tableForGraph(root_); }
    /// The graph a by-name callee names: looked up in the environment table the caller holds by
    /// the encoded key the reference stores. A miss answers nullptr; it is never guessed from a
    /// name. The table comes from the holder function value; a caller without one -- a generated
    /// graph the loader index did not map -- selects the table that owns the key and still answers
    /// only through that table.
    GCGraph *calleeOfName(const EnvTable *table, camel::core::SymId name) const {
        if (name == camel::core::kEmptySym) {
            return nullptr;
        }
        if (table == nullptr && envTables_ != nullptr) {
            table = envTables_->tableForEntry(camel::core::symbolText(name));
        }
        if (table == nullptr) {
            return nullptr;
        }
        const EnvEntry *entry = table->lookup(camel::core::symbolText(name));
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
    /// The graphs a declaration tag of `graph`'s declaration names (a derivative rule).
    std::vector<GCGraph *> ruleGraphs(const GCGraph &graph) const { return graph.ruleGraphs(); }
    /// Calls `visitor` for every graph of the reference table of `graph`. The semantic body of an
    /// `#impl` function is not part of the ordinary program (design principles 10.4): a nested
    /// entry that leads to one is skipped, so an ordinary pass or a dump does not reach the
    /// body. A graph that takes the function's value or calls it still reaches it (a static,
    /// callee or named-call entry), and Program::implBodies lists the bodies for a consumer that
    /// expands on demand.
    template <typename Visitor> void traceGraphs(const GCGraph &graph, Visitor &&visitor) const {
        const auto refs = graph.refs();
        for (size_t i = 0; i < refs.size(); ++i) {
            // A by-name reference holds no graph: the environment table is what turns its name
            // into a graph (below). A by-value reference holds the target graph itself.
            GCGraph *found = refs[i];
            if (found == nullptr) {
                continue;
            }
            // A by-value reference with no role is a graph the graph holds as a value (a
            // lambda, a branch arm, a nested declaration): only such a reference is an ordinary
            // nested entry, and a static, callee or rule reference still reaches the body.
            if (graph.refRoles(i) == 0 && found->isImplBody()) {
                continue;
            }
            visitor(found);
        }
        // A by-name direct call is a reference entry in the table, but it has no graph id to look
        // up: the environment table is what turns its name into a graph. A caller reaches that
        // callee just as a by-value caller does, so a closure walk that reads only the ids would
        // leave a named callee behind. The callee is reached whether or not it is the semantic
        // body of an `#impl` function: a direct call to that body runs it, and a caller that holds
        // the call must hold the code the call reaches.
        if (graph.hasNodePayload()) {
            for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
                if (graph.calleeNameOf(it.ref()) == camel::core::kEmptySym) {
                    continue;
                }
                if (GCGraph *found = calleeOf(tableForGraph(graph), graph, it.ref())) {
                    visitor(found);
                }
            }
        }
    }
    /// Every graph these roots reach: the reference table of a graph (every role of it -- a
    /// function value a node holds, a nested body's entry, a declaration tag), the graphs a
    /// declaration tag of it names (a rule body), and the callee of each FUNC node (a call names
    /// its callee outside the reference table, so a walk that stops at the references leaves a
    /// callee behind and a program that binds the caller without it has a call nothing can run).
    ///
    /// The root set is the parameter, and there is one walk, because two questions are asked of it
    /// and they have to be the same walk: `collectEffects` asks what the program *runs* (the entry
    /// alone, src/kernel/execute/pass.cpp), a commit asks what the program *keeps* (`keptGraphs`,
    /// the entry and the program's declarations). Two implementations would make "kept but not run"
    /// a difference between two walks instead of a fact about the program.
    std::vector<GCGraph *> reachableFrom(std::span<GCGraph *> roots) const {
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
            for (GCGraph *next : graph->refs()) {
                if (next != nullptr) {
                    worklist.push_back(next);
                }
            }
            for (GCGraph *rule : graph->ruleGraphs()) {
                worklist.push_back(rule);
            }
            if (graph->hasNodePayload()) {
                for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
                    if (GCGraph *callee = calleeOf(tableForGraph(*graph), *graph, it.ref())) {
                        worklist.push_back(callee);
                    }
                }
            }
        }
        return graphs;
    }
    /// Every graph `root` reaches through the walk above. `traceGraphs` is the walk an ordinary
    /// pass takes and it skips the nested entry that leads to the body of an `#impl` function; a
    /// program that holds such a body holds what the body refers to (design principles 10.4), so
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
    /// a dump of the root does not show them (design principles 10.4).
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
    /// is still read on demand (design principles 10.4), so this is the one list of holders -- a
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
    /// One holder of this program as the target of a graph (values-memory.cn.md section 8): an edit
    /// session, a handle of a published program, a function value made for one of its graphs, a C++
    /// holder through ProgramHold. The hold is a count on the program itself: taking adds one,
    /// giving back subtracts one, and the graph-space collection roots every program whose count is
    /// above zero. No table and no lock: a holder on another thread takes its hold in one atomic
    /// increment. A copy is a different program and starts with none.
    void takeGraphHold() const noexcept { graphHolds_.fetch_add(1, std::memory_order_relaxed); }
    void returnGraphHold() const noexcept {
        const uint32_t before = graphHolds_.fetch_sub(1, std::memory_order_acq_rel);
        ASSERT(before > 0, "A graph hold was given back that was never taken.");
    }
    uint32_t graphHolds() const noexcept { return graphHolds_.load(std::memory_order_acquire); }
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
    /// identity travels with the graph: a session that adopts it hands it on and carries it into
    /// the commit's record (`RuntimeGraphDraftSession::adoptProgram`), so a pass that adopts a
    /// graph another program made is not refused for a graph it did not introduce. `bind` records
    /// nothing -- the encoder of a library or definition program uses it -- which is what keeps a
    /// real adoption refused and named.
    void bindOwn(GraphId id, GCGraph *graph) {
        satellite_ = true;
        bind(id, graph);
        markOwn(id, kOwnAddedHere);
        if (graph != nullptr) {
            made_.insert(graph);
        }
    }
    /// `bindOwn` for a block the encoder has not built the graph in yet (`bindBlock`): a draft
    /// group binds every member it is about to encode before it encodes any, so that each member
    /// resolves the others' new versions by id while it is encoded.
    void bindOwnBlock(GraphId id, GCGraph *block) {
        satellite_ = true;
        bindBlock(id, block);
        markOwn(id, kOwnAddedHere);
        if (block != nullptr) {
            made_.insert(block);
        }
    }
    /// Binds `graph` as one the satellite takes in rather than inherits: a graph it adopted from
    /// another program, or one a session encoded for it. It is not a version the base had, so
    /// handing it on to a third program is as safe as handing on one it adds -- and that is what
    /// carries a chain of programs (a cut of a cut, a gradient of a gradient) the whole way down.
    /// A program that is not a satellite owns everything it holds already, and taking a graph in
    /// must not turn it into one that owns only part of its table. `made` says the source declared
    /// the graph its own (see `Program::madeGraphs`): the maker's identity travels with the graph,
    /// so the program that takes it in holds it as made too.
    void bindTaken(GraphId id, GCGraph *graph, bool made = false) {
        bind(id, graph);
        if (satellite_) {
            markOwn(id, kOwnTakenIn);
        }
        if (made && graph != nullptr) {
            made_.insert(graph);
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
    void makeSatellite() { satellite_ = true; }
    /// Construction; see the file comment. The id is the graph's allocated GraphId; a graph is
    /// never bound under GraphId::Invalid (0), which is not a key, in any build.
    void bind(GraphId id, GCGraph *graph) {
        GUARD(
            isValid(id),
            "A graph was bound under GraphId::Invalid (0); a bind needs an allocated graph id.");
        ++version_;
        if (manager_ != nullptr && graph != nullptr) {
            note(graph, id);
        }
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
        // The record names the graphs the table holds, by the graph itself. A cell this bind
        // replaced or emptied gives up its old graph only when no other id still holds that same
        // graph: one graph may be bound under two ids, and replacing one of them is not a reason
        // to forget that the program made it.
        if (old != nullptr && old != graph && made_.contains(old)) {
            const bool stillHeld = [&] {
                for (const GCGraph *held : byId_) {
                    if (held == old) {
                        return true;
                    }
                }
                return false;
            }();
            if (!stillHeld) {
                made_.erase(old);
            }
        }
        assertMadeGraphsHeld();
    }
    /// Binds a block the table will hold before the graph is built in it: a commit allocates every
    /// new version of its graph, binds it, and encodes it afterwards (`draft_session.cpp`), so that
    /// the versions it encodes can write the references to one another by id. A block is not a
    /// graph: no reader may take it for one, and the facts store is told its identity only once it
    /// is built (`noteBuilt`), so a commit its checks refuse leaves blocks that never were versions
    /// of the identity line (`noteGraphBlock`, graph.h).
    void bindBlock(GraphId id, GCGraph *block) {
        camel::runtime::noteGraphBlock(block);
        bind(id, block);
    }
    /// Announces the block the table holds at `graph`'s id as the graph the encoder built in it:
    /// the block stops being one (`noteGraphBuilt`, graph.h) and the facts store learns the
    /// graph's identity then, not at the bind.
    void noteBuilt(GCGraph *graph) {
        if (graph == nullptr) {
            return;
        }
        camel::runtime::noteGraphBuilt(graph);
        if (manager_ != nullptr) {
            note(graph, graph->id());
        }
    }
    void setRoot(GCGraph *root) { root_ = root; }
    /// Gives up a construction that failed half way (the encoder ran out of memory): the program
    /// holds no graph afterwards, and each graph in `unconstructed` -- memory bound but never
    /// built into a graph -- is forgotten by the manager, so that nothing destructs or traces it.
    void abandonConstruction(std::span<GCGraph *const> unconstructed);

    /// The graphs the commit that made this program made itself (a specialization, an outlined
    /// region, a graph a transaction built): the graph values a pass may find in the table it
    /// hands back beside the ones the program it was given held. `hasMadeGraphs` says whether a
    /// commit recorded them at all: a program that no such commit produced has no record, and a
    /// reader that needs `made` must say it cannot see rather than take `produced - given` for it
    /// -- that difference would make "nothing was introduced" true by construction
    /// (src/kernel/execute/pass.cpp, `introducedGraphsViolation`). Carried forward by a commit
    /// from the program it rewrites, so a pass that makes a graph in one commit and hands the
    /// program on in another does not lose it.
    ///
    /// A made graph is named by its graph value, not by its id: a copy this commit encoded is
    /// another graph with the same id, and it is the copy the record has to name. The record holds
    /// only graphs the table currently holds (the invariant `assertMadeGraphsHeld` checks in a
    /// Debug build), so it never keeps an address the collector may hand to a later graph.
    ///
    /// Written by three places only, and each says who made the graph: `setMadeGraphs` (the commit
    /// that produced this program), `bindOwn` (a satellite program adds it) and
    /// `bindTaken(..., made)` (a session adopted a graph the program that made it declared made).
    /// `bind` writes none of them: a library or definition program is encoded with
    /// `bind`, so it declares no made graph and adopting its graphs is still the violation the
    /// boundary names.
    bool hasMadeGraphs() const { return madeRecorded_; }
    const std::unordered_set<const GCGraph *> &madeGraphs() const { return made_; }
    void setMadeGraphs(std::unordered_set<const GCGraph *> graphs) {
        made_         = std::move(graphs);
        madeRecorded_ = true;
        assertMadeGraphsHeld();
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
        context_ = context;
    }

    /// The environment tables of the load that made this program (env_table.h): one table per
    /// module, shared within the load, built from the compile side's rows after every unit --
    /// including a cache hit -- is loaded. The program version keeps its table set as the
    /// transition's index; a by-name reference resolves through the table its holder carries
    /// (`Function::envTable()`), and a caller without a holder selects the table by
    /// `tableForGraph` and still answers only through the table.
    const EnvTableSet *envTables() const { return envTables_.get(); }
    void setEnvTables(std::shared_ptr<const EnvTableSet> tables) {
        if (envTables_ != tables) {
            noteEnvironmentTablesChanged();
        }
        envTables_ = std::move(tables);
    }
    /// A working copy of another program holds the same graphs and the same names: a session's
    /// work table answers a by-name call through the tables of the program it copies, exactly as
    /// that program does. It is not a load of its own, so it does not build a second table set.
    void adoptEnvironmentTables(const Program &other) {
        envTables_   = other.envTables_;
        graphTables_ = other.graphTables_;
    }

    /// The graph to module-table index of this program version. It selects the table a caller
    /// without a holder function value resolves through; the lookup itself is `EnvTable::lookup`.
    const std::unordered_map<GraphId, const EnvTable *> &graphEnvTables() const {
        return graphTables_;
    }
    void setGraphEnvTables(std::unordered_map<GraphId, const EnvTable *> tables) {
        graphTables_ = std::move(tables);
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
    /// The record of made graphs names only graphs this program's table holds: the table is what a
    /// made graph is delivered through, and a record of a graph the table has given up could name a
    /// freed address a later graph takes. A Debug-only check; Release does not read the record.
    void assertMadeGraphsHeld() const {
#ifndef NDEBUG
        for (const GCGraph *graph : made_) {
            bool held = false;
            for (const GCGraph *candidate : byId_) {
                if (candidate == graph) {
                    held = true;
                    break;
                }
            }
            ASSERT(held, "A graph recorded as made is not held by this program.");
        }
#endif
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
    /// The graph holds of this program (takeGraphHold): a count on the target, not a list of the
    /// holders, so a collection reads the count of every program it has and nothing is locked or
    /// maintained on the way in or out.
    mutable std::atomic<uint32_t> graphHolds_{0};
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
    /// different program and carries none. The tables are immutable and shared within the load,
    /// and they do not trace or root the graphs they name.
    std::shared_ptr<const EnvTableSet> envTables_;
    std::unordered_map<GraphId, const EnvTable *> graphTables_;
    /// The graphs the commit that made this program made (see hasMadeGraphs), by graph value: not
    /// a copy of the table it came from, and not a difference of tables. The invariant above keeps
    /// every entry among the graphs the table holds.
    std::unordered_set<const GCGraph *> made_;
    bool madeRecorded_ = false;
};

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
/// rebinds each value made in `program` whose graph id `program` holds another version at -- in
/// the slots of `graphs` and of the closures the values capture -- to the version `program` holds.
/// A value made in another program, or naming a graph `program` holds nothing at, is left as it is.
void rebindProgramFunctionValues(Program &program, std::span<GCGraph *const> graphs);
/// The same over every graph `program` holds.
void rebindProgramFunctionValues(Program &program);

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
