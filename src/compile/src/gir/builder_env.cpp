// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The environment tables of one program, built from the unit manifests the builder already holds
// and the graphs the program installed. The tables describe; they add no graph, node or binding.

#include "builder.h"

#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::compile::gir {

namespace {

[[noreturn]] void fail(const std::string &what) {
    throw std::logic_error("environment table: " + what);
}

camel::runtime::GCGraph *graphOf(const camel::runtime::Program &program, std::uint32_t programId) {
    return program.graph(static_cast<camel::runtime::GraphId>(programId));
}

std::string functionName(std::string_view module, std::string_view qualifiedName) {
    return "function '" + std::string(qualifiedName) + "' of module '" + std::string(module) + "'";
}

std::string instanceName(const Builder::UnitManifest::InstanceRow &row) {
    return "instance '" + row.instanceName + "' of template '" + row.templateQualifiedName +
           "' in module '" + row.module + "'";
}

} // namespace

void Builder::buildEnvTables(camel::runtime::Program &program) {
    const ProgramManifest manifest = programManifest();
    camel::runtime::EnvTableSetBuilder builder;

    for (const auto &[moduleKey, table] : manifest.moduleTables) {
        (void)table;
        builder.addModule(moduleKey);
    }

    // The manifest names every top-level function a unit declares. The program holds the graphs
    // reachability kept: an imported module's unused top-level function has no graph. Such a row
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
            if (row.qualifiedName.empty() || row.signature.empty() || row.overload.empty()) {
                fail(
                    "a function row of module '" + moduleKey +
                    "' has no qualified name, signature or overload identity");
            }
            camel::runtime::EnvEntryKey key;
            key.module        = moduleKey;
            key.qualifiedName = row.qualifiedName;
            key.signature     = row.signature;
            key.overload      = row.overload;
            key.kind          = camel::runtime::EnvEntryKind::Plain;
            builder.addEntry(std::move(key), graph);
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
            for (const camel::runtime::GraphId target : graph->refs()) {
                const auto dead = deadRows.find(camel::runtime::toValue(target));
                if (dead != deadRows.end()) {
                    fail(
                        "the graph of '" + graph->name() + "' refers to " + dead->second +
                        ", whose row names no graph of the program");
                }
            }
        }
    }

    std::shared_ptr<const camel::runtime::EnvTableSet> tables = builder.build();
    if (tables == nullptr) {
        fail("the table set could not be built: " + builder.error());
    }
    program.setEnvTables(std::move(tables));
}

} // namespace camel::compile::gir