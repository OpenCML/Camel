// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cast.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/numeric_convert_half.h"
#include "camel/core/numeric_convert_slot.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/type/base.h"
#include "camel/utils/assert.h"

#include <format>
#include <source_location>
#include <sstream>

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;

slot_t __itoi__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }

slot_t __ltoi__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int64 v = norm.get<Int64>(0);
    return toSlot(camel::core::checkedNarrow<Int32>(v, "i32"));
}

slot_t __ftoi__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float32 v = norm.get<Float32>(0);
    return toSlot(camel::core::checkedTruncate<Int32>(v, "i32"));
}

slot_t __dtoi__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float64 v = norm.get<Float64>(0);
    return toSlot(camel::core::checkedTruncate<Int32>(v, "i32"));
}

slot_t __stoi__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The whole string must be one number (design principles 7.1).
    String *s = norm.get<String *>(0);
    return toSlot(camel::core::integerFromText<Int32>(s->view(), "i32"));
}

slot_t __itol__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int32 v = norm.get<Int32>(0);
    return toSlot(static_cast<Int64>(v));
}

slot_t __ltol__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }

slot_t __ftol__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float32 v = norm.get<Float32>(0);
    return toSlot(camel::core::checkedTruncate<Int64>(v, "int"));
}

slot_t __dtol__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float64 v = norm.get<Float64>(0);
    return toSlot(camel::core::checkedTruncate<Int64>(v, "int"));
}

slot_t __stol__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The whole string must be one number (design principles 7.1).
    String *s = norm.get<String *>(0);
    return toSlot(camel::core::integerFromText<Int64>(s->view(), "int"));
}

slot_t __itof__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int32 v = norm.get<Int32>(0);
    return toSlot(static_cast<Float32>(v));
}

slot_t __ltof__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int64 v = norm.get<Int64>(0);
    return toSlot(static_cast<Float32>(v));
}

slot_t __ftof__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }

slot_t __dtof__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float64 v = norm.get<Float64>(0);
    return toSlot(static_cast<Float32>(v));
}

slot_t __stof__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The whole string must be one number (design principles 7.1).
    String *s = norm.get<String *>(0);
    return toSlot(camel::core::floatFromText<Float32>(s->view(), "f32"));
}

slot_t __itod__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int32 v = norm.get<Int32>(0);
    return toSlot(static_cast<Float64>(v));
}

slot_t __ltod__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int64 v = norm.get<Int64>(0);
    return toSlot(static_cast<Float64>(v));
}

slot_t __ftod__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float32 v = norm.get<Float32>(0);
    return toSlot(static_cast<Float64>(v));
}

slot_t __dtod__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }

slot_t __stod__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The whole string must be one number (design principles 7.1).
    String *s = norm.get<String *>(0);
    return toSlot(camel::core::floatFromText<Float64>(s->view(), "float"));
}

slot_t __itos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int32 v   = norm.get<Int32>(0);
    String *s = String::fromAt(
        std::source_location::current(),
        std::to_string(v),
        camel::rt::detail::valueAllocator());
    return toSlot(s);
}

slot_t __ltos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Int64 v   = norm.get<Int64>(0);
    String *s = String::fromAt(
        std::source_location::current(),
        std::to_string(v),
        camel::rt::detail::valueAllocator());
    return toSlot(s);
}

slot_t __ftos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float32 v = norm.get<Float32>(0);
    String *s = String::fromAt(
        std::source_location::current(),
        camel::utils::floatText(v),
        camel::rt::detail::valueAllocator());
    return toSlot(s);
}

slot_t __dtos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Float64 v = norm.get<Float64>(0);
    String *s = String::fromAt(
        std::source_location::current(),
        camel::utils::floatText(v),
        camel::rt::detail::valueAllocator());
    return toSlot(s);
}

slot_t __stos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const slot_t value = norm.slot(0);
    retainReturnedValue(value);
    return value;
}

// `string(x)` for a value of any type the overloads above do not take (bool, array, tuple,
// struct, function, ...): the text `println` writes for it. The slot is not read as a
// string whatever its type: `string(true)` would dereference the bool.
slot_t __atos__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // An integer is written here, without a stream: `printSlot` writes the same decimal text for
    // it (`std::to_string` and `os <<` agree on a whole number), and the stream costs a heap
    // buffer and a second copy of the text. This is the operator a string-building loop converts
    // through -- `string(i)` reaches it, not a narrower rule -- so it is the row the operator
    // table of such a run spends most of its time in.
    switch (norm.code(0)) {
    case camel::core::type::TypeCode::Int32:
        return toSlot(
            String::fromAt(
                std::source_location::current(),
                std::to_string(norm.get<Int32>(0)),
                camel::rt::detail::valueAllocator()));
    case camel::core::type::TypeCode::Int64:
        return toSlot(
            String::fromAt(
                std::source_location::current(),
                std::to_string(norm.get<Int64>(0)),
                camel::rt::detail::valueAllocator()));
    default:
        break;
    }
    std::ostringstream oss;
    printSlot(oss, norm.slot(0), norm.type(0));
    String *res = String::fromAt(
        std::source_location::current(),
        oss.str(),
        camel::rt::detail::valueAllocator());
    return toSlot(res);
}

// ---- The complex conversions: c64(x), c128(x) ---------------------------------------------
//
// Every real type widens to a complex number (the imaginary part is zero), c64 widens to c128
// exactly, and c128 narrows to c64 by rounding each part to f32 (the same rule as f32 from a
// double: a part too large for an f32 becomes an infinity). A complex value does not become a
// real one: `re(z)` and `im(z)` are the explicit operations.

namespace {

template <typename T> slot_t realToComplex(ArgsView &norm, camel::core::type::TypeCode code) {
    const T value = norm.get<T>(0);
    return toSlot(
        Complex::createAt(
            std::source_location::current(),
            static_cast<double>(value),
            0.0,
            code,
            camel::rt::detail::valueAllocator()));
}

} // namespace

slot_t __itoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Int32>(norm, camel::core::type::TypeCode::Complex64);
}
slot_t __ltoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Int64>(norm, camel::core::type::TypeCode::Complex64);
}
slot_t __ftoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Float32>(norm, camel::core::type::TypeCode::Complex64);
}
slot_t __dtoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Float64>(norm, camel::core::type::TypeCode::Complex64);
}
slot_t __ctoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const slot_t value = norm.slot(0);
    retainReturnedValue(value);
    return value;
}

slot_t __ztoc__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const Complex *value = norm.get<Complex *>(0);
    return toSlot(
        Complex::createAt(
            std::source_location::current(),
            value->real(),
            value->imaginary(),
            camel::core::type::TypeCode::Complex64,
            camel::rt::detail::valueAllocator()));
}

slot_t __itoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Int32>(norm, camel::core::type::TypeCode::Complex128);
}
slot_t __ltoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Int64>(norm, camel::core::type::TypeCode::Complex128);
}
slot_t __ftoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Float32>(norm, camel::core::type::TypeCode::Complex128);
}
slot_t __dtoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return realToComplex<Float64>(norm, camel::core::type::TypeCode::Complex128);
}
slot_t __ctoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const Complex *value = norm.get<Complex *>(0);
    return toSlot(
        Complex::createAt(
            std::source_location::current(),
            value->real(),
            value->imaginary(),
            camel::core::type::TypeCode::Complex128,
            camel::rt::detail::valueAllocator()));
}
slot_t __ztoz__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const slot_t value = norm.slot(0);
    retainReturnedValue(value);
    return value;
}

// A written conversion into bf16 or f16 (design principles 8.3): the type the program wrote is
// the precision it asked for, so there is no permission to check, and the narrowing rounds to
// nearest with ties to even exactly once (camel/core/rtdata/half.h, the one store rounding of
// the element type). Every source is brought to f32, the compute precision of the element type,
// and rounded once into it: an f64 source goes through f32 for that reason, as the tensor
// kernels do. The value of a bf16 or f16 in a slot is its 16-bit pattern in the low half.

#define CAMEL_HALF_FROM(NAME, HALF, GET)                                                           \
    slot_t NAME(ArgsView &with, ArgsView &norm, Context &ctx) {                                    \
        (void)with;                                                                                \
        (void)ctx;                                                                                 \
        return camel::core::rtdata::halfFromValue<HALF>(GET);                                      \
    }

CAMEL_HALF_FROM(__itobf__, camel::core::rtdata::BFloat16, norm.get<Int32>(0))
CAMEL_HALF_FROM(__ltobf__, camel::core::rtdata::BFloat16, norm.get<Int64>(0))
CAMEL_HALF_FROM(__ftobf__, camel::core::rtdata::BFloat16, norm.get<Float32>(0))
CAMEL_HALF_FROM(__dtobf__, camel::core::rtdata::BFloat16, norm.get<Float64>(0))
CAMEL_HALF_FROM(__itof6__, camel::core::rtdata::Float16, norm.get<Int32>(0))
CAMEL_HALF_FROM(__ltof6__, camel::core::rtdata::Float16, norm.get<Int64>(0))
CAMEL_HALF_FROM(__ftof6__, camel::core::rtdata::Float16, norm.get<Float32>(0))
CAMEL_HALF_FROM(__dtof6__, camel::core::rtdata::Float16, norm.get<Float64>(0))

#undef CAMEL_HALF_FROM

// A bf16 or f16 into its own type is the value itself: the bits are already the type's.
slot_t __bftobf__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }
slot_t __f6tof6__(ArgsView &with, ArgsView &norm, Context &ctx) { return norm.slot(0); }

slot_t __stobf__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The whole string must be one number (design principles 7.1); it is read as f32 and rounded
    // once into bf16, which is the same value as rounding the decimal text directly.
    (void)with;
    (void)ctx;
    String *s = norm.get<String *>(0);
    return camel::core::halfFromText<camel::core::rtdata::BFloat16>(s->view(), "bf16");
}

slot_t __stof6__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    String *s = norm.get<String *>(0);
    return camel::core::halfFromText<camel::core::rtdata::Float16>(s->view(), "f16");
}

// A bf16 or f16 widens exactly to f32, f64, int and i32 alike, so this conversion loses nothing:
// the value is the f32 of its bits, and a target that a float cannot hold is refused by
// checkedTruncate as it is for an f32 source. The bits are read from the low half of the slot.

#define CAMEL_HALF_TO(NAME, HALF, CONVERT)                                                         \
    slot_t NAME(ArgsView &with, ArgsView &norm, Context &ctx) {                                    \
        (void)with;                                                                                \
        (void)ctx;                                                                                 \
        const float value = camel::core::rtdata::halfToFloat<HALF>(norm.slot(0));                  \
        return CONVERT;                                                                            \
    }

CAMEL_HALF_TO(__bftof__, camel::core::rtdata::BFloat16, toSlot(value))
CAMEL_HALF_TO(__bftod__, camel::core::rtdata::BFloat16, toSlot(static_cast<Float64>(value)))
CAMEL_HALF_TO(__f6tof__, camel::core::rtdata::Float16, toSlot(value))
CAMEL_HALF_TO(__f6tod__, camel::core::rtdata::Float16, toSlot(static_cast<Float64>(value)))

#undef CAMEL_HALF_TO

/// An integer target: a float that the type cannot hold is out of range, as it is for an f32
/// source (`int(1e30)`), and a fraction is truncated toward zero.
#define CAMEL_HALF_TO_INT(TARGET, NAME, HALF)                                                      \
    slot_t NAME(ArgsView &with, ArgsView &norm, Context &ctx) {                                    \
        (void)with;                                                                                \
        (void)ctx;                                                                                 \
        const float value = camel::core::rtdata::halfToFloat<HALF>(norm.slot(0));                  \
        return toSlot(camel::core::checkedTruncate<TARGET>(value, #TARGET));                       \
    }

CAMEL_HALF_TO_INT(Int32, __bftoi__, camel::core::rtdata::BFloat16)
CAMEL_HALF_TO_INT(Int64, __bftol__, camel::core::rtdata::BFloat16)
CAMEL_HALF_TO_INT(Int32, __f6toi__, camel::core::rtdata::Float16)
CAMEL_HALF_TO_INT(Int64, __f6tol__, camel::core::rtdata::Float16)

#undef CAMEL_HALF_TO_INT

// ---- The integer widths and the scalar conversions (docs/design/operators/integers) ----
//
// A conversion function (`i8(x)`, `u64(x)`, `f32(x)`, ...) over the eight integer types answers
// through one of three kernels, chosen by whether the pair can fail (section 4):
//
//   - `__same_value__`: the value already has the target type;
//   - `__convert_safe__`: a pair that always succeeds (an integer or a bool read as a float, an
//     integer widened to a same-sign wider integer, a float rounding to another float width). It
//     does the C++ cast itself, so no path in it can raise;
//   - `__convert_checked__`: a pair that may fail (narrowing or cross-sign integer, a float read
//     as an integer, a text read as a number). It is the one check of
//     `camel::core::convertScalarSlot`, which the conversion functions and `x as T` share.
//
// The cast of a safe pair is lossless for every pair declared safe, so it is the whole rule of
// that pair; a pair that is not safe is declared against `__convert_checked__` and never reaches
// it.
namespace {

template <typename To> slot_t safeInteger(ArgsView &norm, camel::core::type::TypeCode source) {
    switch (source) {
    case camel::core::type::TypeCode::Int8:
        return toSlot(static_cast<To>(norm.get<int8_t>(0)));
    case camel::core::type::TypeCode::Int16:
        return toSlot(static_cast<To>(norm.get<int16_t>(0)));
    case camel::core::type::TypeCode::Int32:
        return toSlot(static_cast<To>(norm.get<int32_t>(0)));
    case camel::core::type::TypeCode::Int64:
        return toSlot(static_cast<To>(norm.get<int64_t>(0)));
    case camel::core::type::TypeCode::UInt8:
        return toSlot(static_cast<To>(norm.get<uint8_t>(0)));
    case camel::core::type::TypeCode::UInt16:
        return toSlot(static_cast<To>(norm.get<uint16_t>(0)));
    case camel::core::type::TypeCode::UInt32:
        return toSlot(static_cast<To>(norm.get<uint32_t>(0)));
    case camel::core::type::TypeCode::UInt64:
        return toSlot(static_cast<To>(norm.get<uint64_t>(0)));
    case camel::core::type::TypeCode::Bool:
        return toSlot(static_cast<To>(fromSlot<bool>(norm.slot(0)) ? 1 : 0));
    default:
        return norm.slot(0);
    }
}

template <typename To> slot_t safeFloat(ArgsView &norm, camel::core::type::TypeCode source) {
    switch (source) {
    case camel::core::type::TypeCode::Int8:
        return toSlot(static_cast<To>(norm.get<int8_t>(0)));
    case camel::core::type::TypeCode::Int16:
        return toSlot(static_cast<To>(norm.get<int16_t>(0)));
    case camel::core::type::TypeCode::Int32:
        return toSlot(static_cast<To>(norm.get<int32_t>(0)));
    case camel::core::type::TypeCode::Int64:
        return toSlot(static_cast<To>(norm.get<int64_t>(0)));
    case camel::core::type::TypeCode::UInt8:
        return toSlot(static_cast<To>(norm.get<uint8_t>(0)));
    case camel::core::type::TypeCode::UInt16:
        return toSlot(static_cast<To>(norm.get<uint16_t>(0)));
    case camel::core::type::TypeCode::UInt32:
        return toSlot(static_cast<To>(norm.get<uint32_t>(0)));
    case camel::core::type::TypeCode::UInt64:
        return toSlot(static_cast<To>(norm.get<uint64_t>(0)));
    case camel::core::type::TypeCode::Bool:
        return toSlot(static_cast<To>(fromSlot<bool>(norm.slot(0)) ? 1 : 0));
    case camel::core::type::TypeCode::Float32:
        return toSlot(static_cast<To>(norm.get<float>(0)));
    case camel::core::type::TypeCode::Float64:
        return toSlot(static_cast<To>(norm.get<double>(0)));
    case camel::core::type::TypeCode::BFloat16:
        return toSlot(static_cast<To>(halfToFloat<BFloat16>(norm.slot(0))));
    case camel::core::type::TypeCode::Float16:
        return toSlot(static_cast<To>(halfToFloat<Float16>(norm.slot(0))));
    default:
        return toSlot(static_cast<To>(0));
    }
}

template <typename Half> slot_t safeHalf(ArgsView &norm, camel::core::type::TypeCode source) {
    float value = 0.0f;
    switch (source) {
    case camel::core::type::TypeCode::Int8:
        value = static_cast<float>(norm.get<int8_t>(0));
        break;
    case camel::core::type::TypeCode::Int16:
        value = static_cast<float>(norm.get<int16_t>(0));
        break;
    case camel::core::type::TypeCode::Int32:
        value = static_cast<float>(norm.get<int32_t>(0));
        break;
    case camel::core::type::TypeCode::Int64:
        value = static_cast<float>(norm.get<int64_t>(0));
        break;
    case camel::core::type::TypeCode::UInt8:
        value = static_cast<float>(norm.get<uint8_t>(0));
        break;
    case camel::core::type::TypeCode::UInt16:
        value = static_cast<float>(norm.get<uint16_t>(0));
        break;
    case camel::core::type::TypeCode::UInt32:
        value = static_cast<float>(norm.get<uint32_t>(0));
        break;
    case camel::core::type::TypeCode::UInt64:
        value = static_cast<float>(norm.get<uint64_t>(0));
        break;
    case camel::core::type::TypeCode::Bool:
        value = fromSlot<bool>(norm.slot(0)) ? 1.0f : 0.0f;
        break;
    case camel::core::type::TypeCode::Float32:
        value = norm.get<float>(0);
        break;
    case camel::core::type::TypeCode::Float64:
        value = static_cast<float>(norm.get<double>(0));
        break;
    case camel::core::type::TypeCode::BFloat16:
        value = halfToFloat<BFloat16>(norm.slot(0));
        break;
    case camel::core::type::TypeCode::Float16:
        value = halfToFloat<Float16>(norm.slot(0));
        break;
    default:
        break;
    }
    return halfFromFloat<Half>(value);
}

} // namespace

slot_t __same_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const slot_t value = norm.slot(0);
    retainReturnedValue(value);
    return value;
}

slot_t __convert_safe__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const camel::core::type::TypeCode target = norm.resultType()->code();
    const camel::core::type::TypeCode source = norm.code(0);
    if (target == source) {
        const slot_t value = norm.slot(0);
        retainReturnedValue(value);
        return value;
    }
    switch (target) {
    case camel::core::type::TypeCode::Int8:
        return safeInteger<int8_t>(norm, source);
    case camel::core::type::TypeCode::Int16:
        return safeInteger<int16_t>(norm, source);
    case camel::core::type::TypeCode::Int32:
        return safeInteger<int32_t>(norm, source);
    case camel::core::type::TypeCode::Int64:
        return safeInteger<int64_t>(norm, source);
    case camel::core::type::TypeCode::UInt8:
        return safeInteger<uint8_t>(norm, source);
    case camel::core::type::TypeCode::UInt16:
        return safeInteger<uint16_t>(norm, source);
    case camel::core::type::TypeCode::UInt32:
        return safeInteger<uint32_t>(norm, source);
    case camel::core::type::TypeCode::UInt64:
        return safeInteger<uint64_t>(norm, source);
    case camel::core::type::TypeCode::Float32:
        return safeFloat<float>(norm, source);
    case camel::core::type::TypeCode::Float64:
        return safeFloat<double>(norm, source);
    case camel::core::type::TypeCode::BFloat16:
        return safeHalf<BFloat16>(norm, source);
    case camel::core::type::TypeCode::Float16:
        return safeHalf<Float16>(norm, source);
    default: {
        const slot_t value = norm.slot(0);
        retainReturnedValue(value);
        return value;
    }
    }
}

slot_t __convert_checked__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    return camel::core::convertScalarSlot(norm.resultType()->code(), norm.code(0), norm.slot(0));
}

// The answer a conversion makes is its own value, except when the type gives back the operand it
// was handed (a conversion that changes nothing) or the element an operand array holds (a rank-zero
// array read as its element). Those two answers are already owned by an operand and take a
// reference of their own; a value the conversion made carries the reference it was made with.
static bool castAnswerComesFromOperand(
    slot_t answer, slot_t operand, const camel::core::type::Type *source,
    const camel::core::type::Type *target) {
    if (answer == operand) {
        return true;
    }
    if (source->code() != camel::core::type::TypeCode::Array ||
        target->code() == camel::core::type::TypeCode::Array) {
        return false;
    }
    const auto *array = fromSlot<const Array *>(operand);
    return array != nullptr && array->rank() == 0 && array->getSlot(0) == answer;
}

// A conversion as an ordinary operator (`cast::<T, U>` of `lib/std/prelude.cml`; plan 2.3,
// step 2). The CAST node's two facts were its own type -- the target -- and the type of its one
// input, and a call of an operator is given both: `resultType()` is the type the call's value has,
// `type(0)` the type of the operand it reads. So the answer is the type's own conversion, exactly
// what `runConversion` asked of the node (`lib/std/exec/shaped_operators.cpp`), and whether it was
// the checking conversion of a pair or a hand-on of the slot is the type's to say, not this
// kernel's.
slot_t __cast_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    camel::core::type::Type *target = norm.resultType();
    camel::core::type::Type *source = norm.type(0);
    GUARD(target != nullptr, "a conversion must state the type it produces.");
    GUARD(source != nullptr, "a conversion must state the type of its operand.");
    // A conversion the **program** wrote is a value check, and the check is the type's own: every
    // kind of target that states an `Unsafe` pair also states how to read the value -- an array
    // checks its element type and shape, a set or a map checks the values it holds (`castSlotFrom`
    // of the type) -- and the fault it raises where the value does not fit is the one the
    // declaration promised. So this kernel asks no safety table of its own and hands the value to
    // the type.
    //
    // It used to ask one: a pair the table does not call `Safe` raised
    // `InvalidArgument` here instead of reaching `castSlotFrom`. That is measurably wrong for the
    // pairs above -- an empty `[]` becoming a `Set<int>` and an `f32[...]` whose shape is only
    // known when it runs becoming an `f32[6]` are both `Unsafe` and both conversions the language
    // performs, and the rule refused 77 of them across `compile.collections` and
    // `compile.extent_expressions`. What that commit was after is a pair the type layer refuses
    // outright, and no program reaches one through `as` or `cast`: a pair with no conversion is
    // refused where the program is read (`DynamicCastForbidden`), and a primitive pair is refused
    // by the graph's own edge check.
    const slot_t operand = norm.slot(0);
    const slot_t value   = target->castSlotFrom(operand, source);
    if (castAnswerComesFromOperand(value, operand, source, target)) {
        retainReturnedValue(value);
    }
    return value;
}

// Entering, as an operator of its own (`enter::<T, U>` of `lib/std/prelude.cml`; design principles
// 7.1, "entering is not a conversion"). It performs the same step the conversion performs and
// differs in the one thing that matters: it does not ask the safety table. A conversion that is not
// `Safe` is a value check the program asked for, and `__cast_value__` above is where the program
// asked; this one is the step the *compiler* inserts to make two types meet, which always succeeds
// -- so there is no question here for a case to answer, and the `mayFault = false` the operator is
// registered with states the same thing from the other side.
//
// The `GUARD` is the builder's contract and not a fault a program can observe: the compiler inserts
// this call only where `Type::castEntersFrom` says the step cannot fail, so a call that reaches it
// with any other pair is a compiler that wrote something it may not write. `Type::castSlotFrom`'s
// own guard says the same about the step itself.
slot_t __enter_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    camel::core::type::Type *target = norm.resultType();
    camel::core::type::Type *source = norm.type(0);
    GUARD(target != nullptr, "an entering must state the type it enters.");
    GUARD(source != nullptr, "an entering must state the type of its operand.");
    GUARD(
        target->castEntersFrom(source),
        "'std:op/enter' is written only where the step cannot fail");
    const slot_t operand = norm.slot(0);
    const slot_t value   = target->castSlotFrom(operand, source);
    if (castAnswerComesFromOperand(value, operand, source, target)) {
        retainReturnedValue(value);
    }
    return value;
}
