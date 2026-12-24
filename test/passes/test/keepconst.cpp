// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * An escaped constant function value keeps the program and the graph it names. A function value a
 * graph's static area holds is a pool constant of the heap: the pool holds one reference to it,
 * and the value names the program and the graph it is of with no reference of its own to either.
 * In count mode a value is not traced, so a pool constant naming a program nothing else roots is
 * kept only while the references that hold it from outside the pools and the values they reach
 * outnumber the references those pools and values make: then the value is a root of the graph
 * space and its Program trace keeps the program (docs/design/release/graph-model/storage.cn.md §7;
 * docs/design/module-cache/environment-table.cn.md, the root section). A frame that receives the
 * value keeps a count of its own (the holders rise above the pool's one), which is the remainder
 * the rule reads.
 *
 * The scenario: a graph `made` copied from the case's `add` under a graph id the case's program
 * does not have, in a program `middle` of its own; a commit replaces `middle` (so the old `made`
 * the value names is bound in no commit's program); a program `target` of its own over `middle`
 * (`makeProgram`: it holds `middle`'s graphs and owns none of them); and a commit of the case's
 * program puts a constant naming `target` and `made` into the case's static slot for `add`. The
 * copy names `target` and `made`: a commit adopts the graphs a static value names from the
 * program the value was made in only when that program owns them, and `target` owns none.
 * `holder` is the program that commit answers.
 *
 * `test:keepconst` hands `holder` on: the case reads the constant into a formal (a holder of its
 * own, count above the pool's one), asks for a collection and calls through it.
 * `test:keepconstcheck` reads the same thing between passes: a count is taken on the constant, the
 * count a frame gives it (the pool holds one), a collection runs, and whether the program the value
 * names is still allocated is printed; the count is given back, a collection runs, and whether the
 * program was freed is printed. In both modes the holder program the pass hands on is a root, and
 * the graph's pool constant is on the path that root marks: the target is kept with the frame's
 * count gone in both modes (`freed=0`), through the static value's trace in mark-sweep mode and
 * through the pool-value edge in count mode.
 *
 * `test:keepconstcheck` reads the constant's table after the frame count is given back: the
 * constant carries `target`'s table for the case's graph, the holder program the pass hands on is a
 * root of the collection, and a graph's static function values keep the program, graph and table
 * they name (the D7 rule of docs/design/module-cache/environment-table.cn.md: a graph
 * -> the function values of its constant pool -> the graph and table they hold). So the target and
 * the table are kept with the frame's count gone (`freed=0`, `table=1`, `read=1`), not only while
 * the count is there; the table edge is the one `test:keepfn` and the pool-root cases also read.
 *
 * `test:keepconst` prints "KEEPCONST graph=<name> slot=<n>", `test:keepconstcheck` prints
 * "KEEPCONST alive=<0|1> freed=<0|1> graph=<name> slot=<n> table=<0|1|none> read=<0|1>". The
 * constant the pass made is let go at the pass's end.
 */

#include "camel/passes/test/keepconst.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include <span>
#include <string>

using camel::passes::test::blankNode;

namespace {

using namespace camel::runtime;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

/// What the two passes read back from the scenario.
struct EscapedConstant {
    const Program *holder = nullptr; // the case's program after the commit
    const Program *target = nullptr; // the program the constant names
    GCGraph *made         = nullptr; // the graph the constant names
    GraphId slotGraphId{};           // the case's graph whose static slot reads the constant
    size_t slotIndex = 0;
    std::string madeName;
};

/// Builds the scenario over `program`; false and a diagnostic line when the case has no `add` graph
/// or no static area slot reading a function value naming it.
bool makeEscapedConstant(
    const camel::core::context::context_ptr_t &context, const Program *program,
    EscapedConstant &out, std::ostream &os) {
    // The graph the constant is a copy of, and the static slot of a graph the case program holds
    // that reads a function value naming it: the value `run(add)` hands the callee by name. The
    // program's root is the entry wrapper, so the slot is looked for in every graph the program
    // holds, not only the root.
    GCGraph *addGraph = nullptr;
    for (auto *graph : program->graphs()) {
        if (graph != nullptr && graph->name() == "add") {
            addGraph = graph;
            break;
        }
    }
    GCGraph *slotGraph = nullptr;
    size_t slotIndex   = 0;
    std::string found;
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
            if (value == nullptr) {
                continue;
            }
            const GCGraph *target = value->graph();
            if (!found.empty()) {
                found += ",";
            }
            found += std::string(graph->name()) + ":" + (target != nullptr ? target->name() : "?");
            if (slotGraph == nullptr && target != nullptr && target->name() == "add") {
                slotGraph = graph;
                slotIndex = i;
            }
        }
    }
    if (addGraph == nullptr || slotGraph == nullptr) {
        os << "KEEPCONST graph=none functions=" << found << "\n";
        return false;
    }

    // `middle`: a program the pipeline made, a graph of its own beside the case's graphs.
    const GraphId madeId  = context->graphIds().allocate();
    const Program *middle = nullptr;
    {
        RuntimeGraphDraftSession first(context, program);
        auto transaction = GraphTransaction::decode(*program, addGraph);
        auto &draft      = transaction->edit();
        draft.setId(madeId);
        GCGraph *made = draft.encode("test$keepconst$add", "test$keepconst$add");
        first.noteMadeGraph(made);
        middle = first.commit();
    }
    GCGraph *made = middle->graph(madeId);
    if (made == nullptr) {
        os << "KEEPCONST graph=lost\n";
        return false;
    }

    // The program that replaces `middle`, and the old `made` with it: `madeId` is bound to a new
    // graph of that program, so after the pipeline settles nothing holds the old `made` but the
    // constant the case's program is about to keep.
    {
        RuntimeGraphDraftSession second(context, middle);
        blankNode(second.edit(made));
        second.commit();
    }

    // The program the value names. A commit that copies a static function value naming another
    // program's graph adopts the program the value was made in, and the value is copied to name
    // the committing program, whenever that program owns the graph (`adoptProgram`,
    // `cloneStaticSlot`). A program of its own made over `middle` (`makeProgram`, a program for
    // graphs created while the program runs) holds `middle`'s graphs and owns none of them, so a
    // value naming it and the old `made` stays naming it: the copy the case's commit makes names
    // this program, and the program is held by no commit's table and rooted by nothing else.
    const Program *target = makeProgram(*context, middle, std::span<GCGraph *const>{});
    if (target == nullptr || target->graph(madeId) != made) {
        os << "KEEPCONST graph=lost\n";
        return false;
    }

    // The constant of the case's pool naming (target, made): the value names `target` and the old
    // `made`, and takes no hold of either. It carries `target`'s table for the case's graph: the
    // table edge of the value (the D7 rule) is read by the check after the frame's count is
    // given back.
    auto &heap         = camel::core::mm::autoSpace();
    auto *emptyClosure = TupleType::create(std::vector<Type *>{});
    const EnvTable *constantTable = target->tableForGraph(slotGraph);
    if (constantTable == nullptr) {
        constantTable = program->tableForGraph(slotGraph);
    }
    auto *constant = ::Function::createConstant(target, made, emptyClosure, heap, constantTable);

    // The program the case runs: its graph's static slot reads the constant. The commit copies the
    // value; `made`'s id is not one the case's program holds and `target` owns none of its graphs,
    // so the copy stays a constant of `target`, the program the value names. The slot takes the
    // count the value was made with (`GraphDraft::holdsStaticSlotCounts`): the commit's graph
    // holds a copy, so the draft gives that count back when the commit settles, and the
    // construction does not give it again.
    const Program *holder = nullptr;
    {
        camel::core::mm::RootHandle held(
            heap,
            constant,
            slotGraph->staticDataType()->typeAt(slotIndex),
            "test::keepconst");
        RuntimeGraphDraftSession third(context, program);
        third.edit(slotGraph).edit().setStaticSlot(
            slotIndex,
            camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(constant));
        holder = third.commit();
    }

    out.holder      = holder;
    out.target      = target;
    out.made        = made;
    out.slotGraphId = slotGraph->id();
    out.slotIndex   = slotIndex;
    out.madeName    = made->name();
    os << "KEEPCONST graph=" << out.madeName << " slot=" << out.slotIndex << "\n";
    return true;
}

} // namespace

const camel::runtime::Program *
KeepConstTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    EscapedConstant made;
    if (!makeEscapedConstant(context_, program, made, os)) {
        return program;
    }
    return made.holder;
}

const camel::runtime::Program *
KeepConstCheckTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    EscapedConstant made;
    if (!makeEscapedConstant(context_, program, made, os)) {
        return program;
    }
    // The programs the commits replaced are let go before the collection: the pipeline settles
    // after the pass returns, and the collection here is the pass's own.
    context_->settleRuntimeGraphs(made.holder);
    GCGraph *holderGraph = made.holder->graph(made.slotGraphId);
    if (holderGraph == nullptr || made.slotIndex >= holderGraph->staticSlots().size()) {
        os << "KEEPCONST graph=lost\n";
        return made.holder;
    }
    auto *constant =
        camel::core::rtdata::fromSlot<::Function *>(holderGraph->staticSlots()[made.slotIndex]);
    if (constant == nullptr) {
        os << "KEEPCONST graph=lost\n";
        return made.holder;
    }

    bool alive = false;
    // The reference a frame gives the value: one more count on top of the pool's one, so the
    // value's holders exceed the reference the pool makes and the root rule makes it a root. (A
    // RootHandle roots the value for the trace but adds no count, so it leaves the count-mode
    // reading at the pool's one.)
    constant->retainCount();
    context_->collectRuntimeGraphs();
    // The program the value names, and the graph it names, are what the escaped value keeps.
    alive = camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(made.target)) &&
            camel::core::mm::graphSpace().isAllocated(made.made);
    // The value is let go again: the pool's reference is all that is left on it.
    constant->releaseCount();
    context_->collectRuntimeGraphs();
    const bool freed =
        !camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(made.target)) &&
        !camel::core::mm::graphSpace().isAllocated(made.made);
    // What the pool constant still carries after the program it names is freed: its table and an
    // entry of it. The value is in the graph's static area, not a root, so the table is read from
    // the value alone and must be one the live program's table set still holds.
    const EnvTable *table = constant->envTable();
    const bool tableAlive = table != nullptr && camel::core::mm::graphSpace().isAllocated(
                                                    const_cast<EnvTable *>(table));
    bool tableRead        = false;
    if (tableAlive) {
        for (const EnvEntry &entry : table->entries()) {
            const EnvEntry *found = table->findOwn(envEntryKey(entry.key));
            if (found != nullptr && found->graph != nullptr &&
                camel::core::mm::graphSpace().isAllocated(found->graph)) {
                tableRead = true;
            }
        }
    }
    os << "KEEPCONST alive=" << (alive ? 1 : 0) << " freed=" << (freed ? 1 : 0)
       << " graph=" << made.madeName << " slot=" << made.slotIndex
       << " table=" << (table == nullptr ? "none" : (tableAlive ? "1" : "0"))
       << " read=" << (tableRead ? 1 : 0) << "\n";
    return made.holder;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    keepConstKernel, kKeepConstTestPass, camel::execute::makePass<KeepConstTestPass>());
CAMEL_PASS_KERNEL(
    keepConstCheckKernel, kKeepConstCheckTestPass,
    camel::execute::makePass<KeepConstCheckTestPass>());
