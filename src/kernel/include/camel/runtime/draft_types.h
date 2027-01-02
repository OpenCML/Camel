// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Type re-inference on a graph draft.
 *
 * Compilation types each node once. When a rewrite learns more about a graph's inputs (a call
 * site passes a tensor whose type carries its shape), the node types downstream can be refined
 * the same way compilation derived them: operator results through their overload's resolver,
 * forwarding nodes from their input, projections from the projected element. Shape facts then
 * live in node types, where folding and translation read them.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/runtime/draft_fwd.h"

#include <optional>

namespace camel::runtime {

/**
 * Recomputes the types of `draft`'s nodes from its ports' types, in dependency order, and updates
 * the draft's function type to match its ports and result. A node keeps its type when it cannot be
 * recomputed or the recomputed type is not a refinement of it. Returns the number of nodes whose
 * type changed.
 */
size_t reinferDraftTypes(GraphDraft &draft);

/**
 * The type operator node `id` of `draft` has when its operator record infers it from the types
 * (and constant values) of the node's own inputs, or `nullopt` when the record cannot answer. A
 * rewrite that writes an operator node with inputs of its own calls this once the inputs are set:
 * the type a rule's body gave the node was inferred from the body's symbolic parameters, and the
 * inputs the node now has can fix more (a constant axis, a known rank).
 */
std::optional<camel::core::type::Type *>
inferOperNodeType(const GraphDraft &draft, gc_node_ref_t id);

} // namespace camel::runtime
