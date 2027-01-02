// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A left fold as a loop (`fold_loop.h`). The function's new version is opened and edited in place:
 * the loop is built where the fold stands, the fold's function is spliced into the loop's round,
 * and the fold is replaced by the loop. Every other node is the function's own, in its region and
 * with its waits; nothing is copied.
 */

#include "fold_loop.h"

#include "camel/core/rtdata/func.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "statement_facts.h"

#include <array>
#include <span>
#include <string>
#include <vector>

namespace camel::transforms {

using rt::gc_node_ref_t;
using rt::GraphId;

namespace {

FoldLoop notRewritten(std::string why) {
    FoldLoop none;
    none.why = std::move(why);
    return none;
}

// The library's `fold` over an array, as an instance the program made for its callback: the graph
// the call names is `prelude::fold<...>`, and the call hands it the array, the function and the
// first value.
constexpr const char *kFoldInstancePrefix = "prelude::fold<";

} // namespace

FoldLoop foldLoopOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    if (program == nullptr || function.funcType() == nullptr) {
        return notRewritten("");
    }
    // The first fold the function holds.
    gc_node_ref_t fold = rt::kInvalidNodeRef;
    for (gc_node_ref_t ref = 0; ref < function.nodeCount(); ++ref) {
        const rt::GCNode *node = function.node(ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Func) {
            continue;
        }
        const rt::GCGraph *named =
            program->calleeOf(program->enclosingTable(function), function, ref);
        if (named != nullptr && named->name().rfind(kFoldInstancePrefix, 0) == 0) {
            fold = ref;
            break;
        }
    }
    if (fold == rt::kInvalidNodeRef) {
        return notRewritten("");
    }
    if (!function.closureNodes().empty()) {
        return notRewritten("the function reads values it captured");
    }
    // The loop form moves the fold into a region, and a statement written beside the computation
    // would not move with it: a function with an effect is left as it is.
    if (holdsAStatement(function)) {
        return notRewritten("the function has an effect");
    }
    const std::span<const gc_node_ref_t> sequences = function.normInputsOf(fold);
    const std::span<const gc_node_ref_t> handed    = function.withInputsOf(fold);
    if (sequences.size() != 1 || handed.size() != 2) {
        return notRewritten("the fold does not take one sequence, a function and a first value");
    }
    const gc_node_ref_t sequence = sequences[0];
    const gc_node_ref_t step     = handed[0];
    const gc_node_ref_t initial  = handed[1];
    // The function the fold calls is written where the fold is: a function value constant of its
    // own, with nothing it captures.
    const rt::GCNode *stepNode = step < function.nodeCount() ? function.node(step) : nullptr;
    if (stepNode == nullptr || stepNode->kind != rt::GCNodeKind::Data) {
        return notRewritten("the fold's function is not a function value written there");
    }
    const std::span<const slot_t> slots = function.staticSlots();
    const std::ptrdiff_t at             = -static_cast<std::ptrdiff_t>(stepNode->dataIndex);
    if (at <= 0 || static_cast<size_t>(at) >= slots.size()) {
        return notRewritten("the fold's function is not a function value written there");
    }
    const auto *stepFunction = camel::core::rtdata::fromSlot<const ::Function *>(slots[at]);
    if (stepFunction == nullptr ||
        (stepFunction->tuple() != nullptr && stepFunction->tuple()->size() != 0)) {
        return notRewritten("the fold's function captures values");
    }
    const GraphId calleeId =
        stepFunction->graph() != nullptr ? stepFunction->graph()->id() : GraphId::Invalid;
    const rt::GCGraph *callee = rt::isValid(calleeId) ? program->graph(calleeId) : nullptr;
    if (callee == nullptr || !callee->closureNodes().empty() || callee->normPorts().size() != 2 ||
        !callee->view().ports(camel::graph::PortGroup::Context).empty()) {
        return notRewritten("the fold's function does not take an accumulator and an element");
    }
    if (holdsAStatement(*callee)) {
        return notRewritten("the fold's function has an effect");
    }

    // The new version of the function, with the loop built where the fold stands and the fold's
    // function spliced into the loop's round.
    rt::GraphBuildSession session(context, program);
    rt::GraphTransaction &tx = session.open(function);
    // The loop is written where the fold stood and is made to stand for it: when it replaces the
    // fold it takes the fold's place in the chain, the order edges written at it, what waits on it
    // and the names it holds (`replace`). What the fold waited for is what the loop waits for, so a
    // fault ahead of the fold is still reported ahead of the loop.
    rt::At where             = tx.at(fold);
    where.standsFor          = fold;
    const gc_node_ref_t loop = tx.loop(
        where,
        sequence,
        initial,
        [&tx, calleeId](const rt::LoopRound &round) -> gc_node_ref_t {
            const std::array<gc_node_ref_t, 2> arguments{round.state, round.element};
            const gc_node_ref_t call = tx.call(round.at, calleeId, arguments);
            if (call == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            return tx.inlineCall(call);
        });
    if (loop == rt::kInvalidNodeRef) {
        return notRewritten("the fold is not a loop over a collection");
    }
    if (tx.replace(fold, loop) != rt::GraphTransaction::Refusal::None) {
        return notRewritten("the fold cannot be replaced by its loop");
    }
    // A fold the graph hands out keeps its node when it is replaced (the graph's name for the value
    // moves to the loop); the fold is taken out so the graph holds its loop alone.
    if (tx.erase(fold) != rt::GraphTransaction::Refusal::None) {
        return notRewritten("the fold stays in the graph beside its loop");
    }
    const rt::Program *committed = session.commit();
    FoldLoop made;
    made.graph   = session.graph(tx.id());
    made.program = rt::ProgramHold(*context, committed);
    return made;
}

} // namespace camel::transforms
