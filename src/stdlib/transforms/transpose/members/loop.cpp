// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A loop: the body is walked once per round with the loop's own state ports as its stops,
 * and the round count is carried by the reverse loop's condition region.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "transpose/walk_member.h"

#include "camel/core/operator_names.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

bool MemberWalk::nodeLoop(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    // A loop is rounds of a region, and the state it carries is the port the loop
    // hands its own body -- so the k-th round's value has no name in the graph, and
    // the round count is a value (the loop's first norm input), not a constant. The
    // transpose therefore runs a loop of the same rounds: what the reverse needs is
    // the same chain, applied from the far end. That is enough when the body's rules
    // only use constants -- the product of the round's multipliers does not depend on
    // the order -- and it is not enough when a rule needs the round's own state, which
    // is refused by name rather than answered with a cotangent from nowhere.
    const gc_node_ref_t ctLoop = cotangent[ref];
    // The origin a refusal names is the region's: it is where the round was written.
    const uint32_t regionOrigin =
        static_cast<uint32_t>(function->region(function->nodeRegion(ref))->origin);
    const gc_node_ref_t bodyRegionOld = [&]() -> uint32_t {
        for (uint32_t r = 1; r < function->regionCount(); ++r) {
            const rt::GCRegion *part = function->region(r);
            if (part != nullptr && part->owner == ref && part->kind == rt::GCRegionKind::LoopBody) {
                return r;
            }
        }
        return 0;
    }();
    const auto regionPorts = bodyRegionOld != 0 ? function->regionPorts(bodyRegionOld)
                                                : std::span<const gc_node_ref_t>{};
    if (bodyRegionOld == 0 || regionPorts.empty()) {
        refuse(TransposeRefusalCause::State);
        os << " node=" << ref << " origin=" << regionOrigin << '\n';
        return false;
    }
    const gc_node_ref_t oldBodyResult = function->region(bodyRegionOld)->result;
    // How many states the loop already carried. When there is one, its cotangent is a
    // float; when there are more, it is a tuple and the cotangent arrives slot by slot
    // from the component reads.
    const bool iterates = camel::core::loopHasIterable(function->loopKindOf(ref));
    // How many values the loop collects each round. A loop that collects hands its
    // reader the states and then one array per collected value, and the reverse loop
    // takes the cotangent of each array at the round's own position as a seed for the
    // value that round collected; it collects nothing itself.
    const uint32_t collections = rt::loopBodyOf(*function, ref).collectionCount;
    // The round of the pull encoding was a machine of its own: the stream it pulled
    // from, the flag that says that stream is over, and then the states the program
    // wrote, one port each (`machineTypes{stream, Type::Bool()}`, then the states).
    // Neither machine value is a state a rule can ask a cotangent of -- no rule
    // differentiates a stream or a flag -- so neither is carried by the reverse loop.
    // A loop that iterates a sequence carries the element first and its states after
    // it, and has no machine of its own.
    //
    // The ports are the loop's state list as the runtime reads it (`runtime/loop.cpp`,
    // `LoopView::stateCount_`: the norm inputs, less the one the sequence takes when
    // the loop iterates; the sibling walk in `jvp.cpp` reads a body region's ports the
    // same way). A `while` loop has no stream to pull, so its ports are its states and
    // nothing else: subtracting the two machine values a stream loop has would answer
    // one state for a loop that carries three.
    const size_t stateCount = iterates ? regionPorts.size() - 1 : regionPorts.size();
    if (regionPorts.size() > 0 &&
        regionPorts.size() < (iterates ? (collections > 0 ? 1u : 2u) : 3u)) {
        refuse(TransposeRefusalCause::State);
        os << " node=" << ref << " origin=" << regionOrigin << " why=the-loop-carries-no-state\n";
        return false;
    }
    // The state's initial values are the loop's norm inputs after the range; the
    // escapes are compared with them below, so they are read once here.
    const auto oldNorm = function->normInputsOf(ref);
    // **The rounds are undone from the last to the first** (design 4.2, 4.3). Copying
    // the sequence into the reverse loop and iterating it -- what this case did --
    // walks the rounds in the order they were written, so a per-round map that does not
    // commute comes back as the product in the wrong order:
    // `vjp_loop.rounds_are_undone_in_reverse` reads (1.0, 10.0) that way and (1.0, 1.0)
    // this way. The reverse loop therefore iterates `range(n - 1, -1, -1)` -- the round
    // *numbers*, the last one first -- and a round reads its own element out of the
    // sequence with `:op/idx_arr`, the operator `xs[i]` is built from (`index_into` in
    // `src/kernel/core/forward.cpp`); the reverse pass in `modules/autodiff/pullback.cpp`
    // reads its tape the same way. The element is not a value the two loops
    // share: it is a function of the round number, which is what makes the pairing
    // right rather than merely reversed.
    // Where the round takes its element from: the sequence itself (an array) or the two
    // bounds of an interval, from which the round takes `a + round`
    // (`LoopIterableForm`, include/camel/core/loop_kind.h). Both are read outside the
    // loop, so the reverse loop's own body only carries the round number.
    gc_node_ref_t sequence       = rt::kInvalidNodeRef;
    gc_node_ref_t roundsOfLoop   = rt::kInvalidNodeRef;
    gc_node_ref_t intervalLower  = rt::kInvalidNodeRef;
    gc_node_ref_t backwardsRange = rt::kInvalidNodeRef;
    bool intervalForm            = false;
    if (iterates) {
        sequence = oldNorm.empty() ? rt::kInvalidNodeRef : forward(oldNorm.front());
        if (sequence == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::Range);
            os << " node=" << ref << '\n';
            return false;
        }
        intervalForm = function->loopIterableFormOf(ref) == camel::core::LoopIterableForm::Interval;
        const auto intConstant = [&](int64_t value) { return intConstantNode(walkCtx, value); };
        // How many rounds the loop runs: the sequence's length, or `b - a` for an
        // interval. An empty sequence makes an empty range, and the loop then runs no
        // round -- which is the same number of rounds the forward loop ran.
        gc_node_ref_t roundCount = rt::kInvalidNodeRef;
        if (intervalForm) {
            const std::array<gc_node_ref_t, 1> pair{sequence};
            intervalLower = draft.addMemberReadNode(Type::Int64(), 0);
            draft.setNormInputs(
                intervalLower,
                std::span<const gc_node_ref_t>(pair.data(), pair.size()));
            const gc_node_ref_t upper = draft.addMemberReadNode(Type::Int64(), 1);
            draft.setNormInputs(upper, std::span<const gc_node_ref_t>(pair.data(), pair.size()));
            const std::array<gc_node_ref_t, 2> span{upper, intervalLower};
            roundCount =
                draft.addOperNode(Type::Int64(), nullptr, camel::core::coreOperatorUri("op/sub_l"));
            draft.setNormInputs(
                roundCount,
                std::span<const gc_node_ref_t>(span.data(), span.size()));
        } else {
            const std::array<gc_node_ref_t, 1> only{sequence};
            roundCount = draft.addOperNode(
                Type::Int64(),
                nullptr,
                camel::core::coreOperatorUri("struct/len_arr"));
            draft.setNormInputs(
                roundCount,
                std::span<const gc_node_ref_t>(only.data(), only.size()));
        }
        roundsOfLoop = roundCount;
        const std::array<gc_node_ref_t, 2> lastRound{roundCount, intConstant(1)};
        const gc_node_ref_t lastIndex =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::coreOperatorUri("op/sub_l"));
        draft.setNormInputs(
            lastIndex,
            std::span<const gc_node_ref_t>(lastRound.data(), lastRound.size()));
        const std::array<gc_node_ref_t, 3> steps{lastIndex, intConstant(-1), intConstant(-1)};
        // The integers as an array, which is what the reverse loop iterates: the compiler's own
        // form of a step (`:range/ints`), because `range(a, b, s)` is the range *value* since
        // release 0.3.0 (design principles 5.4) and the array is `to_array`'s.
        Type *const rangeType = ArrayType::create(Type::Int64());
        backwardsRange =
            draft.addOperNode(rangeType, nullptr, camel::core::coreOperatorUri("range/ints"));
        draft.setNormInputs(
            backwardsRange,
            std::span<const gc_node_ref_t>(steps.data(), steps.size()));
    }
    // ---- how many rounds the loop runs -----------------------------------------
    // A loop the front end built is the machine's: one pull per round, and the round
    // after the last is the one whose pull answers null. How many rounds there were is
    // therefore known only after the control ran, and a transpose has no tape to read
    // -- a loop that came through `split` iterates one, which is the `iterates` form
    // above and whose count is that array's length. So the control is run again, in a
    // loop of its own: pull the same stream, count the pulls. `ReverseRoundCount` is
    // where the two readings of that number stand side by side
    // (`reverse_loop.h`): the pullback reads the residuals it recorded
    // (`Source::TapeLength`), and this is the recomputation (`Source::Recomputed`).
    const auto transaction   = rt::GraphTransaction::borrow(draft);
    gc_node_ref_t firstRound = rt::kInvalidNodeRef;
    if (!iterates) {
        // What the count depends on is what the condition reads. The counting loop
        // re-runs the pull and nothing else, so a condition that reads any other value
        // of the loop's state decides its rounds on values this recomputation does not
        // hold: recomputing those rounds means replaying the body, which this version
        // does not do. Such a loop is refused by name rather than answered with a count
        // that is not its own. A condition that reads only its own control -- the flag
        // the pull sets -- is exactly the control the loop above re-runs, and its
        // rounds are the pulls.
        uint32_t condRegionOld = 0;
        for (uint32_t r = 1; r < function->regionCount(); ++r) {
            const rt::GCRegion *part = function->region(r);
            if (part != nullptr && part->owner == ref && part->kind == rt::GCRegionKind::LoopCond) {
                condRegionOld = r;
                break;
            }
        }
        if (condRegionOld != 0) {
            const auto condPorts = function->regionPorts(condRegionOld);
            bool readsAState     = false;
            for (const gc_node_ref_t inside : walkOrder) {
                if (executingRegionOf(*function, inside) != condRegionOld) {
                    continue;
                }
                const auto norm = function->normInputsOf(inside);
                const auto with = function->withInputsOf(inside);
                for (size_t at = 0; at < condPorts.size() && !readsAState; ++at) {
                    if (at == 1) {
                        continue;
                    }
                    const gc_node_ref_t port = condPorts[at];
                    readsAState = std::find(norm.begin(), norm.end(), port) != norm.end() ||
                                  std::find(with.begin(), with.end(), port) != with.end();
                }
                if (readsAState) {
                    break;
                }
            }
            if (readsAState) {
                refuse(TransposeRefusalCause::State);
                os << " node=" << ref << " origin=" << regionOrigin
                   << " why=this-version-does-not-yet-recompute-the-rounds-of-a-loop-"
                      "whose-condition-reads-a-state\n";
                return false;
            }
        }
        const gc_node_ref_t streamValue =
            oldNorm.empty() ? rt::kInvalidNodeRef : forward(oldNorm.front());
        if (streamValue == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::Range);
            os << " node=" << ref << '\n';
            return false;
        }
        // The pull is the control's own call and it stands in the round, so the type it
        // answers with -- and the body that says what that call *is* -- are read from
        // the loop's body rather than spelled again here from a stream signature: this
        // is the same control, not a control like it. A call node that carries the
        // right type and no body of the control's answers a value of that type and
        // nothing more, so a pull built that way never answers null: it is a graph that
        // type-checks and does not iterate. The body has to come from the source call.
        Type *pullType           = nullptr;
        gc_node_ref_t sourcePull = rt::kInvalidNodeRef;
        for (const gc_node_ref_t candidate : walkOrder) {
            const camel::runtime::GCNode *const node = function->node(candidate);
            if (node == nullptr || executingRegionOf(*function, candidate) != bodyRegionOld ||
                node->kind != camel::runtime::GCNodeKind::Call) {
                continue;
            }
            pullType   = const_cast<Type *>(node->dataType());
            sourcePull = candidate;
            break;
        }
        // The pull answers an optional pair (`(T, S)?`): null says the stream is
        // over, and a pair says what the round read and what is left to read.
        const std::optional<size_t> pullArity =
            pullType != nullptr ? camel::core::type::tree::arity(pullType) : std::nullopt;
        Type *const pairType = pullType != nullptr && pullArity.has_value() && *pullArity == 1
                                   ? camel::core::type::tree::childType(pullType, 0)
                                   : nullptr;
        const std::optional<size_t> pairArity =
            pairType != nullptr ? camel::core::type::tree::arity(pairType) : std::nullopt;
        if (!pairArity.has_value() || *pairArity != 2) {
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=this-version-counts-the-rounds-of-a-loop-by-pulling-its-"
                  "control\n";
            return false;
        }
        Type *const streamStateType =
            const_cast<Type *>(function->node(regionPorts.front())->dataType());
        const uint32_t countCondRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0);
        const uint32_t countBodyRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0);
        const gc_node_ref_t notOver    = draft.materializeStaticValue(
            camel::core::rtdata::toSlot<bool>(false),
            Type::Bool(),
            rt::kGCNodeFlagConstant);
        // The condition: one more round while the stream is not over. The flag is the
        // counting loop's own, so the test is `over == false` and no rule is asked for
        // a cotangent of it.
        std::vector<gc_node_ref_t> countPorts;
        draft.setInsertRegion(countCondRegion);
        for (Type *const type : {streamStateType, Type::Bool(), Type::Int64()}) {
            countPorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        }
        draft.setRegionPorts(countCondRegion, countPorts);
        const std::array<gc_node_ref_t, 2> stillRunning{countPorts[1], notOver};
        const gc_node_ref_t condition =
            draft.addOperNode(Type::Bool(), nullptr, camel::core::coreOperatorUri("op/eq_b"));
        draft.setNormInputs(
            condition,
            std::span<const gc_node_ref_t>(stillRunning.data(), stillRunning.size()));
        draft.setRegionResult(countCondRegion, condition);
        // The round is the control's own judgement, not an arithmetic step. The
        // pull answers an optional pair, so a round whose pull answered null has no
        // rest of the stream, and the forward loop keeps its stream and sets its flag
        // on exactly that round: this branch is the pull encoding's own, and no build
        // writes that machine now (`loop_frame.h`, `ExecLoop::cursorSlot`). So the
        // round here is that branch -- over: keep the
        // stream; not over: take the rest out of the pair -- and either way it counts.
        // That is why this loop pulls once more than it has elements: the round that
        // reads null is a round, and the count is what the reverse pass starts from
        // once that one is taken off.
        std::vector<gc_node_ref_t> countBodyPorts;
        draft.setInsertRegion(countBodyRegion);
        for (Type *const type : {streamStateType, Type::Bool(), Type::Int64()}) {
            countBodyPorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        }
        draft.setRegionPorts(countBodyRegion, countBodyPorts);
        const std::vector<Type *> machineTypes{streamStateType, Type::Bool(), Type::Int64()};
        Type *const countMachineType = camel::core::type::TupleType::create(machineTypes);
        // A round of the control reads the stream it was handed and nothing else, so
        // a source pull that is called with values is a control this walk cannot hand
        // over, and the count would be of another loop. Anything else is copied with
        // the body: the call's own kind and permissions are the control's, not this
        // version's to invent.
        const auto sourcePullArgs = function->normInputsOf(sourcePull);
        const auto *const sourcePullBody =
            function->nodeBodyAs<camel::runtime::GCCallBody>(sourcePull);
        if (sourcePullBody == nullptr || !sourcePullArgs.empty()) {
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " origin=" << regionOrigin << " args=" << sourcePullArgs.size()
               << " why=this-version-counts-the-rounds-of-a-loop-by-pulling-a-control-"
                  "that-is-called-with-values\n";
            return false;
        }
        const gc_node_ref_t pull            = draft.addCallNode(pullType);
        camel::runtime::GCCallBody pullBody = *sourcePullBody;
        std::vector<std::byte> pullBytes(sizeof(pullBody));
        std::memcpy(pullBytes.data(), &pullBody, sizeof(pullBody));
        const camel::runtime::DraftNodeHeader *const pullHeader = draft.header(pull);
        camel::runtime::DraftNodeInit pullInit;
        pullInit.dataIndex    = pullHeader->dataIndex;
        pullInit.dataType     = pullHeader->dataType;
        pullInit.kind         = pullHeader->kind;
        pullInit.runtimeFlags = pullHeader->runtimeFlags;
        pullInit.origin       = pullHeader->origin;
        pullInit.permissions  = pullHeader->permissions;
        pullInit.attrs        = pullHeader->attrs;
        pullInit.region       = pullHeader->region;
        pullInit.name         = pullHeader->name;
        pullInit.payload      = std::span<const std::byte>(pullBytes);
        pullInit.withInputs   = std::span<const gc_node_ref_t>(&countBodyPorts[0], 1);
        draft.rewriteNode(pull, pullInit);
        const gc_node_ref_t over = draft.addOperNode(
            Type::Bool(),
            nullptr,
            camel::core::coreOperatorUri("op/tag_is_null"));
        draft.setNormInputs(over, std::span<const gc_node_ref_t>(&pull, 1));
        const std::array<gc_node_ref_t, 2> oneMorePull{
            countBodyPorts[2],
            intConstantNode(walkCtx, 1)};
        const gc_node_ref_t nextCount =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::coreOperatorUri("op/add_l"));
        draft.setNormInputs(
            nextCount,
            std::span<const gc_node_ref_t>(oneMorePull.data(), oneMorePull.size()));
        // One branch, written in three steps (`camel/runtime/branch_draft.h`): the pair
        // exists from the beginning, each arm hands back what it yields, and the close
        // writes the arm count, the condition and the join's type together.
        rt::BranchScope<decltype(draft)> countBranch(draft);
        // The round the stream is over: nothing more to read, so the stream stays as it
        // is and the flag says the stream is finished.
        const uint32_t overArm = countBranch.addArm(countBodyRegion);
        draft.setInsertRegion(overArm);
        const gc_node_ref_t keptStream =
            tupleOf({countBodyPorts[0], over, nextCount}, machineTypes).first;
        countBranch.setArmResult(overArm, keptStream);
        // The round it is not: the pair holds the element -- which this loop has no use
        // for, since counting needs no values -- and the rest of the stream, which the
        // next round pulls from.
        const uint32_t movingArm = countBranch.addArm(countBodyRegion);
        draft.setInsertRegion(movingArm);
        const gc_node_ref_t answered =
            draft.addOperNode(pairType, nullptr, camel::core::coreOperatorUri("op/tag_unwrap"));
        draft.setNormInputs(answered, std::span<const gc_node_ref_t>(&pull, 1));
        const gc_node_ref_t restOfStream = draft.addMemberReadNode(streamStateType, 1);
        draft.setNormInputs(restOfStream, std::span<const gc_node_ref_t>(&answered, 1));
        const gc_node_ref_t movedOn =
            tupleOf({restOfStream, notOver, nextCount}, machineTypes).first;
        countBranch.setArmResult(movingArm, movedOn);
        draft.setInsertRegion(0);
        const gc_node_ref_t countJoin = countBranch.finishBranch(countMachineType, over);
        draft.setRegionResult(countBodyRegion, countJoin);
        const gc_node_ref_t countLoop = draft.addLoopNode(
            rt::GCLoopBody{.kind = camel::core::LoopKind::While, .collectionCount = 0},
            countMachineType);
        const std::array<gc_node_ref_t, 3> countNorm{
            streamValue,
            notOver,
            intConstantNode(walkCtx, 0)};
        draft.setNormInputs(countLoop, std::span<const gc_node_ref_t>(countNorm));
        const gc_node_ref_t countRound =
            draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
        const std::array<gc_node_ref_t, 3> countWith{countJoin, condition, countRound};
        draft.setWithInputs(countLoop, std::span<const gc_node_ref_t>(countWith));
        draft.setRegionOwner(countCondRegion, countLoop, 0);
        draft.setRegionOwner(countBodyRegion, countLoop, 1);
        // The rounds the forward loop ran: the pulls minus the one that answered null.
        // A loop that ran no round pulls once, so this is zero and its reverse loop
        // runs no round either.
        const gc_node_ref_t counted = draft.addMemberReadNode(Type::Int64(), 2);
        draft.setNormInputs(counted, std::span<const gc_node_ref_t>(&countLoop, 1));
        const std::array<gc_node_ref_t, 2> withoutNull{counted, intConstantNode(walkCtx, 1)};
        const gc_node_ref_t rounds =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::coreOperatorUri("op/sub_l"));
        draft.setNormInputs(
            rounds,
            std::span<const gc_node_ref_t>(withoutNull.data(), withoutNull.size()));
        firstRound = camel::transforms::reverseFirstRound(
            *transaction,
            camel::transforms::ReverseRoundCount{
                .source = camel::transforms::ReverseRoundCount::Source::Recomputed,
                .value  = rounds});
    }
    const uint32_t newRegion = draft.addRegion(rt::GCRegionKind::LoopBody, 0);
    draft.setInsertRegion(newRegion);
    // The body takes the round number first and the states after it; each state becomes
    // one cotangent, so the region grows one port per state and, later, one per escaped
    // value. The number is not differentiated (it comes from the range), so it keeps
    // its type and goes unused by the rules.
    std::vector<gc_node_ref_t> newPorts;
    // The body's first port is the round number in both forms: the index the reverse
    // loop counts down from. A loop that iterates a sequence reads its element at that
    // number; a loop the front end built has no element to read, and the number is the
    // whole of what the body gets from outside its states.
    Type *const roundType = Type::Int64();
    const gc_node_ref_t roundPort =
        draft.addPortNode(roundType, draft.allocateRuntimeSlot(roundType));
    newPorts.push_back(roundPort);
    // The round's element, read at the round's own number: `xs[round]` for an array and
    // `a + round` for an interval. Both stand inside the body region, so the number
    // they read is this round's. A rule that needs the round's own state still refuses
    // (`skip=state`): the state has no per-round value in the reverse walk.
    if (iterates) {
        const gc_node_ref_t elementOfRound = [&]() -> gc_node_ref_t {
            if (intervalForm) {
                const std::array<gc_node_ref_t, 2> at{intervalLower, roundPort};
                const gc_node_ref_t sum = draft.addOperNode(
                    Type::Int64(),
                    nullptr,
                    camel::core::coreOperatorUri("op/add_l"));
                draft.setNormInputs(sum, std::span<const gc_node_ref_t>(at.data(), at.size()));
                return sum;
            }
            const std::array<gc_node_ref_t, 2> at{sequence, roundPort};
            const gc_node_ref_t read = draft.addOperNode(
                function->node(regionPorts.front())->dataType(),
                nullptr,
                camel::core::coreOperatorUri("op/idx_arr"));
            draft.setNormInputs(read, std::span<const gc_node_ref_t>(at.data(), at.size()));
            return read;
        }();
        forwardOf[regionPorts.front()] = elementOfRound;
    }
    // The loop's own round number, which a body may read (the element tangent of a
    // lifted loop is the tangent array at the round): the number the reverse loop
    // counts is that value, round for round.
    // The runtime reads it after the body's result and the condition's, when there is
    // one
    // (`LoopView::roundPort`); what follows it is what the body reads from outside.
    if (const auto oldWith = function->withInputsOf(ref);
        oldWith.size() >= (camel::core::loopHasCondition(function->loopKindOf(ref)) ? 3u : 2u)) {
        const gc_node_ref_t roundSource =
            oldWith[camel::core::loopHasCondition(function->loopKindOf(ref)) ? 2 : 1];
        const camel::runtime::GCNode *const roundNode = function->node(roundSource);
        if (roundNode != nullptr && roundNode->kind == rt::GCNodeKind::Port &&
            roundSource < forwardOf.size() && forwardOf[roundSource] == rt::kInvalidNodeRef) {
            forwardOf[roundSource] = roundPort;
        }
    }
    // A state's cotangent port lives in the state's own tangent space: a loop that
    // carries a `float[]` state pulls back an array, and a port typed `float` would
    // hand that array to a number -- the same read that took the process down when two
    // elements of one array were summed (design principles 9.9).
    // The place a state that carries no cotangent has in the component list.
    constexpr size_t kNoComponent = static_cast<size_t>(-1);
    std::vector<gc_node_ref_t> ctPorts;
    std::vector<Type *> stateCotangentTypes;
    // Which state a carried component is, and in what order the components stand: a
    // state with no cotangent space (the lowered iterator `int..`, the done flag
    // `bool`) takes no place in the reverse loop, exactly as `jvp` leaves it unpaired
    // (`jvp.cpp`, "a state with no tangent space is carried by the loop the way it
    // always was"). The place a state keeps is the one in this list.
    std::vector<size_t> carriedStates;
    std::vector<size_t> stateComponent(stateCount, kNoComponent);
    stateCotangentTypes.reserve(stateCount);
    carriedStates.reserve(stateCount);
    for (size_t i = 0; i < stateCount; ++i) {
        const size_t portIndex = (iterates ? 1 : 0) + i;
        // A state port this loop does not have is a count that disagrees with the
        // region's ports -- the walk's own defect, not the program's -- so it refuses
        // rather than reading a space off nothing.
        if (portIndex >= regionPorts.size()) {
            os << "TRANSPOSE function=" << function->name() << " node=" << ref << " state=" << i
               << " no-state-port\n";
            refuse(TransposeRefusalCause::State);
            return false;
        }
        // The state's cotangent space, read from the state's own port. A state whose
        // type has none -- the loop's machine slots, which no rule can differentiate --
        // is carried by the loop unchanged and asks nothing back: it is not a refusal,
        // because the forward law already treats it that way and the round it belongs
        // to is still a round the reverse pass walks.
        Type *const type = cotangentTypeOf(regionPorts[portIndex]);
        if (type == nullptr) {
            stateCotangentTypes.push_back(nullptr);
            continue;
        }
        stateComponent[i] = carriedStates.size();
        carriedStates.push_back(i);
        stateCotangentTypes.push_back(type);
        ctPorts.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
        newPorts.push_back(ctPorts.back());
    }
    const size_t carriedCount = carriedStates.size();
    draft.setRegionPorts(newRegion, std::span<const gc_node_ref_t>(newPorts));
    escapes.clear();
    allowEscapes = true;
    // One seed per state: the cotangent of that state's next value. For one state that
    // is the body's whole result; for several it is the component of the result that
    // the state is, which is why the components are read out here rather than the
    // tuple node being walked as one value.
    std::vector<ArmSeed> seeds;
    if (collections > 0) {
        // The body answers (the next state of each state, the value of each collected
        // slot): a carried state's seed is its cotangent port, and a collected value's
        // seed is the element of the collected array's cotangent at this round.
        const auto resultFill = fillPayloadOf(*function, oldBodyResult);
        if (!resultFill.has_value() || resultFill->values.size() != stateCount + collections) {
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=the-body-of-a-loop-that-collects-does-not-answer-its-states-"
                  "and-"
                  "its-collected-values\n";
            return false;
        }
        for (size_t i = 0; i < stateCount; ++i) {
            if (stateComponent[i] == kNoComponent) {
                continue;
            }
            seeds.push_back(ArmSeed{resultFill->values[i], ctPorts[stateComponent[i]]});
        }
        const auto collectedSlots = memberCotangents.find(ref);
        for (size_t c = 0; c < collections; ++c) {
            const gc_node_ref_t member = resultFill->values[stateCount + c];
            const gc_node_ref_t array  = collectedSlots != memberCotangents.end() &&
                                                 stateCount + c < collectedSlots->second.size()
                                             ? collectedSlots->second[stateCount + c]
                                             : rt::kInvalidNodeRef;
            if (array == rt::kInvalidNodeRef || isConstant(member) ||
                cotangentTypeOf(member) == nullptr) {
                continue;
            }
            const gc_node_ref_t element = draft.addOperNode(
                cotangentTypeOf(member),
                nullptr,
                camel::core::coreOperatorUri("op/idx_arr"));
            const std::array<gc_node_ref_t, 2> at{array, roundPort};
            draft.setNormInputs(element, std::span<const gc_node_ref_t>(at.data(), at.size()));
            seeds.push_back(ArmSeed{member, element});
        }
    } else if (stateCount == 1 && carriedCount == 1) {
        // The round answers one value, and for an array state that value is a FILL of
        // its members -- `[x[1], x[0] + x[1] * k]` is a FILL of two numbers, which is
        // also what the lifted body answers, element by element. Its cotangent is the
        // cotangent of the whole array, so the body is entered at the *members*, each
        // with slot i read off it (`:op/idx_arr`, the operator `xs[i]` is built from).
        //
        // Not at the fill, handing each member its slot as the walk passes: the walk is
        // one sweep from the highest node down, so a member it reached before the fill
        // would be delivered to after it was passed, and the cotangent would stop
        // there. A member is a node the fill was built from, so it always comes first.
        const camel::runtime::GCNode *const resultNode = function->node(oldBodyResult);
        // The family is asked inside `fillPayloadOf`, which answers both forms: the raw
        // bytes of an OPER node read as a FILL are some other number
        // (`node_operator.h`).
        const auto resultFill = resultNode != nullptr ? fillPayloadOf(*function, oldBodyResult)
                                                      : std::optional<FillPayload>{};
        const bool builtByAFill =
            resultFill.has_value() && resultFill->fillKind == rt::GCFillKind::Array;
        if (builtByAFill) {
            const std::vector<gc_node_ref_t> &members = resultFill->values;
            for (size_t i = 0; i < members.size(); ++i) {
                const camel::runtime::GCNode *member = function->node(members[i]);
                if (member == nullptr || isConstant(members[i])) {
                    continue;
                }
                const gc_node_ref_t slot = draft.addOperNode(
                    cotangentTypeOf(members[i]),
                    nullptr,
                    camel::core::coreOperatorUri("op/idx_arr"));
                const std::array<gc_node_ref_t, 2> at{
                    ctPorts.front(),
                    draft.materializeStaticValue(
                        camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                            static_cast<int64_t>(i)),
                        Type::Int64(),
                        rt::kGCNodeFlagConstant)};
                draft.setNormInputs(slot, std::span<const gc_node_ref_t>(at.data(), at.size()));
                seeds.push_back(ArmSeed{members[i], slot});
            }
        } else {
            seeds.push_back(ArmSeed{oldBodyResult, ctPorts.front()});
        }
    } else {
        const auto holdsTheStates = fillPayloadOf(*function, oldBodyResult);
        std::vector<gc_node_ref_t> results;
        if (holdsTheStates) {
            results = holdsTheStates->values;
        } else {
            // The body's value is a branch: one result per arm.
            const auto arms = function->view().armResultsOf(oldBodyResult);
            results.assign(arms.begin(), arms.end());
        }
        // A round answers the tuple of its states, and the body answers it through
        // the arms of a branch: one entry of `results` per arm, each of them the whole
        // tuple (`(int.., bool, float)` for `thrice`). That tuple has no cotangent of
        // its own -- `aggregateAnswer` (`kernel/core/tangent_space.cpp`) gives an
        // aggregate no space as soon as one member has none, and a loop's states
        // include the round's `int..` index and its `bool` flag -- so the seed a state
        // takes is the **member** the state is, read off the construction inside the
        // arm that answers it (`fillPayloadOf`, matched by the state's own cotangent
        // type: the tuple holds members that are not states at all, so a state's place
        // among the states is not its place among the members). A state with no space
        // is carried through untouched, takes no member and no port, exactly as `jvp`
        // leaves it unpaired.
        bool seededTheStates = false;
        if (!results.empty()) {
            for (const gc_node_ref_t product : results) {
                if (product == rt::kInvalidNodeRef) {
                    continue;
                }
                const uint32_t productRegion = executingRegionOf(*function, product);
                const camel::runtime::GCNode *const productNode = function->node(product);
                Type *const productType =
                    productNode != nullptr ? const_cast<Type *>(productNode->dataType()) : nullptr;
                const std::optional<size_t> productArity =
                    productType != nullptr ? camel::core::type::tree::arity(productType)
                                           : std::nullopt;
                if (!productArity.has_value()) {
                    continue;
                }
                const auto productFill = fillPayloadOf(*function, product);
                std::optional<FillPayload> construction;
                if (productFill.has_value() && productFill->values.size() == *productArity) {
                    construction = productFill;
                } else {
                    for (const gc_node_ref_t candidateRef : walkOrder) {
                        if (executingRegionOf(*function, candidateRef) != productRegion ||
                            nodeOperatorOf(*function, candidateRef) != NodeOperator::Fill) {
                            continue;
                        }
                        const auto candidate = fillPayloadOf(*function, candidateRef);
                        if (candidate.has_value() && candidate->values.size() == *productArity) {
                            construction = candidate;
                            break;
                        }
                    }
                }
                if (!construction.has_value()) {
                    continue;
                }
                std::vector<bool> memberUsed(construction->values.size(), false);
                for (size_t i = 0; i < stateCount; ++i) {
                    if (stateComponent[i] == kNoComponent || stateCotangentTypes[i] == nullptr) {
                        continue;
                    }
                    const std::string wanted = stateCotangentTypes[i]->toString();
                    size_t chosen            = construction->values.size();
                    for (size_t j = 0; j < construction->values.size(); ++j) {
                        if (memberUsed[j]) {
                            continue;
                        }
                        const camel::runtime::GCNode *const memberNode =
                            function->node(construction->values[j]);
                        if (memberNode == nullptr || memberNode->dataType() == nullptr ||
                            memberNode->dataType()->toString() != wanted) {
                            continue;
                        }
                        chosen = j;
                        break;
                    }
                    if (chosen >= construction->values.size()) {
                        continue;
                    }
                    memberUsed[chosen]         = true;
                    const gc_node_ref_t member = construction->values[chosen];
                    if (member == rt::kInvalidNodeRef ||
                        executingRegionOf(*function, member) != productRegion) {
                        continue;
                    }
                    seeds.push_back(ArmSeed{member, ctPorts[stateComponent[i]]});
                    seededTheStates = true;
                }
            }
        }
        if (!seededTheStates) {
            // Nothing was found to seed at a member: the per-state seeds are what is
            // left, and the arm's walk says by name where it stops.
            for (size_t i = 0; i < stateCount; ++i) {
                if (stateComponent[i] == kNoComponent) {
                    continue;
                }
                seeds.push_back(
                    ArmSeed{
                        i < results.size() ? results[i] : rt::kInvalidNodeRef,
                        ctPorts[stateComponent[i]]});
            }
        }
    }
    std::vector<gc_node_ref_t> statePorts(
        regionPorts.begin() + (iterates ? 1 : 0),
        regionPorts.end());
    // The seeds can stand in more than one region: a round's states are answered by
    // the arms of a branch, and an arm is a region of its own, so the member a state
    // takes its cotangent from is a node of the arm's region. The sweep that walks a
    // region only takes nodes of *that* region (`runSeeded`), so each region is walked
    // with its own seeds and the answers are summed per stop -- the arms answer the
    // same stops, and an arm the condition did not choose contributes nothing.
    std::vector<gc_node_ref_t> back(statePorts.size(), rt::kInvalidNodeRef);
    {
        std::vector<std::pair<uint32_t, std::vector<ArmSeed>>> byRegion;
        for (const ArmSeed &seed : seeds) {
            if (seed.at == rt::kInvalidNodeRef) {
                continue;
            }
            const uint32_t seedRegion = executingRegionOf(*function, seed.at);
            auto slot                 = byRegion.begin();
            while (slot != byRegion.end() && slot->first != seedRegion) {
                ++slot;
            }
            if (slot == byRegion.end()) {
                byRegion.push_back({seedRegion, {seed}});
            } else {
                slot->second.push_back(seed);
            }
        }
        for (const auto &[seedRegion, group] : byRegion) {
            const std::vector<gc_node_ref_t> answer = runSeeded(seedRegion, group, statePorts);
            if (!armsOk) {
                break;
            }
            for (size_t i = 0; i < statePorts.size() && i < answer.size(); ++i) {
                if (answer[i] == rt::kInvalidNodeRef) {
                    continue;
                }
                Type *const space          = cotangentTypeOf(statePorts[i]);
                const gc_node_ref_t summed = sumOfCotangents(walkCtx, space, back[i], answer[i]);
                if (summed == rt::kInvalidNodeRef) {
                    os << "TRANSPOSE function=" << function->name()
                       << " arm-stop region=" << seedRegion
                       << " why=no-addition-for-a-stop stop=" << i << '\n';
                    armsOk = false;
                    break;
                }
                back[i] = summed;
            }
            if (!armsOk) {
                break;
            }
        }
    }
    const gc_node_ref_t bodyCotangent =
        carriedStates.empty() || carriedStates.front() >= back.size() ? rt::kInvalidNodeRef
                                                                      : back[carriedStates.front()];
    allowEscapes = false;
    // The escapes in target order: the accumulators, the components and the reading all
    // follow the graph rather than the map's iteration order.
    std::vector<std::pair<gc_node_ref_t, Escape>> caught(escapes.begin(), escapes.end());
    std::sort(caught.begin(), caught.end(), [](const auto &left, const auto &right) {
        return left.first < right.first;
    });
    // The value each state starts from: its cotangent is the state's own, and it is
    // also a value the body may have read -- an escape can land on one of them.
    std::vector<gc_node_ref_t> stateInitials;
    for (size_t i = 0; i < stateCount; ++i) {
        const size_t at = (iterates ? 1 : 0) + i;
        stateInitials.push_back(at < oldNorm.size() ? oldNorm[at] : rt::kInvalidNodeRef);
    }
    const auto isStateInitial = [&](gc_node_ref_t what) {
        return isStateInitialValue(stateInitials, what);
    };
    // One accumulator per escaped value, beside one cotangent per state: the loop stays
    // one loop -- not one loop per escape -- and grows a state for each value that
    // escaped, because each of them has a cotangent of its own to hand out and all of
    // them advance by the same rounds.
    const bool carries = !caught.empty();
    // Two different readings hide behind a count. One value read by several products is
    // one sum -- `answer=summed` -- and a single escape onto a value the loop's state
    // starts from is the same thing, since that state's cotangent and the sum are
    // cotangents of one value then. Several escaped values are `answer=per-target`: one
    // cotangent each, and only the ones that are a state's own value also take that
    // state's cotangent.
    const bool answerSummed = caught.size() == 1 && isStateInitial(caught.front().first);
    // A loop that collects may carry no state at all (the states nobody reads are not
    // carried by its backward half): what it hands back is then what its rounds sum.
    const bool noStateCarried = collections > 0 && carriedStates.empty();
    if (armsOk && (bodyCotangent != rt::kInvalidNodeRef || noStateCarried) && !caught.empty()) {
        // What escaped, read the same way whether or not it can be handed back: the
        // count, and one line per escape -- which value the round only read (`target`),
        // which of the body's products handed the cotangent out (`from`, the node the
        // rule ran on), and the loop's own two input lists, norm and with, which are
        // what the accumulators are added to.
        // `skip=state` said the loop refused because its one state had nowhere to put
        // what escaped. When the channel is built nothing is skipped, so the same line
        // says how many escapes the loop now carries and keeps every other field: the
        // reading survives the fix, which is what makes a refusal and an answer
        // comparable. The `norm` and `with` lists in the ESCAPE lines stay the loop's
        // own -- they are what the states are added to, not what the escape was.
        if (carries) {
            os << "TRANSPOSE function=" << function->name() << " carried=" << caught.size()
               << " node=" << ref << " origin=" << regionOrigin << " captures=" << caught.size()
               << " answer=" << (answerSummed ? "summed" : "per-target") << '\n';
        } else {
            // The refusal's own line, character for character: the A/B of this change
            // reads it as it stood before the accumulators existed.
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " origin=" << regionOrigin << " captures=" << caught.size()
               << '\n';
        }
        for (const auto &entry : caught) {
            const camel::runtime::GCNode *carrier = function->node(entry.first);
            const camel::runtime::GCNode *source  = function->node(entry.second.from);
            os << "ESCAPE target=" << entry.first << " from=" << entry.second.from
               << " kindOfFrom=" << (source != nullptr ? static_cast<int>(source->kind) : -1)
               << " kindOfTarget=" << (carrier != nullptr ? static_cast<int>(carrier->kind) : -1)
               << " typeOfTarget="
               << (carrier != nullptr && carrier->dataType() != nullptr
                       ? carrier->dataType()->toString()
                       : std::string("-"))
               << " norm=[";
            for (const gc_node_ref_t input : function->normInputsOf(ref)) {
                os << input << ',';
            }
            os << "] with=[";
            for (const gc_node_ref_t input : function->withInputsOf(ref)) {
                os << input << ',';
            }
            // What the loop's first `with` input is made of. That input is the body
            // region's result, and the value a round's cotangent escaped to is *inside*
            // it, not equal to it, whenever the body answers a tuple -- which is what a
            // machine loop's body does (`{stream, flag, state}`), and its members are
            // built in the body's arms as much as in the body itself. A reading that
            // only listed the `with` input could not say where the value went, and the
            // only way to keep the claim exact is to list the nodes the input can be
            // made of -- the region's own and those of every region inside it: a pin
            // then asks "is the product that handed the cotangent out among them", with
            // the identity (`from` IS a `with` input) as the shape where the body's
            // result is the state itself. Ascending, so the same graph reads the same.
            // The list is bounded; a `...` says it was cut, and no pin's number list
            // matches that.
            os << "] inside=[";
            const auto withInputs = function->withInputsOf(ref);
            if (!withInputs.empty()) {
                const uint32_t bodyRegion = executingRegionOf(*function, withInputs.front());
                size_t listed             = 0;
                for (gc_node_ref_t member = 0; member < function->nodeCount(); ++member) {
                    if (!function->isAncestorOf(bodyRegion, executingRegionOf(*function, member))) {
                        continue;
                    }
                    if (listed == 24) {
                        os << "...";
                        break;
                    }
                    os << member << ',';
                    ++listed;
                }
            }
            os << "]\n";
        }
        if (!carries) {
            return false;
        }
    }
    if (!armsOk && state.refusal.cause != TransposeRefusalCause::None) {
        // The body's own walk stopped and said why (a step with no law, a value whose
        // shape the type does not state): that is the loop's reason too. Naming the
        // loop's state instead would send the reader to a shape that is not the
        // problem.
        os << "TRANSPOSE function=" << function->name() << " node=" << ref
           << " origin=" << regionOrigin << " why=the-body-of-the-loop-stopped\n";
        return false;
    }
    if (!armsOk || (bodyCotangent == rt::kInvalidNodeRef && !noStateCarried)) {
        refuse(TransposeRefusalCause::State);
        os << " node=" << ref << " origin=" << regionOrigin;
        // The cause is **linearity**, and the line says so. A loop that decides its own
        // rounds -- one whose form carries a condition, so the round is judged on the
        // loop's values before it runs -- is a function of its state and not a fixed
        // number of rounds: the number of rounds then depends on values the function
        // computes, which makes the function not linear in its parameters, and a
        // transposition is the adjoint of a *linear* map. When the value the condition
        // reads is the one being transposed, the round count itself moves with that
        // parameter: the same program is a different number of maps at different
        // points, and no single linear map is its adjoint. This is a statement about
        // the function, not about the loop's form: a loop of a fixed number of rounds
        // over constants (the shape `for r in 0 .. n` with `n` a literal) is linear and
        // has a transpose. The word the log files the skip under stays `state` -- that
        // is the class, not the reason.
        if (camel::core::loopHasCondition(rt::loopBodyOf(*function, ref).kind)) {
            os << " why=a-condition-or-body-that-reads-a-linear-value-leaves-no-"
                  "transpose";
        }
        os << '\n';
        return false;
    }
    // The region hands back one cotangent per state, then one sum per escaped value.
    // With one state and no escape that is a single value, which is what the region
    // returned before there were accumulators at all; with more, it is the tuple the
    // loop carries. The port list is written again rather than kept from above, because
    // how many states there are is known only after the body ran -- the same way a
    // branch's arm grows its ports when its own walk learns what it reads.
    // A cotangent a law answered, as a value of the state's own cotangent type. A
    // law's answer is typed by the law (`T[...]`, no extents) where the state states
    // them (`float[2, 3]`), and a loop's states and its body's results must be of one
    // type exactly. The conversion checks the extents where the answer enters the
    // state, which is the check a stated type owes.
    const auto enterStateType = [&](gc_node_ref_t value, Type *stateType) {
        const camel::runtime::DraftNodeHeader *const answered = draft.header(value);
        if (stateType == nullptr || answered == nullptr || answered->dataType == nullptr ||
            answered->dataType->equals(stateType)) {
            return value;
        }
        const gc_node_ref_t converted =
            draft.addOperNode(stateType, nullptr, camel::core::constructedOperators().cast);
        draft.setNormInputs(converted, std::span<const gc_node_ref_t>(&value, 1));
        return converted;
    };
    std::vector<gc_node_ref_t> regionParts;
    std::vector<Type *> componentTypes;
    for (size_t i = 0; i < stateCount; ++i) {
        // A state the loop carries unchanged contributes no component: nothing was
        // asked back for it, so there is no place for an answer.
        if (stateComponent[i] == kNoComponent) {
            continue;
        }
        // A state no rule reached pulls nothing back: the zero of the state's own space
        // says so, rather than a hole in the tuple -- `0.0` for a number, an array of
        // zeros for an array.
        gc_node_ref_t part = i < back.size() ? back[i] : rt::kInvalidNodeRef;
        if (part != rt::kInvalidNodeRef) {
            part = enterStateType(part, stateCotangentTypes[i]);
        }
        regionParts.push_back(
            part == rt::kInvalidNodeRef && (iterates ? 1 : 0) + i < regionPorts.size()
                ? zeroOf(regionPorts[(iterates ? 1 : 0) + i])
                : part);
        componentTypes.push_back(stateCotangentTypes[i]);
    }
    for (const auto &entry : caught) {
        // The accumulator is the escaped value's own cotangent, so its port is typed by
        // that value's tangent space -- the same answer the state ports above ask. A
        // `float` port holding an array was this site's lie: `:op/add_d` on an array
        // reads it as a number.
        Type *const accType = cotangentTypeOf(entry.first);
        if (accType == nullptr) {
            os << "TRANSPOSE function=" << function->name() << " node=" << ref
               << " escape=" << entry.first << " no-cotangent-space\n";
            refuse(TransposeRefusalCause::State);
            return false;
        }
        const gc_node_ref_t accPort =
            draft.addPortNode(accType, draft.allocateRuntimeSlot(accType));
        newPorts.push_back(accPort);
        // The round adds what escaped to the sum the round before handed on. One
        // accumulator per value, not per product: the products that call one value
        // add into the same sum when they are delivered (the collection above). The sum
        // is the type's own: `:tangent/add_arr` for an array, the scalar's own addition
        // for a number.
        regionParts.push_back(
            accumulate(accType, accPort, enterStateType(entry.second.cotangent, accType)));
        componentTypes.push_back(accType);
    }
    // The reverse loop counts its rounds in its own state, first, because that is the
    // state its condition tests (`buildReverseCondRegion`): one more round while it is
    // not negative. A loop that iterates a sequence already carries the round number as
    // the element the sequence hands it, so it takes none of its own.
    const size_t roundComponent = iterates ? 0 : 1;
    if (!iterates) {
        const std::array<gc_node_ref_t, 2> step{roundPort, intConstantNode(walkCtx, 1)};
        const gc_node_ref_t previous =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::coreOperatorUri("op/sub_l"));
        draft.setNormInputs(previous, std::span<const gc_node_ref_t>(step.data(), step.size()));
        regionParts.insert(regionParts.begin(), previous);
        componentTypes.insert(componentTypes.begin(), Type::Int64());
    }
    if (regionParts.empty()) {
        refuse(TransposeRefusalCause::State);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-loop-carries-nothing-back\n";
        return false;
    }
    gc_node_ref_t regionResult = regionParts.front();
    Type *loopType             = componentTypes.front();
    if (regionParts.size() > 1) {
        draft.setRegionPorts(newRegion, std::span<const gc_node_ref_t>(newPorts));
        const auto pair = tupleOf(regionParts, componentTypes);
        regionResult    = pair.first;
        loopType        = pair.second;
    }
    draft.setRegionResult(newRegion, regionResult);
    draft.setInsertRegion(0);
    const gc_node_ref_t loopNode = draft.addLoopNode(
        [&] {
            rt::GCLoopBody payload = rt::loopBodyOf(*function, ref);
            // The reverse loop collects nothing: what the forward loop collected is
            // read back as a seed of each round.
            payload.collectionCount = 0;
            if (iterates) {
                // The reverse loop iterates the round numbers, which is an array
                // whatever the old loop's sequence was: an interval loop's pair is read
                // by the body through `a + round`, and the numbers come from an array.
                payload.iterableForm = camel::core::LoopIterableForm::Array;
            }
            return payload;
        }(),
        loopType);
    draft.setRegionOwner(newRegion, loopNode, function->region(bodyRegionOld)->index);
    // The reverse loop states its own condition (`buildReverseCondRegion`, shared with
    // the pullback): one more round while the round index -- the first of its states --
    // is not negative. A loop that iterates a sequence asks nothing: its form carries
    // no condition, and its rounds are the elements the sequence handed it.
    uint32_t condRegion = 0;
    if (!iterates) {
        condRegion = draft.addRegion(rt::GCRegionKind::LoopCond, 0);
        // The condition reads the loop's own states, in the order the loop passes them:
        // the round first (`regionParts` was opened with `round - 1`), then one value
        // per component. So its ports are exactly the types of those states -- the
        // round is already the first of them, and is not added again here.
        std::vector<Type *> reverseStateTypes(componentTypes.begin(), componentTypes.end());
        camel::transforms::buildReverseCondRegion(*transaction, condRegion, reverseStateTypes);
        draft.setRegionOwner(condRegion, loopNode, 0);
    }
    draft.setNodeOrigin(loopNode, static_cast<uint32_t>(function->region(bodyRegionOld)->origin));
    std::vector<gc_node_ref_t> loopNorm;
    // What the loop iterates is `range(n - 1, -1, -1)`: the reverse walk of the rounds,
    // not the sequence in the order it was written. Everything before the states in the
    // old norm list is that sequence, and it is now a value the *body* reads at the
    // round number instead, so it is not a norm input of this loop at all.
    if (iterates) {
        loopNorm.push_back(backwardsRange);
    } else {
        // Where the reverse pass starts: the last round the forward loop ran, counted
        // again by the loop above (`rounds - 1`, said once in `reverseFirstRound`).
        loopNorm.push_back(firstRound);
    }
    // One seed per state: the cotangent the loop's value carried for that state. With
    // one state that is the whole cotangent of the loop's value; with several it is the
    // slot of the tuple that the component reads filled in.
    for (size_t i = 0; i < stateCount; ++i) {
        // A state carried by the loop unchanged asks nothing back, so the reverse loop
        // has no component for it and takes no seed.
        if (stateComponent[i] == kNoComponent) {
            continue;
        }
        if (stateCount == 1 && collections == 0) {
            loopNorm.push_back(enterStateType(ctLoop, stateCotangentTypes[i]));
            continue;
        }
        const auto slots         = memberCotangents.find(ref);
        const gc_node_ref_t slot = slots != memberCotangents.end() && i < slots->second.size()
                                       ? slots->second[i]
                                       : rt::kInvalidNodeRef;
        // A slot nobody read is zero: that state's value pulls nothing back into it.
        // The zero is the zero of the state's own cotangent space, which is the type
        // the port above was made at -- an `f32` state's seed is an `f32` zero, built
        // by that space's own zero and not by a `float` constant. A space whose zero is
        // built from a value's shape has no shape here (there is no carrier to supply
        // one), so the type writes the zero the declaration itself
        // states.
        gc_node_ref_t seed = slot == rt::kInvalidNodeRef
                                 ? zeroOfSpaceOf(draft, stateCotangentTypes[i], rt::kInvalidNodeRef)
                                 : slot;
        if (slot == rt::kInvalidNodeRef && seed == rt::kInvalidNodeRef &&
            stateCotangentTypes[i] != nullptr) {
            seed = zeroOfType(stateCotangentTypes[i], stateCotangentTypes[i]);
            if (seed == rt::kInvalidNodeRef) {
                seed = zeroOfOpenRankSum(draft, stateCotangentTypes[i]);
            }
        }
        // A seed the walk cannot build is a refusal and not a hole in the list: pushing
        // the empty reference here left the encoder to find it, and the encoder's own
        // sentence says whose fault a hole is ("read the pass that built the graph"),
        // so the pass answers here and names the entry it would have written and the
        // type whose zero no name could build.
        if (seed == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " at=" << loopNorm.size() << " loop-state=" << i << " type="
               << (stateCotangentTypes[i] != nullptr ? stateCotangentTypes[i]->toString()
                                                     : std::string("none"))
               << " why=the-walk-has-no-zero-for-this-states-cotangent\n";
            return false;
        }
        loopNorm.push_back(enterStateType(seed, stateCotangentTypes[i]));
    }
    for (size_t i = 0; i < caught.size(); ++i) {
        // Every sum starts at zero: a value a round never reaches adds nothing. The sum
        // is a component of the loop's value like any other, so its zero is the zero of
        // that component's own cotangent space (`componentTypes`, which the answer's
        // components were typed from).
        const size_t componentAt = roundComponent + carriedCount + i;
        Type *const componentType =
            componentAt < componentTypes.size() ? componentTypes[componentAt] : nullptr;
        // A sum carried for a parameter starts at a zero of that parameter's own
        // shape, built from the witness the cut carries -- so a loop that ran no round
        // answers the shape the parameter has.
        gc_node_ref_t componentZero = rt::kInvalidNodeRef;
        if (const std::optional<size_t> escapedParameter = parameterOwnValue(caught[i].first);
            escapedParameter.has_value()) {
            if (const gc_node_ref_t witness = shapeWitnessOfParameter(*escapedParameter);
                witness != rt::kInvalidNodeRef) {
                componentZero = zeroOfSpaceOf(draft, componentType, witness);
            }
        }
        if (componentZero == rt::kInvalidNodeRef) {
            componentZero = zeroOfSpaceOf(draft, componentType, rt::kInvalidNodeRef);
        }
        if (componentZero == rt::kInvalidNodeRef && roundsOfLoop != rt::kInvalidNodeRef &&
            componentType != nullptr &&
            componentType->code() == camel::core::type::TypeCode::Array) {
            // A sum over an array one element of which each round reads (the tangent
            // array a lifted loop walks): it has the rounds' length, so the zero takes
            // its shape from the numbers of the rounds.
            const auto *arrayOfSum = tt::as_ptr<ArrayType>(componentType);
            const camel::core::TangentSpace *element =
                camel::core::DerivativeRegistry::instance().findTangentSpace(
                    arrayOfSum->elemType());
            if (element != nullptr && element->zero.has_value()) {
                // `full([rounds], 0)`: the shape is the one-element list `[rounds]`,
                // which is `range(rounds, rounds + 1, 1)`.
                const gc_node_ref_t next = draft.addOperNode(
                    Type::Int64(),
                    nullptr,
                    camel::core::coreOperatorUri("op/add_l"));
                const std::array<gc_node_ref_t, 2> plusOne{
                    roundsOfLoop,
                    intConstantNode(walkCtx, 1)};
                draft.setNormInputs(next, plusOne);
                const std::array<gc_node_ref_t, 3> countUp{
                    roundsOfLoop,
                    next,
                    intConstantNode(walkCtx, 1)};
                // The shape is an `int[]` (`tensor:full` reads one), so it is the compiler's array
                // form of a step, not the range value `range(a, b, s)` is (design principles 5.4).
                const gc_node_ref_t shape = draft.addOperNode(
                    ArrayType::create(Type::Int64()),
                    nullptr,
                    camel::core::coreOperatorUri("range/ints"));
                draft.setNormInputs(shape, countUp);
                const gc_node_ref_t zeroElement = draft.materializeStaticValue(
                    *element->zero,
                    arrayOfSum->elemType(),
                    rt::kGCNodeFlagConstant);
                componentZero = draft.addOperNode(componentType, nullptr, "tensor:full");
                const std::array<gc_node_ref_t, 2> fullOf{shape, zeroElement};
                draft.setNormInputs(componentZero, fullOf);
            }
        }
        if (componentZero == rt::kInvalidNodeRef && roundsOfLoop != rt::kInvalidNodeRef &&
            componentType != nullptr &&
            componentType->code() == camel::core::type::TypeCode::Array) {
            // A sum over an array of records (or tuples) of numbers: `rounds` copies
            // of the element's zero, which is the aggregate of its members' zeros.
            Type *const elementOfSum = tt::as_ptr<ArrayType>(componentType)->elemType();
            const std::function<gc_node_ref_t(Type *)> zeroOfElement =
                [&](Type *elementType) -> gc_node_ref_t {
                if (elementType == nullptr) {
                    return rt::kInvalidNodeRef;
                }
                if (elementType->code() == camel::core::type::TypeCode::Struct ||
                    elementType->code() == camel::core::type::TypeCode::Tuple) {
                    const std::optional<size_t> members =
                        camel::core::type::tree::arity(elementType);
                    if (!members.has_value()) {
                        return rt::kInvalidNodeRef;
                    }
                    std::vector<gc_node_ref_t> zeros;
                    for (size_t member = 0; member < *members; ++member) {
                        const gc_node_ref_t zero =
                            zeroOfElement(camel::core::type::tree::childType(elementType, member));
                        if (zero == rt::kInvalidNodeRef) {
                            return rt::kInvalidNodeRef;
                        }
                        zeros.push_back(zero);
                    }
                    return aggregateOf(elementType, zeros);
                }
                const std::optional<slot_t> constant =
                    camel::core::zeroTangentConstantOf(elementType);
                if (constant.has_value()) {
                    return draft.materializeStaticValue(
                        *constant,
                        elementType,
                        rt::kGCNodeFlagConstant);
                }
                // A member whose type states its shape (`f32[4, 4]`) writes its own
                // zero.
                return zeroOfType(elementType, elementType);
            };
            if (const gc_node_ref_t zeroElement = zeroOfElement(elementOfSum);
                zeroElement != rt::kInvalidNodeRef &&
                elementOfSum->code() != camel::core::type::TypeCode::Float64 &&
                elementOfSum->code() != camel::core::type::TypeCode::Float32) {
                componentZero = draft.addOperNode(
                    componentType,
                    nullptr,
                    camel::core::coreOperatorUri("tangent/zeros_n"));
                const std::array<gc_node_ref_t, 2> zerosOf{zeroElement, roundsOfLoop};
                draft.setNormInputs(componentZero, zerosOf);
            }
        }
        if (componentZero == rt::kInvalidNodeRef && componentType != nullptr) {
            componentZero = zeroOfType(componentType, componentType);
            if (componentZero == rt::kInvalidNodeRef) {
                // A sum carried across the rounds starts at the rank-zero zero when
                // the type states no rank: its shape is what the rounds contribute.
                componentZero = zeroOfOpenRankSum(draft, componentType);
            }
        }
        // The same answer as above for the sums: a component whose zero the walk cannot
        // build is named here, where the entry would have been written, and not left to
        // the encoder to find as an empty reference.
        if (componentZero == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::State);
            os << " node=" << ref << " at=" << loopNorm.size() << " loop-caught=" << i << " type="
               << (componentType != nullptr ? componentType->toString() : std::string("none"))
               << " why=the-walk-has-no-zero-for-this-escaped-sums-component\n";
            return false;
        }
        loopNorm.push_back(componentZero);
    }
    draft.setNormInputs(loopNode, std::span<const gc_node_ref_t>(loopNorm));
    // The With inputs of a loop are the results of its parts and its round: the round
    // is a value of its own, and the body's state port is what the previous round left.
    // A loop with a condition part lists it between the two (`loop.cpp`,
    // `LoopView::bodyResult` / `condResult` / `roundPort`).
    if (condRegion == 0) {
        const gc_node_ref_t roundValue = draft.materializeStaticValue(
            camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(0),
            Type::Int64(),
            rt::kGCNodeFlagConstant);
        const std::array<gc_node_ref_t, 2> loopWith{regionResult, roundValue};
        draft.setWithInputs(loopNode, std::span<const gc_node_ref_t>(loopWith));
    } else {
        const gc_node_ref_t roundSlot =
            draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
        const std::array<gc_node_ref_t, 3> loopWith{
            regionResult,
            draft.region(condRegion).result,
            roundSlot};
        draft.setWithInputs(loopNode, std::span<const gc_node_ref_t>(loopWith));
    }
    if (carries || carriedCount > 1 || componentTypes.size() > 1) {
        // The loop's value is one cotangent per state followed by one sum per escaped
        // value, so each component goes where its own value's cotangent goes: a state's
        // cotangent to the value that state starts from, a sum to the value that
        // escaped. When those are the same value the two add, because both are
        // cotangents of it -- that is `answer=summed`. Different values get different
        // slots -- `answer=per-target` -- and nothing is added across values.
        const auto component = [&](uint32_t index) {
            // The component read is typed like the member it reads (a sum over an array
            // is an array, and reading it as a float is the same read `add_d` made).
            // The rule, the type it reads, and the defect an index with no type is, are
            // on `componentReadOf` in `transpose/walk.h`.
            return componentReadOf(walkCtx, componentTypes, loopNode, index);
        };
        for (size_t i = 0; i < stateCount; ++i) {
            if (stateComponent[i] == kNoComponent || stateInitials[i] == rt::kInvalidNodeRef) {
                continue;
            }
            addCotangent(
                stateInitials[i],
                component(static_cast<uint32_t>(roundComponent + stateComponent[i])));
        }
        for (size_t i = 0; i < caught.size(); ++i) {
            addCotangent(
                caught[i].first,
                component(static_cast<uint32_t>(roundComponent + carriedCount + i)));
        }
    } else {
        // One carried component and nothing escaped: the loop's value is that state's
        // cotangent, and it is the transposed function's whole answer **when the value
        // the state starts from is a parameter** -- the hand-written loop `thrice(x) =
        // loop s = x for i in 0..3` is the shape, and there one cotangent, in the
        // one-slot tuple the signature promises, is exactly right (handing the scalar
        // out unwrapped would take the process down when the graph is called).
        //
        // A state that starts at anything else answers no parameter, and the loop's
        // cotangent then has nowhere to land: the backward half `split` hands out
        // starts its tangent at the constant the lifted graph wrote, so its parameters
        // are the tangents the escapes carry, and a half that escaped nothing is a
        // function no parameter reaches. Answering the loop there named a cotangent for
        // a value no parameter is -- `h(x) = loop s = 0.0 for i in [1,2,3,4] do s
        // + 2.0` answered `1.0` for a derivative of `0.0` -- so the loop is not the
        // answer. The reference answers zero instead, which is the same reading the
        // straight-line case takes ("a parameter the body never reads
        // answers a zero cotangent, not a refusal"): the parameter is not read, so
        // it has no influence, so its cotangent is zero. The answer is therefore built
        // from the parameters the walk reached, the way every other transposition
        // builds it, and a parameter nothing delivered to keeps the zero the tail
        // already writes for it.
        // The single carried state is the one the answer comes from; a state the loop
        // carries unchanged (the iterator, the done flag) answers no parameter.
        const size_t singleState = carriedStates.empty() ? 0 : carriedStates.front();
        const gc_node_ref_t initial =
            singleState < stateInitials.size() ? stateInitials[singleState] : rt::kInvalidNodeRef;
        if (initial != rt::kInvalidNodeRef) {
            addCotangent(initial, loopNode);
        }
        const camel::runtime::GCNode *const start =
            initial < nodeCount ? function->node(initial) : nullptr;
        if (start != nullptr && start->kind == rt::GCNodeKind::Port) {
            // The member type is the loop's own (`loopType`: the state's cotangent
            // space, or the tuple of the states' and the sums' spaces). Asking the
            // *source* graph for it by the draft's ref would read whatever source node
            // sits at that index -- a different value with a type of its own.
            result = tupleOf({loopNode}, {loopType}).first;
        } else {
            // Nothing reaches that value, so nothing the loop did can reach a
            // parameter, so the loop answers the zero of its cotangent space: the same
            // reading the straight-line case takes ("a parameter the body
            // never reads answers a zero cotangent, not a refusal"), read for a loop. A
            // member carries its closure whatever its answer reads -- a zero answer is
            // a constant and the closure is still filled -- so there is no refusal
            // here. The test is not whether the member carries a closure (`closureOf`),
            // which would refuse the half `vjp` hands out: that half carries the loop's
            // tape and is exactly the shape the zero is for.
            //
            // The constant is not written here. `result` stays invalid, and the answer
            // is built by the walk below exactly as every other transposition builds
            // it: one value per parameter the walk reached, each read from that
            // parameter's own cotangent slot, wrapped in the tuple the signature
            // promises (`(float,)` for one parameter). A
            // constant written here instead would take the *loop's* cotangent type for
            // the answer's: the slot holds the answer's type, so the value has to be
            // the answer's too -- a bare scalar in a slot or a tuple on its way into a
            // tuple is what would take the process down, and the loop's
            // cotangent type is not even a question this graph can answer (the ref is a
            // node of the draft, the types belong to the source).
        }
    }
    return true;
}

} // namespace camel::transforms
