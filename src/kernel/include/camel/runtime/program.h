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

#include "camel/core/rtdata/base.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_id.h"
#include "camel/runtime/specializations.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::runtime {

class GCGraphManager;

class Program final : public camel::core::rtdata::Object {
  public:
    Program() = default;
    /// A copy holds the same graphs; it is the manager's only when the caller reserved it (a
    /// session's work table is a Program of the context's, so that what it binds is freed).
    Program(const Program &other)
        : camel::core::rtdata::Object(), base_(other.base_), delta_(other.delta_),
          satellite_(other.satellite_), version_(other.version_), count_(other.count_),
          root_(other.root_), specializations_(other.specializations_), context_(other.context_) {}
    /// Assigning replaces the table and keeps whose program this is.
    Program &operator=(const Program &other) {
        base_            = other.base_;
        delta_           = other.delta_;
        satellite_       = other.satellite_;
        version_         = other.version_ + 1;
        count_           = other.count_;
        root_            = other.root_;
        specializations_ = other.specializations_;
        context_         = other.context_;
        // A copy is a new program and made nothing itself: the commit that produces one records
        // what it made on it (setMadeGraphs). Carrying the source's record would let a work table
        // or a satellite claim graphs it did not make.
        ownedTableBytes_ = 0;
        chargeNative();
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
    void onMoved() override {}
    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;

    /// The version of graph `id` this program holds; nullptr when it holds none.
    GCGraph *graph(GraphId id) const {
        const Slot *slot = slotOf(toValue(id));
        return slot != nullptr ? slot->graph : nullptr;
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
    GCGraph *calleeOf(const camel::graph::Graph &graph, gc_node_ref_t ref) const {
        const GCGraph *held = heldGraphOf(graph);
        return held == nullptr ? nullptr : this->graph(held->calleeIdOf(ref));
    }
    /// True when `graph` is one of the graphs this program holds -- by the identity it names, so a
    /// draft and a value of another program answer false whatever their addresses are.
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
    /// Views of the reference table of `graph` by role (GCGraphRefRole), resolved.
    std::vector<GCGraph *> dependencies(const GCGraph &graph) const {
        return resolve(graph.dependencies());
    }
    std::vector<GCGraph *> subGraphs(const GCGraph &graph) const {
        return resolve(graph.subGraphs());
    }
    std::vector<GCGraph *> staticGraphRefs(const GCGraph &graph) const {
        return resolve(graph.staticGraphRefs());
    }
    /// The graphs a declaration tag of `graph`'s declaration names (a derivative rule).
    std::vector<GCGraph *> ruleGraphs(const GCGraph &graph) const {
        return resolve(graph.ruleGraphs());
    }
    /// Calls `visitor` for every graph of the reference table of `graph`. The semantic body of an
    /// `#impl` function is not part of the ordinary program (design principles 10.4): a nested
    /// entry that leads to one is skipped, so an ordinary pass or a dump does not reach the
    /// body. A graph that takes the function's value still reaches it (a static or callee
    /// entry), and Program::implBodies lists the bodies for a consumer that expands on demand.
    template <typename Visitor> void traceGraphs(const GCGraph &graph, Visitor &&visitor) const {
        const auto refs = graph.refs();
        for (size_t i = 0; i < refs.size(); ++i) {
            if ((graph.refRoles(i) & camel::runtime::kGraphRefNested) != 0) {
                const GCGraph *target = this->graph(refs[i]);
                if (target != nullptr && target->isImplBody()) {
                    continue;
                }
            }
            if (GCGraph *found = this->graph(refs[i])) {
                visitor(found);
            }
        }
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
        forEachSlot([&](const Slot &slot) { graphs.push_back(slot.graph); });
        return graphs;
    }
    size_t size() const { return count_; }
    /// The semantic bodies of the program's `#impl` functions (GCGraph::isImplBody): the graphs
    /// an expansion reads, in the order of their ids. An ordinary call of such a function is a
    /// call of its kernel operator, so these graphs are usually not reachable from the root and
    /// a dump of the root does not show them (design principles 10.4).
    std::vector<GCGraph *> implBodies() const {
        std::vector<GCGraph *> bodies;
        forEachSlot([&](const Slot &slot) {
            if (slot.graph->isImplBody()) {
                bodies.push_back(slot.graph);
            }
        });
        return bodies;
    }
    /// One more than the largest id of a graph the program holds (0 when it holds none).
    size_t tableSize() const {
        const bool hasBase = base_ != nullptr && !base_->slots.empty();
        const uint32_t base  = hasBase ? base_->slots.back().id : 0;
        const uint32_t delta = delta_.empty() ? 0 : delta_.back().id;
        return hasBase || !delta_.empty() ? std::max(base, delta) + size_t{1} : 0;
    }
    /// Advances with every bind: equal versions of one program mean the same table.
    uint64_t version() const { return version_; }
    /// A satellite is a program made outside a commit (makeProgram, a draft group): the graphs
    /// of the program it was made over, so that every id resolves, and the ones it adds. What it
    /// owns is what it adds and what it takes in (bindTaken) -- a graph another program made and
    /// this one adopted, or one a session encoded for it. The others are the versions the base had
    /// then, which a later commit may have replaced and freed; those it only holds. A program
    /// that is not a satellite owns all it holds: no commit has moved past it.
    bool owns(GraphId id) const {
        if (!satellite_) {
            return graph(id) != nullptr;
        }
        const Slot *slot = slotOf(toValue(id));
        return slot != nullptr && slot->own != 0;
    }
    /// Binds `graph` as one the satellite adds. A graph this program adds is one it made, and that
    /// identity travels with the graph: `adoptMissing` hands it on, and a session that adopts it
    /// carries it into the commit's record (`RuntimeGraphDraftSession::adoptProgram`), so a pass
    /// that adopts a graph another program made is not refused for a graph it did not introduce.
    /// `bind` records nothing -- the encoder of a library or definition program uses it -- which is
    /// what keeps a real adoption refused and named.
    void bindOwn(GraphId id, GCGraph *graph) {
        satellite_ = true;
        bind(id, graph);
        markOwn(id, kOwnAddedHere);
        made_.insert(toValue(id));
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
        if (made) {
            made_.insert(toValue(id));
        }
    }
    /// Makes the program a satellite of what it holds.
    void makeSatellite() { satellite_ = true; }
    /// Binds the graphs `other` owns that this program does not hold. What `other` owns is closed
    /// under adoption -- every graph it took in was marked when it took it -- so one call hands on
    /// the whole chain `other` stands on, and no program is ever walked: two programs that adopted
    /// each other cannot recurse, and a second call adds nothing because a graph already held is
    /// left as it is. An entry `other` inherited from its base is not handed on; that version is
    /// the base's, and a later commit may have moved past it. The graphs `other` made are handed
    /// on as made, closed the same way: a program that took such a graph in records it as made
    /// (its own `bindTaken`), so the maker's identity travels down a chain as far as the graph
    /// does.
    void adoptMissing(const Program &other) {
        if (&other == this) {
            return;
        }
        // The graphs are read first and bound after: binding changes the table the walk reads.
        std::vector<Slot> taken;
        other.forEachSlot([&](const Slot &slot) {
            const GraphId id = static_cast<GraphId>(slot.id);
            if (other.owns(id) && graph(id) == nullptr) {
                taken.push_back(slot);
            }
        });
        for (const Slot &slot : taken) {
            bindTaken(static_cast<GraphId>(slot.id), slot.graph, other.made_.contains(slot.id));
        }
    }
    /// Construction; see the file comment.
    void bind(GraphId id, GCGraph *graph) {
        ++version_;
        if (manager_ != nullptr && graph != nullptr) {
            note(graph, id);
        }
        setSlot(toValue(id), graph, std::nullopt);
    }
    void setRoot(GCGraph *root) { root_ = root; }
    /// Gives up a construction that failed half way (the encoder ran out of memory): the program
    /// holds no graph afterwards, and each graph in `unconstructed` -- memory bound but never
    /// built into a graph -- is forgotten by the manager, so that nothing destructs or traces it.
    void abandonConstruction(std::span<GCGraph *const> unconstructed);

    /// The graphs the commit that made this program made itself (a specialization, an outlined
    /// region, a graph a transaction built): the ids a pass may find in the table it hands back
    /// beside the ones the program it was given held. `hasMadeGraphs` says whether a commit
    /// recorded them at all: a program that no such commit produced has no record, and a reader
    /// that needs `made` must say it cannot see rather than take `produced - given` for it --
    /// that difference would make "nothing was introduced" true by construction
    /// (src/kernel/execute/pass.cpp, `introducedGraphsViolation`). Carried forward by a commit
    /// from the program it rewrites, so a pass that makes a graph in one commit and hands the
    /// program on in another does not lose it.
    ///
    /// Written by three places only, and each says who made the graph: `setMadeGraphs` (the commit
    /// that produced this program), `bindOwn` (a satellite program adds it) and
    /// `bindTaken(..., made)` (a program that declared the graph made handed it on through
    /// `adoptMissing`). `bind` writes none of them: a library or definition program is encoded with
    /// `bind`, so it declares no made graph and adopting its graphs is still the violation the
    /// boundary names.
    bool hasMadeGraphs() const { return madeRecorded_; }
    const std::unordered_set<uint32_t> &madeGraphs() const { return made_; }
    void setMadeGraphs(std::unordered_set<uint32_t> ids) {
        made_         = std::move(ids);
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
        context_ = context;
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
    /// (design principles 2.3), and the table is "the graph this program holds sits at the value of
    /// its own id". So the answer is one cell of the table and one pointer comparison -- not a
    /// scan, and not the id alone: a graph of another program, a draft, or a version a commit
    /// replaced holds a cell that is empty or holds a different value, and nullptr is the answer
    /// those are owed, which is a real answer and not a miss to be searched for.
    const GCGraph *heldGraph(const GCGraph &graph) const {
        const Slot *slot = slotOf(toValue(graph.id()));
        return slot != nullptr && slot->graph == &graph ? &graph : nullptr;
    }
    void note(GCGraph *graph, GraphId id);
    void noteAll();
    /// What a slot's `own` records of a graph a satellite owns: it adds it, or it took it in.
    static constexpr uint8_t kOwnAddedHere = 1;
    static constexpr uint8_t kOwnTakenIn   = 2;
    /// Records that the satellite owns the graph bound at `id`.
    void markOwn(GraphId id, uint8_t how) {
        const Slot *slot = slotOf(toValue(id));
        if (slot != nullptr) {
            setSlot(toValue(id), slot->graph, how);
        }
    }

    /// A graph the program holds: its id, the graph, and what a satellite records of it (1 where the
    /// graph is one it adds, 2 where it took it in, 0 where it inherited it).
    struct Slot {
        uint32_t id    = 0;
        uint8_t own    = 0;
        GCGraph *graph = nullptr; // null only in `delta_`, where it says the graph left the base
    };
    /// The graphs a program holds, by id, kept apart from the program so that programs made over
    /// one another share them: a copy of a program shares the table and copies only what it changed
    /// (`delta_`). The table is sparse over the graphs held, never over the run's id counter -- ids
    /// are never reused, so an array indexed by id would grow with every graph the context ever
    /// made, in every program, and a program that adds one graph would pay for all of them.
    struct Table {
        std::vector<Slot> slots;       // ascending by id
        std::vector<int32_t> position; // id -> index in `slots`, -1 where absent; empty when sparse
        const Slot *find(uint32_t id) const {
            if (!position.empty()) {
                return id < position.size() && position[id] >= 0 ? &slots[size_t(position[id])]
                                                                  : nullptr;
            }
            const auto it = std::lower_bound(
                slots.begin(),
                slots.end(),
                id,
                [](const Slot &slot, uint32_t key) { return slot.id < key; });
            return it != slots.end() && it->id == id ? &*it : nullptr;
        }
    };
    /// The slot at `id`, as the program holds it: what it changed, then the shared table.
    const Slot *slotOf(uint32_t id) const {
        if (!delta_.empty()) {
            const auto it = std::lower_bound(
                delta_.begin(),
                delta_.end(),
                id,
                [](const Slot &slot, uint32_t key) { return slot.id < key; });
            if (it != delta_.end() && it->id == id) {
                return it->graph != nullptr ? &*it : nullptr;
            }
        }
        return base_ != nullptr ? base_->find(id) : nullptr;
    }
    /// Calls `visit(slot)` for every graph held, in the order of the ids.
    template <typename Visit> void forEachSlot(Visit &&visit) const {
        const std::vector<Slot> none;
        const std::vector<Slot> &base = base_ != nullptr ? base_->slots : none;
        size_t i = 0, j = 0;
        while (i < base.size() || j < delta_.size()) {
            if (j == delta_.size() || (i < base.size() && base[i].id < delta_[j].id)) {
                visit(base[i++]);
            } else {
                if (i < base.size() && base[i].id == delta_[j].id) {
                    ++i;
                }
                if (delta_[j].graph != nullptr) {
                    visit(delta_[j]);
                }
                ++j;
            }
        }
    }
    /// Binds `graph` at `id` (null removes it); `own` is kept when not given.
    void setSlot(uint32_t id, GCGraph *graph, std::optional<uint8_t> own) {
        const Slot *held = slotOf(id);
        if (held == nullptr && graph != nullptr) {
            ++count_;
        } else if (held != nullptr && graph == nullptr) {
            --count_;
        }
        const Slot next{id, own.value_or(held != nullptr ? held->own : uint8_t{0}), graph};
        const bool inBase = base_ != nullptr && base_->find(id) != nullptr;
        auto it           = std::lower_bound(
            delta_.begin(),
            delta_.end(),
            id,
            [](const Slot &slot, uint32_t key) { return slot.id < key; });
        if (it != delta_.end() && it->id == id) {
            if (graph == nullptr && !inBase) {
                delta_.erase(it);
            } else {
                *it = next;
            }
        } else if (graph != nullptr || inBase) {
            delta_.insert(it, next);
        }
        sealIfLarge();
        chargeNative();
    }
    /// What the program changed becomes part of its table when it is no longer small beside it, so
    /// a lookup stays a probe of a few slots and then one array read.
    void sealIfLarge() {
        const size_t baseSize = base_ != nullptr ? base_->slots.size() : 0;
        if (delta_.size() <= std::max<size_t>(64, baseSize / 4)) {
            return;
        }
        auto sealed = std::make_shared<Table>();
        sealed->slots.reserve(count_);
        forEachSlot([&](const Slot &slot) { sealed->slots.push_back(slot); });
        const size_t span = sealed->slots.empty() ? 0 : size_t(sealed->slots.back().id) + 1;
        if (span <= 4 * sealed->slots.size() + 256) {
            sealed->position.assign(span, -1);
            for (size_t k = 0; k < sealed->slots.size(); ++k) {
                sealed->position[sealed->slots[k].id] = int32_t(k);
            }
        }
        ownedTableBytes_ = sealed->slots.capacity() * sizeof(Slot) + sealed->position.capacity() * sizeof(int32_t);
        base_ = std::move(sealed);
        delta_.clear();
        delta_.shrink_to_fit();
    }
    /// What the manager counts of this program toward the collection it asks for: the native memory
    /// it owns (what it changed, and the table it sealed), which the graph space does not show.
    void chargeNative();
    size_t ownedTableBytes_ = 0;
    size_t nativeCharged_   = 0;
    GCGraphManager *manager_ = nullptr; // set for a program the manager owns
    std::shared_ptr<const Table> base_; // the graphs held when the program was last sealed, shared
    std::vector<Slot> delta_;           // what changed since, ascending by id
    bool satellite_          = false;
    uint64_t version_        = 0;
    size_t count_            = 0;
    GCGraph *root_           = nullptr;
    RuntimeSpecializationTable specializations_;
    /// The context this program is of (context(), non-owning): the rules a rewrite types a node
    /// through are that context's, and they go out of the world with it.
    std::shared_ptr<camel::core::context::Context> context_;
    /// The ids of the graphs the commit that made this program made (see hasMadeGraphs): not a
    /// copy of the table it came from, and not a difference of tables.
    std::unordered_set<uint32_t> made_;
    bool madeRecorded_ = false;
};

/// Makes the function values among the static values of `graph` name `to` where `to` holds the
/// version of their graph that they find today. A graph a commit left as it was keeps its static
/// values; they would otherwise name the program before, and through it every version that
/// program holds.
void retargetFunctions(GCGraph *graph, const Program &to);

/// A program of its own, owned by `context`, for graphs created while the program runs and
/// belonging to no commit (the gradient of a function, an outlined region): the graphs of
/// `base` and `graphs`, the first of them its root. The graphs are rooted for the context's
/// lifetime.
const Program *makeProgram(
    camel::core::context::Context &context, const Program *base, std::span<GCGraph *const> graphs);

} // namespace camel::runtime
