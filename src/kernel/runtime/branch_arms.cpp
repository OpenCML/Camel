// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The branch-arm invariant of an encoded graph, checked at every commit
 * (docs/technical/17_graph_rewrite_api_contracts.md, section 4.1).
 *
 * Every back end runs a branch the same way: the execution order (ExecPlan::topo) lays out,
 * between a BRCH and its JOIN, one range per arm, the BRCH jumps to the range of the arm it
 * selects and the end of the range jumps to the JOIN. The nodes of an arm are those of its Arm
 * region. That is an execution of the graph when the regions say what runs when: a node reads
 * only nodes that run whenever it runs (those of its own region or of the regions around it;
 * the JOIN also reads the results of its arms), and every node that waits on the BRCH is in an
 * arm. A rewrite that breaks this leaves a graph that still looks well formed and silently
 * computes something else (code of an arm that is not taken runs, an effect or a value of the
 * taken arm is skipped). This file turns that into an error at the commit that produced the
 * graph.
 *
 * The same check keeps a loop's regions where the loop is: the condition and the body of a LOOP
 * inside an arm are regions of that arm (and of a loop nested in another loop's part, regions of
 * that part), so no part of a loop is laid out outside the arm that runs the loop.
 *
 * The read rule is a rule about a graph's *regions*, not about its branches: the body of a loop is
 * a region of the graph exactly as an arm is, and it runs only while the loop does, so a graph with
 * no BRCH at all has cross-region reads too and they are asked here as well. The walk below
 * therefore does not stop at a graph that names no branch.
 */

#include "runtime/graph_build.h"

#include "camel/runtime/control_regions.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/oper_shape.h"
#include "camel/runtime/program.h"

#include <array>
#include <format>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::runtime {

namespace {

/// "OPER 17 (:io/println)", "FUNC 9 (calls 'f')", "GATE 12".
std::string describe(const Program &program, const GCGraph *graph, gc_node_ref_t ref) {
    const GCNode *node = graph->node(ref);
    if (!node) {
        return std::format("node {}", ref);
    }
    // The kinds are named once (`camel/runtime/oper_shape.h#nodeKindName`), which is also where a kind
    // that stands for one of the four operators is named by the operator. "node" -- what this dump
    // prints for a ref that is not one -- is this dump's own word for the unnamed case.
    const std::string_view kind = camel::runtime::nodeKindName(node->kind);
    std::string text = std::format("{} {}", kind.empty() ? "node" : kind, ref);
    if (node->kind == GCNodeKind::Oper) {
        text += std::format(" ({})", graph->nodeBodyAs<GCOperBody>(ref)->uri());
    } else if (node->kind == GCNodeKind::Func) {
        if (const GCGraph *callee = program.calleeOf(*graph, ref)) {
            text += std::format(" (calls '{}')", callee->name());
        }
    }
    return text;
}

/// "the body (region 0)", "arm 1 of BRCH 7 (region 4)", "the body of LOOP 3 (region 5)".
std::string describeControl(const GCGraph *graph, uint32_t control) {
    if (control == 0) {
        return "the body (region 0)";
    }
    const GCRegion &region = *graph->region(control);
    switch (region.kind) {
    case GCRegionKind::Arm:
        return std::format("arm {} of BRCH {} (region {})", region.index, region.owner, control);
    case GCRegionKind::LoopCond:
        return std::format("the condition of LOOP {} (region {})", region.owner, control);
    case GCRegionKind::LoopBody:
        return std::format("the body of LOOP {} (region {})", region.owner, control);
    case GCRegionKind::EachBody:
        return std::format("the body of EACH {} (region {})", region.owner, control);
    case GCRegionKind::EachCond:
        return std::format("the condition of EACH {} (region {})", region.owner, control);
    default:
        return std::format("region {}", control);
    }
}

[[noreturn]] void fail(const GCGraph *graph, const std::string &what) {
    throw std::runtime_error(
        std::format(
            "Runtime graph '{}' breaks the branch-arm invariant: {} (see "
            "docs/technical/17_graph_rewrite_api_contracts.md, 4.1).",
            graph->name(),
            what));
}

} // namespace

void validateRuntimeBranchArms(const Program &program, const GCGraph *graph) {
    if (!graph || !graph->hasNodePayload()) {
        return;
    }
    const size_t slots = graph->nodeCount();
    std::vector<gc_node_ref_t> branches;
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        if (*it && (*it)->kind == GCNodeKind::Brch) {
            branches.push_back(it.ref());
        }
    }

    // No early return when the graph names no BRCH. A graph's regions are not a branch's regions:
    // the condition and the body of a LOOP are regions of the graph exactly as an arm is (design
    // principles 3.10), and a part runs only while its loop does. So a node of the function body
    // reading a value a loop's body computes is the same read as a node of one arm reading the
    // other arm's, and it is asked by the same walk below. Returning here made every cross-region
    // read of a branch-less graph -- which is every read of a loop's part values -- unasked: the
    // commit published the graph, and the back ends ran it, reading a value that was never written.
    //
    // The questions that *are* about a branch are the loop over `branches` below, which is empty
    // here; nothing else needed a branch to be asked.

    // Every edge a node is entered from: its data and context ports and the chain that orders it,
    // in either kind that chain is written in (docs/design/effects/edges.cn.md 1). A chain link
    // waits on the link written before it either way, so liveness does not depend on the kind.
    const auto appendInputsOf = [graph](gc_node_ref_t ref, std::vector<gc_node_ref_t> &into) {
        for (auto part : {graph->normInputsOf(ref), graph->withInputsOf(ref)}) {
            into.insert(into.end(), part.begin(), part.end());
        }
        for (gc_node_ref_t wait : graph->waitInputsOf(ref)) {
            into.push_back(wait);
        }
    };

    // Only what the exit depends on is ever laid out and run. The rest (a node a rewrite left
    // without users) is not part of any execution and is ignored throughout.
    std::vector<uint8_t> live(slots, 0);
    std::vector<gc_node_ref_t> work;
    work.push_back(
        graph->exitNodeRef() != kInvalidNodeRef ? graph->exitNodeRef() : graph->returnNodeRef());
    while (!work.empty()) {
        const gc_node_ref_t ref = work.back();
        work.pop_back();
        if (ref == kInvalidNodeRef || ref >= slots || live[ref]) {
            continue;
        }
        live[ref] = 1;
        appendInputsOf(ref, work);
    }

    const ControlRegions regions(*graph);
    const auto controlOf = [&](gc_node_ref_t ref) { return regions.controlOf(ref); };
    // The control region `c` lies in an arm of the BRCH `brch`.
    const auto inArmOf = [&](uint32_t c, gc_node_ref_t brch) {
        return regions.armOf(c, brch) >= 0;
    };
    // The arm of `brch` that the control region `c` lies in, -1 for none.
    const auto armOfControl = [&](uint32_t c, gc_node_ref_t brch) {
        return regions.armOf(c, brch);
    };
    const auto within = [&](uint32_t inner, uint32_t outer) {
        return regions.within(inner, outer);
    };

    for (const gc_node_ref_t brch : branches) {
        if (!live[brch]) {
            continue;
        }
        const auto *body         = graph->nodeBodyAs<GCBrchBody>(brch);
        const gc_node_ref_t join = body->join;
        const GCNode *joinNode   = join != kInvalidNodeRef ? graph->node(join) : nullptr;
        if (!joinNode || joinNode->kind != GCNodeKind::Join || graph->normInputsOf(join).empty() ||
            graph->normInputsOf(join).front() != brch) {
            fail(
                graph,
                std::format(
                    "BRCH {} names node {} as its JOIN, which is not a JOIN reading it",
                    brch,
                    join));
        }
        // One JOIN is the single cut between the BRCH and everything after it (design 4.1); a
        // second live JOIN over the same BRCH would let its users run outside that cut.
        size_t joinsReading = 0;
        for (gc_node_ref_t user : graph->normOutputsOf(brch)) {
            const GCNode *userNode = graph->node(user);
            joinsReading += userNode && userNode->kind == GCNodeKind::Join && live[user] ? 1 : 0;
        }
        if (joinsReading > 1) {
            fail(
                graph,
                std::format(
                    "BRCH {} is read by {} JOINs; a branch has one JOIN (see "
                    "docs/technical/17_graph_rewrite_api_contracts.md, 4.1)",
                    brch,
                    joinsReading));
        }
        if (!live[join]) {
            fail(
                graph,
                std::format(
                    "BRCH {} is run but its JOIN {} is not: nothing that runs depends on the "
                    "branch finishing",
                    brch,
                    join));
        }
        const size_t arms     = graph->armCountOf(brch);
        const auto armRegions = regions.armsOf(brch);
        for (size_t k = 0; k < arms; ++k) {
            if (k >= armRegions.size() || armRegions[k] == 0) {
                fail(graph, std::format("arm {} of BRCH {} has no region", k, brch));
            }
        }
        // What waits on the BRCH is in one of its arms. A statement waits on it through the control
        // edge of the transitional kind or through the sync edge that enters an arm's own chain
        // (docs/design/effects/edges.cn.md 5.7): both name the same wait.
        const auto checkWait = [&](gc_node_ref_t user) {
            if (!live[user] || user == join) {
                return;
            }
            if (!inArmOf(controlOf(user), brch)) {
                fail(
                    graph,
                    std::format(
                        "{} runs between BRCH {} and its JOIN {} and belongs to no arm: it waits "
                        "on the BRCH and no arm's result depends on it",
                        describe(program, graph, user),
                        brch,
                        join));
            }
        };
        for (gc_node_ref_t user : graph->waitUsersOf(brch)) {
            checkWait(user);
        }
    }

    // The condition and the body of a loop are regions of where the loop is: a LOOP inside a
    // branch arm has that arm as the region around its parts, a loop inside another loop's part
    // the other loop's region, a loop in the body the body. A part region left in another region
    // (moved out of the arm, or built with the wrong parent) is scheduled where the loop does not
    // run: the loop would bind the ports of the part, or the part's nodes would run outside it.
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        if (!live[ref] || (*it)->kind != GCNodeKind::Loop) {
            continue;
        }
        const auto parts    = regions.loopPartsOf(ref);
        const uint32_t here = controlOf(ref);
        const std::array<std::pair<uint32_t, const char *>, 2> named{
            std::pair{parts[0], "condition"},
            std::pair{parts[1], "body"}};
        for (const auto &[part, what] : named) {
            if (part == 0) {
                continue;
            }
            const uint32_t parent = regions.parentControl(part);
            // The part is a region of the region the loop is in, and lies in it (nothing of it
            // outside the arm the loop runs in).
            if (parent == here && (here == 0 || within(part, here))) {
                continue;
            }
            fail(
                graph,
                std::format(
                    "{} is in {} but its {} region {} is a region of {}: the condition and the "
                    "body "
                    "of a loop are regions of where the loop is",
                    describe(program, graph, ref),
                    describeControl(graph, here),
                    what,
                    part,
                    describeControl(graph, parent)));
        }
    }

    // A node reads only nodes that run whenever it runs.
    for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        if (!live[ref]) {
            continue;
        }
        const uint32_t here        = controlOf(ref);
        const bool isJoin          = graph->node(ref)->kind == GCNodeKind::Join;
        const gc_node_ref_t joinOf = isJoin && !graph->normInputsOf(ref).empty()
                                         ? graph->normInputsOf(ref).front()
                                         : kInvalidNodeRef;
        if (isJoin && joinOf != kInvalidNodeRef) {
            // One of the several JOINs over a BRCH (see above): a value DAG for a translator.
            size_t joinsReading = 0;
            for (gc_node_ref_t user : graph->normOutputsOf(joinOf)) {
                const GCNode *userNode = graph->node(user);
                joinsReading += userNode && userNode->kind == GCNodeKind::Join ? 1 : 0;
            }
            if (joinsReading > 1) {
                continue;
            }
        }
        std::vector<gc_node_ref_t> inputs;
        appendInputsOf(ref, inputs);
        for (gc_node_ref_t input : inputs) {
            if (input == kInvalidNodeRef || input >= slots || !live[input]) {
                continue;
            }

            const uint32_t there = controlOf(input);
            if (there == 0) {
                // The JOIN of a BRCH runs after every one of its arms (the arms' results are
                // its with inputs), so a node inside an arm cannot read it: the arm would wait
                // on the join that waits on the arm. The arm is what makes the read ordinary
                // looking -- reading the body is allowed -- so the JOIN is named here.
                if (here != 0) {
                    for (const gc_node_ref_t owner : branches) {
                        if (!live[owner]) {
                            continue;
                        }
                        const gc_node_ref_t armJoin = graph->nodeBodyAs<GCBrchBody>(owner)->join;
                        if (input != armJoin || armJoin == kInvalidNodeRef) {
                            continue;
                        }
                        const int64_t arm = regions.armOf(here, owner);
                        if (arm < 0) {
                            continue;
                        }
                        fail(
                            graph,
                            std::format(
                                "{} runs in arm {} of BRCH {} and reads its JOIN {}, which runs "
                                "after every arm: the arm would wait on the node that waits on "
                                "the arm",
                                describe(program, graph, ref),
                                arm,
                                owner,
                                describe(program, graph, input)));
                    }
                }
                continue;
            }
            if (within(here, there)) {
                continue;
            }
            // The JOIN reads the results of its arms (and what waits inside them), the LOOP
            // those of its parts.
            if (isJoin && inArmOf(there, joinOf)) {
                continue;
            }
            if (graph->node(ref)->kind == GCNodeKind::Loop) {
                const auto parts = regions.loopPartsOf(ref);
                if (regions.within(there, parts[0]) && parts[0] != 0) {
                    continue;
                }
                if (regions.within(there, parts[1]) && parts[1] != 0) {
                    continue;
                }
            }
            // An EACH reads its body's result, the verdict of its condition, and the ports of both:
            // those run only while the rounds do, and a round is the node's own regions
            // (regionsOwnedBy, gc_graph_view.cpp). Nothing else of either region is reachable from
            // the node -- an EACH value carries the rounds' results, not the body's nodes. The
            // condition is folded in here rather than given a case of its own: the rule it answers
            // is the same one, and the reason it is exempt is the same -- a round's regions run
            // only while the round does.
            if (graph->node(ref)->kind == GCNodeKind::Each) {
                const GCRegion *part = graph->region(there);
                if (part != nullptr &&
                    (part->kind == GCRegionKind::EachBody ||
                     part->kind == GCRegionKind::EachCond) &&
                    part->owner == ref) {
                    continue;
                }
            }
            const GCRegion &region = *graph->region(there);
            const int64_t theirArm =
                region.kind == GCRegionKind::Arm ? static_cast<int64_t>(region.index) : int64_t{-1};
            const int64_t ownArm =
                region.kind == GCRegionKind::Arm ? armOfControl(here, region.owner) : int64_t{-1};
            if (ownArm >= 0 && ownArm != theirArm) {
                fail(
                    graph,
                    std::format(
                        "{} runs between BRCH {} and its JOIN {} and belongs to two arms, {} and "
                        "{}: it would run only when arm {} is taken, and arm {} reads it",
                        describe(program, graph, input),
                        region.owner,
                        graph->nodeBodyAs<GCBrchBody>(region.owner)->join,
                        theirArm,
                        ownArm,
                        theirArm,
                        ownArm));
            }

            fail(
                graph,
                std::format(
                    "{} runs in {} and reads {}, which lies in {}: a node reads only the values "
                    "that run whenever it runs",
                    describe(program, graph, ref),
                    describeControl(graph, here),
                    describe(program, graph, input),
                    describeControl(graph, there)));
        }
    }
}

} // namespace camel::runtime
