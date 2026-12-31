// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::core::type {
class StructType;
}

namespace camel::graphmod {

class Handle;

/// Whether a constant of this type is one the graph module reads and writes: a number, a bool
/// or a string. These are the types whose slot is the value itself (for a string, a reference
/// to an object), so a transaction can make one without a type of its own.
bool constantType(const camel::core::type::Type *type);

/// The canonical number of the node a Node handle names: its position in the order `nodes` gives,
/// which the graph's structure decides (design principles 10.4). The walk is the one
/// `src/kernel/runtime/canonical.cpp` already has -- the block naming and `same_graph` use it --
/// solved once per Program from the Program's root, so every graph of one program is numbered by
/// one answer. A node of a draft has no canonical number: the reading is refused with a runtime
/// fault
/// (`RuntimeDiag::InvalidArgument`, site `graph.id`), because the place the node holds in the draft
/// is the order the nodes were made in and the commit replaces it -- a number that changes is an
/// answer of the right shape and the wrong value (design principles 10.4).
uint32_t nodeCanonicalNumber(const Handle *handle);

/// The nodes of one graph in canonical order, as `nodes` gives them: the same walk, same numbering.
std::vector<uint32_t> canonicalNodeRefs(const Handle *handle);

/// The type of one node record `describe` gives: a structural type whose fields are `kind`, `op`,
/// `value_type`, `region`, `value`, `inputs`, `with_inputs`, `waits`, `order`, `callee`, `effects`,
/// `movable`, `may_fault` and `tags`. The module exports it under this name.
camel::core::type::StructType *nodeFactType();

/// The kernels of the operators that read a Program. Every one is pure and every signature is a
/// declaration of `stdlib/graph.cml` (`constant` per sample type).
const std::unordered_map<std::string, operator_t> &readKernels();

} // namespace camel::graphmod
