// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Custom derivative rules (see rules.h).
 */

#include "rules.h"

#include "camel/core/mm.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_session.h"

namespace camel::autodiff {

bool hasRule(const camel::runtime::GCGraph *graph) {
    return graph != nullptr && !graph->ruleGraphs().empty();
}

::Function *ruleOf(const camel::runtime::Program *program, const camel::runtime::GCGraph *graph) {
    if (program == nullptr || graph == nullptr || graph->ruleGraphs().empty()) {
        return nullptr;
    }
    // The first graph the declaration names is the rule (`#vjp(rule)` has one parameter).
    auto *ruleGraph = graph->ruleGraphs().front();
    if (ruleGraph == nullptr) {
        return nullptr;
    }
    // A rule is a function of the program, not a closure: an empty closure layout.
    auto *closure =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    return ::Function::create(program, ruleGraph, closure, camel::core::mm::autoSpace());
}

::Function *ruleOf(const ::Function *function) {
    if (function == nullptr || function->graph() == nullptr || function->program() == nullptr) {
        return nullptr;
    }
    camel::runtime::GraphDraftGroup closure(function->program()->context(), function);
    auto *graph = function->graph();
    if (graph->ruleGraphs().empty() || graph->ruleGraphs().front() == nullptr) {
        return nullptr;
    }
    // A rule is a function of the value's closure, not a closure of its own: the rule graph is
    // one the value keeps, and the value's tables are the ones its by-name calls resolve in.
    auto *closureType =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    return ::Function::create(
        closure.program(),
        graph->ruleGraphs().front(),
        closureType,
        camel::core::mm::autoSpace());
}

} // namespace camel::autodiff
