// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The word a reading prints for a kind a graph can still hold.
 *
 * It is here, in the graph layer, because the names of the kinds are a fact of this layer: the live
 * kinds are stated once, as the rows of `kStoredKinds` (`node_kind_table.h`), and these are those
 * rows' words. A second copy anywhere else is the drift this header exists to prevent -- the dumps
 * each kept their own table, so a reader that added a kind had to find all of them.
 *
 * `Dead` is not here, and neither are the numbers of removed kinds (2, 3, 4, 5, 7, 12, 14). A
 * removed place is a fact of the stored record rather than of the graph a reading reads; its word
 * "DEAD" sits with the stored reading (`camel/runtime/oper_shape.h#storedKindName`), which adds
 * it to this table's answer. The removed numbers are answered with nothing at all, so a reader
 * meeting one -- a graph an older build encoded may still hold one -- says its own word for it,
 * and a refusal that printed the word before prints the same word now.
 */

#pragma once

#include "camel/graph/stored_kinds.h"

#include <string_view>

namespace camel::graph {

/// The spelling of a live kind, or nothing for a kind the graph layer does not name.
std::string_view liveKindName(camel::runtime::GCNodeKind kind) noexcept;

} // namespace camel::graph