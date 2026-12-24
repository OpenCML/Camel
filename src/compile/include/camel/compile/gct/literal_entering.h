// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Whether a written constant stands at the position the tree gives it: the pure reading of a
 * literal datum against a type. The graph builder converts a literal into the type it stands in
 * (Builder::literalDataInType); the type-checking stage asks the same question before the graph
 * is built, so the two readings cannot drift. This is the builder's rule, without building a
 * value and without reporting: a literal whose own type the position already accepts keeps its
 * own type there (it does not enter); a `null` enters only a nullable `T?`; a composite enters
 * the shape and element types it writes; a primitive number enters a numeric type its written
 * value can be converted to.
 */

#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "camel/compile/gct/tree.h"

namespace camel::core::type {
class Type;
class ArrayType;
} // namespace camel::core::type

namespace camel::compile::gct {

/// One element of a nested literal, with what the tree kept for it where it was written (its
/// exact value and its position; nullptr for an element it kept nothing for).
using LiteralLeaf = std::pair<camel::core::data::data_ptr_t, const Tree::LiteralElement *>;

/// The element `index` of the elements the tree kept for a composite literal: its exact value
/// (when it was a numeric literal) and where it was written. Null when none were kept.
const Tree::LiteralElement *
literalElementAt(const std::vector<Tree::LiteralElement> *written, size_t index);

/// The exact value an element was written as, or nullptr for a name, a computed element or a
/// nested composite (which holds its own elements).
const literal::Value *writtenValueOf(const Tree::LiteralElement *element);

/// The exact value of a literal primitive datum: an integer or a real.
std::optional<literal::Value> exactValueOfData(const camel::core::data::data_ptr_t &data);

bool isNumericType(camel::core::type::Type *type);

/// Whether the array literal `data` writes the shape `type` states: a position that states a rank
/// of its own (`f32[2, 2]`) takes one array written over that many levels, each level as long as
/// the extent the position states (`?` leaves the length to the literal). A flat literal is not
/// an `f32[2, 2]` -- it is an `f32[4]` -- and nothing reshapes it to fit (design principles 5.1,
/// 5.4). A rank-1 position keeps the rule a literal's elements decide. `lengths` and `leaves` are
/// the walk compositeDataInType builds the value from.
bool arrayLiteralFitsShape(
    const Tree *tree, const camel::core::type::ArrayType *type,
    const camel::core::data::data_ptr_t &data, std::vector<int64_t> *lengths = nullptr,
    std::vector<LiteralLeaf> *leaves = nullptr);

/// Whether the composite literal `data` can be given `type`: the walk of compositeDataInType,
/// unchanged, for the positions a literal may enter (design principles 5.1). The two must agree;
/// a literal this accepts is converted by compositeDataInType, which reports what does not fit.
bool compositeEntersIn(
    const camel::core::data::data_ptr_t &data, camel::core::type::Type *type,
    const node_ptr_t &origin);

/// Whether `node` is a composite literal with a computed element, lowered as the operand block of
/// the literal (`[i, i * i]`, `{ a: f(), b: 2 }`) whose last child is the literal's DATA. It is
/// still a written literal: its own type is not a value a name carries, so a position that expects
/// another type may give it that type, and a template variable other arguments fix is not bound
/// from it. A constant literal is the DATA node itself and is not this form.
bool computedCompositeLiteral(const node_ptr_t &node);

/// Whether the literal node `node` enters the position `expected` the way the graph builder's
/// `literalDataInType` decides: false when the literal keeps its own type there (its own type is
/// assignable to the position) or the position takes no type it can enter; true when the position
/// converts it -- `null` into a nullable `T?`, a composite into the shape and element types it
/// writes, a numeric literal into a primitive type its written value enters. An unresolved
/// composite, a computed element and a spread item enter nothing here: their value is not one
/// datum the position can take (`visitDataNode`'s spread path builds separate operands), and the
/// type-checking stage leaves their entering to the static expansion.
bool literalEntersPosition(const node_ptr_t &node, camel::core::type::Type *expected);

} // namespace camel::compile::gct