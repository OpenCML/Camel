// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Draft-editing helpers shared by the generic optimization passes (see rewrite.h).
 */

#include "rewrite.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/shaped_operators.h"
#include "camel/facts/arrangeable.h"
#include "camel/runtime/control.h"
#include "camel/runtime/cycle.h"

#include "camel/core/operator_traits.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/node_operator.h"
#include "camel/utils/log.h"

#include "camel/core/type/intern.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <format>
#include <span>
#include <stdexcept>
#include <vector>

namespace camel::passes::generic {

namespace {

/// What the sweep has taken, counted by the kind of node it took. A count is the only reading that
/// says an extension to the sweep is doing work rather than leaving the graph it was written for
/// untouched: a plan can assert that a case loses a closure, but not how many it lost.
std::array<size_t, static_cast<size_t>(camel::runtime::GCNodeKind::Dead) + 1> sweepRemovals{};

} // namespace

void noteSweepRemoval(camel::runtime::GCNodeKind kind) {
    const auto index = static_cast<size_t>(kind);
    if (index < sweepRemovals.size()) {
        ++sweepRemovals[index];
    }
}

size_t sweepRemovalsOf(camel::runtime::GCNodeKind kind) {
    const auto index = static_cast<size_t>(kind);
    return index < sweepRemovals.size() ? sweepRemovals[index] : 0;
}

void resetSweepRemovals() { sweepRemovals.fill(0); }

using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;
using camel::runtime::kInvalidNodeRef;


size_t eraseOrphanedChainGates(camel::runtime::GraphTransaction &transaction) {
    return transaction.edit().eraseOrphanedChainGates();
}

namespace {

/// A hash of what a draft decoded from `graph` holds: the node records and their columns, the
/// payloads, the ports, the constants and the types. The graphs it refers to are not part of it.
uint64_t contentHash(const GCGraph &graph) {
    const auto *native = graph.nodePayload();
    if (native == nullptr || native->empty()) {
        return 0;
    }
    uint64_t hash  = 0x243F6A8885A308D3ull;
    const auto mix = [&](uint64_t word) {
        hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 29;
    };
    const auto bytes = [&](const void *data, size_t size) {
        mix(size);
        if (data == nullptr) {
            return;
        }
        const auto *at = static_cast<const unsigned char *>(data);
        for (; size >= 8; size -= 8, at += 8) {
            uint64_t word;
            std::memcpy(&word, at, 8);
            mix(word);
        }
        uint64_t tail = 0;
        std::memcpy(&tail, at, size);
        mix(tail);
    };
    for (runtime::gc_cnt_t c = 0; c < native->chunkCount; ++c) {
        const runtime::GCNodeChunk &chunk = *native->chunks[c];
        const size_t nodes                = chunk.nodeCount;
        // A node record's own typeId is hashed as its canonical id, field for field around it, so
        // that every other byte of the record is hashed exactly as it is stored.
        for (size_t i = 0; i < nodes; ++i) {
            const runtime::GCNode &record = chunk.nodes()[i];
            const auto *at                = reinterpret_cast<const unsigned char *>(&record);
            bytes(at, offsetof(runtime::GCNode, typeId));
            mix(static_cast<uint64_t>(
                camel::core::type::TypeTable::instance().canonicalIdOf(record.typeId)));
            bytes(
                at + offsetof(runtime::GCNode, typeId) + sizeof(record.typeId),
                sizeof(runtime::GCNode) - offsetof(runtime::GCNode, typeId) -
                    sizeof(record.typeId));
        }
        bytes(chunk.origins, nodes * sizeof(*chunk.origins));
        bytes(chunk.permissions, chunk.permissions ? nodes * sizeof(*chunk.permissions) : 0);
        bytes(chunk.attrs, chunk.attrs ? nodes * sizeof(*chunk.attrs) : 0);
        bytes(chunk.regions, chunk.regions ? nodes * sizeof(*chunk.regions) : 0);
        bytes(chunk.edges, chunk.edgeCount * sizeof(*chunk.edges));
        bytes(chunk.payload, chunk.payloadWordCount * sizeof(*chunk.payload));
    }
    bytes(native->regionTable, native->regionCount * sizeof(*native->regionTable));
    bytes(native->regionPorts, native->regionPortCount * sizeof(*native->regionPorts));
    bytes(native->writings, native->writingCount * sizeof(*native->writings));
    bytes(native->normPorts, native->normPortCount * sizeof(*native->normPorts));
    bytes(native->withPorts, native->withPortCount * sizeof(*native->withPorts));
    bytes(native->closure, native->closureCount * sizeof(*native->closure));
    for (uint64_t scalar :
         {uint64_t{native->entryNode},
          uint64_t{native->exitNode},
          uint64_t{native->outputNode},
          uint64_t{native->returnNode},
          static_cast<uint64_t>(native->returnKind),
          // A type enters the hash as its canonical id (the id of the same structure with the
          // names in its key erased), so two graphs that differ only in which object a type is,
          // or in the dimension names one of them was written with, are one content.
          static_cast<uint64_t>(
              camel::core::type::TypeTable::instance().canonicalId(graph.funcType())),
          static_cast<uint64_t>(
              camel::core::type::TypeTable::instance().canonicalId(graph.runtimeDataType())),
          static_cast<uint64_t>(
              camel::core::type::TypeTable::instance().canonicalId(graph.staticDataType())),
          static_cast<uint64_t>(
              camel::core::type::TypeTable::instance().canonicalId(graph.closureType()))}) {
        mix(scalar);
    }
    const auto statics = graph.staticSlots();
    bytes(statics.data(), statics.size_bytes());
    return hash;
}

} // namespace

bool RewriteMemo::leftAlone(std::string_view passName, const GCGraph *graph) const {
    const auto it       = contentsByPass_.find(std::string(passName));
    const uint64_t hash = contentHash(*graph);
    return hash != 0 && it != contentsByPass_.end() && it->second.contains(hash);
}

void RewriteMemo::remember(std::string_view passName, const GCGraph *graph) {
    if (const uint64_t hash = contentHash(*graph)) {
        contentsByPass_[std::string(passName)].insert(hash);
    }
}

uint64_t graphContentHash(const GCGraph &graph) { return contentHash(graph); }

const camel::runtime::Program *rewriteReachableGraphs(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    std::string_view passName,
    const std::function<size_t(camel::runtime::GraphTransaction &)> &rewrite, size_t *rewrites,
    RewriteMemo *memo, bool (*mayRewrite)(const GCGraph &), bool checkScreens) {
    camel::runtime::RuntimeGraphDraftSession session(context, program);
    size_t total = 0;
    for (auto *g : session.collectReachableRuntimeGraphs()) {
        if ((mayRewrite && !mayRewrite(*g)) || (memo && memo->leftAlone(passName, g))) {
            if (checkScreens && rewrite(session.edit(g)) != 0) {
                throw std::runtime_error(
                    std::format(
                        "{} rewrote graph '{}', which its screen or memo had skipped.",
                        passName,
                        g->name()));
            }
            continue;
        }
        const size_t made = rewrite(session.edit(g));
        // A rewrite's own edges are not the only ones it moves: a merge hands a node's waits to the
        // users of the node it removes, so the graph has to be judged as a whole once the rewrite
        // is written, not predicted from the node pair the rewrite names. Nothing here can undo a
        // merge that has been written -- so the session is dropped and the program keeps the graph
        // it had, which is a correct graph where the rewritten one was not proved to be. The
        // judgement is the freeze's own (camel/runtime/cycle.h: one list of edge kinds, one walk),
        // and the drop is counted so that a rule composing a cycle shows up in std::stats instead
        // of quietly doing less work.
        camel::runtime::DraftCycleEdges edges(session.edit(g).graph());
        if (camel::runtime::findInputCycle(edges) != camel::runtime::kInvalidNodeRef) {
            camel::runtime::recordCycleDroppedSession();
            return program;
        }
        total += made;
        if (memo && made == 0) {
            memo->remember(passName, g);
        }
    }
    CAMEL_LOG_INFO_S("Opt", "{}: {} rewrite(s)", passName, total);
    if (rewrites) {
        *rewrites = total;
    }
    if (total == 0) {
        return program;
    }
    const camel::runtime::Program *const committed = session.commit();
    // The check every pass ends with, at the granularity of one rewrite step: `std::opt` runs
    // fold, cse, algebra, dce and order through here, so each step is checked by itself, not
    // once after all of them. A step that moves an effect past another on one
    // resource is refused here, so the next step never sees such a graph.
    if (context != nullptr &&
        checkPassBoundary(context, std::string(passName), *program, *committed)) {
        return nullptr;
    }
    return committed;
}

} // namespace camel::passes::generic
