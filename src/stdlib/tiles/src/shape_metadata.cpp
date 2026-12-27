// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Prove shape-list provenance without evaluating its ordinary host operations.

#include "tiles/internal/shape_metadata.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/resources.h"
#include "tiles/internal/host_side.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/regions.h"

#include <algorithm>

namespace camel::tiles {
namespace {
namespace rt = runtime;
namespace ty = core::type;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;

enum class Provenance { Unknown, Constant, Extents };

template <class Check>
bool everyDirectCall(const rt::ResourceOwner &graphs, const rt::GCGraph &target, Check check) {
    if (&target == rt::ownerRoot(graphs))
        return false;
    bool called = false;
    for (const auto *graph : rt::ownerGraphs(graphs)) {
        const auto references = graph->staticGraphRefs();
        if (std::ranges::find(references, &target) != references.end())
            return false;
        for (auto id : rt::liveNodesOf(*graph)) {
            const auto kind = graph->node(id)->kind;
            if ((kind != Kind::Func && kind != Kind::Bind) || !graphs.callee ||
                graphs.callee(*graph, id) != &target)
                continue;
            if (kind != Kind::Func || !check(*graph, id))
                return false;
            called = true;
        }
    }
    return called;
}

template <class Check>
bool everyArgument(
    const rt::ResourceOwner &graphs, const rt::GCGraph &target, Node port, Check check) {
    const auto ports = target.normPorts();
    const auto found = std::ranges::find(ports, port);
    if (found == ports.end())
        return false;
    const auto position = static_cast<size_t>(found - ports.begin());
    return everyDirectCall(graphs, target, [&](const rt::GCGraph &graph, Node call) {
        const auto arguments = graph.normInputsOf(call);
        return position < arguments.size() && check(graph, arguments[position]);
    });
}

bool integerMap(const rt::ResourceOwner &graphs, const rt::GCGraph &graph, Node result) {
    (void)graphs;
    (void)graph;
    (void)result;
    // No operator declares the shape of a map any more: `map` is the library's function, written in
    // Camel, and the one shape an element call still has is `Isolate` (`ElementShape`,
    // operator_semantics.h). This path had a single object -- a map over a range -- and it is gone,
    // so the answer is no and the caller takes the ordinary device implementation.
    return false;
}

bool hostExtent(const rt::GCGraph &graph, Node value) {
    const auto *node = graph.node(value);
    if (node->dataType() != ty::Type::Int64())
        return false;
    if (graph.view().constantOf(value))
        return true;
    if (node->kind != Kind::Oper)
        return false;
    const auto op      = graph.nodeBodyAs<rt::GCOperBody>(value)->oper;
    const auto *recipe = operatorLowering(op);
    // The length of an array reads its header. Even when the array is on the device
    // its elements never need to cross the boundary to answer this query.
    return core::OperatorTable::instance().lookup(core::uri::StructLenArr) == op ||
           (recipe && recipe->kind == LoweringKind::StaticQuery && recipe->opcode == "numel");
}

class MetadataProof {
  public:
    MetadataProof(
        const rt::ResourceOwner &graphs, const rt::GCGraph &graph, const HostValues *host = nullptr)
        : graphs_(graphs), graph_(graph), host_(host), values_(graph.nodeCount()) {}

    bool list(Node value) {
        const auto *type = graph_.node(value)->dataType();
        if (type->code() != ty::TypeCode::Array)
            return false;
        const auto &array = *static_cast<const ty::ArrayType *>(type);
        if (array.elemTypeCode() != ty::TypeCode::Int64 || array.anyRank() || array.rank() != 1)
            return false;
        if (query(value, "shape"))
            return true;
        if (host_ && host_->source(graph_, value) != ValueSource::Unknown) {
            // The host has this list before the segment runs: constants, shape facts and
            // host-effect results combined by host computations (`host_side.cpp`).
            if (graph_.node(value)->kind == Kind::Oper)
                nodes.push_back(value);
            return true;
        }
        const auto payload = transforms::fillPayloadOf(graph_, value);
        if (!payload || payload->fillKind != rt::GCFillKind::Array ||
            payload->slots.size() != payload->values.size() ||
            !graph_.view().constantOf(payload->tmpl) || payload->values.empty())
            return false;
        if (combine(payload->values) != Provenance::Extents)
            return false;
        nodes.push_back(value);
        return true;
    }

    bool guard(Node node) {
        return graph_.node(node)->dataType() == ty::Type::Bool() &&
               scalar(node) == Provenance::Extents;
    }

    bool extentScalar(Node node) { return scalar(node) == Provenance::Extents; }

    std::vector<Node> nodes;

  private:
    bool query(Node node, std::string_view name) const {
        if (graph_.node(node)->kind != Kind::Oper)
            return false;
        const auto *recipe = operatorLowering(graph_.nodeBodyAs<rt::GCOperBody>(node)->oper);
        return recipe && recipe->kind == LoweringKind::StaticQuery && recipe->opcode == name;
    }

    Provenance combine(std::span<const Node> inputs) {
        auto result = Provenance::Constant;
        for (auto input : inputs) {
            const auto kind = scalar(input);
            if (kind == Provenance::Unknown)
                return kind;
            if (kind == Provenance::Extents)
                result = kind;
        }
        return result;
    }

    Provenance scalar(Node node) {
        auto &entry = values_.at(node);
        if (!entry) {
            entry = Provenance::Unknown;
            entry = classify(node);
            if (*entry != Provenance::Unknown && graph_.node(node)->kind == Kind::Oper)
                nodes.push_back(node);
        }
        return *entry;
    }

    Provenance classify(Node node) {
        const auto *header = graph_.node(node);
        if (header->dataType() != ty::Type::Int64() && header->dataType() != ty::Type::Bool())
            return Provenance::Unknown;
        if (host_) {
            switch (host_->source(graph_, node)) {
            case ValueSource::Host:
                return Provenance::Extents;
            case ValueSource::Constant:
                return Provenance::Constant;
            default:
                break;
            }
        }
        if (graph_.view().constantOf(node) ||
            (header->kind == Kind::Port &&
             everyArgument(graphs_, graph_, node, [](const rt::GCGraph &caller, Node value) {
                 return caller.view().constantOf(value).has_value();
             })))
            return Provenance::Constant;
        if (header->kind == Kind::Pick)
            return combine(graph_.normInputsOf(node));
        if (header->kind != Kind::Oper)
            return Provenance::Unknown;
        if (hostExtent(graph_, node))
            return Provenance::Extents;
        if (const auto indexed = staticIndexSource(graph_, node))
            return query(*indexed, "shape") ? Provenance::Extents : Provenance::Constant;
        const auto oper = graph_.nodeBodyAs<rt::GCOperBody>(node)->oper;
        const auto args = rt::kernelArgumentsOf(graph_, node);
        if (!touchesNothing(oper) || !args.with.empty() || args.norm.empty())
            return Provenance::Unknown;
        // The host still evaluates the original operator, including any fault. Its proof needs
        // only the declared resource footprint and the origin of every integer input.
        return combine(args.norm);
    }

    const rt::ResourceOwner &graphs_;
    const rt::GCGraph &graph_;
    const HostValues *host_;
    std::vector<std::optional<Provenance>> values_;
};

} // namespace

bool extentListPort(const rt::ResourceOwner &graphs, const rt::GCGraph &graph, Node port) {
    if (graph.node(port)->kind != Kind::Port)
        return false;
    return everyArgument(graphs, graph, port, [](const rt::GCGraph &caller, Node value) {
        if (caller.node(value)->kind != Kind::Oper)
            return false;
        const auto *recipe = operatorLowering(caller.nodeBodyAs<rt::GCOperBody>(value)->oper);
        return recipe && recipe->kind == LoweringKind::StaticQuery && recipe->opcode == "shape";
    });
}

std::optional<Node> planRange(const rt::ResourceOwner &graphs, const rt::GCGraph &graph) {
    const auto output = graph.outputNodeRef();
    if (output == rt::kInvalidNodeRef || graph.node(output)->kind != Kind::Oper)
        return std::nullopt;
    Node range         = output;
    const auto isRange = [&](Node node) {
        return graph.node(node)->kind == Kind::Oper &&
               core::OperatorTable::instance().subscriptFormOf(
                   graph.nodeBodyAs<rt::GCOperBody>(node)->oper) ==
                   camel::ops::SubscriptForm::Range;
    };
    if (!isRange(range)) {
        const auto input = graph.normInputsOf(output);
        if (input.size() != 1 || !isRange(input.front()) || !integerMap(graphs, graph, output))
            return std::nullopt;
        range            = input.front();
        const auto users = graph.view().successors(range, camel::graph::EdgeKind::Data);
        if (users.size() != 1 || users.front() != output)
            return std::nullopt;
    }
    for (auto id : rt::liveNodesOf(graph)) {
        const auto kind = graph.node(id)->kind;
        if (id != range && id != output && kind != Kind::Bind && kind != Kind::Port &&
            kind != Kind::Data)
            return std::nullopt;
    }
    const auto ports  = graph.normPorts();
    const auto inputs = graph.normInputsOf(range);
    if (inputs.empty() || !graph.withPorts().empty() || !graph.closureNodes().empty())
        return std::nullopt;
    for (auto input : inputs) {
        if (!graph.view().constantOf(input) && std::ranges::find(ports, input) == ports.end())
            return std::nullopt;
    }
    // The result of the helper must be an integer-list plan argument at every call.
    // An escaping helper, an observed index array or a boundary read from array data
    // requires the ordinary device implementation.
    const bool metadata =
        everyDirectCall(graphs, graph, [&](const rt::GCGraph &caller, Node call) {
            const auto args = caller.normInputsOf(call);
            if (args.size() != ports.size() || call == caller.outputNodeRef() ||
                call == caller.returnNodeRef() || call == caller.exitNodeRef() ||
                !std::ranges::all_of(args, [&](Node arg) { return hostExtent(caller, arg); }))
                return false;
            const auto users = caller.view().successors(call, camel::graph::EdgeKind::Data);
            return !users.empty() && std::ranges::all_of(users, [&](Node consumer) {
                return integerListPlanInput(caller, consumer) == call;
            });
        });
    return metadata ? std::optional<Node>{range} : std::nullopt;
}

void appendShapeGuards(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, std::vector<Node> &metadata,
    const HostValues *host) {
    MetadataProof proof(graphs, graph, host);
    std::vector<bool> guards(graph.nodeCount());
    const auto live = rt::liveNodesOf(graph);
    bool any        = false;
    for (auto id : live) {
        if (graph.node(id)->kind != Kind::Pick)
            continue;
        const auto args = graph.normInputsOf(id);
        if (!args.empty() && proof.guard(args.front())) {
            guards[id] = true;
            any        = true;
        }
    }
    if (!any)
        return;
    // Follow a rank expression towards all of its consumers. It may only guide a branch
    // or an already-proven plan argument. A rank also returned as program data stays data.
    std::vector<std::optional<bool>> controls(graph.nodeCount());
    const auto controlsOnly = [&](const auto &self, Node value) -> bool {
        auto &answer = controls[value];
        if (answer)
            return *answer;
        answer = false;
        if (value == graph.outputNodeRef() || value == graph.returnNodeRef() ||
            value == graph.exitNodeRef())
            return false;
        const auto users = graph.view().successors(value, camel::graph::EdgeKind::Data);
        if (users.empty())
            return false;
        for (auto user : users) {
            if (std::ranges::find(metadata, user) != metadata.end())
                continue;
            const auto args = graph.normInputsOf(user);
            if (guards[user] && !args.empty() && args.front() == value &&
                std::ranges::count(args, value) == 1)
                continue;
            if (!proof.extentScalar(user) || !self(self, user))
                return false;
        }
        return *(answer = true);
    };
    for (auto id : live) {
        const auto *node = graph.node(id);
        if (node->kind != Kind::Oper)
            continue;
        if (proof.extentScalar(id) && controlsOnly(controlsOnly, id)) {
            metadata.push_back(id);
            continue;
        }
        if (node->dataType() != ty::Type::Never() || graph.nodeRegion(id) == 0)
            continue;
        const auto op     = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
        const auto inputs = rt::kernelArgumentsOf(graph, id);
        if (!touchesNothing(op) || !inputs.with.empty() || inputs.norm.empty() ||
            !std::ranges::all_of(inputs.norm, [&](Node n) {
                return graph.view().constantOf(n).has_value();
            }))
            continue;
        // The original fault stays in its own arm. Every enclosing decision must be a shape
        // guard; a data-dependent branch cannot have its faults evaluated on the host this way.
        auto region = graph.nodeRegion(id);
        while (region != 0) {
            const auto r = graph.view().region(region);
            if (r.kind != camel::graph::RegionKind::Arm || !guards[r.owner])
                break;
            region = r.parent;
        }
        if (region == 0)
            metadata.push_back(id);
    }
}

std::optional<std::vector<Node>> shapeMetadataNodes(
    const rt::ResourceOwner &graphs, const rt::GCGraph &graph, Node node, const HostValues *host) {
    MetadataProof proof(graphs, graph, host);
    if (!proof.list(node))
        return std::nullopt;
    return std::move(proof.nodes);
}

} // namespace camel::tiles
