// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "array_convert.h"

#include "camel/core/array_convert.h"
#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/type.h"

#include <cstring>
#include <format>
#include <source_location>

using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::core::context::Context;

namespace {

// The site-aware allocation of an elementwise conversion: the shared conversion operation has no
// site parameter, so this keeps its element conversion and gives the result the caller's site.
Array *convertArrayElementsAt(
    const Array *input, TypeCode target, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    const ArrayType *arrayType = ArrayType::create(Type::create(target));
    Array *out = Array::createAt(site, allocator, arrayType, input->shapeSpan(), false);
    if (target == input->dtype()) {
        if (input->byteSize() > 0) {
            std::memcpy(out->rawData(), input->rawData(), input->byteSize());
        }
        return out;
    }
    const uint64_t count = input->numel();
    camel::core::dispatchElementType(target, [&]<typename To>() {
        camel::core::dispatchElementType(input->dtype(), [&]<typename From>() {
            camel::core::convertElements<To, From>(
                input->dataAs<From>(),
                out->dataAs<To>(),
                count,
                target == TypeCode::Bool);
        });
    });
    return out;
}

template <TypeCode Target> slot_t convert(ArgsView &, ArgsView &norm, Context &) {
    const Array *input = norm.get<Array *>(0);
    return toSlot(convertArrayElementsAt(
        input,
        Target,
        camel::rt::detail::valueAllocator(),
        std::source_location::current()));
}

} // namespace

slot_t __atoi__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::Int32>(with, norm, ctx);
}
slot_t __atol__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::Int64>(with, norm, ctx);
}
slot_t __atof__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::Float32>(with, norm, ctx);
}
slot_t __atod__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::Float64>(with, norm, ctx);
}
slot_t __atobf__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::BFloat16>(with, norm, ctx);
}
slot_t __atof6__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return convert<TypeCode::Float16>(with, norm, ctx);
}

// The elementwise conversion into an integer width added for design/release/operators/integers
// (`i8(xs)`, `u64(xs)`, ...): the target element type is the call's result element type, so one
// kernel answers for all six, as `__convert_checked__` does for the scalar conversions.
slot_t __array_to_int__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const Array *input = norm.get<Array *>(0);
    const auto *result = dynamic_cast<const ArrayType *>(norm.resultType());
    if (result == nullptr || result->elemType() == nullptr) {
        return norm.slot(0);
    }
    return toSlot(convertArrayElementsAt(
        input,
        result->elemType()->code(),
        camel::rt::detail::valueAllocator(),
        std::source_location::current()));
}
