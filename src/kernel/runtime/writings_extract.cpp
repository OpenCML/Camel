// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Choosing and landing a writing: the cost models, `extract`, and the classes a dump draws.

#include "camel/runtime/operator_instance.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/writings.h"
#include "writings_internal.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/source/manager.h"
#include "camel/core/tags.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/graph_walk.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

namespace {

/// Every input a writing reads and every wait it depends on, in one list: the value inputs and
/// the sync edges are both followed by the cost account and by the selection it measures.
std::vector<gc_node_ref_t> choiceInputsOf(const GraphDraft &draft, gc_node_ref_t node) {
    std::vector<gc_node_ref_t> all;
    for (auto part : {draft.normInputsOf(node), draft.withInputsOf(node)}) {
        all.insert(all.end(), part.begin(), part.end());
    }
    const auto waits = draft.view().predecessors(node, camel::graph::EdgeKind::Sync);
    all.insert(all.end(), waits.begin(), waits.end());
    return all;
}

} // namespace

struct DraftWritings::ChoiceSelection {
    std::vector<uint8_t> selected;
    std::vector<gc_node_ref_t> work;
    gc_node_ref_t entry  = kInvalidNodeRef;
    gc_node_ref_t exit   = kInvalidNodeRef;
    gc_node_ref_t output = kInvalidNodeRef;
    gc_node_ref_t result = kInvalidNodeRef;
    std::vector<gc_node_ref_t> regionResults;
    double totalCost = 0.0;
};

DraftWritings::ChoiceSelection
DraftWritings::selectChoice(const WritingChoice &choice, bool requireWritings) {
    const size_t slots                        = draft_.nodeSlotCount();
    const std::vector<gc_node_ref_t> &classOf = choice.classOf;
    const std::vector<uint8_t> &multi         = choice.multi;
    const std::vector<gc_node_ref_t> &chosen  = choice.chosen;
    ChoiceSelection selection;
    selection.selected.assign(slots, 0);
    bool missingWriting = false;

    // What stays: what the graph names (its ports, entry, exit, result), the nodes extraction
    // does not trim, and the writing chosen for every value that is read.
    //
    // Structural anchors and values written in place remain roots. Operators and casts stay
    // when selected writings demand them, including through sync dependencies. Admission
    // already refused every candidate that would drop an external access or a write that
    // outlives the call (9.7), and applied the selected fault guard besides: retaining every
    // effect operator here would restore a fault guard the caller disabled and leave orphan
    // effects without an admission credential.
    // Order edges alone do not demand execution (design principles 3.1).
    const auto select = [&](gc_node_ref_t node) {
        if (node != kInvalidNodeRef && draft_.alive(node) && !selection.selected[node]) {
            selection.selected[node] = 1;
            selection.work.push_back(node);
        }
    };
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (draft_.alive(node) &&
            (writtenInPlace(node) ||
             (carriesOrdering(draft_, node) && !isUnanchoredPure(draft_, node) &&
              draft_.header(node)->kind != GCNodeKind::Oper))) {
            select(node);
        }
    }
    for (auto list : {draft_.normPorts(), draft_.withPorts(), draft_.closureNodes()}) {
        for (gc_node_ref_t node : list) {
            select(node);
        }
    }
    // The nodes the graph names as its entry, exit and result stand for values: the writing
    // chosen for the value takes their place.
    const auto valueOf = [&](gc_node_ref_t node) {
        return node != kInvalidNodeRef && draft_.alive(node) && multi[node] ? chosen[classOf[node]]
                                                                            : node;
    };
    selection.entry  = valueOf(draft_.entryNode());
    selection.exit   = valueOf(draft_.exitNode());
    selection.output = valueOf(draft_.outputNode());
    selection.result = valueOf(draft_.returnNode());
    for (gc_node_ref_t node :
         {selection.entry, selection.exit, selection.output, selection.result}) {
        select(node);
    }
    for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
        selection.regionResults.push_back(valueOf(draft_.region(r).result));
        select(selection.regionResults.back());
        // A control region is entered with all its ports, as a function with all its parameters:
        // a loop condition that reads one state of two still has a port for the other. The ports
        // stay whether or not something in the region reads them, and which ports those are is the
        // graph's own answer (`GraphDraft::namesNode`), not a second list kept here: the table is
        // positional -- the j-th entry is the j-th state -- so an entry cannot be dropped to make
        // the table agree with a smaller graph, and the node it names is kept instead (the graph
        // check requires every port of a control region; an annotation region may lose one a
        // rewrite removed).
        for (gc_node_ref_t port : draft_.regionPortsOf(r)) {
            if (draft_.namesNode(port)) {
                select(port);
            }
        }
    }
    const auto missing = [&](std::string_view message) {
        if (requireWritings) {
            throw std::logic_error(std::string(message));
        }
        missingWriting = true;
    };
    for (size_t at = 0; at < selection.work.size(); ++at) {
        // The other writings of this value that waited for something: the writing that stays waits
        // for it too, through the sync edge of a `sync` block's chain
        // (docs/design/evaluation/evaluation.cn.md 2).
        if (multi[selection.work[at]]) {
            for (gc_node_ref_t member :
                 store_.members(contextOf(selection.work[at]), selection.work[at])) {
                for (gc_node_ref_t wait :
                     draft_.view().predecessors(member, camel::graph::EdgeKind::Sync)) {
                    const gc_node_ref_t pick = chosen[classOf[wait]];
                    if (pick == kInvalidNodeRef) {
                        missing("A wait has no writing that does not read itself.");
                        continue;
                    }
                    select(pick);
                }
            }
        }
        for (gc_node_ref_t input : choiceInputsOf(draft_, selection.work[at])) {
            const gc_node_ref_t pick = chosen[classOf[input]];
            if (pick == kInvalidNodeRef) {
                missing("A value has no writing that does not read itself.");
                continue;
            }
            select(pick);
        }
        if (!multi[selection.work[at]] && chosen[classOf[selection.work[at]]] == kInvalidNodeRef) {
            missing("A node reads a value that has no writing that does not read itself.");
        }
    }
    if (missingWriting) {
        selection.totalCost = std::numeric_limits<double>::infinity();
        return selection;
    }
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (selection.selected[node]) {
            selection.totalCost += choice.own[node];
        }
    }
    return selection;
}

WritingChoice
DraftWritings::choiceByCost(const CostModel &model, camel::core::context::Context *context) {
    rebuild();
    const size_t slots = draft_.nodeSlotCount();
    const CostContext costContext{*transaction_, context};
    constexpr double kInfinite = std::numeric_limits<double>::infinity();

    // The value each node is a writing of, and how many writings the value has.
    WritingChoice choice;
    choice.classOf.assign(slots, kInvalidNodeRef);
    choice.multi.assign(slots, 0);
    choice.chosen.assign(slots, kInvalidNodeRef);
    choice.cost.assign(slots, kInfinite);
    choice.own.assign(slots, 0.0);
    std::vector<double> own(slots, 0.0);
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (!draft_.alive(node)) {
            continue;
        }
        const camel::core::sem::PermissionMask perms = contextOf(node);
        choice.classOf[node]                         = store_.canon(perms, node);
        choice.multi[node]                           = store_.members(perms, node).empty() ? 0 : 1;
        own[node]                                    = model.nodeCost(costContext, node);
        if (!(own[node] > 0.0)) {
            throw std::logic_error("A cost model gives every node a positive cost.");
        }
    }

    // The initial choice, as extract has always made it: the cost of a writing is its own plus the
    // cost of the values it reads, repeated until nothing gets cheaper; the first writing
    // (smallest node) wins a tie. This tree cost is only the starting point -- the graph total
    // below, which counts every selected node once, decides which writing stays.
    std::vector<double> best(slots, kInfinite);
    std::vector<gc_node_ref_t> chosen(slots, kInvalidNodeRef);
    bool changed = true;
    for (size_t round = 0; changed && round <= slots; ++round) {
        changed = false;
        for (gc_node_ref_t node = 0; node < slots; ++node) {
            if (!draft_.alive(node)) {
                continue;
            }
            bool known   = true;
            double total = own[node];
            for (gc_node_ref_t input : choiceInputsOf(draft_, node)) {
                const double cost = best[choice.classOf[input]];
                if (cost == kInfinite) {
                    known = false;
                    break;
                }
                total += cost;
            }
            if (known && total < best[choice.classOf[node]]) {
                best[choice.classOf[node]]   = total;
                chosen[choice.classOf[node]] = node;
                changed                      = true;
            }
        }
    }
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (!draft_.alive(node)) {
            continue;
        }
        choice.chosen[node] = chosen[choice.classOf[node]];
        choice.cost[node]   = best[choice.classOf[node]];
        choice.own[node]    = own[node];
    }

    // The shared-cost improvement: on the initial choice, walk the values with several writings
    // in canonical order (ascending class root, then ascending writing), try each other writing
    // for that value alone, and keep a change only when the graph total falls. A round with no
    // accepted change ends the search; the round bound is the node count, so the result is
    // deterministic and independent of machine speed.
    std::vector<gc_node_ref_t> values;
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (draft_.alive(node) && choice.multi[node] && choice.classOf[node] == node) {
            values.push_back(node);
        }
    }
    if (!values.empty()) {
        // A writing that reads its own value is not a candidate: extraction's design has a writing
        // cost more than every value it reads, so the writing of a value never reads that value
        // (`docs/internals/passes-rewrite.cn.md`, extraction). The tree cost above keeps it
        // (the cost of such a writing includes the value it would replace), and the graph-total
        // search must not give it up: choosing it would make the extraction fold a class whose
        // chosen writing reads it back, which leaves that class unfolded.
        const auto readsOwnValue = [&](gc_node_ref_t member, gc_node_ref_t value) {
            for (gc_node_ref_t input : choiceInputsOf(draft_, member)) {
                if (choice.classOf[input] == value) {
                    return true;
                }
            }
            return false;
        };
        double currentTotal = selectChoice(choice, false).totalCost;
        for (size_t round = 0; round < slots; ++round) {
            bool changedThisRound = false;
            for (gc_node_ref_t value : values) {
                const gc_node_ref_t current = chosen[value];
                const auto members          = store_.members(contextOf(value), value);
                double bestTotal            = currentTotal;
                gc_node_ref_t bestWriting   = current;
                for (gc_node_ref_t member : members) {
                    if (member == current || readsOwnValue(member, value)) {
                        continue;
                    }
                    chosen[value]        = member;
                    choice.chosen[value] = member;
                    const double total   = selectChoice(choice, false).totalCost;
                    if (total < bestTotal) {
                        bestTotal   = total;
                        bestWriting = member;
                    }
                }
                chosen[value]        = bestWriting;
                choice.chosen[value] = bestWriting;
                if (bestWriting != current) {
                    currentTotal     = bestTotal;
                    changedThisRound = true;
                }
            }
            if (!changedThisRound) {
                break;
            }
        }
        for (gc_node_ref_t node = 0; node < slots; ++node) {
            if (draft_.alive(node)) {
                choice.chosen[node] = chosen[choice.classOf[node]];
            }
        }
    }
    return choice;
}

ExtractStats
DraftWritings::extract(const CostModel &model, camel::core::context::Context *context) {
    GraphDraft::WritingScope scope(draft_);
    ExtractStats stats;
    const size_t slots                        = draft_.nodeSlotCount();
    const WritingChoice choice                = choiceByCost(model, context);
    const std::vector<gc_node_ref_t> &classOf = choice.classOf;
    const std::vector<uint8_t> &multi         = choice.multi;
    const std::vector<gc_node_ref_t> &chosen  = choice.chosen;
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (draft_.alive(node) && multi[node] && classOf[node] == node) {
            ++stats.classes;
        }
    }
    const ChoiceSelection selection                 = selectChoice(choice, true);
    stats.totalCost                                 = selection.totalCost;
    const std::vector<uint8_t> &selected            = selection.selected;
    const std::vector<gc_node_ref_t> &work          = selection.work;
    const gc_node_ref_t entry                       = selection.entry;
    const gc_node_ref_t exit                        = selection.exit;
    const gc_node_ref_t output                      = selection.output;
    const gc_node_ref_t result                      = selection.result;
    const std::vector<gc_node_ref_t> &regionResults = selection.regionResults;

    // A rewrite adds edges at this node and at no other: the wait the folded writing carried is
    // handed to the node that takes its place (`node -> to`), and an input written by a class now
    // reads the representative (`representative -> node`). A cycle a step closes therefore holds
    // the edge the step adds, and so holds this node: walking the three input kinds from this node
    // and asking whether the walk comes back finds every cycle the step introduces, and it costs
    // the walk instead of the sweep. A whole-graph search would answer the same question;
    // re-checking the nodes the step did not touch would answer it too, and their edges are
    // unchanged -- they were checked when they were written. If a step ever changes an edge that
    // does not touch its own node, this argument no longer holds and this check is not enough
    // (`graph_edges.cpp` `checkSyncEdges` is not it either: it reads the chain edges and their
    // kinds, never the value ones, and it looks for no cycle).
    const auto reachesBack = [&](gc_node_ref_t from, gc_node_ref_t node) {
        std::vector<gc_node_ref_t> stack{from};
        std::unordered_set<gc_node_ref_t> seen{from};
        while (!stack.empty()) {
            const gc_node_ref_t at = stack.back();
            stack.pop_back();
            if (at == node) {
                return true;
            }
            // The four kinds of input, read through the helper above rather than enumerated a
            // second time: a walk that missed one kind would look right and stay blind to the cycle
            // that kind closes (`spectral_norm` closes its own with a sync edge and a value edge).
            for (gc_node_ref_t input : choiceInputsOf(draft_, at)) {
                if (seen.insert(input).second) {
                    stack.push_back(input);
                }
            }
        }
        return false;
    };
    // The writings a rolled-back node reads stay with the class they belong to: a node whose
    // rewrite could not stand keeps reading what it read, and erasing those writings would leave it
    // reading a node the graph does not have.
    std::unordered_set<gc_node_ref_t> keptByRollback;
    std::unordered_set<gc_node_ref_t> unfoldedClasses;

    // The nodes that stay read the writings that stay.
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (!selected[node]) {
            continue;
        }
        bool rewired    = false;
        // The values this node's inputs stop reading and the writings they read instead: the record
        // of the rewrite says which value went where, and it is written only for the rewiring that
        // stands (a step the cycle check puts back moved nothing).
        std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> moved;
        const auto pick = [&](std::span<const gc_node_ref_t> inputs) {
            std::vector<gc_node_ref_t> picked(inputs.begin(), inputs.end());
            for (gc_node_ref_t &input : picked) {
                const gc_node_ref_t to = chosen[classOf[input]];
                if (to != input) {
                    moved.emplace_back(input, to);
                    input   = to;
                    rewired = true;
                }
            }
            return picked;
        };
        const auto norm = pick(draft_.normInputsOf(node));
        const auto with = pick(draft_.withInputsOf(node));
        if (rewired) {
            const std::vector<gc_node_ref_t> beforeNorm(
                draft_.normInputsOf(node).begin(),
                draft_.normInputsOf(node).end());
            const std::vector<gc_node_ref_t> beforeWith(
                draft_.withInputsOf(node).begin(),
                draft_.withInputsOf(node).end());
            const auto write = [&] {
                draft_.setNormInputs(node, norm);
                draft_.setWithInputs(node, with);
            };
            write();
            // The value edges are not this step's to give back: an input that reads back to this
            // node is a cycle the fold cannot make, so the step is put back as it was and the
            // writings it reads stay (the class they belong to is the one left unfolded).
            bool cyclic            = false;
            const auto closesCycle = [&](const std::vector<gc_node_ref_t> &part) {
                for (gc_node_ref_t input : part) {
                    if (input == node || reachesBack(input, node)) {
                        return true;
                    }
                }
                return false;
            };
            cyclic = closesCycle(norm) || closesCycle(with);
            if (cyclic) {
                draft_.setNormInputs(node, beforeNorm);
                draft_.setWithInputs(node, beforeWith);
                keptByRollback.insert(beforeNorm.begin(), beforeNorm.end());
                keptByRollback.insert(beforeWith.begin(), beforeWith.end());
                keptByRollback.insert(node);
                unfoldedClasses.insert(classOf[node]);
            } else {
                ++stats.rewired;
                // The collapse is the interface's move even though it rewired through the raw
                // setters: the value each old writing computed is now carried by the writing that
                // stays, and a reader of the committed graph asks that, not which entry the
                // operation used.
                for (const auto &[from, to] : moved) {
                    draft_.noteValueMoved(from, to);
                }
            }
        }
    }
    // A step the cycle check put back keeps the node and the inputs it read whether or not the
    // selection reached them: erasing one of those inputs would leave the kept writing with an
    // input the graph does not have, or with a wait on nothing. Close the kept set over the three
    // input kinds the selection follows, so the kept part of the graph is whole.
    for (std::vector<gc_node_ref_t> pending(keptByRollback.begin(), keptByRollback.end());
         !pending.empty();) {
        const gc_node_ref_t node = pending.back();
        pending.pop_back();
        for (gc_node_ref_t input : choiceInputsOf(draft_, node)) {
            if (keptByRollback.insert(input).second) {
                pending.push_back(input);
            }
        }
    }
    if (entry != draft_.entryNode()) {
        draft_.setEntryNode(entry);
    }
    if (exit != draft_.exitNode()) {
        draft_.setExitNode(exit);
    }
    if (output != draft_.outputNode()) {
        draft_.setOutputNode(output);
    }
    if (result != draft_.returnNode()) {
        draft_.setReturnNode(result, draft_.returnKind());
    }
    for (uint32_t r = 0; r < draft_.regionCount(); ++r) {
        if (regionResults[r] != draft_.region(r).result) {
            draft_.setRegionResult(r, regionResults[r]);
        }
    }
    for (gc_node_ref_t node = 0; node < slots; ++node) {
        if (draft_.alive(node) && !selected[node] && keptByRollback.count(node) == 0) {
            // Replacing a node hands its sync edge and its order edges to the replacement
            // (docs/design/evaluation/evaluation.cn.md 7, the rule for the three kinds): the
            // statements written after the writing being folded away wait for the writing that
            // takes its value instead of losing the edge with the node, and it is entered from
            // where the folded writing stood. The chain place and its neighboring dependencies are
            // handed over by `handChainPlaceTo`, the same call the branch dissolve makes
            // (src/stdlib/std/cxx/opt/generic/generic.cpp); a node a chain does not hold is erased
            // as it was.
            const gc_node_ref_t replacement = multi[node] ? chosen[classOf[node]] : node;
            // A place in a chain belongs to one node. A replacement that already holds one cannot
            // receive a second: the statements written after both would follow it, which is the
            // fork `sync chain forks at node N: statements A, B, C follow it` names. The chain
            // place is what this step moves besides the value edges, so it is the third edge kind a
            // step adds at its own node -- and the one that closes the cycle `spectral_norm` ends
            // with, where the moved place meets the value edge the rewrite wrote (a sync edge and a
            // value edge; `checkSyncEdges` reads neither as a cycle). Checked before the move: the
            // move is undone by not making it, and the node is then erased as a node a chain does
            // not hold is.
            const bool replacementHasNoPlace =
                replacement != node && replacement != kInvalidNodeRef &&
                draft_.alive(replacement) && !draft_.hasWaits(replacement) &&
                draft_.syncUsersOf(replacement).empty();
            if (replacementHasNoPlace && !draft_.syncUsersOf(node).empty()) {
                draft_.handChainPlaceTo(node, replacement);
            }
            draft_.eraseNode(node);
            ++stats.erased;
        }
    }
    draft_.setWritings({});
    store_ = WritingStore();
    index_ = std::make_unique<Index>();
    pending_.clear();
    queued_.clear();
    stats.classesLeftUnfolded = unfoldedClasses.size();
    return stats;
}

bool hasWritings(const Program &program) {
    for (const auto *graph : program.graphs()) {
        if (!graph->executable()) {
            return true;
        }
    }
    return false;
}

const Program *extractWritings(
    const std::shared_ptr<camel::core::context::Context> &context, const Program *program,
    const CostModel &model, GCGraph *root) {
    if (program == nullptr || !hasWritings(*program)) {
        return program;
    }
    auto session = root != nullptr
                       ? std::make_unique<RuntimeGraphDraftSession>(context, program, root)
                       : std::make_unique<RuntimeGraphDraftSession>(context, program);
    // A cost written in Camel runs at a safepoint: every draft keeps its static values relocatable
    // until the commit reads them again.
    RuntimeGraphDraftSession::RootScope draftRoots(*session);
    std::vector<GCGraph *> graphs;
    if (root != nullptr) {
        // The same run graphs the saturation that made the writings walked
        // (`graph_walk.h#forEachRunTarget`). The saturation commit has the next version of each
        // written graph while the function constants still name the previous executable one, so
        // the walk reads a function target at the program's version (`currentFunctionVersions`):
        // the written graph is the one this extraction must clear.
        graphs = runGraphs(*program, root, /*currentFunctionVersions=*/true);
    } else {
        for (auto *graph : program->graphs()) {
            graphs.push_back(graph);
        }
    }
    for (auto *graph : graphs) {
        if (graph->executable()) {
            continue;
        }
        auto &draft = session->edit(graph).edit();
        DraftWritings writings(draft);
        writings.extract(model, context.get());
    }
    return session->commit();
}

gc_node_ref_t DraftWritings::find(gc_node_ref_t node) { return store_.find(contextOf(node), node); }

std::span<const gc_node_ref_t> DraftWritings::writingsOf(gc_node_ref_t node) {
    return store_.members(contextOf(node), node);
}

GraphWritings graphWritings(
    const Program &program, const GCGraph *graph, camel::core::context::Context *context) {
    (void)context;
    GraphWritings classes;
    // The executable state has one writing per value by definition: a dump of such a graph draws
    // no class, and does not pay for a decode of it.
    if (graph == nullptr || graph->executable()) {
        return classes;
    }
    // The graph is a decoded copy, and the transaction is opened on it only to give the writings
    // a face to write on: it is never committed, because the caller gets a printed result and no
    // program is handed back. A commit here would be a lifecycle the dump has no use for.
    const auto transaction = GraphTransaction::decode(program, graph);
    if (transaction == nullptr) {
        return classes;
    }
    auto &draft = transaction->edit();
    // The classes alone: no cost model is asked, so the dump shows which writings a value has and
    // never which one a target would keep.
    DraftWritings writings(*transaction);
    writings.build();
    for (gc_node_ref_t node = 0; node < draft.nodeSlotCount(); ++node) {
        if (!draft.alive(node)) {
            continue;
        }
        const gc_node_ref_t root = writings.find(node);
        classes.nodes[node]      = root;
        // One entry per value, at its root (the smallest writing); the members are ascending.
        if (root != node) {
            continue;
        }
        const auto members = writings.writingsOf(node);
        if (members.size() < 2) {
            continue;
        }
        GraphWritings::Value value;
        value.root = node;
        value.writings.assign(members.begin(), members.end());
        classes.valueOf[node] = classes.values.size();
        for (gc_node_ref_t member : value.writings) {
            classes.valueOf[member] = classes.values.size();
        }
        classes.values.push_back(std::move(value));
    }
    return classes;
}

namespace {

std::optional<SeveralWritings> severalWritingsIn(
    const Program &program, const std::vector<GCGraph *> &graphs,
    camel::core::context::Context *context) {
    SeveralWritings found;
    for (GCGraph *graph : graphs) {
        if (graph == nullptr || graph->executable()) {
            continue;
        }
        const GraphWritings classes = graphWritings(program, graph, context);
        if (classes.values.empty()) {
            continue;
        }
        if (found.values == 0) {
            const GraphWritings::Value &first = classes.values.front();
            found.origin = static_cast<camel::source::origin_id_t>(graph->nodeOrigin(first.root));
            found.first  = "'" + graph->name() + "'";
            const auto sources = context != nullptr ? context->sourceContext() : nullptr;
            if (sources != nullptr && found.origin != camel::source::kInvalidOriginId) {
                std::string path       = sources->pathForOrigin(found.origin);
                const size_t separator = path.find_last_of("/\\");
                if (separator != std::string::npos) {
                    path.erase(0, separator + 1);
                }
                if (!path.empty()) {
                    const camel::core::error::CharRange place =
                        sources->resolveOrigin(found.origin);
                    found.first = "'" + graph->name() + "' at " + path + ":" +
                                  std::to_string(place.start.line + 1) + ":" +
                                  std::to_string(place.start.character + 1);
                }
            }
        }
        found.values += classes.values.size();
    }
    if (found.values == 0) {
        return std::nullopt;
    }
    return found;
}

} // namespace

std::optional<SeveralWritings> severalWritingsOf(
    const Program &program, const GCGraph *root, camel::core::context::Context *context) {
    if (root == nullptr) {
        return std::nullopt;
    }
    return severalWritingsIn(
        program,
        collectReachableGraphs(program, const_cast<GCGraph *>(root)),
        context);
}

std::optional<SeveralWritings>
severalWritingsOf(const Function &function, camel::core::context::Context *context) {
    if (function.graph() == nullptr) {
        return std::nullopt;
    }
    // The program the read decodes the value's graphs in: the one the context names for the pair
    // the value carries (its graph and its table). A value no program names has no decode and is
    // not read, as a value with no program was not before.
    const Program *owner =
        context != nullptr
            ? camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
                  *function.graph(),
                  function.envTable())
            : nullptr;
    if (owner == nullptr) {
        return std::nullopt;
    }
    return severalWritingsIn(*owner, collectUsedGraphs(function, owner), context);
}

void raiseSeveralWritings(const SeveralWritings &found, std::string_view reader) {
    camel::core::error::ExecutionSiteHint hint;
    hint.cachedOrigin  = found.origin;
    hint.keepRaiseSite = true;
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::SeveralWritings,
        {std::string(reader), std::to_string(found.values), found.first},
        "",
        nullptr,
        hint);
}

void requireSingleWriting(
    const Program &program, const GCGraph *root, camel::core::context::Context &context,
    std::string_view reader) {
    if (const auto found = severalWritingsOf(program, root, &context)) {
        raiseSeveralWritings(*found, reader);
    }
}

void requireSingleWriting(
    const Function &function, camel::core::context::Context &context, std::string_view reader) {
    if (const auto found = severalWritingsOf(function, &context)) {
        raiseSeveralWritings(*found, reader);
    }
}

} // namespace camel::runtime
