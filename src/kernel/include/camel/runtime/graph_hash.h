// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The portable content hash of a graph (docs/design/op-semantics 10.6): the key a cache of a
 * graph or of a fact about it uses. It is not a fact and has no store; a caller that keeps a
 * compiled graph across processes asks this layer for the graph it names.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

class Program;
class GCGraph;

/**
 * A hash of the content of `graph` and of every graph it refers to (at any depth), the same in
 * every process for the same program: the function type, ports, numeric permissions, and every
 * node's kind, flags, type (mangled), slot, inputs and payload, where a referred graph counts by
 * its name and its own content, an operator by its URI, semantics key with version and traits,
 * a static constant by its type and value (a scalar by its bits, an object by its printed form).
 * Source positions do not enter it.
 */
std::uint64_t portableGraphHash(const Program &program, const GCGraph *graph);

} // namespace camel::runtime