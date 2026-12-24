// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/passes/test/sequence_use.h"

#include "camel/core/sequence_use.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/facts/facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include <format>
#include <optional>
#include <ostream>

const Function *SequenceUseTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "SEQUENCE_USE no-program\n";
        return passResultFunction(program);
    }
    camel::facts::Store *store = camel::facts::storeHolding(*program->root());
    if (store == nullptr) {
        os << "SEQUENCE_USE no-store\n";
        return passResultFunction(program);
    }
    camel::facts::ProgramScope scope = store->beginProgramScope(*program->root());
    for (const camel::runtime::GCGraph *graph : camel::runtime::collectReachableGraphs(*program)) {
        if (graph == nullptr) {
            continue;
        }
        const std::optional<camel::core::SequenceUse> use = scope.sequenceUseOf(*graph);
        if (!use || *use == camel::core::SequenceUse::None) {
            continue;
        }
        const auto *type = graph->funcType();
        const auto *first =
            type != nullptr && type->normTypesCount() > 0 ? type->normTypeAt(0) : nullptr;
        os << std::format(
            "SEQUENCE_USE {} {} {}\n",
            graph->name(),
            first != nullptr ? first->toString() : std::string("?"),
            camel::core::sequenceUseName(*use));
    }
    return passResultFunction(program);
}

CAMEL_PASS_KERNEL(
    sequenceUseKernel, kSequenceUseTestPass, camel::execute::makePass<SequenceUseTestPass>());