// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a back end does with a node of each kind: whether the kind is a step of the program, and
 * which counter a reading of a run adds it to.
 *
 * **Two readers, each with its own question.** A back end asks the kind two things about every
 * node. `std::stats` asks which counter a node belongs to -- an operator, a call, a branch, a
 * loop, a repetition, a closure -- and a kind it did not name was counted as nothing, silently:
 * a `switch` with a `default:` has no way to say which kinds the fallback is for, so a kind added
 * to the enum would have been counted as none of them and nothing would have said so. The
 * debugger asks, for every node, whether it runs, to decide which lines executed; `std::cpp`'s
 * emitter asks the same from the other side, whether a node is a filler it may pass over while
 * looking for the last thing to lower. Each reader kept its own list of the kinds that do not
 * run, and the two lists had to be kept in step by hand.
 *
 * **What a step is.** A node that does work of its own -- an operator, a call, a function, a
 * branch, a loop, a repetition, a binding -- is a step. A value, a port and a gate carry a value
 * through and do nothing of their own: the wait a gate makes is the order's. A removed place
 * (`Dead`) is never visited by either reader, so it keeps the answer both readers' fallbacks gave
 * -- a step, counted as nothing -- rather than a fourth answer nothing distinguishes.
 *
 * **Why the table is data and not a `switch`.** A `switch` over the kind is exactly what the
 * kind-count reading (`scripts/check-node-kind-switch.mjs`) counts as a place that branches on the
 * kind; the places that list the kinds instead of branching are the two files it treats as the
 * kinds' home. So this table is data and a reader asks it. A kind added to the enum arrives
 * without a row and gets the fallback, the answer both readers gave it before this table; the
 * asserts at the end pin every row, and the row count is what a reader notices when one goes.
 *
 * **Where it lives.** Every reader is a back end, or a tool built on the library's execution
 * support, so the table is stated beside `camel/execute/shaped_operators.h`, which is the same
 * kind of answer for the four shaped operators. The kernel asks neither question; a kernel reader
 * that does would move the question down to `camel/runtime/node_kind.h`, where the graph's own
 * facts about a kind are stated.
 */

#pragma once

#include <cstdint>
#include <iterator>
#include <utility>

#include "camel/runtime/node_kind.h"

namespace camel::execute {

/// Which counter a reading of a run adds a node to (`std::stats`, and the readings a back end
/// prints of itself). `None` is a node counted where every node is -- as a node, with its inputs
/// and its bytes -- and nowhere else.
enum class StepCounter : uint8_t {
    None         = 0,
    Operator     = 1,
    DirectCall   = 2,
    IndirectCall = 3,
    Branch       = 4,
    Loop         = 5,
    Each         = 6,
    Closure      = 7,
};

/// What a back end does with a node of one kind.
struct NodeStepFacts {
    /// Whether the kind is a step of the program: it does work of its own when the program runs.
    /// A value, a port and a gate are not.
    bool isStep = true;
    /// Which counter a node of this kind is counted as, besides the node itself.
    StepCounter countedAs = StepCounter::None;

    /// So that the asserts below can pin a whole row: the two answers are one row's.
    bool operator==(const NodeStepFacts &) const = default;
};

/// The answer for a kind the table does not name: the one both readers' `default:` gave -- a step
/// that is counted as nothing. Kept so that a tree which knows a kind this table does not keeps
/// answering what it answered before the table existed.
inline constexpr NodeStepFacts kUnlistedNodeStepFacts{true, StepCounter::None};

/// The one listing: a kind, and what a back end does with it. Data, so that it is an answer and
/// not another place that branches on the kind.
inline constexpr std::pair<camel::runtime::GCNodeKind, NodeStepFacts> kNodeSteps[] = {
    // A value: nothing runs for it, and a reading counts no operator for it.
    {camel::runtime::GCNodeKind::Data, NodeStepFacts{false, StepCounter::None}},
    // A port: what it carries was computed by whoever wrote it.
    {camel::runtime::GCNodeKind::Port, NodeStepFacts{false, StepCounter::None}},
    {camel::runtime::GCNodeKind::Oper, NodeStepFacts{true, StepCounter::Operator}},
    {camel::runtime::GCNodeKind::Brch, NodeStepFacts{true, StepCounter::Branch}},
    // A call through a function value: the step is the call, and a reading counts it apart from
    // the direct call a `Func` node makes.
    {camel::runtime::GCNodeKind::Call, NodeStepFacts{true, StepCounter::IndirectCall}},
    {camel::runtime::GCNodeKind::Bind, NodeStepFacts{true, StepCounter::Closure}},
    {camel::runtime::GCNodeKind::Func, NodeStepFacts{true, StepCounter::DirectCall}},
    // A gate hands its value on once what it waits for has run: the waiting is the order's, not a
    // step of the gate's.
    {camel::runtime::GCNodeKind::Gate, NodeStepFacts{false, StepCounter::None}},
    {camel::runtime::GCNodeKind::Loop, NodeStepFacts{true, StepCounter::Loop}},
    {camel::runtime::GCNodeKind::Each, NodeStepFacts{true, StepCounter::Each}},
    // A removed place: neither reader visits one (see the header), so it takes the fallback answer
    // a step question would have got from a `default:`.
    {camel::runtime::GCNodeKind::Dead, NodeStepFacts{true, StepCounter::None}},
};

/// The facts of `kind`, read from the table above; the fallback for a kind it does not name.
constexpr NodeStepFacts nodeStepFactsOf(camel::runtime::GCNodeKind kind) {
    for (const std::pair<camel::runtime::GCNodeKind, NodeStepFacts> &row : kNodeSteps) {
        if (row.first == kind) {
            return row.second;
        }
    }
    return kUnlistedNodeStepFacts;
}

// Pinned, one assert per kind the enum names: a row whose answer changes has to change here too,
// both answers of it. A kind the enum gains has no row until one is added, and no assert below can
// see that -- what a reader notices is the row count at the end, and the row the new kind asks for
// answers the fallback (what both readers' `default:` gave it) until then.
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Data) == NodeStepFacts{false, StepCounter::None});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Port) == NodeStepFacts{false, StepCounter::None});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Oper) ==
    NodeStepFacts{true, StepCounter::Operator});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Brch) == NodeStepFacts{true, StepCounter::Branch});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Call) ==
    NodeStepFacts{true, StepCounter::IndirectCall});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Bind) == NodeStepFacts{true, StepCounter::Closure});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Func) ==
    NodeStepFacts{true, StepCounter::DirectCall});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Gate) == NodeStepFacts{false, StepCounter::None});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Loop) == NodeStepFacts{true, StepCounter::Loop});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Each) == NodeStepFacts{true, StepCounter::Each});
static_assert(
    nodeStepFactsOf(camel::runtime::GCNodeKind::Dead) == NodeStepFacts{true, StepCounter::None});
// One row per kind the enum names: eleven today. A row lost by accident is caught here; a kind
// gained is not, and arrives with the fallback until a row is added (the sentence above).
static_assert(std::size(kNodeSteps) == 11);

} // namespace camel::execute