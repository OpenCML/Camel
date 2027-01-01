// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A rule module compiled as two programs of one context: the rule instance of the first program,
 * its table, and the first program itself are released before the rule is applied in the second.
 *
 * The module declares one function `helper`, one rule `bump`, and an entry `main` that applies
 * `bump` to `target` through the rewrite engine. `test:ruletwoprograms` compiles the module once,
 * encodes it as two programs, pins both, asks the first program for a `bump` instance, then unpins
 * the first program and collects. It asks the second program for its `bump` instance after the
 * collection and checks that the instance's module table is a set of its own program, rebuilt
 * from the second program's table, not the first program's; it hands the second program's `main`
 * on, so the case prints
 * "RULEPROGRAMS programs=2 first-alive=<0|1> first-table-alive=<0|1> second-own=<0|1>
 * first-used=<0|1> second-made=<0|1>" and the rule's answer "answer= 9" (the unrewritten
 * `target(1)` would be 8).
 */

#include "camel/passes/test/rule_two_programs.h"

#include "camel/compile/gir/rule_templates.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/core/type.h"
#include "camel/execute/pass/registration.h"
#include "camel/parse/parse.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"

#include <cstdint>
#include <format>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using camel::core::error::Diagnostics;
using camel::core::module::CompilerService;
using camel::core::module::SourceModuleLoader;
using camel::core::module::UserDefinedModule;
using camel::runtime::EnvEntry;
using camel::runtime::EnvTable;
using camel::runtime::GCGraph;
using camel::runtime::Program;

constexpr const char *kModuleName = "ruletwoprograms";

constexpr const char *kModuleText = R"cml(import { rewrite } from rewrite
import { println } from io

export func helper(x: int) => int {
    return x + 7
}

export func call_unary(f: (x: int) => int, x: int) => int {
    return f(x)
}

export rule bump(h: (y: int) => int, x: int) { h(x + 0) => static h(x + 1) }

func target(x: int) => int {
    return 0 + helper(x + 0)
}

export func main() => void sync {
    let base = call_unary(helper, 0)
    println('base=', base)
    let p = target
    let rules = [bump]
    let out = p->rewrite<rules> !! p
    println('answer=', out(1))
}
)cml";

std::unordered_set<const GCGraph *> graphsOf(const Program &program) {
    std::unordered_set<const GCGraph *> graphs;
    for (const GCGraph *graph : program.graphs()) {
        if (graph != nullptr) {
            graphs.insert(graph);
        }
    }
    return graphs;
}

} // namespace

const Function *RuleTwoProgramsTestPass::apply(const Program *program, std::ostream &os) {
    const std::string name(kModuleName);
    auto diagnostics =
        std::make_shared<Diagnostics>(name, std::string("<in-memory>"), context_->sourceContext());
    diagnostics->setConfig(context_->diagConfig());
    auto parser = std::make_shared<camel::parse::CamelParser>(diagnostics);
    parser->setSourceContext(context_->sourceContext());
    std::istringstream source(kModuleText);
    if (!parser->parse(source)) {
        os << "RULEPROGRAMS failed=parse\n";
        return passResultFunction(program);
    }
    auto module =
        std::make_shared<UserDefinedModule>(name, std::string(), context_, parser);
    std::string problem;
    std::shared_ptr<void> root;
    std::shared_ptr<void> programAssembly;
    const auto status =
        module->compileAsProgram("main", problem, root, programAssembly, nullptr);
    if (status != UserDefinedModule::ProgramStatus::Built || !root) {
        std::ostringstream text;
        if (module->diagnostics() != nullptr) {
            module->diagnostics()->dump(text);
        }
        os << std::format(
            "RULEPROGRAMS failed=build status={} problem={}\n{}",
            static_cast<int>(status),
            problem,
            text.str());
        return passResultFunction(program);
    }
    const CompilerService *service = camel::core::module::compilerService();
    SourceModuleLoader *loader = service == nullptr ? nullptr : service->loader;
    if (loader == nullptr) {
        os << "RULEPROGRAMS failed=loader\n";
        return passResultFunction(program);
    }

    Program *first = context_->reserveProgram();
    loader->encodeProgram(root, *module, *first, true, programAssembly);
    camel::core::context::ContextRuntimeFacts(*context_).pinRuntimeProgram(first);
    Program *second = context_->reserveProgram();
    loader->encodeProgram(root, *module, *second, true, programAssembly);
    for (GCGraph *graph : second->graphs()) {
        if (graph != nullptr) {
            graph->recordMadeByPass();
        }
    }
    camel::runtime::ProgramGraphHold(*second).recordMadeCommit();
    camel::core::context::ContextRuntimeFacts(*context_).pinRuntimeProgram(second);
    // The two programs are this pass's reservations: settle them so that the second, the one the
    // pass hands on, is the reservation the pipeline keeps and the first can be released below.
    context_->settleRuntimeGraphs(second);

    const std::string moduleKey = context_->moduleIdentity(*module);
    const uint64_t ruleId        = camel::compile::gir::declaredRuleId(*context_, moduleKey, "bump");
    const std::vector<camel::core::type::Type *> types;
    const EnvTable *firstTable =
        first->envTables() != nullptr ? first->envTables()->table(moduleKey) : nullptr;
    if (ruleId == 0 || firstTable == nullptr || second->envTables() == nullptr) {
        os << std::format(
            "RULEPROGRAMS failed=setup rule={} table={}\n",
            ruleId,
            firstTable != nullptr ? 1 : 0);
        return passResultFunction(program);
    }

    // The first program's rule instance: its program, its table and the instance itself stay with
    // the context, while the using program and its own table are released below.
    const size_t firstIndex =
        camel::compile::gir::genericRuleInstance(*context_, first, ruleId, types, {});
    const auto *firstInstance =
        camel::compile::gir::genericRuleInstanceAt(*context_, first, ruleId, firstIndex);
    if (firstInstance == nullptr || !firstInstance->made) {
        os << "RULEPROGRAMS failed=first-instance\n";
        return passResultFunction(program);
    }

    const std::unordered_set<const GCGraph *> firstGraphs = graphsOf(*first);
    const std::unordered_set<const GCGraph *> secondGraphs = graphsOf(*second);

    camel::core::context::ContextRuntimeFacts(*context_).unpinRuntimeProgram(first);
    context_->collectRuntimeGraphs();
    const bool firstAlive =
        camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(first));
    const bool firstTableAlive = camel::core::mm::graphSpace().isAllocated(
        const_cast<EnvTable *>(firstTable));

    const size_t secondIndex =
        camel::compile::gir::genericRuleInstance(*context_, second, ruleId, types, {});
    const auto *secondInstance =
        camel::compile::gir::genericRuleInstanceAt(*context_, second, ruleId, secondIndex);
    bool secondOwn = false;
    bool firstUsed = false;
    const EnvTable *secondInstanceTable =
        secondInstance != nullptr && secondInstance->program != nullptr &&
                secondInstance->program->envTables() != nullptr
            ? secondInstance->program->envTables()->table(moduleKey)
            : nullptr;
    if (secondInstance != nullptr && secondInstance->made && secondInstance->program != nullptr &&
        secondInstance->program->envTables() != nullptr) {
        // The module table an instance's graphs read is a copy made for the instance's own
        // program from the second program's table for that module, not the first program's table.
        // (A program of its own carries its tables as a rebuilt set, so the tables are compared
        // by identity and the program that attached their set, not by address.)
        secondOwn = secondInstanceTable != nullptr &&
                    secondInstanceTable != firstTable &&
                    camel::core::context::ContextRuntimeFacts(*context_).programOfEnvTable(secondInstanceTable) == secondInstance->program;
        firstUsed = secondInstanceTable == firstTable;
        for (const EnvTable *table : secondInstance->program->envTables()->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const EnvEntry &entry : table->entries()) {
                if (entry.graph == nullptr) {
                    continue;
                }
                secondOwn = secondOwn || secondGraphs.contains(entry.graph);
                firstUsed = firstUsed || firstGraphs.contains(entry.graph);
            }
        }
    }
    os << "RULEPROGRAMS programs=2 first-alive=" << (firstAlive ? 1 : 0)
       << " first-table-alive=" << (firstTableAlive ? 1 : 0)
       << " second-own=" << (secondOwn ? 1 : 0) << " first-used=" << (firstUsed ? 1 : 0)
       << " second-made=" << (secondInstance != nullptr && secondInstance->made ? 1 : 0) << "\n";
    if (!secondOwn || firstUsed || secondInstance == nullptr || !secondInstance->made) {
        return passResultFunction(program);
    }
    // The second program's entry is handed on: the pipeline runs the rule in this program, whose
    // tables and instances are its own.
    camel::core::context::ContextRuntimeFacts(*context_).noteFactsRuntimeProgram(second);
    return passResultFunction(second);
}

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    ruleTwoProgramsKernel, kRuleTwoProgramsTestPass,
    camel::execute::makePass<RuleTwoProgramsTestPass>());
