// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Graph holds: a runtime value that names a Program's graph keeps that Program alive for as long as
 * the value does.
 *
 * A graph-space collection reaches Programs from roots. A value's `program_` pointer is not one of
 * them: in tracing mode the collector arrives at the Program through the value
 * (`Handle::updateRefs`, the transaction descriptor, `Function::updateRefs`), and in count mode the
 * value is not traced at all and its count is the lifetime -- so the value takes a hold here when
 * it is made and gives it back when it is released. The hold is a registration, not a field on the
 * target: the graph space's own objects keep their layout, and the root enumeration that a
 * graph-space reclamation reads is `heldGraphsForRoots()`.
 *
 * Ownership is counted by category, not one token per Handle site: a published Handle holds the
 * Program it names (`PublishedHandle`), and a transaction session holds the Program it was opened
 * on once (`Session`), its draft handles reaching the session through the draft value they keep.
 * A profile build keeps the take/give-back counts (`camel/profile/build_mode.h`), and
 * `graphHoldReading()` says how many tokens are held by each category and whether the two pair;
 * Release keeps only the targets themselves.
 */

#pragma once

#include "camel/core/graph_id.h"
#include "camel/profile/build_mode.h"

#include <cstdint>
#include <cstdio>
#include <iosfwd>
#include <vector>

namespace camel::runtime {

class Program;

/// What kind of value took the hold. The count a reader sees for the graph module is published
/// handles plus sessions, not one token per Handle created.
enum class GraphHoldOwner : uint8_t {
    PublishedHandle = 0,
    Session         = 1,
};

/// The category as a reader names it (`published-handle`, `session`).
const char *graphHoldOwnerName(GraphHoldOwner owner) noexcept;

/// One held target: the Program, the graph of it the holder names, and how many tokens name it. The
/// Program is what a collection keeps alive, because it carries every graph of the program.
struct GraphHoldTarget {
    const Program *program = nullptr;
    GraphId graph          = kInvalidGraphId;
    uint32_t tokens        = 0;
};

/// A move-only token for one graph hold. The destructor gives it back; `releaseGraph` gives it back
/// by hand. A default or moved-from token holds nothing, and its destructor does nothing.
class GraphHoldToken {
  public:
    GraphHoldToken() noexcept                         = default;
    GraphHoldToken(const GraphHoldToken &)            = delete;
    GraphHoldToken &operator=(const GraphHoldToken &) = delete;
    GraphHoldToken(GraphHoldToken &&other) noexcept;
    GraphHoldToken &operator=(GraphHoldToken &&other) noexcept;
    ~GraphHoldToken();

    /// Gives the hold back. A token that holds nothing does nothing.
    void reset() noexcept;

    bool held() const noexcept { return program_ != nullptr; }
    const Program *program() const noexcept { return program_; }
    GraphId graph() const noexcept { return graph_; }
    GraphHoldOwner owner() const noexcept { return owner_; }

  private:
    friend GraphHoldToken holdGraph(const Program &, GraphId, GraphHoldOwner);

    const Program *program_ = nullptr;
    GraphId graph_          = kInvalidGraphId;
    GraphHoldOwner owner_   = GraphHoldOwner::PublishedHandle;
};

/// Takes one hold of `graph` in `program`: the Program is a root until the token is given back. The
/// token is the only reference the registry has, so the caller gives back exactly what it took.
GraphHoldToken holdGraph(const Program &program, GraphId graph, GraphHoldOwner owner);

/// Gives back the hold `token` holds; afterwards the token holds nothing.
void releaseGraph(GraphHoldToken &token) noexcept;

/// The held targets, one row per (Program, graph) with the tokens that name it: the root
/// enumeration a graph-space collection reads.
std::vector<GraphHoldTarget> heldGraphsForRoots();

/// The debug counts: tokens held now (by category), distinct targets, and the take/give-back
/// pairing. A profile build keeps them (camel/profile/build_mode.h); in Release the registry still
/// counts the targets it holds, and every reading here answers zero.
struct GraphHoldReading {
    uint64_t tokens                = 0;
    uint64_t targets               = 0;
    uint64_t publishedHandleTokens = 0;
    uint64_t sessionTokens         = 0;
    uint64_t acquired              = 0;
    uint64_t released              = 0;
    uint64_t unknownReleases       = 0;
};

GraphHoldReading graphHoldReading() noexcept;

/// Writes the reading to `out` as one `camel-hold:` line. A profile build writes one; in Release
/// nothing is written, and nothing goes to a standard stream unless a caller asks for the reading.
void printGraphHoldReadings(std::FILE *out) noexcept;

/// Runs the graph-hold self-test for a Program of the graph space: seven published-handle tokens
/// and one session token are taken, the reading and the root enumeration are checked, and the
/// tokens are given back. Writes one `GRAPH_HOLD_SELFTEST ok ...` line naming the counts the run
/// saw; throws std::runtime_error naming the first disagreement. For the `std::gc::blocks` pass,
/// and only a profile build runs it: in Release the calls are compiled out, so the pass prints the
/// other self-test lines alone.
void debugRunGraphHoldSelfTest(const Program &program, std::ostream &out);

} // namespace camel::runtime
