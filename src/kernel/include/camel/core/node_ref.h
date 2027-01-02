// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The node reference: a node's index in the graph that holds it, and the value that names no node.
 *
 * A header that only names a node -- a function that hands one on, a table of node ids, a tag
 * read at one -- takes this header and nothing else of the core's. A core header asks about a node
 * too, so the reference is stated here, in the core, and not with the node kinds (the graph layer's
 * `camel/graph/node_kind.h`) or with the tag facts (`camel/core/tags.h`), which carry more than a
 * four-byte index needs. The graph layer's headers include this one; this one carries only
 * <cstdint>.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

using gc_node_ref_t                     = uint32_t;
constexpr gc_node_ref_t kInvalidNodeRef = static_cast<gc_node_ref_t>(-1);

} // namespace camel::runtime
