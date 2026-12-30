// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* The regions of a graph under construction (camel/runtime/graph.h, GCRegion). */

#include "camel/core/symbol.h"
#include "camel/facts/chain_place.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace camel::runtime {

uint32_t GraphDraft::nodeRegion(gc_node_ref_t id) const {
    const DraftNodeHeader *h = header(id);
    // A node that is not in the draft has no region. Answering 0 would name the body, and 0 is a
    // region the draft really has -- `region(0)` answers the body even when the table holds nothing
    // else, and the record is written as soon as anything needs it -- so "region 0" is an actual
    // membership, not "I do not know": the asker would be told that a node it can no longer find
    // belongs to the graph's body, and would then order it, report it or read its ports as if it
    // were there. There is no region to give, so fail instead of naming one.
    GUARD(
        h != nullptr,
        "Region of a node that is not in the draft: the id was erased or never existed, and "
        "region 0 is the body, a real region, not the answer for a node that is not there.");
    return h->region;
}

void GraphDraft::setNodeRegion(gc_node_ref_t id, uint32_t region) {
    requireOneWriting("setNodeRegion");
    ++mutations_;
    DraftNode *draftNode = node(id);
    ASSERT(draftNode != nullptr, "Cannot put a missing draft node in a region.");
    ASSERT(region == 0 || region < regions_.size(), "A node is put in a region that is not there.");
    noteOriginalNode(id);
    draftNode->header.region = region;
    // The low-level entry: the node now stands in another region, which is the region the record
    // keeps of this change.
    noteEditedNode(id, true);
    // A node's control region is part of what a draft fact reads (`core.controlRegions`), so a
    // move is a change of the graph's content: tell the next reader its tree may be stale.
    touchRefs();
}

uint32_t
GraphDraft::addRegion(GCRegionKind kind, uint32_t parent, gc_node_ref_t owner, uint32_t index) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(!regions_.empty(), "A draft is made with its body region, so the table is not empty.");
    ASSERT(parent < regions_.size(), "A region is made in a region that is not there.");
    GCRegion region;
    region.kind   = kind;
    region.parent = parent;
    region.owner  = owner;
    region.index  = index;
    regions_.push_back(region);
    // `core.controlRegions` reads the region table; a new region is a new answer to it.
    touchRefs();
    return static_cast<uint32_t>(regions_.size() - 1);
}

uint32_t GraphDraft::addInlineRegion(uint32_t parent, GraphId callee, gc_node_ref_t callSite) {
    const uint32_t id = addRegion(GCRegionKind::Inline, parent);
    setRegionInline(id, callee, callSite);
    return id;
}

void GraphDraft::noteBegunBranch(gc_node_ref_t pick) { begunBranches_.push_back(pick); }

void GraphDraft::noteFinishedBranch(gc_node_ref_t pick) { finishedBranches_.push_back(pick); }

void GraphDraft::noteDiscardedBranch(gc_node_ref_t pick) { discardedBranches_.push_back(pick); }

const std::vector<gc_node_ref_t> &GraphDraft::begunBranches() const { return begunBranches_; }

const std::vector<gc_node_ref_t> &GraphDraft::finishedBranches() const { return finishedBranches_; }

const std::vector<gc_node_ref_t> &GraphDraft::discardedBranches() const {
    return discardedBranches_;
}

void GraphDraft::setRegionResult(uint32_t id, gc_node_ref_t result) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].result = result;
}

void GraphDraft::setRegionExit(uint32_t id, GCRegionExit exit) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].exit = exit;
}

GCRegionExit GraphDraft::regionExit(uint32_t id) const {
    ASSERT(id < regions_.size(), "No such region.");
    return regions_[id].exit;
}

void GraphDraft::setRegionPorts(uint32_t id, std::span<const gc_node_ref_t> ports) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    // The ports of a region go at the end of the table; the room of the old ones stays unused
    // until the graph is encoded.
    regions_[id].portBegin = static_cast<uint32_t>(regionPorts_.size());
    regions_[id].portCount = static_cast<uint32_t>(ports.size());
    regionPorts_.insert(regionPorts_.end(), ports.begin(), ports.end());
    // A port node belongs to the region it serves, as the nodes that read it do. A port node is not
    // executed -- that is the other question, and `addNode` answers it by putting the node in the
    // body -- but where it stands is this one, and the statement that writes the region's
    // parameters is the place that knows it. Without it a port of a region answers `nodeRegion`
    // with the body, so every reader that asks where a read comes from (region visibility, a loop's
    // external inputs, the exporter's binding) takes the loop's own parameter for a value from
    // outside. Idempotent for a front end that already put its ports in their region.
    //
    // Only a port node moves. A value a region's port list names is computed where it is computed
    // and is handed to the region; moving it would make an executing node a member of the block
    // that only reads it, and the membership is part of the record (`test::regions` counts it as
    // `in_outer`). The kind is read before the node is brought in, so a value node is left alone
    // altogether -- and a ref that names no node at all is kept as written, for the commit to
    // refuse (`ports_outside_table_refused`).
    for (const gc_node_ref_t port : ports) {
        if (port == kInvalidNodeRef) {
            continue;
        }
        const DraftNode *held = node(port);
        GCNodeKind kind       = GCNodeKind::Data;
        if (held != nullptr) {
            kind = held->header.kind;
        } else if (
            const GCGraph *source = baseGraph(); source != nullptr && port < source->nodeCount()) {
            if (const GCNode *sourceNode = source->node(port); sourceNode != nullptr) {
                kind = sourceNode->kind;
            }
        }
        if (kind != GCNodeKind::Port) {
            continue;
        }
        setNodeRegion(ensureDraftNode(port), id);
    }
}

void GraphDraft::setRegionInline(
    uint32_t id, GraphId callee, gc_node_ref_t callSite, uint32_t name) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].inlineOf = callee;
    regions_[id].callSite = callSite;
    // The name is the function's, kept beside its id: the id names a graph only while the program
    // holds one.
    if (name == 0 && program_ != nullptr && isValid(callee)) {
        if (const GCGraph *graph = program_->graph(callee)) {
            name = camel::core::internSymbol(graph->name());
        }
    }
    if (name != 0) {
        regions_[id].inlineName = name;
    }
}

void GraphDraft::setRegionOwner(uint32_t id, gc_node_ref_t owner, uint32_t index) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].owner = owner;
    regions_[id].index = index;
    // The owner is how the tree places arms, loop parts and EACH bodies.
    touchRefs();
}

void GraphDraft::setRegionParent(uint32_t id, uint32_t parent) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    ASSERT(parent < regions_.size(), "A region is put in a region that is not there.");
    ASSERT(
        !regionWithin(parent, id),
        "A region cannot be put in itself or in one of the regions inside it.");
    regions_[id].parent = parent;
}

void GraphDraft::inheritRegion(gc_node_ref_t input, gc_node_ref_t user, DraftEdgeSlot slot) {
    if (regions_.size() <= 1 || !inheritsRegions_) {
        return;
    }
    // Only a value read pulls a node into a region. An order or a control edge says when the user
    // runs, not what it reads: moving the user to where the producer runs would change when the
    // user runs -- an effect would run once per pass of a loop it was never written in -- and it
    // would leave the edges the user already carried pointing out of the region it was moved into.
    // A pair like that is ordered on the node that owns the region
    // (docs/design/graph-model/model.cn.md 5.2), which is the writer's business, not this move's.
    if (slot != DraftEdgeSlot::NormalPorts && slot != DraftEdgeSlot::ContextPorts) {
        return;
    }
    DraftNode *reader     = node(user);
    const DraftNode *read = node(input);
    // A PICK reads the results of its arms, and a LOOP those of its parts; an EACH reads its body's
    // result the same way. None of them is pulled into the region it owns: the node stands in the
    // region around its repetition, and its own region's nodes are the rounds it runs.
    if (reader == nullptr || read == nullptr || reader->header.kind == GCNodeKind::Pick ||
        reader->header.kind == GCNodeKind::Loop || reader->header.kind == GCNodeKind::Each) {
        return;
    }
    // A node already attached to a chain stays in that chain's region. An unattached node has no
    // chain place to preserve; a value an inner region computes is reached through its result.
    if (!view().predecessors(user, camel::graph::EdgeKind::Sync).empty() ||
        !view().successors(user, camel::graph::EdgeKind::Sync).empty()) {
        return;
    }
    // Inline, Block and Atomic regions only say where code came from: their values are read from
    // outside.
    const auto controlOf = [&](uint32_t region) {
        while (region != 0 && region < regions_.size() &&
               (regions_[region].kind == GCRegionKind::Inline ||
                regions_[region].kind == GCRegionKind::Block ||
                regions_[region].kind == GCRegionKind::Atomic ||
                regions_[region].kind == GCRegionKind::Dead)) {
            region = regions_[region].parent;
        }
        return region;
    };
    const uint32_t readControl   = controlOf(read->header.region);
    const uint32_t readerControl = controlOf(reader->header.region);
    if (readControl == 0 || readControl == readerControl ||
        regionWithin(readerControl, readControl)) {
        return;
    }
    if (regionWithin(readControl, readerControl)) {
        // The move is a write of the node's region, so it goes through the setter that records it
        // (`noteOriginalNode`): a node a rewrite pulled into a branch arm and then took back is a
        // node the rollback has to put back where it stood.
        setNodeRegion(user, readControl);
    }
}

void GraphDraft::dissolveRegionsOf(gc_node_ref_t id) {
    noteOriginalRegions();
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        GCRegion &region   = regions_[r];
        const bool control = isControlRegionKind(region.kind);
        if (!control || region.owner != id) {
            continue;
        }
        const uint32_t around = region.parent;
        for (DraftNode *held : nodesById_) {
            if (held && held->header.region == r) {
                setNodeRegion(held->header.selfId, around);
            }
        }
        for (uint32_t other = 1; other < regions_.size(); ++other) {
            if (regions_[other].kind != GCRegionKind::Dead && regions_[other].parent == r) {
                regions_[other].parent = around;
            }
        }
        regions_[r].kind   = GCRegionKind::Dead;
        regions_[r].owner  = kInvalidNodeRef;
        regions_[r].result = kInvalidNodeRef;
        // A dead region publishes no form ports: the block format holds every form port to be a
        // node of the graph, and its readers read a dead region as having none. The ports of a
        // region that ends with its owner would otherwise still name the nodes the erase takes
        // with it.
        regions_[r].portBegin = 0;
        regions_[r].portCount = 0;
        ++mutations_;
    }
    touchRefs();
}

void GraphDraft::retireRegion(uint32_t id, bool keepRegion) {
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    const uint32_t around = regions_[id].parent;
    noteOriginalRegions();
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        if (!regionWithin(r, id) || (keepRegion && r == id)) {
            continue;
        }
        if (regions_[r].kind != GCRegionKind::Dead) {
            for (DraftNode *held : nodesById_) {
                if (held && held->header.region == r) {
                    setNodeRegion(held->header.selfId, around);
                }
            }
            regions_[r].kind   = GCRegionKind::Dead;
            regions_[r].owner  = kInvalidNodeRef;
            regions_[r].result = kInvalidNodeRef;
        }
        // A retired region publishes no form ports, whether it ends here or had already ended
        // inside the region being retired. Its ports named nodes that go with it (the EACH arms a
        // comprehension lowers away erase their port nodes), and every reader already treats a
        // dead region as having none (block_form, the canonical dump, the GIR dump): a port left
        // on the record would reach the frozen graph as "none" and make the block writer refuse
        // the whole graph for a form port that is not a node of it.
        regions_[r].portBegin = 0;
        regions_[r].portCount = 0;
    }
    touchRefs();
}

uint32_t GraphDraft::loopRegionOf(gc_node_ref_t loop, GCRegionKind part) const {
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        if (regions_[r].kind == part && regions_[r].owner == loop) {
            return r;
        }
    }
    return 0;
}

uint32_t GraphDraft::armRegionOf(gc_node_ref_t pick, size_t index) const {
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        if (regions_[r].kind == GCRegionKind::Arm && regions_[r].owner == pick &&
            regions_[r].index == index) {
            return r;
        }
    }
    return 0;
}

void GraphDraft::flattenRegion(uint32_t id) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    // The regions in `id` stay, as regions of the body; every other region ends, its nodes go to
    // the body.
    std::vector<uint8_t> kept(regions_.size(), 0);
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        kept[r] = r != id && regions_[r].kind != GCRegionKind::Dead && regionWithin(r, id);
    }
    for (DraftNode *held : nodesById_) {
        if (held && !kept[held->header.region]) {
            setNodeRegion(held->header.selfId, 0);
        }
    }
    for (uint32_t r = 1; r < regions_.size(); ++r) {
        if (kept[r]) {
            if (regions_[r].parent == id) {
                regions_[r].parent = 0;
            }
            continue;
        }
        regions_[r].kind   = GCRegionKind::Dead;
        regions_[r].owner  = kInvalidNodeRef;
        regions_[r].result = kInvalidNodeRef;
    }
    touchRefs();
}

/// Where the ends of one order edge stand: the node itself when its region holds it, and the owner
/// of the region (the `PICK` or the `LOOP`) when the other end is outside that region. Returns
/// false when an owner cannot be named -- a region nothing owns yet -- and the edge is then left
/// where it was written rather than moved onto a node that is not there.
bool orderEndsOnOneRegion(
    const ControlRegions &control, gc_node_ref_t pred, gc_node_ref_t user, gc_node_ref_t &predOut,
    gc_node_ref_t &userOut) {
    const std::vector<uint32_t> predChain = control.controlChainOf(pred);
    const std::vector<uint32_t> userChain = control.controlChainOf(user);
    size_t common                         = 0;
    while (common < predChain.size() && common < userChain.size() &&
           predChain[common] == userChain[common]) {
        ++common;
    }
    predOut             = pred;
    userOut             = user;
    const auto handOver = [&](gc_node_ref_t &end, const std::vector<uint32_t> &chain) {
        if (common >= chain.size()) {
            return true; // the end is in the region both share
        }
        const gc_node_ref_t owner = control.graph().region(chain[common]).owner;
        if (owner == kInvalidNodeRef) {
            return false;
        }
        end = owner;
        return true;
    };
    return handOver(predOut, predChain) && handOver(userOut, userChain);
}

size_t GraphDraft::rehomeOrderEdges() {
    // Most bodies order nothing: their effects are on the sync chain, and a body of pure
    // computation writes no order edge at all.
    bool ordersAnything = false;
    for (gc_node_ref_t id = 0; id < nodeSlotCount() && !ordersAnything; ++id) {
        ordersAnything =
            alive(id) && !view().predecessors(id, camel::graph::EdgeKind::Order).empty();
    }
    if (!ordersAnything) {
        return 0;
    }
    const ControlRegions control(*this);
    // The edges are collected first and written afterwards: an end that moves goes onto another
    // node's list, which may be one this walk has already passed or one it is about to.
    std::unordered_map<gc_node_ref_t, std::vector<gc_node_ref_t>> rewritten;
    std::vector<gc_node_ref_t> touched;
    const auto listOf = [&](gc_node_ref_t id) -> std::vector<gc_node_ref_t> & {
        if (auto known = rewritten.find(id); known != rewritten.end()) {
            return known->second;
        }
        const std::vector<gc_node_ref_t> written =
            view().predecessors(id, camel::graph::EdgeKind::Order);
        touched.push_back(id);
        return rewritten.emplace(id, written).first->second;
    };
    for (gc_node_ref_t id = 0; id < nodeSlotCount(); ++id) {
        if (!alive(id)) {
            continue;
        }
        const std::vector<gc_node_ref_t> written =
            view().predecessors(id, camel::graph::EdgeKind::Order);
        if (written.empty()) {
            continue;
        }
        for (gc_node_ref_t pred : written) {
            gc_node_ref_t from = pred;
            gc_node_ref_t to   = id;
            if (!orderEndsOnOneRegion(control, pred, id, from, to)) {
                continue;
            }
            if (from == pred && to == id) {
                continue; // the edge already names the regions its two ends are in
            }
            std::vector<gc_node_ref_t> &own = listOf(id);
            // Two arms of one branch (or two parts of one loop) never run together, so an order
            // between them constrains nothing.
            //
            // An order the data path already carries is not written twice either: the pair is
            // ordered by the values it passes (design principles 2.1). Asked again here, because
            // moving an end can put it on a node the other end feeds -- the condition a branch
            // reads -- and the edge then says nothing new.
            std::erase(own, pred);
            if (from == to || camel::facts::hasDirectDataDependency(view(), from, to) ||
                camel::facts::dataPathReaches(view(), from, to)) {
                continue;
            }
            std::vector<gc_node_ref_t> &target = to == id ? own : listOf(to);
            if (std::ranges::find(target, from) == target.end()) {
                target.push_back(from);
            }
        }
    }
    size_t changed = 0;
    for (gc_node_ref_t id : touched) {
        const std::vector<gc_node_ref_t> &inputs = rewritten.at(id);
        const std::vector<gc_node_ref_t> held =
            view().predecessors(id, camel::graph::EdgeKind::Order);
        if (inputs == held) {
            continue;
        }
        setOrderInputs(id, inputs);
        ++changed;
    }
    return changed;
}

void GraphDraft::clearRegions() {
    // The table goes and every node comes out of its region: both halves are recorded, the table
    // once (`noteOriginalRegions`) and each node through the setter that records it.
    noteOriginalRegions();
    ++mutations_;
    for (DraftNode *held : nodesById_) {
        if (held) {
            setNodeRegion(held->header.selfId, 0);
        }
    }
    regions_.clear();
    regions_.push_back(GCRegion{}); // the body, which every draft has
    regionPorts_.clear();
    touchRefs();
}

void GraphDraft::setRegionOrigin(uint32_t id, uint32_t origin) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].origin = origin;
}

void GraphDraft::setRegionParams(uint32_t id, const camel::core::type::FunctionType *params) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id > 0 && id < regions_.size(), "No such region.");
    regions_[id].params = params;
}

void GraphDraft::setRegionAttrs(uint32_t id, uint32_t attrs) {
    noteOriginalRegions();
    ++mutations_;
    ASSERT(id < regions_.size(), "No such region.");
    regions_[id].attrs = attrs;
}

bool GraphDraft::regionWithin(uint32_t inner, uint32_t outer) const {
    while (inner != outer) {
        if (inner == 0 || inner >= regions_.size()) {
            return false;
        }
        inner = regions_[inner].parent;
    }
    return true;
}

bool GraphDraft::inlinedCopyOf(gc_node_ref_t id, const GCGraph *callee) const {
    // `1` is the body and nothing else: every draft is made with its body region (GraphDraft), and
    // an inlined body is a region of its own -- `addInlineRegion` makes one through `addRegion`,
    // which hands out an id from 1 up even when the parent is the body. So a table of one holds no
    // Inline region, and no node of this draft can be inside a body inlined here. A draft whose own
    // graph was inlined somewhere holds that Inline region beside its body, and the table is two.
    if (callee == nullptr || regions_.size() <= 1) {
        return false;
    }
    // What the call is inside of, by the function it is a copy of: a type specialization is that
    // function with a more precise type, so it counts as the same callee (design 9.4). A value
    // specialization (a fixed-length unrolling: the same function with different constants) is a
    // callee of its own, which is what lets `export_gated_gru_step` unroll.
    const auto functionOf = [](const GCGraph *graph, GraphId fallback) {
        if (graph == nullptr) {
            return fallback;
        }
        return isValid(graph->typeSpecializationRoot()) ? graph->typeSpecializationRoot()
                                                        : graph->id();
    };
    const GraphId calleeFunction = functionOf(callee, callee->id());
    // The region a call is in says what inlined body it belongs to; a region that is the body of
    // a function inlined at its call carries the same source (an Arm region that became one).
    for (uint32_t region = nodeRegion(id); region != 0 && region < regions_.size();
         region          = regions_[region].parent) {
        const GraphId inlineOf = regions_[region].inlineOf;
        if (inlineOf == callee->id()) {
            return true;
        }
        const auto *source = program_ != nullptr ? program_->graph(inlineOf) : nullptr;
        if (functionOf(source, inlineOf) == calleeFunction) {
            return true;
        }
    }
    return false;
}

} // namespace camel::runtime
