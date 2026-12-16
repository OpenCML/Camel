// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Fusing a for-loop consumer with the stream-delivering loop that is its iteration space, on the
 * draft an edit holds. The contract is the `graph.fuse` operator's (src/stdlib/graph.cml): the
 * fused loop takes the consumer's place and hands on the value its shape keeps (the producer's
 * for a stateful producer with an effect-only consumer, the consumer's for a stateless producer),
 * the consumer is gone, and the producer stays for such readers as remain. A shape whose value
 * cannot be kept answers nothing and leaves the draft alone.
 */

#pragma once

#include "camel/runtime/draft.h"

#include <optional>

namespace camel::runtime {

/// The loop `consumer` becomes, or nothing when its shape is not one this primitive fuses.
/// Throws `std::runtime_error` when the request itself is malformed (the consumer is not a for
/// loop); the caller turns that into the operator's `InvalidArgument`.
std::optional<gc_node_ref_t> fuseLoopConsumer(GraphDraft &draft, gc_node_ref_t consumer);

} // namespace camel::runtime