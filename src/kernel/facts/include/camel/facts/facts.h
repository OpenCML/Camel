// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The fact framework: everything derived from a graph, one store, one way to ask (core
 * abstractions section 4; docs/internals/facts.cn.md section 4).
 *
 * A fact is a declared function of a graph: a node's shape, a graph's effect summary, its
 * execution plan, its canonical form, an index instance, a loop's domain. The framework owns all
 * of them: it computes a fact when it is first asked for, keeps it, answers the next asker from
 * the store, and drops it when what it was computed from changed. A reader -- the graph builder,
 * a commit, a pass, a back end -- asks the framework and never computes a fact for itself, and
 * never keeps a cache of its own beside the store.
 *
 * The anchor is the graph, as a value. A fact is about one or more (graph, node) pairs, where the
 * graph is the graph itself -- the frozen graph a program holds, or the graph an editing session is
 * building (docs/internals/facts.cn.md 2) -- so a fact can be asked for while a program is
 * being built as well as about the graph it was built into. A view is only how a graph is read: an
 * adapter is made on demand, so its address neither names a graph nor stays with one, and a fact
 * keyed on it would be lost when the same graph is read through another. A fact about a frozen
 * graph lives as long as the program that holds it and is answered again and again; a fact about a
 * session's graph dies with the session, because what it was computed from does not outlive it.
 *
 * How a graph is read, and which version its content has, are the owner's: it hands both to the
 * store when it creates it (`GraphAccess`), because it is the only one that knows the
 * representations. A computation reads through that view; nothing is keyed on it.
 *
 * A fact says what it read, and that record is what invalidates it. A computation reports the
 * nodes and regions it read, the names it resolved and the graphs those names were bound to, and
 * the operator records it asked; the stamp of the stored fact holds that, so a fact is recomputed
 * when one of those changed and is kept when the graph changed elsewhere. A computation that
 * cannot report what it read declares the conservative dependence instead (`Dependence::Anchors`:
 * any change in the graph it is anchored on, and in the graphs that graph reaches, makes it
 * stale) -- today's rule, which is what a fact computed by code that was written before this
 * framework keeps. The precise rule is the reported one, and a kind that reports is the shape a
 * new fact is written in.
 *
 * Merging and monotonicity. A kind that is an analysis of parts states how two of its values
 * combine (`Kind::merge`): the value of a union is the merge of the values of the parts, and the
 * value of nothing is the identity. A kind that is a whole-graph answer with no such law (an
 * execution plan, a canonical order) states no merge and is only cached by version. A kind may
 * also state that it is monotone: adding nodes or edges never makes a stored value false. Both
 * are declarations of the kind, and the test tool that enumerates rule and fact declarations
 * checks them.
 *
 * The store belongs to the context that makes it, one per context (docs/internals/facts.cn.md 2: a
 * draft's results are dropped with the session, a frozen graph's facts last as long as the program
 * that holds it). Its key is the graph, as a value: a graph is held by the one store of the
 * context that made it, so "the graph is gone" and "the entries keyed on it are gone" are one
 * event -- the graph announces its own end from `~GCGraph` (`forgetGraph`), and a store that is
 * gone first leaves nothing for the announcement to find. The store belongs to nothing that is
 * dumped: facts are process-local, they are not copied into a graph and they change no document a
 * program prints.
 *
 * The core registers its kinds here: `core.arrangeable`, `core.controlRegions`, `core.shape`,
 * `core.constant`, `core.permissions`, `core.instance`, `core.reorder`, `core.targets`,
 * `core.calls`, `core.sequenceUse`, `core.range`, and the effect, resource and loop kinds
 * (`core.effects`, `core.nodeEffects`, `core.regionEffects`, `core.operatorEffects`,
 * `core.loopDomain`, `core.resources`, `core.portNeedsWholeSequence`). Modules register their own
 * kinds under their owner: the tiles module registers its five target kinds, and no kind but the
 * seven core ones is in the kernel's analysis table.
 *
 * Thread-safety: every member of the registry and of a store may be called from any thread. A
 * kind is registered while modules load; a value is computed at most once per stamp, even when
 * several threads ask at the same time.
 */

#pragma once

#include "camel/core/sequence_use.h"
#include "camel/ops/operator_record.h"

#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::graph {
/// The read-only view of a graph (docs/internals/facts.cn.md 2): how a graph is read and
/// nothing more. It is not the graph -- an adapter is made on demand, so its address neither names
/// a graph nor stays with one. Everything a fact reads from a graph, it reads through the view.
class GraphView;

/// The graph, as a value (design principles 2.3: in the process a graph's identity is the value
/// itself, not a number). A frozen graph and the graph an editing session is building are its two
/// representations, and every version of a graph is one such value. The graph lane declares it;
/// this header only names it, so that a fact can be anchored on the graph without the framework
/// learning what the graph is made of.
class Graph;
} // namespace camel::graph

namespace camel::core::sem {
/// The clause and the resource binding an operator's function slot names
/// (camel/core/resource_types.h). The facts layer only names them: an owner that answers
/// `GraphAccess::functionSlotClause` hands over the body and the clause, so a fact about an
/// operator reads its function slots without this layer including the runtime's resource header.
struct ResourceBinding;
struct ResourceSignature;
} // namespace camel::core::sem

namespace camel::facts {

/// The solved program state a `ProgramScope` holds: what one scope's fixed point found. Defined
/// with the solver; a store keeps the latest state per scope root and shares it with the scopes
/// that read it.
struct ProgramState;

/// The store a `ProgramScope` is pinned on: defined below, and named here before the scope's
/// constructor.
class Store;

/// The number a view gives a node: stable on one version line of the graph, which is all a fact
/// needs, since a fact is about one version (docs/design/graph-model/storage.cn.md).
using NodeId = std::uint32_t;

/// The number a kind is registered under, in registration order: a small integer, which is what a
/// graph's slot table is indexed by (`camel/runtime/fact_slots.h`).
using KindId                    = std::uint32_t;
inline constexpr KindId kNoKind = UINT32_MAX;

/// The anchor that is the graph as a whole rather than one node.
inline constexpr NodeId kWholeGraph = UINT32_MAX;

/// The number a view gives one of its regions (an arm of a branch, a loop's condition or body).
using RegionId                      = std::uint32_t;
inline constexpr RegionId kNoRegion = UINT32_MAX;

/// What a fact is about: a node of a graph, or the graph as a whole.
struct Anchor {
    /// The graph itself, by the value identity. Never a view of it: the same graph read through
    /// another adapter is the same anchor, and a graph that was collected at no time names another.
    // program-holder-exempt: long-lived-cache -- a store keeps anchors for the life of the
    // program, and a pin here would root every graph a fact was ever asked about.
    const graph::Graph *graph = nullptr;
    NodeId node               = kWholeGraph;
};

/// A name a computation resolved while it ran, and the graph it was bound to at that moment. A
/// name may be bound to a graph again later; the fact is stale when it was, because what it read
/// through the name is then a different graph.
struct NameRead {
    /// The graph whose environment table was read.
    const graph::Graph *in = nullptr;
    /// The identity of `in`. A pass that replaces a graph's object with the next version of the
    /// same content leaves the fact standing while the object it named is gone; the store asks the
    /// name again through the live graph on this identity line (`Store::nameReadsHoldLocked`). A
    /// store told nothing of its graphs records no identity and re-reads through `in` itself.
    std::uint64_t inIdentity = 0;
    std::string name;
    /// The graph the name was bound to; null when it was bound to nothing.
    const graph::Graph *holds = nullptr;
    /// The identity and revision of `holds` when the name was resolved. The store compares them
    /// with what the name resolves to now, so a binding that moved to a new version of the same
    /// graph -- or to another graph -- invalidates the fact even though `holds` may be gone.
    std::uint64_t holdsIdentity = 0;
    std::uint64_t holdsRevision = 0;
};

/// One function summary a value fact was derived from, as the stamp carries it: the function's
/// graph identity and the hash of its summary at the time.
struct SummaryRead {
    std::uint64_t graph   = 0;
    std::uint64_t version = 0;

    bool operator==(const SummaryRead &) const = default;
};

/// One graph a fact read, as the stamp carries it: the graph's identity on its version line and the
/// revision of its content at the time. The identity and not the address, because a fact outlives
/// the object: a commit encodes another version of the same identity, and the stamp has to compare
/// against *that* graph when the fact is asked about again. A stamp holding the address of a graph
/// that has ended would name a dead object, which is the defect the re-key removes.
struct VersionMark {
    std::uint64_t identity = 0;
    std::uint64_t revision = 0;

    bool operator==(const VersionMark &) const = default;
};

/// What a computation read: the record its stamp is made of.
struct Reads {
    /// The nodes whose own content it read (a node's version, not its graph's).
    std::vector<NodeId> nodes;
    /// The regions whose membership it read.
    std::vector<RegionId> regions;
    /// The graphs it read beyond the graphs its anchors name (`ReadLog::graph`). A graph read is
    /// stamped by identity and revision and covered by the same closure as an anchored graph: a
    /// change in a read graph, or in a graph it reaches, makes the fact stale.
    std::vector<VersionMark> graphs;
    /// The names it resolved.
    std::vector<NameRead> names;
    /// The operator records it asked, in the order it asked them.
    std::vector<ops::OperId> records;

    /// It read something no node's own version covers (who uses a node, a permission granted by an
    /// enclosing scope): the fact stays on the conservative rule and goes stale with its graph.
    bool uncovered = false;

    /// The fact was derived from a call structure: the calls the program makes and the function
    /// values they run (`callStructure` is the hash of that structure) and the summaries of the
    /// functions it read (`summaries`). Its stamp also holds the call structure's hash and those
    /// summaries' versions, so a change in either invalidates it without the anchored graph moving
    /// (`Dependence::CallStructure`).
    bool callDependent          = false;
    std::uint64_t callStructure = 0;
    std::vector<SummaryRead> summaries;

    /// It read a record: the stamp holds the operator registry's epoch as well, since a record
    /// completed after the fact was computed may change the answer.
    bool declarations() const { return !records.empty(); }
};

/// The function value a graph belongs to and the environment table binding the names it refers to,
/// as the owner of the store names it. The facts framework never interprets this token: it hands
/// the same token back to the computations registered by that owner. A store made without one
/// leaves `state` null (a draft, a test, an owner with no binding); a computation that needs the
/// binding reports that it cannot answer rather than reading through a null state. `valueTable`
/// is the table the graph's names resolve in, when the owner has one; it is opaque here as well.
struct FunctionBinding {
    const void *state      = nullptr;
    const void *valueTable = nullptr;
};

/// The four terms of design principles 3.4 at one node, and the fifth the value gives it. `all()`
/// is the conjunction -- the answer to "may a pass arrange this node anywhere?". Defined here with
/// the facts-layer data types so a record and an access can carry it (`RecordedGraphFacts`,
/// `GraphAccess::recordedFacts`); the readers and their docs live in `camel/facts/arrangeable.h`.
struct Arrangeable {
    /// The node writes nothing: no variable cell, no object, no resource outside the program.
    bool pure = false;
    /// Nothing outside the program sees it run (design principles 3.3: `external`).
    bool noExternalEffect = false;
    /// Running it cannot raise a fault where the program wrote it (design principles 3.6).
    bool cannotFault = false;
    /// Running it is known to end (design principles 3.4, 4.3).
    bool terminates = false;
    /// Its accesses name no resource that a write in this value reaches.
    bool noAccessToWrittenResource = false;

    /// The conjunction: what every reader of this fact asks.
    bool all() const {
        return pure && noExternalEffect && cannotFault && terminates && noAccessToWrittenResource;
    }
    bool operator==(const Arrangeable &) const = default;
};

/// What a unit's graph record keeps of a graph body's effect summary when the body is not in the
/// store: the four terms of `runtime::EffectSummary` (`camel/runtime/effects.h`), copied here so
/// the facts layer can read a record without reaching the runtime's row. A record answers with the
/// same answer the walk gave when the body was built (a unit's record: the record's effect terms).
struct RecordedEffectTerms {
    bool external        = false;
    bool writesVariables = false;
    bool mayFault        = false;
    bool mayNotTerminate = false;
};

/// The facts a unit's record keeps of a graph whose body is not here (a cache hit's declaration
/// placeholder): the body's effect terms, whether the body is freely arranged (`freelyArranged`),
/// and the body's `core.arrangeable` answer (`calleeArrangeable`). `freelyArranged` is the
/// chain-place answer the builder laid the caller with; `arrangeable` is the array answer the
/// builder computed for the body as a callee, the same function's answer (`calleeTerms`) -- a
/// reader returns it verbatim and adds only the call site's declaration terms and fifth term. A
/// reader with no record falls back to its conservative answer; the record never overrides a body
/// the store holds.
struct RecordedGraphFacts {
    RecordedEffectTerms effects;
    bool freelyArranged = false;
    Arrangeable arrangeable;
};

/// The function value an operator's declared function slot carries: the body it runs, and the
/// clause its function type writes for that slot (`runtime::FunctionValueAt`, the answer
/// `runtime::functionValueAt` gives). The owner reads the slot through its own function-value
/// lookup and answers here. The owners that supply the hook -- the runtime's store (frozen and
/// draft graphs) and the compiler's draft store (Builder::openDraftFacts) -- call that same
/// lookup, so one slot has one answer wherever a fact asks it. `body` is null when the owner
/// resolves no graph behind the value; `clause` is null when the slot's type writes no clause.
/// `std::nullopt` from the hook is "no answer for the slot": it is not evidence of no access,
/// and the fact adds every resource.
struct FunctionSlotClause {
    const graph::Graph *body                          = nullptr;
    const camel::core::sem::ResourceSignature *clause = nullptr;
};

/**
 * How a store reaches a graph it is anchored on: the view to read it through, and the version of
 * its content. The owner of the store gives both when it creates the store -- a program answers
 * from the frozen graphs it holds, an editing session from the draft it is editing -- because it
 * is the one that knows the representations. A fact names the graph; a view is handed to a
 * computation when it runs, and is never what a fact is keyed on.
 */
struct GraphAccess {
    /// The read-only view of `graph`, or null when the graph is not one this store's owner holds.
    std::function<const graph::GraphView *(const graph::Graph &)> view;
    /// The graph's identity on its version line: the same number for every version of one graph,
    /// and a different one for a graph a rewrite created. A fact is keyed on it, not on the graph's
    /// address, because a fact outlives the object it was computed from: committing an edit encodes
    /// a *new* graph of the same identity, and the facts about the version before it are still
    /// about this graph (docs/internals/facts.cn.md 2: a node's number is stable on one
    /// version line). The owner states it (`GCGraph::id`, `GraphDraft::id`, through
    /// `runtime::graphIdentity`); an access that has no owner has no identity either, and a store
    /// cannot invent one -- a pointer or a counter of its own would be an identity that changes
    /// when the graph is re-encoded, which is the defect this hook exists to remove.
    std::function<std::uint64_t(const graph::Graph &)> identity;
    /// The version of the graph's content (`runtime::graphRevision`): a stored fact is stale when
    /// the revision of a graph it read moved. Equal revisions of one identity mean equal content
    /// (`GCGraph::revision`), so this is the number a fact is stamped with and not the graph's
    /// address.
    std::function<std::uint64_t(const graph::Graph &)> version;
    /// The version of node `NodeId`'s own content, as the owner states it: the hash of the node's
    /// record, of the nodes it consumes and of its payload (`GCGraph::nodeContentHash`). It is what
    /// a fact of a kind that reports its reads is checked against: while every node it read is
    /// unchanged the fact holds although the graph's version moved, and a read finds it
    /// `Status::Revalidated` instead of dropping it (Dependence::Reported).
    ///
    /// No owner supplies it today. A frozen graph's content cannot move, and a draft has no node
    /// version of its own (its revision is the draft's, and every edit moves it), so no fact is
    /// revalidated yet. The hook is the owner's answer and not the view's, like `callee` below,
    /// and stays declared for the owner that versions nodes -- a session that versions what its
    /// edits touch is the first caller it is written for.
    std::function<std::uint64_t(const graph::Graph &, NodeId)> nodeVersion;
    /// The same for a region's membership: its id and the nodes it holds. No owner supplies it
    /// today either, so a fact that reported reading a region stays on the conservative rule and
    /// goes stale with its graph.
    std::function<std::uint64_t(const graph::Graph &, RegionId)> regionVersion;
    /// The graph FUNC node `NodeId` of `graph` calls, as the graph's identity, or null when the
    /// call names none this owner holds.
    ///
    /// This is the owner's answer and not the view's, because a graph does not know the program
    /// that holds it: `GraphView::calleeOf` can only tell which id a call names, and an adapter
    /// without the owner's resolver refuses rather than answer "no callee"
    /// (graph/callee_graph_of.h). Asking the owner by identity is what lets a fact walk from a
    /// graph to its callee at all.
    ///
    /// The effect and resource computations read it at a call, and the closure walk uses it to
    /// follow a caller's reach; `core.arrangeable` reads it the same way, answering a call from the
    /// callee's own facts. The hook is the owner's answer and not the view's, because only the
    /// owner can resolve a callee id to the graph it holds.
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> callee;
    /// The record a unit's cache kept for `graph`'s body when the body is not in this store: the
    /// effect terms, the freely-arranged answer and the callee terms the builder computed when it
    /// built the body (a unit's record: the unit cache's graph record). Empty when no record is at
    /// hand (a caller without one, a graph the record does not name); a reader that asks must fall
    /// back to its conservative answer, never to a default record. The hook is the owner's answer,
    /// like `callee`, and stays declared for the builder and the unit cache that supply it.
    std::function<std::optional<RecordedGraphFacts>(const graph::Graph &)> recordedFacts;

    /// Whether the owner holds no body for `graph` and no facts of it: a cache hit left the
    /// declaration graph a placeholder whose body is loaded into the program only after it is
    /// encoded, and the record its hit kept does not name the body's facts. A computation that
    /// walks the placeholder answers conservatively -- the effect walk gives a summary that touches
    /// everything, `core.arrangeable` declines -- because the empty declaration is not a pure body
    /// and no answer is not evidence of no effect. Empty (or false) for a graph whose body the
    /// owner holds; a body-less native declaration is not a placeholder and answers from its
    /// declaration as it always has.
    std::function<bool(const graph::Graph &)> bodyAbsent;

    /// The graph the function value at `NodeId` of `graph` denotes, when the program names it
    /// statically: a function constant's graph, or the body a closure runs, or the value a gate
    /// forwards there. Null when the value names no graph this owner holds -- a parameter, a
    /// call's result, a value a back end made at run time: the fact that names targets reports the
    /// value as unknown rather than guessing. The owner answers, because a graph does not know
    /// its program (see `callee`); a store made without it treats every function constant as
    /// unknown.
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> functionTarget;

    /// The function value at an operator node's declared function slot: its body and the clause
    /// its function type writes (`FunctionSlotClause`). A higher-order operator's accesses are the
    /// callback's own clause (design principles 3.3), and the operator's record names only the
    /// slot; this is where the fact reads the slot's function value. The runtime's store and the
    /// compiler's draft store (`Builder::openDraftFacts`) both install
    /// `runtime::functionSlotClauseForFact`, which calls `runtime::functionValueAt` over the access
    /// this hook is part of: the body and the clause of one slot are one answer, from the frozen
    /// graph, a runtime draft or a compiler draft. Empty -- no owner supplied it -- answers "no
    /// answer for the slot", which adds every resource.
    std::function<std::optional<FunctionSlotClause>(
        const graph::Graph &, NodeId, const camel::core::sem::ResourceBinding &)>
        functionSlotClause;

    /// The owner's function value/environment table binding for `graph`, as an opaque token
    /// (`FunctionBinding`). The owner's computations know what `state` names; the facts layer only
    /// forwards it, so the interface does not name the runtime object that implements the binding
    /// today. Empty when the owner has no binding (a draft, a test): a computation that needs one
    /// reports that it cannot answer and never dereferences a null state.
    std::function<FunctionBinding(const graph::Graph &)> functionBinding;

    /// The graphs `graph` directly references outside its calls -- a function value's graph, a
    /// nested body's entry, a declaration tag's rule -- as the owner resolves them. The owner of
    /// the graphs answers from the graph's reference table; a store made without this hook walks
    /// only the calls (`callee`) and graph values it can see, which is narrower. A closure fact
    /// (`Dependence::Anchors`) walks these edges transitively too, so a change in a graph the
    /// anchored graph refers to invalidates the fact.
    std::function<std::vector<const graph::Graph *>(const graph::Graph &)> references;

    /// Where the graph keeps a fact of `kind`, so that a reader that has the graph reaches it with
    /// one indexed load (`camel/runtime/fact_slots.h`, `GCGraph::factSlot`). The store writes the
    /// slot when it stores the fact and clears it before it releases the value; a graph that keeps
    /// no slots -- a draft, an editing session -- takes the write and holds nothing.
    std::function<void(const graph::Graph &, KindId, const void *)> setSlot;
    /// The same for a Node fact: the slot of its kind holds a dense array indexed by node id.
    std::function<void(const graph::Graph &, KindId, NodeId, const void *)> setNodeSlot;
    /// The graph the environment name `name` of `graph`'s module resolves to now, or null when it
    /// resolves to nothing. This is the owner's answer and not the view's for the same reason as
    /// `callee`; a computation that resolved a name records it through `ReadLog::name`, and the
    /// store asks this hook again to see whether the binding still names the same graph version.
    std::function<const graph::Graph *(const graph::Graph &, std::string_view)> name;

    /// The owner's generation of the name bindings: it moves whenever the graph a name resolves
    /// to can have changed without the calling graph moving (a committed program version binds a
    /// name an older version's graph calls differently). The store keeps the reachable closure it
    /// walked for a graph only while the generation it walked under still holds, because that
    /// closure follows the calls the bindings answer. Empty when the owner rebinds nothing (a
    /// draft, a test): a closure then changes only when a graph it names ends or moves.
    std::function<std::uint64_t()> bindingsEpoch;

    /// The `core.sequenceUse` of `function`: the question its result asks of its first
    /// sequence parameter, built from its own graph (`camel/core/sequence_use.h`). A computation
    /// handed only this access asks that fact here instead of reading the callee's graph as a
    /// second sequence-use analysis; the store fills it in when it creates the access. Empty
    /// when the owner has no fact store.
    std::function<camel::core::SequenceUse(const graph::Graph &)> sequenceUse;
};

/**
 * `graph` and every graph it reaches through references and calls, at any depth, each once. The
 * store uses it for the closure a `Dependence::Anchors` fact is stamped with and for the closure
 * a graph read reported through `ReadLog::graph` depends on.
 */
std::vector<const graph::Graph *>
graphsReachedFrom(const graph::Graph &graph, const GraphAccess &graphs);

/**
 * What a computation writes its Reads into while it runs. A computation that reports nothing has
 * read nothing, and a fact computed from it is stale as soon as anything it is anchored on
 * changes; that is why a kind states its dependence as well as reporting.
 */
class ReadLog {
  public:
    ReadLog() = default;
    /// The store makes the log with its access, so a read of a graph beyond the anchors can be
    /// stamped by that graph's identity and revision. A log made without an access cannot stamp
    /// such a read and marks the fact uncovered.
    explicit ReadLog(const GraphAccess *graphs) : graphs_(graphs) {}
    void node(NodeId id) { reads_.nodes.push_back(id); }
    void region(RegionId id) { reads_.regions.push_back(id); }
    /// The computation read `graph` beyond the graphs its anchors name (a callee, a function
    /// value's target). The stamp holds its identity and revision; a change in it, or in a graph
    /// it reaches, makes the fact stale. Without an access that states identity and version the
    /// read keeps the conservative rule.
    void graph(const graph::Graph &graph) {
        if (graphs_ == nullptr || !graphs_->identity || !graphs_->version) {
            // Without an owner that stamps graphs, a graph read cannot be validated beyond the
            // anchors; the sentinel keeps a stored answer from ever passing as current.
            reads_.graphs.push_back(VersionMark{0, 0});
            reads_.uncovered = true;
            return;
        }
        for (const graph::Graph *reached : graphsReachedFrom(graph, *graphs_)) {
            const std::uint64_t identity = graphs_->identity(*reached);
            if (identity == 0) {
                reads_.graphs.push_back(VersionMark{0, 0});
                reads_.uncovered = true;
                continue;
            }
            reads_.graphs.push_back(VersionMark{identity, graphs_->version(*reached)});
        }
    }
    void name(const graph::Graph &in, std::string_view name, const graph::Graph *holds) {
        NameRead read{.in = &in, .name = std::string(name), .holds = holds};
        if (graphs_ != nullptr && graphs_->identity && graphs_->version) {
            read.inIdentity = graphs_->identity(in);
            if (holds != nullptr) {
                read.holdsIdentity = graphs_->identity(*holds);
                read.holdsRevision = graphs_->version(*holds);
            } else {
                // A name bound to nothing is still a read: the stamp of the absence is 0/0, and
                // the store re-resolves to see whether the name is bound now.
                read.holdsIdentity = 0;
                read.holdsRevision = 0;
            }
        }
        reads_.names.push_back(std::move(read));
    }
    void record(ops::OperId id) { reads_.records.push_back(id); }
    /// A read the owner versions no node for (see `Reads::uncovered`).
    void uncovered() { reads_.uncovered = true; }
    /// The call structure the fact was derived from (see `Reads::callStructure`).
    void callStructure(std::uint64_t hash) {
        reads_.callDependent = true;
        reads_.callStructure = hash;
    }
    /// One function summary the fact read, and the summary's version then. A summary read is a
    /// call-dependent read even when the computation names no call structure of its own: the
    /// stamp has to remember the summary it was derived from.
    void summary(std::uint64_t graph, std::uint64_t version) {
        reads_.callDependent = true;
        reads_.summaries.push_back(SummaryRead{graph, version});
    }

    /// Records that the computation is waiting for a value of the solve it runs in, rather than
    /// knowing the value is top. A value that is still waiting is not a value of the kind and not
    /// its top either; the caller asks again once the value it waits for has been reached.
    void defer() { deferred_ = true; }
    bool deferred() const { return deferred_; }

    /// The record so far, sorted and de-duplicated: two computations that read the same things
    /// produce the same stamp whatever order they read them in.
    Reads take();
    const Reads &peek() const { return reads_; }

  private:
    Reads reads_;
    const GraphAccess *graphs_ = nullptr;
    bool deferred_ = false;
};

/// The class of a kind of fact (docs/internals/facts.cn.md 4).
enum class Class : std::uint8_t {
    /// What cannot be recovered from the graph -- the numeric permissions a program granted: the
    /// graph's content. A kind of this class reads it from the view each time; it is never
    /// stored, so it is never stale.
    Content,
    /// What can be derived from the graph, and is stored with a stamp until the stamp no longer
    /// matches.
    Derived,
    /// What depends on the target as well (a layout, a schedule): stored for the process with the
    /// hash of the target configuration in its stamp. Never persisted by the core; a back end
    /// keeps its own compile cache for what outlives the process.
    Target,
};

/// What a fact is about.
enum class Scope : std::uint8_t {
    Node,       // one node
    Graph,      // a graph as a whole
    CrossNode,  // several nodes of one graph
    CrossGraph, // nodes or graphs of several graphs
};

/// How a stored fact is found stale.
enum class Dependence : std::uint8_t {
    /// The computation reports what it read (ReadLog): the fact is stale when a node, region,
    /// name binding or operator record it reported changed.
    Reported,
    /// The conservative rule: any change in the anchored graph, or in a graph it reaches (a
    /// callee, a nested graph, a function constant's graph, at any depth), makes it stale. What
    /// a fact computed by code written before this framework declares.
    Anchors,
    /// The reported rule plus the call structure and the summaries of the functions the fact
    /// read: the fact is stale when the calls the program makes or the function values they run
    /// changed, or when one of those functions' summaries changed, although the anchored graph
    /// stands still. The stamp holds the call structure's hash and the per-function summary
    /// versions (`Reads::callStructure`, `Reads::summaries`). A value that also reports its
    /// reads keeps the reported rule for them; what a fact that reads no call reports keeps the
    /// ordinary rule.
    CallStructure,
};

/// The type-erased registration of a kind, as the registry keeps it.
struct KindInfo {
    /// `owner.name`: `core.effects`, `tiles.layout`. The prefix before the first dot is reserved
    /// to that owner; the core's is `core`.
    std::string key;
    std::string owner;
    std::uint16_t version   = 1;
    std::type_index payload = typeid(void);
    Class cls               = Class::Derived;
    Scope scope             = Scope::Node;
    Dependence dependence   = Dependence::Reported;
    /// Whether the values of this kind merge at all (see Kind::merge).
    bool merges = false;
    /// Whether adding nodes or edges to a graph can make a stored value false.
    bool monotone = false;
    /// Whether the value is a fact of the graph **object** and not of its content: it holds a
    /// pointer into the object (the graph it was built from, memory the graph owns). Such a value
    /// is right for as long as that object stands. When the object ends, a fact of the graph's
    /// content moves to the version that is still there (`Store::graphGone`); one of these goes
    /// with the object instead, because the version it would move to is another object and the
    /// pointer would name memory that is freed. The execution plan is one.
    bool perObject = false;
    /// Whether the value is stale when the declaration epoch moved even though the computation
    /// reported no operator record. A target fact written with `put`, or a computation that used
    /// declarations without logging the records, has no record to carry the epoch; a kind that
    /// reads declarations states this so its stamp holds the epoch unconditionally. A kind that
    /// reports records is already covered (`Reads::declarations`).
    bool readsDeclarations = false;
    /// Whether the value is a program-level answer: one that needs the call structure and the
    /// functions a scope reaches, not the anchored graph alone. A read outside a scope computes it
    /// in the default scope rooted at the anchored graph (`Store::beginProgramScope`).
    bool program = false;

    /// How to compute it, which is also the validator: a verify recomputes and compares. Null only
    /// for a kind computed by its owner alone (a module's fact) or for a Content kind (whose
    /// value is read from the view).
    std::function<std::shared_ptr<const void>(
        std::span<const Anchor>, const GraphAccess &, ReadLog &)>
        compute;
    /// The law that makes two values one value (see Kind::merge). Null when the kind has none.
    std::function<std::shared_ptr<const void>(const void *left, const void *right)> merge;
    /// The value laws of a kind that propagates across calls, kept apart from `merge`: `join` is
    /// the value of a choice among alternatives (the union of what the alternatives may be), `meet`
    /// the value two equivalent writings agree on (the intersection of what must hold), and `top`
    /// the value of an unknown -- what a parameter with no known caller and a call with no known
    /// callee are worth. A kind states all three or none, and a kind that states them states no
    /// `merge`: what a union of parts is and what two writings of one value must agree on are
    /// different laws. `top` returns null only for a kind with no unknown value.
    std::function<std::shared_ptr<const void>(const void *left, const void *right)> join;
    std::function<std::shared_ptr<const void>(const void *left, const void *right)> meet;
    /// The widening counterpart of `join`, for a value that keeps moving around a cycle: the shared
    /// solver applies it once the same key has already changed several times, so a lattice of
    /// unbounded height still reaches a fixed point. It receives the previous value and the joined
    /// candidate, and null is the top. Null for a kind that needs no widening.
    std::function<std::shared_ptr<const void>(const void *previous, const void *candidate)> widen;
    /// The descending counterpart of `widen`: after the ascending rounds reach a fixed point, the
    /// solver calls it with the previous value and the value the node gives at that fixed point to
    /// tighten a widened value. A null `previous` is the solver's top; a null `candidate` is a top
    /// the node currently gives. Null for a kind that does not narrow.
    std::function<std::shared_ptr<const void>(const void *previous, const void *candidate)> narrow;
    std::function<std::shared_ptr<const void>()> top;
    std::function<bool(const void *, const void *)> equal;
    std::function<std::string(const void *)> print;

    /// A portable text form of the value, and the value that text reads back to. A back end that
    /// keeps answers across processes (a compile cache) uses these; the core stores nothing
    /// outside the process. Only a Content or Derived kind may give them: what a kind says it is
    /// is the same in every process, while where a Target kind's answer applies is the back end's.
    /// A kind that gives one gives both, and a text the decode does not accept reads back null.
    std::function<std::optional<std::string>(const void *)> encode;
    std::function<std::shared_ptr<const void>(std::string_view)> decode;

    /// The anchors in `graph` at which the kind has a fact to compute, for `computeAll`: by
    /// default every node (Node scope) or the graph (Graph scope); a CrossNode or CrossGraph kind
    /// that wants to be computed in bulk says where. The owner's access is handed over too.
    std::function<std::vector<std::vector<Anchor>>(const graph::Graph &, const GraphAccess &)>
        anchorsIn;
};

/**
 * The declaration of a kind whose values are `T`. Hooks, all but `print` optional:
 *
 *   compute   the value at the anchors, or nullopt when there is none (an operator that declares
 *             no index semantics has no instance), reading the graphs through `graphs` and
 *             reporting what it read into `log`.
 *   merge     the law that makes two values one: with `left` the value of one part and `right`
 *             the value of another, the value of the union. Stating it is what makes the kind an
 *             analysis rather than a cache (design principles red line 4); a kind with no merge
 *             must state why in its own file.
 *   join, meet, top   the value laws of a kind that propagates across calls (`KindInfo`): the
 *             value of alternatives, the value equivalent writings agree on, and the value of an
 *             unknown. Stated together or not at all, and instead of `merge`.
 *   widen/narrow  the widening law and its descending counterpart (`KindInfo`).
 *   program   the value is a program-level answer, computed in a scope; see `KindInfo::program`.
 *   print     one line of text, which is what `camel inspect --facts` shows. Required.
 *   encode / decode   a portable text form of the value and the value it reads back to (a back
 *             end's cross-process cache). Content and Derived kinds only, and both or neither.
 * Values are compared with `==` (verify, and the round trip of a module's encoding).
 */
template <typename T> struct Kind {
    std::string key;
    std::string owner;
    std::uint16_t version = 1;
    Class cls             = Class::Derived;
    Scope scope           = Scope::Node;
    Dependence dependence = Dependence::Reported;
    bool monotone         = false;
    bool perObject         = false;
    bool readsDeclarations = false;
    bool program          = false;
    std::function<std::optional<T>(std::span<const Anchor>, const GraphAccess &, ReadLog &)>
        compute;
    std::function<std::optional<T>(const T &left, const T &right)> merge;
    std::function<std::optional<T>(const T &left, const T &right)> join;
    std::function<std::optional<T>(const T &left, const T &right)> meet;
    std::function<std::optional<T>(const T &previous, const T &candidate)> widen;
    std::function<std::optional<T>(const T &previous, const T &candidate)> narrow;
    std::function<std::optional<T>()> top;
    std::function<std::string(const T &)> print;
    /// Where the kind has facts in `graph`: by default every node (Node) or the graph (Graph).
    /// The owner's access is passed too, so a custom anchor can read what the computation needs
    /// (a callee for the resource filter, or the binding a computation walks). The facts layer
    /// itself interprets neither the graph's representation nor the binding.
    std::function<std::vector<std::vector<Anchor>>(const graph::Graph &, const GraphAccess &)>
        anchorsIn;
    std::function<std::optional<std::string>(const T &)> encode;
    std::function<std::optional<T>(std::string_view)> decode;
};

/// Registers a kind (the type-erased form; `registerKind<T>` below builds it). Throws
/// std::invalid_argument naming the key and the broken rule: the key is `owner.name` with the
/// owner before the first dot; the same key registered again must be the same kind (version,
/// payload type, class and scope), in which case the existing id comes back (a module loaded
/// twice); `print` is given; a Content kind has no merge and no compute that stores anything.
KindId registerKind(KindInfo info);

template <typename T> KindId registerKind(Kind<T> kind) {
    KindInfo info{
        .key               = std::move(kind.key),
        .owner             = std::move(kind.owner),
        .version           = kind.version,
        .payload           = typeid(T),
        .cls               = kind.cls,
        .scope             = kind.scope,
        .dependence        = kind.dependence,
        .merges            = bool(kind.merge),
        .monotone          = kind.monotone,
        .perObject         = kind.perObject,
        .readsDeclarations = kind.readsDeclarations,
        .program           = kind.program,
        .anchorsIn         = std::move(kind.anchorsIn),
    };
    if (kind.compute) {
        info.compute = [compute = std::move(kind.compute)](
                           std::span<const Anchor>
                               anchors,
                           const GraphAccess &graphs,
                           ReadLog &log) {
            std::optional<T> value = compute(anchors, graphs, log);
            return value ? std::make_shared<const T>(std::move(*value))
                         : std::shared_ptr<const void>{};
        };
        info.equal = [](const void *left, const void *right) {
            return *static_cast<const T *>(left) == *static_cast<const T *>(right);
        };
    }
    if (kind.merge) {
        info.merge = [merge = std::move(kind.merge)](const void *left, const void *right) {
            std::optional<T> value =
                merge(*static_cast<const T *>(left), *static_cast<const T *>(right));
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.join) {
        info.join = [join = std::move(kind.join)](const void *left, const void *right) {
            std::optional<T> value =
                join(*static_cast<const T *>(left), *static_cast<const T *>(right));
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.meet) {
        info.meet = [meet = std::move(kind.meet)](const void *left, const void *right) {
            std::optional<T> value =
                meet(*static_cast<const T *>(left), *static_cast<const T *>(right));
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.widen) {
        info.widen = [widen = std::move(kind.widen)](const void *previous, const void *candidate) {
            std::optional<T> value =
                widen(*static_cast<const T *>(previous), *static_cast<const T *>(candidate));
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.narrow) {
        info.narrow = [narrow = std::move(kind.narrow)](
                          const void *previous,
                          const void *candidate) -> std::shared_ptr<const void> {
            if (previous == nullptr || candidate == nullptr) {
                return {};
            }
            std::optional<T> value =
                narrow(*static_cast<const T *>(previous), *static_cast<const T *>(candidate));
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.top) {
        info.top = [top = std::move(kind.top)]() -> std::shared_ptr<const void> {
            std::optional<T> value = top();
            return value ? std::make_shared<const T>(std::move(*value)) : nullptr;
        };
    }
    if (kind.print) {
        info.print = [print = std::move(kind.print)](const void *value) {
            return print(*static_cast<const T *>(value));
        };
    }
    // Each is forwarded on its own: the pairing is a rule of the registry (registerKind), which can
    // say which of the two a kind is missing, and reporting it there is better than dropping it
    // here.
    if (kind.encode) {
        info.encode = [encode = std::move(kind.encode)](const void *value) {
            return encode(*static_cast<const T *>(value));
        };
    }
    if (kind.decode) {
        info.decode = [decode = std::move(kind.decode)](std::string_view text) {
            std::optional<T> value = decode(text);
            return value ? std::make_shared<const T>(std::move(*value))
                         : std::shared_ptr<const void>{};
        };
    }
    return registerKind(std::move(info));
}

/// The id of the kind `key` in either fact store, kNoKind when neither registered it.
KindId findKind(std::string_view key);
/// This store's registration of `kind` (valid until the process exits); an id of the other fact
/// store has no record of this type and throws std::out_of_range.
const KindInfo &kindInfo(KindId kind);
/// Every kind of this store, in registration order.
std::vector<KindId> registeredKinds();

/// What a read found.
enum class Status : std::uint8_t {
    Absent,      // nothing stored
    Valid,       // stored, and the stamp matches
    Revalidated, // stored, a revision changed, what the computation reported did not: still valid
    Stale,       // stored, but the stamp no longer matches: dropped
};

std::string_view statusName(Status status);

/// Counts since the store was created (or since resetCounts).
struct Counts {
    size_t puts = 0, hits = 0, misses = 0, stale = 0, revalidated = 0, computed = 0;
};

/// One stored fact, as forEach shows it.
struct StoredFact {
    KindId kind = kNoKind;
    /// The anchors the fact is about.
    std::vector<Anchor> anchors;
    std::shared_ptr<const void> value;
    /// The identity and revision of each graph the fact read, and what the computation reported.
    std::vector<VersionMark> versions;
    Reads reads;
    std::uint64_t epoch  = 0;
    std::uint64_t target = 0;
};

/// The functions a value may be: the graph identities of the functions a function value denotes.
/// `unknown` when the analysis cannot name them -- the value is a parameter with no known caller,
/// a call with no known callee, or a value a back end made. An unknown stands for "any function",
/// so it is the top of the law; an empty known set means the value denotes no function of the
/// scope.
struct Targets {
    std::vector<std::uint64_t> functions;
    bool unknown = false;

    bool operator==(const Targets &) const = default;
};

/// What is known about the calls one function receives: how many call sites name it (`sites`),
/// whether every caller is among those sites (`exact`), and whether it can reach itself
/// (`recursive`). A function with no visible caller has no known sites; a fact that needs a known
/// caller for every call reads `exact` as false.
struct Calls {
    std::uint64_t sites = 0;
    bool exact          = false;
    bool recursive      = false;

    bool operator==(const Calls &) const = default;
};

/// One call site of the call structure: `node` in `caller` calls the functions in `callees`. A
/// call whose callee set is unknown is one site with `unknown` set and no callees.
struct ProgramCallSite {
    std::uint64_t caller = 0;
    NodeId node          = kWholeGraph;
    std::vector<std::uint64_t> callees;
    bool unknown = false;
};

/// Where a node of a graph stands in the value solve this thread is running: no solve is running,
/// the kind is not one of the solve's value kinds, the node has no value yet, its value is top, or
/// it has a value. A computation of a value kind reads another node's answer through this instead
/// of starting a second solve of its own.
enum class ProgramValueState : std::uint8_t {
    NotSolving,
    NotInSolve,
    Unknown,
    Top,
    Value,
};

/// The value the running value solve has for `node` of `graph` under `kind`, or why it has none.
/// `value` is set only for `Value`; a top is the null value of the kind.
ProgramValueState programValueOf(
    KindId kind, const graph::Graph &graph, NodeId node, std::shared_ptr<const void> &value);

/// Whether this thread is inside a value solve (a kind's local computation may then ask
/// `programValueOf`).
bool programValueSolving();

/// The fixed point of the program facts, and the pin that makes its answers the ones a read
/// inside it gets.
///
/// A scope is rooted at one function and reaches the functions its calls and function values
/// reach. Its solve is one fixed point: function values are targets, the call structure and the
/// summaries are its results, and the value facts of every function in it are the answers the
/// scope holds. A read while the scope is live answers from the snapshot it took when it began:
/// the values the scope computed and the nodes it found, so a value the computation itself asks
/// for is the one the scope solved, even if the graph moved after it began (`beginProgramScope`).
/// A node created after the scope began has no snapshot value and is computed by the kind's local
/// computation; outside a scope the store answers program facts from the default scope rooted at
/// the anchor's graph.
class ProgramScope {
  public:
    ProgramScope() = default;
    ProgramScope(ProgramScope &&other) noexcept;
    ProgramScope &operator=(ProgramScope &&other) noexcept;
    ProgramScope(const ProgramScope &)            = delete;
    ProgramScope &operator=(const ProgramScope &) = delete;
    ~ProgramScope();

    explicit operator bool() const { return state_ != nullptr; }

    /// Whether this scope solved `function` (its graph identity is one of the scope's).
    bool covers(const graph::Graph &function) const;
    /// The calls `function` receives in this scope's call structure, when the scope contains it.
    std::optional<Calls> callsOf(const graph::Graph &function) const;
    /// What `function`'s answer asks of its first ordinary sequence parameter in this scope, when
    /// the scope contains it and its graph derives one (`core.sequenceUse`).
    std::optional<camel::core::SequenceUse> sequenceUseOf(const graph::Graph &function) const;
    /// The call sites that may call `function`, including the sites whose callee set is unknown
    /// (those are not in this scope's `callsOf` count and make `exact` false).
    std::vector<ProgramCallSite> callSitesOf(const graph::Graph &function) const;
    /// The targets fact of `node` in `function`, when the scope solved it.
    std::optional<Targets> targetsOf(const graph::Graph &function, NodeId node) const;
    /// Whether unknown code may call `function` (it is an entry of the scope, or a function value
    /// of it escaped to code the call structure cannot see).
    bool unknownCallers(const graph::Graph &function) const;

  private:
    friend class Store;
    ProgramScope(
        std::shared_ptr<ProgramState> state, Store *store,
        std::function<std::uint64_t(const graph::Graph &)> identity);
    std::shared_ptr<ProgramState> state_;
    Store *store_ = nullptr;
    std::function<std::uint64_t(const graph::Graph &)> identity_;
};

/**
 * The facts of the frozen graphs of one context, by kind and anchor.
 *
 * The context makes one store and holds it for its life: a fact about a frozen graph is answered
 * for as long as the context exists, and a graph that dies drops its own entries (see
 * `forgetGraph`). A session's store is the other lifetime the framework is written for, and it is
 * dropped with the session, because the graph it was computed from does not outlive it. Nobody
 * else keeps a cache of a fact; a reader that finds its own cache beside this store has it there
 * for a reason that should be a kind of fact instead.
 *
 * The owner holds the store by a shared pointer and the registries that reach it from another
 * thread hold weak ones: a graph's end pins the store before it tells it, so the store cannot be
 * destroyed underneath the announcer. A store may outlive its owner by the short time a concurrent
 * graph end holds it; the teardown paths (`~Store`, `graphGone`) use only the owner-free slot
 * writes, never the owner's graph access.
 */
class Store : public std::enable_shared_from_this<Store> {
  public:
    /// The one way to make a store. It is shared because a graph's end can reach the stores that
    /// were told about it from another thread: the registry keeps a weak reference to every live
    /// store, and a thread that ends a graph pins the stores it will tell before it lets them go.
    /// `graphs` is how this store reads and versions the graphs its anchors name, which only the
    /// owner can say. `persistent` when the graphs it will be asked about outlive every change of
    /// them (a program's frozen graphs) and the answers are worth keeping; false for a session,
    /// whose answers are dropped with it in any case.
    static std::shared_ptr<Store> create(GraphAccess graphs, bool persistent = true);
    ~Store();
    Store(const Store &)            = delete;
    Store &operator=(const Store &) = delete;

    /// The access this store was made with. A bulk computation (`computeAll`) passes it to a
    /// kind's `anchorsIn`, which may need the owner's binding or callee answer to find its anchors.
    const GraphAccess &access() const { return graphs_; }

    /// Gets the value at `anchors`, computing and storing it when there is none: the question
    /// every reader asks. Null when the kind's computation has no value there.
    std::shared_ptr<const void>
    obtainValue(KindId kind, std::span<const Anchor> anchors, std::uint64_t target = 0);
    /// Gets a stored value whose stamp matches, without computing anything.
    std::shared_ptr<const void>
    getValue(KindId kind, std::span<const Anchor> anchors, std::uint64_t target = 0);
    /// Stores `value` at `anchors`, replacing what was there. Throws std::invalid_argument for a
    /// Content kind (its value is the graph's content and is never stored), a Target kind without
    /// a target hash, a value of another type, or anchors that do not fit the kind's scope.
    void putValue(
        KindId kind, std::span<const Anchor> anchors, std::shared_ptr<const void> value,
        std::uint64_t target = 0);
    /// What a read at `anchors` finds, discarding a stale entry as `getValue` would, and saying
    /// which of the four answers it was.
    Status probe(KindId kind, std::span<const Anchor> anchors, std::uint64_t target = 0);

    /// Solves the program facts of `root`'s scope once and pins them for this thread until the
    /// returned scope ends. `externalEntries` are the functions whose callers are not in the
    /// program (exported functions, a called-from-nowhere entry): they are roots of the scope too,
    /// and their parameters and calls are unknown. The `root` itself is always such an entry.
    /// Reads inside the scope answer from the snapshot the solve took; the values are also stored
    /// under `Dependence::CallStructure` so a read outside the scope can use the same facts. A
    /// scope of a graph the store's owner does not hold is empty (`operator bool` false).
    ProgramScope beginProgramScope(
        const graph::Graph &root, std::span<const graph::Graph *> externalEntries = {});

    /// Recomputes a Derived fact and compares it with what is stored: nullopt when nothing valid
    /// is stored, the kind has no compute, or the kind is not Derived; otherwise whether the two
    /// are equal. This is the validator of a kind, and what a test asks rather than trusting it.
    std::optional<bool> verify(KindId kind, std::span<const Anchor> anchors);

    /// Drops the fact at `anchors`, every fact of `graph`'s identity, or everything.
    void invalidate(KindId kind, std::span<const Anchor> anchors);
    void invalidateGraph(const graph::Graph *graph);
    void clear();

    /// Tells the store that `graph` is a live version of the graph it names: the facts of that
    /// identity may be anchored on it, and it is one more version of the line that has to end
    /// before the line's facts are void (`graphGone`). Every graph a store can be asked about
    /// arrives this way (`holdGraph`, or `storeHolding` for a draft).
    /// `identity` is the number the owner gives the graph (`GraphAccess::identity`), passed rather
    /// than read: a graph is announced while it is still being made, and asking a graph that is
    /// not finished what it is would be asking a half-built object. The store keeps the pointer
    /// only to know when it ends -- it never dereferences it.
    void noteGraph(const graph::Graph &graph, std::uint64_t identity);
    /// Tells the store that the version `graph` ended. A fact of that identity is re-anchored on
    /// another version of the same line that is still alive -- the fact is about the graph, not
    /// about the object that held it -- and it is cleared only when no version of the line can be
    /// reached any more. Each cleared slot is cleared while the value is still the store's and
    /// through a version that is still there, so nothing is dereferenced after its end.
    void graphGone(const graph::Graph *graph, std::uint64_t identity);
    /// Whether a live entry of this store names `graph` in an anchor. A graph's end reaches only
    /// the stores that named it: the sweep in `graphGone` visits every entry, and a store with no
    /// anchor on the graph has nothing to drop, so asking costs one lookup instead of a sweep.
    bool names(const graph::Graph *graph) const;

    /// Calls `visitor` for every stored fact, without checking a stamp: what is stored.
    void forEach(const std::function<void(const StoredFact &)> &visitor) const;
    size_t size() const;

    Counts counts() const;
    void resetCounts();

    // ---- Typed access ------------------------------------------------------------------------

    template <typename T>
    void put(KindId kind, std::span<const Anchor> anchors, T value, std::uint64_t target = 0) {
        checkType(kind, typeid(T));
        putValue(kind, anchors, std::make_shared<const T>(std::move(value)), target);
    }
    template <typename T>
    std::shared_ptr<const T>
    get(KindId kind, std::span<const Anchor> anchors, std::uint64_t target = 0) {
        checkType(kind, typeid(T));
        return std::static_pointer_cast<const T>(getValue(kind, anchors, target));
    }
    template <typename T>
    std::shared_ptr<const T>
    obtain(KindId kind, std::span<const Anchor> anchors, std::uint64_t target = 0) {
        checkType(kind, typeid(T));
        return std::static_pointer_cast<const T>(obtainValue(kind, anchors, target));
    }

    // One anchor (a Node- or Graph-scoped fact).
    template <typename T>
    void put(KindId kind, const Anchor &anchor, T value, std::uint64_t target = 0) {
        put<T>(kind, std::span<const Anchor>(&anchor, 1), std::move(value), target);
    }
    template <typename T>
    std::shared_ptr<const T> get(KindId kind, const Anchor &anchor, std::uint64_t target = 0) {
        return get<T>(kind, std::span<const Anchor>(&anchor, 1), target);
    }
    template <typename T>
    std::shared_ptr<const T> obtain(KindId kind, const Anchor &anchor, std::uint64_t target = 0) {
        return obtain<T>(kind, std::span<const Anchor>(&anchor, 1), target);
    }
    // The same for the read that keeps nothing: "what would a read find here?" (`probe`).
    Status probe(KindId kind, const Anchor &anchor, std::uint64_t target = 0) {
        return probe(kind, std::span<const Anchor>(&anchor, 1), target);
    }

  private:
    friend class ProgramScope;
    explicit Store(GraphAccess graphs, bool persistent);
    /// One stored fact: what it is about, the value, and what makes it stale.
    struct Entry {
        std::vector<Anchor> anchors;
        std::shared_ptr<const void> value;
        std::vector<VersionMark> versions;
        Reads reads;
        std::uint64_t epoch  = 0;
        std::uint64_t target = 0;
        /// The scope root a program fact was solved under (its graph identity), 0 for a fact the
        /// store computed or was given outside a scope. A program fact depends on the scope it was
        /// solved in: outside a pin it is only answerable for a scope rooted at its anchor's graph,
        /// which is the default scope (`Store::beginProgramScope`).
        std::uint64_t programRoot = 0;
        /// The versions of the nodes and of the regions the computation reported reading, when
        /// the owner states them (`GraphAccess::nodeVersion`, `regionVersion`): what `find`
        /// compares to tell a stale fact from a revalidated one. A mark is about the graph the
        /// fact is anchored on, which is the one the computation read through.
        std::vector<std::pair<NodeId, std::uint64_t>> nodeMarks;
        std::vector<std::pair<RegionId, std::uint64_t>> regionMarks;
        /// Whether those marks cover every read the computation reported. A stamp that left one
        /// read out would call a fact valid on evidence that is not the whole of what it read.
        bool readsCovered = false;
    };
    /// The reachable closure of one graph as a stamp: the graphs it reaches and the versions they
    /// were read at. The same answer `reachableGraphs` walks for a conservative stamp, kept only
    /// while every graph in it is still alive at the version it was stamped with.
    struct ClosureMemo {
        std::vector<const graph::Graph *> graphs;
        std::vector<VersionMark> versions;
        /// The owner's name-binding generation the walk was taken under; the memo is not used
        /// under another one, because a name a reached graph calls can bind elsewhere.
        std::uint64_t bindings = 0;
    };
    /// A fact is keyed on the graph's *identity*, not on the graph object: committing an edit ends
    /// the object and encodes another version of the same graph, and the facts about the version
    /// before the commit are still about this graph (docs/internals/facts.cn.md 2). The
    /// identity comes from the owner (`GraphAccess::identity`); a store that has none cannot key a
    /// fact and says so rather than inventing one.
    struct Key {
        KindId kind;
        std::uint64_t graph;
        NodeId node;

        bool operator==(const Key &) const = default;
    };
    struct KeyHash {
        size_t operator()(const Key &key) const;
    };

    static void checkType(KindId kind, const std::type_info &type);
    Entry *find(KindId kind, std::span<const Anchor> anchors, std::uint64_t target, Status &status);
    /// The closure stamp of `graph`, from the memo when every graph it names is still alive at the
    /// identity and revision it was stamped with. Caller holds `mutex_`.
    const std::vector<VersionMark> &closureVersionsLocked(const graph::Graph &graph);
    /// `versionsOf` for a read under `mutex_`: the same anchors, the same closure and the same
    /// stamps, but a conservative read reuses the memo instead of walking the reachable graphs
    /// again. The memo is used only when this store can validate graph lifetimes and versions.
    std::vector<VersionMark> versionsOfLocked(std::span<const Anchor> anchors, bool closure);
    /// Pops the pin `scope` holds for this store on this thread. Called by `~ProgramScope`.
    void endProgramScope(ProgramScope &scope);
    /// Drops every solved program state (marking it dead for the scopes that still hold it) and
    /// the program facts solved under it. Caller holds `mutex_`.
    void invalidateProgramsLocked();
    /// Drops the solved states that cover `identity` and the program facts solved under them.
    /// Caller holds `mutex_`.
    void invalidateProgramsOfLocked(std::uint64_t identity);
    /// Publishes a solved program fact's value into its graph slot, as `putValue` does for a
    /// computed one. Caller holds `mutex_`.
    void publishProgramSlot(KindId kind, std::span<const Anchor> anchors, const void *value);
    /// Clears the slot every anchor of `entry` names, through the graphs that are still there:
    /// an anchor whose graph has ended names nothing to clear, and reaching through it would name
    /// a dead object. Caller holds `mutex_`.
    void clearSlotsOfLocked(KindId kind, const Entry &entry);
    /// Whether the store still believes `graph` is alive. Caller holds `mutex_`.
    bool aliveLocked(const graph::Graph *graph) const;
    /// Whether every graph read the computation reported still has the revision it was stamped
    /// with: either the closure the stamp holds (`closureVersions`, the versions the anchor's
    /// closure names now) covers the read at that version, or the store's line for the graph names
    /// a version still alive at that revision. Caller holds `mutex_`.
    bool
    graphReadsHoldLocked(const Reads &reads, std::span<const VersionMark> closureVersions) const;
    /// Whether every name the computation resolved still names the graph version it named when
    /// the fact was computed. Caller holds `mutex_`.
    bool nameReadsHoldLocked(const Reads &reads) const;
    /// Whether this store was ever told about a graph. A store told about one is told when each
    /// ends (graphGone) and clears only through the graphs it still knows are alive; a store nobody
    /// told (a check's own, in `test/plans/feat/tools/facts.plan.toml`) owns the graphs it reads,
    /// so it clears as it always did. The flag is not `alive_.empty()`: a graph announced while it
    /// is still being built has no identity to key a line with, and that announcement still means
    /// the store is no longer alone.
    bool toldAboutGraphs_ = false;

    GraphAccess graphs_;
    bool persistent_;
    mutable std::mutex mutex_;
    std::unordered_map<Key, std::vector<Entry>, KeyHash> entries_;
    /// The solved program states, one per scope root (its graph identity), and the lock that
    /// serializes a solve. A state is dropped when a graph of its scope moves or ends, or when a
    /// program fact is invalidated; a pinned scope keeps the state it reads through its handle.
    std::mutex programMutex_;
    std::unordered_map<std::uint64_t, std::shared_ptr<ProgramState>> programs_;
    /// The graph objects the store has been told are alive (`noteGraph`), and, for each identity,
    /// the versions of one line among them: what "the whole version line is unreachable" is
    /// measured against when one version ends (`graphGone`).
    std::unordered_map<const graph::Graph *, std::uint64_t> alive_;
    std::unordered_map<std::uint64_t, std::unordered_set<const graph::Graph *>> lines_;
    /// The graphs some live entry names in an anchor (`putValue`, `obtainValue`,
    /// `beginProgramScope`), each with the rows (`Key`) of the entries that name it, which is what
    /// a graph's end asks about first (`forgetGraph` -> `names`) and what `graphGone` walks. A
    /// graph's end touches only the rows that name it, not every row in the store.
    /// Over-approximated on purpose: a graph whose last entry is gone stays until it ends, and a
    /// row whose entries have left the store by another path is skipped when it is looked up.
    /// Guarded by `mutex_`.
    std::unordered_map<const graph::Graph *, std::unordered_set<Key, KeyHash>> named_;
    /// The rows `beginProgramScope` installed for each scope root (the state's graph identity): a
    /// new solve of the root replaces those rows whole, and no other row, so the install touches
    /// only the root's own snapshot (its values) instead of reading every row in the store. A key
    /// that has since been taken by another root's entry is skipped where the root last put it
    /// (`Entry::programRoot`); a row that leaves the store another way is looked up and found
    /// absent. Guarded by `mutex_`.
    std::unordered_map<std::uint64_t, std::unordered_set<Key, KeyHash>> installedKeys_;
    /// The size of `installedKeys_` at which a sweep drops the roots whose rows are all gone
    /// (`beginProgramScope`); it doubles after each sweep.
    std::size_t installedKeysSweepAt_ = 1024;
    /// The closure stamp of each root graph, last computed while its graphs were at these versions.
    /// Guarded by `mutex_`. A memo is used only for a persistent store that was told about its
    /// graphs and has a version hook; every hit re-checks each graph's life, identity and revision,
    /// and `graphGone`, `invalidateGraph`, `clear` and `noteGraph` drop the memo rather than let
    /// one outlive a move of its graphs.
    std::unordered_map<const graph::Graph *, ClosureMemo> closureMemos_;
    Counts counts_;
};

/// Computes and stores, for every graph reachable from `root` (read through `rootView`), the facts
/// of every registered kind that has compute and is not a Content kind, at every anchor the kind
/// names (`anchorsIn`): what a consumer would obtain one by one. Facts already stored and valid
/// are kept. `only` computes just those kinds, which is how a caller that prints one kind at a
/// time (`--fact`) isolates a kind whose computation refuses the graph: the throw is that kind's,
/// and the kinds after it are still computed.
void computeAll(
    Store &store, const graph::Graph &root, const graph::GraphView &rootView,
    std::span<const KindId> only = {});

// ---- Which store holds a graph ---------------------------------------------------------------

/**
 * The access a store of a context reads its graphs through: the frozen adapter the graph answers
 * `view()` with, the graph's identity on its version line (`runtime::graphIdentity`, `GCGraph::id`)
 * and the revision of its content (`runtime::graphRevision`, `GCGraph::revision`). The address of
 * the graph object is neither: committing an edit ends the object and encodes another of the same
 * identity, and a fact about the version before the commit is a fact about this graph -- it is
 * revalidated rather than dropped when what it read did not change (facts.h,
 * `Status::Revalidated`).
 *
 * `callee` is the owner's answer to "which graph does this call reach", by identity. The context
 * passes its runtime graph manager's (`ContextRuntimeFacts::programOfRuntimeGraph` +
 * `Program::calleeOf`); a store made without one is narrower, and the one fact that walks calls
 * reports that it cannot rather than guessing (facts.cpp, ArrangeWalk).
 *
 * `functionBinding` is the owner's function value/environment table binding, an opaque token the
 * facts layer only forwards to computations registered by that owner. The interface names neither
 * the runtime object that implements it today nor the graph representation; a store made without
 * the hook leaves it empty.
 */
GraphAccess frozenGraphs(
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> callee          = {},
    std::function<const graph::Graph *(const graph::Graph &, NodeId)> functionTarget  = {},
    std::function<FunctionBinding(const graph::Graph &)> functionBinding              = {},
    std::function<std::vector<const graph::Graph *>(const graph::Graph &)> references = {},
    std::function<const graph::Graph *(const graph::Graph &, std::string_view)> name  = {},
    std::function<std::uint64_t()> bindingsEpoch                                      = {});

/**
 * The access a store reads a *draft* through -- the graph an editing session is building or
 * editing (`GraphDraft`, camel/runtime/draft.h), which is the other representation a `graph::Graph`
 * names (`camel/graph/graph.h`). It differs from `frozenGraphs` in the places the two
 * representations differ for a fact:
 *
 *   - `identity` is the draft's `GraphId` and `version` its revision (`runtime::graphIdentity`,
 *     `runtime::graphRevision`), not a constant: a draft's content changes with every edit, so a
 *     stored fact about it must be dropped when an edit makes what it read different, while the
 *     facts about the version before the edit are still facts about this graph (see the identity
 *     hook above -- the same identity line every version of a graph lives on). A store that
 *     answered 0 here would keep an answer about a graph that has changed, which is the one failure
 *     a stamp exists to prevent.
 *   - `callee` and `functionTarget` resolve through the draft's `Program` when the store is the one
 *     `storeHolding` makes (`draftGraphsFor`): a draft FUNC/BIND node's callee is
 *     `GraphDraft::calleeGraphOf`, a frozen graph reached next is resolved by
 *     `Program::calleeOf`/`functionValueTarget`, and a call that resolves to the draft's own
 *     `GraphId` answers the draft being edited rather than the frozen version the program last
 *     held. The program-less `draftGraphs()` below leaves these hooks empty: a computation over a
 *     store made with it reports that it cannot resolve a call, rather than guessing
 *     (`core.arrangeable` declines for a `Call` and a `Func` the same way).
 *   - the slots are the same writes frozenGraphs makes, and they land nowhere: a draft keeps none
 *     (`camel/runtime/fact_slots.h`). The store is therefore the only place a fact about a draft
 *     lives, which is why a reader must ask it and cannot keep its own copy.
 *
 * A store over a draft is not persistent: `Store::create(access, false)`. The answers die with the
 * draft
 * (`forgetGraph`, told from `~GraphDraft`), which is the lifetime docs/internals/facts.cn.md 2
 * gives them -- a draft's results are dropped with the session.
 */
GraphAccess draftGraphs();

/**
 * Tells `store` that `graph` is one of the graphs it holds the facts of. The context does this for
 * every graph it makes -- the runtime graph manager says it when a program takes a graph in, and
 * when a rewrite encodes a graph it has not bound yet -- so that a reader holding only the graph
 * finds the store with `storeHolding`. A graph belongs to one store: the store of the context that
 * made it.
 *
 * A draft is told to no store this way: it has no program to announce it, and its store is the one
 * the framework makes for it (see `storeHolding`). `holdGraph` still accepts one, so a caller that
 * does keep a store of its own for a draft can say so.
 */
void holdGraph(Store &store, const graph::Graph &graph, std::uint64_t identity);

/**
 * The store that holds `graph`; null when the graph is not one any store can answer about.
 *
 * For a frozen graph this is the store the context was told about (`holdGraph`). For a *draft* it
 * is the store the framework makes here, on the first ask, and keeps until the draft ends
 * (`forgetGraph`, which `~GraphDraft` calls): a graph an editing session is building has no
 * `Program` to announce it, and docs/internals/facts.cn.md 2 gives its answers to the session, so
 * the framework holds them itself and drops them with it. That is what makes the kind askable
 * where a draft is all a caller has -- the freeze, which decides from a draft whether a node keeps
 * an order edge (`takesNoOrder`, camel/runtime/graph.cpp).
 *
 * Null for a graph that is neither: one no store was told about, or one whose store has gone.
 */
Store *storeHolding(const graph::Graph &graph);

/**
 * Drops every fact anchored on `graph`, and stops this framework from naming the store that held
 * them: the graph's owner calls this when the graph is freed, which is why "the graph is gone" and
 * "what was keyed on it is gone" are one event rather than two. A store destroyed before the
 * graphs it was told about leaves nothing here, so a graph that outlasts its store's owner
 * announces its end to nobody.
 *
 * A draft's store is the framework's own (`storeHolding`), so it is destroyed here as well as
 * forgotten: nothing else names it, and a draft that outlived it would otherwise leave a store per
 * draft standing for the rest of the process, each holding an answer about a graph that is gone.
 */
void forgetGraph(const graph::Graph *graph, std::uint64_t identity);

/**
 * `camel inspect --facts`: one line `FACT {json}` per fact about `root` (the graph the tool
 * compiled, read through `rootView`). Fields: "library" (`facts`, the one store that answers),
 * "kind", "version",
 * "class" ("content", "derived", "target"), "anchors" (a list of {"graph", "node"}, the node
 * omitted for a graph as a whole), "value" (the kind's print), "stamp" ({"versions": [...],
 * "reads": {"nodes", "regions", "names", "records"}, "epoch", "target"}; null for a Content
 * kind). A stale fact is not printed, and is dropped.
 *
 * `rootLabel` is the name the caller gives the graph it dumped. A `graph::Graph` has no name of
 * its own -- the framework's face is `view()`, which is all a computation may read -- so the
 * tool that holds the `GCGraph` passes `GCGraph::name()`, and a dump of one callee reads
 * "layer" instead of "root". That is what lets a reader dump every graph the program reaches
 * and still tell the rows apart. A fact anchored on any other graph is still labelled
 * "outside-the-walk": a dump is about one graph, and a fact about a neighbour is not its own.
 *
 * `only` prints just those kinds -- the tool's `--fact <key>`, which asks by name. Empty prints
 * every registered kind, which is what `--facts` asks for. A kind nobody registered is not a
 * request this function can answer: an enumeration of what is registered never mentions what is
 * not, so the caller resolves the key (`findKind`) and reports the absence itself.
 */
void dump(
    Store &store, const graph::Graph &root, const graph::GraphView &rootView, std::ostream &os,
    std::span<const KindId> only = {}, std::string_view rootLabel = "root");

} // namespace camel::facts
