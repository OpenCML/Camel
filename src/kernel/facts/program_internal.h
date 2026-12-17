// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The solved program state and the thread's stack of pinned scopes: the part of the program
 * facts the store (facts.cpp) and the solver (program.cpp) share, and nothing a reader of the
 * framework sees. The public face is `ProgramScope` and `Store::beginProgramScope` in facts.h.
 */

#pragma once

#include "camel/facts/facts.h"

#include <atomic>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::facts {

/// The key of one program fact in a solved state's snapshot: by kind, graph identity and node,
/// which is the store's key too.
struct ProgramValueKey {
    KindId kind         = kNoKind;
    std::uint64_t graph = 0;
    NodeId node         = kWholeGraph;

    bool operator==(const ProgramValueKey &) const = default;
};

struct ProgramValueKeyHash {
    size_t operator()(const ProgramValueKey &key) const {
        size_t hash = std::hash<std::uint32_t>{}(key.kind);
        hash ^= std::hash<std::uint64_t>{}(key.graph) + 0x9e3779b97f4a7c15ULL + (hash << 6) +
                (hash >> 2);
        hash ^= std::hash<std::uint32_t>{}(key.node) + 0x9e3779b97f4a7c15ULL + (hash << 6) +
                (hash >> 2);
        return hash;
    }
};

/// What one scope's fixed point found, as the store keeps it for reads outside the scope and as
/// a scope's snapshot holds it while the scope is pinned.
struct ProgramState {
    /// The graph identity of the scope's root, and the graph identities of every function it
    /// reached (root and external entries included).
    std::uint64_t root = 0;
    std::unordered_map<std::uint64_t, const graph::Graph *> graphObjects;
    /// The graph identities of the scope and the revisions they had when it was solved. A state
    /// is fresh while every one of them still answers the same revision.
    std::unordered_map<std::uint64_t, std::uint64_t> versions;
    /// The nodes each graph had when the scope was solved: a node missing here was made after the
    /// solve and has no snapshot answer.
    std::unordered_map<std::uint64_t, std::unordered_set<NodeId>> nodes;
    /// The snapshot: the program facts of the scope, by kind, graph and node, holding the same
    /// values the store's entries hold.
    std::unordered_map<ProgramValueKey, std::shared_ptr<const void>, ProgramValueKeyHash> values;
    /// What each value fact in the snapshot reports reading: the node its local computation read,
    /// beside the call structure and summaries of its function. The store's entries hold the same
    /// reads, so a value read outside the scope is stamped with what it was derived from.
    std::unordered_map<ProgramValueKey, Reads, ProgramValueKeyHash> valueReads;
    /// The targets facts by function identity and node, for `ProgramScope::targetsOf`.
    std::unordered_map<std::uint64_t, std::unordered_map<NodeId, Targets>> targets;
    /// The calls fact of each function in the scope, for `ProgramScope::callsOf`.
    std::unordered_map<std::uint64_t, Calls> calls;
    /// The sequence-use fact of each function in the scope, for `ProgramScope::sequenceUseOf`.
    std::unordered_map<std::uint64_t, camel::core::SequenceUse> sequenceUses;
    /// Every call site the scope knows: the known ones and the ones with an unknown callee.
    std::vector<ProgramCallSite> sites;
    /// The functions whose value escaped to code the call structure cannot see (or which are
    /// entries of the scope): unknown code may call them with arguments no site states. When
    /// `globalUnknown` is set, a call site exists whose callee is unknown, so any function may be
    /// called by it and every function counts as having unknown callers.
    bool globalUnknown = false;
    std::unordered_set<std::uint64_t> unknownCallers;
    /// The summary version of each function in the scope.
    std::unordered_map<std::uint64_t, std::uint64_t> summaries;
    /// The stamp of each function's program facts: the call structure hash and the summaries of
    /// that function, its callers and its callees.
    std::unordered_map<std::uint64_t, Reads> functionReads;
    /// The hash of the call structure: the call sites and the function-value targets they run.
    std::uint64_t callStructure = 0;
    /// Set when a graph of the scope moved or ended, or a program fact was invalidated, while a
    /// scope was pinned; a dead state stops answering and the next read solves again.
    bool dead = false;

    bool covers(std::uint64_t identity) const { return versions.contains(identity); }
    bool fresh(const GraphAccess &graphs) const {
        if (dead) {
            return false;
        }
        for (const auto &[identity, version] : versions) {
            const auto object = graphObjects.find(identity);
            if (object == graphObjects.end() || object->second == nullptr || !graphs.version ||
                graphs.version(*object->second) != version) {
                return false;
            }
        }
        return true;
    }
    bool readsHold(const Reads &reads) const {
        if (!reads.callDependent) {
            return true;
        }
        if (reads.callStructure != callStructure) {
            return false;
        }
        for (const SummaryRead &summary : reads.summaries) {
            const auto it = summaries.find(summary.graph);
            if (it == summaries.end() || it->second != summary.version) {
                return false;
            }
        }
        return true;
    }
};

/// One pinned scope on the calling thread's stack.
struct ProgramPin {
    const Store *store = nullptr;
    std::shared_ptr<ProgramState> state;
};

/// The calling thread's pinned scopes, innermost last. Defined in program.cpp.
std::vector<ProgramPin> &programPins();

/// The innermost pinned scope of `store` that covers `identity`, or null.
std::shared_ptr<ProgramState> pinnedStateFor(const Store &store, std::uint64_t identity);

} // namespace camel::facts