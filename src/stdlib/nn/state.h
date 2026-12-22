// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Optimizer state: an opaque value holding an optimizer's per-parameter
 * trees (e.g. Adam's first and second moments, shaped like the gradient)
 * and its step count. Opaque so that training loops can name its type,
 * OptimizerState, whatever the model's shape.
 */

#pragma once

#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"

#include <source_location>

class Array;

namespace camel::nn {

// Only the optimizer graph rewrite attaches this fact to its state pack/unpack.
inline constexpr char kAdamStateClockAttr[] = ":nn.internal.adam-state-clock";
inline constexpr int64_t kAdamClockShape[]  = {1};

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

class OptimizerStateType : public type::OtherType {
  public:
    OptimizerStateType();

    static type::TypeCode typeCode();
    static type::Type *Default();

    std::string toString() const override;
    std::string mangle() const override;
    type::Type *clone(bool deep = false) const override;
    bool equals(type::Type *type) const override;
    type::CastSafety castSafetyFrom(type::Type *sourceType) const override;
    bool assignableFrom(type::Type *sourceType) const override;
    type::OtherType *cloneWithParams(std::span<type::Type *const> params) const override;
};

class OptimizerStateObject : public rtdata::Object {
  public:
    OptimizerStateObject(const OptimizerStateObject &)            = delete;
    OptimizerStateObject &operator=(const OptimizerStateObject &) = delete;

    /// A state holding `trees` (of type `treesType`) after `step` updates. The state takes one
    /// count of `trees` and of `clock`; a caller that hands a value it does not own retains it,
    /// and one that hands a fresh value gives its count to the state.
    static OptimizerStateObject *createAt(
        const std::source_location &site, ::Tuple *trees, type::TupleType *treesType, int64_t step,
        mm::IAllocator &allocator, Array *clock = nullptr);
    static type::ArrayType *clockType();

    ::Tuple *trees() const { return trees_; }
    type::TupleType *treesType() const { return treesType_; }
    int64_t step() const { return step_; }
    Array *clock() const { return clock_; }

    bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override;
    rtdata::Object *
    clone(mm::IAllocator &allocator, const type::Type *type, bool deep = false) const override;
    void print(std::ostream &os, const type::Type *type) const override;

    void updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    OptimizerStateObject(
        rtdata::MemorySource source, ::Tuple *trees, type::TupleType *treesType, int64_t step,
        Array *clock)
        : Object(
              camel::core::rtdata::ValueKind::OptimizerState,
              static_cast<uint32_t>(sizeof(OptimizerStateObject)),
              source),
          trees_(trees), treesType_(treesType), step_(step), clock_(clock) {}

    ::Tuple *trees_;
    type::TupleType *treesType_;
    int64_t step_;
    Array *clock_; // Optional ordinary one-element copy of step_, immutable across state forks.
};

} // namespace camel::nn
