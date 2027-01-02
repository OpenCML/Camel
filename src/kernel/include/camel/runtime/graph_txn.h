// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The transaction a graph is built or edited in.
 *
 * A graph is not owned by whoever fills it: its editable form belongs to a transaction, and the
 * transaction is the handle to it. The front end opens one when it starts a graph and builds in
 * it (createCompileGraph); a rewrite opens one on a version it is about to change. Where the
 * storage lives and how a committed graph is laid out can then change behind this handle alone,
 * without every consumer of a graph changing with it.
 */

#pragma once

#include "camel/runtime/draft.h"

#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_set>

namespace camel::runtime {

/// Where a node is made: the region it stands in, the source origin it carries and the node of this
/// graph it is made to stand for.
struct At {
    uint32_t region = 0;
    uint64_t origin = 0;
    /// The node this graph already holds that the node made here stands for, `kInvalidNodeRef` when
    /// it stands for nothing. A node made to stand for another takes that node's origin, labels
    /// (its attributes), permissions and runtime flags: what it says about itself is the node's it
    /// stands for. `origin` is the origin of a node that stands for nothing; the region is
    /// `region` either way, since what a node stands in is the caller's to say. A node made to
    /// stand for another also takes that node's place when the transaction replaces the node with
    /// it: the place in its block's chain, the order edges written at it, what waits on it, and
    /// the graph's names for it (`GraphTransaction::replace`), so no rewrite has to hand them on.
    gc_node_ref_t standsFor = kInvalidNodeRef;
};

/// The round of a loop being built: the place its nodes stand in and the two values it is handed.
struct LoopRound {
    At at;
    /// The element: a port of the body region reading one element of the collection, in order.
    gc_node_ref_t element = kInvalidNodeRef;
    /// The state the round starts from: a port of the body region carrying the state the last round
    /// handed on, and the initial value in the first round.
    gc_node_ref_t state = kInvalidNodeRef;
};

/// The round of a repetition being built: the place its nodes stand in, its element ports and the
/// slot its rounds are counted in.
struct EachRound {
    At at;
    /// The element ports of the body region, in the order their types were given.
    std::span<const gc_node_ref_t> elements;
    /// The port the rounds are counted in, a port of the region the repetition stands in.
    gc_node_ref_t count = kInvalidNodeRef;
};

/// One segment of a join being built: the value it yields and whether it yields a run of elements.
struct JoinSegment {
    gc_node_ref_t value = kInvalidNodeRef;
    bool spread         = false;
};

class GraphTransaction {
  public:
    /// A transaction on a new graph with identity `id`, built by whoever holds it.
    static std::unique_ptr<GraphTransaction> open(GraphId id, camel::core::type::FunctionType *funcType = nullptr);

    /// A transaction on `graph`, a version of `program`: the graph's editable form is decoded from
    /// it and stands for it while the transaction is open.
    static std::unique_ptr<GraphTransaction> decode(const Program &program, const GCGraph *graph);

    /// A transaction over a draft that already has an owner. It owns nothing: the draft outlives
    /// it or this dangles. It is opened where a draft exists but its owner is not a transaction at
    /// hand (the writings a caller builds from a draft alone), so that everything reading a draft
    /// still reads it through a transaction.
    static std::unique_ptr<GraphTransaction> borrow(GraphDraft &draft);

    GraphTransaction(const GraphTransaction &)            = delete;
    GraphTransaction &operator=(const GraphTransaction &) = delete;

    /// The graph being built or edited. The storage is the transaction's; the reference stays valid
    /// while the transaction lives, and every edit of the graph goes through it.
    GraphDraft &edit() { return graph_ != nullptr ? *graph_ : *borrowed_; }
    /// The graph as it stands: read-only, for a consumer that only inspects it.
    const GraphDraft &graph() const { return graph_ != nullptr ? *graph_ : *borrowed_; }
    /// The identity the graph carries (camel/core/graph_id.h). The id is decided when the
    /// transaction is opened, not later. Kept inline: a member this small defined out of line is
    /// absent from the shared library unless it is exported, and every module built against the
    /// inline form then fails to load with an undefined symbol.
    GraphId id() const { return graph().id(); }

    /// The place the node `node` of this graph holds: the region it stands in and the source origin
    /// it carries. A node made at that place stands in the same region with the same origin.
    At at(gc_node_ref_t node) const;

    /// Builds a loop over a collection, the state carried through the round `round`: the elements
    /// of `sequence` in order from the first, the state starting at `initial` and the value the
    /// loop ends at being the state after the last round. The node stands at `at`, its type is the
    /// type of `initial`, and `round` builds the round in the body region it is handed, answering
    /// the state the next round starts from. A value of `kInvalidNodeRef` says the construction was
    /// refused: a sequence that is not a collection, or a round that answered no value. A refused
    /// loop leaves nothing: the loop it was making, the nodes its round wrote, and its body region
    /// are gone, and the draft is left at the place it was handed.
    ///
    /// The loop is the shape the graph model states (camel/runtime/loop.h): a `FOR` over the
    /// collection's elements, its body region owning the element and state ports and yielding the
    /// round's state, its `with` input the round port the backend advances.
    gc_node_ref_t loop(
        const At &at, gc_node_ref_t sequence, gc_node_ref_t initial,
        const std::function<gc_node_ref_t(const LoopRound &round)> &round);

    /// Builds a call of the graph `callee` at `at`: a direct `FUNC` node, its value the callee's
    /// result, its normal inputs `args` (the callee's parameters by position) and its `with` inputs
    /// `with` (the callee's context parameters). A value of `kInvalidNodeRef` says the construction
    /// was refused: an unknown callee, or a number of arguments the callee does not take.
    gc_node_ref_t call(
        const At &at, GraphId callee, std::span<const gc_node_ref_t> args,
        std::span<const gc_node_ref_t> with = {});

    /// The operator an OPER node calls: the kernel it runs (`op`), the name it is written by
    /// (`uri`), its identity in the operator table (`oper`) and the overload it is an instance of
    /// (`signature`). A caller that resolved the operator fills all four; a caller copying an
    /// operator node fills them from the node's body, leaving `op` and `oper` out when the body
    /// holds none and the name is looked up.
    struct OperInstance {
        operator_t op = nullptr;
        std::string_view uri;
        camel::core::OperId oper            = camel::core::kNoOper;
        camel::core::type::TypeId signature = camel::core::type::kNoTypeId;
    };

    /// A value already in hand: the constant node of `value` under `type`, standing at `at`.
    gc_node_ref_t constant(const At &at, slot_t value, camel::core::type::Type *type);

    /// An operator call at `at`: the instance `instance` applied to the normal inputs `inputs` and
    /// the context inputs `with`, its value the operator's result. The result type is the one the
    /// overload `instance.signature` names; a caller hands `result` only when the instance names
    /// no overload (an operator written by its name alone) or the overload's result is not the
    /// one the caller writes. Refused (kInvalidNodeRef) when neither names a result type.
    gc_node_ref_t oper(
        const At &at, const OperInstance &instance, std::span<const gc_node_ref_t> inputs,
        std::span<const gc_node_ref_t> with = {}, camel::core::type::Type *result = nullptr);

    /// A function value at `at`: the function of `graph` closed over `captures`, the context
    /// arguments its captured ports take, in the order of its closure tuple. The value's type is
    /// the graph's function type; a caller hands `type` only when `graph` is not a graph of the
    /// program the graph being built calls (a graph made on the way).
    gc_node_ref_t closure(
        const At &at, GraphId graph, std::span<const gc_node_ref_t> captures,
        camel::core::type::Type *type = nullptr);

    /// The member `index` of the tuple `value` at `at`, or the member `key` of its struct: a member
    /// read, its type the member's type of the value's type. Refused when `value` is no tuple (or
    /// struct), when the member is not one, or when the value has no type.
    gc_node_ref_t project(const At &at, gc_node_ref_t value, uint32_t index);
    gc_node_ref_t project(const At &at, gc_node_ref_t value, std::string_view key);

    /// A choice at `at`: `selector` chooses one of `armCount` arms; `arms` builds arm `arm` in the
    /// region it is handed and answers the arm's value. The value's type is the arms' type, taken
    /// from the first arm; a caller hands `type` when the arms are written in types the caller
    /// knows to be the value's (a refinement).
    ///
    /// `close`, when given, runs once after every arm is written and before the choice is written,
    /// with the arm regions and the arm results. It may write in an arm region (it sets the place
    /// it inserts into to the arm region it writes in; this sets that place back to the choice's
    /// region when the hook returns), move an arm's result to a node it wrote in that arm's region,
    /// and answers the choice's type: the choice's type is the hook's, not the arms' or `type`'s.
    /// A hook answering no type, or results that are not live nodes of the arm region they are
    /// handed on for, refuses the choice.
    ///
    /// Refused (kInvalidNodeRef) when an arm answers no live value, when the type is named by
    /// neither the hook nor the caller and the first arm's value has none, or when the hook refuses
    /// as above. A refused choice leaves nothing: the node it was making, the nodes its arms and
    /// its hook wrote, and the regions it opened are gone, and the draft is left at the place it
    /// was handed.
    gc_node_ref_t pick(
        const At &at, gc_node_ref_t selector, size_t armCount,
        const std::function<gc_node_ref_t(size_t arm, const At &armAt)> &arms,
        camel::core::type::Type *type = nullptr,
        const std::function<camel::core::type::Type *(
            std::span<const uint32_t> armRegions, std::vector<gc_node_ref_t> &results)> &close =
            {});

    /// A repetition at `at`: `spaces` are its normal inputs (the iteration space, and a range's
    /// bounds after it), `elements` are the types of the element ports its body region is handed
    /// (one port per type), the rounds join as `body` says, and `round` builds the body in the
    /// region it is handed, answering the value of the round. The value's type is `type`; when the
    /// caller names none it is the array of the round's value. The body's region hands its
    /// elements and the port its rounds are counted in through `round`. A refused repetition
    /// (kInvalidNodeRef) leaves nothing: the ports it made, the nodes its round wrote, and its body
    /// region are gone, and the draft is left at the place it was handed.
    gc_node_ref_t each(
        const At &at, const GCEachBody &body, std::span<const gc_node_ref_t> spaces,
        std::span<camel::core::type::Type *const> elements,
        const std::function<gc_node_ref_t(const EachRound &round)> &round,
        camel::core::type::Type *type = nullptr);

    /// A join at `at`: one segment region per `segments` entry, in their order, each yielding its
    /// value (or a run of elements, when the entry spreads). `segmentRegions`, when given, receives
    /// the region each segment was made in, in the same order, so a caller that writes the
    /// segments' content does not have to find the regions again. The value's type is `type`; when
    /// the caller names none it is the first segment's value's type.
    gc_node_ref_t join(
        const At &at, std::span<const JoinSegment> segments,
        camel::core::type::Type *type = nullptr, std::span<uint32_t> segmentRegions = {});

    /// A copy of the node `node` of `source` at `at`: what operator it calls, its type, labels,
    /// origin, permissions and runtime flags are the copied node's, each input is the node
    /// `mapping` answers for the source node it reads, and a region the node owns is made along
    /// with the ports and the nodes in it. The copy stands in `at.region`; its origin is the
    /// source's, not `at.origin`. Refused (kInvalidNodeRef) when the node is not a live node of
    /// `source`, when `at.region` is no region of this graph, or when an input reads a source node
    /// the mapping has none for; a refused copy makes nothing.
    gc_node_ref_t copy(
        const At &at, const GCGraph &source, gc_node_ref_t node,
        const std::function<gc_node_ref_t(gc_node_ref_t)> &mapping);

    /// A parameter of the function: a port in the graph's root region, appended to its parameter
    /// list. The port takes the place a parameter takes; `name` is its display name, empty when it
    /// has none. Refused when `type` is null.
    gc_node_ref_t parameter(camel::core::type::Type *type, std::string_view name = {});

    /// The function's result: the node whose value the function hands out. Refused (false) when
    /// `value` is no live node of this graph.
    bool result(gc_node_ref_t value);

    /// The graph's exit: the node whose value is the graph's value, and the output it hands on.
    /// Refused (false) when `value` is no live node of this graph.
    bool exit(gc_node_ref_t value);

    /// Why `replace` or `erase` refused a node: `None` when it made the edit. The graph's questions
    /// about an edit are asked once, here, and the answer says which question refused: `NotANode` a
    /// node the edit names is not a live node of this graph, `ItsDependent` the replacement is the
    /// node itself or is computed from it, `Anchored` the graph names the node (its exit, output or
    /// return, or the end of a branch arm), `Read` a normal or `with` port still reads the value. A
    /// caller (the Camel `graph.replace` / `graph.erase`) prints the reason; it asks nothing again.
    enum class Refusal : uint8_t {
        None,
        NotANode,
        ItsDependent,
        Anchored,
        Read,
    };

    /// Replaces the node `from` by `to`, which computes what `from` did: every reader of `from`
    /// reads `to`, what `from` waited for is handed on, and `from` is taken out of the graph. A
    /// node that anchors the graph (its exit, output or return) is not taken out: the name it holds
    /// moves to `to` and the anchored node stays for `erase` to ask about.
    ///
    /// `to` made to stand for a node of this graph (an `At` with a `standsFor`) takes that node's
    /// place when it replaces it: the place in its block's chain, the order edges written at it,
    /// what waits on it and the graph's names for it move in the same step, in the order a rewrite
    /// that hands the place over itself does (`GraphDraft::takeStatementPlace`,
    /// `replaceCompletionRefs`), so a rewrite that takes a loop's or a call's place for its
    /// replacement calls `replace` alone.
    Refusal replace(gc_node_ref_t from, gc_node_ref_t to);

    /// Takes the node `node` out of the graph. What it waited for, and the place it held in its
    /// block's chain, are handed on to those its removal leaves carrying them.
    Refusal erase(gc_node_ref_t node);

    /// Splices the direct call `call` where it stands: the callee's graph is brought into the
    /// region the call is in, its parameters bound to the arguments, and the node the callee's
    /// value became is answered. A call of the graph being edited, a call of a graph that turns
    /// faults into errors, and a call of a callee no lowering can expand are refused: the answer is
    /// `kInvalidNodeRef` and the call stands.
    gc_node_ref_t inlineCall(gc_node_ref_t call);

  private:
    explicit GraphTransaction(std::unique_ptr<GraphDraft> graph) : graph_(std::move(graph)) {}
    explicit GraphTransaction(GraphDraft &draft) : borrowed_(&draft) {}

    /// Erases what a construction made from `first` on, newest first: a refused `pick`, `loop` or
    /// `each` leaves nothing of its own in the graph, the promise `copy` makes.
    void eraseMade(gc_node_ref_t first);

    /// Puts what a construction made into its place: a node made to stand for another node of this
    /// graph takes that node's origin, labels (its attributes), permissions and runtime flags, and
    /// one that stands for nothing carries the origin its place names. A node made to stand for
    /// another is also remembered, so that replacing the node with it hands its place over.
    void carryPlace(const At &at, gc_node_ref_t made);

    std::unique_ptr<GraphDraft> graph_;
    /// Set instead of `graph_` when the draft belongs to someone else: then this transaction only
    /// names it.
    GraphDraft *borrowed_ = nullptr;
    /// The live nodes of this transaction that were made to stand for another node of its graph
    /// (`At::standsFor`): a replacement among them takes the place of the node it replaces
    /// (`GraphTransaction::replace`).
    std::unordered_set<gc_node_ref_t> standIns_;
};

} // namespace camel::runtime