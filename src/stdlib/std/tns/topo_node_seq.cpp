// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "topo_node_seq.h"

#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/type.h"

#include <format>
#include <iomanip>
#include <sstream>

using namespace std;
using namespace camel::core::context;
using namespace camel::runtime;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;
using camel::runtime::GCOperBody;

namespace {

const GCNode *requireNode(GCGraph *graph, gc_node_ref_t nodeRef) {
    const auto *node = graph ? graph->node(nodeRef) : nullptr;
    ASSERT(node != nullptr, "Topo dump resolved to a null runtime node.");
    return node;
}

} // namespace

TopoNodeSeqDumpPass::TopoNodeSeqDumpPass(const context_ptr_t &ctx) : GraphTranslatePass(ctx) {}

string TopoNodeSeqDumpPass::pointerToIdent(const void *ptr, const char *prefix) {
    return getPtrRepr(prefix, reinterpret_cast<uintptr_t>(ptr), showRawPtr);
}

string TopoNodeSeqDumpPass::getPtrRepr(const string &prefix, uintptr_t ptrVal, bool showRawPtr) {
    string prefixStr(prefix);
    if (!showRawPtr) {
        auto &mapForPrefix = ptrsMap_[prefixStr];
        if (mapForPrefix.find(ptrVal) == mapForPrefix.end()) {
            mapForPrefix[ptrVal] = ptrCnt_[prefixStr]++;
        }
        ptrVal = mapForPrefix[ptrVal];
    }

    int hexDigits  = 1;
    uintptr_t temp = ptrVal;
    while (temp >>= 4) {
        ++hexDigits;
    }

    int width = ((hexDigits + 1) / 2) * 2;

    stringstream ss;
    ss << prefix << hex << uppercase << setw(width) << setfill('0') << ptrVal << dec << nouppercase;
    return ss.str();
}

const Function *
TopoNodeSeqDumpPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    GCGraph *graph = program->root();
    ASSERT(graph != nullptr, "Topo dump requires a non-null runtime root graph.");

    ostringstream oss;

    for (GCGraph *runtimeGraph : reachableGraphs(*program, graph)) {
        auto formatNodeIdent = [&](gc_node_ref_t nodeRef) {
            return pointerToIdent(requireNode(runtimeGraph, nodeRef));
        };
        auto formatInputs = [&](std::span<const gc_node_ref_t> inputs) {
            string text;
            for (gc_node_ref_t inputRef : inputs) {
                if (!text.empty()) {
                    text += ", ";
                }
                text += formatNodeIdent(inputRef);
            }
            return text;
        };
        // What a node reads, written the one way this dump writes it: the normal inputs, then the
        // with inputs. No kind carries a different spelling of the two lists, so the spelling is
        // here and the kinds differ only in the word before it.
        auto appendInputs = [&](string &res, const NodeView &node) {
            if (!node.normInputs.empty()) {
                res += format(", nargs=[{}]", formatInputs(node.normInputs));
            }
            if (!node.withInputs.empty()) {
                res += format(", wargs=[{}]", formatInputs(node.withInputs));
            }
        };
        auto describeRuntimeNode = [&](const NodeView &nodeView) -> string {
            const GCNode &node = *runtimeGraph->node(nodeView.ref);
            // The dispatch is the view's. The fallback line below prints the record's own kind
            // number, which a view kind's number is not, so the record still answers that one
            // question -- a removed place prints 255 there exactly as it did.
            switch (nodeView.kind) {
            case camel::graph::NodeKind::Func: {
                auto *callee = program->calleeOf(
                    program->enclosingTable(*runtimeGraph),
                    *runtimeGraph,
                    nodeView.ref);
                string name  = callee ? callee->name() : "<null>";
                string res   = format("CALL: {} slot={}", name, node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Call: {
                string res = format("CALL: <indirect> slot={}", node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Oper: {
                const auto *body = runtimeGraph->nodeBodyAs<GCOperBody>(nodeView.ref);
                string res = format("CALL: <{}> slot={}", std::string(body->uri()), node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Pick: {
                return format(
                    "PICK: {} slot={}",
                    nodeView.normInputs.empty() ? "<missing-cond>"
                                                : formatNodeIdent(nodeView.normInputs.front()),
                    node.dataIndex);
            }
            case camel::graph::NodeKind::Bind: {
                string res = "BIND:";
                if (!nodeView.withInputs.empty()) {
                    res += format(" captures=[{}]", formatInputs(nodeView.withInputs));
                }
                return res;
            }
            case camel::graph::NodeKind::Each: {
                // An EACH names no graph either: its body is a region (3.10) like a loop's, and so
                // is the condition a comprehension's `if` becomes. What is printed is the payload
                // -- how the rounds join and what the iteration space is -- and where the value
                // goes.
                const camel::runtime::GCEachBody each = runtimeGraph->eachBodyOf(nodeView.ref);
                string res                            = format(
                    "EACH: {} space={} slot={}",
                    camel::runtime::eachJoinName(each.join),
                    each.spaceForm == 1 ? "range" : "array",
                    node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Loop: {
                // A loop names no graph: the condition and the body are regions (3.10), so what is
                // printed is the form and where the node's value goes.
                string res = format(
                    "LOOP: {} slot={}",
                    camel::core::loopKindName(runtimeGraph->loopKindOf(nodeView.ref)),
                    node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Join: {
                // A join owns its segment regions and names no graph; what it hands out is the
                // recipe the consumption a pull opens runs.
                string res = format("JOIN: slot={}", node.dataIndex);
                appendInputs(res, nodeView);
                return res;
            }
            case camel::graph::NodeKind::Data:
            case camel::graph::NodeKind::Port:
            case camel::graph::NodeKind::Gate:
                return format("NODE: kind={} slot={}", static_cast<int>(node.kind), node.dataIndex);
            }
        };

        oss << "FUNC: " << runtimeGraph->name();
        for (gc_node_ref_t portRef : runtimeGraph->normPorts()) {
            oss << ", " << pointerToIdent(requireNode(runtimeGraph, portRef));
        }
        for (gc_node_ref_t portRef : runtimeGraph->withPorts()) {
            oss << ", " << pointerToIdent(requireNode(runtimeGraph, portRef));
        }
        for (gc_node_ref_t closureRef : runtimeGraph->closureNodes()) {
            oss << ", " << pointerToIdent(requireNode(runtimeGraph, closureRef));
        }
        oss << "\n";

        forEachNodeInExecutionOrder(*runtimeGraph, [&](const NodeView &nodeView) {
            oss << "    [" << pointerToIdent(runtimeGraph->node(nodeView.ref)) << "] "
                << describeRuntimeNode(nodeView) << "\n";
        });

        const auto *returnNode = runtimeGraph->returnNode();
        if (returnNode != nullptr) {
            oss << "RETN: " << pointerToIdent(returnNode) << "\n\n";
        } else if (const auto *exitNode = runtimeGraph->exitNode(); exitNode != nullptr) {
            oss << "RETN: " << pointerToIdent(exitNode) << "\n\n";
        } else {
            oss << "RETN: <none>\n\n";
        }
    }

    oss << format("CALL: {}", graph->name()) << "\n";
    os << oss.str();
    return passResultFunction(program);
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(topoNodeSeqKernel, "std:topo_node_seq", makePass<TopoNodeSeqDumpPass>());