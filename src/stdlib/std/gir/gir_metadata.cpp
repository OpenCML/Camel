// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Shared semantic metadata; formatting and layout belong to the individual exporters.

#include "camel/passes/trans/gir_metadata.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/resources.h"
#include <format>
#include <sstream>
using namespace std;
namespace camel::passes::gir {
const camel::runtime::GCNode *
lookupRecord(camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t index) {
    return graph ? graph->node(index) : nullptr;
}

camel::core::type::Type *
nodeStaticSlotType(camel::runtime::GCGraph *graph, const camel::runtime::GCNode &record) {
    if (graph == nullptr || record.dataIndex >= 0) {
        return record.dataType();
    }
    const auto staticTypes = graph->staticDataType();
    const size_t staticIdx = static_cast<size_t>(-record.dataIndex);
    if (staticTypes != nullptr && staticIdx < staticTypes->size()) {
        return staticTypes->typeAt(staticIdx);
    }
    return record.dataType();
}

string formatStaticDataValue(camel::runtime::GCGraph *graph, const camel::runtime::GCNode &record) {
    if (graph == nullptr || record.dataIndex >= 0) {
        return {};
    }
    const auto staticSlots = graph->staticSlots();
    const size_t staticIdx = static_cast<size_t>(-record.dataIndex);
    if (staticIdx >= staticSlots.size()) {
        return {};
    }

    auto *slotType = nodeStaticSlotType(graph, record);
    if (slotType == nullptr) {
        return {};
    }

    std::ostringstream os;
    if (slotType->code() == camel::core::type::TypeCode::Function) {
        // A label names the node: for a function constant that is the graph it stands for and the
        // slots it captures, not the value's text. The value's text is its signature (nothing a
        // program can do observes which graph a function value came from, design principles 5.2),
        // and the two are two entry points, so a label does not borrow the value text.
        camel::core::rtdata::printFunctionIdentity(os, staticSlots[staticIdx], slotType);
        return os.str();
    }
    camel::core::rtdata::printSlot(os, staticSlots[staticIdx], slotType);
    return os.str();
}

PortInfo portInfo(camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef) {
    if (!graph)
        return {};
    const auto captured = graph->captureNames();
    auto argName        = [&](size_t index) -> string {
        const auto *type = graph->funcType();
        return type && index < type->argNamesCount() ? string(type->argNameAt(index)) : "";
    };
    // Which group the port belongs to and its number there is one question, asked of the graph by
    // `camel::runtime::portPlacement` and not spelled again here: the printer and the effect walk
    // read the same ports, and two spellings of the capture numbering is exactly how they came to
    // disagree.
    const std::optional<camel::runtime::PortPlacement> placement =
        camel::runtime::portPlacement(*graph, nodeRef);
    if (!placement) {
        return {};
    }
    switch (placement->group) {
    case camel::graph::PortGroup::Local:
        // The region's own local resource port: not an argument, so no symbol names it, and there
        // is at most one of them -- named for what it is rather than after a slot it does not have.
        return {"", "local", 0};
    case camel::graph::PortGroup::Capture:
        // Captures have their own name table, even when the function has no declared arguments.
        return {
            placement->index < captured.size()
                ? string(camel::core::symbolText(captured[placement->index]))
                : "",
            "capture",
            placement->index};
    case camel::graph::PortGroup::Context:
        return {argName(placement->index), "with", placement->index};
    case camel::graph::PortGroup::Normal:
        break;
    }
    // An ordinary port is named after the slot its parameter holds in the signature, which is the
    // one after **every** `with` slot -- the pack's included, since a pack among the `with`
    // parameters (`with <..ws>`) writes a slot that no port stands for. The declared-`with` *port*
    // count would name the first ordinary parameter after the pack, so the type is asked first.
    const auto *signatureType = graph->funcType();
    const size_t normOffset =
        signatureType != nullptr ? signatureType->withTypesCount()
                                 : camel::runtime::declaredWithPorts(*graph);
    return {argName(normOffset + placement->index), "normal", placement->index};
}

string portLabel(
    camel::runtime::GCGraph *graph, camel::runtime::gc_node_ref_t nodeRef,
    const camel::runtime::GCNode &) {
    const auto info = portInfo(graph, nodeRef);
    return info.name.empty() ? "PORT" : info.name;
}

string graphTooltip(const camel::graph::GraphView &graph) {
    auto *funcType = graph.funcType();
    return funcType ? funcType->toString() : string("<unknown>");
}

string recordTooltip(string_view graphName, const camel::runtime::GCNode &record) {
    return std::format("{}::node#{}", graphName, record.dataIndex);
}

string recordLabel(
    const camel::runtime::Program &program, camel::runtime::GCGraph *graph,
    camel::runtime::gc_node_ref_t nodeRef, const camel::runtime::GCNode &record) {
    switch (graph->view().kindOf(nodeRef)) {
    case camel::graph::NodeKind::Data: {
        const string value = formatStaticDataValue(graph, record);
        return value.empty() ? "DATA" : value;
    }
    case camel::graph::NodeKind::Port:
        return portLabel(graph, nodeRef, record);
    case camel::graph::NodeKind::Bind:
        return record.dataType() ? record.dataType()->toString() : "BIND";
    case camel::graph::NodeKind::Brch:
        return "BRCH";
    case camel::graph::NodeKind::Call:
        return "CALL";
    case camel::graph::NodeKind::Func: {
        auto *callee = program.calleeOf(*graph, nodeRef);
        return callee ? callee->name() : "FUNC";
    }
    case camel::graph::NodeKind::Oper:
        ASSERT(
            graph->nodePayloadBytes(nodeRef).size() >= sizeof(camel::runtime::GCOperBody),
            "GraphViz OPER payload is smaller than its fixed header.");
        // The label is the operator the call names, for every OPER node. A conversion and a copy
        // were kinds of their own once and the picture said CAST and COPY; they are calls of
        // `:op/cast` and `:op/copy` now (plan 2.3, step 1), and their label says so like every
        // other call's does. A picture that kept the old word would name a node kind the graph
        // does not have (`NodeKind::Oper` is the view's answer), and the two would be two answers
        // to one question -- which is the defect the view face exists to remove.
        return std::string(graph->nodeBodyAs<camel::runtime::GCOperBody>(nodeRef)->uri());
    case camel::graph::NodeKind::Gate:
        return "GATE";
    case camel::graph::NodeKind::Each: {
        // The node that runs a body once per round of its iteration space. Its body is a region of
        // the graph like a loop's, drawn as one, and how its rounds join is the payload's: the
        // label carries the join's word in brackets, the way `LOOP while` carries the loop's form.
        const camel::runtime::GCEachBody body = graph->eachBodyOf(nodeRef);
        return std::format("EACH[{}]", camel::runtime::eachJoinName(body.join));
    }
    case camel::graph::NodeKind::Loop: {
        // `LOOP while`: the condition and the body are regions of the graph, drawn as such. The
        // node names its form only (graph model 3.5, the LOOP card).
        return std::format("LOOP {}", camel::core::loopKindName(graph->loopKindOf(nodeRef)));
    }
    }
}

string recordType(camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t nodeRef) {
    const camel::runtime::GCNode *node = graph.node(nodeRef);
    if (node == nullptr) {
        return "NODE";
    }
    switch (graph.view().kindOf(nodeRef)) {
    case camel::graph::NodeKind::Data:
        return "DATA";
    case camel::graph::NodeKind::Port:
        return "PORT";
    case camel::graph::NodeKind::Bind:
        return "BIND";
    case camel::graph::NodeKind::Brch:
        return "BRCH";
    case camel::graph::NodeKind::Call:
        return "CALL";
    case camel::graph::NodeKind::Func:
        return "FUNC";
    case camel::graph::NodeKind::Oper:
        // `OPER` for every operator call, a conversion and a copy included: the kind column states
        // the node's kind, which is `Oper` for all of them (`NodeKind::Oper` through the view), and
        // the operator is in the label. The two deleted kinds' words are not a second spelling of
        // this column.
        return "OPER";
    case camel::graph::NodeKind::Gate:
        return "GATE";
    case camel::graph::NodeKind::Loop:
        return "LOOP";
    case camel::graph::NodeKind::Each:
        return "EACH";
    }
}

} // namespace camel::passes::gir
