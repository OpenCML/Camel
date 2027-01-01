// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The walk the batching transform's host uses (`VmapHost`, vmap.cpp) and the `WalkState` the
 * `reinterp<H>` walks share (design 4.1, `docs/design/transforms/README.cn.md`).
 *
 * A reinterpretation copies a function's graph node by node and replaces what a rule set has an
 * answer for. What is the same under every rule set is written once here: the order the body is
 * read in, the ports and the closure it was handed, a tuple lifting by component, a function value
 * lifting to the lifted function of its graph, a call through a value and a call of a function of
 * the program, one lifted graph per callee, the refusal that stops a walk and says where, and the
 * exit. What a rule set decides is asked of its `WalkHost`: the type `Lift<T>` is, how a constant
 * and a primitive lift, and what a call the rule set has a rule for becomes.
 *
 * `Lift` is the two chains of one value: `chain` is the lifted value (for `vmap` the batch, for
 * `jvp` the copy of the value) and `side` the rule's own second chain (for `jvp` the tangent; none
 * for `vmap`). A host that has no second chain leaves `side` invalid.
 *
 * The forward transform's walk is its own (`jvp.cpp`, `LiftState`) and its capture path
 * (`LiftState::liftedCapturedFunction`, `liftedBindOf`) is kept apart from `liftedClosureCode`
 * here. A forward lift carries a direction half beside every value and every capture, moves the
 * `with` positions, and splits a closure by which half holds it -- shapes one `Lift` with one
 * `side` chain has no place for -- and the forward walk reads them at every node. What the two
 * share is what can be shared without those halves: `WalkState`'s program lookups and its
 * `closureCalleeOnce` cache of a lifted code graph, and the closure rule itself (skeleton 6.1):
 * a closure's code lifts as a graph of its own, its captures lift as the rule set lifts them, and
 * the value a body makes is the lifted code bound to the lifted captures.
 */

#pragma once

#include "camel/graph/graph_view.h"
#include "walk_stop.h"

#include "camel/core/context/context_fwd.h"
#include "camel/core/forward.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/source/ids.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"

#include <iosfwd>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

/// One lifted value: the chain that stands for it and the rule's side of it.
struct Lift {
    camel::runtime::gc_node_ref_t chain = camel::runtime::kInvalidNodeRef;
    camel::runtime::gc_node_ref_t side  = camel::runtime::kInvalidNodeRef;
    /// A lift of a value that does not vary with what the transform spreads over (a constant under
    /// `vmap`): a fine operand, and a wrong answer for the whole function.
    bool constant = false;
    /// `chain` is the source's own value, of the source type, and not a `Lift<T>`: a node the walk
    /// kept as the source wrote it, because nothing of its inputs varies with the batch and the
    /// rule set has no row for its answer (`WalkHost::keepsAsSource`). It reads the same at every
    /// row, and it is not a one-row batch: a node the walk lifts has no way to spread it over the
    /// batch the caller has, so a lifted node that would take it as an operand is refused by name.
    bool unlifted = false;

    bool valid() const { return chain != camel::runtime::kInvalidNodeRef; }
};

/// The key a callee's lift is filed under: the variant of the lift (for `jvp`, the set of the
/// `with` positions that move at the call, `liftSignature`) and the original graph's id. A function
/// lifted in no variant is the variant `0`, the lift every body and every function value shares.
/// The key is text: a lift whose content is more than the code and the variant -- a closure over
/// captured function values, a closure the body computed -- states that content in full beside them
/// (`flattenedClosureKeyOf`, `liftedCapturedFunction`), and two lifts are one graph only when
/// their keys agree item by item. Nothing is hashed to a shorter id.
inline std::string calleeKey(camel::runtime::GraphId callee, uint32_t variant = 0) {
    return "lift|" + std::to_string(variant) + "|" +
           std::to_string(camel::runtime::toValue(callee));
}

/// What the members of one build share: where the graphs are written, the callees already lifted,
/// so a function called twice is one graph, and the ruleset family every question of the walk is
/// filed in.
struct WalkState {
    const camel::core::context::context_ptr_t &context;
    camel::runtime::GraphDraftGroup &group;
    std::ostream &os;
    WalkStop stop;
    /// The program the walk's graphs are written in and resolve their names in: the group's own
    /// program. It is asked for, not kept: the base the group was made over is the function
    /// value's, and the program the graphs belong to is the group's.
    const camel::runtime::Program *program() const { return group.program(); }
    std::unordered_map<std::string, camel::runtime::GraphId> callees;
    std::unordered_map<std::string, camel::core::type::FunctionType *> calleeTypes;
    /// The helper variant graphs this build made, keyed by `(helper, F, T)`: a rule's right side
    /// calls the same helper at several sites, and every call names the one variant.
    std::unordered_map<
        std::string, std::pair<camel::runtime::GraphId, camel::core::type::FunctionType *>>
        helperVariants;
    /// The family the walk asks its questions of, decided once for the whole build
    /// (`reinterp_operator.h#ruleFamilyOfCall`): the type of the rule set value the call carried,
    /// or, for a lift with no rule set value, the registration of the host that made it. It is a
    /// member rather than a parameter of every question so that a walk's whole build reads the same
    /// rules, and so that no host has to name a module to ask one.
    const camel::core::RuleFamily family;

    /// The graph a callee's lift is written in, made once per key: the one already filed when there
    /// is one, else a new member named `<host>_of_<callee>` that is filed before it is written, so
    /// a body that calls itself finds its own graph. `fresh` says the caller has to write it.
    struct LiftedCallee {
        camel::runtime::GraphId member;
        bool fresh;
    };
    LiftedCallee liftedCalleeOnce(
        const std::string &key, std::string_view host, std::string_view callee,
        bool nameComesFromSource) {
        if (const auto known = callees.find(key); known != callees.end()) {
            return {known->second, false};
        }
        const std::string name = std::string(host) + "_of_" + std::string(callee);
        // `<host>_of_<callee>` is both names joined, so it comes from the source only when both
        // do; the walk's caller says so, since it holds the callee graph and this does not.
        const camel::runtime::GraphId member = group.reserve(name, name, nameComesFromSource);
        callees.emplace(key, member);
        return {member, true};
    }
    /// The lifts of a code graph reached through a captured function value. The lift of the same
    /// code reads the function values the code's own captures hold, so two members with one code
    /// graph and different captured function members are two different lifts: the key is the code
    /// and the identity of the function members it carries, not the code's id alone. A member's
    /// own entries are in `callees` and are not shared with these.
    std::unordered_map<std::string, camel::runtime::GraphId> closureCallees;
    LiftedCallee closureCalleeOnce(
        const std::string &key, std::string_view host, std::string_view callee,
        bool nameComesFromSource) {
        if (const auto known = closureCallees.find(key); known != closureCallees.end()) {
            return {known->second, false};
        }
        const std::string name               = std::string(host) + "_of_" + std::string(callee);
        const camel::runtime::GraphId member = group.reserve(name, name, nameComesFromSource);
        closureCallees.emplace(key, member);
        return {member, true};
    }
};

/// Where a walk keeps what it has lifted, node by node: the chain (the copy of the node, or its
/// batch), the node's value half where the walk carries a value as two halves and the copy is the
/// pair, the side (the tangent), and whether the node was copied at all. Every reinterpretation
/// reads and writes the same four columns, so a class of node moved into the walk and a class that
/// is still written in a transform's own function see the same state.
struct WalkStore {
    std::vector<camel::runtime::gc_node_ref_t> chain;
    std::vector<camel::runtime::gc_node_ref_t> half;
    std::vector<camel::runtime::gc_node_ref_t> side;
    std::vector<bool> copied;
    explicit WalkStore(size_t nodes)
        : chain(nodes, camel::runtime::kInvalidNodeRef),
          half(nodes, camel::runtime::kInvalidNodeRef),
          side(nodes, camel::runtime::kInvalidNodeRef), copied(nodes, false) {}
};

class ReinterpWalk;

/// A gate whose order was copied: the gate of `source` that forwards `forwarded` (a node of the
/// lifted graph), with the same waits, context values, control and sync predecessors, in the same
/// kinds it was written in, each read as the copy the store holds. The order is the gate: a wait
/// left behind would stop a statement of the body from running, and one re-added from outside
/// would run a statement where nobody wrote it. The node, or `kInvalidNodeRef` when a predecessor
/// has no copy (the caller refuses the body rather than running it in an order nobody wrote).
template <typename Draft>
camel::runtime::gc_node_ref_t copiedGate(
    const camel::runtime::GCGraph &function, const WalkStore &store, Draft &draft,
    camel::runtime::gc_node_ref_t sourceGate, camel::core::type::Type *gateType,
    camel::runtime::gc_node_ref_t forwarded) {
    namespace rt = camel::runtime;
    using camel::runtime::gc_node_ref_t;
    std::vector<gc_node_ref_t> norm{forwarded};
    std::vector<gc_node_ref_t> with;
    std::vector<gc_node_ref_t> sync;
    const auto copyOne = [&](gc_node_ref_t node, std::vector<gc_node_ref_t> &into) -> bool {
        if (node >= function.nodeCount() || !store.copied[node]) {
            return false;
        }
        into.push_back(store.chain[node]);
        return true;
    };
    // A gate has one data input, the value it forwards; its waits are sync predecessors (graph.h,
    // gateWaitsOf) and are copied as sync below. Copying them into norm as well gave the copied
    // gate two data inputs, which the commit check refuses.
    const gc_node_ref_t forwardedSource = rt::forwardedInputOf(function, sourceGate);
    const bool forwardsThroughNorm      = !function.normInputsOf(sourceGate).empty();
    for (gc_node_ref_t input : function.withInputsOf(sourceGate)) {
        // A gate that hands its value on through a context port has that value in this list
        // already; it is not carried twice.
        if (!forwardsThroughNorm && input == forwardedSource) {
            continue;
        }
        if (!copyOne(input, with)) {
            return rt::kInvalidNodeRef;
        }
    }
    for (const camel::graph::NodeRef pred :
         function.view().predecessors(sourceGate, camel::graph::EdgeKind::Sync)) {
        if (!copyOne(pred, sync)) {
            return rt::kInvalidNodeRef;
        }
    }
    if (norm.size() <= 1 && with.empty() && sync.empty()) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t gate = draft.addGateNode(gateType, draft.allocateRuntimeSlot(gateType));
    draft.setNormInputs(gate, norm);
    if (!with.empty()) {
        draft.setWithInputs(gate, with);
    }
    if (!sync.empty()) {
        draft.setSyncInputs(gate, sync);
    }
    return gate;
}

/// What a host may write into the graph being made: a static value and a call, and the regions and
/// branches of the body. The walk builds through the transaction's own draft and hands hosts this
/// narrow view, so no host names the draft's type.
class WalkDraft {
  public:
    virtual ~WalkDraft() = default;
    /// Writes a constant into the graph being made. `constant` selects the node's runtime flags;
    /// `borrowed` says the value is another holder's (a constant read from the source graph), so a
    /// draft that holds slot counts takes one count of its own for the new slot.
    virtual camel::runtime::gc_node_ref_t staticValue(
        slot_t value, camel::core::type::Type *type, bool constant, bool borrowed = false) = 0;
    virtual camel::runtime::gc_node_ref_t call(
        camel::core::type::Type *result, std::span<const camel::runtime::gc_node_ref_t> arguments,
        std::span<const camel::runtime::gc_node_ref_t> with) = 0;

    /// A read of member `place` (a tuple index, or the field at that place of a struct) of a value
    /// of `type`, answering the member's type. The node is written with no input; the caller sets
    /// the value it reads with `setNormInputs`. The member is the one `tree.h` defines, so a host
    /// that takes a structure apart names neither representation.
    virtual camel::runtime::gc_node_ref_t
    memberRead(camel::core::type::Type *type, size_t place) = 0;
    /// A value of `type` built from `members`, one per child in declaration order: the tuple of the
    /// tuples chosen for its members, or the struct of the fields chosen for its own.
    virtual camel::runtime::gc_node_ref_t construct(
        camel::core::type::Type *type, std::span<const camel::runtime::gc_node_ref_t> members) = 0;

    /// The copy's region of every region of the body, and one branch begun per `Pick` in it, made
    /// before the walk reaches a node. An arm is a region of the same graph and a walk copies node
    /// by node, so the arms are reached through the region table rather than through an edge; which
    /// region of the copy is which arm, and which branch is which `Pick`, is `branch_walk.h`.
    virtual void copyRegions(
        const camel::runtime::GCGraph &source, std::vector<uint32_t> &lifted) = 0;
    /// The region of the copy a node of the body is written into: the region the node came from.
    virtual void writeIn(uint32_t region) = 0;
    /// What the arm whose region is `arm` of the branch `pick` yields.
    virtual void setArmResult(
        camel::runtime::gc_node_ref_t pick, uint32_t arm, camel::runtime::gc_node_ref_t result) = 0;
    /// Closes the branch `pick` on the type its arms write and the value that chooses the arm, and
    /// answers the branch's value. A branch is closed once (`camel/runtime/branch_draft.h`).
    virtual camel::runtime::gc_node_ref_t closeBranch(
        camel::runtime::gc_node_ref_t pick, camel::core::type::Type *valueType,
        camel::runtime::gc_node_ref_t condition) = 0;
    /// Ends the branch `pick`: the host made that branch's value another way, so the branch this
    /// walk began for it is ended as discarded and no other branch is touched. A walk reaches the
    /// other branches of the same body after this one, and their handles must survive for them to
    /// be closed; the whole-draft case is the next port, not this one.
    virtual void discardBranch(camel::runtime::gc_node_ref_t pick) = 0;
    /// Ends every branch the draft holds that is neither closed nor given up: the draft is being
    /// thrown away, so each branch is ended as discarded rather than left open for the encoder to
    /// refuse.
    virtual void discardBranches() = 0;

    /// The regions and the repetition a host writes when it lifts a loop as a repetition of its
    /// own: an EACH node, the round's regions, the port a round's element is read through and the
    /// port the round number is counted in. A host that turns a LOOP into an EACH makes the EACH
    /// itself; the walk writes the body's nodes into the regions the host names (`redirectRegion`).
    virtual camel::runtime::gc_node_ref_t
    addEach(const camel::runtime::GCEachBody &body, camel::core::type::Type *type) = 0;
    virtual uint32_t addRegion(
        camel::runtime::GCRegionKind kind, uint32_t parent, camel::runtime::gc_node_ref_t owner,
        uint32_t index) = 0;
    virtual void
    setRegionOwner(uint32_t region, camel::runtime::gc_node_ref_t owner, uint32_t index) = 0;
    virtual void setRegionResult(uint32_t region, camel::runtime::gc_node_ref_t result)  = 0;
    virtual void
    setRegionPorts(uint32_t region, std::span<const camel::runtime::gc_node_ref_t> ports) = 0;
    virtual void
    setRegionParams(uint32_t region, const camel::core::type::FunctionType *params) = 0;
    /// Retires a region the walk copied and the host did not use: its nodes stand in the region
    /// that held it, and the region is no longer a region of the graph.
    virtual void retireRegion(uint32_t region) = 0;
    /// A port node written in `region`: the element a repetition's round reads, or the slot its
    /// round number is counted in.
    virtual camel::runtime::gc_node_ref_t
    addPortIn(uint32_t region, camel::core::type::Type *type)                       = 0;
    virtual void setNodeRegion(camel::runtime::gc_node_ref_t node, uint32_t region) = 0;
    virtual void setNormInputs(
        camel::runtime::gc_node_ref_t node,
        std::span<const camel::runtime::gc_node_ref_t> inputs) = 0;
    virtual void setWithInputs(
        camel::runtime::gc_node_ref_t node,
        std::span<const camel::runtime::gc_node_ref_t> inputs) = 0;
    /// Re-points the inputs `from` of every node `region` holds to `to`: a repetition whose rounds'
    /// condition and body are two regions reads one round's element through one port in the source,
    /// and the lifted copy has a port per region.
    virtual void repointInputsIn(
        uint32_t region, camel::runtime::gc_node_ref_t from, camel::runtime::gc_node_ref_t to) = 0;
    /// An operator node written into the current insert region, at `type` and `uri`: a primitive a
    /// host writes itself, which the rule set is not asked about. `dataIndex` and `signature` are
    /// the source node's own, so a copy of it reads as the source's did.
    virtual camel::runtime::gc_node_ref_t primitive(
        camel::core::type::Type *type, std::string_view uri,
        camel::runtime::gc_slot_idx_t dataIndex = 0,
        camel::core::type::TypeId signature     = camel::core::type::kNoTypeId) = 0;
    /// A direct call of `callee` in the lifted graph, with the arguments given: the callee named
    /// as static code, as the walk keeps a call nothing of whose inputs varies with the batch.
    virtual camel::runtime::gc_node_ref_t directCall(
        camel::runtime::GraphId callee, camel::core::type::Type *type,
        std::span<const camel::runtime::gc_node_ref_t> arguments,
        std::span<const camel::runtime::gc_node_ref_t> with) = 0;
};

/// What a rule set answers to the walk.
class WalkHost {
  public:
    virtual ~WalkHost() = default;

    /// The name the readings carry (`vmap`).
    virtual const char *name() const = 0;
    /// `Lift<T>` of a value's type: the type of its chain.
    virtual camel::core::type::Type *liftedType(camel::core::type::Type *type) = 0;
    /// The lifted signature of a function of the program, or nullptr when it has none.
    virtual camel::core::type::FunctionType *
    liftedSignature(camel::core::type::FunctionType *function) = 0;
    /// The operator that lifts a function value at run time -- the transform applied to the value
    /// itself, answering its lifted form -- or nullptr for a host that has no such operator. A host
    /// that answers one lets a call through a function value the body computes (a value held as the
    /// source wrote it, with arguments the walk lifts) be lifted: the batched graph applies the
    /// operator to the value and calls its answer. That is the shape `jvp` writes where the code of
    /// a callee value is the answer of another graph (`JvpLift::liftCall`: `transforms:jvp` on the
    /// closure value, then a call through the answer), and the one place the walk writes it.
    virtual const char *valueLiftOperator() const { return nullptr; }
    /// A constant of a type the walk does not lift itself (neither a function nor a tuple).
    virtual bool liftConstant(
        ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, camel::core::type::Type *type,
        slot_t value, Lift &out, std::string &why) = 0;
    /// A primitive: an operator node. False with the walk's stop filled when the rule set has no
    /// answer for it.
    virtual bool
    liftPrimitive(ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, Lift &out) = 0;
    /// A call of a function of the program by name, asked of the rule set first: `handled` is
    /// whether the rule set had a rule for it. Not handled, the walk lifts the callee.
    virtual bool liftCallByRule(
        ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, const std::string &name, Lift &out,
        bool &handled) = 0;
    /// Whether a node answering a value of this type is kept as the source wrote it when nothing
    /// of its inputs varies with what the transform spreads over: the rule set has no row for its
    /// answer, and the body that would answer it is not entered. `vmap` answers yes for a function
    /// value -- the batch spreads over no function, and the lifted code of a function the source
    /// computes is not something the rule set can answer for. A host that answers no lifts every
    /// node the way it always lifted it.
    virtual bool keepsAsSource(camel::core::type::Type *answer) {
        (void)answer;
        return false;
    }
    /// Whether `lift` may stand as the answer of the function: false, with the stop filled, for a
    /// lift that does not carry what the caller spreads.
    virtual bool
    acceptsAnswer(ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, const Lift &lift) = 0;
    /// A branch of the body, `Pick`: handled, `out` is the lift of the value the branch yields and
    /// the walk goes on. Not handled -- what the default here answers -- the walk stops with
    /// "the elementwise tier lifts straight-line bodies", the reading a host that takes no branch
    /// has always given. A host that takes branches names its own refusals, so that a branch it
    /// will not take keeps whatever cause it read.
    virtual bool liftBranch(ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, Lift &out) {
        (void)walk;
        (void)node;
        (void)out;
        return false;
    }
    /// A branch that was taken, closed once its arms have yielded: `arms` are the regions of the
    /// copy that are the branch's arms, in arm order, and each already holds what it yields;
    /// `condition` names the source's `Pick` first normal input -- the copy's is `walk.lifted
    /// (condition)`; `out` is what `liftBranch` answered, kept here so a host that wants to say
    /// more about the value can.
    ///
    /// The answer is whether the host made the branch's value itself, and the three things a host
    /// can say are said with the two answers and the walk's stop: `false` with `out` set is the
    /// branch as the body wrote it -- what the default here answers, a `Pick` closed on
    /// `liftedType` of the value the source branch yields, refused by name when the condition
    /// itself carries the batch (choosing an arm once for the whole body is not the answer, and a
    /// per-element choice is not a branch this tier can write); `false` with a stop recorded and no
    /// value in `out` is "this host cannot close this branch", stopped by the reason it gave, which
    /// the walk does not overwrite; `true` is a host whose value is not a branch: the walk drops
    /// the branch it began and takes `out` as the answer, so the value must be in `out` when true
    /// is answered, and a host that answers true without a value stops the walk with "a branch".
    virtual bool closeBranch(
        ReinterpWalk &walk, camel::runtime::gc_node_ref_t node,
        camel::runtime::gc_node_ref_t condition, std::span<const uint32_t> arms, Lift &out);
    /// A node the host lifts its own way, before the walk's reading of it: the LOOP the host lifts
    /// into an EACH, and the nodes of that loop the lifted repetition has no node for (the state it
    /// carried, the append that grew it, the branch that kept a round). Handled: `dropped` says the
    /// node has no place in the lifted graph and `out` is the lift of the node otherwise. False:
    /// the walk's own reading of the node.
    virtual bool
    liftNode(ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, Lift &out, bool &dropped) {
        (void)walk;
        (void)node;
        (void)out;
        (void)dropped;
        return false;
    }
    /// A region port the host lifts its own way: a repetition's element port and the state port a
    /// LOOP carries. Handled: `dropped` says the port has no place in the lifted graph and `out` is
    /// the lift of the port otherwise. False: the walk's own reading of a port.
    virtual bool liftRegionPort(
        ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, Lift &out, bool &dropped) {
        (void)walk;
        (void)node;
        (void)out;
        (void)dropped;
        return false;
    }
    /// Judges the repetitions of the body and makes the lifted repetitions of the ones it takes,
    /// after the walk copied the body's regions and before a node is lifted. False, with the stop
    /// recorded, when a repetition is refused. The default takes none: the walk's own reading of a
    /// loop is its refusal.
    virtual bool prepareRepetitions(ReinterpWalk &walk, std::vector<uint32_t> &liftedRegion) {
        (void)walk;
        (void)liftedRegion;
        return true;
    }
    /// Reads a callee the walk is about to lift by its code, before its body is lifted: `graph`
    /// and `program` are, in place, the graph to lift and the program it names its graphs in.
    /// `vmap` rewrites a callee's loops into repetitions here, the way it does the body's, so a
    /// `flatten` inside a lifted body is judged and lifted as the body itself is. False, with the
    /// stop recorded, when the callee cannot be lifted: the caller keeps the stop.
    virtual bool
    calleeToLift(const camel::runtime::GCGraph *&graph, const camel::runtime::Program *&program) {
        (void)graph;
        (void)program;
        return true;
    }
    /// The reading printed when a member is written, after its walk.
    virtual void readMember(
        ReinterpWalk &walk, camel::runtime::GraphId member,
        camel::core::type::FunctionType *signature, size_t copied, size_t seen) = 0;
    /// The reading printed when a walk stops.
    virtual void readStop(ReinterpWalk &walk) = 0;
};

/// The walk of one member: `source` lifted into `member`, whose signature is `signature`.
/// `program` is the program the body's callees and function values are read from; a body a
/// transform made at run time names its graphs in the program that transform built, not in the
/// program the walk started in, so a walk of its code carries that program. Null is the build's
/// own (`WalkState::program()`).
class ReinterpWalk {
  public:
    ReinterpWalk(
        WalkState &state, WalkHost &host, const camel::runtime::GCGraph &source,
        camel::runtime::GraphId member, camel::core::type::FunctionType *signature,
        const ::Tuple *captured, const camel::runtime::Program *program = nullptr,
        bool capturePorts = false);

    /// False, with `state().stop` filled, when the walk stops.
    bool run();

    WalkState &state() { return state_; }
    const camel::runtime::GCGraph &source() const { return source_; }
    /// The source program the body's callees and function values are read from.
    const camel::runtime::Program *program() const { return program_; }
    /// The lifted signature the walk writes the member with: its normal ports are the rows the
    /// body's parameters are, so the first array port is the batch a repetition takes its rows
    /// from.
    camel::core::type::FunctionType *signature() const { return signature_; }
    /// The draft of the member being written; valid during `run`.
    WalkDraft &draft() { return *draft_; }
    const Lift &lifted(camel::runtime::gc_node_ref_t node) const { return lift_[node]; }
    bool hasLift(camel::runtime::gc_node_ref_t node) const {
        return node < lift_.size() && lift_[node].valid();
    }
    /// The region of the copy a region of the body is written into. A host that lifts a loop as a
    /// repetition of its own redirects that loop's regions to the regions of the repetition.
    uint32_t liftedRegionOf(uint32_t sourceRegion) const {
        return liftedRegion_ != nullptr && sourceRegion < liftedRegion_->size()
                   ? (*liftedRegion_)[sourceRegion]
                   : 0;
    }
    void redirectRegion(uint32_t sourceRegion, uint32_t region) {
        if (liftedRegion_ != nullptr && sourceRegion < liftedRegion_->size()) {
            (*liftedRegion_)[sourceRegion] = region;
        }
    }
    /// The ports the walk made for the lifted signature: the normal ones and the `with` ones, in
    /// the order the signature states them. A host that needs the batch's length as a value reads
    /// it off the first of these that holds a batch.
    const std::vector<camel::runtime::gc_node_ref_t> &liftedParameters() const {
        return liftedParameters_;
    }
    const std::vector<camel::runtime::gc_node_ref_t> &liftedWithParameters() const {
        return liftedWithParameters_;
    }
    /// Records where the walk stopped.
    void stopAt(
        camel::runtime::gc_node_ref_t node, std::string construct, std::string uri,
        std::string why);

    /// The lifted graph of a function of the program, made once per (graph, captured values): the
    /// callee table every member shares. A graph that captured nothing is one lifted graph.
    /// `program` is the program the lifted body's own callees and function values are read from
    /// (null: this walk's).
    std::optional<camel::runtime::GraphId> liftedFunction(
        const camel::runtime::GCGraph &graph, camel::runtime::GraphId graphId,
        const ::Tuple *captured, camel::core::type::FunctionType *&signature, std::string &why,
        const camel::runtime::Program *program = nullptr);

    /// The lifted graph of a closure's code graph the body made (a `Bind` node, skeleton 6.1): the
    /// code lifted, its capture ports the lifted closure's, one member per code graph whose lifted
    /// captures the caller binds (`addBindNode`). `program` is the program the code graph is read
    /// from (null: this walk's). The forward transform reads the same rule in its own walk
    /// (`jvp.cpp#liftedCapturedFunction`); the file comment says why the two are apart.
    std::optional<camel::runtime::GraphId> liftedClosureCode(
        const camel::runtime::GCGraph &code, camel::runtime::GraphId codeId,
        camel::core::type::FunctionType *&signature, std::string &why,
        const camel::runtime::Program *program = nullptr);

  private:
    struct Impl;
    WalkState &state_;
    WalkHost &host_;
    const camel::runtime::GCGraph &source_;
    camel::runtime::GraphId member_;
    camel::core::type::FunctionType *signature_;
    const ::Tuple *captured_;
    /// The program this walk's body is read from: the build's, or the program a captured function
    /// value names when its code is lifted (see the constructor).
    // program-holder-exempt: kept-by-another-root -- the build's program is rooted for the run;
    // a captured value's program is held by the value whose code is lifted.
    const camel::runtime::Program *program_;
    /// The source is a closure's code graph: its capture ports are lifted as the lifted closure's
    /// ports, typed by the lift, instead of being read as constants of the closure a value carries.
    bool capturePorts_;
    std::vector<Lift> lift_;
    // the copy's region of every source region, set by `run` before the nodes are lifted
    std::vector<uint32_t> *liftedRegion_ = nullptr;
    // the draft of the member, set by `run`
    std::unique_ptr<WalkDraft> draft_;
    // the ports of the lifted signature, set by `run` before the regions are copied
    std::vector<camel::runtime::gc_node_ref_t> liftedParameters_;
    std::vector<camel::runtime::gc_node_ref_t> liftedWithParameters_;
};

inline bool WalkHost::closeBranch(
    ReinterpWalk &walk, camel::runtime::gc_node_ref_t node,
    camel::runtime::gc_node_ref_t condition, std::span<const uint32_t> arms, Lift &out) {
    (void)arms;
    // `condition` names the source's node; the copy's is its lift, and a branch wired to the
    // source's number is a node wired to whatever the copy happens to hold there -- itself, for one.
    const Lift &liftedCondition = walk.lifted(condition);
    if (!liftedCondition.valid()) {
        walk.stopAt(node, "a branch", "", "the value that chooses an arm was not lifted");
        return false;
    }
    // A condition that varies with the batch and whose lifted type is no longer its own has picked
    // up the batch: choosing an arm once for the whole body would answer the first element's arm
    // for all of them -- a value that looks like an answer and is not one. What that needs is an
    // elementwise choice of the two arms, which is not a branch and which this tier has no node
    // for; a host whose condition does carry the batch answers `closeBranch` itself and builds it.
    // A condition that does not vary with the batch (a literal, a captured value) reads the same at
    // every row, and the branch is the branch the body wrote.
    const camel::runtime::GCNode *choose = walk.source().node(condition);
    camel::core::type::Type *conditionType = choose != nullptr ? choose->dataType() : nullptr;
    camel::core::type::Type *liftedConditionType =
        conditionType != nullptr ? liftedType(conditionType) : nullptr;
    if (!liftedCondition.constant && conditionType != nullptr &&
        liftedConditionType != nullptr && liftedConditionType != conditionType) {
        walk.stopAt(
            node, "a branch", "",
            "the value that chooses an arm carries the batch, and choosing an arm per element is "
            "an elementwise selection this tier does not build");
        return false;
    }
    // A condition that does not vary with the batch reads the same at every row, so the branch is
    // the branch the body wrote -- and what it selects on is the value, not the batch of one row a
    // lifting rule set makes of a constant. The copy holds the batch; the selector is the constant
    // as the body wrote it.
    camel::runtime::gc_node_ref_t selector = liftedCondition.chain;
    if (conditionType != nullptr && liftedConditionType != nullptr &&
        liftedConditionType != conditionType) {
        const std::optional<slot_t> value =
            walk.source().view().constantOf(condition);
        if (!value.has_value()) {
            walk.stopAt(
                node, "a branch", "",
                "the value that chooses an arm is not readable as one value");
            return false;
        }
        selector = walk.draft().staticValue(*value, conditionType, true, true);
        if (selector == camel::runtime::kInvalidNodeRef) {
            walk.stopAt(
                node, "a branch", "",
                "the value that chooses an arm does not survive as a value of its own");
            return false;
        }
    }
    // The branch as the body wrote it: closed on the type the walk gives a value of the branch's
    // own type, which is the batch under a rule set that lifts by batch.
    const camel::runtime::GCNode *branch = walk.source().node(node);
    camel::core::type::Type *valueType =
        branch != nullptr ? liftedType(branch->dataType()) : nullptr;
    if (valueType == nullptr) {
        walk.stopAt(
            node, "a branch", "",
            "the rule set has no lifted type for the value the branch yields");
        return false;
    }
    out.chain = walk.draft().closeBranch(node, valueType, selector);
    return false;
}

} // namespace camel::transforms
