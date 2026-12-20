// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pure type rules the type checker reads for repetitions: what a sequence's elements are, what
 * a range value is, and the types a loop's states take from the position it stands in. The rules
 * are the type-side of the graph builder's (builder_control.cpp, builder_static.cpp) with no graph,
 * no kernel and no diagnostic; the builder keeps its graph construction and reports until the
 * readers switch to the checker's records.
 */

#pragma once

#include <optional>
#include <vector>

namespace camel::core::type {
class Type;
}

namespace camel::compile::typecheck::loop_types {

using camel::core::type::Type;

/// Whether `type` is the record `Range`: the three fields `start` and `stop` (nullable integers)
/// and `step` (integer), recognized by its shape rather than by a name (kernel/facts/range.cpp).
bool isRangeType(const Type *type);

/// The element type of a sequence the checker can decide without a graph or a kernel: an array's
/// element, a string's code point, a stream's element, or a Range's integer position. A Range is
/// recognized by the type's own shape (isRangeType), not by how a loop is written; a custom
/// `__iter__` is not decided here.
std::optional<Type *> sequenceElement(const Type *type);

/// The component types of a tuple space (`tupleComponentCounts`' type-side). Empty for a type
/// that is not a tuple.
std::vector<Type *> tupleComponents(const Type *type);

/// A single type, or the tuple of `parts` when there are several; null when any part is unknown.
Type *singleOrTuple(const std::vector<Type *> &parts);

/// An array of `element`, or a stream of it. Null when the element is unknown.
Type *arrayOf(Type *element);
Type *streamOf(Type *element, Type *terminal = nullptr);

/// The type `state` stands in at a loop's position: one state takes the position's type (or, for
/// an empty-array state, the position array's element type); several states take their component
/// of the position tuple. Null where the position says nothing for that state.
Type *stateExpected(Type *position, size_t stateCount, size_t index, bool emptyArrayState);

/// The type of a tuple's `index`th component, or null.
Type *tupleComponentAt(Type *type, size_t index);

} // namespace camel::compile::typecheck::loop_types