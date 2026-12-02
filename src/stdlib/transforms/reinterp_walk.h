// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The walk every `reinterp<H>` shares (design 4.1, `docs/design/program-transforms/README.cn.md`).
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
 */

#pragma once

#include "graph/graph_view.h"

#include "camel/core/context/context.h"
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

    bool valid() const { return chain != camel::runtime::kInvalidNodeRef; }
};

/// Where and why a walk stopped, and what the rule set was asked up to there.
struct WalkStop {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    std::string uri;
    std::string why;
    std::string construct;
    size_t asked = 0;
    size_t found = 0;
};

/// The key a callee's lift is filed under: the original graph's id and the variant of the lift
/// (for `jvp`, the set of the `with` positions that move at the call, `liftSignature`). A function
/// lifted in no variant is the variant `0`, the lift every body and every function value shares.
inline uint64_t calleeKey(camel::runtime::GraphId callee, uint32_t variant = 0) {
    return static_cast<uint64_t>(variant) << 32 | camel::runtime::toValue(callee);
}

/// What the members of one build share: where the graphs are written and the callees already
/// lifted, so a function called twice is one graph.
struct WalkState {
    const camel::core::context::context_ptr_t &context;
    const camel::runtime::Program *program;
    camel::runtime::GraphDraftGroup &group;
    std::ostream &os;
    WalkStop stop;
    std::unordered_map<uint64_t, camel::runtime::GraphId> callees;
    std::unordered_map<uint64_t, camel::core::type::FunctionType *> calleeTypes;

    /// The graph a callee's lift is written in, made once per key: the one already filed when there
    /// is one, else a new member named `<host>_of_<callee>` that is filed before it is written, so
    /// a body that calls itself finds its own graph. `fresh` says the caller has to write it.
    struct LiftedCallee {
        camel::runtime::GraphId member;
        bool fresh;
    };
    LiftedCallee liftedCalleeOnce(uint64_t key, std::string_view host, std::string_view callee) {
        if (const auto known = callees.find(key); known != callees.end()) {
            return {known->second, false};
        }
        const std::string name               = std::string(host) + "_of_" + std::string(callee);
        const camel::runtime::GraphId member = group.reserve(name, name);
        callees.emplace(key, member);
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
    std::vector<gc_node_ref_t> ctrl;
    std::vector<gc_node_ref_t> sync;
    const auto copyOne = [&](gc_node_ref_t node, std::vector<gc_node_ref_t> &into) -> bool {
        if (node >= function.nodeCount() || !store.copied[node]) {
            return false;
        }
        into.push_back(store.chain[node]);
        return true;
    };
    for (gc_node_ref_t wait : rt::gateWaitsOf(function, sourceGate)) {
        if (!copyOne(wait, norm)) {
            return rt::kInvalidNodeRef;
        }
    }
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
    for (gc_node_ref_t input : function.ctrlInputsOf(sourceGate)) {
        if (!copyOne(input, ctrl)) {
            return rt::kInvalidNodeRef;
        }
    }
    for (const camel::graph::NodeRef pred :
         function.view().predecessors(sourceGate, camel::graph::EdgeKind::Sync)) {
        if (!copyOne(pred, sync)) {
            return rt::kInvalidNodeRef;
        }
    }
    if (norm.size() <= 1 && with.empty() && ctrl.empty() && sync.empty()) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t gate = draft.addGateNode(gateType, draft.allocateRuntimeSlot(gateType));
    draft.setNormInputs(gate, norm);
    if (!with.empty()) {
        draft.setWithInputs(gate, with);
    }
    if (!ctrl.empty()) {
        draft.setCtrlInputs(gate, ctrl);
    }
    if (!sync.empty()) {
        draft.setSyncInputs(gate, sync);
    }
    return gate;
}

/// What a host may write into the graph being made: a static value and a call. The walk builds
/// through the transaction's own draft and hands hosts this narrow view, so no host names the
/// draft's type.
class WalkDraft {
  public:
    virtual ~WalkDraft() = default;
    virtual camel::runtime::gc_node_ref_t
    staticValue(slot_t value, camel::core::type::Type *type, bool constant) = 0;
    virtual camel::runtime::gc_node_ref_t call(
        camel::core::type::Type *result, std::span<const camel::runtime::gc_node_ref_t> arguments,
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
    /// Whether `lift` may stand as the answer of the function: false, with the stop filled, for a
    /// lift that does not carry what the caller spreads.
    virtual bool
    acceptsAnswer(ReinterpWalk &walk, camel::runtime::gc_node_ref_t node, const Lift &lift) = 0;
    /// The reading printed when a member is written, after its walk.
    virtual void readMember(
        ReinterpWalk &walk, camel::runtime::GraphId member,
        camel::core::type::FunctionType *signature, size_t copied, size_t seen) = 0;
    /// The reading printed when a walk stops.
    virtual void readStop(ReinterpWalk &walk) = 0;
};

/// The walk of one member: `source` lifted into `member`, whose signature is `signature`.
class ReinterpWalk {
  public:
    ReinterpWalk(
        WalkState &state, WalkHost &host, const camel::runtime::GCGraph &source,
        camel::runtime::GraphId member, camel::core::type::FunctionType *signature,
        const ::Tuple *captured);

    /// False, with `state().stop` filled, when the walk stops.
    bool run();

    WalkState &state() { return state_; }
    const camel::runtime::GCGraph &source() const { return source_; }
    /// The draft of the member being written; valid during `run`.
    WalkDraft &draft() { return *draft_; }
    const Lift &lifted(camel::runtime::gc_node_ref_t node) const { return lift_[node]; }
    bool hasLift(camel::runtime::gc_node_ref_t node) const {
        return node < lift_.size() && lift_[node].valid();
    }
    /// Records where the walk stopped.
    void stopAt(
        camel::runtime::gc_node_ref_t node, std::string construct, std::string uri,
        std::string why);

    /// The lifted graph of a function of the program, made once per (graph, captured values): the
    /// callee table every member shares. A graph that captured nothing is one lifted graph.
    std::optional<camel::runtime::GraphId> liftedFunction(
        const camel::runtime::GCGraph &graph, camel::runtime::GraphId graphId,
        const ::Tuple *captured, camel::core::type::FunctionType *&signature, std::string &why);

  private:
    struct Impl;
    WalkState &state_;
    WalkHost &host_;
    const camel::runtime::GCGraph &source_;
    camel::runtime::GraphId member_;
    camel::core::type::FunctionType *signature_;
    const ::Tuple *captured_;
    std::vector<Lift> lift_;
    // the draft of the member, set by `run`
    std::unique_ptr<WalkDraft> draft_;
};

} // namespace camel::transforms
