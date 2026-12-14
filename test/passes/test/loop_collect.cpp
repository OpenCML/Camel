// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The passes of loop_collect.h.
 */

#include "camel/passes/test/loop_collect.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/loop.h"
#include "camel/utils/assert.h"
#include "camel/utils/log.h"

#include <array>
#include <format>
#include <span>
#include <utility>
#include <vector>
#include "camel/core/operator_names.h"

namespace {

using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::DraftEdgeKind;
using camel::runtime::PortRole;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GraphTransaction;
using camel::runtime::kInvalidNodeRef;
using camel::runtime::LoopView;
using camel::runtime::RuntimeGraphDraftSession;

gc_node_ref_t addAccs(
    GraphTransaction &transaction, gc_node_ref_t tuple, Type *type, uint32_t index) {
    auto &draft              = transaction.edit();
    const gc_node_ref_t node = draft.addMemberReadNode(type, index);
    draft.setNormInputs(node, std::span<const gc_node_ref_t>(&tuple, 1));
    return node;
}

gc_node_ref_t addOper(
    GraphTransaction &transaction, Type *type, std::string_view uri,
    std::span<const gc_node_ref_t> inputs) {
    auto &draft              = transaction.edit();
    const gc_node_ref_t node = draft.addOperNode(type, nullptr, uri);
    draft.setNormInputs(node, inputs);
    return node;
}

gc_node_ref_t addInt(GraphTransaction &transaction, int64_t value) {
    return transaction.edit().materializeStaticValue(
        camel::core::rtdata::toSlot<int64_t>(value), Type::Int64());
}

/// The value of the LOOP node after the rewrite: (state…, one array per slot), the slots the loop
/// already collected before the two this pass adds.
Type *collectedValueType(
    const std::vector<Type *> &stateTypes, const std::vector<Type *> &slotElems) {
    std::vector<Type *> components = stateTypes;
    for (Type *elem : slotElems) {
        components.push_back(ArrayType::create(elem));
    }
    return TupleType::create(std::move(components));
}

/// Counts what one pass changed; the caller commits when it is not zero.
size_t rewriteGraph(RuntimeGraphDraftSession &session, GCGraph *owner, bool summary) {
    std::vector<gc_node_ref_t> loops;
    for (gc_node_ref_t id = 0; id < owner->nodeCount(); ++id) {
        const auto *node = owner->node(id);
        if (node != nullptr && node->kind == camel::runtime::GCNodeKind::Loop) {
            loops.push_back(id);
        }
    }

    size_t changed = 0;
    for (gc_node_ref_t id : loops) {
        const LoopView view(*owner, id);
        // The slots the loop already collects keep their places: the body gives this round's value
        // for each of them where it already does, and the two this pass adds follow at the end.
        const size_t s = view.collectionCount();
        bool bodyGivesSlots = true;
        for (size_t c = 0; c < s; ++c) {
            bodyGivesSlots = bodyGivesSlots && view.collectionSlotValue(c) != kInvalidNodeRef;
        }
        if (!bodyGivesSlots) {
            CAMEL_LOG_DEBUG_S(
                "LoopCollect",
                "the loop at origin {} in graph {} collects {} slot(s) but its body does not give "
                "their values; it is left as it is",
                owner->nodeOrigin(id),
                owner->name(),
                s);
            continue;
        }
        // The summary form is (state, len, len): it is defined for a loop whose state is one value and
        // that collects nothing beside these two slots. A loop with more -- a stream's (stream, done,
        // state), a state the program wrote as two, a loop whose value already carries collected
        // slots -- is left exactly as the program wrote it, because the form has no place for them and
        // a reader of the loop's value reads the places it has. Leaving it alone is what this pass may
        // do and refusing is not: it runs on legal programs, and a shape it does not summarize is not
        // a program that failed (an optimization never makes a legal program fail). Nothing is printed
        // for it either: a pass that did not fire is not news the program's output carries.
        if (summary && (view.stateCount() != 1 || s != 0)) {
            CAMEL_LOG_DEBUG_S(
                "LoopCollect",
                "the summary form is (state, len, len); the loop at origin {} in graph {} has {} "
                "state value(s) and {} collected slot(s), and is left as it is",
                owner->nodeOrigin(id),
                owner->name(),
                view.stateCount(),
                s);
            continue;
        }
        const uint64_t origin = owner->nodeOrigin(id);
        const size_t k        = view.stateCount();
        // A tape holds one value per round. A round of a loop the plan answers in place for its
        // state (`runtime::planLoopStateReuse`) writes the array the next round grows, so an entry
        // that carried that array would show the final state in every position. An entry that
        // carries a prefix view of the array (`camel::execute::detail::tapeEntryOf`) shows the
        // prefix its own round ended with, so the copying form is what the tape needs only when a
        // value it holds cannot be viewed -- an array whose elements are not pure data
        // (`arrayStorageFor`). The program is legal either way, so this is a fallback and not a
        // refusal (design principles: an optimization never makes a legal program fail).
        const auto holdsViews = [](const Type *held) {
            return held != nullptr &&
                   held->code() == camel::core::type::TypeCode::Array &&
                   camel::core::type::arrayStorageFor(
                       static_cast<const ArrayType *>(held)->elemType()) ==
                       camel::core::type::ArrayStorage::Compact;
        };
        bool entriesAreViews = holdsViews(view.stateType(0));
        for (size_t c = 0; c < s && entriesAreViews; ++c) {
            entriesAreViews = holdsViews(view.collectionElemType(c));
        }
        auto &transaction = session.edit(owner);
        auto &body        = transaction.edit();
        const gc_node_ref_t loopId = body.draftIdOfSourceRef(id);
        ASSERT(loopId != kInvalidNodeRef, "A LOOP node is not in its graph's draft.");
        const uint32_t bodyRegion = body.loopRegionOf(loopId, camel::runtime::GCRegionKind::LoopBody);
        if (!entriesAreViews) {
            camel::runtime::fallBackToCopyingUpdates(body, bodyRegion);
        }
        // What the body gets is written in its region.
        body.setInsertRegion(bodyRegion);
        std::vector<Type *> stateTypes;
        for (size_t j = 0; j < k; ++j) {
            stateTypes.push_back(view.stateType(j));
        }
        Type *const elem      = stateTypes.front();
        const bool increments = elem != nullptr && elem->equals(Type::Int64());

        // The body: the state values, the value each slot the loop already collects gets this round,
        // then the two this pass adds -- next_state_0 and next_state_0 + 1.
        const gc_node_ref_t produced = body.draftIdOfSourceRef(view.nextState());
        ASSERT(produced != kInvalidNodeRef, "A LOOP body's result is not in its draft.");
        std::vector<Type *> slotElems;
        for (size_t c = 0; c < s; ++c) {
            slotElems.push_back(view.collectionElemType(c));
        }
        const bool bodyResultIsTuple = k > 1 || s > 0;
        std::vector<gc_node_ref_t> values;
        for (size_t j = 0; j < k; ++j) {
            values.push_back(
                bodyResultIsTuple
                    ? addAccs(transaction, produced, stateTypes[j], static_cast<uint32_t>(j))
                    : produced);
        }
        for (size_t c = 0; c < s; ++c) {
            const gc_node_ref_t kept = body.draftIdOfSourceRef(view.collectionSlotValue(c));
            ASSERT(kept != kInvalidNodeRef, "A collecting LOOP's body does not give a slot's value.");
            values.push_back(kept);
        }
        const gc_node_ref_t slot0 = values.front();
        const gc_node_ref_t slot1 = increments
                                        ? addOper(
                                              transaction,
                                              Type::Int64(),
                                              camel::core::coreOperatorUri("op/add_l"),
                                              std::array<gc_node_ref_t, 2>{
                                                  slot0, addInt(transaction, 1)})
                                        : slot0;
        values.push_back(slot0);
        values.push_back(slot1);
        slotElems.push_back(elem);
        slotElems.push_back(elem);

        std::vector<Type *> bodyComponents = stateTypes;
        for (Type *slotElem : slotElems) {
            bodyComponents.push_back(slotElem);
        }
        auto *const bodyType       = TupleType::create(std::move(bodyComponents));
        auto *const empty = ::Tuple::create(static_cast<size_t>(k) + slotElems.size(),
                                            camel::core::mm::autoSpace());
        const gc_node_ref_t source = body.materializeStaticValue(
            camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(empty),
            bodyType);
        const gc_node_ref_t fill = body.addConstruction(bodyType, source, values);
        body.setNodeOrigin(fill, origin);
        body.setInsertRegion(0);
        // The result of the body is the node's first With input.
        std::vector<gc_node_ref_t> results(body.withInputsOf(loopId).begin(), body.withInputsOf(loopId).end());
        results[0] = fill;
        body.setWithInputs(loopId, results);

        // The node: its value is the state and one array per slot, the ones it already collected
        // and the two the pass added.
        auto &ownerDraft      = body;
        const gc_node_ref_t draftId = loopId;
        Type *const valueType = collectedValueType(stateTypes, slotElems);
        ownerDraft.setNodeDataType(draftId, valueType);
        ownerDraft.setNodeDataIndex(draftId, ownerDraft.allocateRuntimeSlot(valueType));
        const uint32_t slotCount = static_cast<uint32_t>(slotElems.size());
        ownerDraft.setLoopCollectionCount(draftId, slotCount);

        if (summary) {
            // The loop's users keep seeing a compact value: (state, len(tape0), len(tape1)).
            // The original users are recorded before the projection itself uses the node.
            std::vector<gc_node_ref_t> normUsers(
                ownerDraft.normUsersOf(draftId).begin(),
                ownerDraft.normUsersOf(draftId).end());
            std::vector<gc_node_ref_t> withUsers(
                ownerDraft.withUsersOf(draftId).begin(),
                ownerDraft.withUsersOf(draftId).end());
            const bool isOutput = ownerDraft.outputNode() == draftId;
            const bool isExit   = ownerDraft.exitNode() == draftId;
            const bool isReturn = ownerDraft.returnNode() == draftId;

            const auto *const valueTuple = static_cast<const TupleType *>(valueType);
            const uint32_t firstAdded    = static_cast<uint32_t>(k + s);
            const gc_node_ref_t state    = addAccs(transaction, draftId, stateTypes.front(), 0);
            const gc_node_ref_t tape0 =
                addAccs(transaction, draftId, valueTuple->typeAt(firstAdded), firstAdded);
            const gc_node_ref_t tape1 =
                addAccs(transaction, draftId, valueTuple->typeAt(firstAdded + 1), firstAdded + 1);
            const gc_node_ref_t len0 = addOper(
                transaction,
                Type::Int64(),
                camel::core::coreOperatorUri("struct/len_arr"),
                std::span<const gc_node_ref_t>(&tape0, 1));
            const gc_node_ref_t len1 = addOper(
                transaction,
                Type::Int64(),
                camel::core::coreOperatorUri("struct/len_arr"),
                std::span<const gc_node_ref_t>(&tape1, 1));
            std::vector<Type *> summaryTypes{stateTypes.front(), Type::Int64(), Type::Int64()};
            auto *const summaryType           = TupleType::create(std::move(summaryTypes));
            auto *const summaryEmpty          = ::Tuple::create(3, camel::core::mm::autoSpace());
            const gc_node_ref_t summarySource = ownerDraft.materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(summaryEmpty),
                summaryType);
            const std::array<gc_node_ref_t, 3> summaryValues{state, len0, len1};
            const gc_node_ref_t summary =
                ownerDraft.addConstruction(summaryType, summarySource, summaryValues);
            ownerDraft.setNodeOrigin(summary, origin);

            for (gc_node_ref_t user : normUsers) {
                ownerDraft.replaceInput(DraftEdgeKind::Data, user, draftId, summary);
            }
            for (gc_node_ref_t user : withUsers) {
                ownerDraft.replaceInput(DraftEdgeKind::Data, user, draftId, summary, PortRole::Context);
            }
            if (isOutput) {
                ownerDraft.setOutputNode(summary);
            }
            if (isExit) {
                ownerDraft.setExitNode(summary);
            }
            if (isReturn) {
                ownerDraft.setReturnNode(summary, ownerDraft.returnKind());
            }
        }
        ++changed;
    }
    return changed;
}

const camel::runtime::Program *applyCollect(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    bool summary) {
    if (program == nullptr) {
        return program;
    }
    RuntimeGraphDraftSession session(context, program);
    const std::vector<GCGraph *> graphs = session.collectReachableRuntimeGraphs();
    size_t rewrites                     = 0;
    for (auto *owner : graphs) {
        rewrites += rewriteGraph(session, owner, summary);
    }
    return rewrites == 0 ? program : session.commit();
}

} // namespace

const camel::runtime::Program *
LoopCollectTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return applyCollect(context_, program, false);
}

const camel::runtime::Program *
LoopCollectSummaryTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return applyCollect(context_, program, true);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(loopCollectKernel, kLoopCollectTestPass, camel::execute::makePass<LoopCollectTestPass>());
CAMEL_PASS_KERNEL(loopCollectSummaryKernel, kLoopCollectSummaryTestPass, camel::execute::makePass<LoopCollectSummaryTestPass>());

