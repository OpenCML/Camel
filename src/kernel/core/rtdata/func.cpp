// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/func.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

camel::runtime::GCGraph *Function::graph() const {
    return program_ != nullptr ? program_->graph(graphId_) : nullptr;
}

const camel::runtime::EnvTable *Function::envTable() const {
    if (envTable_ != nullptr) {
        return envTable_;
    }
    return program_ != nullptr ? program_->envTableOfGraph(graphId_) : nullptr;
}

void Function::rebind(const camel::runtime::Program *program, camel::runtime::GraphId graph) {
    GUARD(program != nullptr, "Runtime Function program cannot be null, and the call passed none: a function value with no program has no graphs to name");
    GUARD(program->graph(graph) != nullptr, "Runtime Function graph must be in its program, and that graph is not one its program holds");
    program_ = program;
    graphId_ = graph;
    if (const camel::runtime::EnvTable *table = program->envTableOfGraph(graph)) {
        envTable_ = table;
    }
}

void Function::updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) {
    (void)type;
    // The Program the function was made in lives as long as the function does. A function the
    // collector reaches after the program was freed (a dead one, not yet swept) names nothing.
    const bool programLive =
        program_ != nullptr &&
        camel::core::mm::graphSpace().isAllocated(const_cast<camel::runtime::Program *>(program_));
    if (programLive) {
        relocate(
            static_cast<rtdata::Object *>(const_cast<camel::runtime::Program *>(program_)),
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
    if (camel::runtime::GCGraph *runtimeGraph = programLive ? graph() : nullptr) {
        // A runtime-created graph (e.g. an autodiff gradient graph built while the program
        // runs) is no graph-carrier root: it is only reachable through this Function. Trace it
        // so its static constants live exactly as long as the Function does. Program graphs
        // are carrier roots already; re-tracing them is a no-op via their mark bit. Graph
        // carriers live in graphSpace and never move, so the assignment is stable.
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
    if (closure_) {
        // The closure's layout, not the one the program's graph would answer: this walk also
        // reaches function values whose program the collector already freed (that is what the
        // check above is for), and `tupleType()` reads `program_->graph(graphId_)` first -- through
        // a pointer this walk may no longer use. The closure is inline in this allocation, so it
        // is not an object of its own to relocate; its capture slots are traced in place.
        const type::TupleType *tupleTypePtr = closureType();
        closure_->updateRefs(relocate, tupleTypePtr);
    }
}

void Function::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    if (closure_ == nullptr) {
        return;
    }
    const type::TupleType *tupleTypePtr = closureType();
    if (tupleTypePtr == nullptr) {
        return;
    }
    for (size_t i = 0; i < closure_->size() && i < tupleTypePtr->size(); ++i) {
        const type::Type *fieldType = tupleTypePtr->typeAt(i);
        if (fieldType != nullptr && type::isGCTraced(fieldType->code())) {
            rtdata::dropCountedReference(
                rtdata::fromSlot<rtdata::Object *>(closure_->slotAt(i)),
                queue);
        }
    }
}

rtdata::Object *
Function::clone(camel::core::mm::IAllocator &allocator, const type::Type *type, bool deep) const {
    (void)type;
    const size_t slots = closure_ != nullptr ? closure_->size() : 0;
    void *mem = allocator.alloc(sizeof(Function) + Tuple::allocSize(slots), alignof(Function));
    if (!mem) {
        throw std::bad_alloc();
    }
    const camel::core::rtdata::MemorySource source =
        allocator.isRegionAllocator() ? camel::core::rtdata::MemorySource::Region
                                      : camel::core::rtdata::MemorySource::Counted;
    auto *fnNew = new (mem) Function(program_, graphId_, tupleType_, envTable_, source);
    if (closure_ == nullptr) {
        return reinterpret_cast<rtdata::Object *>(fnNew);
    }
    Tuple *dst =
        Tuple::initInPlace(reinterpret_cast<std::byte *>(fnNew) + sizeof(Function), slots, source);
    fnNew->closure_                     = dst;
    const type::TupleType *tupleTypePtr = closureType();
    if (tupleTypePtr == nullptr) {
        return reinterpret_cast<rtdata::Object *>(fnNew);
    }
    // The new function owns one count of each reference it holds: a shallow copy takes one more
    // holder, a deep copy keeps the one the clone returned. Pure-data fields are copied as they
    // are, which is the same rule the standalone Tuple writer follows.
    for (size_t i = 0; i < slots && i < tupleTypePtr->size(); ++i) {
        const type::Type *fieldType = tupleTypePtr->typeAt(i);
        const slot_t source         = closure_->slotAt(i);
        if (fieldType != nullptr && type::isGCTraced(fieldType->code())) {
            auto *child = rtdata::fromSlot<rtdata::Object *>(source);
            if (child != nullptr) {
                rtdata::Object *stored = deep ? child->clone(allocator, fieldType, true) : child;
                if (!deep) {
                    stored->retainCount();
                }
                dst->data()[i] = rtdata::toSlot(stored);
            } else {
                dst->data()[i] = NullSlot;
            }
        } else {
            dst->data()[i] = source;
        }
    }
    return reinterpret_cast<rtdata::Object *>(fnNew);
}

const type::TupleType *Function::tupleType() const {
    GUARD(graph() != nullptr, "Runtime Function graph cannot be null: this function value names no graph, so there is nothing to run");
    return tupleType_;
}

Function *Function::create(
    const camel::runtime::Program *program, camel::runtime::GraphId graph,
    const type::Type *tupleType, camel::core::mm::IAllocator &allocator,
    const camel::runtime::EnvTable *envTable) {
    return createAt(std::source_location{}, program, graph, tupleType, allocator, envTable);
}

Function *Function::createAt(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GraphId graph, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const camel::runtime::EnvTable *envTable) {
    GUARD(program != nullptr, "Runtime Function program cannot be null, and the call passed none: a function value with no program has no graphs to name");
    GUARD(camel::runtime::isValid(graph), "Runtime Function graph cannot be null: this function value names a graph the program does not hold");
    GUARD(
        tupleType && tupleType->code() == type::TypeCode::Tuple,
        "Type must be TupleType, and this call passed none or another kind: the closure's slots "
        "would be read through field types that do not describe them");
    const type::TupleType *tt = static_cast<const type::TupleType *>(tupleType);

    // The captures live in the function allocation itself, after the function fields and the tuple
    // header: a function value is one object and one release.
    const camel::runtime::EnvTable *resolvedTable =
        envTable != nullptr ? envTable : program->envTableOfGraph(graph);
    return camel::rt::makeSizedAt<Function>(
        site,
        sizeof(Function) + Tuple::allocSize(tt->size()),
        alignof(Function),
        [&](void *memory, camel::core::rtdata::MemorySource source) -> Function * {
            auto *fn     = new (memory) Function(program, graph, tt, resolvedTable, source);
            fn->closure_ = Tuple::initInPlace(
                reinterpret_cast<std::byte *>(fn) + sizeof(Function),
                tt->size(),
                source);
            return fn;
        },
        allocator);
}

void Function::print(std::ostream &os, const type::Type *type) const {
    (void)type;
    const camel::runtime::GCGraph *runtimeGraph = graph();
    GUARD(runtimeGraph != nullptr, "Function print requires graph identity, and this function value has no runtime graph to name");
    os << "Function(graph=" << runtimeGraph->name() << ", tupleSlots=";
    os << (closure_ ? std::to_string(closure_->size()) : "null");
    os << ")";
}
