// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A construction that refuses leaves nothing: the node it was making, the nodes its arms, rounds
 * and close hook wrote, and the regions it opened are gone, and the draft is left at the place it
 * was handed (the promise `copy` makes). The control of each side, in the same harness, is the same
 * construction accepted afterwards: a witness that could not build would print the refusal side
 * too.
 *
 * The second reading is `pick`'s close hook: it is handed the arm regions and the arm results,
 * writes what the pick's type needs in those regions, answers the arm results and the pick's type,
 * and the pick's type, its inputs and its arm regions' results are what the hook answered. A hook
 * that answers no type, or results that are not live nodes of the arm regions, refuses the whole
 * pick and leaves nothing.
 *
 * The third is the reason `replace` and `erase` answer with: the graph's questions about an edit
 * are asked once, in the transaction, and its answer says which question refused.
 */

#include "camel/passes/test/txn_refusal.h"

#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph_txn.h"

#include <format>
#include <string_view>
#include <vector>

using namespace camel::runtime;

namespace {

using camel::core::type::Type;

void say(std::ostream &os, std::string_view line) { os << "[TXN_REFUSAL] " << line << "\n"; }

int liveNodes(const GraphDraft &draft) {
    int live = 0;
    for (gc_node_ref_t id = 1; id < draft.nodeSlotCount(); ++id) {
        if (draft.alive(id)) {
            ++live;
        }
    }
    return live;
}

int liveRegions(const GraphDraft &draft) {
    int live = 0;
    for (uint32_t r = 1; r < draft.regionCount(); ++r) {
        if (draft.region(r).kind != GCRegionKind::Dead) {
            ++live;
        }
    }
    return live;
}

/// A value node of the type, in the region the draft is inserting into: inside a pick's arm that is
/// the arm's region, inside a loop's round the body's, and the body otherwise.
gc_node_ref_t valueNode(GraphTransaction &transaction, Type *type) {
    return transaction.edit().addNode(
        DraftNodeInit{.dataType = type, .kind = GCNodeKind::Oper});
}

/// Whether the draft is what it was before the construction: the same live nodes and live regions,
/// every node made since `first` gone, and the place it inserts into its own again.
bool nothingLeft(
    const GraphDraft &draft, int nodesBefore, int regionsBefore, gc_node_ref_t first) {
    if (liveNodes(draft) != nodesBefore || liveRegions(draft) != regionsBefore ||
        draft.insertRegion() != 0) {
        return false;
    }
    for (gc_node_ref_t id = first; id < draft.nodeSlotCount(); ++id) {
        if (draft.alive(id)) {
            return false;
        }
    }
    return true;
}

void pickRefusalLeavesNothing(std::ostream &os) {
    auto transaction = GraphTransaction::open(static_cast<GraphId>(1));
    auto &draft       = transaction->edit();
    Type *const type  = Type::Int64();
    const gc_node_ref_t selector = valueNode(*transaction, type);
    const gc_node_ref_t first    = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const int nodesBefore        = liveNodes(draft);
    const int regionsBefore      = liveRegions(draft);
    const gc_node_ref_t refused  = transaction->pick(
        transaction->at(selector), selector, 2,
        [&](size_t arm, const At &) -> gc_node_ref_t {
            (void)valueNode(*transaction, type);
            if (arm == 1) {
                // A choice inside the arm that is made and then the arm refuses: the inner choice,
                // its arm and what its arm wrote go with the outer one.
                const At armAt{.region = draft.insertRegion(), .origin = 0};
                const gc_node_ref_t inner = transaction->pick(
                    armAt, selector, 1,
                    [&](size_t, const At &) -> gc_node_ref_t {
                        return valueNode(*transaction, type);
                    },
                    type);
                if (inner == kInvalidNodeRef) {
                    return kInvalidNodeRef;
                }
            }
            return kInvalidNodeRef;
        },
        type);
    say(
        os,
        std::format(
            "pick_refusal_nothing_left={}",
            refused == kInvalidNodeRef &&
                    nothingLeft(draft, nodesBefore, regionsBefore, first)
                ? 1
                : 0));

    // The control: the draft still builds a choice that is kept.
    const gc_node_ref_t pick = transaction->pick(
        transaction->at(selector), selector, 2,
        [&](size_t, const At &) -> gc_node_ref_t { return valueNode(*transaction, type); }, type);
    say(os, std::format("pick_after_refusal={}", pick != kInvalidNodeRef && draft.alive(pick) ? 1 : 0));
}

void loopRefusalLeavesNothing(std::ostream &os) {
    auto transaction = GraphTransaction::open(static_cast<GraphId>(1));
    auto &draft       = transaction->edit();
    Type *const type  = Type::Int64();
    const gc_node_ref_t sequence = valueNode(*transaction, camel::core::type::ArrayType::create(type));
    const gc_node_ref_t initial  = valueNode(*transaction, type);
    const gc_node_ref_t first    = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const int nodesBefore        = liveNodes(draft);
    const int regionsBefore      = liveRegions(draft);
    const gc_node_ref_t refused  = transaction->loop(
        transaction->at(sequence), sequence, initial,
        [&](const LoopRound &) -> gc_node_ref_t {
            (void)valueNode(*transaction, type);
            return kInvalidNodeRef;
        });
    say(
        os,
        std::format(
            "loop_refusal_nothing_left={}",
            refused == kInvalidNodeRef &&
                    nothingLeft(draft, nodesBefore, regionsBefore, first)
                ? 1
                : 0));

    const gc_node_ref_t loop = transaction->loop(
        transaction->at(sequence), sequence, initial,
        [&](const LoopRound &) -> gc_node_ref_t { return valueNode(*transaction, type); });
    say(os, std::format("loop_after_refusal={}", loop != kInvalidNodeRef && draft.alive(loop) ? 1 : 0));
}

void eachRefusalLeavesNothing(std::ostream &os) {
    auto transaction = GraphTransaction::open(static_cast<GraphId>(1));
    auto &draft       = transaction->edit();
    Type *const type  = Type::Int64();
    const gc_node_ref_t space = valueNode(*transaction, camel::core::type::ArrayType::create(type));
    Type *const elementTypes[1] = {type};
    const std::span<camel::core::type::Type *const> elements(elementTypes, 1);
    const std::span<const gc_node_ref_t> spaces(&space, 1);
    const gc_node_ref_t first   = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const int nodesBefore       = liveNodes(draft);
    const int regionsBefore     = liveRegions(draft);
    const gc_node_ref_t refused = transaction->each(
        transaction->at(space), GCEachBody{}, spaces, elements,
        [&](const EachRound &) -> gc_node_ref_t {
            (void)valueNode(*transaction, type);
            return kInvalidNodeRef;
        });
    say(
        os,
        std::format(
            "each_refusal_nothing_left={}",
            refused == kInvalidNodeRef &&
                    nothingLeft(draft, nodesBefore, regionsBefore, first)
                ? 1
                : 0));

    const gc_node_ref_t each = transaction->each(
        transaction->at(space), GCEachBody{}, spaces, elements,
        [&](const EachRound &) -> gc_node_ref_t { return valueNode(*transaction, type); });
    say(os, std::format("each_after_refusal={}", each != kInvalidNodeRef && draft.alive(each) ? 1 : 0));
}

/// A hook's answer: the arm regions' results move to nodes the hook writes there and the pick's
/// type is the hook's. The hook is told to write into an arm region and must not leave the draft
/// inserting there.
void pickClose(std::ostream &os) {
    auto transaction = GraphTransaction::open(static_cast<GraphId>(2));
    auto &draft       = transaction->edit();
    Type *const armType   = Type::Int64();
    Type *const closeType = Type::Float32();
    const gc_node_ref_t selector = valueNode(*transaction, armType);
    gc_node_ref_t result0        = kInvalidNodeRef;
    gc_node_ref_t result1        = kInvalidNodeRef;
    uint32_t arm0                = 0;
    uint32_t arm1                = 0;
    const gc_node_ref_t pick     = transaction->pick(
        transaction->at(selector), selector, 2,
        [&](size_t, const At &) -> gc_node_ref_t { return valueNode(*transaction, armType); },
        nullptr,
        [&](std::span<const uint32_t> armRegions,
            std::vector<gc_node_ref_t> &results) -> Type * {
            arm0 = armRegions[0];
            arm1 = armRegions[1];
            draft.setInsertRegion(arm0);
            result0 = valueNode(*transaction, closeType);
            draft.setInsertRegion(arm1);
            result1 = valueNode(*transaction, closeType);
            results[0] = result0;
            results[1] = result1;
            return closeType;
        });
    bool kept = pick != kInvalidNodeRef && draft.alive(pick);
    if (kept) {
        const std::span<const gc_node_ref_t> inputs = draft.normInputsOf(pick);
        kept = draft.header(pick)->dataType == closeType && inputs.size() == 3 &&
               inputs[0] == selector && inputs[1] == result0 && inputs[2] == result1 &&
               draft.region(arm0).kind == GCRegionKind::Arm && draft.region(arm0).owner == pick &&
               draft.region(arm0).result == result0 && draft.region(arm1).owner == pick &&
               draft.region(arm1).result == result1 && draft.insertRegion() == 0;
    }
    say(os, std::format("pick_close_results={}", kept ? 1 : 0));

    const int nodesBefore    = liveNodes(draft);
    const int regionsBefore  = liveRegions(draft);
    const gc_node_ref_t first = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const gc_node_ref_t noType = transaction->pick(
        transaction->at(selector), selector, 1,
        [&](size_t, const At &) -> gc_node_ref_t { return valueNode(*transaction, armType); },
        armType,
        [&](std::span<const uint32_t> armRegions,
            std::vector<gc_node_ref_t> &) -> Type * {
            draft.setInsertRegion(armRegions[0]);
            (void)valueNode(*transaction, armType);
            return nullptr;
        });
    say(
        os,
        std::format(
            "pick_close_refusal_nothing_left={}",
            noType == kInvalidNodeRef && nothingLeft(draft, nodesBefore, regionsBefore, first)
                ? 1
                : 0));

    const int nodesBeforeWrong    = liveNodes(draft);
    const int regionsBeforeWrong  = liveRegions(draft);
    const gc_node_ref_t firstWrong = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const gc_node_ref_t wrongRegion = transaction->pick(
        transaction->at(selector), selector, 2,
        [&](size_t, const At &) -> gc_node_ref_t { return valueNode(*transaction, armType); },
        armType,
        [&](std::span<const uint32_t> armRegions,
            std::vector<gc_node_ref_t> &results) -> Type * {
            // A node of the body is alive, and is not a node of the arm region it would hand on.
            results[0] = selector;
            (void)armRegions;
            return armType;
        });
    say(
        os,
        std::format(
            "pick_close_wrong_region_nothing_left={}",
            wrongRegion == kInvalidNodeRef &&
                    nothingLeft(draft, nodesBeforeWrong, regionsBeforeWrong, firstWrong)
                ? 1
                : 0));

    const int nodesBeforeInvalid    = liveNodes(draft);
    const int regionsBeforeInvalid  = liveRegions(draft);
    const gc_node_ref_t firstInvalid = static_cast<gc_node_ref_t>(draft.nodeSlotCount());
    const gc_node_ref_t invalidResult = transaction->pick(
        transaction->at(selector), selector, 2,
        [&](size_t, const At &) -> gc_node_ref_t { return valueNode(*transaction, armType); },
        armType,
        [&](std::span<const uint32_t>,
            std::vector<gc_node_ref_t> &results) -> Type * {
            results[0] = kInvalidNodeRef;
            return armType;
        });
    say(
        os,
        std::format(
            "pick_close_invalid_result_nothing_left={}",
            invalidResult == kInvalidNodeRef &&
                    nothingLeft(draft, nodesBeforeInvalid, regionsBeforeInvalid, firstInvalid)
                ? 1
                : 0));
}

/// The reasons `replace` and `erase` hand back, and the graph left as the refusal found it.
void editReasons(std::ostream &os) {
    auto transaction = GraphTransaction::open(static_cast<GraphId>(3));
    auto &draft       = transaction->edit();
    Type *const type  = Type::Int64();
    // `b` reads `a`: `b` is computed from `a`, so neither takes the other's place, and `a` is read
    // while `b` is there and free once it is gone.
    const gc_node_ref_t a = valueNode(*transaction, type);
    const gc_node_ref_t b = valueNode(*transaction, type);
    const gc_node_ref_t readA[1] = {a};
    draft.setNormInputs(b, readA);
    bool reasons = transaction->replace(a, a) == GraphTransaction::Refusal::ItsDependent &&
                   transaction->replace(a, b) == GraphTransaction::Refusal::ItsDependent &&
                   transaction->erase(a) == GraphTransaction::Refusal::Read;
    reasons = reasons && transaction->erase(b) == GraphTransaction::Refusal::None &&
              transaction->erase(a) == GraphTransaction::Refusal::None &&
              transaction->erase(a) == GraphTransaction::Refusal::NotANode &&
              transaction->replace(a, b) == GraphTransaction::Refusal::NotANode;
    say(os, std::format("edit_reasons={}", reasons ? 1 : 0));

    // A value the graph hands out is replaced without being taken out, and erased only once the
    // graph names the replacement; a GATE anchor with no normal input hands out no value at all.
    const gc_node_ref_t x = valueNode(*transaction, type);
    const gc_node_ref_t y = valueNode(*transaction, type);
    draft.setExitNode(x);
    const bool anchorEraseRefused = transaction->erase(x) == GraphTransaction::Refusal::Anchored;
    const bool anchoredReplace    = transaction->replace(x, y) == GraphTransaction::Refusal::None &&
                                 draft.exitNode() == y && draft.alive(x);
    const bool anchorNowFree = transaction->erase(x) == GraphTransaction::Refusal::None;
    const gc_node_ref_t gate = draft.addNode(DraftNodeInit{.kind = GCNodeKind::Gate});
    draft.setExitNode(gate);
    const bool gateRefused = transaction->replace(gate, y) == GraphTransaction::Refusal::Anchored;
    say(
        os,
        std::format(
            "anchor_rules={}",
            anchorEraseRefused && anchoredReplace && anchorNowFree && gateRefused ? 1 : 0));
}

} // namespace

const Function *TxnRefusalTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    pickRefusalLeavesNothing(os);
    loopRefusalLeavesNothing(os);
    eachRefusalLeavesNothing(os);
    pickClose(os);
    editReasons(os);
    say(os, "ok");
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(txnRefusalKernel, kTxnRefusalTestPass, camel::execute::makePass<TxnRefusalTestPass>());
