// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/func.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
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

void Function::updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) {
    (void)type;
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
        // The closure's layout, not the one the graph would answer: this walk also reaches
        // function values whose graph the collector already freed, and `tupleType()` guards on the
        // graph. The closure is inline in this allocation, so it is not an object of its own to
        // relocate; its capture slots are traced in place.
        const type::TupleType *tupleTypePtr = closureType();
        closure_->updateRefs(relocate, tupleTypePtr);
    }
}

void Function::visitRefs(const RefVisitor &visit, const type::Type *type) {
    (void)type;
    // A function value holds its captures; the graph and environment table it names are
    // graph-space objects (not counted values), so the handoff walk stops before them.
    if (closure_) {
        closure_->visitRefs(visit, closureType());
    }
}

Function *Function::create(
    camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
    camel::core::SymId name, const std::source_location &site) {
    return createAt(site, graph, tupleType, allocator, envTable, name);
}

Function *Function::createAt(
    const std::source_location &site, camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
    camel::core::SymId name) {
    GUARD(
        envTable != nullptr,
        "Internal error: a function value is made over a graph without the table of the graph "
        "that holds it; every function value is born carrying its table");
    return createImpl(site, graph, tupleType, allocator, envTable, name);
}

Function *Function::createConstant(
    camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
    camel::core::SymId name, const std::source_location &site) {
    return createConstantAt(site, graph, tupleType, allocator, envTable, name);
}

Function *Function::createConstantAt(
    const std::source_location &site, camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
    camel::core::SymId name) {
    GUARD(
        envTable != nullptr,
        "Internal error: a constant function value is made over a graph without the table of the "
        "graph that holds it; every function value is born carrying its table");
    return createImpl(site, graph, tupleType, allocator, envTable, name);
}

Function *Function::createOver(
    const Function &source, camel::runtime::GCGraph *graph, camel::core::mm::IAllocator &allocator,
    const camel::runtime::EnvTable *envTable, const std::source_location &site) {
    GUARD(
        source.target_->kind == FunctionTargetKind::Graph,
        "Runtime Function native target has no graph to be made over: a native function value "
        "names its entry, not a program graph");
    GUARD(
        graph != nullptr,
        "Runtime Function graph cannot be null: a function value must hold the graph it is of");
    GUARD(
        envTable != nullptr,
        "Internal error: a function value is made over a graph without the table of the graph "
        "that holds it; every function value is born carrying its table");
    const type::TupleType *tt = source.closureType();
    GUARD(
        tt != nullptr,
        "Runtime Function closure type is missing: the captures cannot be copied without their "
        "layout");
    const size_t slots = source.closure_ != nullptr ? source.closure_->size() : 0;
    FunctionTarget target;
    target.kind           = FunctionTargetKind::Graph;
    target.graph.graph    = graph;
    target.graph.envTable = envTable;
    return camel::rt::makeSizedAt<Function>(
        site,
        sizeof(Function) + sizeof(FunctionTarget) + Tuple::allocSize(slots),
        alignof(Function),
        [&](void *memory, camel::core::rtdata::MemorySource src) -> Function * {
            auto *targetPtr =
                new (static_cast<std::byte *>(memory) + sizeof(Function)) FunctionTarget(target);
            auto *fn   = new (memory) Function(tt, targetPtr, src);
            Tuple *dst = Tuple::initInPlace(
                reinterpret_cast<std::byte *>(fn) + sizeof(Function) + sizeof(FunctionTarget),
                slots,
                src);
            fn->closure_      = dst;
            const Tuple *from = source.closure_;
            for (size_t i = 0; i < slots && i < tt->size(); ++i) {
                const type::Type *fieldType = tt->typeAt(i);
                const slot_t value          = from != nullptr ? from->slotAt(i) : NullSlot;
                if (fieldType != nullptr && type::isGCTraced(fieldType->code())) {
                    auto *child = rtdata::fromSlot<rtdata::Object *>(value);
                    if (child != nullptr) {
                        child->retainCount();
                        dst->data()[i] = rtdata::toSlot(child);
                    } else {
                        dst->data()[i] = NullSlot;
                    }
                } else {
                    dst->data()[i] = value;
                }
            }
            return fn;
        },
        allocator);
}

Function *Function::createImpl(
    const std::source_location &site, camel::runtime::GCGraph *graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable,
    camel::core::SymId name) {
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
    target.kind        = FunctionTargetKind::Graph;
    target.graph.graph = graph;
    // The value holds its table from the moment it is made: the caller names the table the
    // graph's by-name callees resolve in (its program's root table for the root graph), and the
    // pair (graph, table) is what the program manager answers for later.
    target.graph.envTable = envTable;
    // A function constant of the static area that was written by name keeps the name it was made
    // under; a value made by value names none.
    target.graph.name = name;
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
            // No count or hold is taken here: the value names its target, and the collector
            // reaches it through the value's trace, or (count mode) through the external-holder
            // rule when the value is held beyond the graph pools.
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
