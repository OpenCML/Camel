// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Prove shape-list provenance without evaluating its ordinary host operations.

#include "tiles/internal/shape_metadata.h"

#include "camel/core/type/composite/array.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/program.h"
#include "src/stdlib/transforms/node_operator.h"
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

bool passedLiteralAtEveryCall(const rt::Program &program, const rt::GCGraph &target, Node port) {
    const auto ports = target.normPorts();
    const auto found = std::ranges::find(ports, port);
    if (found == ports.end() || &target == program.root())
        return false;
    const auto position = static_cast<size_t>(found - ports.begin());
    bool called         = false;
    for (const auto *graph : program.graphs()) {
        const auto staticReferences = program.staticGraphRefs(*graph);
        if (std::ranges::find(staticReferences, &target) != staticReferences.end())
            return false;
        for (auto id : rt::liveNodesOf(*graph)) {
            if (graph->node(id)->kind != Kind::Func || program.calleeOf(*graph, id) != &target)
                continue;
            const auto arguments = graph->normInputsOf(id);
            if (position >= arguments.size() || !graph->view().constantOf(arguments[position]))
                return false;
            called = true;
        }
    }
    return called;
}

class MetadataProof {
  public:
    MetadataProof(const rt::Program &program, const rt::GCGraph &graph)
        : program_(program), graph_(graph), values_(graph.nodeCount()) {}

    bool list(Node value) {
        const auto *type = graph_.node(value)->dataType();
        if (type->code() != ty::TypeCode::Array)
            return false;
        const auto &array = *static_cast<const ty::ArrayType *>(type);
        if (array.elemTypeCode() != ty::TypeCode::Int64 || array.anyRank() || array.rank() != 1)
            return false;
        if (query(value, "shape"))
            return true;
        const auto payload = transforms::fillPayloadOf(graph_, value);
        const auto inputs  = graph_.normInputsOf(value);
        if (!payload || payload->fillKind != rt::GCFillKind::Array || inputs.size() != 1 ||
            payload->slots.size() != payload->values.size() ||
            !graph_.view().constantOf(inputs.front()) || payload->values.empty())
            return false;
        if (combine(payload->values) != Provenance::Extents)
            return false;
        nodes.push_back(value);
        return true;
    }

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
        if (header->dataType() != ty::Type::Int64())
            return Provenance::Unknown;
        if (graph_.view().constantOf(node) ||
            (header->kind == Kind::Port && passedLiteralAtEveryCall(program_, graph_, node)))
            return Provenance::Constant;
        if (header->kind != Kind::Oper)
            return Provenance::Unknown;
        if (query(node, "numel"))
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

    const rt::Program &program_;
    const rt::GCGraph &graph_;
    std::vector<std::optional<Provenance>> values_;
};

} // namespace

std::optional<std::vector<Node>>
shapeMetadataNodes(const rt::Program &program, const rt::GCGraph &graph, Node node) {
    MetadataProof proof(program, graph);
    if (!proof.list(node))
        return std::nullopt;
    return std::move(proof.nodes);
}

} // namespace camel::tiles
