// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Custom derivative rules (see rules.h).
 */

#include "rules.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/mm.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_session.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

namespace camel::autodiff {

bool hasRule(const camel::runtime::Program *program, const camel::runtime::GCGraph *graph) {
    return program != nullptr && graph != nullptr && !program->ruleGraphs(*graph).empty();
}

::Function *ruleOf(const ::Function *function, camel::core::context::Context &context) {
    if (function == nullptr || function->graph() == nullptr) {
        return nullptr;
    }
    const camel::core::context::context_ptr_t owner = context.shared_from_this();
    camel::runtime::GraphBuildSession closure(
        owner,
        function,
        camel::core::context::ContextRuntimeFacts(context).programOfRuntimeGraphForFacts(
            *function->graph(),
            function->envTable()));
    auto *graph = function->graph();
    // A rule whose argument is a declaration the tables name is a by-name entry: the graph holds
    // no rule graph itself, and the program the value runs in answers the key
    // (`Program::ruleGraphs`).
    const std::vector<camel::runtime::GCGraph *> rules = closure.program()->ruleGraphs(*graph);
    if (rules.empty() || rules.front() == nullptr) {
        return nullptr;
    }
    // A rule is a function of the value's closure, not a closure of its own: the rule graph is
    // one the value keeps, and the value's tables are the ones its by-name calls resolve in.
    auto *closureType =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    const camel::runtime::EnvTable *table =
        camel::runtime::holderTableOf(*closure.program(), rules.front());
    return ::Function::create(rules.front(), closureType, camel::core::mm::autoSpace(), table);
}

} // namespace camel::autodiff
