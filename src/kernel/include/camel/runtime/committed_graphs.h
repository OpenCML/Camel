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

} // namespace camel::runtime