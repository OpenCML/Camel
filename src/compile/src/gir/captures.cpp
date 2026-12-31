// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Capture ports and their binding (docs/design/graph-model/model.cn.md 2.3, rule C1).
 *
 * A graph that uses a value of an enclosing graph holds it in a capture port; the port is
 * bound to the node it stands for (its origin). A value of the top level of a module is a
 * node of the root graph, so every function of every module can capture it. Where a graph is
 * called directly (a FUNC node), the caller passes each capture of the callee as a With
 * input; where it becomes a function value, the captures are filled into the value. A capture
 * the callee takes after the call or the value was made is added to the call or the value at
 * the link step (`linkCaptureSites`), in the same least fixpoint. In every case the caller
 * supplies the value of the same origin as the caller sees it, which may give the caller a
 * capture port of its own: captures travel up the call chain to the graph the value is computed
 * in, the root graph for a top-level value. A graph a declaration check builds is detached from
 * that chain by design; the walk ends there too and the port stands for the value while the
 * checked body is built.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gct/stream_read.h"
#include "camel/facts/arrangeable.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <unordered_set>

using namespace camel::core::error;
using camel::compile::typecheck::CaptureCoverage;

namespace camel::compile::gir {

std::string Builder::captureNameOf(node_handle_t origin, const std::string &fallback) const {
    auto it = program_->topLevelValues_.find(origin);
    if (it == program_->topLevelValues_.end()) {
        // The name table is keyed by the root's copy of the value (`spliceUnitTopGraphs`); a
        // lookup that named the unit's own node still finds the value through the copy the latest
        // splice made.
        const auto copy = program_->topNodeRoots_.find(origin);
        if (copy != program_->topNodeRoots_.end()) {
            it = program_->topLevelValues_.find(copy->second);
        }
    }
    if (it == program_->topLevelValues_.end()) {
        return fallback;
    }
    // A value of the current module is shown as the module writes it; one of another module
    // with its module's name, the way it is named from outside (design principles 14.2). This is
    // the displayed name; a cache body writes the value's declaration identity
    // (`declarationIdentityText`) instead, which tells two modules of one name apart.
    const TopLevelValue &value = it->second;
    if (module_ && value.module == module_.get()) {
        return value.name;
    }
    return std::format("{}::{}", value.module->name(), value.name);
}

node_handle_t Builder::captureInto(
    const compile_graph_ptr_t &graph,
    node_handle_t origin,
    const std::string &name,
    DraftGraphBuilder *capturing) {
    GUARD(
        graph != nullptr && origin != nullptr,
        "A capture needs a graph and a value: " + name + " in " +
            (graph != nullptr ? graph->name() : std::string("?")));
    // The graph the capture is made for: this frame's graph when the walk starts here, and
    // whatever the outermost frame was otherwise. It is not `currGraph_`: a call site captures
    // on a callee's behalf while the builder stands in another graph (`linkCaptureSites`).
    DraftGraphBuilder *const capturingGraph = capturing != nullptr ? capturing : graph.get();
    if (nodeGraphOf(origin) == graph.get()) {
        return origin;
    }
    // A value of a unit's top level is shared by every program: the shared tables name the unit's
    // own node, and the copies a program made of it live in that program's root. A capture made
    // while one program builds binds the value of the program being built -- the root's copy of
    // this program, not the unit's node and not a copy another program's root made. A capture
    // the build makes before the splice still names the unit's node; the splice maps it.
    if (const auto top = canonicalTopNode(origin);
        top != origin || program_->rootTopNodes_.contains(top)) {
        origin = top;
        if (const compile_graph_ptr_t &root = programAssembly().root;
            root != nullptr && nodeGraphOf(top) != root.get()) {
            for (const auto &[rootNode, unitNode] : program_->rootTopNodes_) {
                if (unitNode == top && nodeGraphOf(rootNode) == root.get()) {
                    origin = rootNode;
                    break;
                }
            }
        }
    }
    if (!name.empty()) {
        originNames_.try_emplace(origin, name);
    }
    if (auto known = capturedValues_.find(graph.get()); known != capturedValues_.end()) {
        for (const CapturedValue &captured : known->second) {
            if (captured.origin == origin) {
                return captured.port;
            }
        }
    }
    // The origin is a node of a graph that encloses this one (the root graph for a value of
    // the top level of a module): the enclosing graphs between them capture it as well, so
    // that whoever calls or makes the value of this graph can pass it on.
    // The reading names the three graphs the walk had in hand, by name and by id. Five of this
    // function's six callers hand it an origin taken from a table -- the call's written captures
    // (`builder_operators.cpp`), a function value's captures (`builder_calls.cpp`),
    // `capturedUsesOf` (`builder_diagnostics.cpp`), name resolution (`builder.cpp`),
    // `linkCaptureSites` -- and ask no enclosure question first; only the name-lookup path
    // (`builder_expr.cpp`, `RestFunctionNeedsExpansion`) walks the ancestors itself. So when one of
    // the five meets a value its graph cannot reach, this report is everything a release build
    // says, and a sentence without the graphs cannot be followed. Printed:
    //   * the origin's graph -- where the captured node really lives;
    //   * the *capturing* graph, `capturingGraph`, which is the graph the port had to be made in
    //     and is *not* `currGraph_` when the caller captured on a callee's behalf;
    //   * `graph` -- where the walk stopped, the one with no enclosing graph;
    // and `currGraph_` as well, because when it differs from `capturingGraph` it names the code
    // that asked. The ids are what a graph is looked up by in a build that prints nothing else:
    // a name repeats (`__sync__`), an id does not.
    // Every reading is safe here: `nodeGraphOf(origin)` was answered earlier in this call, so the
    // handle names a live draft by the time this line is reached, and the node id lives in the
    // handle rather than in the draft.
    // The root is the program's top level: it has no enclosing graph to hand a capture on to.
    // Its port stands for a value of a unit's top graph and the splice makes it a root node.
    // A declaration check's graph is detached by design -- no owner, no subgraph link, no
    // manifest row -- and no emitted graph reads it: the walk ends there too, and the port it
    // makes stands for the captured value while the checked body is built and goes when the
    // check does. The body the check builds, and the helper instances it carries (`jvp`'s lift,
    // with the ruleset that lift names), read a top-level value of a module this way. The graph
    // a parameter default is evaluated in is detached the same way: the value the declaration
    // keeps is a datum (or the default is refused as not constant), the nodes are no graph of
    // the program, and a default that names a top-level value reads it through a port of it.
    if (const compile_graph_ptr_t outer = graph->outerGraph(); outer != nullptr) {
        (void)captureInto(outer, origin, name, capturingGraph);
    } else {
        std::string chain;
        for (const DraftGraphBuilder *step = capturingGraph; step != nullptr;
             step                          = step->outerGraph().get()) {
            chain += std::format(
                "{}'{}' (#{})",
                program_->rootSubGraphOwners_.contains(const_cast<DraftGraphBuilder *>(step))
                    ? "owned "
                    : "",
                step->name(),
                static_cast<uint32_t>(step->graphId()));
            if (step->outerGraph() != nullptr) {
                chain += " -> ";
            }
        }
        GUARD(
            graph.get() == programAssembly().root.get() || isDeclarationCheckGraph(graph) ||
                graph == program_->defaultsGraph_,
            std::format(
                "A captured value must belong to a graph that encloses the capturing one: node {} "
                "of graph '{}' (#{}) is captured into graph '{}' (#{}), and the walk up from it "
                "reached '{}' (#{}), which has no enclosing graph. The builder stands in graph "
                "'{}' (#{}), and its program's root is '{}' (#{}). The chain: {}.",
                nodeIdOf(origin),
                nodeGraphOf(origin)->name(),
                static_cast<uint32_t>(nodeGraphOf(origin)->graphId()),
                capturingGraph->name(),
                static_cast<uint32_t>(capturingGraph->graphId()),
                graph->name(),
                static_cast<uint32_t>(graph->graphId()),
                currGraph_ != nullptr ? currGraph_->name() : std::string("<no current graph>"),
                currGraph_ != nullptr ? static_cast<uint32_t>(currGraph_->graphId()) : 0u,
                programAssembly().root != nullptr ? programAssembly().root->name()
                                                  : std::string("<no root>"),
                programAssembly().root != nullptr
                    ? static_cast<uint32_t>(programAssembly().root->graphId())
                    : 0u,
                chain));
    }

    const std::string shown = captureNameOf(origin, name.empty() ? originNames_[origin] : name);
    const camel::source::origin_id_t oldOrigin = nodeDraftOf(origin)->nodeOrigin(nodeIdOf(origin));
    const camel::source::origin_id_t checkerOrigin = captureCheckerOriginOf(origin);
    // A capture is a value port: it carries the value the name had where the capture is written,
    // its type is that value's, and nothing that reads the port can write the name (design
    // principles 3.5).
    Type *portType = valueTypeOf(nodeTypeOf(origin));
    node_handle_t port = graph->addPortNode(portType != nullptr ? portType : nodeTypeOf(origin), shown, false);
    graph->edit().removeNormPort(nodeIdOf(port));
    graph->edit().appendClosureNode(nodeIdOf(port));
    // The capture ports are the closure the value of this graph carries, in the order they were
    // added, each of the type its port states (`GraphDraft::closureType`): nothing is written
    // beside them.
    graph->addCaptureName(shown);
    capturedValues_[graph.get()].push_back({origin, port, shown});
    captureOriginOf_[port] = origin;
    if (checkerOrigin != oldOrigin) {
        program_->captureCheckerOrigins_[port] = checkerOrigin;
    }
    // A stream a closure captures is refused where the closure is built (design principles 5.3): a
    // stream is an input of the region that reads it, so it travels as a parameter of the call that
    // reads it, while the body of a closure runs outside the path that made the closure. The
    // checker reports the refusal; its record lets the builder attach the location of the captured
    // value.
    if (streamReadOnce(nodeTypeOf(origin))) {
        Type *valueType = valueTypeOf(nodeTypeOf(origin));
        const std::string typeText =
            valueType != nullptr ? valueType->toString() : std::string("a stream");
        const auto *coverage =
            program_->generics_ != nullptr ? &program_->generics_->captureCoverage : nullptr;
        camel::utils::phase::count(
            coverage != nullptr ? "capture.coverage.present" : "capture.coverage.null",
            1);
        if (coverage != nullptr) {
            const CaptureCoverage::Entry *entry = coverage->findStream(checkerOrigin, typeText);
            if (entry != nullptr) {
                camel::utils::phase::count("capture.coverage.exact_hit", 1);
            } else {
                entry = coverage->findStreamByName(shown, typeText);
                camel::utils::phase::count(
                    entry != nullptr ? "capture.coverage.name_hit" : "capture.coverage.miss",
                    1);
            }
            if (entry != nullptr && oldOrigin != camel::source::kInvalidOriginId &&
                oldOrigin != checkerOrigin) {
                entry->sink->addRelatedAt(
                    entry->index,
                    DiagLabel{SourceRange{oldOrigin}, "the captured value is here", ""});
            }
        }
        throw BuildAbortException();
    }
    return port;
}

bool Builder::isCapturePortOf(DraftGraphBuilder *graph, draft_node_ref_t id) const {
    const auto known = capturedValues_.find(graph);
    if (known == capturedValues_.end()) {
        return false;
    }
    for (const CapturedValue &captured : known->second) {
        if (captured.port != nullptr && nodeIdOf(captured.port) == id) {
            return true;
        }
    }
    return false;
}

void Builder::pushCaptureCheckerOrigins(
    std::unordered_map<node_handle_t, camel::source::origin_id_t> origins) {
    program_->captureCheckerOriginScopes_.push_back(std::move(origins));
}

void Builder::popCaptureCheckerOrigins() {
    if (!program_->captureCheckerOriginScopes_.empty()) {
        program_->captureCheckerOriginScopes_.pop_back();
    }
}

camel::source::origin_id_t Builder::captureCheckerOriginOf(node_handle_t origin) const {
    if (origin == nullptr) {
        return camel::source::kInvalidOriginId;
    }
    if (const auto found = program_->captureCheckerOrigins_.find(origin);
        found != program_->captureCheckerOrigins_.end()) {
        return found->second;
    }
    const auto originOf = [](node_handle_t node) {
        return node != nullptr ? nodeDraftOf(node)->nodeOrigin(nodeIdOf(node))
                               : camel::source::kInvalidOriginId;
    };
    const camel::source::origin_id_t originAt = originOf(origin);
    for (auto scope = program_->captureCheckerOriginScopes_.rbegin();
         scope != program_->captureCheckerOriginScopes_.rend();
         ++scope) {
        if (const auto found = scope->find(origin); found != scope->end()) {
            return found->second;
        }
        if (originAt != camel::source::kInvalidOriginId) {
            for (const auto &[port, declaration] : *scope) {
                if (port != nullptr && declaration != camel::source::kInvalidOriginId &&
                    originOf(port) == originAt) {
                    return declaration;
                }
            }
        }
    }
    return originAt;
}

void Builder::noteMachinePortOrigin(node_handle_t port, node_handle_t origin) {
    GUARD(port != nullptr && origin != nullptr, "A port stands for a value.");
    machinePortOrigin_[port] = origin;
}

node_handle_t Builder::captureValueOf(const CapturedValue &captured) {
    const node_handle_t here = captureInto(currGraph_, captured.origin, captured.name);
    return here;
}

void Builder::addCaptureSite(node_handle_t call, const compile_graph_ptr_t &callee) {
    CaptureSite site;
    site.caller = currGraph_;
    site.call   = call;
    site.callee = callee;
    // A callee taken from the cache has its captures by the names its body recorded, not in a
    // build table yet: their values are built and entered here, before the call's `with` inputs
    // are made below.
    restoreCachedCaptures(callee.get());
    // The captures the callee has now are the call's `with` inputs from here on: the value a call is
    // handed is an edge of the graph, so the fold and the erasure follow it and no node has to be
    // kept alive beside the graph. A copy: capturing into the caller may add to the table.
    const std::vector<CapturedValue> captured = capturedValues_[callee.get()];
    site.firstCapture = withInputsOf(call).size();
    for (const CapturedValue &value : captured) {
        linkNodes(LinkType::With, captureValueOf(value), call);
        ++site.linked;
    }
    captureSites_.push_back(std::move(site));
}

void Builder::linkCaptureSites() {
    // The captures are already the call's `with` inputs (addCaptureSite). The one thing the call
    // could not place by itself is the order: its declared `with` arguments are written by the
    // call's own arguments, which are built after the callee is visited (visitLinkNode), so the
    // captures were appended before them. The callee's context ports are the declared `with` ports
    // first and the capture ports after, and a call hands them over in that order
    // (captureWriteMaskOf reads the written versions out of the same one). Placed once, before
    // anything reads these inputs: the link step is the last thing the build does before the
    // resource and linearity passes run.
    for (CaptureSite &site : captureSites_) {
        if (site.placed) {
            continue;
        }
        site.placed = true;
        const auto current = withInputsOf(site.call);
        const std::vector<draft_node_ref_t> inputs(current.begin(), current.end());
        const size_t total = inputs.size();
        if (site.linked == 0 || site.firstCapture + site.linked >= total) {
            // Nothing declared after the captures: they are the last inputs already.
            continue;
        }
        const auto first = inputs.begin() + static_cast<std::ptrdiff_t>(site.firstCapture);
        const auto last  = first + static_cast<std::ptrdiff_t>(site.linked);
        std::vector<draft_node_ref_t> ordered;
        ordered.reserve(total);
        ordered.insert(ordered.end(), inputs.begin(), first);
        ordered.insert(ordered.end(), last, inputs.end());
        ordered.insert(ordered.end(), first, last);
        nodeGraphOf(site.call)->edit().setWithInputs(nodeIdOf(site.call), ordered);
    }
    // A value node can be replaced at the link step (a static function constant that takes a
    // capture, a BIND node with no captures that is one): a graph that captured the node as the
    // origin of a port still names it, so the origin follows the node that stands for it now.
    const auto moveValueOrigins = [&](node_handle_t oldNode, node_handle_t newNode) {
        for (auto &[graph, captured] : capturedValues_) {
            (void)graph;
            for (CapturedValue &value : captured) {
                if (value.origin == oldNode) {
                    value.origin = newNode;
                }
            }
        }
        for (auto &[port, origin] : captureOriginOf_) {
            (void)port;
            if (origin == oldNode) {
                origin = newNode;
            }
        }
        if (const auto name = originNames_.find(oldNode); name != originNames_.end()) {
            originNames_.emplace(newNode, name->second);
            originNames_.erase(oldNode);
        }
        if (const auto found = program_->captureCheckerOrigins_.find(oldNode);
            found != program_->captureCheckerOrigins_.end()) {
            const auto checkerOrigin = found->second;
            program_->captureCheckerOrigins_.erase(found);
            program_->captureCheckerOrigins_.emplace(newNode, checkerOrigin);
        }
        for (auto &[port, origin] : machinePortOrigin_) {
            (void)port;
            if (origin == oldNode) {
                origin = newNode;
            }
        }
    };
    // Least fixpoint: passing a capture the callee made late may give the caller a capture
    // port of its own, which the calls of the caller then pass in turn; and a function value
    // made of a graph that took a capture after the value was made is owed that capture too.
    // Both are settled in the same round, since either can give a graph the capture the other
    // passes on.
    for (bool changed = true; changed;) {
        changed = false;
        for (CaptureSite &site : captureSites_) {
            const std::vector<CapturedValue> captured = capturedValues_[site.callee.get()];
            for (size_t k = site.linked; k < captured.size(); ++k) {
                const size_t before = capturedValues_[site.caller.get()].size();
                const node_handle_t value =
                    captureInto(site.caller, captured[k].origin, captured[k].name);
                if (capturedValues_[site.caller.get()].size() != before) {
                    changed = true;
                }
                // The With inputs of a FUNC node are its callee's context ports in order: the
                // declared `with` arguments, then the captures. This one is a capture the callee
                // made after the call was built, so it is the call's last input. It is linked here
                // and not kept for later: the node exists for the length of this statement and is
                // an edge of the graph from the moment it does.
                linkNodes(LinkType::With, value, site.call);
                ++site.linked;
            }
        }
        for (ValueSite &site : valueSites_) {
            const std::vector<CapturedValue> captured = capturedValues_[site.target.get()];
            if (site.linked >= captured.size()) {
                continue;
            }
            if (!site.owner->transaction().edit().containsNode(nodeIdOf(site.node))) {
                // The value node was folded away while the body was built: nothing is handed to
                // it, and the graph's captures are not its to carry.
                site.linked = captured.size();
                continue;
            }
            if (site.constant) {
                // The first capture the graph took after this static function constant was made:
                // the value becomes a BIND node closed over the target's captures, in the order
                // of its capture ports, and the static node's uses are the new node's.
                node_vec_t refNodes;
                refNodes.reserve(captured.size());
                for (const CapturedValue &value : captured) {
                    const size_t before = capturedValues_[site.owner.get()].size();
                    refNodes.push_back(captureInto(site.owner, value.origin, value.name));
                    if (capturedValues_[site.owner.get()].size() != before) {
                        changed = true;
                    }
                }
                const node_handle_t oldNode = site.node;
                const node_handle_t bindNode =
                    site.owner->addBindNode(site.target, site.target->funcType(), refNodes);
                auto &draft = site.owner->transaction().edit();
                draft.setNodeOrigin(
                    nodeIdOf(bindNode),
                    nodeDraftOf(oldNode)->nodeOrigin(nodeIdOf(oldNode)));
                draft.setBoundNodeOrigin(
                    nodeIdOf(bindNode),
                    nodeDraftOf(oldNode)->boundNodeOrigin(nodeIdOf(oldNode)));
                draft.replaceAllValueUses(nodeIdOf(oldNode), nodeIdOf(bindNode));
                draft.eraseNode(nodeIdOf(oldNode));
                moveValueOrigins(oldNode, bindNode);
                site.node     = bindNode;
                site.constant = false;
                site.linked   = captured.size();
                continue;
            }
            for (size_t k = site.linked; k < captured.size(); ++k) {
                const size_t before = capturedValues_[site.owner.get()].size();
                const node_handle_t value =
                    captureInto(site.owner, captured[k].origin, captured[k].name);
                if (capturedValues_[site.owner.get()].size() != before) {
                    changed = true;
                }
                // The context inputs of a BIND node are its target's capture ports in order: a
                // capture the target took after the value was made is the node's last input.
                linkNodes(LinkType::With, value, site.node);
                ++site.linked;
            }
        }
    }
    // A function value made while its graph's body was still being built was a BIND node from the
    // start, so that a capture arriving later could be added to it. One that still has none has
    // no closure to hold: it is the static function constant it would have been, and the old
    // node's uses are the constant's.
    for (ValueSite &site : valueSites_) {
        if (site.constant || site.linked != 0) {
            continue;
        }
        if (!site.owner->transaction().edit().containsNode(nodeIdOf(site.node))) {
            continue;
        }
        const node_handle_t oldNode  = site.node;
        const node_handle_t dataNode = staticFunctionValue(site.owner, site.target);
        auto &draft                  = site.owner->transaction().edit();
        draft.setNodeOrigin(
            nodeIdOf(dataNode),
            nodeDraftOf(oldNode)->nodeOrigin(nodeIdOf(oldNode)));
        draft.setBoundNodeOrigin(
            nodeIdOf(dataNode),
            nodeDraftOf(oldNode)->boundNodeOrigin(nodeIdOf(oldNode)));
        draft.replaceAllValueUses(nodeIdOf(oldNode), nodeIdOf(dataNode));
        draft.eraseNode(nodeIdOf(oldNode));
        moveValueOrigins(oldNode, dataNode);
        site.node     = dataNode;
        site.constant = true;
    }
}

void Builder::pruneUnusedCaptures(const compile_graph_ptr_t &graph) {
    if (graph == nullptr) {
        return;
    }
    const auto known = capturedValues_.find(graph.get());
    if (known == capturedValues_.end() || known->second.empty()) {
        return;
    }
    const std::vector<CapturedValue> captured = known->second;
    // The capture is a name the body uses when a node that runs reads it, by a value input or as a
    // context (`with`) input. The live walk itself cannot answer: it roots every capture port (the
    // closure the graph carries is part of the graph), so every port is live whether anybody reads
    // it or not. A name bound to an expression nobody reads is no use of the name (`let z = q` that
    // nobody reads), and the port is not the closure's to carry. A node that runs is one the live
    // walk reaches, or one that runs for its effect or because it may fault, i.e. a node the model
    // does not arrange freely (design principles 3.4), and a GATE, which is where a block hands its
    // value on. A body that is no `sync` block has no chain of its own: its writes are carried by
    // the GATE the region's writes are hung on (`layRegionWriteEdges`, laid once the bodies are
    // built), so at this reading they are reached by no edge yet and they still run -- and the
    // name they read is one the body uses, as is a name the value they read was read from.
    const camel::runtime::GraphDraft &draftView    = graph->view();
    const std::vector<runtime::gc_node_ref_t> live = camel::runtime::liveNodesOf(draftView);
    std::unordered_set<runtime::gc_node_ref_t> used(live.begin(), live.end());
    std::vector<runtime::gc_node_ref_t> work;
    for (runtime::gc_node_ref_t id = 0; id < draftView.nodeSlotCount(); ++id) {
        if (draftView.alive(id) && !camel::facts::nodeIsFreelyArrangeable(draftView, id) &&
            used.insert(id).second) {
            work.push_back(id);
        }
    }
    while (!work.empty()) {
        const runtime::gc_node_ref_t at = work.back();
        work.pop_back();
        const auto follow = [&used, &work, &draftView](runtime::gc_node_ref_t input) {
            if (input != runtime::kInvalidNodeRef && draftView.alive(input) &&
                used.insert(input).second) {
                work.push_back(input);
            }
        };
        for (runtime::gc_node_ref_t input : draftView.normInputsOf(at)) {
            follow(input);
        }
        for (runtime::gc_node_ref_t input : draftView.withInputsOf(at)) {
            follow(input);
        }
        for (runtime::gc_node_ref_t input : draftView.syncInputsOf(at)) {
            follow(input);
        }
    }
    const auto reads = [&used](const auto &users) {
        return std::any_of(users.begin(), users.end(), [&](runtime::gc_node_ref_t user) {
            return used.contains(user);
        });
    };
    // A port the graph itself names as an end of the graph is used by standing there: the return
    // node is the value the body gives back (`func () => int { acc }` returns the port itself), and
    // a region names its result and its ports by the node that is them. The closure's own list of
    // ports is not such a use: the live walk roots every capture port through it, so a port only
    // there cannot be told from one the graph gives back.
    const auto namedByGraph = [&draftView](runtime::gc_node_ref_t port) {
        if (port == draftView.entryNode() || port == draftView.exitNode() ||
            port == draftView.outputNode() || port == draftView.returnNode()) {
            return true;
        }
        for (uint32_t region = 1; region < draftView.regionCount(); ++region) {
            if (draftView.region(region).result == port) {
                return true;
            }
            for (runtime::gc_node_ref_t regionPort : draftView.regionPortsOf(region)) {
                if (regionPort == port) {
                    return true;
                }
            }
        }
        return false;
    };
    std::vector<uint8_t> kept(captured.size(), 1);
    for (size_t i = 0; i < captured.size(); ++i) {
        if (captured[i].port == nullptr) {
            continue; // a capture the unit cache restored: the loaded body names it
        }
        const runtime::gc_node_ref_t port = nodeIdOf(captured[i].port);
        if (!namedByGraph(port) && !reads(draftView.normUsersOf(port)) &&
            !reads(draftView.withUsersOf(port))) {
            kept[i] = 0;
        }
    }
    if (std::all_of(kept.begin(), kept.end(), [](uint8_t keep) { return keep != 0; })) {
        return;
    }
    // The ports go (their dead readers lose the input the port was, and nothing the live walk
    // reaches did read them); the closure's names and its list of captures keep the same order.
    std::vector<CapturedValue> remaining;
    std::vector<camel::core::SymId> names;
    const std::span<const camel::core::SymId> oldNames = graph->view().captureNames();
    for (size_t i = 0; i < captured.size(); ++i) {
        if (kept[i] != 0) {
            remaining.push_back(captured[i]);
            if (i < oldNames.size()) {
                names.push_back(oldNames[i]);
            }
            continue;
        }
        const node_handle_t port = captured[i].port;
        captureOriginOf_.erase(port);
        program_->captureCheckerOrigins_.erase(port);
        graph->edit().removeClosureNode(nodeIdOf(port));
        graph->edit().eraseNode(nodeIdOf(port));
    }
    graph->edit().setCaptureNames(names);
    capturedValues_[graph.get()] = std::move(remaining);
    // A call or a value of this graph made while its body was still being built (`CaptureSite`,
    // `ValueSite`) was handed the captures the graph had then, as the first ones of the list: the
    // ones that went took their inputs with them above. Count only the captures that remain, so
    // the link step hands over the rest of the list behind them.
    const auto remainingBefore = [&kept](size_t linked) {
        return static_cast<size_t>(std::count(
            kept.begin(),
            kept.begin() + static_cast<std::ptrdiff_t>(std::min(linked, kept.size())),
            uint8_t{1}));
    };
    for (CaptureSite &site : captureSites_) {
        if (site.callee.get() == graph.get() && site.linked != 0) {
            site.linked = remainingBefore(site.linked);
        }
    }
    for (ValueSite &site : valueSites_) {
        if (site.target.get() == graph.get() && site.linked != 0) {
            site.linked = remainingBefore(site.linked);
        }
    }
}

bool Builder::decoratedBlockGraph(const compile_graph_ptr_t &graph) const {
    const auto found = graph == nullptr ? graphGctOf_.end() : graphGctOf_.find(graph.get());
    return found != graphGctOf_.end() && found->second != nullptr && found->second->decoratedBlock();
}

bool Builder::closureCapturedName(node_handle_t node) const {
    // A decorated block's write is the block's own: the rule asks about a closure the writer made.
    if (node == nullptr || (currGraph_ != nullptr && decoratedBlockGraph(currGraph_))) {
        return false;
    }
    // A name of the top level of a module is left to the module `var`'s own rule.
    const auto port = captureOriginOf_.find(node);
    return port != captureOriginOf_.end() && !program_->topLevelValues_.contains(port->second);
}

void Builder::requireCapturedNameWritable(node_handle_t cell) {
    if (cell == nullptr) {
        return;
    }
    if (currGraph_ != nullptr && decoratedBlockGraph(currGraph_)) {
        return;
    }
    // The write stands inside a closure, and the name it writes is one the closure captured from
    // the body around it: the closure holds the value the name had when it was made, so nothing is
    // written through it, and the assignment is refused (design principles 3.5, "闭包不能给外面的
    // 名字赋值"). A write the body that declares the name makes is not this rule's: the closure
    // goes on holding the value it took, and the name stands for another value afterwards. The
    // checker reports this refusal; the builder only refuses to build the write.
    if (!closureCapturedName(cell)) {
        return;
    }
    throw BuildAbortException();
}

} // namespace camel::compile::gir
