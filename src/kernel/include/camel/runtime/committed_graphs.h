// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The graph versions a commit delivered for the versions it replaced.

#pragma once

#include <unordered_map>

namespace camel::runtime {

class GCGraph;

/// A commit returns a new program and leaves the program it was opened over intact, so a graph it
/// re-encoded exists twice: the old version remains in the old program and in every function value
/// made there, while the new version is the one the committed program holds. A fact anchored on
/// the old graph version is a fact about that version's content; a reader that has to carry a fact
/// to the delivered version reads the pair here, keyed by the old graph object. A graph the commit
/// left unchanged or did not deliver has no entry.
using CommittedGraphs = std::unordered_map<const GCGraph *, GCGraph *>;

/// Whether `after` holds the content `before` holds: the same node records, edges, payloads,
/// ports, permissions, attributes, regions, writings, frame, graphs referred to and static
/// values. Source positions and cached implementation pointers do not count. This is the
/// comparison a commit uses to decide whether an edit made a new version of a graph; it is
/// conservative, so what it cannot compare counts as a change. A fact about `before` describes
/// `after` only when this answers true.
bool sameContent(const GCGraph &before, const GCGraph &after);

} // namespace camel::runtime