// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The core's kinds of fact in the form the facts framework keeps them (`camel/facts/facts.h`):
 * one file of hooks per kind, registered through `registerKind<T>`, so that a kind says what it
 * computes, what makes two of its values one, how it prints, and where the answer is anchored.
 *
 * This is the one kind table of the core: the kind keys do not change with the move
 * (`core.shape`), and the seven effect, resource and loop kinds are registered beside the
 * analysis kinds in the kernel's one registration table (`CAMEL_FACT_KIND`).
 */

#pragma once

#include "camel/facts/facts.h"

#include <string>

namespace camel::facts {

/// The value of `core.constant`: the canonical text of a constant the program wrote, as the
/// graph's DATA node holds it. Two constants are the same when their texts are the same; a value
/// whose text is not a constant (a parameter, an operator result) is absent, which is the top of
/// this flat law. The text is the one `camel::core::rtdata::printSlot` writes for the node's type,
/// so a rule comparing two call-site actuals compares the same spelling the tool prints.
struct ConstantValue {
    std::string text;
    bool operator==(const ConstantValue &) const = default;
};

/// The kind `core.shape`: the shape of the value a node produces. A parameter and a call result
/// take the join of the actuals and the callee exits the call structure names; every other node
/// answers from its type. Anchored on the node, derived, with a join law over shapes.
KindId shapeKind();

/// The kind `core.constant`: the constant a value holds, propagated across calls (parameters join
/// their call-site actuals, call results join their callees' exits) and through the nodes that
/// pass a value unchanged. Only a constant is reported; an operator that computes is not folded.
KindId constantKind();

/// The kind `core.permissions`: the numeric permissions the program granted at a node -- the one
/// example the framework's own definition of `Class::Content` names, so it is the kind that states
/// what a Content kind is. Read from the view every time and never stored, so never stale; no merge
/// (see the registration for the reason).
KindId permissionsKind();

/// The kind `core.instance`: the index semantics of an OPER node's operator, instantiated with the
/// facts at that node. No merge -- see the registration for the reason.
KindId instanceKind();

/// The kind `core.reorder`: what may be done with the reduction of such a node, given the law its
/// instance combines by and the permissions the program granted it. No merge, for the same kind of
/// reason.
KindId reorderKind();

/// The kind `core.targets`: the functions a value may be, as the identity of each candidate's
/// graph (`Targets`). One node, program-level: the answer comes from the call structure and the
/// value facts of the functions it reaches.
KindId targetsKind();

/// The kind `core.calls`: the call sites one function receives (`Calls`), as the call structure
/// found them. One graph, program-level.
KindId callsKind();

/// The kind `core.sequenceUse`: which question a function's result asks of its first ordinary
/// sequence parameter (`camel::core::SequenceUse`), derived from the function's own graph. One
/// graph, program-level: nothing declares it by name.
KindId sequenceUseKind();

/// The effect summary of a graph, through what it calls and the loops it runs (`core.effects`).
KindId effectsKind();
/// What running one node does besides computing its value (`core.nodeEffects`).
KindId nodeEffectsKind();
/// The effects of the regions a control node runs (`core.regionEffects`).
KindId regionEffectsKind();
/// The effect of the operator a node runs (`core.operatorEffects`).
KindId operatorEffectsKind();
/// What the code a node stands for does to resources: one round of a repetition, the node itself
/// otherwise (`core.footprint`).
KindId footprintKind();
/// Whether two copies of that code commute (`core.commute`).
KindId commuteKind();
/// Whether running the node is known to end (`core.terminates`).
KindId terminatesKind();
/// The loop domain of a LOOP node and its body graph (`core.loopDomain`).
KindId loopDomainKind();
/// What a node does to resources (`core.resources`).
KindId resourcesKind();
/// Whether the consumers of a body parameter need the whole sequence
/// (`core.portNeedsWholeSequence`).
KindId portNeedsWholeSequenceKind();
} // namespace camel::facts