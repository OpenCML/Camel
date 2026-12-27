// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A function value over a graph carries the table the graph reads its names in, and the program
 * a value is made in does not decide which table that is: the graph was taken into the program
 * with that table, and the program recorded it then.
 *
 * The scenario: a program `first` from the case, with the graph `inc` and the table it records
 * for that graph. A second program `second` holds the same graph and records the same table for
 * it, while its own environment table set is a different one (another module, other entries).
 * A function value over `inc` carrying that one table is made in each program. The case's two
 * static slots that read function values (the ones naming `inc` and `also`) are set to those two
 * values by a commit, so the case calls the shared graph through both and each call answers
 * with its own argument's result. `test:sharedtable` prints
 * "SHARED programs=2 same-graph=<0|1> same-table=<0|1> tables-differ=<0|1> graph=<name>".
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
    GCGraph *graph = nullptr;
    size_t index   = 0;
    const Type *type = nullptr;
};

} // namespace

const Function *SharedTableTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->envTables() == nullptr) {
        os << "SHARED programs=2 same-graph=0 same-table=0 tables-differ=0 graph=none\n";
        return passResultFunction(program);
    }
    GCGraph *shared = nullptr;
    for (auto *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "inc") {
            shared = graph;
            break;
        }
    }
    if (shared == nullptr) {
        os << "SHARED programs=2 same-graph=0 same-table=0 tables-differ=0 graph=none\n";
        return passResultFunction(program);
    }
    const EnvTable *table = program->recordedTable(shared);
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
    if (table == nullptr || incSlot.graph == nullptr || alsoSlot.graph == nullptr) {
        os << "SHARED programs=2 same-graph=0 same-table=0 tables-differ=0 graph=none\n";
        return passResultFunction(program);
    }

    // The second program: the shared graph and its one table recorded there, and a table set of
    // its own (another module whose entries name the case's graphs) — other tables, other entries.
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
    if (otherTables == nullptr || !builder.error().empty()) {
        os << "SHARED programs=2 same-graph=0 same-table=0 tables-differ=0 graph=none\n";
        return passResultFunction(program);
    }
    Program *second = context_->reserveProgram();
    second->setEnvTables(otherTables);
    second->bindIfMissing(shared);
    second->setRoot(shared);
    second->recordGraphTable(shared, table);
    second->setContext(context_->handle());
    context_->publishRuntimeProgram(second);

    auto &heap = camel::core::mm::autoSpace();
    const TupleType *closure = shared->closureTupleType();
    if (closure == nullptr) {
        closure = TupleType::create(std::vector<Type *>{});
    }
    ::Function *firstValue  = ::Function::create(shared, closure, heap, table);
    ::Function *secondValue = ::Function::create(shared, closure, heap, second->recordedTable(shared));

    const bool sameGraph  = second->graph(shared->id()) == shared;
    const bool sameTable  = second->recordedTable(shared) == table &&
                           second->recordedTable(shared) == firstValue->envTable() &&
                           secondValue->envTable() == table;
    const bool tablesDiffer = second->envTables() != program->envTables() &&
                              second->envTables()->table(table->moduleKey()) == nullptr;
    os << "SHARED programs=2 same-graph=" << (sameGraph ? 1 : 0)
       << " same-table=" << (sameTable ? 1 : 0) << " tables-differ=" << (tablesDiffer ? 1 : 0)
       << " graph=" << shared->name() << "\n";

    // The case's two function-value slots take the two values: `inc` gets the one made in the
    // first program, `also` the one made in the second. Both name the shared graph and carry
    // the one table.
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
