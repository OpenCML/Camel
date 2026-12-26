// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/func.h"
#include "camel/core/rt/make.h"

void Function::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    // The value takes no count or hold of its graph or table: the captures are what it releases.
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
    const size_t bytes = sizeof(Function) + sizeof(FunctionTarget) + Tuple::allocSize(slots);
    void *mem          = allocator.alloc(bytes, alignof(Function));
    if (!mem) {
        throw std::bad_alloc();
    }
    const camel::core::rtdata::MemorySource source = camel::rt::memorySourceOf(allocator);
    auto *target = new (static_cast<std::byte *>(mem) + sizeof(Function)) FunctionTarget(*target_);
    auto *fnNew  = new (mem) Function(tupleType_, target, source);
    const auto finish = [&]() -> rtdata::Object * {
        if (allocator.isRegionAllocator()) {
            fnNew->markRegionObject();
            allocator.noteRegionObject(fnNew, bytes);
        }
        // A clone takes no count or hold of the graph it names; it is of the same kind as the
        // value it copied (a static copy is a pool constant, a heap copy is a value the
        // external-holder rule sees).
        return reinterpret_cast<rtdata::Object *>(fnNew);
    };
    if (closure_ == nullptr) {
        return finish();
    }
    Tuple *dst = Tuple::initInPlace(
        reinterpret_cast<std::byte *>(fnNew) + sizeof(Function) + sizeof(FunctionTarget),
        slots,
        source);
    fnNew->closure_                     = dst;
    const type::TupleType *tupleTypePtr = closureType();
    if (tupleTypePtr == nullptr) {
        return finish();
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
    return finish();
}

const type::TupleType *Function::tupleType() const {
    if (target_->kind == FunctionTargetKind::Graph) {
        GUARD(
            graph() != nullptr,
            "Runtime Function graph cannot be null: this function value names no graph, so there "
            "is nothing to run");
    }
    return tupleType_;
}

Function *Function::createNative(
    const NativeFunctionTarget &target, const type::Type *tupleType,
    camel::core::mm::IAllocator &allocator, const std::source_location &site) {
    GUARD(
        target.entry != nullptr,
        "Runtime native Function target must have an entry: a native function value with no "
        "slot-interface entry cannot be called");
    GUARD(
        tupleType && tupleType->code() == type::TypeCode::Tuple,
        "Type must be TupleType, and this call passed none or another kind: the closure's slots "
        "would be read through field types that do not describe them");
    const type::TupleType *tt = static_cast<const type::TupleType *>(tupleType);
    FunctionTarget full;
    full.kind   = FunctionTargetKind::Native;
    full.native = target;
    return camel::rt::makeSizedAt<Function>(
        site,
        sizeof(Function) + sizeof(FunctionTarget) + Tuple::allocSize(tt->size()),
        alignof(Function),
        [&](void *memory, camel::core::rtdata::MemorySource source) -> Function * {
            auto *targetPtr =
                new (static_cast<std::byte *>(memory) + sizeof(Function)) FunctionTarget(full);
            auto *fn     = new (memory) Function(tt, targetPtr, source);
            fn->closure_ = Tuple::initInPlace(
                reinterpret_cast<std::byte *>(fn) + sizeof(Function) + sizeof(FunctionTarget),
                tt->size(),
                source);
            return fn;
        },
        allocator);
}
