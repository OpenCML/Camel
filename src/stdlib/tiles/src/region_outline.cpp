// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Extract eligible regions and replace them with typed calls, independent of device backend.

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_edit.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"
#include "tiles/internal/capability.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/compiled_scope.h"
#include "tiles/internal/graph_values.h"
#include "tiles/internal/host_side.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/regions.h"
#include "tiles/internal/resident_capture.h"
#include "tiles/internal/resident_flow.h"
#include "tiles/internal/tree_transfer.h"
#include <algorithm>
#include <format>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::tiles {
namespace {
/// `file:line:column` for an origin, with the file name and not its directory: an error value
/// must not differ with where the program is stored (the same reading `Builder::sourceLocationOf`
/// gives a literal; the report that prints it, `reportUnhandledError`, reads it back).
std::string sourceLocationOf(core::context::Context &context, camel::source::origin_id_t origin) {
    const auto *sourceContext = context.sourceContext().get();
    const auto *record        = sourceContext ? sourceContext->origin(origin) : nullptr;
    const auto *span          = record ? sourceContext->span(record->primarySpan) : nullptr;
    const auto *file = span && span->valid() ? sourceContext->sourceFile(span->fileId) : nullptr;
    if (file == nullptr || span->startOffset > file->content.size())
        return {};
    size_t line = 1, lineStart = 0;
    for (size_t i = 0; i < span->startOffset; ++i) {
        if (file->content[i] == '\n') {
            ++line;
            lineStart = i + 1;
        }
    }
    const size_t slash = file->path.find_last_of("/\\");
    return std::format(
        "{}:{}:{}",
        slash == std::string::npos ? file->path : file->path.substr(slash + 1),
        line,
        span->startOffset - lineStart + 1);
}

// Legacy Device transfers are leaf operations. Block transfers recurse over the
// ordinary aggregate and preserve its declaration and field order.
//
// What this pass writes into a block is an effect: a transfer reads and writes the ambient
// `tiles:driver`, and so does the exec call that stands for a segment (`module.cpp`,
// `declareResources`). Two accesses to one resource in one region must have a path between them
// (Analysis 4.1), and the statements a program writes get theirs from the chain the front end
// wrote. A node this pass inserts has no such place unless the pass gives it one, and the resource
// it writes is what orders it (`docs/design/targets/gpu/README.cn.md`: a transfer is an ordinary
// node and the order comes from the resource edge). So the effects of one control region are
// chained here, in the order this rewrite writes them: the uploads of a segment, the segment's exec
// call, and the downloads of its outputs. Nothing else orders them -- they are siblings of one
// rewrite and neither reads what the other writes -- which is why a rewrite that wrote two of them
// and no edge left a pair the commit must refuse (`RuntimeDiag::PassEffectOrder`).
//
// The edges are written once the graph is finished (`finish`), not as each node is made: whether
// two effects are already ordered is a question about the graph the commit judges, and a node
// still in the making answers it wrongly. An upload whose value is the result of an earlier
// segment reads that segment's exec call and the download of its result, but the download does not
// exist yet when the upload is written: an edge written then goes between two nodes that the
// download will later join into one path, and closes a cycle. An edge is written only where no
// path leads either way round in the finished graph.
class EffectOrder {
  public:
    /// Records that `effect` was written into the control region `region`, beside `place` -- the
    /// node of that region whose value it moves, when there is one, so that what the block wrote
    /// before and after that place keeps its order against the effect too.
    void wrote(uint32_t region, runtime::gc_node_ref_t place, runtime::gc_node_ref_t effect) {
        written_[region].push_back({place, effect});
    }
    /// Records that `before` runs before `after` because of what they read, whichever order they
    /// were written in.
    void readsBefore(runtime::gc_node_ref_t before, runtime::gc_node_ref_t after) {
        reads_.emplace_back(before, after);
    }
    /// Whether this rewrite wrote an effect into any block: a graph it rewrote but wrote no effect
    /// into owes no order.
    bool hasEffects() const { return !written_.empty(); }
    /// Writes the edges: what an effect reads runs before it, and of two effects written into one
    /// region that nothing else orders, the one written first runs first -- the place each was
    /// written beside keeping its say, because the statement before an effect and the statement
    /// after it are what the effect was written between.
    void finish(runtime::GraphDraft &draft) {
        for (const auto &[before, after] : reads_)
            order(draft, before, after);
        for (const auto &[region, written] : written_) {
            std::vector<runtime::gc_node_ref_t> chain;
            for (const auto &one : written) {
                // A value captured from an enclosing block orders its transfer by data.
                // Only a statement of this block has a place in this block's effect chain.
                if (one.first != runtime::kInvalidNodeRef && draft.alive(one.first) &&
                    draft.nodeRegion(one.first) == region)
                    chain.push_back(one.first);
                chain.push_back(one.second);
            }
            for (size_t i = 0; i + 1 < chain.size(); ++i)
                order(draft, chain[i], chain[i + 1]);
            for (size_t i = 0; i < written.size(); ++i)
                for (size_t j = i + 1; j < written.size(); ++j)
                    order(draft, written[i].second, written[j].second);
            // And the block keeps its order across the insert: a statement the program wrote before
            // an effect this rewrite wrote runs before it, and one written after it runs after it.
            // The commit asks for a path between any two accesses to one resource in one region,
            // and a statement of the block is the other side of such a pair whenever one of these
            // effects is one side of it -- an effect it inserted is a write of the driver, and a
            // `println` written beside it is a write of `stdout` the block never had to order
            // before. Neither reads the other, so nothing but this edge relates them.
            for (const auto &one : written) {
                const auto effect = one.second;
                if (!draft.alive(effect))
                    continue; // a later step erased it, and an effect that is gone keeps no place
                const uint32_t block = draft.nodeRegion(effect);
                for (runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                    if (id == effect || !draft.alive(id) || draft.nodeRegion(id) != block ||
                        !runtime::isChainStatement(draft, id))
                        continue;
                    // The statement the block wrote first runs first: the ids of a block's own
                    // statements follow the order they were written in, and an effect this rewrite
                    // wrote is appended to the block it was written into.
                    if (id < effect)
                        order(draft, id, effect);
                    else
                        order(draft, effect, id);
                }
            }
        }
    }

  private:
    /// Whether the encoder keeps an order edge that orders `id` after something: a node that may be
    /// arranged anywhere drops it (`graph.cpp`, the payload plan: `core.arrangeable`), so an
    /// ordering through such a node is not one the commit reads.
    static bool keepsOrder(const runtime::GraphDraft &draft, runtime::gc_node_ref_t id) {
        const auto *header = draft.header(id);
        if (header == nullptr)
            return false;
        if (header->kind == runtime::GCNodeKind::Dead)
            return true;
        // A conversion keeps its order even where the two types say it cannot fail: a check the
        // program wrote is read where it stands, which is what a CAST answered before the operator
        // took its place (`:op/cast`).
        if (camel::transforms::nodeOperatorOf(draft, id) == camel::transforms::NodeOperator::Cast)
            return true;
        if (!camel::facts::nodeIsFreelyArrangeable(draft, id))
            return true;
        // A branch or a loop that owns a region stands for what runs inside it, so its order is
        // the region's order and the encoder keeps it. An each is missing from this list only
        // because `nodeIsFreelyArrangeable` has refused one already (`facts.cpp`, the walk's
        // `default` arm names an EACH and answers "not freely arrangeable"): the day that arm gives
        // an each the loop's answer, this list must name `Each` too, or the encoder drops the order
        // of a node it then arranges freely.
        if (header->kind == runtime::GCNodeKind::Pick || header->kind == runtime::GCNodeKind::Loop)
            for (uint32_t region = 1; region < draft.regionCount(); ++region)
                if (draft.region(region).owner == id)
                    return true;
        return false;
    }

    /// Whether data, order or sync edges of the draft lead from `from` to `to`.
    static bool leads(
        const runtime::GraphDraft &draft, runtime::gc_node_ref_t from, runtime::gc_node_ref_t to) {
        namespace rt = runtime;
        std::vector<rt::gc_node_ref_t> work{to};
        std::unordered_set<rt::gc_node_ref_t> seen{to};
        while (!work.empty()) {
            const auto here = work.back();
            work.pop_back();
            if (here == from)
                return true;
            draft.forEachDependency(
                here,
                [&](rt::gc_node_ref_t input) {
                    if (input < draft.nodeSlotCount() && draft.alive(input) &&
                        seen.insert(input).second)
                        work.push_back(input);
                },
                keepsOrder(draft, here));
        }
        return false;
    }

    /// Orders `after` after `before` unless the graph already leads one way round. An ordering is
    /// a path, so an edge is written only where the graph does not answer it already: a second
    /// one says nothing, and the other way round makes a cycle. An effect a later step erased has
    /// no place left to order.
    static void
    order(runtime::GraphDraft &draft, runtime::gc_node_ref_t before, runtime::gc_node_ref_t after) {
        if (before == after || !draft.alive(before) || !draft.alive(after) ||
            !keepsOrder(draft, after))
            return;
        if (leads(draft, before, after) || leads(draft, after, before))
            return;
        (void)draft.appendOrderDependency(after, before);
    }

    std::unordered_map<
        uint32_t, std::vector<std::pair<runtime::gc_node_ref_t, runtime::gc_node_ref_t>>>
        written_;
    std::vector<std::pair<runtime::gc_node_ref_t, runtime::gc_node_ref_t>> reads_;
};

core::type::Type *segmentResidentType(core::type::Type *host, bool blocks) {
    return blocks ? blockResidentType(host) : residentType(host);
}

enum class TransferMode { Legacy, Blocks, RestoreScalars };

runtime::gc_node_ref_t transferAggregate(
    runtime::GraphDraft &draft, runtime::gc_node_ref_t input, core::type::Type *host, bool upload,
    operator_t operation, const std::string &uri, EffectOrder &effects, uint32_t region,
    TransferMode mode) {
    namespace rt   = runtime;
    namespace ty   = core::type;
    auto *resident = segmentResidentType(host, mode != TransferMode::Legacy);
    if (!resident)
        throw std::runtime_error("Tiles region transfer has an unsupported aggregate leaf");
    if (mode == TransferMode::RestoreScalars && resident->equals(host))
        return input;
    const bool tuple = host->code() == ty::TypeCode::Tuple;
    if (mode != TransferMode::Blocks && (tuple || host->code() == ty::TypeCode::Struct)) {
        auto *source       = upload ? host : resident;
        const size_t count = tuple ? static_cast<ty::TupleType *>(host)->size()
                                   : static_cast<ty::StructType *>(host)->size();
        std::vector<rt::gc_node_ref_t> fields;
        for (size_t i = 0; i < count; ++i) {
            auto *fieldType  = tuple ? static_cast<ty::TupleType *>(source)->typeAt(i)
                                     : static_cast<ty::StructType *>(source)->typeAt(i);
            auto *hostField  = tuple ? static_cast<ty::TupleType *>(host)->typeAt(i)
                                     : static_cast<ty::StructType *>(host)->typeAt(i);
            const auto field = tuple ? draft.addMemberReadNode(
                                           fieldType,
                                           static_cast<uint32_t>(i),
                                           draft.allocateRuntimeSlot(fieldType))
                                     : draft.addMemberReadNode(
                                           fieldType,
                                           static_cast<ty::StructType *>(host)->fieldName(i),
                                           draft.allocateRuntimeSlot(fieldType));
            draft.setNormInputs(field, std::span(&input, 1));
            fields.push_back(transferAggregate(
                draft,
                field,
                hostField,
                upload,
                operation,
                uri,
                effects,
                region,
                mode));
        }
        return packGraphAggregate(draft, upload ? resident : host, fields);
    }
    auto *type        = upload ? resident : host;
    const auto result = draft.addOperNode(type, operation, uri, draft.allocateRuntimeSlot(type));
    draft.setNormInputs(result, std::span(&input, 1));
    effects.wrote(region, input, result);
    return result;
}

using GraphEffects = std::unordered_map<runtime::GCGraph *, EffectOrder>;

/// Writes every planned observation into the graph it was planned for, and answers whether it
/// placed them all. The plan and the walk below are one set (`reuseResidentCaptures` keeps the plan
/// inside the closure this walks), so a leftover is this pass losing its own proof: the value it
/// names would be read on the host without its download.
bool writeBlockObservations(
    core::context::Context &context, runtime::RuntimeGraphDraftSession &session,
    const runtime::ResourceOwner &staged, const SegmentDeviceOps &device,
    std::span<const BlockObservation> observations, GraphEffects &orders) {
    namespace rt = runtime;
    std::unordered_map<const rt::GCGraph *, std::vector<const BlockObservation *>> byGraph;
    for (const auto &observation : observations)
        byGraph[observation.graph].push_back(&observation);

    for (auto *graph : session.collectReachableRuntimeGraphs()) {
        const auto *frozen = rt::ownerGraphById(staged, graph->id());
        const auto items   = byGraph.find(frozen);
        if (items == byGraph.end())
            continue;

        // Encoding can compact node IDs. Read the same mapping the commit
        // uses, before allocating any observation nodes in the draft.
        std::vector<rt::gc_node_ref_t> toDraft;
        if (frozen != graph) {
            const auto toFrozen = session.committedNodeRefs(graph);
            toDraft.resize(frozen->nodeCount(), rt::kInvalidNodeRef);
            for (rt::gc_node_ref_t ref = 0; ref < toFrozen.size(); ++ref)
                if (toFrozen[ref] != rt::kInvalidNodeRef)
                    toDraft.at(toFrozen[ref]) = ref;
        }
        const auto draftRef = [&](rt::gc_node_ref_t ref) {
            if (toDraft.empty() || ref == rt::kInvalidNodeRef)
                return ref;
            return toDraft.at(ref);
        };
        const rt::ControlRegions control(*frozen);
        auto &draft   = session.edit(graph).edit();
        auto &effects = orders[graph];
        rt::GraphDraft::NamedEdit edit(draft, rt::EditKind::Outline);
        std::map<std::pair<uint32_t, rt::gc_node_ref_t>, rt::gc_node_ref_t> downloads;
        // The first observation reader a download was written for: the place in its block the
        // copy is made beside. A host read of a part is served from the copy only where it is
        // written after that place.
        std::map<std::pair<uint32_t, rt::gc_node_ref_t>, rt::gc_node_ref_t> downloadPlaces;
        for (const auto *observation : items->second) {
            const auto value  = draftRef(observation->value);
            const auto reader = draftRef(observation->reader);
            if (!draft.alive(value) ||
                (observation->reader != rt::kInvalidNodeRef && !draft.alive(reader)))
                throw std::logic_error("Tiles residency observation did not map to its draft");
            if (!observation->hostCaptures.empty()) {
                const auto where          = control.controlOf(observation->reader);
                const auto originalInputs = draft.withInputsOf(value);
                std::vector<rt::gc_node_ref_t> inputs(originalInputs.begin(), originalInputs.end());
                draft.setInsertRegion(where);
                for (auto frozenCapture : observation->hostCaptures) {
                    const auto capture = draftRef(frozenCapture);
                    if (!draft.alive(capture) || std::ranges::find(inputs, capture) == inputs.end())
                        throw std::logic_error(
                            "Tiles host closure capture did not map to its draft");
                    auto *type      = draft.header(capture)->dataType;
                    const auto host = draft.addOperNode(
                        type,
                        device.download,
                        device.downloadUri,
                        draft.allocateRuntimeSlot(type));
                    draft.setNormInputs(host, std::span(&capture, 1));
                    draft.setNodeOrigin(host, draft.nodeOrigin(capture));
                    // Preserve the reader's existing prerequisites. The new BIND makes the
                    // download a data dependency of just this opaque invocation.
                    const auto after = [&](rt::gc_node_ref_t predecessor) {
                        if (control.controlOf(predecessor) == where)
                            effects.readsBefore(draftRef(predecessor), host);
                    };
                    using camel::graph::EdgeKind;
                    const auto &view = frozen->view();
                    for (auto kind : {EdgeKind::Sync, EdgeKind::Order})
                        for (auto predecessor : view.predecessors(observation->reader, kind))
                            after(predecessor);
                    effects.wrote(where, reader, host);
                    std::ranges::replace(inputs, capture, host);
                }
                const auto target  = frozen->calleeIdOf(observation->value);
                auto *closureType  = draft.header(value)->dataType;
                const auto closure = draft.addBindNode(
                    target,
                    closureType,
                    inputs,
                    draft.allocateRuntimeSlot(closureType));
                draft.setNodeOrigin(closure, draft.nodeOrigin(value));
                draft.replaceInput(
                    rt::DraftEdgeKind::Data,
                    reader,
                    value,
                    closure,
                    observation->role);
                continue;
            }
            uint32_t where = 0;
            if (reader != rt::kInvalidNodeRef) {
                where                = control.controlOf(observation->reader);
                const auto available = control.controlOf(observation->value);
                // A control owner can read what its nested region yields.
                // Its download has to run in that region as well.
                if (!control.within(where, available))
                    where = available;
            }
            auto [found, inserted] = downloads.try_emplace({where, value}, rt::kInvalidNodeRef);
            if (inserted) {
                auto *type = draft.header(value)->dataType;
                draft.setInsertRegion(where);
                found->second = draft.addOperNode(
                    type,
                    device.download,
                    device.downloadUri,
                    draft.allocateRuntimeSlot(type));
                draft.setNormInputs(found->second, std::span(&value, 1));
                draft.setNodeOrigin(found->second, draft.nodeOrigin(value));
                effects.wrote(where, value, found->second);
            }
            if (observation->reader != rt::kInvalidNodeRef) {
                auto &place = downloadPlaces[{where, value}];
                if (place == rt::kInvalidNodeRef || observation->reader < place)
                    place = observation->reader;
            }
            const auto downloaded = found->second;
            if (reader != rt::kInvalidNodeRef) {
                draft.replaceInput(
                    rt::DraftEdgeKind::Data,
                    reader,
                    value,
                    downloaded,
                    observation->role);
            } else {
                if (draft.outputNode() == value)
                    draft.setOutputNode(downloaded);
                if (draft.exitNode() == value)
                    draft.setExitNode(downloaded);
                if (draft.returnNode() == value)
                    draft.setReturnNode(downloaded, draft.returnKind());
            }
        }
        // A value the host has read has a host copy. A host read of any part of it takes the part
        // from that copy instead of moving the part again: one value crosses once, however many
        // readers it has (`values.cn.md` 4, "下载一次，不论有几个读者"; two transfers of one value
        // are one value's and can be merged). The part read is an operator the record says hands
        // back a part of its operand (`OperShape::Access`), not a name this pass lists; readers
        // are taken one by one: a reader on the device keeps the device part, and only host
        // readers are rerouted. A call runs its callee's body: a call of a device body is a
        // device reader, a call of a host body (an untagged closure, a native operator) is a
        // host reader.
        //
        // A reader the copy cannot serve is left alone, by where it runs. The copy is made in
        // `where`'s block, beside the first reader the download was written for
        // (`downloadPlaces`):
        // - a reader in another block keeps its own read: the copy is written in `where`'s
        //   block, so a reader outside a branch the copy is not in, or in a block nested inside
        //   `where` that would have to carry the copy across its port, reads no copy;
        // - a reader the block wrote before the download's place may run before the copy is
        //   made, and a copy of its own is not the one the value's other readers share; the
        //   block's statements run in the order the block wrote them, and their refs follow
        //   that order;
        // - a reader the block wrote after the place reads a part read of the copy, and its
        //   data dependence on the copy puts the copy before it: the part read is the only
        //   path from the value to that reader, so every path to the reader passes through the
        //   download.
        // A part download this pass erases leaves an effect `finish` skips (an effect a later
        // step erased has no place left to order).
        const auto &view      = frozen->view();
        const auto hostReader = [&](rt::gc_node_ref_t reader) {
            if (placementOf(view, reader).onDevice())
                return false;
            if (const auto *callee = calleeGraphOf(staged, *frozen, reader);
                callee != nullptr && bodyPlacementOf(callee->view()).onDevice())
                return false;
            return true;
        };
        const auto afterDownload =
            [&](rt::gc_node_ref_t reader, uint32_t where, rt::gc_node_ref_t place) {
                return place != rt::kInvalidNodeRef && control.controlOf(reader) == where &&
                       reader > place;
            };
        // The part read of the host copy, shared by the readers of one part in one region.
        std::map<std::pair<uint32_t, rt::gc_node_ref_t>, rt::gc_node_ref_t> partReads;
        const auto partReadOf = [&](uint32_t where,
                                    rt::gc_node_ref_t copyNode,
                                    rt::gc_node_ref_t part,
                                    rt::gc_node_ref_t partFrozen) {
            auto [found, inserted] = partReads.try_emplace({where, part}, rt::kInvalidNodeRef);
            if (!inserted)
                return found->second;
            // The part read has a payload -- it is an operator the record calls a part read --
            // and the copy's read is the same operator, with the overload the part read took.
            // The identity is copied: the operator the part read names, not looked up by name.
            const auto *read = frozen->nodeBodyAs<rt::GCOperBody>(partFrozen);
            if (read == nullptr)
                return found->second;
            auto *type = draft.header(part)->dataType;
            draft.setInsertRegion(where);
            found->second = draft.addOperNode(
                type,
                nullptr,
                read->oper,
                draft.allocateRuntimeSlot(type),
                read->signature);
            draft.setNormInputs(found->second, std::span(&copyNode, 1));
            const auto members = draft.withInputsOf(part);
            if (!members.empty())
                draft.setWithInputs(found->second, members);
            draft.setNodeOrigin(found->second, draft.nodeOrigin(part));
            return found->second;
        };
        std::vector<rt::gc_node_ref_t> leafDownloads;
        for (const auto &[key, downloaded] : downloads) {
            const auto where   = key.first;
            const auto copy    = key.second;
            const auto placeIt = downloadPlaces.find(key);
            const auto place =
                placeIt == downloadPlaces.end() ? rt::kInvalidNodeRef : placeIt->second;
            rt::gc_node_ref_t value = copy;
            if (!toDraft.empty()) {
                const auto mapped = std::ranges::find(toDraft, copy);
                if (mapped == toDraft.end())
                    continue;
                value = static_cast<rt::gc_node_ref_t>(mapped - toDraft.begin());
            }
            for (rt::gc_node_ref_t partFrozen = 0; partFrozen < frozen->nodeCount(); ++partFrozen) {
                if (view.shapeOf(partFrozen) != camel::ops::OperShape::Access)
                    continue;
                const auto member = transforms::memberReadOf(*frozen, partFrozen);
                if (!member || member->value != value || control.controlOf(partFrozen) != where)
                    continue;
                const auto part = draftRef(partFrozen);
                if (part == rt::kInvalidNodeRef || !draft.alive(part))
                    continue;
                for (auto group :
                     {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
                    for (auto reader : view.users(partFrozen, group)) {
                        if (!hostReader(reader) || !afterDownload(reader, where, place))
                            continue;
                        const auto leafIt = downloads.find({where, part});
                        const auto leaf =
                            leafIt == downloads.end() ? rt::kInvalidNodeRef : leafIt->second;
                        const auto readerDraft = draftRef(reader);
                        if (readerDraft == rt::kInvalidNodeRef || !draft.alive(readerDraft))
                            continue;
                        rt::gc_node_ref_t old = rt::kInvalidNodeRef;
                        rt::PortRole role     = rt::PortRole::Normal;
                        for (auto candidate : {rt::PortRole::Normal, rt::PortRole::Context}) {
                            const auto inputs = candidate == rt::PortRole::Normal
                                                    ? draft.normInputsOf(readerDraft)
                                                    : draft.withInputsOf(readerDraft);
                            if (std::find(inputs.begin(), inputs.end(), part) != inputs.end()) {
                                old  = part;
                                role = candidate;
                                break;
                            }
                            if (leaf != rt::kInvalidNodeRef &&
                                std::find(inputs.begin(), inputs.end(), leaf) != inputs.end()) {
                                old  = leaf;
                                role = candidate;
                                break;
                            }
                        }
                        if (old == rt::kInvalidNodeRef)
                            continue; // a value node of the block: its value is set, not an input
                        const auto partRead = partReadOf(where, downloaded, part, partFrozen);
                        if (partRead == rt::kInvalidNodeRef)
                            continue;
                        draft.replaceInput(
                            rt::DraftEdgeKind::Data,
                            readerDraft,
                            old,
                            partRead,
                            role);
                        if (old == leaf)
                            leafDownloads.push_back(leaf);
                    }
                }
            }
        }
        // A leaf download whose every host reader now reads the copy moves nothing anyone reads:
        // the leaf still crosses, once, as part of the copy.
        for (auto leaf : leafDownloads) {
            if (!draft.alive(leaf) || leaf == draft.exitNode() || leaf == draft.outputNode() ||
                leaf == draft.returnNode())
                continue;
            bool read = false;
            for (rt::gc_node_ref_t id = 0; id < draft.nodeSlotCount() && !read; ++id) {
                if (id == leaf || !draft.alive(id))
                    continue;
                for (auto input : draft.normInputsOf(id))
                    read = read || input == leaf;
                for (auto input : draft.withInputsOf(id))
                    read = read || input == leaf;
            }
            if (!read)
                draft.eraseNode(leaf);
        }
        draft.setInsertRegion(0);
        byGraph.erase(items);
    }
    if (byGraph.empty())
        return true;
    // A planned observation names a graph this walk does not visit, so no download would be written
    // for it and the value would reach its host reader as it is. The message names the graph and
    // the value, at the position the value is written: the fault is this pass losing its own proof,
    // and a report without a position hides which value it lost.
    auto diag       = context.rtmDiags()->of(core::error::RuntimeDiag::PassInternalError);
    bool positioned = false;
    std::string text;
    for (const auto &[graph, items] : byGraph) {
        for (const auto *observation : items) {
            if (!text.empty())
                text += "; ";
            text += graph->name().empty() ? std::string("<unnamed>") : graph->name();
            text += " node " + std::to_string(static_cast<unsigned long long>(observation->value));
            if (positioned || observation->value == rt::kInvalidNodeRef)
                continue;
            const auto origin = graph->nodeOrigin(observation->value);
            if (origin != camel::source::kInvalidOriginId) {
                diag.atOrigin(origin);
                positioned = true;
            }
        }
    }
    diag.commit(
        "tiles::compile",
        "Tiles residency found an observation outside the rewrite closure: " + text);
    return false;
}

/// The node a block holds for a read of a value that happens under it: the reader itself when it is
/// written in `where`, otherwise the owner (a PICK or a LOOP) of the innermost region under `where`
/// that holds it -- that owner is the statement written in `where`. A transfer is written in
/// `where`, and an ordering never leaves the region that holds it, so this is the node it can be
/// ordered against for the read to wait for it.
runtime::gc_node_ref_t standingIn(
    const camel::graph::GraphView &g, const runtime::ControlRegions &control, uint32_t where,
    runtime::gc_node_ref_t reader) {
    namespace rt    = runtime;
    uint32_t region = control.controlOf(reader);
    if (region == where)
        return reader;
    rt::gc_node_ref_t standing = rt::kInvalidNodeRef;
    // The view's `region(id)` answers a default record -- owner `kNoNode` -- for an id the graph
    // does not have, where the representation handed back nothing at all, so the bound is asked
    // first and an id past the graph is still "no node" here.
    for (uint32_t steps = 0; region != where && steps <= g.regionCount(); ++steps) {
        if (region >= g.regionCount())
            return rt::kInvalidNodeRef;
        standing             = g.region(region).owner;
        const uint32_t outer = control.parentControl(region);
        if (outer == region)
            return rt::kInvalidNodeRef;
        region = outer;
    }
    return standing;
}
} // namespace

namespace {
/// The declarations over the bodies this pass rewrote, stated on the drafts before the commit that
/// judges them (the pass declares the widened type, and a commit that widened it itself could not
/// tell an edit that needs a wider promise from a hand-written clause the user narrowed -- the two
/// are the same three facts, a draft, the graph it was decoded from, and a body).
///
/// `session.prepared()` encodes the drafts without judging or delivering them, which is the same
/// graph the commit's check reads, so `bodySignature` answers over this pass's body and not over
/// the one the program had. Every graph whose body reaches past the clause its draft carries gets
/// the clause the body needs (`runtime::widened`: a body no clause can be written for is left as it
/// is, and the commit's check refuses it, as it should). Every function value that names such a
/// graph is given the new type too, because a call site declares the type of the value it calls and
/// not the type of the graph behind it. Rounds, because widening a callee widens what its callers
/// have to declare.
void declareBodiesOverDrafts(
    runtime::RuntimeGraphDraftSession &session, const runtime::Program *firstPreview = nullptr) {
    namespace rt = runtime;
    for (int round = 0; round < 4; ++round) {
        const rt::Program *staged = round == 0 && firstPreview ? firstPreview : session.prepared();
        if (staged == nullptr) {
            return;
        }
        const rt::ResourceOwner stagedOwner = rt::frozenResourceOwner(*staged);
        // The graphs the program holds and the graphs this pass made: a segment is a graph the
        // program did not have, and its clause is read by its callers exactly like any other's, so
        // it is declared here too. Left out, it would be widened only after the commit
        // (`settleDeclarations`), and its callers would go on declaring the clause it no longer
        // carries -- one round behind, at a boundary that judges the program the commit published.
        std::vector<rt::GCGraph *> graphs = session.collectReachableRuntimeGraphs();
        for (auto *made : session.madeGraphs()) {
            if (std::find(graphs.begin(), graphs.end(), made) == graphs.end()) {
                graphs.push_back(made);
            }
        }
        std::vector<std::pair<rt::GCGraph *, core::type::FunctionType *>> wider;
        for (auto *graph : graphs) {
            // What the commit will carry, read from the copy: a graph this pass made has no draft
            // of its own, and the copy is the one reading that exists for every graph of the
            // closure. The draft is opened below, and only for a graph whose body is past its
            // clause: opening one is part of declaring, not a condition of measuring it.
            const auto *copy = staged->graph(graph->id());
            if (copy == nullptr) {
                continue;
            }
            const auto *type = copy->funcType();
            if (type == nullptr) {
                continue;
            }
            const auto declared = type->resources();
            if (declared.mode == core::sem::ResourceSignature::Mode::Generic) {
                continue; // a type that promises nothing covers whatever the body does
            }
            const auto body = rt::bodySignature(stagedOwner, *copy);
            if (core::sem::covers(declared, body)) {
                continue;
            }
            const auto clause = rt::widened(declared, body);
            if (!core::sem::covers(clause, body)) {
                continue; // not a clause the language can write: the commit says so instead
            }
            auto &draft = session.edit(graph).edit();
            // The edit record's high-side entry: whatever this block writes is one outline edit of
            // the graph (docs/design/evaluation/effect-facts.cn.md 4), recorded once with the union
            // of the regions it touched and one notification, rather than once per primitive it
            // calls.
            runtime::GraphDraft::NamedEdit edit(draft, runtime::EditKind::Outline);
            draft.setFuncType(type->withResources(clause));
            wider.emplace_back(graph, draft.funcType());
        }
        if (wider.empty()) {
            // Observation downloads were added after the first preview. Read
            // them before deciding that the caller declarations are settled.
            if (round == 0 && firstPreview)
                continue;
            return;
        }
        // A value that names a graph whose clause grew carries the clause it names.
        //
        // Which graphs hold such a value is read from the copy, because a caller is not always a
        // graph this pass edited: `__root__` holds the value of the entry and nothing else, so it
        // has no draft, and a loop that skipped the graphs without one would leave that call site
        // declaring a clause its callee no longer carries -- the one thing the pass boundary
        // refuses a published program for. The draft is opened as part of the rewrite.
        for (auto *graph : graphs) {
            const auto *copy = staged->graph(graph->id());
            if (copy == nullptr) {
                continue;
            }
            bool holdsWidened = false;
            for (rt::gc_node_ref_t id = 0; id < copy->nodeCount() && !holdsWidened; ++id) {
                const auto *node = copy->node(id);
                if (node == nullptr || node->kind != rt::GCNodeKind::Data || node->dataIndex >= 0) {
                    continue;
                }
                const auto *nodeType = node->dataType();
                if (nodeType == nullptr || nodeType->code() != core::type::TypeCode::Function) {
                    continue;
                }
                const size_t slot = static_cast<size_t>(-node->dataIndex);
                if (slot >= copy->staticSlots().size()) {
                    continue;
                }
                const auto *function =
                    core::rtdata::fromSlot<::Function *>(copy->staticSlots()[slot]);
                if (function == nullptr || function->graph() == nullptr) {
                    continue;
                }
                holdsWidened = std::any_of(wider.begin(), wider.end(), [&](const auto &entry) {
                    return entry.first->id() == function->graph()->id();
                });
            }
            if (!holdsWidened) {
                continue; // the value already names what its graph says
            }
            auto &draft = session.edit(graph).edit();
            // The edit record's high-side entry: whatever this block writes is one outline edit of
            // the graph (docs/design/evaluation/effect-facts.cn.md 4), recorded once with the union
            // of the regions it touched and one notification, rather than once per primitive it
            // calls.
            runtime::GraphDraft::NamedEdit edit(draft, runtime::EditKind::Outline);
            // The ids to read are the ones the encode wrote, not the draft's live-node count: the
            // first round of this loop erases the node it replaces, so the id it wrote outlives
            // `nodeCount()` -- and a scan bounded by the count stops one short of the value this
            // round has to retype, which is the value the round before it wrote.
            for (rt::gc_node_ref_t id = 0; id < copy->nodeCount(); ++id) {
                const auto *header = draft.header(id);
                if (header == nullptr || header->kind != rt::GCNodeKind::Data ||
                    header->dataIndex >= 0) {
                    continue;
                }
                auto *nodeType = header->dataType;
                if (nodeType == nullptr || nodeType->code() != core::type::TypeCode::Function) {
                    continue;
                }
                const size_t slot = static_cast<size_t>(-header->dataIndex);
                if (slot >= draft.staticSlots().size()) {
                    continue;
                }
                const auto *function =
                    core::rtdata::fromSlot<::Function *>(draft.staticSlots()[slot]);
                if (function == nullptr || function->graph() == nullptr) {
                    continue;
                }
                const auto found = std::find_if(wider.begin(), wider.end(), [&](const auto &entry) {
                    return entry.first->id() == function->graph()->id();
                });
                if (found == wider.end() || found->second == nodeType) {
                    continue; // names a graph that did not grow, or already says what it does
                }
                const auto replacement =
                    draft.materializeStaticValue(draft.staticSlots()[slot], found->second);
                draft.setNodeOrigin(replacement, draft.nodeOrigin(id));
                draft.replaceAllValueUses(id, replacement);
                draft.eraseNode(id); // its type is the one that no longer says what the body does
            }
        }
    }
}
} // namespace

// A function can return a device-computable field alongside a value whose representation
// the host owns. Delaying the first field's download can keep it in a caller's loop even
// when keeping the complete result resident would prevent a later host observation.
static std::vector<runtime::gc_node_ref_t> mixedResultFields(const runtime::GCGraph &graph) {
    const auto value = runtime::valueBehindGates(graph, graph.returnNodeRef());
    if (value == runtime::kInvalidNodeRef)
        return {};
    const auto fields = transforms::fillPayloadOf(graph, value);
    if (!fields || blockResidentType(graph.node(value)->dataType()))
        return {};
    std::vector<runtime::gc_node_ref_t> result;
    for (const auto field : fields->values) {
        const auto source = runtime::valueBehindGates(graph, field);
        if (source == runtime::kInvalidNodeRef)
            continue;
        auto *type = graph.node(source)->dataType();
        if (const auto *resident = blockResidentType(type); resident && resident->equals(type))
            result.push_back(source);
    }
    return result;
}

enum class BlockFlow { All, MixedResultFields, None };

static const runtime::Program *outlineRegionsAttempt(
    core::context::Context &context, const runtime::Program *program, runtime::GCGraph *root,
    operator_t run, const std::string &uri, size_t &count, const SegmentDeviceOps *device,
    bool refuseGpuScopes, slot_t *error, bool outlinesForDevice, bool safeFp,
    std::ostream *placement, BlockFlow flow, bool &flowRefused, bool tryInputExports,
    bool &exportsRefused, bool &hasMixedResultField) {
    namespace rt            = runtime;
    const bool tryBlockFlow = flow != BlockFlow::None;
    rt::RuntimeGraphDraftSession session(context.shared_from_this(), program, root);
    count             = 0;
    // Every graph this pass names by a function constant, with the graph that holds the constant.
    // The reference is stated on the graph's draft as the region is written, and stated again from
    // this list right before the commit reads the drafts: the commit encodes the draft it holds,
    // and `addStaticGraphRef` refuses a duplicate, so the second statement costs nothing.
    std::vector<std::pair<rt::GCGraph *, rt::GraphId>> namedCallees;
    std::vector<OriginalCapture> originalCaptures;
    const auto graphs = session.collectReachableRuntimeGraphs();
    const auto owner  = rt::frozenResourceOwner(*program);
    // A `#on(tiles::gpu(0))` scope promises that the device runs everything written in it, and (GPU
    // design 2.3, 2.4) the functions it calls are part of that scope. Code written in an arm or a
    // loop of a covered graph is that region's segment, not a reason to fall back to the host
    // (2.5), so the scope map is built before the analysis and answers it.
    const GpuScopes scopes(owner);
    if (refuseGpuScopes) {
        // A place the pass cannot claim is refused before the analysis: `tiles.gpu(i)` with
        // i != 0 anywhere, and a place Tiles does not define inside a claimed scope. The refusal
        // is a diagnostic because the place is written in the program, not a device capability
        // discovered while the scope is compiled; the graphs are left unrewritten.
        size_t refusedPlaces = 0;
        for (const auto &place : unavailablePlaces(owner, scopes)) {
            auto diag = context.rtmDiags()->of(core::error::RuntimeDiag::PlaceUnavailable);
            if (place.origin != camel::source::kInvalidOriginId) {
                diag.atOrigin(static_cast<camel::source::origin_id_t>(place.origin));
            }
            diag.commit(place.place, place.node, place.scope);
            ++refusedPlaces;
        }
        if (refusedPlaces != 0) {
            return program;
        }
    }
    // What the analysis is told about the device is the target of the pass, not the statement of a
    // scope: a pass that outlines for the device (`device` set) means what it cuts, so under it
    // every node the program did not place on the host by a fact of its own answers to the device.
    // A pass that outlines for the host keeps the scopes the program writes, and a program that
    // writes none leaves it with nothing to place, as it should.
    const GpuScopes analysisScopes(owner, outlinesForDevice);
    // Where every value of the program comes from, for the host side of the scope: a plan list, a
    // shape fact or a branch condition the host computes is the host's answer, not a device
    // program the scope is missing (`host_side.cpp`).
    HostValues hostValues(owner, *root);
    std::unordered_map<rt::GCGraph *, SegmentAnalysis> analyses;
    for (auto *graph : graphs) {
        auto analysis = analyzeRegions(
            owner,
            context.shared_from_this(),
            *graph,
            context.factsStore(),
            &analysisScopes,
            refuseGpuScopes ? RegionSelection::PlacedDevice : RegionSelection::Capabilities,
            &hostValues,
            program);
        if (placement && analysis.runtimeShape) {
            const auto [node, operand] = *analysis.runtimeShape;
            const nlohmann::json decision{
                {"graph", graph->name()},
                {"placement", "host"},
                {"reason", runtimeShapeDependency},
                {"operator", graph->nodeBodyAs<rt::GCOperBody>(node)->uri()},
                {"operand", operand + 1}};
            *placement << "TILES_PLACEMENT_FALLBACK " << decision.dump() << '\n';
        }
        analyses.emplace(graph, std::move(analysis));
    }
    // The nodes the device runs: a region member, or a loop (with the condition and the body it
    // owns) the device runs. A value such a node reads cannot be one the host computes for the
    // scope, so the host values are classified now that every graph's segmentation is known.
    {
        std::unordered_map<const rt::GCGraph *, std::vector<uint8_t>> runsOnDevice;
        for (auto *graph : graphs) {
            auto &flags = runsOnDevice[graph];
            flags.assign(graph->nodeCount(), 0);
            const auto &analysis = analyses.at(graph);
            if (analysis.runtimeShape)
                continue;
            for (rt::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id)
                if (analysis.exclusions[id].empty())
                    flags[id] = 1;
            for (const auto &region : analysis.regions)
                for (auto member : region.members)
                    if (graph->node(member)->kind == rt::GCNodeKind::Loop) {
                        const rt::LoopView view(*graph, member);
                        for (auto inner : view.regionNodes())
                            flags[inner] = 1;
                    }
        }
        hostValues.classify(
            [&](const rt::GCGraph &graph, rt::gc_node_ref_t id) {
                const auto found = runsOnDevice.find(&graph);
                return found != runsOnDevice.end() && id < found->second.size() &&
                       found->second[id] != 0;
            },
            [&](const rt::GCGraph &graph, rt::gc_node_ref_t id) {
                return scopes.covers(graph, id);
            });
    }
    // Whether `id` is inside a `#on(tiles::gpu(0))` scope: a device answer places it there
    // directly, and a graph the scope reaches places every node it did not explicitly tag for the
    // host. A `#on(host)` fact is the host escape the design keeps, so it is never part of a
    // device promise.
    const auto nodeInScope = [&](auto &graph, rt::gc_node_ref_t id) {
        return scopes.covers(graph, id);
    };
    const auto scopeNameOf = [&](auto &graph) {
        // The message names the scope the source wrote, not the unit a stamp made of a function
        // only the device calls (design 2.4; `GpuScopes::writtenScopeOf`). A graph in a scope only
        // by being called carries no body fact of its own, and `scopeOf` already answers its
        // written scope there.
        if (const auto *written = scopes.writtenScopeOf(graph); written != nullptr)
            return std::string(written->name());
        const auto *scope = scopes.scopeOf(graph);
        return std::string((scope == nullptr ? &graph : scope)->name());
    };
    const auto regionInScope = [&](auto &graph, const Segment &region) {
        if (!refuseGpuScopes)
            return false;
        for (const auto member : region.members) {
            if (nodeInScope(graph, static_cast<rt::gc_node_ref_t>(member)))
                return true;
        }
        return false;
    };
    if (refuseGpuScopes) {
        // One answer per scope, naming every operator it cannot run and why each one cannot (GPU
        // design 2.4). Reporting per node would stop at the first: a scope is one promise, and the
        // compiler answers for it once. The answer is the pass's error value
        // (`GpuScopeUnsupported`), because a pass is `(f: F) => F!` (design principles 10.1).
        //
        // Two reasons survive from the two diagnostics this replaced, and both are the same
        // refusal of the same promise: an operator no module lowers for the device at all, and an
        // operator that has a device implementation the device compiler still refuses at this use.
        // Each one's own wording is kept (see `list`), so an operator that has no device program
        // of its own still reads as it read before.
        struct Refusal {
            std::string name;   // The operator's URI, as the message writes it.
            std::string reason; // Why this use cannot run on the device.
            camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        };
        struct ScopeRefusals {
            std::vector<Refusal> unsupported; // No device implementation for it at all.
            std::vector<Refusal> noProgram;   // A device program exists, but not for this use.
            // A macro operator (`grad`, `with_grad`) no pass expanded: the defect is the pipeline,
            // and its repair is a pass, so it is its own group and its own diagnostic
            // (design principles 10.2).
            std::vector<Refusal> notExpanded;
        };
        const ClosureTargets callTargets(owner, *root);
        std::vector<std::pair<rt::GCGraph *, ScopeRefusals>> refusals;
        const auto groupOf = [&](auto &graph) -> ScopeRefusals & {
            for (auto &entry : refusals)
                if (entry.first == &graph)
                    return entry.second;
            refusals.emplace_back(&graph, ScopeRefusals{});
            return refusals.back().second;
        };
        // Report every node the promise cannot keep and leave the graphs alone; the pass fails on
        // the diagnostics rather than running part of the program somewhere else.
        for (auto *graph : graphs) {
            const auto &analysis = analyses.at(graph);
            std::vector<bool> ownedByDeviceWhile(graph->nodeCount());
            for (const auto &region : analysis.regions) {
                if (!regionInScope(*graph, region))
                    continue;
                for (const auto member : region.members) {
                    if (graph->node(static_cast<rt::gc_node_ref_t>(member))->kind !=
                        rt::GCNodeKind::Loop)
                        continue;
                    const rt::LoopView loop(*graph, static_cast<rt::gc_node_ref_t>(member));
                    if (loop.kind() == core::LoopKind::While)
                        for (const auto inner : loop.regionNodes())
                            ownedByDeviceWhile[inner] = true;
                }
            }
            for (const auto id : rt::liveNodesOf(*graph)) {
                if (graph->node(id)->kind != rt::GCNodeKind::Call || !nodeInScope(*graph, id))
                    continue;
                const auto *target = callTargets.at(*graph, id);
                if (!target)
                    target = calleeGraphOf(owner, *graph, id);
                // The refusal that survives is the design's own
                // (docs/design/targets/gpu/placement.cn.md 4: a node whose placement cannot be
                // determined), and it is the call whose callee the flow could not name at all. A
                // proven call is not that node: with one graph it is a unit -- a device one, or the
                // boundary an explicitly host body is -- and a finite set of them is a call the run
                // resolves, which the call-target report writes as `unresolved` and the segment
                // selection leaves as the glue between segments (a CALL node is never a segment
                // member: `graph_regions.cpp` answers `node_kind` for it, and
                // `passesOrdinaryArgument` already reads a callee only the run knows as a host
                // boundary). "Not proven" is not "proven to be the device", so a call the flow left
                // unnamed is refused rather than guessed onto either side.
                const bool proven = target != nullptr || callTargets.proven(*graph, id);
                if (!proven)
                    groupOf(*graph).noProgram.push_back(
                        {"indirect call",
                         "the callee has no proven device placement at this call",
                         graph->nodeOrigin(id)});
            }
            for (rt::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
                if (graph->node(id)->kind != rt::GCNodeKind::Oper)
                    continue;
                if (!nodeInScope(*graph, id))
                    continue;
                const auto oper = graph->nodeBodyAs<rt::GCOperBody>(id)->oper;
                const std::string name(core::OperatorTable::instance().uri(oper));
                const auto origin = graph->nodeOrigin(id);
                // A macro operator (`grad`, `with_grad`) is not an operator the device cannot
                // run: it should not be in the graph at all. The derived graph has to exist while
                // the passes run, and the pass that builds it is `std::macro` (design principles
                // 9.8), so a scope that still holds one is refused before anything is asked of the
                // device (docs/design/targets/gpu/compile.cn.md 1).
                if (core::OperatorTable::instance().isMacro(oper)) {
                    auto &group = groupOf(*graph);
                    // The function is the operator's ordinary operand; a call reads its callee as
                    // a `with` argument, so both are looked at. A function only the run produces
                    // names no graph, and no pass can expand the call that reads it: that is the
                    // scope's own defect, not a missing pass.
                    const auto operandIsKnown = [&](const auto &operands) {
                        return std::any_of(
                            operands.begin(),
                            operands.end(),
                            [&](rt::gc_node_ref_t operand) {
                                return holdsStaticFunction(*graph, operand);
                            });
                    };
                    const auto normOperands = graph->normInputsOf(id);
                    bool expandable         = operandIsKnown(normOperands);
                    if (!expandable)
                        expandable = operandIsKnown(graph->withInputsOf(id));
                    (expandable ? group.notExpanded : group.unsupported)
                        .push_back(
                            {name,
                             expandable ? "a prerequisite pass is missing"
                                        : "needs a function known at compile time",
                             origin});
                    continue;
                }
                // The accepted While owns its condition and increment. Those nodes are
                // implemented by the loop's control flow, without standalone device lowerings.
                if (ownedByDeviceWhile[id])
                    continue;
                if (analysis.runtimeShape)
                    continue;
                if (std::ranges::find(analysis.hostShapeNodes, id) != analysis.hostShapeNodes.end())
                    continue;
                // A host effect (`print`, `save_npy`, a file write) is the boundary of a device
                // scope, not an operator the device must run: the pass leaves it on the host and
                // the value it observes is downloaded there
                // (docs/design/targets/gpu/placement.cn.md 4).
                if (!touchesNothing(oper))
                    continue;
                // A conversion or a member read computes nothing the device would have to run: its
                // result is the value it was given, or one of that value's members, and the
                // specialization answers both where the value lives (`compiler.cpp`). Neither
                // device work nor a host effect, so a scope is not refused for holding one: what a
                // conversion cannot do is convert an element type the back end has no width for,
                // and that is refused where the use is, as a shape.
                if (structuralOperator(oper))
                    continue;
                // A last/length/empty reader of a loop that carries only its final state asks a
                // terminal question; the host answers it from that state and the static round
                // count, exactly as it does outside a device scope.
                if (terminalReaderOfTerminalLoop(owner, *graph, id, context.factsStore()))
                    continue;
                // A node with no device program whose value the host computes for this scope's
                // plan, shapes or control stays on the host: the device work of the scope is
                // unchanged, and the host side of it is where that work already was
                // (`docs/design/targets/gpu/placement.cn.md` section 4). Asked here, after
                // every device answer above: a node the device can run keeps its place in the
                // segment, and only a node that would be refused is adjudicated.
                if (hostValues.staysHost(*graph, id))
                    continue;
                const auto *lowering = operatorLowering(oper);
                if (!lowering || !lowering->supported() ||
                    (lowering->kind == LoweringKind::StaticShapeIndex &&
                     !staticIndexSource(*graph, id))) {
                    // A device answer on the node itself is the operator having no device
                    // implementation; an untagged graph the scope reaches adds this operator to a
                    // device unit, and the module that provides it has no device program. A body
                    // fact alone is that unit (`specializePlacementCalls` stamps one on a function
                    // only the device calls), not the operator's own answer: a fact inherited from
                    // the body says which unit the node is in, not that the module wrote a program.
                    const bool own = placementOf(graph->view(), id).scope != PlacementScope::Body;
                    auto &group    = groupOf(*graph);
                    (own ? group.unsupported : group.noProgram)
                        .push_back(
                            {name,
                             own ? "no device implementation" : "the module provides none",
                             origin});
                    continue;
                }
                // A lowering exists; the use may still have no program (a shape or element type
                // the back end refuses). An unresolved type or index instance is not a refusal:
                // the run specializes it from the actual arguments before it decides.
                const char *reason = gpuRefusal(*graph, analysis, id);
                if (reason && *reason)
                    groupOf(*graph).noProgram.push_back({name, reason, origin});
            }
        }
        const auto list = [](const std::vector<Refusal> &entries, bool predicateInName) {
            // The first group is written "operator 'x' cannot run on the device ({reason})", as the
            // refusal has always read, and takes the operator as its subject; the second carries
            // the whole predicate in its name ("operator 'x' has no device program") because that
            // is what the reason says, so the one-operator wording is the one it has always had
            // too.
            std::string names;
            if (entries.size() == 1) {
                names = "operator '" + entries[0].name + "'";
            } else {
                names = "operators ";
                for (size_t i = 0; i < entries.size(); ++i) {
                    if (i != 0)
                        names += ", ";
                    names += "'" + entries[i].name + "'";
                }
            }
            if (predicateInName)
                names += entries.size() == 1 ? " has no device program" : " have no device program";
            std::set<std::string> distinct;
            for (const auto &entry : entries)
                distinct.insert(entry.reason);
            if (distinct.size() == 1)
                return std::pair{names, entries.front().reason};
            // Several reasons: each one names the operator it belongs to, so the list of reasons
            // is readable on its own.
            std::string reasons;
            for (size_t i = 0; i < entries.size(); ++i) {
                if (i != 0)
                    reasons += "; ";
                reasons += entries[i].name + ": " + entries[i].reason;
            }
            return std::pair{names, reasons};
        };
        for (auto &[graph, scope] : refusals) {
            if (!scope.notExpanded.empty()) {
                // The repair is a pass, so the message names it (design principles 10.2: a library
                // checks its own preconditions and diagnoses the pass that is missing). This is the
                // one refusal that stays a diagnostic: the promise is not kept because the pipeline
                // is incomplete, and the compiler can say so before anything is asked of the
                // device.
                auto diag =
                    context.rtmDiags()->of(core::error::RuntimeDiag::GpuScopeMacroNotExpanded);
                const auto origin = scope.notExpanded.front().origin;
                if (origin != camel::source::kInvalidOriginId)
                    diag.atOrigin(origin);
                diag.commit(
                    scopeNameOf(*graph),
                    list(scope.notExpanded, false).first,
                    "std::macro");
            }
        }
        // Everything else a scope cannot run is one error value, not a diagnostic (design
        // principles 10.1): `tiles::compile` is `(f: F) => F!`, and what a scope can run is only
        // known once the pass has looked at the graph. The message names the scope and every
        // operator it cannot run, with the reason each one gives, so a scope that fails is answered
        // once (GPU design 2.4) and the value carries the first operator's position.
        std::string refusalsText;
        camel::source::origin_id_t refusalsOrigin = camel::source::kInvalidOriginId;
        for (auto &[graph, scope] : refusals) {
            const std::string scopeName = scopeNameOf(*graph);
            const auto add =
                [&](const std::vector<Refusal> &entries, bool predicateInName, const char *tail) {
                    if (entries.empty())
                        return;
                    if (!refusalsText.empty())
                        refusalsText += "; ";
                    const auto text = list(entries, predicateInName);
                    refusalsText += "`#on(tiles::gpu(0))` scope '" + scopeName +
                                    "': " + text.first + tail + " (" + text.second + ")";
                    if (refusalsOrigin == camel::source::kInvalidOriginId)
                        refusalsOrigin = entries.front().origin;
                };
            add(scope.unsupported, false, " cannot run on the device");
            add(scope.noProgram, true, "");
        }
        if (!refusalsText.empty() && error != nullptr) {
            *error = core::rtdata::makeErrorAt(
                std::source_location::current(),
                "GpuScopeUnsupported",
                refusalsText,
                sourceLocationOf(context, refusalsOrigin));
        }
        if (!refusals.empty())
            return program;
    }
    bool regionRefused = false;
    // What each rewritten graph's effects are, kept until the rewrite of every graph is over: the
    // order is written once, and after the declarations stop growing (see the end of this
    // function).
    GraphEffects orders;
    orders.reserve(graphs.size());
    for (auto *graph : graphs) {
        const auto &analysis = analyses.at(graph);
        if (analysis.regions.empty())
            continue;
        const auto resultFields =
            tryBlockFlow ? mixedResultFields(*graph) : std::vector<rt::gc_node_ref_t>{};
        auto &txn   = session.edit(graph);
        auto &draft = txn.edit();
        // The edit record's high-side entry: whatever this block writes is one outline edit of the
        // graph (docs/design/evaluation/effect-facts.cn.md 4), recorded once with the union of the
        // regions it touched and one notification, rather than once per primitive it calls.
        runtime::GraphDraft::NamedEdit edit(draft, runtime::EditKind::Outline);
        std::unordered_map<size_t, rt::gc_node_ref_t> resident;
        // The effects this rewrite writes, by the control region they were written in. The record
        // outlives this graph's rewrite: the edges are written once every graph is rewritten and
        // the declarations over those bodies have stopped growing.
        EffectOrder &effects = orders[graph];
        const rt::ControlRegions control(*graph);
        // Where a segment runs: the control region of its members
        // (docs/design/targets/gpu/compile.cn.md 2). An operator written in an arm runs only when
        // that arm is taken, so its call, its uploads and its downloads are written there too;
        // writing them in the body would run the untaken arm.
        const auto whereOf = [&](const Segment &region) {
            return region.members.empty()
                       ? 0u
                       : control.controlOf(static_cast<rt::gc_node_ref_t>(region.members.front()));
        };
        // An upload is read by every region that takes that value as an input, so it is written in
        // the innermost control region that encloses all of them: two arms of one branch share one
        // upload in the body, because an arm may not read what another arm wrote.
        std::unordered_map<size_t, uint32_t> uploadControl;
        for (const auto &region : analysis.regions) {
            const uint32_t where = whereOf(region);
            for (auto value : region.inputs) {
                if (std::ranges::find(region.metadataInputs, value) != region.metadataInputs.end())
                    continue;
                if (std::find(
                        analysis.residency.uploads.begin(),
                        analysis.residency.uploads.end(),
                        value) == analysis.residency.uploads.end())
                    continue;
                const auto found = uploadControl.find(value);
                if (found == uploadControl.end()) {
                    uploadControl.emplace(value, where);
                    continue;
                }
                uint32_t common = found->second;
                while (common != 0 && !control.within(where, common))
                    common = control.parentControl(common);
                found->second = common;
            }
        }
        // A loop body is a segment's region, not the upload's: the body runs once per round, and a
        // value defined outside the loop is the same in every round, so its upload is written
        // where the loop runs, raised one level at a time through nested loops while the value's
        // definition stays outside (docs/design/targets/gpu/values.cn.md 4: "a host value read by
        // a segment is uploaded once"). It stops at an arm of a PICK: an arm runs only when it is
        // taken, and a value read only in that arm is not uploaded for the arm that was not
        // chosen. A value a round produces (a state's port, an operator's result) stays in the
        // region that reads it, and downloads are not raised: what the host observes is read
        // where the reader is.
        const auto &view = control.graph();
        for (auto &[value, where] : uploadControl) {
            while (where != 0 && view.region(where).kind == camel::graph::RegionKind::LoopBody) {
                const uint32_t around  = control.parentControl(where);
                const uint32_t defined = control.controlOf(static_cast<rt::gc_node_ref_t>(value));
                if (!control.within(around, defined))
                    break;
                where = around;
            }
        }
        if (device) {
            for (auto value : analysis.residency.uploads) {
                const auto input     = static_cast<rt::gc_node_ref_t>(value);
                const auto found     = uploadControl.find(value);
                const uint32_t where = found == uploadControl.end() ? 0 : found->second;
                draft.setInsertRegion(where);
                const auto upload = transferAggregate(
                    draft,
                    input,
                    graph->node(input)->dataType(),
                    true,
                    device->upload,
                    device->uploadUri,
                    effects,
                    where,
                    device->blocks ? TransferMode::Blocks : TransferMode::Legacy);
                draft.setNodeOrigin(upload, graph->nodeOrigin(input));
                // The value is read where this upload is written, or under it: the upload has to
                // run before what reads it, so the reader -- or the branch or loop that owns the
                // read, when it is written deeper -- is ordered after the upload.
                for (auto reader : graph->view().users(input, camel::graph::PortGroup::Normal)) {
                    const auto standing = standingIn(graph->view(), control, where, reader);
                    if (standing != rt::kInvalidNodeRef && standing != upload)
                        effects.readsBefore(upload, standing);
                }
                draft.setInsertRegion(0);
                resident.emplace(value, upload);
            }
        }
        std::vector<std::pair<rt::gc_node_ref_t, rt::gc_node_ref_t>> replacements;
        for (const auto &region : analysis.regions) {
            auto extracted = extractRegion(*graph, region, context.graphIds().allocate(), safeFp);
            const bool required = regionInScope(*graph, region);
            if (required) {
                // The synthetic callee represents the same device promise as its source region.
                namespace attr = core::attr;
                extracted.graph->edit().setRegionAttrs(
                    0,
                    attr::single(attr::key("on"), placeFactValue("tiles.gpu", 0)));
            }
            const auto name = graph->name() + "/tiles.region/" + std::to_string(count++);
            // Named after the graph the region was taken out of, so it answers about its name the
            // way that graph does.
            extracted.graph->edit().setNameComesFromSource(graph->nameComesFromSource());
            auto *callee = extracted.graph->edit().encode(name, name);
            // The outlined program is published for the region graph (a function value holds its
            // graph and table, not a Program). The region graph is made beside the graph it was
            // taken out of and takes the table the region's names resolve in.
            (void)rt::makeProgram(context, program, std::span(&callee, 1));
            const rt::EnvTable *homeTable = rt::holderTableOf(*program, graph);
            auto *fn = ::Function::createAt(
                std::source_location::current(),
                callee,
                core::type::TupleType::create(std::vector<core::type::Type *>{}),
                core::mm::autoSpace(),
                homeTable);
            if (!region.metadataInputs.empty()) {
                std::vector<size_t> shapePositions;
                for (size_t i = 0; i < extracted.parameters.size(); ++i)
                    if (std::ranges::find(region.metadataInputs, extracted.parameters[i]) !=
                        region.metadataInputs.end())
                        shapePositions.push_back(i);
                markShapeParameters(fn, context.factsStore(), std::move(shapePositions));
            }
            const bool deferShapes =
                required && !canCompileRegionTemplate(fn, context.factsStore()) &&
                std::ranges::all_of(extracted.parameters, [&](size_t input) {
                    return supportsRuntimeParameter(graph->node(input)->dataType());
                });
            if (run && !deferShapes) {
                // Publish the owned compiled template as a graph fact. Draft commit
                // preserves this unedited callee's id and revision, including copies.
                try {
                    (void)compileTypes(fn, context.factsStore(), context);
                } catch (const UnsupportedComputation &e) {
                    // Once the boundary types suffice, a template refusal is a real refusal
                    // of this use. Untagged regions still use the ordinary host graph.
                    if (!required)
                        continue;
                    const auto origin =
                        graph->nodeOrigin(static_cast<rt::gc_node_ref_t>(region.members.front()));
                    const bool shape =
                        e.oper().empty() || e.reason() == UnsupportedComputation::Reason::Shape;
                    const std::string who = e.oper().empty() ? std::string("<region>") : e.oper();
                    // The pass cannot keep the scope's promise for this region, so it fails with
                    // the same error value the grouped refusal makes (design principles 10.1): what
                    // a scope can run is only known once the pass has looked at the graph. The
                    // message takes the whole predicate, as the grouped report does, and then the
                    // compiler's own sentence for it: the two-layer summary alone reads the same
                    // whichever layer refused, so the reader could not tell a fixed layer from an
                    // unfixed one.
                    if (error != nullptr) {
                        *error = core::rtdata::makeErrorAt(
                            std::source_location::current(),
                            "GpuScopeUnsupported",
                            std::format(
                                "`#on(tiles::gpu(0))` scope '{}': operator '{}' has no device "
                                "program ({}): {}",
                                scopeNameOf(*graph),
                                who,
                                shape ? "no device program for this shape"
                                      : "no device program for this operator",
                                e.what()),
                            sourceLocationOf(context, origin));
                    }
                    regionRefused = true;
                    break;
                }
            }
            if (regionRefused)
                break;
            if (refuseGpuScopes && device)
                markQueuedRegion(fn, context.factsStore());
            auto fnNode =
                draft.materializeStaticValue(core::rtdata::toSlot(fn), callee->funcType());
            // The function constant just written names the callee's graph, so the graph is a
            // static reference of this one (design 2.5: the reference table is how a program reads
            // what a graph refers to). A static slot alone holds no reference: without this entry
            // the call is written against a graph the reference table does not name, and every
            // reader that walks the table -- the commit's closure first of all -- cannot reach it.
            draft.addStaticGraphRef(callee->id());
            namedCallees.emplace_back(graph, callee->id());
            auto *type = callee->funcType()->exitType();
            std::vector<rt::gc_node_ref_t> args(
                extracted.parameters.begin(),
                extracted.parameters.end());
            if (device) {
                // A parameter the conclusion wrote nothing for is already where the segment runs:
                // it keeps the source value, and the segment reads it in place (a call between two
                // graphs of one class moves nothing, `tiles/internal/residency.h`).
                for (auto &arg : args) {
                    if (std::ranges::find(region.metadataInputs, arg) !=
                        region.metadataInputs.end())
                        continue;
                    const auto found = resident.find(arg);
                    if (found != resident.end())
                        arg = found->second;
                }
                if (region.outputs.size() == 1)
                    type = segmentResidentType(type, device->blocks);
                else {
                    std::vector<core::type::Type *> fields;
                    for (auto value : region.outputs)
                        fields.push_back(segmentResidentType(
                            graph->node(static_cast<rt::gc_node_ref_t>(value))->dataType(),
                            device->blocks));
                    type = core::type::TupleType::create(fields);
                }
            }
            rt::gc_node_ref_t call;
            // The call is written where its members were: in the region that holds them, so an
            // arm's segment runs in the arm and a loop's segment runs where the loop runs.
            draft.setInsertRegion(whereOf(region));
            std::vector<RegionInputCapture> captures;
            std::vector<size_t> ordinals;
            if (tryInputExports && tryBlockFlow && required) {
                captures = regionInputCaptures(owner, *graph, region.members, extracted.parameters);
                for (const auto &capture : captures) {
                    const auto position  = std::ranges::find(extracted.parameters, capture.input);
                    const size_t ordinal = position - extracted.parameters.begin();
                    if (args[ordinal] == capture.input &&
                        std::ranges::find(region.metadataInputs, capture.input) ==
                            region.metadataInputs.end() &&
                        std::ranges::find(ordinals, ordinal) == ordinals.end())
                        ordinals.push_back(ordinal);
                }
            }
            std::vector<rt::gc_node_ref_t> contexts{fnNode};
            auto *originalResultType = type;
            if (!ordinals.empty()) {
                // Only the private exec result is widened. The extracted graph and
                // physical plan keep their existing result types and lifetimes.
                std::vector<core::type::Type *> fields{type};
                std::vector<rt::gc_node_ref_t> positions;
                for (const auto ordinal : ordinals) {
                    fields.push_back(graph->node(extracted.parameters[ordinal])->dataType());
                    positions.push_back(draft.materializeStaticValue(
                        core::rtdata::toSlot(static_cast<int64_t>(ordinal)),
                        core::type::Type::Int64()));
                }
                type = core::type::TupleType::create(fields);
                contexts.push_back(packGraphTuple(draft, positions));
            }
            if (run) {
                const auto packed = args.size() == 1 ? args.front() : packGraphTuple(draft, args);
                call              = draft.addOperNode(
                    type,
                    run,
                    device ? device->executeUri : uri,
                    draft.allocateRuntimeSlot(type));
                draft.setNormInputs(call, std::span(&packed, 1));
            } else {
                call = draft.addCallNode(type, {}, draft.allocateRuntimeSlot(type));
                draft.setNormInputs(call, args);
            }
            draft.setWithInputs(call, contexts);
            // The callee was in no program before this edit: it is delivered because the session
            // notes it as a graph this edit made, and not because a draft reaches it (design 2.5,
            // `collectCommitClosure`; the same call `draft_outline.cpp` makes for the graph its
            // group becomes). Without it the call this line writes refers, by id, to a graph the
            // program that comes out of this commit does not hold.
            session.noteMadeGraph(callee);
            // The exec call is the second effect of this region: it reads what the uploads wrote
            // and writes the driver the downloads read, so it takes its place in the chain here and
            // reads no value of the block beside it.
            effects.wrote(whereOf(region), rt::kInvalidNodeRef, call);
            // That context argument is the segment's own function constant, so this call is the
            // segment's exec node and the template published above is its plan: a segment is an
            // exec call carrying its graph, and the report operators read the graph, not the
            // wrapper (the target form of the GPU design, docs/design/targets/gpu/placement.cn.md
            // 2, 3). The members were statements of a chain (an operator written in an arm, a loop
            // written in the body). The call takes their place in it, so the host statements
            // written around the segment keep their order against it; erasing the members then
            // closes the chains over the call. The rules are the graph-edit layer's, not this
            // pass's: `moveStatementPlaceOnto` is the one implementation of
            // docs/design/evaluation/evaluation.cn.md 7 that `jit::compile` uses too, and it hands
            // the sync and order edges to the call.
            std::vector<rt::gc_node_ref_t> members;
            members.reserve(region.members.size());
            for (auto member : region.members)
                members.push_back(static_cast<rt::gc_node_ref_t>(member));
            runtime::moveStatementPlaceOnto(txn, members, call);
            auto originalResult = call;
            if (!ordinals.empty()) {
                originalResult = draft.addMemberReadNode(
                    originalResultType,
                    uint32_t{0},
                    draft.allocateRuntimeSlot(originalResultType));
                draft.setNormInputs(originalResult, std::span(&call, 1));
                for (size_t i = 0; i < ordinals.size(); ++i) {
                    const auto input =
                        static_cast<rt::gc_node_ref_t>(extracted.parameters[ordinals[i]]);
                    auto *array       = graph->node(input)->dataType();
                    const auto placed = draft.addMemberReadNode(
                        array,
                        static_cast<uint32_t>(i + 1),
                        draft.allocateRuntimeSlot(array));
                    draft.setNormInputs(placed, std::span(&call, 1));
                    draft.setNodeOrigin(placed, graph->nodeOrigin(input));
                    for (const auto &capture : captures) {
                        if (capture.input != input)
                            continue;
                        const auto current = draft.withInputsOf(capture.closure);
                        if (std::ranges::find(current, input) == current.end())
                            continue;
                        if (std::ranges::none_of(originalCaptures, [&](const OriginalCapture &old) {
                                return old.graph == graph && old.closure == capture.closure;
                            }))
                            originalCaptures.push_back(
                                {graph, capture.closure, {current.begin(), current.end()}});
                        std::vector<rt::gc_node_ref_t> inputs(current.begin(), current.end());
                        std::ranges::replace(inputs, input, placed);
                        draft.setWithInputs(capture.closure, inputs);
                    }
                }
            }
            for (size_t i = 0; i < region.outputs.size(); ++i) {
                const auto old   = static_cast<rt::gc_node_ref_t>(region.outputs[i]);
                auto replacement = originalResult;
                if (region.outputs.size() > 1) {
                    auto *fieldType = draft.header(old)->dataType;
                    if (device)
                        fieldType = segmentResidentType(fieldType, device->blocks);
                    replacement = draft.addMemberReadNode(
                        fieldType,
                        static_cast<uint32_t>(i),
                        draft.allocateRuntimeSlot(fieldType));
                    draft.setNormInputs(replacement, std::span(&originalResult, 1));
                }
                draft.setNodeOrigin(replacement, graph->nodeOrigin(old));
                if (device) {
                    resident.emplace(old, replacement);
                    auto *hostType = graph->node(old)->dataType();
                    if (std::find(
                            analysis.residency.downloads.begin(),
                            analysis.residency.downloads.end(),
                            old) != analysis.residency.downloads.end()) {
                        // The proof can keep ordinary array blocks behind the
                        // existing type. Scalar wrappers still cross a download
                        // before they rejoin the surrounding graph.
                        const bool resultField =
                            std::ranges::find(resultFields, old) != resultFields.end();
                        hasMixedResultField |= resultField;
                        const bool delay    = flow == BlockFlow::All ||
                                              (flow == BlockFlow::MixedResultFields && resultField);
                        const auto mode     = delay            ? TransferMode::RestoreScalars
                                              : device->blocks ? TransferMode::Blocks
                                                               : TransferMode::Legacy;
                        const auto download = transferAggregate(
                            draft,
                            replacement,
                            hostType,
                            false,
                            device->download,
                            device->downloadUri,
                            effects,
                            whereOf(region),
                            mode);
                        draft.setNodeOrigin(download, graph->nodeOrigin(old));
                        replacement = download;
                    }
                }
                replacements.emplace_back(old, replacement);
            }
            draft.setInsertRegion(0);
        }
        // Host uses still refer to original IDs. Resident calls already use the
        // device map, so replacing host uses cannot route them through a download.
        for (auto [old, replacement] : replacements) {
            draft.replaceAllValueUses(old, replacement);
            for (auto &capture : originalCaptures)
                if (capture.graph == graph)
                    std::ranges::replace(capture.inputs, old, replacement);
            if (draft.outputNode() == old)
                draft.setOutputNode(replacement);
            if (draft.exitNode() == old)
                draft.setExitNode(replacement);
            if (draft.returnNode() == old)
                draft.setReturnNode(replacement, draft.returnKind());
        }
        // The nodes of the condition and of the body of a loop went with the LOOP node.
        for (const auto &region : analysis.regions)
            for (auto id : region.members)
                if (graph->node(id)->kind == rt::GCNodeKind::Loop)
                    for (auto inner : rt::LoopView(*graph, id).regionNodes())
                        draft.eraseNode(inner);
        for (const auto &region : analysis.regions)
            for (auto it = region.members.rbegin(); it != region.members.rend(); ++it)
                draft.eraseNode(static_cast<rt::gc_node_ref_t>(*it));
        // The graph is finished: every effect this rewrite writes exists and every statement it
        // replaced is erased, so the question the order answers -- is there already a path between
        // these two? -- is now a question about the graph the commit judges. The answer is not
        // written here, though: a declaration can still grow over these bodies, and the check reads
        // the declarations the program ends with.
    }
    if (regionRefused)
        return program;
    if (count == 0) {
        return program;
    }
    const rt::Program *firstPreview = nullptr;
    if (tryBlockFlow) {
        // The proof must see the actual outlined graph, including host fallback
        // and mixed-result projections. The encoded draft is private until
        // its host observations have been restored and the commit checks it.
        firstPreview = session.prepared();
        // The preview holds the rewritten graph table before commit sets its root.
        const auto *entry = firstPreview->graph(root->id());
        const auto previewOwner = rt::frozenResourceOwner(*firstPreview);
        // The provisional capture edges keep their private projections alive in
        // this preview. Retry without them if an escape or a host read would change.
        if (!preservesCaptureObservations(session, previewOwner, *entry, originalCaptures)) {
            exportsRefused = true;
            return program;
        }
        const auto observations = reuseResidentCaptures(
            session,
            previewOwner,
            *entry,
            core::OperatorTable::instance().intern(device->uploadUri));
        if (!observations) {
            flowRefused = true;
            return program;
        }
        // The write names the value it could not place and reports it as this pass's own defect, so
        // the attempt stops here: a second attempt would meet the same plan and report it again.
        if (!writeBlockObservations(context, session, previewOwner, *device, *observations, orders))
            return program;
    }
    // The type over each body this pass rewrote, declared by this pass and not by the commit: the
    // bodies it made hold a device submission, which reaches the ambient `tiles:driver`, and the
    // clause they inherited speaks of the host body they replaced.
    declareBodiesOverDrafts(session, firstPreview);
    // The order of the effects this rewrite wrote, written once and after the declarations have
    // stopped growing: widen the whole program's declarations to a
    // fixpoint first, then order the effects, once. A graph's clause can still
    // grow here (a caller of a grown callee grows too, `__root__` included, and this pass rewrites
    // no node of it), and the check that judges the order reads the declarations the program ends
    // with, so an edge written before the last widening would be written against a program that no
    // longer exists. Ordering after the last draft this pass opens also answers the other half:
    // nothing erases or inserts a node after this, so the graph the edges are written on is the
    // graph the commit publishes.
    for (auto &[graph, effects] : orders) {
        if (effects.hasEffects())
            effects.finish(session.edit(graph).edit());
    }
    // The draft the commit reads is the draft this session holds now, so the references this pass
    // stated while the regions were written are stated once more here, on that same draft and the
    // same graph, and the commit carries them out with the rest of the edit.
    for (const auto &[graph, callee] : namedCallees) {
        session.edit(graph).edit().addStaticGraphRef(callee);
    }
    try {
        const auto *committed = session.commit();
        if (committed)
            carryTargetFacts(context.factsStore(), session.committedGraphs());
        return committed;
    } catch (const rt::GraphCommitRefused &refusal) {
        const auto &violation = refusal.violation();
        if (!tryBlockFlow || violation.check != rt::CommitCheck::Effect)
            throw;
        // The commit's effect check runs before publication. An optional placement
        // edit that cannot state its host observation is discarded and retried.
        if (tryInputExports)
            exportsRefused = true;
        else
            flowRefused = true;
        return program;
    }
}

const runtime::Program *outlineRegions(
    core::context::Context &context, const runtime::Program *program, runtime::GCGraph *root,
    operator_t run, const std::string &uri, size_t &count, const SegmentDeviceOps *device,
    bool refuseGpuScopes, slot_t *error, bool outlinesForDevice, bool safeFp,
    std::ostream *placement) {
    if (device &&
        (!device->upload || !device->execute || !device->download || run != device->execute))
        throw std::invalid_argument(
            "resident region rewriting requires matching transfer and execution operators");
    // Decorators may run on separate prl workers. The context's graph
    // registry needs serialized writes, including the private draft encoding.
    static std::mutex rewriteMutex;
    std::lock_guard rewriteLock(rewriteMutex);
    core::mm::NoCollectionScope noCollection;
    bool flowRefused = false, exportsRefused = false, hasMixedResultField = false;
    const auto attempt = [&](BlockFlow flow, bool exports, std::ostream *report) {
        flowRefused = exportsRefused = hasMixedResultField = false;
        size_t regions                                     = 0;
        const auto *result                                 = outlineRegionsAttempt(
            context,
            program,
            root,
            run,
            uri,
            regions,
            device,
            refuseGpuScopes,
            error,
            outlinesForDevice,
            safeFp,
            report,
            flow,
            flowRefused,
            exports,
            exportsRefused,
            hasMixedResultField);
        count = result == program ? 0 : regions;
        return result;
    };
    const auto flow = device && device->blocks ? BlockFlow::All : BlockFlow::None;
    // The placement diagnostic describes the original graph, shared by every attempt.
    const auto *outlined = attempt(flow, true, placement);
    if (exportsRefused)
        outlined = attempt(flow, false, nullptr);
    if (flowRefused && hasMixedResultField)
        outlined = attempt(BlockFlow::MixedResultFields, false, nullptr);
    if (flowRefused)
        outlined = attempt(BlockFlow::None, false, nullptr);
    return outlined;
}

const runtime::Program *settleDeclarations(
    core::context::Context &context, const runtime::Program *program,
    runtime::CommittedGraphs *out) {
    if (out != nullptr)
        out->clear();
    runtime::ResourceOwner owner = runtime::frozenResourceOwner(*program);
    runtime::CommittedGraphs tracked;
    if (out != nullptr)
        tracked = trackGraphs(owner);
    // What the rewrite did to a graph is in its body; what a caller reads is the graph's type
    // (`runtime::Resolver::accessesOf` takes a call's footprint from the callee's declared
    // clause, not from its body). A device submission is an effect -- `tiles:upload`, the segment
    // runners and `tiles:download` write the ambient `tiles:driver` -- so a body the pass gave one
    // no longer fits the `pure` clause its host body carried, and the type has to say so here, or
    // the next boundary (analysis 4.1, `PassEffectContainment`) finds the body reaching past it.
    //
    // It is not only the rewritten graphs: a caller's footprint is read through the callee's
    // declaration, so widening a callee widens what its callers have to declare, one level per
    // round. Each round only ever adds a resource to a clause and the accesses there are finite,
    // so the rounds end; a body no clause can be written for is left as it was, and the boundary
    // reports it rather than this step hiding it.
    for (;;) {
        runtime::RuntimeGraphDraftSession session(
            context.shared_from_this(),
            program,
            program->root());
        // The boundary that runs at the end of the pass asks every graph of the program it is
        // handed whether its call sites still declare what the bodies behind them do (analysis 4.1,
        // `PassEffectContainment`), so the set widened here is that same list -- the program's own
        // graphs. It is not the graphs the root reaches: a retained function no call reaches is a
        // graph of the program all the same, and a call site left at the old clause there promises
        // less than the body behind it does, exactly as one inside a graph this pass looked into
        // would. The walk the commit takes (`Program::holders` with `heldGraphs`) is narrower than
        // this list -- it does not reach a function no call, no `#impl` body and no entry table
        // names -- and walking it is what left such a call site at `pure`.
        const std::vector<runtime::GCGraph *> settled = program->graphs();
        std::vector<std::pair<runtime::GCGraph *, core::type::FunctionType *>> wider;
        for (auto *graph : settled) {
            const auto *type = graph->funcType();
            if (type == nullptr)
                continue;
            const auto declared = type->resources();
            if (declared.mode == core::sem::ResourceSignature::Mode::Generic)
                continue; // a type that promises nothing covers whatever the body does
            const auto body = runtime::bodySignature(owner, *graph);
            if (core::sem::covers(declared, body))
                continue;
            const auto clause = runtime::widened(declared, body);
            if (!core::sem::covers(clause, body))
                continue; // not a clause the language can write: the boundary says so instead
            wider.emplace_back(graph, type->withResources(clause));
        }
        if (wider.empty()) {
            if (out != nullptr)
                *out = deliveredGraphs(tracked, owner);
            return program;
        }
        for (auto &[graph, type] : wider)
            session.edit(graph).edit().setFuncType(type);
        // A call through a function value declares the value's type, not the type of the graph the
        // value names (`runtime::declaredClauseAt` reads the value, and that is what `__root__`'s
        // call of the entry is). So every value that names a graph whose clause grew is given the
        // new clause too: a value left at the old one is a call site promising less than the body
        // behind it does. A value is settled for a function it calls, which is one level: the
        // round above is what carries a widened clause on to that caller's own declaration.
        for (auto *graph : settled) {
            for (runtime::gc_node_ref_t id = 0; id < graph->nodeCount(); ++id) {
                const auto *node = graph->node(id);
                if (node == nullptr || node->kind != runtime::GCNodeKind::Data ||
                    node->dataIndex >= 0)
                    continue;
                const auto *nodeType = node->dataType();
                if (nodeType == nullptr || nodeType->code() != core::type::TypeCode::Function)
                    continue;
                const size_t slot = static_cast<size_t>(-node->dataIndex);
                if (slot >= graph->staticSlots().size())
                    continue;
                const auto *function =
                    core::rtdata::fromSlot<::Function *>(graph->staticSlots()[slot]);
                if (function == nullptr || function->graph() == nullptr)
                    continue;
                const auto found = std::find_if(wider.begin(), wider.end(), [&](const auto &entry) {
                    return entry.first->id() == function->graph()->id();
                });
                if (found == wider.end() || found->second == nodeType)
                    continue;
                auto &draft = session.edit(graph).edit();
                // The edit record's high-side entry: whatever this block writes is one outline edit
                // of the graph (docs/design/evaluation/effect-facts.cn.md 4), recorded once with
                // the union of the regions it touched and one notification, rather than once per
                // primitive it calls.
                runtime::GraphDraft::NamedEdit edit(draft, runtime::EditKind::Outline);
                // The graph keeps its static value; the replacement slot takes a count of its own.
                const auto replacement =
                    draft.materializeBorrowedStaticValue(graph->staticSlots()[slot], found->second);
                draft.setNodeOrigin(replacement, graph->nodeOrigin(id));
                draft.replaceAllValueUses(id, replacement);
                draft.eraseNode(id); // its type is the one that no longer says what the body does
            }
        }
        runtime::CommittedGraphs moved;
        program = session.commit(nullptr, false, out != nullptr ? &moved : nullptr);
        if (program != nullptr)
            owner = runtime::frozenResourceOwner(*program);
        if (out != nullptr)
            advanceTrackedGraphs(tracked, moved);
    }
}
bool isRegionExec(core::OperId oper) {
    // An operator that calls the graph of the function value it receives is one this module
    // writes for a segment (`SegmentDeviceOps::execute`, op-semantics 11.4). The module's own
    // namespace is the guard: another module's graph-calling operator is not a segment of a
    // Tiles scope.
    const auto &table = core::OperatorTable::instance();
    return table.callsGraphs(oper) && table.uri(oper).starts_with("tiles:");
}
std::vector<RegionSegment> regionSegments(const runtime::GCGraph &graph) {
    namespace td = core::rtdata;
    std::vector<RegionSegment> segments;
    for (runtime::gc_node_ref_t id = 0; id < graph.nodeCount(); ++id) {
        const auto *node = graph.node(id);
        if (node->kind != runtime::GCNodeKind::Oper)
            continue;
        if (!isRegionExec(graph.nodeBodyAs<runtime::GCOperBody>(id)->oper))
            continue;
        // The first context argument is the function value that owns the segment's graph.
        // The optional second argument selects its private input exports.
        const auto with = graph.withInputsOf(id);
        if (with.empty() || with.size() > 2)
            continue;
        const auto *carried = graph.node(with.front());
        if (carried->kind != runtime::GCNodeKind::Data || carried->dataIndex >= 0)
            continue;
        const auto slot = static_cast<size_t>(-carried->dataIndex);
        if (slot >= graph.staticSlots().size())
            continue;
        auto *type = carried->dataType();
        if (!type || type->code() != core::type::TypeCode::Function)
            continue;
        auto *function = td::fromSlot<::Function *>(graph.staticSlots()[slot]);
        if (!function || !function->graph())
            continue;
        segments.push_back(RegionSegment{id, function});
    }
    return segments;
}
} // namespace camel::tiles
