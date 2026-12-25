// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/func.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

camel::runtime::GCGraph *Function::graph() const {
    return target_->kind == FunctionTargetKind::Graph ? target_->graph.graph : nullptr;
}

const camel::runtime::EnvTable *Function::envTable() const {
    return target_->kind == FunctionTargetKind::Native ? target_->native.envTable
                                                       : target_->graph.envTable;
}

bool Function::equals(const rtdata::Object *other, const type::Type *type, bool deep) const {
    if (this == other) {
        return true;
    }
    if (!isOfSameCls(this, other)) {
        return false;
    }
    const Function *fnOther = reinterpret_cast<const Function *>(other);
    if (target_->kind != fnOther->target_->kind) {
        return false;
    }
    if (target_->kind == FunctionTargetKind::Graph) {
        if (!camel::runtime::sameUsedBindings(*this, *fnOther)) {
            return false;
        }
    } else {
        if (target_->native.entry != fnOther->target_->native.entry ||
            target_->native.normalCount != fnOther->target_->native.normalCount ||
            target_->native.withCount != fnOther->target_->native.withCount ||
            target_->native.envTable != fnOther->target_->native.envTable) {
            return false;
        }
    }
    const type::TupleType *tupleTypePtr = tupleType();
    if (!closure_ && !fnOther->closure_) {
        return true;
    }
    if (!closure_ || !fnOther->closure_) {
        return false;
    }
    return closure_->equals(fnOther->closure_, tupleTypePtr, deep);
}

void Function::bindEnvTable(const camel::runtime::EnvTable *table) {
    if (target_->kind == FunctionTargetKind::Native) {
        target_->native.envTable = table;
        return;
    }
    target_->graph.envTable = table;
}

void Function::rebind(
    const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
    const camel::runtime::EnvTable *envTable) {
    GUARD(
        target_->kind == FunctionTargetKind::Graph,
        "Runtime Function native target has no graph to rebind: a native function value names its "
        "entry, not a program graph");
    GUARD(
        program != nullptr,
        "Runtime Function program cannot be null, and the call passed none: a function value with "
        "no program has no graphs to name");
    GUARD(
        graph != nullptr,
        "Runtime Function graph cannot be null: a function value must hold the graph it is of");
    GUARD(
        program->graph(graph->id()) != nullptr,
        "Runtime Function graph must be in its program, and that graph is not one its program "
        "holds");
    // A value that takes no count of its own only names the new target: the collector reaches the
    // program through the value's trace (mark-sweep) and through the external-holder rule (count).
    target_->graph.program = program;
    target_->graph.graph   = graph;
    // A root graph is no entry of the module table, so a value rebound to the program's root has
    // no table of its own to pass here. It must still carry the table its names resolve on -- the
    // program's root table -- rather than keep the table of the function value it was cloned from,
    // which named the graph versions before the commit that made this root.
    if (envTable == nullptr && graph == program->root()) {
        envTable = program->rootTable();
    }
    if (envTable != nullptr) {
        target_->graph.envTable = envTable;
    }
}

void Function::updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) {
    (void)type;
    // The Program the function was made in lives as long as the function does: this trace is what
    // reaches it when the value is traced, and in count mode the value is a root only when the
    // external-holder rule finds holders beyond the graph constant pools; its Program and graphs
    // then live through this trace (a later step narrows what a held value drags with it). A
    // function the collector reaches after the program was freed (a dead one, not yet swept) names
    // nothing.
    const camel::runtime::Program *program =
        target_->kind == FunctionTargetKind::Graph ? target_->graph.program : nullptr;
    const bool programLive =
        program != nullptr &&
        camel::core::mm::graphSpace().isAllocated(const_cast<camel::runtime::Program *>(program));
    if (programLive) {
        relocate(
            static_cast<rtdata::Object *>(const_cast<camel::runtime::Program *>(program)),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Function",
                .slotName  = "program",
                .slotIndex = rtdata::RefTraceInfo::npos,
            });
    }
    // The graph the value holds. A runtime-created graph (e.g. an autodiff gradient graph built
    // while the program runs) is no graph-carrier root: it is only reachable through this
    // Function. Trace it so its static constants live exactly as long as the Function does.
    // Program graphs are carrier roots already; re-tracing them is a no-op via their mark bit.
    // Graph carriers live in graphSpace and never move, so the assignment is stable. A graph
    // the collector already freed is nothing this value can keep alive.
    camel::runtime::GCGraph *held =
        target_->kind == FunctionTargetKind::Graph ? target_->graph.graph : nullptr;
    if (camel::runtime::GCGraph *runtimeGraph =
            held != nullptr && camel::core::mm::graphSpace().isAllocated(held) ? held : nullptr) {
        runtimeGraph = static_cast<camel::runtime::GCGraph *>(relocate(
            static_cast<rtdata::Object *>(runtimeGraph),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Function",
                .slotName  = "graph",
                .slotIndex = rtdata::RefTraceInfo::npos,
            }));
    }
    // The environment table the value carries: a graph-space object that marks the graphs its
    // entries name and the tables its imports name. A value the pools or an external holder keeps
    // keeps its table; a table the collector already freed names nothing.
    const camel::runtime::EnvTable *table = target_->kind == FunctionTargetKind::Graph
                                                ? target_->graph.envTable
                                                : target_->native.envTable;
    if (table != nullptr &&
        camel::core::mm::graphSpace().isAllocated(const_cast<camel::runtime::EnvTable *>(table))) {
        table = static_cast<const camel::runtime::EnvTable *>(relocate(
            const_cast<camel::runtime::EnvTable *>(table),
            nullptr,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = nullptr,
                .ownerKind = "Function",
                .slotName  = "envTable",
                .slotIndex = rtdata::RefTraceInfo::npos,
            }));
    }
    if (closure_) {
        // The closure's layout, not the one the program's graph would answer: this walk also
        // reaches function values whose program the collector already freed (that is what the
        // check above is for), and `tupleType()` reads the graph target's program first -- through
        // a pointer this walk may no longer use. The closure is inline in this allocation, so it is
        // not an object of its own to relocate; its capture slots are traced in place.
        const type::TupleType *tupleTypePtr = closureType();
        closure_->updateRefs(relocate, tupleTypePtr);
    }
}

void Function::visitRefs(const RefVisitor &visit, const type::Type *type) {
    (void)type;
    // A function value holds its captures; the Program, graph and environment table it names are
    // graph-space objects (not counted values), so the handoff walk stops before them.
    if (closure_) {
        closure_->visitRefs(visit, closureType());
    }
}

Function *Function::create(
    const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
    const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
    const camel::runtime::EnvTable *envTable, const std::source_location &site) {
    return createAt(site, program, graph, tupleType, allocator, envTable);
}

Function *Function::createAt(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable) {
    return createImpl(site, program, graph, tupleType, allocator, envTable);
}

Function *Function::createConstant(
    const camel::runtime::Program *program, camel::runtime::GCGraph *graph,
    const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
    const camel::runtime::EnvTable *envTable, const std::source_location &site) {
    return createConstantAt(site, program, graph, tupleType, allocator, envTable);
}

Function *Function::createConstantAt(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable) {
    return createImpl(site, program, graph, tupleType, allocator, envTable);
}

Function *Function::createImpl(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable) {
    GUARD(
        program != nullptr,
        "Runtime Function program cannot be null, and the call passed none: a function value with "
        "no program has no graphs to name");
    GUARD(
        graph != nullptr,
        "Runtime Function graph cannot be null: a function value must hold the graph it is of");
    GUARD(
        tupleType && tupleType->code() == type::TypeCode::Tuple,
        "Type must be TupleType, and this call passed none or another kind: the closure's slots "
        "would be read through field types that do not describe them");
    const type::TupleType *tt = static_cast<const type::TupleType *>(tupleType);

    // The captures live in the function allocation itself, after the function fields, the target
    // descriptor and the tuple header: a function value is one object and one release.
    FunctionTarget target;
    target.kind          = FunctionTargetKind::Graph;
    target.graph.program = program;
    target.graph.graph   = graph;
    // The value holds its table from the moment it is made; a caller that has the table passes
    // it, and a factory called before the load attached the tables takes the module table once
    // from the program version's graph index and keeps it. A root graph is no table entry of its
    // own: a value made for it takes the root table, the side of the program the root's names
    // resolve on, instead of being made without a table.
    const camel::runtime::EnvTable *table =
        envTable != nullptr ? envTable : program->tableForGraph(graph);
    if (table == nullptr) {
        table = program->rootTable();
    }
    target.graph.envTable = table;
    return camel::rt::makeSizedAt<Function>(
        site,
        sizeof(Function) + sizeof(FunctionTarget) + Tuple::allocSize(tt->size()),
        alignof(Function),
        [&](void *memory, camel::core::rtdata::MemorySource source) -> Function * {
            auto *targetPtr =
                new (static_cast<std::byte *>(memory) + sizeof(Function)) FunctionTarget(target);
            auto *fn     = new (memory) Function(tt, targetPtr, source);
            fn->closure_ = Tuple::initInPlace(
                reinterpret_cast<std::byte *>(fn) + sizeof(Function) + sizeof(FunctionTarget),
                tt->size(),
                source);
            // No count or hold of the program is taken here: the value names its target, and the
            // collector reaches it through the value's trace, or (count mode) through the
            // external-holder rule when the value is held beyond the graph pools.
            return fn;
        },
        allocator);
}

void Function::print(std::ostream &os, const type::Type *type) const {
    (void)type;
    if (target_->kind == FunctionTargetKind::Native) {
        os << "Function(native, tupleSlots=";
        os << (closure_ ? std::to_string(closure_->size()) : "null");
        os << ")";
        return;
    }
    const camel::runtime::GCGraph *runtimeGraph = graph();
    GUARD(
        runtimeGraph != nullptr,
        "Function print requires graph identity, and this function value has no runtime graph to "
        "name");
    os << "Function(graph=" << runtimeGraph->name() << ", tupleSlots=";
    os << (closure_ ? std::to_string(closure_->size()) : "null");
    os << ")";
}
