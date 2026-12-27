// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Custom derivative rules (see rules.h).
 */

#include "rules.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/reachable.h"

namespace camel::autodiff {

bool hasRule(const camel::runtime::GCGraph *graph) {
    return graph != nullptr && !graph->ruleGraphs().empty();
}

::Function *ruleOf(const ::Function *function, camel::core::context::Context &context) {
    if (function == nullptr || function->graph() == nullptr) {
        return nullptr;
    }
    const camel::core::context::context_ptr_t owner = context.shared_from_this();
    camel::runtime::GraphDraftGroup closure(
        owner,
        function,
        context.programOfRuntimeGraphForFacts(*function->graph(), function->envTable()));
    auto *graph = function->graph();
    if (graph->ruleGraphs().empty() || graph->ruleGraphs().front() == nullptr) {
        return nullptr;
    }
    // A rule is a function of the value's closure, not a closure of its own: the rule graph is
    // one the value keeps, and the value's tables are the ones its by-name calls resolve in.
    auto *closureType =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    const camel::runtime::EnvTable *table =
        closure.program()->tableForGraph(graph->ruleGraphs().front());
    if (table == nullptr) {
        table = closure.program()->tableForGraph(graph);
    }
    if (table == nullptr && function->envTable() != nullptr &&
        closure.program()->envTables() != nullptr) {
        table = closure.program()->envTables()->table(function->envTable()->moduleKey());
    }
    if (table == nullptr) {
        table =
            camel::runtime::tableReachedByGraph(*closure.program(), graph->ruleGraphs().front());
    }
    if (table == nullptr && graph == closure.program()->root()) {
        table = closure.program()->rootTable();
    }
    return ::Function::create(
        graph->ruleGraphs().front(),
        closureType,
        camel::core::mm::autoSpace(),
        table);
}

} // namespace camel::autodiff
