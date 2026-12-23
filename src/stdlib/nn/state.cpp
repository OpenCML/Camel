// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Optimizer state (see state.h).
 */

#include "state.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/intern.h"

#include <ostream>

namespace camel::nn {

using namespace camel::core::type;

OptimizerStateType::OptimizerStateType() : OtherType(typeCode()) {}

TypeCode OptimizerStateType::typeCode() {
    static TypeCode code = registerOtherType("OptimizerState", TypeFlag::GC_Traced);
    return code;
}

Type *OptimizerStateType::Default() {
    // One object for the one `OptimizerState` code, from the type table (see intern.h).
    static Type *type = TypeTable::instance().internOther(
        typeCode(), std::span<const uintptr_t>(), [&]() -> Type * {
            void *mem =
                mm::permSpace().alloc(sizeof(OptimizerStateType), alignof(OptimizerStateType));
            ASSERT(mem != nullptr, "Failed to allocate OptimizerStateType from permSpace");
            return new (mem) OptimizerStateType();
        });
    return type;
}

std::string OptimizerStateType::toString() const { return "OptimizerState"; }

std::string OptimizerStateType::mangle() const { return "O"; }

Type *OptimizerStateType::clone(bool deep) const {
    (void)deep;
    return Default();
}

bool OptimizerStateType::equals(Type *type) const {
    return type != nullptr && type->code() == typeCode();
}

CastSafety OptimizerStateType::castSafetyFrom(Type *sourceType) const {
    return assignableFrom(sourceType) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool OptimizerStateType::assignableFrom(Type *sourceType) const {
    return sourceType != nullptr && sourceType->code() == typeCode();
}

OtherType *OptimizerStateType::cloneWithParams(std::span<Type *const> params) const {
    (void)params;
    return static_cast<OtherType *>(Default());
}

OptimizerStateObject *OptimizerStateObject::createAt(
    const std::source_location &site, ::Tuple *trees, TupleType *treesType, int64_t step,
    mm::IAllocator &allocator, Array *clock) {
    return camel::rt::makeSizedAt<OptimizerStateObject>(
        site,
        sizeof(OptimizerStateObject),
        alignof(OptimizerStateObject),
        [&](void *memory, rtdata::MemorySource source) {
            return new (memory) OptimizerStateObject(source, trees, treesType, step, clock);
        },
        allocator);
}

ArrayType *OptimizerStateObject::clockType() {
    return ArrayType::create(Type::Int64(), kAdamClockShape);
}

bool OptimizerStateObject::equals(const rtdata::Object *other, const Type *type, bool deep) const {
    (void)type;
    auto *rhs = dynamic_cast<const OptimizerStateObject *>(other);
    if (rhs == nullptr) {
        return false;
    }
    return this == rhs || (step_ == rhs->step_ && trees_->equals(rhs->trees_, treesType_, deep));
}

rtdata::Object *
OptimizerStateObject::clone(mm::IAllocator &allocator, const Type *type, bool deep) const {
    (void)type;
    auto *trees = static_cast<::Tuple *>(trees_->clone(allocator, treesType_, deep));
    // The replica can always be re-created from the host step. A clone has
    // no need to keep a block from the allocator's source device alive.
    return createAt(std::source_location::current(), trees, treesType_, step_, allocator);
}

void OptimizerStateObject::print(std::ostream &os, const Type *type) const {
    (void)type;
    os << "OptimizerState(step=" << step_ << ")";
}

void OptimizerStateObject::updateRefs(
    const rtdata::Object::RefRelocator &relocate, const Type *type) {
    if (trees_ == nullptr) {
        return;
    }
    trees_ = static_cast<::Tuple *>(relocate(
        trees_,
        treesType_,
        rtdata::RefTraceInfo{
            .owner     = this,
            .ownerType = type,
            .slotType  = treesType_,
            .ownerKind = "OptimizerStateObject",
            .slotName  = "trees",
            .slotIndex = rtdata::RefTraceInfo::npos,
        }));
    if (clock_)
        clock_ = static_cast<Array *>(relocate(
            clock_,
            clockType(),
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = clockType(),
                .ownerKind = "OptimizerStateObject",
                .slotName  = "clock",
                .slotIndex = rtdata::RefTraceInfo::npos}));
}

void OptimizerStateObject::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    rtdata::dropCountedReference(trees_, queue);
    trees_ = nullptr;
    rtdata::dropCountedReference(clock_, queue);
    clock_ = nullptr;
}

} // namespace camel::nn
