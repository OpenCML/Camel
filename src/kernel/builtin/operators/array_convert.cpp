// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "array_convert.h"

#include "camel/core/array_convert.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/type.h"

#include <format>
#include <source_location>

using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::core::context::Context;

namespace {

template <TypeCode Target> slot_t convert(ArgsView &, ArgsView &norm, Context &) {
    const Array *input = norm.get<Array *>(0);
    return toSlot(
        camel::core::convertArrayElements(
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

// The elementwise conversion into an integer width added for docs/design/operators/integers
// (`i8(xs)`, `u64(xs)`, ...): the target element type is the call's result element type, so one
// kernel answers for all six, as `__convert_checked__` does for the scalar conversions.
slot_t __array_to_int__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const Array *input = norm.get<Array *>(0);
    const auto *result = dynamic_cast<const ArrayType *>(norm.resultType());
    if (result == nullptr || result->elemType() == nullptr) {
        const slot_t value = norm.slot(0);
        retainReturnedValue(value);
        return value;
    }
    return toSlot(
        camel::core::convertArrayElements(
            input,
            result->elemType()->code(),
            camel::rt::detail::valueAllocator(),
            std::source_location::current()));
}
