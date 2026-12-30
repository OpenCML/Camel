// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Flags a frozen graph carries: `GCNodeFlag` in one node's record (`GCNode::flags`) and
 * `GCGraphFlag` in the graph's own flags word (`GCGraph::flags`). Both are fixed-width
 * (`uint8_t`) bit sets; they live here, apart from the graph layout, so that a reader of a flag
 * is not a reader of every record of a graph. graph.h forward-declares them.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

enum GCNodeFlag : uint8_t {
    /// A call written `static f(...)`: a rule side reads it as a call to expand when its code is
    /// built. It is a property of the call node, kept beside its kind so a direct call (a FUNC)
    /// and a call through a function value (a CALL) carry the same mark, and so it survives the
    /// graph's encoding.
    kGCNodeFlagStaticCall = 1 << 0,
    /// A LOOP or EACH whose value is the terminal record `(terminal, delivered rounds)` instead of
    /// the sequence of the values its rounds deliver (`camel/execute/loop_frame.h`,
    /// `ExecLoop::terminalRecord`). The producer that gives a loop this form sets the mark beside
    /// the record type it writes; the plan reads the mark, not the type, so a terminal record is
    /// never mistaken for an ordinary tuple or array value.
    kGCNodeFlagTerminalRecord = 1 << 1,
};

/// Properties a graph has besides its nodes (GCGraph::flags).
enum GCGraphFlag : uint8_t {
    /// Bit 0 is retired.
    /// A graph's macro-ness is the declaration's fact -- `#macro`, read by tag::declaresMacro off
    /// the exit node (GCGraph::isMacro) -- so there is no flag and no writer. The number stays
    /// unused so that every other bit keeps the value it had.
    /// The graph was made by a commit that recorded made graphs (GCGraph::madeByPass): a
    /// specialization, an outlined region, a graph a transaction built, or one a satellite program
    /// added or took in from a program that made it. The record is the graph's own, so an encoded
    /// copy carries it and the table that holds the copy holds it with the graph. Bit 1 was unused.
    kGraphFlagMadeByPass = 1 << 1,
    /// Some values of the graph have several writings (an equivalence table, writings.h). Such
    /// a graph is not in the executable state: it has no execution plan and no back end or
    /// exporter takes it; extraction brings it back.
    kGraphFlagHasWritings = 1 << 2,
    /// The graph is the semantic body of an `#impl` function (design principles 8.8): an
    /// ordinary call of the function runs its kernel operator instead, and a consumer that must
    /// see inside (autodiff, fusion, export, a rule) reads this graph. `Program::implBodies`
    /// lists the graphs that carry it.
    kGraphFlagImplBody = 1 << 3,
    /// The graph's exit behaviour (GraphExitBehavior), in two bits. A graph that passes faults on
    /// writes nothing, so the two bits are 0 for every ordinary graph and the value costs nothing
    /// on the graphs that do not write them.
    kGraphFlagExitBehaviorShift = 4,
    kGraphFlagExitBehaviorMask  = 3 << kGraphFlagExitBehaviorShift,
    /// The part of a rule declaration the graph is (GraphRuleSide), in two bits. An ordinary graph
    /// writes nothing here.
    kGraphFlagRuleSideShift = 6,
    kGraphFlagRuleSideMask  = 3 << kGraphFlagRuleSideShift,
};

} // namespace camel::runtime
