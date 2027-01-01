// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Two programs of one context that import one library, and what compiling the second does to the
 * first.
 *
 * Example one: an entry program and a pass library both import `shared_unit`, which holds a
 * top-level value `base`, a top-level value `total` whose body calls `array::sum` (an `#impl`
 * function, so the semantic body of its `sum<int>` instance is a graph of the program), a
 * `helper` and a rule `bump`. The entry program is built and its root's subgraph table read; the
 * pass library is compiled as a program of its own; the entry root's subgraph table is read again
 * and the entry's rule instance is asked for and its program inspected. What the entry program's
 * root holds must not change when another program is compiled, and the semantic bodies (the
 * `#impl` graphs) of its encoded program must be the ones it built with.
 *
 * Example two: two pass libraries `pass_one` and `pass_two` both import `shared_unit`. The first
 * is compiled, its root table and the semantic bodies of its encoded program read; the second is
 * compiled; the first root's table is read again and the first library is encoded once more. The
 * first library's program must hold the same semantic bodies either way.
 *
 * One line per example:
 *
 *   UNITGRAPHS entry before=<n> after=<n> lost=<names|-> gained=<names|-> rule_made=<0|1>
 *              rule_graphs=<n> bodies=<n> why=<reason|->
 *   UNITGRAPHS passes first_before=<n> first_after=<n> lost=<names|-> gained=<names|->
 *              bodies_before=<n> bodies_after=<n>
 */

#include "camel/passes/test/unit_graphs_pair.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/rule_templates.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/core/type.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/parse/parse.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using camel::compile::gir::DraftGraphBuilder;
using camel::compile::gir::graph_ptr_t;
using camel::core::error::Diagnostic;
using camel::core::error::Diagnostics;
using camel::core::module::compilerService;
using camel::core::module::SourceModuleLoader;
using camel::core::module::UserDefinedModule;
using camel::runtime::Program;

constexpr const char *kSharedUnitText = R"cml(import { sum } from array
import { Node, type_of, type_name } from graph

export let base: int = 40
export let total: int = [1, 2, 3]->sum

export func helper(x: int) => int {
    return base + x
}

export func guard(n: Node) => bool {
    return match type_of(n) {
        case null => true
        case t => type_name(t) == 'int'
    }
}

export rule add_ten::<T>(x: T) when guard(x) { x + 0 => x + 10 }
)cml";

constexpr const char *kEntryText = R"cml(import { rewrite } from rewrite
import { base, total, helper, add_ten } from shared_unit

func target(x: int) => int {
    return 0 + helper(x + 0)
}

export func main() => int sync {
    let out = target->rewrite<[add_ten]> !! target
    let seen = out(1) + base + total
    return if seen > 0 then 0 else 1
}
)cml";

constexpr const char *kPassOneText = R"cml(import { is_function } from types
import { base, helper } from shared_unit

export func mark::<F>(f: F) => F! when is_function::<F>() {
    let n = base + helper(1)
    return if n > 0 then f else f
}
)cml";

constexpr const char *kPassTwoText = R"cml(import { is_function } from types
import { base, helper } from shared_unit

export func unmark::<F>(f: F) => F! when is_function::<F>() {
    let n = base + helper(2)
    return if n > 0 then f else f
}
)cml";

struct BuiltProgram {
    std::string problem;
    std::shared_ptr<void> root;
    std::shared_ptr<void> assembly;
};

std::filesystem::path freshDirectory(const char *tag) {
    static std::atomic<int> counter{0};
    const int index = counter.fetch_add(1);
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                std::format("camel-unit-graphs-{}-{}", tag, index);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void writeSource(const std::filesystem::path &dir, const char *name, const char *text) {
    std::ofstream out(dir / name, std::ios::binary | std::ios::trunc);
    out << text;
}

camel::core::context::context_ptr_t
makeContext(const std::filesystem::path &dir, const std::filesystem::path &entryFile) {
    const std::string entryDir = camel::utils::pathToUtf8(dir);
    return camel::core::context::Context::create(
        camel::core::context::EntryConfig{
            .entryDir    = entryDir,
            .entryFile   = camel::utils::pathToUtf8(entryFile),
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        camel::core::error::DiagsConfig{});
}

std::shared_ptr<UserDefinedModule>
loadModule(const camel::core::context::context_ptr_t &ctx, const std::filesystem::path &file) {
    const std::string path = camel::utils::pathToUtf8(file);
    const std::string name = camel::utils::moduleNameOfFile(path);
    auto diagnostics = std::make_shared<Diagnostics>(name, path, ctx->sourceContext());
    diagnostics->setConfig(ctx->diagConfig());
    auto parser = std::make_shared<camel::parse::CamelParser>(diagnostics);
    parser->setSourceContext(ctx->sourceContext());
    std::ifstream source(file);
    if (!source || !parser->parse(source)) {
        return nullptr;
    }
    return std::make_shared<UserDefinedModule>(name, path, ctx, parser);
}

/// The type of a pass over one function `(x: int) => int`: `(f: (x: int) => int) => (x: int) => int!`,
/// the signature the pass applier builds for a Camel pass.
camel::core::type::FunctionType *passSignature() {
    using namespace camel::core::type;
    Type *intType = Type::create(TypeCode::Int64);
    FunctionTypeFactory subjectFactory;
    subjectFactory.addNormArg("x", intType, false);
    subjectFactory.setExitType(intType);
    FunctionType *subject = subjectFactory.build();
    FunctionTypeFactory passFactory;
    passFactory.addNormArg("f", subject, false);
    passFactory.setExitType(TupleType::fallible(subject));
    return passFactory.build();
}

BuiltProgram buildOwnProgram(
    UserDefinedModule &module, const std::string &entry, camel::core::type::FunctionType *expected,
    std::ostream &os) {
    BuiltProgram built;
    const auto status =
        module.compileAsProgram(entry, built.problem, built.root, built.assembly, expected);
    if (status != UserDefinedModule::ProgramStatus::Built || built.root == nullptr ||
        built.assembly == nullptr) {
        std::ostringstream text;
        if (module.diagnostics() != nullptr) {
            module.diagnostics()->dump(text);
        }
        os << std::format(
            "UNITGRAPHS failed=build module={} entry={} status={} problem={}\n{}",
            module.name(),
            entry,
            static_cast<int>(status),
            built.problem,
            text.str());
        built.root.reset();
        built.assembly.reset();
    }
    return built;
}

Program *encodeInto(
    const camel::core::context::context_ptr_t &ctx, UserDefinedModule &module,
    const BuiltProgram &built, bool freshIds) {
    const auto *service = compilerService();
    SourceModuleLoader *loader = service == nullptr ? nullptr : service->loader;
    if (loader == nullptr) {
        throw std::runtime_error("the process has no compiler loader");
    }
    Program *program = ctx->reserveProgram();
    loader->encodeProgram(built.root, module, *program, freshIds, built.assembly);
    camel::core::context::ContextRuntimeFacts(*ctx).pinRuntimeProgram(program);
    return program;
}

std::vector<std::string> tableNames(const graph_ptr_t &root) {
    std::vector<std::string> names;
    if (root != nullptr) {
        for (const graph_ptr_t &graph : root->subGraphs()) {
            if (graph != nullptr) {
                names.push_back(graph->name());
            }
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> namesOnlyIn(
    const std::vector<std::string> &left, const std::vector<std::string> &right) {
    std::vector<std::string> out;
    for (const std::string &name : left) {
        if (std::find(right.begin(), right.end(), name) == right.end()) {
            out.push_back(name);
        }
    }
    return out;
}

std::string joinNames(const std::vector<std::string> &names) {
    if (names.empty()) {
        return "-";
    }
    std::string text;
    for (const std::string &name : names) {
        if (!text.empty()) {
            text += ",";
        }
        text += name;
    }
    return text;
}

std::string thrownText(const Diagnostic &diagnostic) {
    return "threw:" + diagnostic.message;
}

void runEntryAndPass(std::ostream &os) {
    const std::filesystem::path dir = freshDirectory("entry");
    writeSource(dir, "shared_unit.cml", kSharedUnitText);
    writeSource(dir, "unit_entry.cml", kEntryText);
    writeSource(dir, "unit_pass.cml", kPassOneText);
    const std::filesystem::path entryFile = dir / "unit_entry.cml";

    std::string stage = "context";
    try {
        auto context = makeContext(dir, entryFile);
        stage        = "load";
        auto entry = loadModule(context, entryFile);
        if (entry == nullptr) {
            os << "UNITGRAPHS entry failed=parse-entry\n";
            return;
        }
        context->setMainModule(entry);
        stage               = "compile";
        BuiltProgram built = buildOwnProgram(*entry, "main", nullptr, os);
        if (built.root == nullptr) {
            return;
        }
        const graph_ptr_t entryRoot = std::static_pointer_cast<DraftGraphBuilder>(built.root);
        stage                         = "table-before";
        const std::vector<std::string> before = tableNames(entryRoot);

        // The pass library, compiled as a program of its own: it imports the same library.
        stage   = "parse-pass";
        auto pass = loadModule(context, dir / "unit_pass.cml");
        if (pass == nullptr) {
            os << "UNITGRAPHS entry failed=parse-pass\n";
            return;
        }
        stage                  = "build-pass";
        BuiltProgram passBuilt = buildOwnProgram(*pass, "mark", passSignature(), os);
        if (passBuilt.root == nullptr) {
            return;
        }
        stage                                 = "table-after";
        const std::vector<std::string> after = tableNames(entryRoot);

        // The entry program encoded only now, after the pass library was compiled, and its rule
        // instance asked for after that.
        stage                 = "encode-entry";
        Program *entryProgram = encodeInto(context, *entry, built, false);
        const size_t bodies    = entryProgram->implBodies().size();

        stage                                    = "rule-lookup";
        const camel::core::module::Module *sharedUnit = nullptr;
        for (const camel::core::module::Module *dependency : entry->dependencyModules()) {
            if (dependency != nullptr && dependency->name() == "shared_unit") {
                sharedUnit = dependency;
                break;
            }
        }
        bool ruleMade = false;
        size_t ruleGraphs = 0;
        std::string ruleWhy;
        if (sharedUnit == nullptr) {
            ruleWhy = "no-shared-unit";
        } else {
            const std::string sharedKey = context->moduleIdentity(*sharedUnit);
            const uint64_t ruleId =
                camel::compile::gir::declaredRuleId(*context, sharedKey, "add_ten");
            if (ruleId == 0) {
                ruleWhy = "no-rule";
            } else {
                std::vector<camel::core::type::Type *> types{
                    camel::core::type::Type::create(camel::core::type::TypeCode::Int64)};
                try {
                    const size_t index = camel::compile::gir::genericRuleInstance(
                        *context, entryProgram, ruleId, types, {});
                    const auto *instance = camel::compile::gir::genericRuleInstanceAt(
                        *context, entryProgram, ruleId, index);
                    ruleMade = instance != nullptr && instance->made;
                    if (instance != nullptr) {
                        ruleWhy = instance->why;
                        if (instance->program != nullptr) {
                            ruleGraphs = instance->program->graphs().size();
                        }
                    }
                } catch (const Diagnostic &diagnostic) {
                    ruleWhy = thrownText(diagnostic);
                } catch (const std::exception &error) {
                    ruleWhy = std::string("threw:") + error.what();
                }
            }
        }
        os << std::format(
            "UNITGRAPHS entry before={} after={} lost={} gained={} rule_made={} rule_graphs={} "
            "bodies={} why={}\n",
            before.size(),
            after.size(),
            joinNames(namesOnlyIn(before, after)),
            joinNames(namesOnlyIn(after, before)),
            ruleMade ? 1 : 0,
            ruleGraphs,
            bodies,
            ruleWhy.empty() ? std::string("-") : ruleWhy);
    } catch (const Diagnostic &diagnostic) {
        os << "UNITGRAPHS entry failed=at-" << stage << " " << thrownText(diagnostic) << "\n";
    } catch (const std::exception &error) {
        os << "UNITGRAPHS entry failed=at-" << stage << " " << error.what() << "\n";
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void runTwoPasses(std::ostream &os) {
    const std::filesystem::path dir = freshDirectory("passes");
    writeSource(dir, "shared_unit.cml", kSharedUnitText);
    writeSource(dir, "pass_one.cml", kPassOneText);
    writeSource(dir, "pass_two.cml", kPassTwoText);
    const std::filesystem::path firstFile = dir / "pass_one.cml";

    try {
        auto context = makeContext(dir, firstFile);
        auto passOne = loadModule(context, firstFile);
        if (passOne == nullptr) {
            os << "UNITGRAPHS passes failed=parse-first\n";
            return;
        }
        camel::core::type::FunctionType *expected = passSignature();
        BuiltProgram first = buildOwnProgram(*passOne, "mark", expected, os);
        if (first.root == nullptr) {
            return;
        }
        const graph_ptr_t firstRoot = std::static_pointer_cast<DraftGraphBuilder>(first.root);
        const std::vector<std::string> before = tableNames(firstRoot);
        // The first library encoded before the second exists: what its semantic bodies are when
        // nothing else was compiled first.
        const size_t bodiesBefore =
            encodeInto(context, *passOne, first, true)->implBodies().size();

        auto passTwo = loadModule(context, dir / "pass_two.cml");
        if (passTwo == nullptr) {
            os << "UNITGRAPHS passes failed=parse-second\n";
            return;
        }
        BuiltProgram second = buildOwnProgram(*passTwo, "unmark", expected, os);
        if (second.root == nullptr) {
            return;
        }
        const std::vector<std::string> after = tableNames(firstRoot);
        const size_t bodiesAfter =
            encodeInto(context, *passOne, first, true)->implBodies().size();

        os << std::format(
            "UNITGRAPHS passes first_before={} first_after={} lost={} gained={} "
            "bodies_before={} bodies_after={}\n",
            before.size(),
            after.size(),
            joinNames(namesOnlyIn(before, after)),
            joinNames(namesOnlyIn(after, before)),
            bodiesBefore,
            bodiesAfter);
    } catch (const Diagnostic &diagnostic) {
        os << "UNITGRAPHS passes failed=" << thrownText(diagnostic) << "\n";
    } catch (const std::exception &error) {
        os << "UNITGRAPHS passes failed=" << error.what() << "\n";
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

} // namespace

const Function *UnitGraphsPairTestPass::apply(const Program *program, std::ostream &os) {
    runEntryAndPass(os);
    runTwoPasses(os);
    return passResultFunction(program);
}

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    unitGraphsPairKernel, kUnitGraphsPairTestPass,
    camel::execute::makePass<UnitGraphsPairTestPass>());
