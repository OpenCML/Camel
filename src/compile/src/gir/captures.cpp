// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Capture ports and their binding (docs/design/graph-model/README.cn.md 3.7, rule C1).
 *
 * A graph that uses a value of an enclosing graph holds it in a capture port; the port is
 * bound to the node it stands for (its origin). A value of the top level of a module is a
 * node of the root graph, so every function of every module can capture it. Where a graph is
 * called directly (a FUNC node), the caller passes each capture of the callee as a With
 * input; where it becomes a function value, the captures are filled into the value. In both
 * cases the caller supplies the value of the same origin as the caller sees it, which may
 * give the caller a capture port of its own: captures travel up the call chain to the graph
 * the value is computed in, the root graph for a top-level value.
 */

#include "builder.h"
#include "builder_support.h"

#include "camel/utils/assert.h"

#include <cstdint>
#include <format>

using namespace camel::core::error;

namespace {

/// Whether a value of this type is read once on each execution path: a stream is (design principles
/// 5.4), and so is the step function of a stream -- a function taking nothing whose answer carries
/// one, because that is how a stream's value is spelled, so a slot of that shape re-reads the
/// stream every time it is called. A tuple or a struct that holds a stream is not a value of this
/// kind: reading `p.0` and `p.1` of one answer reads two members, which is not reading the stream
/// twice.
bool streamReadOnce(const camel::core::type::Type *type, int depth = 0) {
    using camel::core::type::FunctionType;
    using camel::core::type::TypeCode;
    if (type == nullptr || depth > 8) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Stream:
        return true;
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        return function->withTypesCount() == 0 && function->normTypesCount() == 0 &&
               streamReadOnce(function->exitType(), depth + 1);
    }
    default:
        return false;
    }
}

} // namespace

namespace camel::compile::gir {

std::string Builder::captureNameOf(node_handle_t origin, const std::string &fallback) const {
    const auto it = program_->topLevelValues_.find(origin);
    if (it == program_->topLevelValues_.end()) {
        return fallback;
    }
    // A value of the current module is shown as the module writes it; one of another module
    // with its module's name, the way it is named from outside (design principles 10.2).
    const TopLevelValue &value = it->second;
    if (module_ && value.module == module_.get()) {
        return value.name;
    }
    return std::format("{}::{}", value.module->name(), value.name);
}

bool Builder::enclosesOrigin(node_handle_t origin) const {
    if (origin == nullptr || currGraph_ == nullptr) {
        return false;
    }
    for (DraftGraphBuilder *outer = currGraph_.get(); outer != nullptr;
         outer = outer->outerGraph().get()) {
        if (nodeGraphOf(origin) == outer) {
            return true;
        }
    }
    return false;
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
    // a name repeats (`__gen_step__`, `__sync__`), an id does not.
    // Every reading is safe here: `nodeGraphOf(origin)` was answered earlier in this call, so the
    // handle names a live draft by the time this line is reached, and the node id lives in the
    // handle rather than in the draft.
    GUARD(
        graph->outerGraph() != nullptr,
        std::format(
            "A captured value must belong to a graph that encloses the capturing one: node {} of "
            "graph '{}' (#{}) is captured into graph '{}' (#{}), and the walk up from it reached "
            "'{}' (#{}), which has no enclosing graph. The builder stands in graph '{}' (#{}).",
            nodeIdOf(origin),
            nodeGraphOf(origin)->name(),
            static_cast<uint32_t>(nodeGraphOf(origin)->graphId()),
            capturingGraph->name(),
            static_cast<uint32_t>(capturingGraph->graphId()),
            graph->name(),
            static_cast<uint32_t>(graph->graphId()),
            currGraph_ != nullptr ? currGraph_->name() : std::string("<no current graph>"),
            currGraph_ != nullptr ? static_cast<uint32_t>(currGraph_->graphId()) : 0u));
    (void)captureInto(graph->outerGraph(), origin, name, capturingGraph);

    // A function value holds the captures its graph had when it was made; a direct call is
    // given a capture made later at the link step (linkCaptureSites). Function bodies are built
    // before they are used (ensureFunctionBuilt), so a late capture is only met in recursion.
    if (valueUsedGraphs_.contains(graph.get())) {
        // Once per function and value: the next use of the value fails the same way.
        if (!lateCaptures_.insert({graph.get(), origin}).second) {
            throw BuildAbortException();
        }
        const std::string shownName =
            captureNameOf(origin, name.empty() ? originNames_[origin] : name);
        diags_->of(SemanticDiag::CaptureAfterRecursiveCall)
            .atOrigin(refOrigin_)
            .commit(shownName, graph->name());
        throw BuildAbortException();
    }

    const std::string shown = captureNameOf(origin, name.empty() ? originNames_[origin] : name);
    // A capture is a value port: it carries the value the name had where the capture is written,
    // its type is that value's, and nothing that reads the port can write the name (design
    // principles 3.5).
    Type *portType = valueTypeOf(nodeTypeOf(origin));
    node_handle_t port = graph->addPortNode(portType != nullptr ? portType : nodeTypeOf(origin), shown, false);
    graph->edit().removeNormPort(nodeIdOf(port));
    if (graph->parameterized()) {
        // Called directly already: its captures are with-ports, after the declared ones.
        graph->edit().appendWithPort(nodeIdOf(port));
    } else {
        graph->edit().appendClosureNode(nodeIdOf(port));
    }
    graph->addCaptureName(shown);
    capturedValues_[graph.get()].push_back({origin, port, shown});
    captureOriginOf_[port] = origin;
    // A stream a closure captures is refused where the closure is built (design principles 5.4):
    // the body of a closure runs after the path that made it has finished, so the read such a
    // capture would make is not that path's one read. It is refused here, at the one place a
    // capture is made, and by the type of what is captured: a stream is read once on each execution
    // path, and the value a captured stream's type is -- the stream itself, or the step function a
    // stream is spelled as -- is what this refuses.
    if (streamReadOnce(nodeTypeOf(origin))) {
        Type *valueType = valueTypeOf(nodeTypeOf(origin));
        diags_->of(SemanticDiag::StreamCaptured)
            .atOrigin(nodeDraftOf(origin)->nodeOrigin(nodeIdOf(origin)))
            .commit(valueType != nullptr ? valueType->toString() : std::string("a stream"));
        throw BuildAbortException();
    }
    return port;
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
    // could not place by itself is the order: its declared `with` arguments are written by the call's
    // own arguments, which are built after the callee is visited (visitLinkNode), so the captures
    // were appended before them. The callee's with-ports are the declared arguments first and the
    // captures after, and a call hands them over in that order (captureWriteMaskOf reads the written
    // versions out of the same one). Placed once, before anything reads these inputs: the link step
    // is the last thing the build does before the resource and linearity passes run.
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
    // Least fixpoint: passing a capture the callee made late may give the caller a capture
    // port of its own, which the calls of the caller then pass in turn.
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
                // The With inputs of a FUNC node are its callee's with-ports in order: the
                // declared `with` arguments, then the captures. This one is a capture the callee
                // made after the call was built, so it is the call's last input. It is linked here
                // and not kept for later: the node exists for the length of this statement and is
                // an edge of the graph from the moment it does. A capture of a variable cannot
                // arrive this late -- captureInto refuses it (CaptureAfterRecursiveCall) -- so there
                // is no read to freeze where the program wrote the call.
                linkNodes(LinkType::With, value, site.call);
                ++site.linked;
            }
        }
    }
}

bool Builder::compilerMadeClosure(const std::string &graphName) {
    // The generator machine builds one function of its own -- the step function that runs the body
    // from one `yield` to the next (`__gen_step__`, gct/builder.cpp visitGeneratorBody) -- and that
    // function writes the cells of the body it was cut from. The program wrote no closure there, so
    // the rule of design principles 3.5 is not asked about it: `ok_generator_body_is_not_a_program
    // _closure` pins that this shape keeps working.
    return graphName.starts_with("__gen_");
}

bool Builder::decoratedBlockGraph(const compile_graph_ptr_t &graph) const {
    const auto found = graph == nullptr ? graphGctOf_.end() : graphGctOf_.find(graph.get());
    return found != graphGctOf_.end() && found->second != nullptr && found->second->decoratedBlock();
}

bool Builder::closureCapturedName(node_handle_t node) const {
    // The compiler's own closures are not the program's (visitGeneratorBody's `__gen_step__` writes
    // the cells of the body it was cut from), and a decorated block's write is the block's own: the
    // rule asks about a closure the writer made.
    if (node == nullptr || (currGraph_ != nullptr && (compilerMadeClosure(currGraph_->name()) ||
                                                      decoratedBlockGraph(currGraph_)))) {
        return false;
    }
    // A name of the top level of a module is left to the module `var`'s own rule.
    const auto port = captureOriginOf_.find(node);
    return port != captureOriginOf_.end() && !program_->topLevelValues_.contains(port->second);
}

void Builder::requireCapturedNameWritable(
    node_handle_t cell, const std::string &name, camel::source::origin_id_t at) {
    if (cell == nullptr) {
        return;
    }
    if (currGraph_ != nullptr &&
        (compilerMadeClosure(currGraph_->name()) || decoratedBlockGraph(currGraph_))) {
        return;
    }
    // The write stands inside a closure, and the name it writes is one the closure captured from
    // the body around it: the closure holds the value the name had when it was made, so nothing is
    // written through it, and the assignment is refused (design principles 3.5, "闭包不能给外面的
    // 名字赋值"). A write the body that declares the name makes is not this rule's: the closure
    // goes on holding the value it took, and the name stands for another value afterwards.
    if (!closureCapturedName(cell)) {
        return;
    }
    const node_handle_t origin = captureOriginOf_.at(cell);
    const std::string shown    = originNames_.contains(origin) ? originNames_.at(origin) : name;
    diags_->of(SemanticDiag::ClosureAssignsCapturedName).atOrigin(at).commit(shown);
    throw BuildAbortException();
}

} // namespace camel::compile::gir
