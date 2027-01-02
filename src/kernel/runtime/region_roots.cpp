// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which region decides whether a node runs (camel/runtime/region_roots.h), over the view: one walk
 * for both representations.
 *
 * What a region owes its writes is not answered here: it is an edge laid when the graph is
 * built (`Builder::layRegionWriteEdges`).
 */

#include "camel/runtime/region_roots.h"
#include "camel/graph/graph_view.h"

#include "camel/graph/draft_view.h"
#include "camel/runtime/draft.h"

#include <algorithm>
#include <ranges>
#include <span>
#include <unordered_set>
#include <vector>

namespace camel::runtime {
namespace {

using camel::graph::GraphView;
using camel::graph::kNoNode;
using camel::graph::kNoRegion;
using camel::graph::RegionId;
using camel::graph::RegionKind;
using camel::graph::RegionRecord;

/// The kinds of region the program chooses to run or not: an arm, a loop's condition and body, and
/// an each's body and its condition when a comprehension wrote one. Everything else -- the body, an
/// inlined body, a tagged block, a region a rewrite removed -- is transparent: a node in it runs
/// with the region around it, which is why the walk below goes past it instead of stopping there.
/// The view answers those as body regions, so they are `Root` here.
bool isDeciding(RegionKind kind) {
    switch (kind) {
    case RegionKind::Arm:
    case RegionKind::LoopCond:
    case RegionKind::LoopBody:
    case RegionKind::LoopFilter:
    case RegionKind::EachBody:
    case RegionKind::EachCond:
    case RegionKind::EachKey:
    case RegionKind::JoinSegment:
        return true;
    case RegionKind::Root:
    case RegionKind::Inline:
        break;
    }
    return false;
}

} // namespace

RegionId decidingRegionOf(const GraphView &graph, camel::graph::NodeRef ref) {
    // A place the view holds is one the graph has a node at, whether or not the view prints that
    // node: a merge is a place of its own (the view folds it into the PICK) and it still runs
    // somewhere, so the walk starts from its region like any other node's. A ref the graph does not
    // hold has no region to start from.
    if (ref == kNoNode || ref >= graph.nodeSlotCount()) {
        return 0;
    }
    // Region ids are not reused and a region's parent is always a region the graph holds (0 is
    // every region's ancestor), so the walk ends: at the body, at a region of a kind the program
    // does not choose, or at an id the view does not hold (which is not a place it can choose).
    RegionId at = graph.regionOf(ref);
    for (std::uint32_t depth = 0; depth <= graph.regionCount(); ++depth) {
        if (at == 0) {
            return 0;
        }
        if (at == kNoRegion || at >= graph.regionCount()) {
            return 0;
        }
        const RegionRecord one = graph.region(at);
        if (isDeciding(one.kind)) {
            return at;
        }
        if (one.parent == at || one.parent == kNoRegion) {
            return 0; // the body is in nothing, and a region that is its own parent would not end
        }
        at = one.parent;
    }
    return 0;
}

camel::graph::NodeRef decidingOwnerOf(const GraphView &graph, RegionId region) {
    if (region == 0 || region == kNoRegion || region >= graph.regionCount()) {
        return kNoNode;
    }
    return graph.region(region).owner;
}

gc_node_ref_t
layRegionGate(GraphDraft &draft, uint32_t region, std::span<const gc_node_ref_t> writes) {
    // The exit of the region whose writes this gate is to carry: the graph's own exit field for the
    // body (region 0 has no result), the region's `result` otherwise.
    const auto exitOf = [&draft](uint32_t id) -> gc_node_ref_t {
        if (id == 0) {
            for (gc_node_ref_t root : {draft.exitNode(), draft.outputNode(), draft.returnNode()}) {
                if (root != kInvalidNodeRef) {
                    return root;
                }
            }
            return kInvalidNodeRef;
        }
        return id < draft.regionCount() ? draft.region(id).result : kInvalidNodeRef;
    };
    const camel::graph::DraftGraphAdapter view(draft);
    const gc_node_ref_t result = exitOf(region);
    if (result == kInvalidNodeRef || !draft.alive(result)) {
        return kInvalidNodeRef;
    }
    // Whether `from` reaches `target` through the edges that carry "used" -- data, `with`, control
    // and sync: the reading is "`target` is upstream of `from`", because the walk follows inputs.
    const auto reachesBack = [&draft](gc_node_ref_t from, gc_node_ref_t target) {
        std::vector<gc_node_ref_t> work{from};
        std::unordered_set<gc_node_ref_t> seen{from};
        while (!work.empty()) {
            const gc_node_ref_t at = work.back();
            work.pop_back();
            if (at == target) {
                return true;
            }
            for (std::span<const gc_node_ref_t> inputs :
                 {draft.normInputsOf(at), draft.withInputsOf(at)}) {
                for (gc_node_ref_t input : inputs) {
                    if (seen.insert(input).second) {
                        work.push_back(input);
                    }
                }
            }
            for (const gc_node_ref_t input :
                 draft.view().predecessors(at, camel::graph::EdgeKind::Sync)) {
                if (seen.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
        return false;
    };
    // The value the region hands out is not always the node the region's own exit names. A branch
    // carries a `var` its arms write as the branch's value: the arm `then sync { x = 3; x = 4;
    // println(1); println(2) }` hands the merge the value the write stored, while its own exit is
    // the `sync` block's GATE over the block's tail -- the second `println`, whose type is `void`.
    // The merge then reads the write's value and never the arm's exit, so the arm's statements
    // would be hung on a node nothing reads (`test/cases/linear/runtime/order_edges_regions.cml`:
    // the two prints did not run and the graph lost them). What the region hands out is what its
    // reader takes from it -- for an arm, the merge's `with` slot of that arm -- and the GATE below
    // forwards that value with the region's writes beside it, which is the very node the reader was
    // reading.
    gc_node_ref_t owner   = kInvalidNodeRef;
    gc_node_ref_t join    = kInvalidNodeRef;
    gc_node_ref_t reader  = kInvalidNodeRef;
    bool readerReadsGiven = false;
    gc_node_ref_t given   = result;
    if (region != 0) {
        owner = decidingOwnerOf(view, region);
        if (owner == kInvalidNodeRef || !draft.alive(owner)) {
            return kInvalidNodeRef;
        }
        if (const DraftNodeHeader *header = draft.header(owner);
            header != nullptr && header->kind == GCNodeKind::Pick) {
            join = owner;
        }
        reader           = join != kInvalidNodeRef ? join : owner;
        const auto reads = [](std::span<const gc_node_ref_t> inputs, gc_node_ref_t target) {
            return std::ranges::find(inputs, target) != inputs.end();
        };
        readerReadsGiven =
            reads(draft.normInputsOf(reader), given) || reads(draft.withInputsOf(reader), given);
        if (!readerReadsGiven && join != kInvalidNodeRef &&
            draft.region(region).kind == GCRegionKind::Arm) {
            // The arm's own slot: the arm reads nothing here, the merge does.
            const uint32_t index = draft.region(region).index;
            const auto joined    = draft.normInputsOf(join);
            const auto slots     = joined.empty() ? joined : joined.subspan(1);
            if (index < slots.size() && slots[index] != kInvalidNodeRef &&
                draft.alive(slots[index]) && draft.header(slots[index]) != nullptr &&
                draft.header(slots[index])->dataType != nullptr) {
                given            = slots[index];
                readerReadsGiven = true; // the slot is the reader's own input
            }
        }
    }
    const DraftNodeHeader *givenHeader = draft.header(given);
    if (givenHeader == nullptr || givenHeader->dataType == nullptr) {
        return kInvalidNodeRef;
    }
    camel::core::type::Type *const type = givenHeader->dataType;
    // The value first, then the writes. A write the value already reaches is upstream of the exit,
    // so it runs whenever the exit does: adding it back would only draw a second edge to what is
    // already behind the value.
    std::vector<gc_node_ref_t> carried;
    for (gc_node_ref_t write : writes) {
        if (!draft.alive(write) || write == given ||
            std::ranges::find(carried, write) != carried.end()) {
            continue;
        }
        if (reachesBack(given, write)) {
            continue;
        }
        carried.push_back(write);
    }
    if (carried.empty()) {
        return kInvalidNodeRef; // nothing for the GATE to carry
    }
    const gc_node_ref_t valueInput = given;
    if (region == 0) {
        // The body has no region result (`setRegionResult` takes only ids above 0): its exit is the
        // graph's own field, and every field naming the value the body hands on moves to the GATE.
        // The GATE forwards that value as its first input, so the graph still returns the same
        // value
        // -- what changes is that the writes are read by the node that returns it. A field that
        // named another node stays as it is: `exit`, `output` and `return` are three answers to
        // three questions, and the draft is the place that wrote them.
        const gc_node_ref_t gate = draft.addGateNode(type);
        draft.setNodeRegion(gate, 0);
        draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&valueInput, 1));
        draft.setSyncInputs(gate, carried);
        const GCReturnKind kind = draft.returnKind();
        if (draft.exitNode() == result) {
            draft.setExitNode(gate);
        }
        if (draft.outputNode() == result) {
            draft.setOutputNode(gate);
        }
        if (draft.returnNode() == result) {
            draft.setReturnNode(gate, kind);
        }
        return gate;
    }
    // Who reads what the region hands out. For an arm, the region's `owner` is the PICK -- the node
    // whose running is the arm's running -- while the value the arm hands out is read by the merge
    // the branch closes, as that merge's `with` input: an arm's value is nobody's norm input and
    // the PICK's inputs are the condition. A GATE hung on the PICK would therefore be read by
    // nothing, and the arm's writes would be laid on a carrier that never runs; the reader asked
    // here is the merge, which is the "the merge's `with`" this function's own rule names. The
    // region's value is re-pointed at the GATE in that input, so the arm runs -- and its writes run
    // -- exactly when the value it hands out is read.
    //
    // The owner's inputs are read before the GATE is made: the spans look into the draft and a new
    // node may move what they point at.
    std::vector<gc_node_ref_t> readerNorm(
        draft.normInputsOf(reader).begin(),
        draft.normInputsOf(reader).end());
    std::vector<gc_node_ref_t> readerWith(
        draft.withInputsOf(reader).begin(),
        draft.withInputsOf(reader).end());
    std::vector<gc_node_ref_t> joinSync;
    if (!readerReadsGiven) {
        if (join == kInvalidNodeRef) {
            return kInvalidNodeRef; // nothing would read the GATE
        }
        joinSync = draft.view().predecessors(join, camel::graph::EdgeKind::Sync);
    }
    const gc_node_ref_t gate = draft.addGateNode(type);
    draft.setNodeRegion(gate, region);
    draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&valueInput, 1));
    // The writes the region owes are the gate's sync predecessors: they are used as long as the
    // gate is, and nothing joins one write to another.
    std::vector<gc_node_ref_t> gateSync(carried.begin(), carried.end());
    if (readerReadsGiven) {
        for (gc_node_ref_t &input : readerNorm) {
            if (input == given) {
                input = gate;
            }
        }
        for (gc_node_ref_t &input : readerWith) {
            if (input == given) {
                input = gate;
            }
        }
        draft.setNormInputs(reader, readerNorm);
        draft.setWithInputs(reader, readerWith);
        draft.setSyncInputs(gate, gateSync);
    } else {
        // Nothing reads what the region hands out, so there is no data input to re-point and the
        // GATE takes the merge's place in the block's chain instead: the merge's old sync
        // predecessor becomes the GATE's, and the merge waits on the GATE. That is one order edge
        // on a merge that joins no value, which carries no type and is legal there. This is the
        // `match` arm of `test/cases/opt/e9/rc23_seed429_sync_arm.cml`, whose merge joins no value
        // at all.
        //
        // Legal only when the merge is in the GATE's own region: a sync edge that joins two blocks
        // is what the commit refuses ("sync edge 28 -> 5 joins two blocks: 28 is in the block of
        // region 2 and 5 in region 0"). A region whose exit nothing of its own reads is then left
        // as it is, like any other unreachable GATE (`reachesBack`, above), rather than given a
        // carrier that crosses a block cut.
        if (draft.nodeRegion(join) != region) {
            return kInvalidNodeRef;
        }
        for (gc_node_ref_t before : joinSync) {
            if (std::ranges::find(gateSync, before) == gateSync.end()) {
                gateSync.push_back(before);
            }
        }
        draft.setSyncInputs(gate, gateSync);
        const std::span<const gc_node_ref_t> one{&gate, 1};
        draft.setChainInputs(join, one);
    }
    draft.setRegionResult(region, gate);
    return gate;
}

} // namespace camel::runtime