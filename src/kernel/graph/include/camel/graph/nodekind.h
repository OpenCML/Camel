// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The Camel enum `NodeKind` and its correspondence to GCNodeKind. The enum lists the kinds of
 * node a program can show, in the order of the table in `nodekind.cpp` beside this header. Dead
 * marks the place of a removed node: it is not a node of a graph a program reads, so it has no
 * variant.
 *
 * It sits in the graph layer because it names the kinds the graph layer states: `GCNodeKind` is
 * declared by `camel/graph/stored_kinds.h`, which is this header's neighbour rather than a
 * reader-facing runtime header, so the include below stays inside the layer.
 */

#pragma once

#include "camel/core/type/enum.h"
#include "camel/graph/stored_kinds.h"

#include <optional>
#include <string_view>

namespace camel::graphmod {

/// The enum type `NodeKind`.
camel::core::type::EnumType *nodeKindType();

/// The position of `kind` in `NodeKind`; nothing for a kind a program does not show. The
/// function names every GCNodeKind in a switch, so a kind added to the graph model stops the
/// build here until it is placed in the enum or left out on purpose.
std::optional<uint32_t> nodeKindTag(camel::runtime::GCNodeKind kind);

/// The name of the variant at `tag`, or nothing for a number the enum does not have.
std::string_view nodeKindName(uint32_t tag);

} // namespace camel::graphmod
