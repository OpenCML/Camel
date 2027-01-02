// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One member's walk, as the node families see it (`transpose/members/<kind>.cpp`): the walk's own
 * tables and facts, handed over **by reference**, and the names it writes its steps with.
 *
 * Why this exists as a struct and not as a wider function. `buildTransposeMember` is one function
 * of ~3200 lines whose body is one `switch (nodeCase)`; each arm of it is a node family's own
 * answer, and every arm reads the same twenty names -- the cotangent table, the forward table, the
 * refusal seam, the aggregate join. Read in one place, the arms' shared steps are invisible: a
 * reader comparing two families compares two stretches of one scroll. Moved into a file each, the
 * same steps stand side by side, and the *repetition across families* is what a reader can see.
 *
 * So the struct is a seam, not a design. It owns nothing: every table and every mutable fact is a
 * reference to the local `buildTransposeMember` already has, because those locals are the walk's
 * and their lifetimes are its (`cotangent` and `hasCotangent` are sized by the graph being read,
 * and the facts are what the epilogue reads when the walk is over). Making them members would move
 * the walk's memory without moving its meaning. The one thing this header does *not* do is decide
 * what a step means: the rules stay on their declarations in `transpose/walk.h` and are applied in
 * `transpose/walkmachinery.cpp`; what a family file spells is the same call the arm spelled before,
 * moved and not rewritten.
 *
 * This step deletes nothing. Each family file holds the arm's lines as they were -- the same
 * comments, the same order, the same refusals -- and the duplicates it makes visible are for the
 * step after this one. `nodeX` answers `false` exactly where the arm answered `false` (the walk
 * failed), and `true` where the arm fell out of its `break` (the walk goes on).
 */

#pragma once

#include "walk.h"

// What a family file may name: the arms were written inside `transpose/walk.cpp`, whose include
// list is this one. A family told a shorter list would be a different program.
#include "../reverse_loop.h"
#include "camel/core/derivative.h"
#include "camel/core/forward.h"
#include "camel/core/loop_kind.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/branch_draft.h"
#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"
#include "jvp.h"
#include "lift.h"
#include "node_order.h"
#include "rule_expand.h"
#include "split.h"
#include "transpose/cotangent.h"
#include "transpose/rules.h"
#include "transpose/signature.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::transforms {

/// The node family at `ref`, as `buildTransposeMember`'s walk loop hands it over: everything the
/// arm read from the walk's scope, bound by reference, plus the spellings the arm already used.
///
/// A family file is `MemberWalk::nodeX(ref, node)`: unqualified names inside it (`cotangent`,
/// `addCotangent`, `refuse`, `result`) resolve to the members below, which is why the arm's text
/// moved without an edit. `node` is the node at `ref` (`function->node(ref)`, already read by the
/// loop), and `nodeCase` is passed to the one entry that reads which of two labels it is.
struct MemberWalk {
    // ---- the walk's own bindings, by reference: the locals `buildTransposeMember` already has
    // ----
    WalkContext &walkCtx;
    TransposeState &state;
    /// The group every member of this transpose is built into (`state.group`).
    camel::runtime::GraphDraftGroup &group;
    camel::runtime::GCGraph *function;
    std::ostream &os;
    /// The places this member answers for, as the call site wrote them (empty for the whole
    /// signature).
    const std::vector<bool> &participates;
    /// Whether a cotangent on `target` reaches a parameter at all: the `Oper` arm asks this of
    /// each input before it asks for that input's cotangent (the reading `walk.cpp` already keeps
    /// for the top of the graph).
    const std::function<bool(gc_node_ref_t)> &reachesAParticipant;
    /// The graph the member is being written into (`group.transaction(member).edit()`).
    camel::runtime::GraphDraft &draft;

    // ---- the tables, by reference (their length is a fact about the graph being read) ----
    std::vector<gc_node_ref_t> &cotangent;
    std::vector<bool> &hasCotangent;
    std::vector<gc_node_ref_t> &constantOf;
    std::vector<gc_node_ref_t> &forwardOf;
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> &memberCotangents;
    /// The `int[]` of extents the step under way hands its law, when the law asks for one: set by
    /// the `Oper` arm for the duration of its answer and cleared after it.
    gc_node_ref_t &extentsValue;
    const std::vector<size_t> &portParameter;
    const std::vector<gc_node_ref_t> &walkOrder;
    /// This graph's own capture ports, in slot order (`function->closureNodes()`).
    std::vector<gc_node_ref_t> &closurePorts;
    /// The stops of the walk this member runs in, with the answer table and join type of the
    /// branch that walk is reversing (`ArmLevel`): one value, so a table and the stops it indexes
    /// come from the same level.
    const ArmLevel &level;
    /// Values an arm let escape, waiting for the loop's own walk to carry them home.
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> &pendingHome;
    /// The escapes a loop body caught, per value: the channel a cotangent outside the body's own
    /// region leaves by.
    std::unordered_map<gc_node_ref_t, Escape> &escapes;

    // ---- facts about the member, read and not written ----
    const bool carriesClosure;
    const bool bundlesResiduals;
    const size_t nodeCount;
    const size_t paramCount;

    // ---- facts the walk accumulates, written by the arms ----
    gc_node_ref_t &result;
    /// Whether every arm of the branch under way could place its cotangents: `Pick` owns it.
    bool &complete;
    /// Whether a cotangent on a value outside a loop body's region may leave through the capture
    /// channel: on while a `Loop` body runs, off for a branch arm.
    bool &allowEscapes;
    bool &armsOk;
    /// Whether the last `forward` attempt stopped at a node kind it cannot copy: `Call`/`Func`
    /// reads it to tell a value computed by the body from a value the call owes.
    bool &stoppedAtARegion;
    gc_node_ref_t &lastValueCall;

    // ---- the seams the walk owns and the arms call (the prologue's own lambdas) ----
    std::function<gc_node_ref_t(gc_node_ref_t)> &forward;
    const std::function<std::vector<gc_node_ref_t>(
        uint32_t, const std::vector<ArmSeed> &, const ArmLevel &)> &runSeeded;
    const std::function<std::optional<size_t>(gc_node_ref_t)> &parameterOwnValue;
    const std::function<bool(gc_node_ref_t)> &askForParameterValue;
    /// The parameters whose own values a value the call site stands on is computed from
    /// (`askForParametersBehind` in `transpose/walk.cpp`): asking for each of them lets the probe
    /// hand the member a capture port, so a call site whose argument is a value computed from
    /// parameters asks for the same ports the straight-line body asks for.
    std::function<bool(gc_node_ref_t)> askBehind;
    const std::function<gc_node_ref_t(size_t)> &shapeWitnessOfParameter;
    std::function<gc_node_ref_t(gc_node_ref_t)> &knownValue;
    /// A branch met inside a region, reversed by the one place that reverses a branch.
    const std::function<gc_node_ref_t(gc_node_ref_t, gc_node_ref_t, const ArmLevel &)>
        &transposeBranchInRegion;
    /// Where an answer built inside an arm is delivered. Empty at the top of the graph, where an
    /// answer is the walk's own cotangent; inside an arm it is the arm's delivery, so the values a
    /// loop answers for -- the values its states start from and the values it read outside its
    /// body -- take the path any other cotangent of that arm takes.
    std::function<void(gc_node_ref_t, gc_node_ref_t)> answerCotangent;
    /// Where an arm's cotangents go: the arm's own delivery, so a cotangent that lands outside the
    /// arm's region takes the stop and escape channels. Empty at the top of the graph, where the
    /// table `addCotangentTo` fills is the delivery.
    std::function<void(gc_node_ref_t, gc_node_ref_t)> addCotangentInto;

    // ---- the spellings every arm already called, one line each ----
    // Each is the body the prologue writes for the same name (`transpose/walk.cpp`), kept here so a
    // family file's call sites read exactly as they read inside the walk. The rule behind each is
    // on its declaration in `transpose/walk.h`.

    void refuse(TransposeRefusalCause cause, std::optional<size_t> param = std::nullopt) {
        refuseMember(walkCtx, cause, param);
    }

    void noteUnstatedParameter(size_t param) { noteUnstatedParameterOf(walkCtx, param); }

    bool participatesOf(size_t at) { return participatesInTheAnswer(walkCtx, at); }

    gc_node_ref_t
    aggregateOf(camel::core::type::Type *aggregateType, const std::vector<gc_node_ref_t> &parts) {
        return aggregateOfMembers(walkCtx, aggregateType, parts);
    }

    gc_node_ref_t
    accumulate(camel::core::type::Type *space, gc_node_ref_t into, gc_node_ref_t node) {
        return sumOfCotangents(walkCtx, space, into, node);
    }

    gc_node_ref_t
    zeroOfType(const camel::core::type::Type *primal, camel::core::type::Type *tangentType) {
        return zeroOfCotangentType(walkCtx, primal, tangentType);
    }

    gc_node_ref_t zeroOf(gc_node_ref_t valueRef) { return zeroOfValue(walkCtx, valueRef); }

    camel::core::type::Type *cotangentSpaceOf(const camel::core::type::Type *type) {
        return cotangentSpaceOfType(walkCtx, type);
    }

    camel::core::type::Type *cotangentTypeOf(gc_node_ref_t ref) {
        return cotangentTypeOfValue(walkCtx, ref);
    }

    std::pair<gc_node_ref_t, camel::core::type::Type *> tupleOf(
        const std::vector<gc_node_ref_t> &parts,
        const std::vector<camel::core::type::Type *> &partTypes) {
        return tupleOfValues(walkCtx, parts, partTypes);
    }

    bool isConstant(gc_node_ref_t ref) { return isConstantNode(walkCtx, ref); }

    gc_node_ref_t constantValue(gc_node_ref_t ref) { return constantValueOf(walkCtx, ref); }

    size_t aggregateSlots(gc_node_ref_t ref) { return aggregateSlotCount(walkCtx, ref); }

    bool hasTangentSpace(gc_node_ref_t ref) { return holdsACotangent(walkCtx, ref); }

    void noteZero(gc_node_ref_t target, gc_node_ref_t from) {
        noteZeroContribution(walkCtx, target, from);
    }

    bool wantsCotangent(gc_node_ref_t target) { return wantsCotangentAt(walkCtx, target); }

    void addCotangent(gc_node_ref_t ref, gc_node_ref_t node) {
        if (addCotangentInto) {
            addCotangentInto(ref, node);
            return;
        }
        addCotangentTo(walkCtx, ref, node);
    }

    bool askForParametersBehind(gc_node_ref_t value) {
        return askBehind ? askBehind(value) : askForParameterValue(value);
    }

    void addAnswer(gc_node_ref_t ref, gc_node_ref_t node) {
        if (answerCotangent) {
            answerCotangent(ref, node);
            return;
        }
        addCotangentTo(walkCtx, ref, node);
    }

    void noteRule(const std::string &name, std::string_view uri) {
        noteRuleUsed(walkCtx, name, uri);
    }

    gc_node_ref_t ruleCotangent(
        const std::string &ruleName, std::span<const gc_node_ref_t> inputs, size_t position,
        gc_node_ref_t ct, camel::core::type::Type *ctType, std::string &why, bool &noInstance,
        bool &refusedAtTheLaw, std::optional<size_t> &unboundSlot) {
        return ruleCotangentOf(
            walkCtx,
            knownValue,
            ruleName,
            inputs,
            position,
            ct,
            ctType,
            why,
            noInstance,
            refusedAtTheLaw,
            unboundSlot);
    }

    bool joinMemberRead(gc_node_ref_t ref, const std::vector<gc_node_ref_t> &slots) {
        return joinMemberReadOf(walkCtx, ref, slots);
    }

    gc_node_ref_t runArm(
        uint32_t oldRegion, gc_node_ref_t armResult, gc_node_ref_t armCotangent,
        const ArmLevel &level) {
        return armCotangentOf(walkCtx, runSeeded, oldRegion, armResult, armCotangent, level);
    }

    // ---- one entry per node family, one file per entry (`transpose/members/`) ----
    // `true` where the arm's `break` was (the walk goes on), `false` where it answered `false` (the
    // walk failed). The two labels that share one arm keep sharing it: `Cast`/`Copy` and
    // `Call`/`Func` are one entry each, and the entry that reads which label it is gets the case.

    bool nodePort(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeData(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeAccess(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeFill(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeCastCopy(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeGate(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodePick(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeOper(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeLoop(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeEach(gc_node_ref_t ref, const camel::runtime::GCNode *node);
    bool nodeCallFunc(gc_node_ref_t ref, NodeCase nodeCase, const camel::runtime::GCNode *node);
    /// The transposed call of a closure (skeleton 6.1): the member of the code the captures lead
    /// and the call site's `ClosureCallSite` stand for. One step for every shape of closure call --
    /// a `Bind` callee, a by-name callee handed a `Bind`, a code called with its captures as
    /// arguments -- so the rule is written once and every shape calls it.
    bool
    nodeClosureCall(const ClosureCallSite &call, gc_node_ref_t ref, std::string_view calleeName);
};

} // namespace camel::transforms