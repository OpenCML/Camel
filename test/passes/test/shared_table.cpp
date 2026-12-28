// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A function value over a graph carries the table the graph reads its names in, and a program
 * derives the table of a graph it holds from its own table set: the table that owns the graph as
 * an entry, else the enclosing chain, else the root table. No graph-to-table index is kept.
 *
 * The scenario: a program `first` from the case, with the graph `inc` and the table its table set
 * names for that graph. A second program `second` holds the same graph under a table set of its
 * own (another module, another table object for the same graph); each program derives its own
 * table for `inc`. A function value over `inc` carrying the table its program derives is made in
 * each program. The case's two static slots that read function values (the ones naming `inc` and
 * `also`) are set to those two values by a commit, so the case calls the shared graph through
 * both and each call answers with its own argument's result. `test:sharedtable` prints
 * "SHARED programs=2 same-graph=<0|1> own-table=<0|1> tables-differ=<0|1> graph=<name>".
 */

#include "camel/passes/test/shared_table.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace camel::runtime;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

struct Slot {
    GCGraph *graph  = nullptr;
    size_t index    = 0;
    const Type *type = nullptr;
};

} // namespace

const Function *SharedTableTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    const auto noAnswer = [&]() {
        os << "SHARED programs=2 same-graph=0 own-table=0 tables-differ=0 graph=none\n";
        return passResultFunction(program);
    };
    if (program == nullptr || program->envTables() == nullptr) {
        return noAnswer();
    }
    GCGraph *shared = nullptr;
    for (auto *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "inc") {
            shared = graph;
            break;
        }
    }
    if (shared == nullptr) {
        return noAnswer();
    }
    const EnvTable *table = program->enclosingTable(shared);
    if (table == nullptr) {
        return noAnswer();
    }
    Slot incSlot;
    Slot alsoSlot;
    for (auto *graph : program->graphs()) {
        const TupleType *staticType = graph != nullptr ? graph->staticDataType() : nullptr;
        if (staticType == nullptr || graph->staticArea() == nullptr) {
            continue;
        }
        const auto slots = graph->staticSlots();
        for (size_t i = 1; i < slots.size() && i < staticType->size(); ++i) {
            Type *type = staticType->typeAt(i);
            if (type == nullptr || type->code() != TypeCode::Function) {
                continue;
            }
            auto *value = camel::core::rtdata::fromSlot<::Function *>(slots[i]);
            if (value == nullptr || value->graph() == nullptr) {
                continue;
            }
            if (incSlot.graph == nullptr && value->graph()->name() == "inc") {
                incSlot = {graph, i, type};
            }
            if (alsoSlot.graph == nullptr && value->graph()->name() == "also") {
                alsoSlot = {graph, i, type};
            }
        }
    }
    if (incSlot.graph == nullptr || alsoSlot.graph == nullptr) {
        return noAnswer();
    }

    // The second program: the same graph under a table set of its own (another module whose
    // entries name the case's graph) — another table object, belonging to this program alone.
    EnvTableSetBuilder builder;
    builder.addModule("shared$other");
    bool addedEntry = false;
    for (const EnvTable *own : program->envTables()->all()) {
        if (own == nullptr) {
            continue;
        }
        for (const EnvEntry &entry : own->entries()) {
            if (entry.graph != shared) {
                continue;
            }
            EnvEntryKey key = entry.key;
            key.module      = "shared$other";
            builder.addEntry(key, entry.graph);
            addedEntry = true;
            break;
        }
        if (addedEntry) {
            break;
        }
    }
    EnvTableSet *otherTables = builder.build();
    if (otherTables == nullptr || !builder.error().empty() || otherTables->all().empty()) {
        return noAnswer();
    }
    Program *second = context_->reserveProgram();
    second->setEnvTables(otherTables, otherTables->all().front());
    second->bindIfMissing(shared);
    second->setRoot(shared);
    second->setContext(context_->handle());
    context_->publishRuntimeProgram(second);

    auto &heap = camel::core::mm::autoSpace();
    const TupleType *closure = shared->closureTupleType();
    if (closure == nullptr) {
        closure = TupleType::create(std::vector<Type *>{});
    }
    // Each value carries the table its own program derives for the shared graph; the two
    // programs hold the same graph object and derive two different tables for it.
    const EnvTable *secondTable = second->enclosingTable(shared);
    if (secondTable == nullptr) {
        return noAnswer();
    }
    ::Function *firstValue  = ::Function::create(shared, closure, heap, table);
    ::Function *secondValue = ::Function::create(shared, closure, heap, secondTable);

    const bool sameGraph  = second->graph(shared->id()) == shared;
    const bool ownTable   = secondTable != table && firstValue->envTable() == table &&
                          secondValue->envTable() == secondTable;
    const bool tablesDiffer = second->envTables() != program->envTables() &&
                              second->envTables()->table(table->moduleKey()) == nullptr;
    os << "SHARED programs=2 same-graph=" << (sameGraph ? 1 : 0)
       << " own-table=" << (ownTable ? 1 : 0) << " tables-differ=" << (tablesDiffer ? 1 : 0)
       << " graph=" << shared->name() << "\n";

    // The case's two function-value slots take the two values: `inc` gets the one made in the
    // first program, `also` the one made in the second. Both name the shared graph and each
    // carries the table of the program that made it.
    const Program *holder = nullptr;
    {
        camel::core::mm::RootHandle heldFirst(heap, firstValue, incSlot.type, "test::sharedtable");
        camel::core::mm::RootHandle heldSecond(heap, secondValue, alsoSlot.type, "test::sharedtable");
        std::unordered_map<GCGraph *, std::vector<std::pair<size_t, ::Function *>>> byGraph;
        byGraph[incSlot.graph].emplace_back(incSlot.index, firstValue);
        byGraph[alsoSlot.graph].emplace_back(alsoSlot.index, secondValue);
        RuntimeGraphDraftSession third(context_, program);
        for (auto &[graph, slots] : byGraph) {
            auto &draft = third.edit(graph).edit();
            for (auto &[index, value] : slots) {
                draft.setStaticSlot(
                    index, camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(value));
            }
        }
        holder = third.commit();
    }
    return passResultFunction(holder);
}

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    sharedTableKernel, kSharedTableTestPass, camel::execute::makePass<SharedTableTestPass>());
