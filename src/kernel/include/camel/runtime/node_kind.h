// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which kind a node is and which node a reference names: the vocabulary the questions `graph.h` and
 * `graph_placement.h` are asked in. The kinds themselves -- `GCNodeKind` -- are stated in
 * `camel/graph/stored_kinds.h`, with the graph model's values (docs/design/graph-model,
 * section 3.5); a `gc_node_ref_t` names one node of a frozen graph by its index.
 *
 * These declarations live here rather than in `camel/runtime/graph.h` so a header that only names a
 * kind or a node id -- a table of node ids, a function that hands one on, a question asked about a
 * kind -- does not have to hold the frozen graph's layout. `graph.h` includes this header, so a
 * reader of the graph still gets the kinds; what it does not get is the reverse: this header knows
 * nothing of `GCGraph`.
 */

#pragma once

#include "camel/graph/stored_kinds.h"

#include <cstdint>

namespace camel::runtime {

using gc_node_ref_t = uint32_t;
using gc_slot_idx_t = int32_t;
using gc_data_idx_t = gc_slot_idx_t;
using gc_off_t      = uint32_t;
using gc_cnt_t      = uint32_t;

constexpr gc_node_ref_t kInvalidNodeRef = static_cast<gc_node_ref_t>(-1);
constexpr gc_off_t kInvalidOffset       = static_cast<gc_off_t>(-1);

/**
 * What a kind answers about itself.
 *
 * A question asked per kind -- how much room a draft leaves above a node, whether a copy has to
 * rewrite references in a payload, whether a node can stand at the entry of an executable region,
 * what it adds to an effect summary -- is answered here, once, instead of by a switch in each file
 * that asks it. `kindFactsOf` is the one listing.
 *
 * The answers are not independent, which is why a few kinds share one line: the growth slack is
 * what a rewrite can add to a node's payload before the node has to move (an operator, a branch and
 * a call carry the largest payloads), a kind whose payload carries references is one whose payload
 * a copy has to rewrite (a branch, a function, a binding, a loop, a call), and what a kind
 * contributes to an effect summary is a reading of its own (`EffectContribution`). Every kind the
 * enum names now has its own case, so a kind the table does not name answers the fallback
 * (`kUnlistedKindFacts`, stated below): the answer an unlisted kind got while the switch still had
 * a `default:`. No kind is unlisted today.
 */
/// What a node of a kind adds to an effect summary, as the effect walk reads it: which of the
/// walk's readings applies. Stated here rather than in `effects.h` because the walk asks it in two
/// places -- the summary of one node and the walk over a region -- and each of them keeps its own
/// recursion (one reuses the walk's cache and its recursion detection, the other starts a walk of
/// its own), so the kinds are the part they share and the recursion is the part they do not.
enum class EffectContribution : uint8_t {
    /// A value, a port, a branch, a binding, an each, a gate: what it runs is in the graph's own
    /// regions (the walk visits their nodes) or is nothing at all.
    None = 0,
    /// An operator: its record's clause, read at this node.
    Operator = 1,
    /// A call through a function value: the value's clause, and it may fault and may not end.
    Call = 2,
    /// A function: the summary of the graph the node names, which the caller walks its own way.
    Callee = 3,
    /// A loop: its condition and body are regions of this graph; it may fault and may not end.
    Loop = 4,
};

struct KindFacts {
    /// The bytes a draft keeps spare above a node of this kind, so a rewrite can grow the payload
    /// without moving the node.
    uint8_t growthSlackBytes = 12;
    /// Whether a copy of a node of this kind has to rewrite the references in its payload: each one
    /// names a node of the graph the node came from.
    bool payloadCarriesReferences = false;
    /// Whether a node of this kind can stand at the entry of a region a walk may start from: a
    /// value
    /// (`Data`, `Port`) computes nothing, so a walk that starts at one would run what reads it.
    bool isExecutableEntry = true;
    /// What the node adds to an effect summary (`EffectContribution`).
    EffectContribution effect = EffectContribution::None;
    /// The word a reading prints for this kind on one line (`writings.cpp`'s node text). Empty for
    /// a kind that prints none: an each has no word today, as it had none while that text's switch
    /// kept its own list -- adding one would change output, so it stays a gap and not a quiet fix.
    const char *displayName = "";
};

/// The answer for a kind the enum names but the table does not: the one the switch's `default:`
/// gave. Kept so that adding a kind without a line above does not silently change an answer it
/// would otherwise share with `Each`, `Gate` and `Dead`.
inline constexpr KindFacts kUnlistedKindFacts{12, false, true, EffectContribution::None, ""};

/// The facts of `kind`, one listing (`KindFacts`). The switch has no `default:`: every kind the
/// enum names is a case of its own, so the compiler warns (`-Wswitch`) when a new kind arrives
/// without an answer here -- the protection a `default:` would otherwise take away.
constexpr KindFacts kindFactsOf(GCNodeKind kind) {
    switch (kind) {
    case GCNodeKind::Data:
        // A value: no payload to grow, no reference to rewrite, not a place a walk starts from, and
        // nothing of its own to add to an effect summary.
        return KindFacts{0, false, false, EffectContribution::None, "data"};
    case GCNodeKind::Port:
        return KindFacts{0, false, false, EffectContribution::None, "port"};
    case GCNodeKind::Oper:
        // The operator and its boxed arguments are the payload; a 24-byte slack is what a rewrite
        // adds without moving it. Its effect is the operator's own clause.
        return KindFacts{24, false, true, EffectContribution::Operator, "oper"};
    case GCNodeKind::Brch:
        // The largest payload group, and its arms name nodes of the graph the branch came from.
        // What an arm runs is a region of this graph, so the branch itself adds nothing.
        return KindFacts{24, true, true, EffectContribution::None, "branch"};
    case GCNodeKind::Call:
        // The callee's payload names a node; a call through a function value may fault and may not
        // end.
        return KindFacts{24, true, true, EffectContribution::Call, "call"};
    case GCNodeKind::Func:
        return KindFacts{12, true, true, EffectContribution::Callee, "func"};
    case GCNodeKind::Bind:
        return KindFacts{12, true, true, EffectContribution::None, "bind"};
    case GCNodeKind::Loop:
        return KindFacts{12, true, true, EffectContribution::Loop, "loop"};
    case GCNodeKind::Each:
        // A repetition: its payload is a form, not a reference, and the walk visits what runs
        // inside it, so it adds no line to a summary by itself. It prints no word (see
        // `displayName`).
        return KindFacts{12, false, true, EffectContribution::None, ""};
    case GCNodeKind::Gate:
        return KindFacts{12, false, true, EffectContribution::None, "gate"};
    case GCNodeKind::Dead:
        // A removed place: no payload at all, and it is skipped before any of these questions is
        // asked of a real node; its other answers are what an unlisted kind would get, and it is
        // the one kind besides a value that names itself in a reading.
        return KindFacts{12, false, true, EffectContribution::None, "dead"};
    }
    return kUnlistedKindFacts;
}

// Pinned: a kind whose answer changes has to change here too. (A new kind cannot be pinned until it
// is added; `kindFactsOf` warns about it -- `-Wswitch` -- before this file is compiled again.)
static_assert(kindFactsOf(GCNodeKind::Data).growthSlackBytes == 0);
static_assert(kindFactsOf(GCNodeKind::Port).growthSlackBytes == 0);
static_assert(kindFactsOf(GCNodeKind::Oper).growthSlackBytes == 24);
static_assert(kindFactsOf(GCNodeKind::Brch).growthSlackBytes == 24);
static_assert(kindFactsOf(GCNodeKind::Brch).payloadCarriesReferences);
static_assert(kindFactsOf(GCNodeKind::Loop).payloadCarriesReferences);
static_assert(!kindFactsOf(GCNodeKind::Each).payloadCarriesReferences);
static_assert(!kindFactsOf(GCNodeKind::Data).isExecutableEntry);
static_assert(kindFactsOf(GCNodeKind::Gate).isExecutableEntry);
static_assert(kindFactsOf(GCNodeKind::Oper).effect == EffectContribution::Operator);
static_assert(kindFactsOf(GCNodeKind::Call).effect == EffectContribution::Call);
static_assert(kindFactsOf(GCNodeKind::Func).effect == EffectContribution::Callee);
static_assert(kindFactsOf(GCNodeKind::Loop).effect == EffectContribution::Loop);
static_assert(kindFactsOf(GCNodeKind::Each).effect == EffectContribution::None);

} // namespace camel::runtime