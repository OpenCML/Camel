// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "runtime/graph_validate.h"

#include "camel/runtime/draft.h"
#include "camel/runtime/graph_ref_check.h"

#include <format>
#include <stdexcept>

namespace camel::runtime {

void validateGraphForEdit(
    const Program &program, const GCGraph *graph, GraphValidationTier tier, GraphState state) {
    switch (tier) {
    case GraphValidationTier::None:
        return;
    case GraphValidationTier::Values:
        validateRuntimeGraphPayload(program, graph);
        return;
    case GraphValidationTier::Structure:
        validateRuntimeGraphCalls(program, graph, state);
        return;
    case GraphValidationTier::Whole:
        validateRuntimeGraphPortTypes(program, graph, state);
        return;
    }
}

std::vector<std::string> crossReferenceViolations(const GCGraph &graph) {
    return checkGraphCrossReferences(graph);
}

void validateDeliveredDraft(
    const GraphTransaction &transaction, const GCGraph &graph, std::string_view name) {
    verifyDraftDelivery(transaction, graph, name);
}

void validateDraftPortsForEncoding(const GraphDraft &draft, std::string_view name) {
    const size_t slots = draft.nodeSlotCount();
    for (gc_node_ref_t id = 0; id < slots; ++id) {
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || header->kind != GCNodeKind::Oper) {
            continue;
        }
        const std::span<const gc_node_ref_t> ports = draft.normInputsOf(id);
        for (size_t port = 0; port < ports.size(); ++port) {
            const gc_node_ref_t input = ports[port];
            if (input == kInvalidNodeRef || draft.header(input) == nullptr) {
                throw std::runtime_error(
                    std::format(
                        "an ordinary port of operator node {} of graph '{}' reads port {} of a "
                        "node the graph does not have ({})",
                        static_cast<unsigned>(id),
                        name,
                        static_cast<unsigned>(port),
                        static_cast<unsigned>(input)));
            }
        }
    }
}

} // namespace camel::runtime