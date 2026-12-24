// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/graph_txn.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/internal.h"

namespace camel::runtime {

std::unique_ptr<GraphTransaction>
GraphTransaction::open(GraphId id, camel::core::type::FunctionType *funcType) {
    auto graph = std::make_unique<GraphDraft>();
    graph->setFuncType(funcType);
    graph->setId(id);
    // A rewrite's draft holds one count for each counted value its static slots hold
    // (`GraphDraft::holdsStaticSlotCounts`); the compiler's draft, which creates its graphs
    // through `createCompileGraph`, holds none.
    graph->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(graph)));
}

std::unique_ptr<GraphTransaction>
GraphTransaction::decode(const Program &program, const GCGraph *graph) {
    auto draft = GraphDraft::decode(program, graph);
    draft->holdStaticSlotCounts(true);
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(std::move(draft)));
}

std::unique_ptr<GraphTransaction> GraphTransaction::borrow(GraphDraft &draft) {
    return std::unique_ptr<GraphTransaction>(new GraphTransaction(draft));
}

} // namespace camel::runtime