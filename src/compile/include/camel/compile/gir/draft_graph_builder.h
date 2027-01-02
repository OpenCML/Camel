// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Compile-time host around the shared editable graph core.
 *
 * This object owns compile-only services that should not live on the editable draft:
 * - transient allocation used when converting compile-time constants into slots
 * - node cold metadata keyed by stable draft node ids
 * - compile-time operator registry ownership
 *
 * The draft itself stays focused on graph semantics and runtime encodability.
 */

#pragma once

#include "camel/compile/gir/arena.h"
#include "camel/compile/gir/exstore.h"
#include "camel/compile/gir/types.h"
#include "camel/core/data.h"
#include "camel/core/operator.h"
#include "camel/runtime/graph_txn.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

class OperatorIndex;

namespace camel::source {
class SourceContext;
} // namespace camel::source

namespace camel::core::context {
class Context;
} // namespace camel::core::context

namespace camel::facts {
class Store;
} // namespace camel::facts

namespace camel::compile::gir {

class DraftGraphBuilder;

/// The compile-time draft-ownership table: which builder made the draft at an address, and the
/// epoch it was made with. One belongs to each `Context`; the graph builders of its program and of
/// the programs its modules compile share it, and it is released with the context after the
/// builders and the exports that may still name their graphs.
///
/// Registration, withdrawal and lookup all happen under one mutex. A lookup reads the handle's
/// address and epoch only -- never the draft the handle names, which may already be released -- so
/// an entry can only be withdrawn while the builder that wrote it is alive; the builder is what a
/// lookup returns, and callers use it while the compilation that owns it is running.
class DraftOwners {
  public:
    DraftOwners();
    ~DraftOwners();
    DraftOwners(const DraftOwners &)            = delete;
    DraftOwners &operator=(const DraftOwners &) = delete;
    DraftOwners(DraftOwners &&)                 = delete;
    DraftOwners &operator=(DraftOwners &&)      = delete;

    void add(const runtime::GraphDraft *draft, DraftGraphBuilder *builder, uint64_t epoch);
    void remove(const runtime::GraphDraft *draft);
    DraftGraphBuilder *find(const runtime::DraftNodeRef &node) const;
    /// The builder that owns the live draft at this address; null when none is registered. The
    /// caller holds the draft, so the address names this draft.
    DraftGraphBuilder *find(const runtime::GraphDraft *draft) const;
    /// The builder whose draft `graph` is, or null when `graph` is a frozen graph or names no
    /// registered draft. The caller holds only the graph handle; which of the two representations
    /// it is is decided here, where the registry keeps its keys.
    DraftGraphBuilder *find(const camel::graph::Graph &graph) const;

    /// The fact store this registry's drafts are told to: one store per program being built, opened
    /// by the builder that constructs its graphs (`Builder::openDraftFacts`). A draft made while a
    /// store is set is announced to it in its constructor (`holdGraph`), so the facts layer finds
    /// the builder's store for the draft instead of making one of its own, and a draft has one
    /// store. Cleared when the program's state goes away; the registry outlives the programs.
    void setDraftFacts(std::shared_ptr<camel::facts::Store> store);
    std::shared_ptr<camel::facts::Store> draftFacts() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

/// Makes the registry of the builder being constructed the one the builder's free helpers read,
/// and puts the previous one back when the builder goes away. The registry is owned by the
/// `Context`, never by this scope; the scope only carries the pointer for its builder's lifetime.
class DraftOwnersScope {
  public:
    explicit DraftOwnersScope(DraftOwners &owners);
    ~DraftOwnersScope();
    DraftOwnersScope(const DraftOwnersScope &)            = delete;
    DraftOwnersScope &operator=(const DraftOwnersScope &) = delete;

  private:
    DraftOwners *previous_ = nullptr;
};

/// The registry of the builder this thread is constructing or using. A guard: no builder, no
/// answer. A caller that reaches a draft lookup without one is a defect, not a handle without a
/// draft, so this reports it instead of returning an empty answer.
DraftOwners &currentDraftOwners();

/// The registry a context already holds, or null when no graph has been built on it. A reader
/// outside a builder (the semantic catalog) asks through this rather than creating a builder.
DraftOwners *draftOwnersOf(const camel::core::context::Context &context);
/// The context's registry, created on first use by the builder of its program.
DraftOwners &ensureDraftOwners(camel::core::context::Context &context);

class DraftGraphBuilder {
  public:
    using FuncTarget = graph_ptr_t;
    using DrefTarget = std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>;

    /// A builder for the graph `transaction` owns: the front end never makes a graph of its own,
    /// it writes in the one it was handed. `sources` is the record of where the nodes come from:
    /// the builder is told it when it is made, and tells it the draft is gone when it dies.
    /// `owners` is the context's registry the builder registers itself in; it must outlive the
    /// builder, which it does by belonging to the context that owns every graph builder.
    explicit DraftGraphBuilder(
        std::shared_ptr<runtime::GraphTransaction> transaction,
        camel::source::SourceContext &sources, DraftOwners &owners);
    ~DraftGraphBuilder();

    DraftGraphBuilder(const DraftGraphBuilder &)            = delete;
    DraftGraphBuilder &operator=(const DraftGraphBuilder &) = delete;
    DraftGraphBuilder(DraftGraphBuilder &&)                 = delete;
    DraftGraphBuilder &operator=(DraftGraphBuilder &&)      = delete;

  private:
    /// The graph itself. Private: a reader asks view(), a writer asks edit(), and this is the name the
    /// class keeps for its own forty uses. It is not part of the interface.
    runtime::GraphDraft &draft() const { return transaction_->edit(); }

  public:
    /// The graph as it stands, for a caller that only reads it. On the writing side the same graph is
    /// called draft(): the two sides get their own names first, and their own types after (a reader
    /// takes a transaction and looks at its graph; a writer takes one and edits it). Today both name
    /// the same object, which is what makes the split a rename rather than a rewrite.
    auto view() const -> decltype(draft()) { return draft(); }

    /// The node behind `node`'s `index`-th normal input, or an empty handle when it has none: the
    /// graph says which node feeds a position, and this reads that fact back as the handle a
    /// caller's links work with. Read only -- it changes no graph, builds no node and caches
    /// nothing -- and it is what GIR needs to give an EACH the two bounds of the range it iterates,
    /// those bounds being the normal inputs of the space's `:range/to_range` (a fact of the graph,
    /// not a shape read off the source).
    node_handle_t normInputNodeOf(node_handle_t node, size_t index) const {
        if (!node) {
            return node_handle_t();
        }
        const auto inputs = draft().normInputsOf(node.id);
        if (index >= inputs.size()) {
            return node_handle_t();
        }
        return node_handle_t(node.draft, inputs[index], node.epoch);
    }

    /// The graph, for a caller that changes it. Same object as view() today; the two names are what
    /// lets the types separate later without touching the call sites again.
    auto edit() -> decltype(draft()) { return draft(); }
    /// The transaction the graph belongs to: the only handle to the graph being built.
    runtime::GraphTransaction &transaction() const { return *transaction_; }
    /// The builder that owns the draft `node` names, or null: no registration at the address,
    /// because the draft was released with its builder, or a registration made by a draft of
    /// another epoch, because the allocator put a later draft at the address. Both are answered
    /// from the registration alone, which carries the epoch its draft was made with: the draft the
    /// handle names is never read. A handle outlives that draft, so nothing at its address is this
    /// call's to read -- not even the epoch that decides whether the address still names the
    /// handle's draft. The `owners` registry is the one of the context the graph was built on; it
    /// is passed in rather than found from the handle, because the handle can outlive the draft it
    /// names.
    static DraftGraphBuilder *fromRef(const runtime::DraftNodeRef &node, const DraftOwners &owners);
    graph_arena_ptr_t arena() const { return arena_; }
    const std::string &name() const { return name_; }
    /// Whether that name traces to one place in the source (`GraphView::nameComesFromSource`):
    /// false for a graph the compiler named because no source declared one.
    bool nameComesFromSource() const { return nameComesFromSource_; }
    void setNameComesFromSource(bool fromSource) { nameComesFromSource_ = fromSource; }
    /// The graph's identity (camel/core/graph_id.h), the id of the runtime graph it encodes to.
    runtime::GraphId graphId() const { return draft().id(); }
    camel::core::type::FunctionType *funcType() const { return draft().funcType(); }
    bool hasFrameLayout() const { return draft().hasFrameLayout(); }
    size_t frameSize() const { return draft().frameSize(); }
    /// Whether a cache hit left this declaration graph a placeholder, and the unit whose hit did:
    /// the unit's function bodies are not built here but loaded into the program after it is
    /// encoded, at the declarations' numbers. Empty for every graph that is not one. The mark is
    /// the draft's (camel/runtime/draft.h), so the fact layer walking a call reads the same one.
    bool isCachedPlaceholder() const { return draft().isCachedPlaceholder(); }
    const std::string &cachedPlaceholderUnit() const { return draft().cachedPlaceholderUnit(); }
    void markCachedPlaceholder(std::string unit) { draft().markCachedPlaceholder(std::move(unit)); }
    void setName(std::string name) { name_ = std::move(name); }
    /// The module whose environment table this graph's body reads its names in, stated when the
    /// graph is made; empty when the graph has no such table. The program the graph is encoded into
    /// takes this record with the graph.
    const std::string &tableModule() const { return tableModule_; }
    void setTableModule(std::string module) { tableModule_ = std::move(module); }
    void setOuterGraph(const graph_ptr_t &graph) { outerGraph_ = graph; }
    /// The enclosing graph while it is alive, empty when there is none or it is gone. The outer
    /// graph owns its subgraphs; this link does not own it back.
    graph_ptr_t outerGraph() const { return outerGraph_.lock(); }
    template <typename T, std::size_t Index> T *getExtra() const { return extras_.get<T, Index>(); }
    template <typename T, std::size_t Index> void setExtra(T *ptr) const {
        extras_.set<T, Index>(ptr);
    }

    void setFuncType(camel::core::type::FunctionType *funcType);
    /// Completes the signature with the result type its body decided: an open signature (the
    /// type of a function the program declared, camel/core/type/composite/func.h) is completed
    /// in place, so every value of the function sees it; any other is replaced by the interned
    /// signature with that result type. Interned types are never modified, and the in-place write
    /// goes through the draft (the draft's `setOpenExitType`), which journals the content it
    /// replaces so that a rollback puts the result type back.
    void setExitType(camel::core::type::Type *exitType);
    /// Completes the signature with the resources its body was measured to reach: what a function
    /// promises about resources is part of its type, so a function that wrote no clause promises
    /// what it was measured to touch, written where the type is. An open signature is completed in
    /// place, so every value of the function and every reader of its type sees the same set; any
    /// other is replaced by the interned signature with those resources. Interned types are never
    /// modified, and the in-place write goes through the draft
    /// (the draft's `setOpenResources`), which journals the content it replaces so that a rollback
    /// puts the signature back.
    void setResources(const camel::core::sem::ResourceSignature &resources);
    /// The names the function captures, in capture order (the draft's `captureNames`).
    std::vector<std::string_view> captureNames() const;
    /// Records that the function captures `name` (one entry per capture port, in order).
    void addCaptureName(std::string_view name) { draft().addCaptureName(name); }

    runtime::gc_slot_idx_t addRuntimeSlot(camel::core::type::Type *type);

    /// The one way a compile-time constant enters a graph's static area: the value's slot is put
    /// in the area and the data node that reads it is made, by the draft's one materializing
    /// entry (`GraphDraft::materializeStaticValue`). A null takes the type it is the null of and
    /// enters the area whatever that type is; anything else is a value the table of what a unit
    /// can produce names (`camel/runtime/static_constant_table.h`), and an out-of-table value is
    /// the node that makes it, never a constant.
    runtime::DraftNodeRef addStaticDataNode(
        const camel::core::data::data_ptr_t &data, camel::core::type::Type *runtimeType = nullptr);
    runtime::DraftNodeRef
    addPortNode(camel::core::type::Type *type, std::string name, bool isWith);
    /// A call of the operator `uri` names, built without resolving the declaration: the
    /// operations that used to be node kinds of their own -- a conversion (`:op/cast`) and a copy
    /// (`:op/copy`) -- are written this way, so a program that shadows the operator's **name**
    /// still gets the call the language means. The call a call site makes on an extent is the third
    /// (`:op/refine_extent`, `Builder::refineExtentNodeOf`): the language means it too, no
    /// declaration answers it at all, and the id is the whole of its identity.
    runtime::DraftNodeRef addOperNode(camel::core::type::Type *type, std::string_view uri);
    /// The same node for the caller that holds the identity already -- the id a declaration
    /// carries (`OperatorIndex::oper`), or one the compiler resolved once for an operator it
    /// writes itself (`camel::core::constructedOperators`, operator_table.h). Nothing is looked
    /// up: the id the table gave the operator is copied into the node.
    runtime::DraftNodeRef addOperNode(camel::core::type::Type *type, camel::core::OperId oper);
    /// A construction of an aggregate: a call of `:op/fill` over the template and the values,
    /// filling the components `slots` names (`GraphDraft::addConstruction`).
    runtime::DraftNodeRef addConstruction(
        camel::core::type::Type *type, runtime::DraftNodeRef tmpl,
        std::span<const runtime::DraftNodeRef> values,
        std::span<const runtime::gc_slot_idx_t> slots = {});
    /// A function value of `target` closed over `captures`, in the order of the target's closure
    /// tuple. The node names its target by the compile graph it was made from, as a FUNC does
    /// (`funcTarget`), and the encoder writes the runtime GraphId.
    runtime::DraftNodeRef addBindNode(
        const FuncTarget &target, camel::core::type::Type *type,
        std::span<const runtime::DraftNodeRef> captures);
    runtime::DraftNodeRef addMemberReadNode(camel::core::type::Type *type, uint32_t tupleIndex);
    runtime::DraftNodeRef addMemberReadNode(camel::core::type::Type *type, std::string key);
    runtime::DraftNodeRef addPickNode(camel::core::type::Type *type, runtime::gc_cnt_t armCount);
    /// The branch-editing primitive's record (`camel/runtime/branch_draft.h`): what was begun, what
    /// a close wrote, and what was given up. Forwarded so a compile graph is asked the same
    /// question as a runtime draft.
    void noteBegunBranch(runtime::gc_node_ref_t pick) { draft().noteBegunBranch(pick); }
    void noteFinishedBranch(runtime::gc_node_ref_t pick) { draft().noteFinishedBranch(pick); }
    void noteDiscardedBranch(runtime::gc_node_ref_t pick) { draft().noteDiscardedBranch(pick); }
    const std::vector<runtime::gc_node_ref_t> &begunBranches() const {
        return draft().begunBranches();
    }
    const std::vector<runtime::gc_node_ref_t> &finishedBranches() const {
        return draft().finishedBranches();
    }
    const std::vector<runtime::gc_node_ref_t> &discardedBranches() const {
        return draft().discardedBranches();
    }
    runtime::DraftNodeRef
    addCallNode(camel::core::type::Type *type, const runtime::GCCallBody &body = {});
    runtime::DraftNodeRef addFuncNode(const FuncTarget &target, runtime::gc_slot_idx_t dataIndex);
    /// A direct call whose value is `type`: what the callee hands on.
    runtime::DraftNodeRef addFuncNode(
        const FuncTarget &target, camel::core::type::Type *type,
        runtime::gc_slot_idx_t dataIndex = 0);
    runtime::DraftNodeRef addOperNode(const oper_idx_ptr_t &op, runtime::gc_slot_idx_t dataIndex);
    /// The same node, with the record of the call it is (`GCOperBody::signature`): the types its
    /// inputs have. The compiler writes it, and rewrites it (`link`, `unlink`,
    /// `retargetOperNode`), because a rewrite that re-points an operator's input legitimately
    /// changes what the call takes -- a `var` read replaced by the value, an extent refined. The
    /// editing side never writes it: an edit a program makes is exactly what the record is
    /// compared against (`graph_edges`' Oper check), and a record the editor refreshed would
    /// make that check vacuous.
    ///
    /// Every place that builds or copies an OPER node keeps this true, and they are: the call
    /// builders (`builder_call.cpp`), `retargetOperNode`, and the graph copier
    /// (`runtime/draft_outline.cpp`, which carries the record over unchanged).
    runtime::DraftNodeRef addOperNode(
        const oper_idx_ptr_t &op, runtime::gc_slot_idx_t dataIndex,
        camel::core::type::TypeId signature);
    /// Writes the record of `node` (an OPER node) from the inputs it has now: the types of its
    /// ordinary and `with` inputs, and the type it hands on. `link`, `unlink` and `retarget`
    /// call it, so the record cannot fall behind a rewrite of the compiler.
    void refreshOperRecord(runtime::DraftNodeRef node);
    /// A LOOP node of form `kind` (camel/runtime/loop.h) whose condition and body are regions of
    /// this graph; its value has type `type`.
    runtime::DraftNodeRef addRegionLoopNode(camel::core::LoopKind kind, camel::core::type::Type *type);
    /// An EACH node whose body (and condition, when `join` is Keep) are regions of this graph, and
    /// whose rounds join the way `join` says; its value has type `type`. The rounds an EACH runs
    /// have no order among them, so there is no second fact about the spelling to pass here.
    runtime::DraftNodeRef
    addRegionEachNode(runtime::EachJoin join, uint8_t spaceForm, camel::core::type::Type *type);
    /// A JOIN node whose segment regions are regions of this graph, in the order they are owned;
    /// its value is the stream they join, with type `type`.
    runtime::DraftNodeRef addRegionJoinNode(camel::core::type::Type *type);
    /// A Port node that is a port of a region (the state of a loop), not a parameter of the graph.
    runtime::DraftNodeRef addRegionPortNode(camel::core::type::Type *type, std::string name);
    /// Makes the OPER node `node` call `op` instead, an overload with the same parameters and
    /// result type (the node's inputs, outputs and slot are kept).
    /// Makes the OPER node `node` call `op` instead, an overload with the same parameters and
    /// result type (the node's inputs, outputs and slot are kept). `group` is the group `op` was
    /// selected from: the write asks it for its own answer for the node's arguments and refuses
    /// with the node and the two selections when it answers another operator or nothing at all
    /// (`GraphDraft::setOperRecord`, the one place that check lives).
    void retargetOperNode(
        runtime::DraftNodeRef node, const oper_group_ptr_t &group, const oper_idx_ptr_t &op);
    runtime::DraftNodeRef addGateNode(camel::core::type::Type *type);
    runtime::DraftNodeRef addDrefNode(DrefTarget target);
    void link(
        runtime::DraftEdgeKind kind, runtime::DraftNodeRef from, runtime::DraftNodeRef to,
        runtime::PortRole role = runtime::PortRole::Normal);
    bool unlink(
        runtime::DraftEdgeKind kind, runtime::DraftNodeRef from, runtime::DraftNodeRef to,
        runtime::PortRole role = runtime::PortRole::Normal);
    void addDependencyGraph(const graph_ptr_t &graph);
    void addSubGraph(const graph_ptr_t &graph);
    void eraseSubGraph(const graph_ptr_t &graph);
    /// A graph a declaration tag of this graph's declaration names (a derivative rule). It is
    /// kept in the reference table so that it is encoded with the program and can be read back
    /// from the frozen graph.
    void addRuleGraphRef(const graph_ptr_t &graph);
    const std::vector<graph_ptr_t> &dependencyGraphs() const { return dependencyGraphs_; }
    const std::vector<graph_ptr_t> &subGraphs() const { return subGraphs_; }
    const std::vector<graph_ptr_t> &ruleGraphs() const { return ruleGraphRefs_; }

    const std::string &nodePortName(runtime::DraftNodeRef node) const;
    const std::string &nodePortName(runtime::gc_node_ref_t nodeId) const {
        return nodePortName(ref(nodeId));
    }
    const FuncTarget &funcTarget(runtime::DraftNodeRef node) const;
    const FuncTarget &funcTarget(runtime::gc_node_ref_t nodeId) const {
        return funcTarget(ref(nodeId));
    }
    /// Whether a FUNC node names a body this builder registered. A FUNC node a **rewrite** made (a
    /// rule that built one before its target existed, or one that rebuilds a body) can be in the
    /// draft with no target, and `funcTarget` refuses that rather than answering nothing: a caller
    /// that asks what the call reaches has to ask this first.
    bool hasFuncTarget(runtime::DraftNodeRef node) const {
        return funcTargets_.contains(node.id);
    }
    bool hasFuncTarget(runtime::gc_node_ref_t nodeId) const { return hasFuncTarget(ref(nodeId)); }
    /// Whether a node is a placeholder for a name this builder has not settled (addDrefNode).
    bool hasDrefTarget(runtime::DraftNodeRef node) const { return drefTargets_.contains(node.id); }
    bool hasDrefTarget(runtime::gc_node_ref_t nodeId) const {
        return drefTargets_.contains(nodeId);
    }
    const DrefTarget &drefTarget(runtime::DraftNodeRef node) const;
    const DrefTarget &drefTarget(runtime::gc_node_ref_t nodeId) const {
        return drefTarget(ref(nodeId));
    }
    /// The operator declaration this builder recorded for a node of kind OPER, or `nullptr` when it
    /// recorded none. **Asking is not a precondition**: nothing recorded is an ordinary answer.
    ///
    /// A pass writes a call by naming its operator's URI -- the draft's `addOperNode(type, nullptr,
    /// uri)`, which is how `:op/cast` and `:op/copy` are written -- and the builder of the graph a
    /// pass hands on never resolved that call, so no declaration is here to hand back. The URI is
    /// not lost with it: the node's payload names its operator (`GCOperBody::uri()`, design
    /// principles 2.3 -- the node is where the operator is stored). This table holds the *resolved*
    /// declaration, which is exactly the part a call written by URI alone leaves unset.
    ///
    /// Two shapes therefore reach every reader, and each reader says what *it* makes of a call
    /// whose declaration is not known: `isCopyNode` answers "not a copy", `constructionKindOf`
    /// answers "states no construction". A reader outside
    /// the builder's construction time does meet them, because what a pass hands on is an ordinary
    /// graph (design principles 10.4: the source level's rules constrain building the graph, not
    /// rewriting it), so a reader that made "no target" fatal would abort a legitimate graph. The
    /// pointer refers into the builder's table and lives while that entry does; absence is
    /// `nullptr`, never a null target.
    const oper_idx_ptr_t *operTarget(runtime::DraftNodeRef node) const;
    const oper_idx_ptr_t *operTarget(runtime::gc_node_ref_t nodeId) const {
        return operTarget(ref(nodeId));
    }
    void registerNodePortName(runtime::DraftNodeRef node, std::string name);
    void registerNodePortName(runtime::gc_node_ref_t nodeId, std::string name) {
        registerNodePortName(ref(nodeId), std::move(name));
    }
    void registerFuncTarget(runtime::DraftNodeRef node, FuncTarget target);
    void registerFuncTarget(runtime::gc_node_ref_t nodeId, FuncTarget target) {
        registerFuncTarget(ref(nodeId), std::move(target));
    }
    void registerDrefTarget(runtime::DraftNodeRef node, DrefTarget target);
    void registerDrefTarget(runtime::gc_node_ref_t nodeId, DrefTarget target) {
        registerDrefTarget(ref(nodeId), std::move(target));
    }
    void registerOperTarget(runtime::DraftNodeRef node, oper_idx_ptr_t target);
    void registerOperTarget(runtime::gc_node_ref_t nodeId, oper_idx_ptr_t target) {
        registerOperTarget(ref(nodeId), std::move(target));
    }
    void eraseNodeColdData(runtime::DraftNodeRef node);
    void eraseNodeColdData(runtime::gc_node_ref_t nodeId) {
        eraseNodeColdData(ref(nodeId));
    }

    ::OperatorIndex *registerOperIndex(std::shared_ptr<::OperatorIndex> idx);
    std::shared_ptr<::OperatorIndex> lookupOperIndex(const ::OperatorIndex *raw) const;

    /// The runtime slot of a compile-time constant served as an operand to a kernel. Objects the
    /// slot names are allocated from `allocator`; a caller that holds them across a collection
    /// roots them.
    static slot_t makeStaticSlot(
        const camel::core::data::data_ptr_t &data, camel::core::mm::IAllocator &allocator);

  private:
    /// The handle of live node `id`, naming this draft by its address and its epoch: a handle outlives
    /// the node only while the draft is the one it was made in.
    runtime::DraftNodeRef ref(runtime::gc_node_ref_t id) const { return draft().ref(id); }

    graph_arena_ptr_t arena_;
    /// The graph's owner. The builder holds it but does not own the graph's shape: it writes in
    /// the storage the transaction keeps.
    std::shared_ptr<runtime::GraphTransaction> transaction_;
    /// Where this draft's nodes came from: the record the builder tells the draft is gone when it
    /// dies. A reference, not a pointer: a draft without one is not a state this code has.
    camel::source::SourceContext &sources_;
    /// The context's draft registry. A pointer, not a reference: the builder is constructed with
    /// it and registers there for its whole life; the registry outlives every builder.
    DraftOwners *owners_ = nullptr;
    std::string name_;
    std::string tableModule_;
    bool nameComesFromSource_ = true;
    /// The enclosing graph holds its subgraphs through `subGraphs_`; keeping this link weak is
    /// what lets the enclosing graph go once the builder that built them is gone.
    std::weak_ptr<DraftGraphBuilder> outerGraph_;

    std::unordered_map<runtime::gc_node_ref_t, std::string> nodePortNames_;
    std::unordered_map<runtime::gc_node_ref_t, FuncTarget> funcTargets_;
    std::unordered_map<runtime::gc_node_ref_t, DrefTarget> drefTargets_;
    std::unordered_map<runtime::gc_node_ref_t, oper_idx_ptr_t> operTargets_;
    std::vector<graph_ptr_t> dependencyGraphs_;
    std::vector<graph_ptr_t> subGraphs_;
    std::vector<graph_ptr_t> ruleGraphRefs_;
    std::unordered_map<const ::OperatorIndex *, std::shared_ptr<::OperatorIndex>>
        operIndexRegistry_;
    mutable ExtraStorage<4> extras_;
};

} // namespace camel::compile::gir
