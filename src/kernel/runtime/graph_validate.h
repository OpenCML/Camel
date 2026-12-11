// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One judgment per graph, asked by what the caller's edit record says changed.
 *
 * A frozen graph is judged by several checks that grew apart: the payload and reference seal
 * (graph.cpp), the edge invariants with their cycle and cross-reference rules (graph_edges.cpp),
 * the port-type promise (also graph_edges.cpp), the delivery read-back (graph.cpp) and the
 * draft-side port walk (draft_session.cpp). Each caller picked the ones it needed at the moment it
 * needed them, so "which checks does a commit run" could only be answered by reading five call
 * sites.
 *
 * The tier says how much is known about the graph, not how much the caller feels like checking:
 * a graph whose numbers were just built needs `Values`, one whose edges a commit rewrote needs
 * `Structure`, and one the program is about to hold for the first time owes `Whole`. A caller that
 * passes a tier runs exactly the checks that tier names -- no tier runs fewer than the call site it
 * replaces, which is what keeps a rename here from dropping a judgment.
 */

#pragma once

#include "runtime/graph_build.h"

#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime {

/// How much of a graph is being asked about.
enum class GraphValidationTier {
    /// Nothing changed: no check is owed. A commit that encoded no graph gives this.
    None,
    /// The graph's own numbers resolve: every node, slot, edge and region reference is in range and
    /// mirrors what it names (`validateRuntimeGraphPayload`, graph.cpp).
    Values,
    /// The edges hold and the loop rules hold: the edge invariants, acyclicity and the four
    /// cross-reference rules (`validateRuntimeGraphCalls`, graph_edges.cpp, which holds the one
    /// that
    /// `crossReferenceViolations` below also answers for the encoder's own guard).
    Structure,
    /// The graph keeps the promise its signature makes: its ports are the parameters it declares,
    /// so a caller and its own body read the same type (`validateRuntimeGraphPortTypes`).
    Whole,
};

/// Ask `tier` of one graph.
///
/// The tiers are ordered by how much they read, not by how much they say: `Values` runs where the
/// graph was just built and nothing else about it is claimed yet, `Structure` after the whole set
/// of a commit is encoded (the types of a call's callee are read there, so it must follow
/// `Values`), and `Whole` last, on each graph the commit publishes. A caller that needs all three
/// calls this three times, once per tier, in that order -- that is what the call site it replaces
/// did.
void validateGraphForEdit(
    const Program &program, const GCGraph *graph, GraphValidationTier tier,
    GraphState state = GraphState::Executable);

/// The four references a graph's numbering can break, asked of one frozen graph: a region's `owner`
/// and `result`, a branch's arms, the graph a function constant names, and both ends of a data
/// edge. Empty means every one holds; each violation is one sentence naming the graph, the region
/// and the reference.
///
/// An encoder that is about to publish a graph asks this before it writes the numbers out, where
/// the graph it hands on can still be refused: a draft can hold a number its own graph cannot
/// resolve, and a frozen graph that is refused here and encoded there would be two answers to one
/// question.
std::vector<std::string> crossReferenceViolations(const GCGraph &graph);

/// What a commit delivered, read back against the draft it encoded: `graph` must hold exactly the
/// draft's edges, both ways, in the numbering the encoder gave the draft's nodes. A commit is the
/// last place that knows both sides, and a graph that does not hold an edge its draft holds is an
/// edit the caller wrote and will never see.
void validateDeliveredDraft(
    const GraphTransaction &transaction, const GCGraph &graph, std::string_view name);

/// A draft's ordinary ports must read nodes the draft has, before the draft is encoded: the writer
/// of the graph version reads the node at that reference and there is none, which is a crash and
/// not a diagnostic. `name` is the graph's name, for the sentence.
void validateDraftPortsForEncoding(const GraphDraft &draft, std::string_view name);

} // namespace camel::runtime