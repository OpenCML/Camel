// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The four graph-space root scenarios of the root rule:
 * docs/design/release/graph-model/storage.cn.md §7;
 * docs/design/module-cache/environment-table.cn.md, the root section). Each pass builds the
 * scenario over the case's `add` graph and the static slot that reads a function value naming it,
 * prints the graph the commit delivered and the graph the value names, collects the graph space,
 * and prints whether the graph and its table are still allocated and whether the live table still
 * reads an entry whose graph is allocated.
 *
 * Nothing here is a root by the pass's naming: the only external holder is the one a scenario is
 * about (the root handle on G in `pool_capture_external`, the bare count of the array in
 * `external_array_holds_functions`), and the creator counts the construction took are given back
 * before the collection.
 */

#include "camel/passes/test/pool_roots.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/mm/deferred.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <memory>
#include <span>
#include <string>
#include <vector>

using camel::passes::test::blankNode;

namespace {

using namespace camel::runtime;
namespace td = camel::core::rtdata;
namespace ty = camel::core::type;

/// Makes `value` a live constant the graph's exit waits for: the exit is wrapped in a GATE that
/// reads the old exit's value and waits for `value`. Nothing runs; what this buys is a live reader
/// of the constant's static slot, which is what keeps the slot when the graph is encoded.
void keepAliveAtExit(GraphTransaction &transaction, gc_node_ref_t value) {
    auto &draft                   = transaction.edit();
    const gc_node_ref_t exit      = draft.exitNode();
    const DraftNodeHeader *header = draft.header(exit);
    if (header == nullptr) {
        return;
    }
    const gc_node_ref_t gate = draft.addGateNode(header->dataType, header->dataIndex);
    draft.setNormInputs(gate, std::span<const gc_node_ref_t>(&exit, 1));
    draft.setSyncInputs(gate, std::span<const gc_node_ref_t>(&value, 1));
    draft.setExitNode(gate);
}

/// The case's `add` graph and the static slot of a graph that reads a function value naming it.
/// The slot's graph is also one a module table names (its function values carry a table), so the
/// table side of the reading is the table of a graph the values name.
struct Site {
    GCGraph *add   = nullptr;
    GCGraph *graph = nullptr;
    size_t slot    = 0;
};

bool findSite(const Program *program, Site &site) {
    for (auto *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "add") {
            site.add = graph;
            break;
        }
    }
    for (auto *graph : program->graphs()) {
        if (graph == nullptr || program->tableForGraph(graph) == nullptr) {
            continue;
        }
        const ty::TupleType *staticType = graph->staticDataType();
        if (staticType == nullptr || graph->staticArea() == nullptr) {
            continue;
        }
        const auto slots = graph->staticSlots();
        for (size_t i = 1; i < slots.size() && i < staticType->size(); ++i) {
            ty::Type *type = staticType->typeAt(i);
            if (type == nullptr || type->code() != ty::TypeCode::Function) {
                continue;
            }
            auto *value = td::fromSlot<::Function *>(slots[i]);
            if (value == nullptr || value->graph() == nullptr || value->graph()->name() != "add") {
                continue;
            }
            site.graph = graph;
            site.slot  = i;
            return site.add != nullptr;
        }
    }
    return false;
}

void report(
    std::ostream &os, const char *label, const std::string &madeName, const std::string &graphName,
    GCGraph *graph, const EnvTable *table) {
    auto &space           = camel::core::mm::graphSpace();
    const bool graphAlive = graph != nullptr && space.isAllocated(graph);
    const bool tableAlive = table != nullptr && space.isAllocated(const_cast<EnvTable *>(table));
    bool tableRead        = false;
    if (tableAlive) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr && space.isAllocated(entry.graph)) {
                tableRead = true;
            }
        }
    }
    os << label << " made=" << madeName << " graph=" << graphName
       << " graph_alive=" << (graphAlive ? 1 : 0) << " table_alive=" << (tableAlive ? 1 : 0)
       << " table_read=" << (tableRead ? 1 : 0) << "\n";
}

void reportMissing(std::ostream &os, const char *label) {
    os << label << " made=none graph=none graph_alive=0 table_alive=0 table_read=0\n";
}

ty::TupleType *emptyClosure() { return ty::TupleType::create(std::vector<ty::Type *>{}); }

/// A's static slot holds F, F's closure captures G, and both name A. With `external`, a root
/// handle holds G through the collection; without it, nothing outside the pools holds either value.
void runCapture(
    const camel::core::context::context_ptr_t &context, const Program *program, bool external,
    const char *label, std::ostream &os) {
    Site site;
    if (!findSite(program, site)) {
        reportMissing(os, label);
        return;
    }
    auto &heap        = camel::core::mm::autoSpace();
    ::Function *G     = ::Function::create(site.graph, emptyClosure(), heap, program->valueTable(site.graph));
    auto *closureType = ty::TupleType::create(std::vector<ty::Type *>{site.graph->funcType()});
    ::Function *F     = ::Function::create(site.graph, closureType, heap, program->valueTable(site.graph));
    F->tuple()->set<slot_t>(0, td::toSlot<td::Object *>(G), closureType);

    const Program *made = nullptr;
    {
        RuntimeGraphDraftSession session(context, program);
        session.edit(site.graph).edit().setStaticSlot(site.slot, td::toSlot<td::Object *>(F));
        made = session.commit();
    }
    context->settleRuntimeGraphs(made);
    GCGraph *delivered = made != nullptr ? made->graph(site.graph->id()) : nullptr;
    ::Function *F2     = delivered != nullptr && site.slot < delivered->staticSlots().size()
                             ? td::fromSlot<::Function *>(delivered->staticSlots()[site.slot])
                             : nullptr;
    ::Function *G2 =
        F2 != nullptr ? td::fromSlot<::Function *>(F2->tuple()->get<slot_t>(0)) : nullptr;
    const EnvTable *table      = G2 != nullptr ? G2->envTable() : nullptr;
    const std::string madeName = delivered != nullptr ? delivered->name() : "?";
    const std::string graphName =
        G2 != nullptr && G2->graph() != nullptr ? G2->graph()->name() : "?";

    // The draft's slot took the count F was made with (`GraphDraft::holdsStaticSlotCounts`) and
    // gives it back when the commit settles; the graph the commit delivered holds copies of F
    // and G. G's own count is the construction's, given back here (its other count is F's
    // closure's, and goes when the draft gives F back).
    G->releaseCount();

    if (external) {
        // What a frame does with the value it holds: the root handle roots it for the mark-sweep
        // trace, and the count the frame's hold puts on it is the outside holder the count-mode
        // rule reads off the value (a handle alone adds no count). The pool's reference and the
        // capture's reference are the references the pools and the values they reach make.
        camel::core::mm::RootHandle held(
            heap,
            G2,
            delivered != nullptr ? delivered->funcType() : nullptr,
            "test::pool_capture_external");
        G2->retainCount();
        context->settleRuntimeGraphs(program);
        context->collectRuntimeGraphs();
        report(os, label, madeName, graphName, delivered, table);
        G2->releaseCount();
    } else {
        context->settleRuntimeGraphs(program);
        context->collectRuntimeGraphs();
        report(os, label, madeName, graphName, delivered, table);
    }
}

/// The first loop read as a release chain: the graph that holds the pool dies, the pool's count of
/// F reaches zero, and F's closure's count of G goes with it, in the one collection. Nothing
/// outside the pools holds either value. The counts both values carry are read before the
/// collection; then what the collection queued and ran, and whether anything is still queued after
/// it. Under the count mode F's drop reaches zero and frees F and G, so it cannot be taken inside
/// the graph sweep: it is queued and the collection runs the queue once the allocator is unlocked,
/// before it returns. Under the mark-sweep mode the drop only lowers F's number and is taken in
/// place; the queue does not see it.
void runCaptureRelease(
    const camel::core::context::context_ptr_t &context, const Program *program, const char *label,
    std::ostream &os) {
    Site site;
    if (!findSite(program, site)) {
        reportMissing(os, label);
        return;
    }
    auto &heap        = camel::core::mm::autoSpace();
    ::Function *G     = ::Function::create(site.graph, emptyClosure(), heap, program->valueTable(site.graph));
    auto *closureType = ty::TupleType::create(std::vector<ty::Type *>{site.graph->funcType()});
    ::Function *F     = ::Function::create(site.graph, closureType, heap, program->valueTable(site.graph));
    F->tuple()->set<slot_t>(0, td::toSlot<td::Object *>(G), closureType);
    // G's construction count is given back here; the count it carries from then on is F's
    // closure's, which goes when the draft gives F back.
    G->releaseCount();

    const Program *made = nullptr;
    {
        RuntimeGraphDraftSession session(context, program);
        session.edit(site.graph).edit().setStaticSlot(site.slot, td::toSlot<td::Object *>(F));
        made = session.commit();
    }
    context->settleRuntimeGraphs(made);
    GCGraph *delivered = made != nullptr ? made->graph(site.graph->id()) : nullptr;
    ::Function *F2     = delivered != nullptr && site.slot < delivered->staticSlots().size()
                             ? td::fromSlot<::Function *>(delivered->staticSlots()[site.slot])
                             : nullptr;
    ::Function *G2 =
        F2 != nullptr ? td::fromSlot<::Function *>(F2->tuple()->get<slot_t>(0)) : nullptr;
    const EnvTable *table      = G2 != nullptr ? G2->envTable() : nullptr;
    const std::string madeName = delivered != nullptr ? delivered->name() : "?";
    const std::string graphName =
        G2 != nullptr && G2->graph() != nullptr ? G2->graph()->name() : "?";

    context->settleRuntimeGraphs(program);
    // What the two values carry before the collection: the pool's count of F and F's closure's
    // count of G.
    const int fCount          = F2 != nullptr ? F2->count() : 0;
    const int gCount          = G2 != nullptr ? G2->count() : 0;
    const size_t queuedBefore = camel::core::mm::deferredReleaseQueued();
    const size_t ranBefore    = camel::core::mm::deferredReleaseRan();

    context->collectRuntimeGraphs();
    const size_t queued   = camel::core::mm::deferredReleaseQueued() - queuedBefore;
    const size_t ran      = camel::core::mm::deferredReleaseRan() - ranBefore;
    const size_t pending  = camel::core::mm::deferredReleasePendingCount();
    auto &space           = camel::core::mm::graphSpace();
    const bool graphAlive = delivered != nullptr && space.isAllocated(delivered);
    const bool tableAlive = table != nullptr && space.isAllocated(const_cast<EnvTable *>(table));
    bool tableRead        = false;
    if (tableAlive) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph != nullptr && space.isAllocated(entry.graph)) {
                tableRead = true;
            }
        }
    }
    os << label << " made=" << madeName << " graph=" << graphName << " f_count=" << fCount
       << " g_count=" << gCount << " queued=" << queued << " ran=" << ran << " pending=" << pending
       << " graph_alive=" << (graphAlive ? 1 : 0) << " table_alive=" << (tableAlive ? 1 : 0)
       << " table_read=" << (tableRead ? 1 : 0) << "\n";
}

/// A's static slot holds an ordinary array of two function values of A; the array is part of the
/// pool and nothing outside the pools holds either value.
void runFunctionsInArray(
    const camel::core::context::context_ptr_t &context, const Program *program, const char *label,
    std::ostream &os) {
    Site site;
    if (!findSite(program, site)) {
        reportMissing(os, label);
        return;
    }
    auto &heap         = camel::core::mm::autoSpace();
    auto *elementType  = site.graph->funcType();
    auto *arrayType    = ty::ArrayType::create(elementType);
    ::Array *array     = ::Array::create(heap, arrayType, 2);
    ::Function *first  = ::Function::create(site.graph, emptyClosure(), heap, program->valueTable(site.graph));
    ::Function *second = ::Function::create(site.graph, emptyClosure(), heap, program->valueTable(site.graph));
    array->set<slot_t>(0, td::toSlot<td::Object *>(first), arrayType);
    array->set<slot_t>(1, td::toSlot<td::Object *>(second), arrayType);
    first->releaseCount();
    second->releaseCount();

    const Program *made = nullptr;
    size_t slot         = 0;
    {
        RuntimeGraphDraftSession session(context, program);
        auto &transaction = session.edit(site.graph);
        auto &draft       = transaction.edit();
        slot              = draft.staticSlots().size();
        const gc_node_ref_t value =
            draft.materializeStaticValue(td::toSlot<td::Object *>(array), arrayType);
        keepAliveAtExit(transaction, value);
        made = session.commit();
    }
    // The draft's slot took the array's count when the value was materialized, and the commit's
    // graph holds a copy: the draft gives that count back when the commit settles, so the
    // construction does not give it again (`GraphDraft::holdsStaticSlotCounts`).
    context->settleRuntimeGraphs(made);
    GCGraph *delivered         = made != nullptr ? made->graph(site.graph->id()) : nullptr;
    auto *array2               = delivered != nullptr && slot < delivered->staticSlots().size()
                                     ? td::fromSlot<::Array *>(delivered->staticSlots()[slot])
                                     : nullptr;
    ::Function *first2         = array2 != nullptr && array2->numel() > 0
                                     ? td::fromSlot<::Function *>(array2->get<slot_t>(0))
                                     : nullptr;
    const EnvTable *table      = first2 != nullptr ? first2->envTable() : nullptr;
    const std::string madeName = delivered != nullptr ? delivered->name() : "?";
    const std::string graphName =
        first2 != nullptr && first2->graph() != nullptr ? first2->graph()->name() : "?";

    context->settleRuntimeGraphs(program);
    context->collectRuntimeGraphs();
    report(os, label, madeName, graphName, delivered, table);
}

/// An ordinary array of two function values of A, held by a bare count only (no root handle, no
/// graph): the live heap function values are the roots and keep the graph A and the table they
/// name, not a Program.
void runExternalArray(
    const camel::core::context::context_ptr_t &context, const Program *program, const char *label,
    std::ostream &os) {
    Site site;
    if (!findSite(program, site)) {
        reportMissing(os, label);
        return;
    }
    const Program *made = nullptr;
    {
        RuntimeGraphDraftSession session(context, program);
        blankNode(session.edit(site.graph));
        made = session.commit();
    }
    context->settleRuntimeGraphs(made);
    GCGraph *delivered = made != nullptr ? made->graph(site.graph->id()) : nullptr;
    auto &heap         = camel::core::mm::autoSpace();
    ::Function *first =
        delivered != nullptr ? ::Function::create(delivered, emptyClosure(), heap, made->valueTable(delivered)) : nullptr;
    ::Function *second =
        delivered != nullptr ? ::Function::create(delivered, emptyClosure(), heap, made->valueTable(delivered)) : nullptr;
    auto *arrayType = delivered != nullptr ? ty::ArrayType::create(delivered->funcType()) : nullptr;
    ::Array *array  = arrayType != nullptr ? ::Array::create(heap, arrayType, 2) : nullptr;
    if (array != nullptr && first != nullptr && second != nullptr) {
        array->set<slot_t>(0, td::toSlot<td::Object *>(first), arrayType);
        array->set<slot_t>(1, td::toSlot<td::Object *>(second), arrayType);
        first->releaseCount();
        second->releaseCount();
    }
    const EnvTable *table      = first != nullptr ? first->envTable() : nullptr;
    const std::string madeName = delivered != nullptr ? delivered->name() : "?";
    const std::string graphName =
        first != nullptr && first->graph() != nullptr ? first->graph()->name() : "?";

    context->settleRuntimeGraphs(program);
    context->collectRuntimeGraphs();
    report(os, label, madeName, graphName, delivered, table);
    if (array != nullptr) {
        // The bare count is given back after the reading: the array and its elements go.
        array->releaseCount();
    }
}

/// Two graphs that hold each other by value: a pair of new graphs of the case, built
/// from the case's root, each with a by-value reference to the other, bound both ways and handed to
/// a program of their own (`makeProgram`). With that program settled away -- nothing outside the
/// pair reaches either graph -- the collector takes both, cycle and all; with the program settled
/// as the pass's keep, both stay. Prints "GRAPH_CYCLE linked=<0|1> alive_free=<0|1>
/// freed_free=<0|1> alive_kept=<0|1> freed_kept=<0|1>".
void runGraphCycle(
    const camel::core::context::context_ptr_t &context, const Program *program, std::ostream &os) {
    auto &space              = camel::core::mm::graphSpace();
    GCGraph *pair[2]         = {nullptr, nullptr};
    const Program *satellite = nullptr;
    {
        std::unique_ptr<GraphTransaction> first =
            GraphTransaction::decode(*program, program->root());
        std::unique_ptr<GraphTransaction> second =
            GraphTransaction::decode(*program, program->root());
        const GraphId firstId  = context->graphIds().allocate();
        const GraphId secondId = context->graphIds().allocate();
        first->edit().setId(firstId);
        first->edit().addDependency(secondId);
        second->edit().setId(secondId);
        second->edit().addDependency(firstId);
        pair[0] = first->edit().encode("test$cycle$first", "test$cycle$first");
        pair[1] = second->edit().encode("test$cycle$second", "test$cycle$second");
        if (pair[0] == nullptr || pair[1] == nullptr) {
            os << "GRAPH_CYCLE linked=0 alive_free=0 freed_free=0 alive_kept=0 freed_kept=0\n";
            return;
        }
        satellite = makeProgram(*context, program, std::span<GCGraph *const>(pair, 2));
        first->edit().bindForwardReferences(pair[0], *satellite);
        second->edit().bindForwardReferences(pair[1], *satellite);
    }
    bool firstToSecond = false;
    bool secondToFirst = false;
    for (GCGraph *target : pair[0]->refs()) {
        firstToSecond = firstToSecond || target == pair[1];
    }
    for (GCGraph *target : pair[1]->refs()) {
        secondToFirst = secondToFirst || target == pair[0];
    }
    const bool linked = firstToSecond && secondToFirst;

    // Nothing outside the pair reaches either graph: the satellite is not the pass's keep.
    context->settleRuntimeGraphs(program);
    context->collectRuntimeGraphs();
    const bool aliveFree = space.isAllocated(pair[0]) || space.isAllocated(pair[1]);
    const bool freedFree = !space.isAllocated(pair[0]) && !space.isAllocated(pair[1]);

    // A second pair, this time with the program over it settled as the keep: the graphs stay.
    GCGraph *kept[2]      = {nullptr, nullptr};
    const Program *rooted = nullptr;
    {
        std::unique_ptr<GraphTransaction> first =
            GraphTransaction::decode(*program, program->root());
        std::unique_ptr<GraphTransaction> second =
            GraphTransaction::decode(*program, program->root());
        const GraphId firstId  = context->graphIds().allocate();
        const GraphId secondId = context->graphIds().allocate();
        first->edit().setId(firstId);
        first->edit().addDependency(secondId);
        second->edit().setId(secondId);
        second->edit().addDependency(firstId);
        kept[0] = first->edit().encode("test$cycle$keptFirst", "test$cycle$keptFirst");
        kept[1] = second->edit().encode("test$cycle$keptSecond", "test$cycle$keptSecond");
        if (kept[0] == nullptr || kept[1] == nullptr) {
            os << "GRAPH_CYCLE linked=" << (linked ? 1 : 0) << " alive_free=" << (aliveFree ? 1 : 0)
               << " freed_free=" << (freedFree ? 1 : 0) << " alive_kept=0 freed_kept=0\n";
            return;
        }
        rooted = makeProgram(*context, program, std::span<GCGraph *const>(kept, 2));
        first->edit().bindForwardReferences(kept[0], *rooted);
        second->edit().bindForwardReferences(kept[1], *rooted);
    }
    context->settleRuntimeGraphs(rooted);
    context->collectRuntimeGraphs();
    const bool aliveKept = space.isAllocated(kept[0]) && space.isAllocated(kept[1]);
    context->settleRuntimeGraphs(program);
    context->collectRuntimeGraphs();
    const bool freedKept = !space.isAllocated(kept[0]) && !space.isAllocated(kept[1]);
    os << "GRAPH_CYCLE linked=" << (linked ? 1 : 0) << " alive_free=" << (aliveFree ? 1 : 0)
       << " freed_free=" << (freedFree ? 1 : 0) << " alive_kept=" << (aliveKept ? 1 : 0)
       << " freed_kept=" << (freedKept ? 1 : 0) << "\n";
}

} // namespace

const Function *PoolCaptureCycleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    runCapture(context_, program, false, "POOL_CAPTURE_CYCLE", os);
    return passResultFunction(program);
}

const Function *PoolCaptureExternalTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    runCapture(context_, program, true, "POOL_CAPTURE_EXTERNAL", os);
    return passResultFunction(program);
}

const Function *PoolFunctionsInArrayTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    runFunctionsInArray(context_, program, "POOL_FUNCTIONS_IN_ARRAY", os);
    return passResultFunction(program);
}

const Function *ExternalArrayHoldsFunctionsTestPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    runExternalArray(context_, program, "EXTERNAL_ARRAY_HOLDS_FUNCTIONS", os);
    return passResultFunction(program);
}

const Function *PoolCaptureReleaseTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    runCaptureRelease(context_, program, "POOL_CAPTURE_RELEASE", os);
    return passResultFunction(program);
}

const Function *GraphCycleTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    runGraphCycle(context_, program, os);
    return passResultFunction(program);
}

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    poolCaptureCycleKernel, kPoolCaptureCycleTestPass,
    camel::execute::makePass<PoolCaptureCycleTestPass>());
CAMEL_PASS_KERNEL(
    poolCaptureExternalKernel, kPoolCaptureExternalTestPass,
    camel::execute::makePass<PoolCaptureExternalTestPass>());
CAMEL_PASS_KERNEL(
    poolFunctionsInArrayKernel, kPoolFunctionsInArrayTestPass,
    camel::execute::makePass<PoolFunctionsInArrayTestPass>());
CAMEL_PASS_KERNEL(
    externalArrayHoldsFunctionsKernel, kExternalArrayHoldsTestPass,
    camel::execute::makePass<ExternalArrayHoldsFunctionsTestPass>());
CAMEL_PASS_KERNEL(
    poolCaptureReleaseKernel, kPoolCaptureReleaseTestPass,
    camel::execute::makePass<PoolCaptureReleaseTestPass>());
CAMEL_PASS_KERNEL(
    graphCycleKernel, kGraphCycleTestPass, camel::execute::makePass<GraphCycleTestPass>());