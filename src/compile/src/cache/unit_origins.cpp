// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The source origins of a cached unit's graphs: gathering them at the write point, resolving the
 * R1 module identities at the read point, and making their records again in the reading
 * process's source context. `unit_origins.h` states the contract; `unit_body.h` states the bytes.
 */

#include "camel/compile/cache/unit_origins.h"

#include "camel/core/source/manager.h"
#include "camel/runtime/graph.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::compile::cache {
namespace {

std::string graphAt(std::size_t index) { return "graph " + std::to_string(index); }

/// Collects the origins `id` reaches through its parent and inputs into `pending`. `where` names
/// the graph node, region or graph entity that first named it, for the refusal's message.
struct PendingOrigin {
    std::uint64_t oldId = 0;
    UnitBodyOrigin value;
    std::uint64_t parentOld = 0;
    std::vector<std::uint64_t> inputsOld;
    std::vector<std::uint64_t> dependencies;
};

std::string originAt(std::size_t index) { return "source origin " + std::to_string(index + 1); }

/// The body's graphs in unit-local order, as the mutable graphs of `body` (which the caller owns):
/// the shared order of `unit_body.h` projected to the graph records it names. A body too deeply
/// nested for that order holds no graph here; it was refused when it was read.
void flatGraphsOf(UnitBody &body, std::vector<UnitBodyGraph *> &flat) {
    flat.clear();
    std::vector<UnitBodyFlatGraph> order;
    std::string detail;
    if (!camel::compile::cache::flatGraphsOf(static_cast<const UnitBody &>(body), order, detail)) {
        return;
    }
    flat.reserve(order.size());
    for (const UnitBodyFlatGraph &one : order) {
        flat.push_back(const_cast<UnitBodyGraph *>(one.graph));
    }
}

const UnitBodyOriginSource *findSource(
    std::span<const UnitBodyOriginSource> sources, const std::string &identity,
    std::string &detail) {
    for (const UnitBodyOriginSource &source : sources) {
        if (source.identity == identity) {
            return &source;
        }
    }
    detail = "the body names source file '" + identity + "', which this process does not know";
    return nullptr;
}

} // namespace

bool attachUnitBodyOrigins(
    UnitBody &body, std::span<const camel::runtime::GCGraph *const> graphs,
    const camel::source::SourceContext &source,
    const UnitBodyOriginIdentityForPath &identityForPath, std::string &detail) {
    std::vector<UnitBodyGraph *> flat;
    flatGraphsOf(body, flat);
    if (flat.size() != graphs.size()) {
        detail = "the body has " + std::to_string(flat.size()) + " graph(s) and the encoder " +
                 "offered " + std::to_string(graphs.size());
        return false;
    }
    // The graphs are stored segment 0 first and then segment 1, each in ascending ordinal order,
    // and the nested graphs follow in pre-order (the order a load checks too). Origins are
    // attached per graph, so the order is all that ties a graph's origins to the graph the encoder
    // offers at the same position.
    std::uint32_t segmentGraphs[2] = {0, 0};
    for (std::size_t index = 0; index < graphs.size(); ++index) {
        if (graphs[index] == nullptr) {
            detail = graphAt(index) + " has no runtime graph to take origins from";
            return false;
        }
        const UnitBodyGraph &graph = *flat[index];
        if (index < body.graphs.size()) {
            if (graph.segment >= body.segmentCount) {
                detail = graphAt(index) + " belongs to segment " + std::to_string(graph.segment) +
                         " of " + std::to_string(body.segmentCount);
                return false;
            }
            if (index > 0 && graph.segment < body.graphs[index - 1].segment) {
                detail = graphAt(index) + " is on segment " + std::to_string(graph.segment) +
                         " after segment " + std::to_string(body.graphs[index - 1].segment) +
                         ": a body stores its declared graphs and then its instance graphs";
                return false;
            }
            if (graph.localId != segmentGraphs[graph.segment]) {
                detail = graphAt(index) + " of segment " + std::to_string(graph.segment) +
                         " is numbered " + std::to_string(graph.localId) +
                         ": a segment's graphs are numbered from 0 without gaps";
                return false;
            }
            ++segmentGraphs[graph.segment];
        } else if (graph.segment != 2) {
            detail = graphAt(index) + " is nested and says segment " +
                     std::to_string(graph.segment) + " instead of 2";
            return false;
        }
    }

    std::map<std::uint64_t, PendingOrigin> pending;
    std::string refusal;
    std::function<bool(std::uint64_t, const std::string &)> add =
        [&](std::uint64_t id, const std::string &where) -> bool {
        if (id == 0) {
            return true;
        }
        if (pending.find(id) != pending.end()) {
            return true;
        }
        const camel::source::OriginRecord *record = source.origin(id);
        if (record == nullptr) {
            refusal = where + " names source origin " + std::to_string(id) +
                      ", which the source context does not hold";
            return false;
        }
        PendingOrigin entry;
        entry.oldId           = id;
        entry.value.stage     = static_cast<std::uint32_t>(record->stage);
        entry.value.kind      = static_cast<std::uint32_t>(record->kind);
        entry.value.label     = record->label;
        entry.value.synthetic = record->synthetic;
        entry.parentOld       = record->parent;
        entry.inputsOld       = record->inputs;
        if (record->primarySpan != camel::source::kInvalidSpanId) {
            const camel::source::SourceSpan *span = source.span(record->primarySpan);
            if (span == nullptr || !span->valid()) {
                refusal = where + " names a primary span the source context does not hold";
                return false;
            }
            const camel::source::SourceFile *file = source.sourceFile(span->fileId);
            if (file == nullptr) {
                refusal = where + " names a primary span whose source file is not in the source "
                                  "context";
                return false;
            }
            std::string identity;
            std::string why;
            if (!identityForPath || !identityForPath(file->path, identity, why)) {
                refusal = where + " is in source file '" + file->path +
                          "', which has no R1 root-relative identity" +
                          (why.empty() ? std::string() : ": " + why);
                return false;
            }
            entry.value.source      = std::move(identity);
            entry.value.startOffset = static_cast<std::uint64_t>(span->startOffset);
            entry.value.endOffset   = static_cast<std::uint64_t>(span->endOffset);
        }
        pending.emplace(id, std::move(entry));
        if (record->parent != 0 && !add(record->parent, where)) {
            return false;
        }
        for (const std::uint64_t input : record->inputs) {
            if (input != 0 && !add(input, where)) {
                return false;
            }
        }
        return true;
    };

    struct GraphRoots {
        std::vector<std::uint64_t> nodeOrigins;
        std::vector<std::uint64_t> regionOrigins;
        std::uint64_t graphOrigin = 0;
    };
    std::vector<GraphRoots> roots(graphs.size());
    for (std::size_t index = 0; index < graphs.size(); ++index) {
        const camel::runtime::GCGraph *graph = graphs[index];
        GraphRoots &graphRoots               = roots[index];
        graphRoots.nodeOrigins.resize(graph->nodeCount());
        for (std::uint32_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const std::uint64_t old =
                graph->nodeOrigin(static_cast<camel::runtime::gc_node_ref_t>(ref));
            graphRoots.nodeOrigins[ref] = old;
            if (!add(old, graphAt(index) + " node " + std::to_string(ref))) {
                detail = refusal;
                return false;
            }
        }
        graphRoots.regionOrigins.resize(graph->regionCount());
        for (std::uint32_t region = 0; region < graph->regionCount(); ++region) {
            const camel::runtime::GCRegion *record = graph->region(region);
            const std::uint64_t old                = record != nullptr ? record->origin : 0;
            graphRoots.regionOrigins[region]       = old;
            if (!add(old, graphAt(index) + " region " + std::to_string(region))) {
                detail = refusal;
                return false;
            }
        }
        graphRoots.graphOrigin = source.debugMap().graphOrigin(graph->id());
        if (!add(graphRoots.graphOrigin, graphAt(index) + "'s graph entity")) {
            detail = refusal;
            return false;
        }
    }

    // Dependencies are the unique parent/input origins of each record. A body stores them before
    // the records that use them, so a topological order is also a valid origin-table order.
    std::map<std::uint64_t, std::size_t> indegree;
    std::map<std::uint64_t, std::vector<std::uint64_t>> dependents;
    for (auto &[oldId, entry] : pending) {
        entry.dependencies.clear();
        if (entry.parentOld != 0) {
            entry.dependencies.push_back(entry.parentOld);
        }
        for (const std::uint64_t input : entry.inputsOld) {
            if (input != 0) {
                entry.dependencies.push_back(input);
            }
        }
        std::sort(entry.dependencies.begin(), entry.dependencies.end());
        entry.dependencies.erase(
            std::unique(entry.dependencies.begin(), entry.dependencies.end()),
            entry.dependencies.end());
        for (const std::uint64_t dependency : entry.dependencies) {
            if (pending.find(dependency) == pending.end()) {
                detail = "source origin " + std::to_string(oldId) + " depends on origin " +
                         std::to_string(dependency) + ", which was not collected";
                return false;
            }
            dependents[dependency].push_back(oldId);
        }
        indegree[oldId] = entry.dependencies.size();
    }
    std::priority_queue<std::uint64_t, std::vector<std::uint64_t>, std::greater<std::uint64_t>>
        ready;
    for (const auto &[oldId, count] : indegree) {
        if (count == 0) {
            ready.push(oldId);
        }
    }
    std::vector<std::uint64_t> order;
    order.reserve(pending.size());
    while (!ready.empty()) {
        const std::uint64_t id = ready.top();
        ready.pop();
        order.push_back(id);
        for (const std::uint64_t dependent : dependents[id]) {
            auto &count = indegree[dependent];
            if (--count == 0) {
                ready.push(dependent);
            }
        }
    }
    if (order.size() != pending.size()) {
        detail = "the source origins of this unit form a cycle in their parent/input links";
        return false;
    }
    if (order.size() > (std::size_t{1} << 20)) {
        detail = "the unit's graphs use more source origins than a body can carry";
        return false;
    }

    std::map<std::uint64_t, std::uint32_t> local;
    for (std::size_t index = 0; index < order.size(); ++index) {
        local.emplace(order[index], static_cast<std::uint32_t>(index + 1));
    }
    const auto localOf = [&](std::uint64_t oldId) -> std::uint32_t {
        if (oldId == 0) {
            return 0;
        }
        return local.at(oldId);
    };

    body.origins.clear();
    body.origins.reserve(order.size());
    for (const std::uint64_t oldId : order) {
        const PendingOrigin &entry = pending.at(oldId);
        UnitBodyOrigin out;
        out.source      = entry.value.source;
        out.startOffset = entry.value.startOffset;
        out.endOffset   = entry.value.endOffset;
        out.stage       = entry.value.stage;
        out.kind        = entry.value.kind;
        out.synthetic   = entry.value.synthetic;
        out.label       = entry.value.label;
        out.parent      = localOf(entry.parentOld);
        out.inputs.reserve(entry.inputsOld.size());
        for (const std::uint64_t input : entry.inputsOld) {
            if (input != 0) {
                out.inputs.push_back(localOf(input));
            }
        }
        body.origins.push_back(std::move(out));
    }
    for (std::size_t index = 0; index < flat.size(); ++index) {
        UnitBodyGraph &graph = *flat[index];
        graph.nodeOrigins.clear();
        graph.nodeOrigins.reserve(roots[index].nodeOrigins.size());
        for (const std::uint64_t old : roots[index].nodeOrigins) {
            graph.nodeOrigins.push_back(localOf(old));
        }
        graph.regionOrigins.clear();
        graph.regionOrigins.reserve(roots[index].regionOrigins.size());
        for (const std::uint64_t old : roots[index].regionOrigins) {
            graph.regionOrigins.push_back(localOf(old));
        }
        graph.graphOrigin = localOf(roots[index].graphOrigin);
    }
    return true;
}

bool resolveUnitBodyOriginSources(
    const UnitBody &body, const UnitBodyOriginLookup &lookup,
    std::vector<UnitBodyOriginSource> &sources, std::string &detail) {
    sources.clear();
    std::set<std::string> seen;
    for (const UnitBodyOrigin &origin : body.origins) {
        if (origin.source.empty() || !seen.insert(origin.source).second) {
            continue;
        }
        UnitBodyOriginSource source;
        source.identity = origin.source;
        if (!lookup || !lookup(origin.source, source.path, source.content, detail)) {
            if (detail.empty()) {
                detail = "this process has no source file for '" + origin.source + "'";
            }
            return false;
        }
        if (source.path.empty()) {
            detail = "source file '" + origin.source + "' resolved to no path";
            return false;
        }
        sources.push_back(std::move(source));
    }
    return true;
}

bool preflightUnitBodyOrigins(
    const UnitBody &body, std::span<const UnitBodyOriginSource> sources, std::string &detail) {
    for (std::size_t index = 0; index < body.origins.size(); ++index) {
        const UnitBodyOrigin &origin = body.origins[index];
        if (origin.source.empty()) {
            if (origin.startOffset != 0 || origin.endOffset != 0) {
                detail = originAt(index) + " has no source file and a non-empty span";
                return false;
            }
            continue;
        }
        const UnitBodyOriginSource *source = findSource(sources, origin.source, detail);
        if (source == nullptr) {
            return false;
        }
        if (origin.startOffset > origin.endOffset ||
            origin.endOffset > static_cast<std::uint64_t>(source->content.size())) {
            detail = originAt(index) + " has span " + std::to_string(origin.startOffset) + ".." +
                     std::to_string(origin.endOffset) + " outside '" + source->path + "' (" +
                     std::to_string(source->content.size()) + " bytes)";
            return false;
        }
    }
    return true;
}

bool materializeUnitBodyOrigins(
    const UnitBody &body, std::span<const UnitBodyOriginSource> sources,
    camel::source::SourceContext &source, std::vector<camel::source::origin_id_t> &ids,
    std::string &detail) {
    ids.assign(body.origins.size() + 1, camel::source::kInvalidOriginId);
    std::size_t withSpan = 0;
    for (const UnitBodyOrigin &origin : body.origins) {
        withSpan += origin.source.empty() ? 0 : 1;
    }
    source.reserveOrigins(withSpan, body.origins.size());
    std::unordered_map<std::string, camel::source::source_file_id_t> fileIds;
    for (std::size_t index = 0; index < body.origins.size(); ++index) {
        const UnitBodyOrigin &origin    = body.origins[index];
        camel::source::span_id_t spanId = camel::source::kInvalidSpanId;
        if (!origin.source.empty()) {
            const UnitBodyOriginSource *file = findSource(sources, origin.source, detail);
            if (file == nullptr) {
                return false;
            }
            if (origin.startOffset > origin.endOffset ||
                origin.endOffset > static_cast<std::uint64_t>(file->content.size())) {
                detail = originAt(index) + " has span " + std::to_string(origin.startOffset) +
                         ".." + std::to_string(origin.endOffset) + " outside '" + file->path +
                         "' (" + std::to_string(file->content.size()) + " bytes)";
                return false;
            }
            auto found = fileIds.find(origin.source);
            if (found == fileIds.end()) {
                const camel::source::source_file_id_t fileId =
                    source.registerFile(file->path, file->content);
                if (fileId == camel::source::kInvalidSourceFileId) {
                    detail = "source file '" + file->path + "' could not be registered";
                    return false;
                }
                found = fileIds.emplace(origin.source, fileId).first;
            }
            spanId = source.createSpan(
                found->second,
                static_cast<size_t>(origin.startOffset),
                static_cast<size_t>(origin.endOffset));
            if (spanId == camel::source::kInvalidSpanId) {
                detail = originAt(index) + " could not create its source span";
                return false;
            }
        }
        if (origin.parent > index) {
            detail = originAt(index) + " names parent origin " + std::to_string(origin.parent) +
                     ", and origins are stored in dependency order";
            return false;
        }
        std::vector<camel::source::origin_id_t> inputs;
        inputs.reserve(origin.inputs.size());
        for (const std::uint32_t input : origin.inputs) {
            if (input > index || input == 0) {
                detail = originAt(index) + " names input origin " + std::to_string(input) +
                         ", and origins are stored in dependency order";
                return false;
            }
            inputs.push_back(ids[input]);
            if (inputs.back() == camel::source::kInvalidOriginId) {
                detail = originAt(index) + " names input origin " + std::to_string(input) +
                         ", which was not materialized before it";
                return false;
            }
        }
        const camel::source::origin_id_t parent =
            origin.parent == 0 ? camel::source::kInvalidOriginId : ids[origin.parent];
        if (origin.parent != 0 && parent == camel::source::kInvalidOriginId) {
            detail = originAt(index) + " names parent origin " + std::to_string(origin.parent) +
                     ", which was not materialized before it";
            return false;
        }
        const auto stage = static_cast<camel::source::OriginStage>(origin.stage);
        const auto kind  = static_cast<camel::source::OriginKind>(origin.kind);
        const camel::source::origin_id_t created = parent == camel::source::kInvalidOriginId
                                                       ? source.createOrigin(
                                                             spanId,
                                                             stage,
                                                             kind,
                                                             origin.label,
                                                             origin.synthetic,
                                                             std::move(inputs))
                                                       : source.deriveOrigin(
                                                             parent,
                                                             stage,
                                                             kind,
                                                             origin.label,
                                                             spanId,
                                                             origin.synthetic,
                                                             std::move(inputs));
        if (created == camel::source::kInvalidOriginId) {
            detail = originAt(index) + " could not be created in the source context";
            return false;
        }
        ids[index + 1] = created;
    }
    return true;
}

} // namespace camel::compile::cache