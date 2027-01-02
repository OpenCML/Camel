// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The environment tables of one program, built from the unit manifests the builder already holds
// and the graphs the program installed. The tables describe; they add no graph, node or binding.

#include "builder.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/graph/draft_view.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/runtime/rule_templates.h"
#include "runtime/graph_validate.h"

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::gir {

using camel::runtime::materializeDeferredRuleInstances;

namespace {

[[noreturn]] void fail(const std::string &what) {
    throw std::logic_error("environment table: " + what);
}

camel::runtime::GCGraph *graphOf(const camel::runtime::Program &program, std::uint32_t programId) {
    return program.graph(static_cast<camel::runtime::GraphId>(programId));
}

/// The module a by-name entry key names: the first length-prefixed field of the encoded key.
std::string moduleOfEntryKey(std::string_view encoded) {
    const std::size_t colon = encoded.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return {};
    }
    std::size_t length = 0;
    for (std::size_t i = 0; i < colon; ++i) {
        const char digit = encoded[i];
        if (digit < '0' || digit > '9') {
            return {};
        }
        length = length * 10 + static_cast<std::size_t>(digit - '0');
    }
    if (colon + 1 + length > encoded.size()) {
        return {};
    }
    return std::string(encoded.substr(colon + 1, length));
}

std::string functionName(std::string_view module, std::string_view qualifiedName) {
    return "function '" + std::string(qualifiedName) + "' of module '" + std::string(module) + "'";
}

std::string instanceName(const Builder::UnitManifest::InstanceRow &row) {
    return "instance '" + row.instanceName + "' of template '" + row.templateQualifiedName +
           "' in module '" + row.module + "'";
}

} // namespace

std::vector<Builder::FunctionRowIdentity>
Builder::functionRowIdentities(const ModuleUnit &unit) const {
    std::vector<FunctionRowIdentity> rows;
    if (unit.module == nullptr) {
        return rows;
    }
    std::unordered_map<std::string, std::uint32_t> overloadCounts;
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph == nullptr || declaration->isVar ||
            declaration->names.empty()) {
            continue;
        }
        const std::string name = declaration->names.front();
        if (name.empty() || !camel::runtime::isValid(declaration->graph->graphId())) {
            continue;
        }
        const FunctionType *type           = declaration->graph->funcType();
        const std::string settledSignature = type != nullptr ? type->toString() : std::string();
        FunctionRowIdentity row;
        row.declaration   = declaration.get();
        row.qualifiedName = unit.module->qualifiedName(Reference(name));
        row.signature     = settledSignature;
        // The key names the function by its declared signature: the one the declaration writes,
        // before the body settles resources, so a name is the same whether the body was built
        // here or is left to a cache hit (model.cn.md 27).
        row.declaredSignature = !declaration->declaredSignature.empty()
                                    ? declaration->declaredSignature
                                    : settledSignature;
        // The ordinal among this module's functions of the same name and declared signature:
        // same-signature overloads told apart only by `when` are 0, 1, ... in source order.
        row.overload =
            std::to_string(overloadCounts[row.qualifiedName + '\0' + row.declaredSignature]++);
        rows.push_back(std::move(row));
    }
    return rows;
}

camel::runtime::EnvEntryKey
Builder::functionEntryKey(std::string_view moduleKey, const FunctionRowIdentity &row) {
    camel::runtime::EnvEntryKey key;
    key.module        = std::string(moduleKey);
    key.qualifiedName = row.qualifiedName;
    key.signature     = row.declaredSignature;
    key.overload      = row.overload;
    key.kind          = camel::runtime::EnvEntryKind::Plain;
    return key;
}

std::vector<std::pair<std::string, DraftGraphBuilder *>>
Builder::environmentRows(bool tableEntriesOnly, const ProgramAssembly &assembly, bool allUnits) {
    std::vector<std::pair<std::string, DraftGraphBuilder *>> rows;
    if (program_ == nullptr) {
        return rows;
    }
    // A key this walk names but the manifest has no row for -- an instance whose owner is not a
    // unit of this program -- is a call no table can resolve, so it stays by value and the graph
    // keeps the graph id it was built with.
    ProgramManifest manifest;
    if (tableEntriesOnly) {
        manifest = programManifest(assembly, allUnits);
    }
    const auto identityOf = [&](const camel::core::module::Module *module,
                                std::string_view fallback) -> std::string {
        return module != nullptr && context_ != nullptr ? context_->moduleIdentity(*module)
                                                        : std::string(fallback);
    };
    for (const ModuleUnit *unit : program_->unitOrder_) {
        if (unit == nullptr || unit->module == nullptr) {
            continue;
        }
        const std::string moduleKey = identityOf(unit->module.get(), unit->module->name());
        for (const FunctionRowIdentity &row : functionRowIdentities(*unit)) {
            rows.emplace_back(
                camel::runtime::envEntryKey(functionEntryKey(moduleKey, row)),
                row.declaration->graph.get());
        }
    }
    for (const auto &record : program_->genericInstances_) {
        if (record.graph == nullptr || !camel::runtime::isValid(record.graph->graphId())) {
            continue;
        }
        std::string module;
        if (record.templateModule != nullptr) {
            module = identityOf(record.templateModule, record.templateModule->name());
        } else if (record.owner != nullptr && record.owner->module != nullptr) {
            module = identityOf(record.owner->module.get(), record.owner->module->name());
        }
        camel::runtime::EnvEntryKey key;
        key.module                = module;
        key.qualifiedName         = record.templateQualifiedName;
        key.signature             = record.templateSignature;
        key.overload              = record.templateOverload;
        key.typeArguments         = record.typeArgs;
        key.constArguments        = record.constArgs;
        key.expandedArguments     = record.expandedArgs;
        key.declarationIdentity   = record.declarationIdentity;
        key.enclosingInstance     = record.enclosingInstance;
        key.kind                  = camel::runtime::EnvEntryKind::Instance;
        const std::string encoded = camel::runtime::envEntryKey(key);
        if (tableEntriesOnly && !manifest.mergedInstances.contains(encoded)) {
            continue;
        }
        rows.emplace_back(encoded, record.graph.get());
    }
    return rows;
}

std::shared_ptr<const std::unordered_map<std::string, std::uint32_t>>
Builder::environmentFunctionNumbers(const ProgramAssembly &assembly) {
    auto numbers = std::make_shared<std::unordered_map<std::string, std::uint32_t>>();
    if (program_ == nullptr) {
        return numbers;
    }
    // The rows the tables are built from (buildEnvTables): a plain function row of a module
    // table, or a merged instance row. The row's graph number is the program number the table
    // entry names; a row that names no graph of the program resolves to nothing. Every unit the
    // builder declared is read, so a program of its own finds the keys its bodies name.
    const ProgramManifest manifest = programManifest(assembly, true);
    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        for (const UnitManifest::TableRow &row : table.functions) {
            if (!row.module.empty() && row.module != moduleKey) {
                continue;
            }
            FunctionRowIdentity identity;
            identity.qualifiedName = row.qualifiedName;
            identity.signature     = row.signature;
            identity.declaredSignature =
                row.declaredSignature.empty() ? row.signature : row.declaredSignature;
            identity.overload = row.overload;
            numbers->try_emplace(
                camel::runtime::envEntryKey(functionEntryKey(moduleKey, identity)),
                row.programId);
        }
    }
    for (const auto &[encoded, instance] : manifest.mergedInstances) {
        numbers->try_emplace(encoded, instance.programId);
    }
    return numbers;
}

std::unordered_map<std::string, DraftGraphBuilder *> Builder::environmentGraphsByKey(
    bool tableEntriesOnly, const ProgramAssembly &assembly, bool allUnits) {
    std::unordered_map<std::string, DraftGraphBuilder *> graphs;
    for (const auto &[encoded, graph] : environmentRows(tableEntriesOnly, assembly, allUnits)) {
        graphs.try_emplace(encoded, graph);
    }
    return graphs;
}

std::unordered_map<camel::runtime::GraphId, std::string>
Builder::environmentKeysByGraph(const ProgramAssembly &assembly, bool allUnits) {
    std::unordered_map<camel::runtime::GraphId, std::string> keys;
    for (const auto &[encoded, graph] : environmentGraphsByKey(true, assembly, allUnits)) {
        if (graph != nullptr) {
            keys.try_emplace(graph->graphId(), encoded);
        }
    }
    return keys;
}

void Builder::buildEnvTables(
    camel::runtime::Program &program, const ProgramAssembly &assembly, bool allUnits) {
    const ProgramManifest manifest = programManifest(assembly, allUnits);
    camel::runtime::EnvTableSetBuilder builder;

    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        (void)table;
        builder.addModule(moduleKey);
    }

    // The manifest names every top-level function a unit declares, and the program holds a graph
    // for each declared function: a unit's top-level functions are encoded whether or not anything
    // calls them, so a row normally names a graph of its own. A row the program has no graph for
    // is skipped here (it has no entry to name), and the check below refuses a skipped row whose
    // number an installed graph still refers to. A by-name read of a skipped name is a miss; the
    // resolver diagnoses the reference instead of a table guessing a graph.
    std::map<std::uint32_t, std::string> deadRows;
    const auto noteDead = [&](std::uint32_t programId, std::string what) {
        if (programId != 0) {
            deadRows.try_emplace(programId, std::move(what));
        }
    };

    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        for (const UnitManifest::TableRow &row : table.functions) {
            if (!row.module.empty() && row.module != moduleKey) {
                fail(
                    "a function row of module '" + moduleKey + "' names module '" + row.module +
                    "'");
            }
            camel::runtime::GCGraph *graph = graphOf(program, row.programId);
            if (graph == nullptr) {
                noteDead(row.programId, functionName(moduleKey, row.qualifiedName));
                continue;
            }
            FunctionRowIdentity identity;
            identity.qualifiedName = row.qualifiedName;
            identity.signature     = row.signature;
            identity.declaredSignature =
                row.declaredSignature.empty() ? row.signature : row.declaredSignature;
            identity.overload = row.overload;
            if (identity.qualifiedName.empty() || identity.declaredSignature.empty() ||
                identity.overload.empty()) {
                fail(
                    "a function row of module '" + moduleKey +
                    "' has no qualified name, signature or overload identity");
            }
            builder.addEntry(functionEntryKey(moduleKey, identity), graph);
        }
    }

    for (const auto &[rowKey, row] : manifest.mergedInstances) {
        if (row.templateOverload.empty()) {
            fail(
                "an instance row for template '" + row.module + "::" + row.templateQualifiedName +
                "' has no template overload identity");
        }
        camel::runtime::EnvEntryKey key;
        key.module                = row.module;
        key.qualifiedName         = row.templateQualifiedName;
        key.signature             = row.templateSignature;
        key.overload              = row.templateOverload;
        key.typeArguments         = row.typeArgs;
        key.constArguments        = row.constArgs;
        key.expandedArguments     = row.expandedArgs;
        key.declarationIdentity   = row.declarationIdentity;
        key.enclosingInstance     = row.enclosingInstance;
        key.kind                  = camel::runtime::EnvEntryKind::Instance;
        const std::string encoded = camel::runtime::envEntryKey(key);
        if (encoded != row.key || encoded != rowKey) {
            fail(
                "an instance row for template '" + row.module + "::" + row.templateQualifiedName +
                "' does not carry its environment-table key");
        }
        if (!manifest.moduleTables.contains(row.module)) {
            fail(
                "an instance row names template module '" + row.module +
                "', which has no loaded unit table");
        }
        camel::runtime::GCGraph *graph = graphOf(program, row.programId);
        if (graph == nullptr) {
            // The same dead-row rule: an instance no graph of the program reaches has no entry
            // to name; a by-name read that asks for it misses and is diagnosed at the reference.
            noteDead(row.programId, instanceName(row));
            continue;
        }
        builder.addEntry(std::move(key), graph);
    }

    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::ModuleRef &ref : unit.imports) {
            if (ref.targetModule.empty() || ref.targetModule == unit.moduleKey) {
                continue;
            }
            if (!manifest.moduleTables.contains(ref.targetModule)) {
                // A target that is not a loaded unit has no table; its names resolve outside the
                // loaded module tables, so there is no target table to link.
                continue;
            }
            builder.addImport(unit.moduleKey, ref.targetModule);
        }
    }

    // Reachability removed a row's graph, so no entry can name it. It must also not be a target
    // an installed graph still calls: that would be a graph the program lost while a reference
    // to it stayed, and silently dropping the row would hide it.
    if (!deadRows.empty()) {
        for (const camel::runtime::GCGraph *graph : program.graphs()) {
            if (graph == nullptr) {
                continue;
            }
            for (const camel::runtime::GCGraph *targetGraph : graph->refs()) {
                if (targetGraph == nullptr) {
                    continue;
                }
                const auto dead = deadRows.find(camel::runtime::toValue(targetGraph->id()));
                if (dead != deadRows.end()) {
                    fail(
                        "the graph of '" + graph->name() + "' refers to " + dead->second +
                        ", whose row names no graph of the program");
                }
            }
        }
    }

    // A function value carries the table of the module its graph belongs to. The graph's creator
    // records that module at creation; the manifest's graph rows fill in only the graphs a loaded
    // body brought in, whose creator did not run in this builder. A freshly built graph with no
    // creation record keeps no table and is reported below rather than guessed from its row.
    std::unordered_map<camel::runtime::GraphId, std::string> graphModules;
    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::GraphRow &row : unit.graphs) {
            if (!row.installed || row.programId == 0 || !row.fromCache) {
                continue;
            }
            std::string module;
            if (row.kind == "instance") {
                // An instance a loaded body brought in keeps its template module's table.
                module = row.templateModule;
            } else {
                module = row.declaringModule;
                if (module.empty()) {
                    module = row.ownerModule;
                }
            }
            if (module.empty()) {
                module = unit.moduleKey;
            }
            if (manifest.moduleTables.contains(module)) {
                graphModules.emplace(static_cast<camel::runtime::GraphId>(row.programId), module);
            }
        }
    }
    // The graph's creator states the module whose table its body reads its names in; the encoder
    // hands that record to the program with the runtime graph id, whichever program the graph is
    // encoded into, so this reader asks the program's record and not a builder's compile-time id.
    // Loaded bodies have no creation record in this program and keep the manifest row's module.
    for (const auto &[graphId, module] :
         camel::runtime::ProgramEnvTables(program).graphTableModules()) {
        if (program.graph(graphId) != nullptr && manifest.moduleTables.contains(module)) {
            graphModules[graphId] = module;
        }
    }
    // A table answers a name through its own entries and its import links. The links the manifest
    // lists cover names written as imports and by-value references; a graph whose only link to
    // another module is a name it reads adds that module's table here. The names are the one
    // traversal the encode's reference table is built from
    // (`GCGraph::forEachNamedReference`): the calls its nodes make by name and the function values
    // its static area holds by name, which are no node's callee.
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const auto owner = graphModules.find(graph->id());
        if (owner == graphModules.end()) {
            continue;
        }
        graph->forEachNamedReference([&](const camel::core::SymId name) {
            const std::string target = moduleOfEntryKey(camel::core::symbolText(name));
            if (target.empty() || target == owner->second ||
                !manifest.moduleTables.contains(target)) {
                return;
            }
            builder.addImport(owner->second, target);
        });
    }
    // A graph whose runtime body is made after the tables are built still names its direct callees
    // in the draft the program will encode: its table must reach the modules those names live in.
    // A compile draft keeps its function values by value; the key its static area gets at encode is
    // minted from the program's environment rows, whose function's module this unit already links
    // (the name it holds was written through an import, or is the unit's own). So the names the
    // draft itself stores are its node callees, and they are the ones walked here.
    for (const UnitManifest &unit : manifest.units) {
        for (const UnitManifest::GraphRow &row : unit.graphs) {
            if (!row.installed || row.programId == 0 || row.graph == nullptr) {
                continue;
            }
            const auto owner =
                graphModules.find(static_cast<camel::runtime::GraphId>(row.programId));
            if (owner == graphModules.end()) {
                continue;
            }
            const camel::graph::DraftGraphAdapter view(
                row.graph->view(),
                [&program](camel::runtime::GraphId id) -> const camel::graph::Graph * {
                    return static_cast<const camel::graph::Graph *>(program.graph(id));
                });
            for (const camel::graph::NodeRef ref : view.nodes()) {
                const camel::graph::CalleeRef callee = view.calleeOf(ref);
                if (callee.kind != camel::graph::CalleeRef::Kind::Name) {
                    continue;
                }
                const std::string target = moduleOfEntryKey(camel::core::symbolText(callee.name));
                if (target.empty() || target == owner->second ||
                    !manifest.moduleTables.contains(target)) {
                    continue;
                }
                builder.addImport(owner->second, target);
            }
        }
    }

    // The tables are objects of the graph space and the program does not carry the set until the
    // attach below; no collection may run between the build and the attach.
    camel::core::mm::NoCollectionScope noCollection;
    camel::runtime::EnvTableSet *tables = builder.build();
    if (tables == nullptr) {
        fail("the table set could not be built: " + builder.error());
    }
    // The root reads its names in the table of the module its creator states, as every other
    // graph does: a rule instance's own program has the rule's sides as its graphs and was built
    // by the builder that holds the rule while that builder was building some other program, so
    // its root is in the rule's module and its creator record says so. Without a creator record
    // (a root that is no graph the encoder recorded) the root of the entry program belongs to
    // the module the entry unit is written in, and a library's program of its own has no entry
    // unit of the program kind: its root belongs to the module whose function its entry is. The
    // table is recorded here with the table set, where the program is made, and not derived from
    // the declarations it holds. Every other graph's table is derived from the entries and the
    // root table (`enclosingTable`): an entry graph reads its names in the table that names it,
    // a generated graph in the root table of the program that made it.
    const camel::runtime::EnvTable *rootTable = nullptr;
    if (camel::runtime::GCGraph *root = program.root(); root != nullptr) {
        if (const auto creator = graphModules.find(root->id()); creator != graphModules.end()) {
            rootTable = tables->table(creator->second);
        }
        if (rootTable == nullptr) {
            for (const auto &unit : manifest.units) {
                if (!unit.entry) {
                    continue;
                }
                rootTable = tables->table(unit.moduleKey);
                break;
            }
        }
        if (rootTable == nullptr && !assembly.entryFunction.empty() &&
            assembly.entryUnit != nullptr && assembly.entryUnit->module != nullptr &&
            context_ != nullptr) {
            rootTable = tables->table(context_->moduleIdentity(*assembly.entryUnit->module));
        }
        if (rootTable == nullptr) {
            fail(
                "Internal error: the root graph '" + root->name() +
                "' of the program has no module table to read its names in");
        }
    }
    camel::runtime::ProgramEnvTables(program).setEnvTables(tables, rootTable);
    // Every name a graph in this program reads (a call by name and a function value its static
    // area holds by name, `GCGraph::forEachNamedReference`) has an item in the table its own graph
    // reads its names in. A name that resolves only through another table is still missing from
    // the graph's own table. All misses are reported together so one build names every gap.
    std::vector<std::string> missingNames;
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const camel::runtime::EnvTable *table = program.enclosingTable(graph);
        if (table == nullptr) {
            continue;
        }
        graph->forEachNamedReference([&](const camel::core::SymId name) {
            const std::string_view key = camel::core::symbolText(name);
            if (table->lookup(key) == nullptr) {
                missingNames.push_back(
                    "graph '" + graph->name() + "' (#" +
                    std::to_string(camel::runtime::toValue(graph->id())) + ") in table '" +
                    table->moduleKey() + "' reads '" + std::string(key) + "'");
            }
        });
    }
    if (!missingNames.empty()) {
        std::string message =
            "Internal error: " + std::to_string(missingNames.size()) +
            " by-name reference(s) of program '" +
            (program.root() != nullptr ? program.root()->name() : std::string("<none>")) +
            "' have no item in their own table:";
        for (const std::string &one : missingNames) {
            message += "\n  " + one;
        }
        GUARD(false, message);
    }
    // A rule instance is built from the rule's sides, and the table those sides resolve names in
    // is the declaration module's table in the program that builds its unit. This program's own
    // instances -- and only its own -- take its tables now; the rule entry holds the declaration
    // and no table, so a second program takes its own and the first program going away cannot
    // leave it a table that is no longer there.
    if (context_ != nullptr) {
        materializeDeferredRuleInstances(*context_, program);
    }
    // The static function values of the program were deferred until the tables were attached
    // (`encodeToRuntimeProgramDeferringFunctionValues`): each is made over the graph version the
    // program holds and the table derived from this set, so none has to be rebound here.
    // A by-name direct call is resolved through the tables, and the tables exist only now, after
    // every unit (a cache hit included) has installed its graphs. A by-name miss is therefore
    // diagnosed here, against the program that is about to run, instead of being guessed at.
    for (camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph != nullptr) {
            camel::runtime::validateRuntimeGraphCalls(program, graph);
        }
    }
}

} // namespace camel::compile::gir