// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "builtin.h"
#include "camel/builtin/operators/io.h"
#include "camel/core/context/frame.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/execute/fault_isolation.h"
#include "camel/utils/log.h"

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;

#include "../operators/array_convert.h"
#include "../operators/cast.h"
#include "../operators/collection.h"
#include "../operators/copy.h"
#include "../operators/enum.h"
#include "../operators/half_ops.h"
#include "../operators/macro.h"
#include "../operators/mem.h"
#include "../operators/ops.h"
#include "../operators/profiler.h"
#include "../operators/set_value.h"
#include "../operators/str.h"
#include "../operators/stream.h"
#include "../operators/struct.h"
#include "../operators/tagged.h"
#include "camel/core/operator_traits.h"

#include <string_view>
#include <unordered_set>

namespace {

using camel::core::type::TypeCode;

/// A conversion of the language: an operator that reads a `source` and writes a `target`.
///
/// The two types are written here, beside the operator's implementation, because they are
/// what the operator *is*. The registration hands them to the operator table
/// (`OperatorTable::declareConversion`), so a reader asks there whether an operator converts
/// and between which types, instead of decoding the letters of its URI: a conversion's rule
/// is filed under the operator its left side names (`camel/core/forward.h#ruleKeyOf`), and a
/// variable read whose result is a float is not a conversion.
struct ConversionRegistration {
    const char *name; // the URI in the builtin namespace: `op/itod`
    operator_t impl;
    TypeCode source;
    TypeCode target;
};

constexpr ConversionRegistration kConversions[] = {
    // A type name applied to a numeric array: the conversion of every element on its own.
    {"op/atoi", __atoi__, TypeCode::Array, TypeCode::Int32},
    {"op/atol", __atol__, TypeCode::Array, TypeCode::Int64},
    {"op/atof", __atof__, TypeCode::Array, TypeCode::Float32},
    {"op/atod", __atod__, TypeCode::Array, TypeCode::Float64},
    {"op/atobf", __atobf__, TypeCode::Array, TypeCode::BFloat16},
    {"op/atof6", __atof6__, TypeCode::Array, TypeCode::Float16},

    {"op/itoi", __itoi__, TypeCode::Int32, TypeCode::Int32},
    {"op/ltoi", __ltoi__, TypeCode::Int64, TypeCode::Int32},
    {"op/ftoi", __ftoi__, TypeCode::Float32, TypeCode::Int32},
    {"op/dtoi", __dtoi__, TypeCode::Float64, TypeCode::Int32},
    {"op/stoi", __stoi__, TypeCode::String, TypeCode::Int32},

    {"op/itol", __itol__, TypeCode::Int32, TypeCode::Int64},
    {"op/ltol", __ltol__, TypeCode::Int64, TypeCode::Int64},
    {"op/ftol", __ftol__, TypeCode::Float32, TypeCode::Int64},
    {"op/dtol", __dtol__, TypeCode::Float64, TypeCode::Int64},
    {"op/stol", __stol__, TypeCode::String, TypeCode::Int64},

    {"op/itof", __itof__, TypeCode::Int32, TypeCode::Float32},
    {"op/ltof", __ltof__, TypeCode::Int64, TypeCode::Float32},
    {"op/ftof", __ftof__, TypeCode::Float32, TypeCode::Float32},
    {"op/dtof", __dtof__, TypeCode::Float64, TypeCode::Float32},
    {"op/stof", __stof__, TypeCode::String, TypeCode::Float32},

    {"op/itod", __itod__, TypeCode::Int32, TypeCode::Float64},
    {"op/ltod", __ltod__, TypeCode::Int64, TypeCode::Float64},
    {"op/ftod", __ftod__, TypeCode::Float32, TypeCode::Float64},
    {"op/dtod", __dtod__, TypeCode::Float64, TypeCode::Float64},
    {"op/stod", __stod__, TypeCode::String, TypeCode::Float64},

    {"op/itoc", __itoc__, TypeCode::Int32, TypeCode::Complex64},
    {"op/ltoc", __ltoc__, TypeCode::Int64, TypeCode::Complex64},
    {"op/ftoc", __ftoc__, TypeCode::Float32, TypeCode::Complex64},
    {"op/dtoc", __dtoc__, TypeCode::Float64, TypeCode::Complex64},
    {"op/ctoc", __ctoc__, TypeCode::Complex64, TypeCode::Complex64},
    {"op/ztoc", __ztoc__, TypeCode::Complex128, TypeCode::Complex64},

    {"op/itoz", __itoz__, TypeCode::Int32, TypeCode::Complex128},
    {"op/ltoz", __ltoz__, TypeCode::Int64, TypeCode::Complex128},
    {"op/ftoz", __ftoz__, TypeCode::Float32, TypeCode::Complex128},
    {"op/dtoz", __dtoz__, TypeCode::Float64, TypeCode::Complex128},
    {"op/ctoz", __ctoz__, TypeCode::Complex64, TypeCode::Complex128},
    {"op/ztoz", __ztoz__, TypeCode::Complex128, TypeCode::Complex128},

    // bf16 and f16 are floating types of the language with a written conversion of their
    // own (design principles 7.3): `bf16(x)`, `f16(x)` and `x as bf16` round to nearest with
    // ties to even once and need no numeric permission. `bf` is bf16 and `f6` is f16.
    {"op/itobf", __itobf__, TypeCode::Int32, TypeCode::BFloat16},
    {"op/ltobf", __ltobf__, TypeCode::Int64, TypeCode::BFloat16},
    {"op/ftobf", __ftobf__, TypeCode::Float32, TypeCode::BFloat16},
    {"op/dtobf", __dtobf__, TypeCode::Float64, TypeCode::BFloat16},
    {"op/bftobf", __bftobf__, TypeCode::BFloat16, TypeCode::BFloat16},
    {"op/stobf", __stobf__, TypeCode::String, TypeCode::BFloat16},

    {"op/itof6", __itof6__, TypeCode::Int32, TypeCode::Float16},
    {"op/ltof6", __ltof6__, TypeCode::Int64, TypeCode::Float16},
    {"op/ftof6", __ftof6__, TypeCode::Float32, TypeCode::Float16},
    {"op/dtof6", __dtof6__, TypeCode::Float64, TypeCode::Float16},
    {"op/f6tof6", __f6tof6__, TypeCode::Float16, TypeCode::Float16},
    {"op/stof6", __stof6__, TypeCode::String, TypeCode::Float16},

    {"op/bftoi", __bftoi__, TypeCode::BFloat16, TypeCode::Int32},
    {"op/bftol", __bftol__, TypeCode::BFloat16, TypeCode::Int64},
    {"op/bftof", __bftof__, TypeCode::BFloat16, TypeCode::Float32},
    {"op/bftod", __bftod__, TypeCode::BFloat16, TypeCode::Float64},

    {"op/f6toi", __f6toi__, TypeCode::Float16, TypeCode::Int32},
    {"op/f6tol", __f6tol__, TypeCode::Float16, TypeCode::Int64},
    {"op/f6tof", __f6tof__, TypeCode::Float16, TypeCode::Float32},
    {"op/f6tod", __f6tod__, TypeCode::Float16, TypeCode::Float64},

    // i8 target, sources not already above.
    {"op/i8toi8", __same_value__, TypeCode::Int8, TypeCode::Int8},
    {"op/i16toi8", __convert_checked__, TypeCode::Int16, TypeCode::Int8},
    {"op/i32toi8", __convert_checked__, TypeCode::Int32, TypeCode::Int8},
    {"op/i64toi8", __convert_checked__, TypeCode::Int64, TypeCode::Int8},
    {"op/u8toi8", __convert_checked__, TypeCode::UInt8, TypeCode::Int8},
    {"op/u16toi8", __convert_checked__, TypeCode::UInt16, TypeCode::Int8},
    {"op/u32toi8", __convert_checked__, TypeCode::UInt32, TypeCode::Int8},
    {"op/u64toi8", __convert_checked__, TypeCode::UInt64, TypeCode::Int8},
    {"op/f32toi8", __convert_checked__, TypeCode::Float32, TypeCode::Int8},
    {"op/f64toi8", __convert_checked__, TypeCode::Float64, TypeCode::Int8},
    {"op/bf16toi8", __convert_checked__, TypeCode::BFloat16, TypeCode::Int8},
    {"op/f16toi8", __convert_checked__, TypeCode::Float16, TypeCode::Int8},
    {"op/stringtoi8", __convert_checked__, TypeCode::String, TypeCode::Int8},
    {"op/booltoi8", __convert_safe__, TypeCode::Bool, TypeCode::Int8},

    // i16 target, sources not already above.
    {"op/i8toi16", __convert_safe__, TypeCode::Int8, TypeCode::Int16},
    {"op/i16toi16", __same_value__, TypeCode::Int16, TypeCode::Int16},
    {"op/i32toi16", __convert_checked__, TypeCode::Int32, TypeCode::Int16},
    {"op/i64toi16", __convert_checked__, TypeCode::Int64, TypeCode::Int16},
    {"op/u8toi16", __convert_checked__, TypeCode::UInt8, TypeCode::Int16},
    {"op/u16toi16", __convert_checked__, TypeCode::UInt16, TypeCode::Int16},
    {"op/u32toi16", __convert_checked__, TypeCode::UInt32, TypeCode::Int16},
    {"op/u64toi16", __convert_checked__, TypeCode::UInt64, TypeCode::Int16},
    {"op/f32toi16", __convert_checked__, TypeCode::Float32, TypeCode::Int16},
    {"op/f64toi16", __convert_checked__, TypeCode::Float64, TypeCode::Int16},
    {"op/bf16toi16", __convert_checked__, TypeCode::BFloat16, TypeCode::Int16},
    {"op/f16toi16", __convert_checked__, TypeCode::Float16, TypeCode::Int16},
    {"op/stringtoi16", __convert_checked__, TypeCode::String, TypeCode::Int16},
    {"op/booltoi16", __convert_safe__, TypeCode::Bool, TypeCode::Int16},

    // i32 target, sources not already above.
    {"op/i8toi32", __convert_safe__, TypeCode::Int8, TypeCode::Int32},
    {"op/i16toi32", __convert_safe__, TypeCode::Int16, TypeCode::Int32},
    {"op/u8toi32", __convert_checked__, TypeCode::UInt8, TypeCode::Int32},
    {"op/u16toi32", __convert_checked__, TypeCode::UInt16, TypeCode::Int32},
    {"op/u32toi32", __convert_checked__, TypeCode::UInt32, TypeCode::Int32},
    {"op/u64toi32", __convert_checked__, TypeCode::UInt64, TypeCode::Int32},
    {"op/booltoi32", __convert_safe__, TypeCode::Bool, TypeCode::Int32},

    // int target, sources not already above.
    {"op/i8toi64", __convert_safe__, TypeCode::Int8, TypeCode::Int64},
    {"op/i16toi64", __convert_safe__, TypeCode::Int16, TypeCode::Int64},
    {"op/u8toi64", __convert_checked__, TypeCode::UInt8, TypeCode::Int64},
    {"op/u16toi64", __convert_checked__, TypeCode::UInt16, TypeCode::Int64},
    {"op/u32toi64", __convert_checked__, TypeCode::UInt32, TypeCode::Int64},
    {"op/u64toi64", __convert_checked__, TypeCode::UInt64, TypeCode::Int64},
    {"op/booltoi64", __convert_safe__, TypeCode::Bool, TypeCode::Int64},

    // u8 target, sources not already above.
    {"op/i8tou8", __convert_checked__, TypeCode::Int8, TypeCode::UInt8},
    {"op/i16tou8", __convert_checked__, TypeCode::Int16, TypeCode::UInt8},
    {"op/i32tou8", __convert_checked__, TypeCode::Int32, TypeCode::UInt8},
    {"op/i64tou8", __convert_checked__, TypeCode::Int64, TypeCode::UInt8},
    {"op/u8tou8", __same_value__, TypeCode::UInt8, TypeCode::UInt8},
    {"op/u16tou8", __convert_checked__, TypeCode::UInt16, TypeCode::UInt8},
    {"op/u32tou8", __convert_checked__, TypeCode::UInt32, TypeCode::UInt8},
    {"op/u64tou8", __convert_checked__, TypeCode::UInt64, TypeCode::UInt8},
    {"op/f32tou8", __convert_checked__, TypeCode::Float32, TypeCode::UInt8},
    {"op/f64tou8", __convert_checked__, TypeCode::Float64, TypeCode::UInt8},
    {"op/bf16tou8", __convert_checked__, TypeCode::BFloat16, TypeCode::UInt8},
    {"op/f16tou8", __convert_checked__, TypeCode::Float16, TypeCode::UInt8},
    {"op/stringtou8", __convert_checked__, TypeCode::String, TypeCode::UInt8},
    {"op/booltou8", __convert_safe__, TypeCode::Bool, TypeCode::UInt8},

    // u16 target, sources not already above.
    {"op/i8tou16", __convert_checked__, TypeCode::Int8, TypeCode::UInt16},
    {"op/i16tou16", __convert_checked__, TypeCode::Int16, TypeCode::UInt16},
    {"op/i32tou16", __convert_checked__, TypeCode::Int32, TypeCode::UInt16},
    {"op/i64tou16", __convert_checked__, TypeCode::Int64, TypeCode::UInt16},
    {"op/u8tou16", __convert_safe__, TypeCode::UInt8, TypeCode::UInt16},
    {"op/u16tou16", __same_value__, TypeCode::UInt16, TypeCode::UInt16},
    {"op/u32tou16", __convert_checked__, TypeCode::UInt32, TypeCode::UInt16},
    {"op/u64tou16", __convert_checked__, TypeCode::UInt64, TypeCode::UInt16},
    {"op/f32tou16", __convert_checked__, TypeCode::Float32, TypeCode::UInt16},
    {"op/f64tou16", __convert_checked__, TypeCode::Float64, TypeCode::UInt16},
    {"op/bf16tou16", __convert_checked__, TypeCode::BFloat16, TypeCode::UInt16},
    {"op/f16tou16", __convert_checked__, TypeCode::Float16, TypeCode::UInt16},
    {"op/stringtou16", __convert_checked__, TypeCode::String, TypeCode::UInt16},
    {"op/booltou16", __convert_safe__, TypeCode::Bool, TypeCode::UInt16},

    // u32 target, sources not already above.
    {"op/i8tou32", __convert_checked__, TypeCode::Int8, TypeCode::UInt32},
    {"op/i16tou32", __convert_checked__, TypeCode::Int16, TypeCode::UInt32},
    {"op/i32tou32", __convert_checked__, TypeCode::Int32, TypeCode::UInt32},
    {"op/i64tou32", __convert_checked__, TypeCode::Int64, TypeCode::UInt32},
    {"op/u8tou32", __convert_safe__, TypeCode::UInt8, TypeCode::UInt32},
    {"op/u16tou32", __convert_safe__, TypeCode::UInt16, TypeCode::UInt32},
    {"op/u32tou32", __same_value__, TypeCode::UInt32, TypeCode::UInt32},
    {"op/u64tou32", __convert_checked__, TypeCode::UInt64, TypeCode::UInt32},
    {"op/f32tou32", __convert_checked__, TypeCode::Float32, TypeCode::UInt32},
    {"op/f64tou32", __convert_checked__, TypeCode::Float64, TypeCode::UInt32},
    {"op/bf16tou32", __convert_checked__, TypeCode::BFloat16, TypeCode::UInt32},
    {"op/f16tou32", __convert_checked__, TypeCode::Float16, TypeCode::UInt32},
    {"op/stringtou32", __convert_checked__, TypeCode::String, TypeCode::UInt32},
    {"op/booltou32", __convert_safe__, TypeCode::Bool, TypeCode::UInt32},

    // u64 target, sources not already above.
    {"op/i8tou64", __convert_checked__, TypeCode::Int8, TypeCode::UInt64},
    {"op/i16tou64", __convert_checked__, TypeCode::Int16, TypeCode::UInt64},
    {"op/i32tou64", __convert_checked__, TypeCode::Int32, TypeCode::UInt64},
    {"op/i64tou64", __convert_checked__, TypeCode::Int64, TypeCode::UInt64},
    {"op/u8tou64", __convert_safe__, TypeCode::UInt8, TypeCode::UInt64},
    {"op/u16tou64", __convert_safe__, TypeCode::UInt16, TypeCode::UInt64},
    {"op/u32tou64", __convert_safe__, TypeCode::UInt32, TypeCode::UInt64},
    {"op/u64tou64", __same_value__, TypeCode::UInt64, TypeCode::UInt64},
    {"op/f32tou64", __convert_checked__, TypeCode::Float32, TypeCode::UInt64},
    {"op/f64tou64", __convert_checked__, TypeCode::Float64, TypeCode::UInt64},
    {"op/bf16tou64", __convert_checked__, TypeCode::BFloat16, TypeCode::UInt64},
    {"op/f16tou64", __convert_checked__, TypeCode::Float16, TypeCode::UInt64},
    {"op/stringtou64", __convert_checked__, TypeCode::String, TypeCode::UInt64},
    {"op/booltou64", __convert_safe__, TypeCode::Bool, TypeCode::UInt64},

    // f32 target, sources not already above.
    {"op/i8tof32", __convert_safe__, TypeCode::Int8, TypeCode::Float32},
    {"op/i16tof32", __convert_safe__, TypeCode::Int16, TypeCode::Float32},
    {"op/u8tof32", __convert_safe__, TypeCode::UInt8, TypeCode::Float32},
    {"op/u16tof32", __convert_safe__, TypeCode::UInt16, TypeCode::Float32},
    {"op/u32tof32", __convert_safe__, TypeCode::UInt32, TypeCode::Float32},
    {"op/u64tof32", __convert_safe__, TypeCode::UInt64, TypeCode::Float32},
    {"op/booltof32", __convert_safe__, TypeCode::Bool, TypeCode::Float32},

    // float target, sources not already above.
    {"op/i8tof64", __convert_safe__, TypeCode::Int8, TypeCode::Float64},
    {"op/i16tof64", __convert_safe__, TypeCode::Int16, TypeCode::Float64},
    {"op/u8tof64", __convert_safe__, TypeCode::UInt8, TypeCode::Float64},
    {"op/u16tof64", __convert_safe__, TypeCode::UInt16, TypeCode::Float64},
    {"op/u32tof64", __convert_safe__, TypeCode::UInt32, TypeCode::Float64},
    {"op/u64tof64", __convert_safe__, TypeCode::UInt64, TypeCode::Float64},
    {"op/booltof64", __convert_safe__, TypeCode::Bool, TypeCode::Float64},

    // bf16 target, sources not already above.
    {"op/i8tobf16", __convert_safe__, TypeCode::Int8, TypeCode::BFloat16},
    {"op/i16tobf16", __convert_safe__, TypeCode::Int16, TypeCode::BFloat16},
    {"op/u8tobf16", __convert_safe__, TypeCode::UInt8, TypeCode::BFloat16},
    {"op/u16tobf16", __convert_safe__, TypeCode::UInt16, TypeCode::BFloat16},
    {"op/u32tobf16", __convert_safe__, TypeCode::UInt32, TypeCode::BFloat16},
    {"op/u64tobf16", __convert_safe__, TypeCode::UInt64, TypeCode::BFloat16},
    {"op/booltobf16", __convert_safe__, TypeCode::Bool, TypeCode::BFloat16},
    {"op/f16tobf16", __convert_safe__, TypeCode::Float16, TypeCode::BFloat16},

    // f16 target, sources not already above.
    {"op/i8tof16", __convert_safe__, TypeCode::Int8, TypeCode::Float16},
    {"op/i16tof16", __convert_safe__, TypeCode::Int16, TypeCode::Float16},
    {"op/u8tof16", __convert_safe__, TypeCode::UInt8, TypeCode::Float16},
    {"op/u16tof16", __convert_safe__, TypeCode::UInt16, TypeCode::Float16},
    {"op/u32tof16", __convert_safe__, TypeCode::UInt32, TypeCode::Float16},
    {"op/u64tof16", __convert_safe__, TypeCode::UInt64, TypeCode::Float16},
    {"op/booltof16", __convert_safe__, TypeCode::Bool, TypeCode::Float16},
    {"op/bf16tof16", __convert_safe__, TypeCode::BFloat16, TypeCode::Float16},

    // The six integer widths applied to a numeric array.
    {"op/arraytoi8", __array_to_int__, TypeCode::Array, TypeCode::Int8},
    {"op/arraytoi16", __array_to_int__, TypeCode::Array, TypeCode::Int16},
    {"op/arraytou8", __array_to_int__, TypeCode::Array, TypeCode::UInt8},
    {"op/arraytou16", __array_to_int__, TypeCode::Array, TypeCode::UInt16},
    {"op/arraytou32", __array_to_int__, TypeCode::Array, TypeCode::UInt32},
    {"op/arraytou64", __array_to_int__, TypeCode::Array, TypeCode::UInt64},
    {"op/atos", __atos__, TypeCode::Array, TypeCode::String},
};

/// The operators the builtin executor implements, by URI in the builtin namespace. The
/// conversions are added from kConversions, which is also where their types are written.
std::unordered_map<std::string, operator_t> makeOpsImplMap() {
    std::unordered_map<std::string, operator_t> map = {
        // The scalar operations of the two reduced-precision floating types (design principles
        // 7.3): each widens its operands to f32, computes there and rounds the result once into
        // the element type, which is what a bf16 or f16 value is a member of. `bf` is bf16 and
        // `f6` is f16.
        {"op/eq_bf", __builtin__eq__},
        {"op/eq_f6", __builtin__eq__},
        {"op/lt_bf", __builtin__lt_bf__},
        {"op/le_bf", __builtin__le_bf__},
        {"op/gt_bf", __builtin__gt_bf__},
        {"op/ge_bf", __builtin__ge_bf__},
        {"op/lt_f6", __builtin__lt_f6__},
        {"op/le_f6", __builtin__le_f6__},
        {"op/gt_f6", __builtin__gt_f6__},
        {"op/ge_f6", __builtin__ge_f6__},
        {"op/add_bf", __builtin__add_bfbf__},
        {"op/sub_bf", __builtin__sub_bfbf__},
        {"op/mul_bf", __builtin__mul_bfbf__},
        {"op/div_bf", __builtin__div_bfbf__},
        {"op/pow_bf", __builtin__pow_bfbf__},
        {"op/neg_bf", __builtin__neg_bf__},
        {"op/add_f6", __builtin__add_f6f6__},
        {"op/sub_f6", __builtin__sub_f6f6__},
        {"op/mul_f6", __builtin__mul_f6f6__},
        {"op/div_f6", __builtin__div_f6f6__},
        {"op/pow_f6", __builtin__pow_f6f6__},
        {"op/neg_f6", __builtin__neg_f6__},
        {"op/assn_add_bf", __builtin__assn_add_bf__},
        {"op/assn_sub_bf", __builtin__assn_sub_bf__},
        {"op/assn_mul_bf", __builtin__assn_mul_bf__},
        {"op/assn_div_bf", __builtin__assn_div_bf__},
        {"op/assn_pow_bf", __builtin__assn_pow_bf__},
        {"op/assn_add_f6", __builtin__assn_add_f6__},
        {"op/assn_sub_f6", __builtin__assn_sub_f6__},
        {"op/assn_mul_f6", __builtin__assn_mul_f6__},
        {"op/assn_div_f6", __builtin__assn_div_f6__},
        {"op/assn_pow_f6", __builtin__assn_pow_f6__},

        // diagnostics
        {"op/mem_blocks", __builtin__mem_blocks__},
        {"op/mem_collect", __builtin__mem_collect__},
        // `xs->append<v>` written by the loop-state rewrite; not a group a program can name.
        {"struct/append_arr_owned", __append_owned_arr__},
        // The private copy of an array a rewritten loop starts from; likewise internal.
        {"struct/copy_arr", __copy_arr__},

        // ops
        {"op/assn_i", __builtin__assn__},
        {"op/assn_l", __builtin__assn__},
        {"op/assn_f", __builtin__assn__},
        {"op/assn_d", __builtin__assn__},
        {"op/assn_c", __builtin__assn__},
        {"op/assn_z", __builtin__assn__},
        {"op/assn_s", __builtin__assn__},
        {"op/assn_b", __builtin__assn__},
        {"op/assn", __builtin__assn__},

        // The `set` operators a path assignment lowers to (Builder::pathAssignmentOf) and the
        // in-place form of the element set, which only the compiler names.
        {"op/set_field", __builtin__set_field__},
        {"op/set_index", __builtin__set_index__},
        {"op/set_index_in_place", __builtin__set_index_in_place__},

        {"op/assn_add_i", __builtin__assn_add_i__},
        {"op/assn_add_l", __builtin__assn_add_l__},
        {"op/assn_add_i8", __builtin__assn_add_int__},
        {"op/assn_add_i16", __builtin__assn_add_int__},
        {"op/assn_add_u8", __builtin__assn_add_int__},
        {"op/assn_add_u16", __builtin__assn_add_int__},
        {"op/assn_add_u32", __builtin__assn_add_int__},
        {"op/assn_add_u64", __builtin__assn_add_int__},
        {"op/assn_add_f", __builtin__assn_add_f__},
        {"op/assn_add_d", __builtin__assn_add_d__},
        {"op/assn_add_c", __builtin__assn_add_c__},
        {"op/assn_add_z", __builtin__assn_add_z__},
        {"op/assn_add_s", __builtin__assn_add_s__},

        {"op/assn_sub_i", __builtin__assn_sub_i__},
        {"op/assn_sub_l", __builtin__assn_sub_l__},
        {"op/assn_sub_i8", __builtin__assn_sub_int__},
        {"op/assn_sub_i16", __builtin__assn_sub_int__},
        {"op/assn_sub_u8", __builtin__assn_sub_int__},
        {"op/assn_sub_u16", __builtin__assn_sub_int__},
        {"op/assn_sub_u32", __builtin__assn_sub_int__},
        {"op/assn_sub_u64", __builtin__assn_sub_int__},
        {"op/assn_sub_f", __builtin__assn_sub_f__},
        {"op/assn_sub_d", __builtin__assn_sub_d__},
        {"op/assn_sub_c", __builtin__assn_sub_c__},
        {"op/assn_sub_z", __builtin__assn_sub_z__},

        {"op/assn_mul_i", __builtin__assn_mul_i__},
        {"op/assn_mul_l", __builtin__assn_mul_l__},
        {"op/assn_mul_i8", __builtin__assn_mul_int__},
        {"op/assn_mul_i16", __builtin__assn_mul_int__},
        {"op/assn_mul_u8", __builtin__assn_mul_int__},
        {"op/assn_mul_u16", __builtin__assn_mul_int__},
        {"op/assn_mul_u32", __builtin__assn_mul_int__},
        {"op/assn_mul_u64", __builtin__assn_mul_int__},
        {"op/assn_mul_f", __builtin__assn_mul_f__},
        {"op/assn_mul_d", __builtin__assn_mul_d__},
        {"op/assn_mul_c", __builtin__assn_mul_c__},
        {"op/assn_mul_z", __builtin__assn_mul_z__},

        {"op/assn_div_i", __builtin__assn_div_i__},
        {"op/assn_div_l", __builtin__assn_div_l__},
        {"op/assn_div_i8", __builtin__assn_div_int__},
        {"op/assn_div_i16", __builtin__assn_div_int__},
        {"op/assn_div_u8", __builtin__assn_div_int__},
        {"op/assn_div_u16", __builtin__assn_div_int__},
        {"op/assn_div_u32", __builtin__assn_div_int__},
        {"op/assn_div_u64", __builtin__assn_div_int__},
        {"op/assn_div_f", __builtin__assn_div_f__},
        {"op/assn_div_d", __builtin__assn_div_d__},
        {"op/assn_div_c", __builtin__assn_div_c__},
        {"op/assn_div_z", __builtin__assn_div_z__},

        {"op/assn_mod_i", __builtin__assn_mod_i__},
        {"op/assn_mod_l", __builtin__assn_mod_l__},
        {"op/assn_mod_i8", __builtin__assn_mod_int__},
        {"op/assn_mod_i16", __builtin__assn_mod_int__},
        {"op/assn_mod_u8", __builtin__assn_mod_int__},
        {"op/assn_mod_u16", __builtin__assn_mod_int__},
        {"op/assn_mod_u32", __builtin__assn_mod_int__},
        {"op/assn_mod_u64", __builtin__assn_mod_int__},

        {"op/assn_pow_i", __builtin__assn_pow_i__},
        {"op/assn_pow_l", __builtin__assn_pow_l__},
        {"op/assn_pow_i8", __builtin__assn_pow_int__},
        {"op/assn_pow_i16", __builtin__assn_pow_int__},
        {"op/assn_pow_u8", __builtin__assn_pow_int__},
        {"op/assn_pow_u16", __builtin__assn_pow_int__},
        {"op/assn_pow_u32", __builtin__assn_pow_int__},
        {"op/assn_pow_u64", __builtin__assn_pow_int__},
        {"op/assn_pow_f", __builtin__assn_pow_f__},
        {"op/assn_pow_d", __builtin__assn_pow_d__},
        {"op/assn_pow_c", __builtin__assn_pow_c__},
        {"op/assn_pow_c_i", __builtin__assn_pow_c__},
        {"op/assn_pow_c_l", __builtin__assn_pow_c__},
        {"op/assn_pow_z", __builtin__assn_pow_z__},
        {"op/assn_pow_z_i", __builtin__assn_pow_z__},
        {"op/assn_pow_z_l", __builtin__assn_pow_z__},

        {"op/assn_and", __builtin__assn_and__},
        {"op/assn_or", __builtin__assn_or__},

        {"op/and", __builtin__and__},
        {"op/or", __builtin__or__},

        {"op/eq_i", __builtin__eq__},
        {"op/eq_l", __builtin__eq__},
        {"op/eq_i8", __builtin__eq__},
        {"op/eq_i16", __builtin__eq__},
        {"op/eq_u8", __builtin__eq__},
        {"op/eq_u16", __builtin__eq__},
        {"op/eq_u32", __builtin__eq__},
        {"op/eq_u64", __builtin__eq__},
        {"op/eq_f", __builtin__eq__},
        {"op/eq_d", __builtin__eq__},
        {"op/eq_b", __builtin__eq__},
        {"op/eq_s", __builtin__eq__},
        {"op/eq_c", __builtin__eq__},
        {"op/eq_z", __builtin__eq__},
        {"op/eq", __builtin__eq__},

        {"op/ne", __builtin__ne__},

        {"op/lt_i", __builtin__lt__<Int32>},
        {"op/lt_l", __builtin__lt__<Int64>},
        {"op/lt_i8", __builtin__lt__<Int8>},
        {"op/lt_i16", __builtin__lt__<Int16>},
        {"op/lt_u8", __builtin__lt__<UInt8>},
        {"op/lt_u16", __builtin__lt__<UInt16>},
        {"op/lt_u32", __builtin__lt__<UInt32>},
        {"op/lt_u64", __builtin__lt__<UInt64>},
        {"op/lt_f", __builtin__lt__<Float32>},
        {"op/lt_d", __builtin__lt__<Float64>},
        {"op/lt_s", __builtin__lt_s__},

        {"op/le_i", __builtin__le__<Int32>},
        {"op/le_l", __builtin__le__<Int64>},
        {"op/le_i8", __builtin__le__<Int8>},
        {"op/le_i16", __builtin__le__<Int16>},
        {"op/le_u8", __builtin__le__<UInt8>},
        {"op/le_u16", __builtin__le__<UInt16>},
        {"op/le_u32", __builtin__le__<UInt32>},
        {"op/le_u64", __builtin__le__<UInt64>},
        {"op/le_f", __builtin__le__<Float32>},
        {"op/le_d", __builtin__le__<Float64>},
        {"op/le_s", __builtin__le_s__},

        {"op/gt_i", __builtin__gt__<Int32>},
        {"op/gt_l", __builtin__gt__<Int64>},
        {"op/gt_i8", __builtin__gt__<Int8>},
        {"op/gt_i16", __builtin__gt__<Int16>},
        {"op/gt_u8", __builtin__gt__<UInt8>},
        {"op/gt_u16", __builtin__gt__<UInt16>},
        {"op/gt_u32", __builtin__gt__<UInt32>},
        {"op/gt_u64", __builtin__gt__<UInt64>},
        {"op/gt_f", __builtin__gt__<Float32>},
        {"op/gt_d", __builtin__gt__<Float64>},
        {"op/gt_s", __builtin__gt_s__},

        {"op/ge_i", __builtin__ge__<Int32>},
        {"op/ge_l", __builtin__ge__<Int64>},
        {"op/ge_i8", __builtin__ge__<Int8>},
        {"op/ge_i16", __builtin__ge__<Int16>},
        {"op/ge_u8", __builtin__ge__<UInt8>},
        {"op/ge_u16", __builtin__ge__<UInt16>},
        {"op/ge_u32", __builtin__ge__<UInt32>},
        {"op/ge_u64", __builtin__ge__<UInt64>},
        {"op/ge_f", __builtin__ge__<Float32>},
        {"op/ge_d", __builtin__ge__<Float64>},
        {"op/ge_s", __builtin__ge_s__},

        {"op/add_i", __builtin__add_ii__},
        {"op/add_l", __builtin__add_ll__},
        {"op/add_i8", __builtin__add_int__},
        {"op/add_i16", __builtin__add_int__},
        {"op/add_u8", __builtin__add_int__},
        {"op/add_u16", __builtin__add_int__},
        {"op/add_u32", __builtin__add_int__},
        {"op/add_u64", __builtin__add_int__},
        {"op/add_f", __builtin__add_ff__},
        {"op/add_d", __builtin__add_dd__},
        {"op/add_s", __builtin__add_ss__},
        {"op/add_c", __builtin__add_cc__},
        {"op/add_z", __builtin__add_zz__},

        {"op/sub_i", __builtin__sub_ii__},
        {"op/sub_l", __builtin__sub_ll__},
        {"op/sub_i8", __builtin__sub_int__},
        {"op/sub_i16", __builtin__sub_int__},
        {"op/sub_u8", __builtin__sub_int__},
        {"op/sub_u16", __builtin__sub_int__},
        {"op/sub_u32", __builtin__sub_int__},
        {"op/sub_u64", __builtin__sub_int__},
        {"op/sub_f", __builtin__sub_ff__},
        {"op/sub_d", __builtin__sub_dd__},
        {"op/sub_c", __builtin__sub_cc__},
        {"op/sub_z", __builtin__sub_zz__},

        {"op/mul_i", __builtin__mul__},
        {"op/mul_l", __builtin__mul__},
        {"op/mul_i8", __builtin__mul__},
        {"op/mul_i16", __builtin__mul__},
        {"op/mul_u8", __builtin__mul__},
        {"op/mul_u16", __builtin__mul__},
        {"op/mul_u32", __builtin__mul__},
        {"op/mul_u64", __builtin__mul__},
        {"op/mul_f", __builtin__mul__},
        {"op/mul_d", __builtin__mul__},
        {"op/mul_c", __builtin__mul_cc__},
        {"op/mul_z", __builtin__mul_zz__},
        {"op/mul", __builtin__mul__},

        {"op/div_i", __builtin__div__},
        {"op/div_l", __builtin__div__},
        {"op/div_i8", __builtin__div__},
        {"op/div_i16", __builtin__div__},
        {"op/div_u8", __builtin__div__},
        {"op/div_u16", __builtin__div__},
        {"op/div_u32", __builtin__div__},
        {"op/div_u64", __builtin__div__},
        {"op/div_f", __builtin__div_f__},
        {"op/div_d", __builtin__div_d__},
        {"op/div_c", __builtin__div_cc__},
        {"op/div_z", __builtin__div_zz__},
        {"op/div", __builtin__div__},

        {"op/mod_i", __builtin__mod__},
        {"op/mod_l", __builtin__mod__},
        {"op/mod_i8", __builtin__mod__},
        {"op/mod_i16", __builtin__mod__},
        {"op/mod_u8", __builtin__mod__},
        {"op/mod_u16", __builtin__mod__},
        {"op/mod_u32", __builtin__mod__},
        {"op/mod_u64", __builtin__mod__},
        {"op/mod", __builtin__mod__},

        {"op/pow_i", __builtin__pow__},
        {"op/pow_l", __builtin__pow__},
        {"op/pow_i8", __builtin__pow__},
        {"op/pow_i16", __builtin__pow__},
        {"op/pow_u8", __builtin__pow__},
        {"op/pow_u16", __builtin__pow__},
        {"op/pow_u32", __builtin__pow__},
        {"op/pow_u64", __builtin__pow__},
        {"op/pow_f", __builtin__pow__},
        {"op/pow_d", __builtin__pow__},
        {"op/pow_c", __builtin__pow_c__},
        {"op/pow_c_i", __builtin__pow_c__},
        {"op/pow_c_l", __builtin__pow_c__},
        {"op/pow_z", __builtin__pow_z__},
        {"op/pow_z_i", __builtin__pow_z__},
        {"op/pow_z_l", __builtin__pow_z__},
        {"op/pow", __builtin__pow__},

        {"op/idx_arr", __builtin__idx__},
        {"op/idx_str", __builtin__idx__},
        {"op/idx_take", __idx_take_arr__},
        {"op/slice_sub", __slice_sub__},
        {"op/slice_str", __slice_str__},
        {"op/slice_bytes", __slice_bytes__},
        {"struct/len_bytes", __len_bytes__},
        {"op/add_bytes", __add_bytes__},
        {"op/eq_bytes", __eq_bytes__},

        {"op/not", __builtin__not__},

        {"op/neg_i", __builtin__neg__},
        {"op/neg_l", __builtin__neg__},
        {"op/neg_i8", __builtin__neg__},
        {"op/neg_i16", __builtin__neg__},
        {"op/neg_u8", __builtin__neg__},
        {"op/neg_u16", __builtin__neg__},
        {"op/neg_u32", __builtin__neg__},
        {"op/neg_u64", __builtin__neg__},
        {"op/neg_f", __builtin__neg__},
        {"op/neg_d", __builtin__neg__},
        {"op/neg_c", __builtin__neg_c__},
        {"op/neg_z", __builtin__neg_z__},

        {"op/inv_i", __builtin__inv__},
        {"op/inv_l", __builtin__inv__},
        {"op/inv_i8", __builtin__inv__},
        {"op/inv_i16", __builtin__inv__},
        {"op/inv_u8", __builtin__inv__},
        {"op/inv_u16", __builtin__inv__},
        {"op/inv_u32", __builtin__inv__},
        {"op/inv_u64", __builtin__inv__},

        // IO (built-in input/print/println/eprintln)
        {"io/print", __op_print__},
        {"io/println", __op_println__},
        {"io/eprintln", __op_eprintln__},

        // string
        {"str/format", __format__},

        {"str/join", __join__},

        // struct
        {"struct/len_str", __len_str__},
        {"struct/iter_str", __iter_str__},
        {"struct/len_arr", __len_arr__},
        {"struct/zip", __zip__},

        {"struct/last_arr", __last_arr__},

        {"struct/is_empty_arr", __is_empty_arr__},

        {"struct/range", __range__},

        // The range as its own value, the record `Range` the interval `a..b` is.
        {"range/to_range", __to_range__},

        // The integers a step names, as an array: the form the compiler builds where it needs an
        // array (the reverse walk of a transposed loop, `:range/ints`). No declaration names it and
        // no call form reaches it, so it is not a name of the language -- `to_array` is.
        {"range/ints", __range_ints__},

        {"struct/concat_arr", __concat_arr__},

        {"struct/append_arr", __append_arr__},

        {"struct/contains_arr", __contains_arr__},
        {"struct/contains_str", __contains_str__},

        // Tangent arrays, inserted by autodiff into gradient graphs, never written by a program.
        {"tangent/add_arr", __tangent_add_arr__},
        {"tangent/zeros_arr", __tangent_zeros_arr__},
        {"tangent/zeros_n", __tangent_zeros_n__},
        {"tangent/scatter_add_arr", __tangent_scatter_add_arr__},
        {"tangent/scatter_slice_arr", __tangent_scatter_slice_arr__},
        {"tangent/scatter_take_arr", __tangent_scatter_take_arr__},
        {"tangent/init_arr", __tangent_init_arr__},
        {"tangent/last_arr", __tangent_last_arr__},

        // profiler
        {"profiler/begin", __profiler_begin__},
        {"profiler/end", __profiler_end__},
        {"profiler/instant", __profiler_instant__},
        {"profiler/enable", __profiler_enable__},

        // macro
        {"macro/cmp", __cmp__},

        // Tagged forms T? and T! (operators/tagged.h). All are under op/: pure.
        {"op/tag_is_null", __is_null__},
        {"op/tag_null_value", __null_value__},
        // The checked unwrap: pure, and the one of the group that faults (a null where the tag has
        // already been read is the compiler's own defect; operators/tagged.cpp).
        {"op/tag_unwrap", __unwrap__},
        {"op/tag_is_error", __is_error__},
        {"op/tag_error_value", __error_value__},
        {"op/tag_error_info", __error_info__},
        {"op/tag_throw", __throw__},
        {"op/error_new", __error_new__},
        // The program's own premise check: it faults, so it is no pure operator.
        {"op/fail", __fail__},
        {"op/parse_int", __parse_int__},
        {"op/parse_float", __parse_float__},

        // The enum (operators/enum.h). All are under enum/: pure.
        {"enum/make", __enum_make__},
        {"enum/tag", __enum_tag__},
        {"enum/field", __enum_field__},

        // Map and Set (operators/collection.h). All are under coll/: pure.
        {"coll/map_idx", __coll_map_idx__},
        {"coll/map_get", __coll_map_get__},
        {"coll/map_get_or", __coll_map_get_or__},
        {"coll/has", __coll_has__},
        {"coll/set_contains", __coll_has__},
        {"coll/len", __coll_len__},
        {"coll/map_put", __coll_map_put__},
        {"coll/set_add", __coll_set_add__},
        {"coll/remove", __coll_remove__},
        {"coll/merge", __coll_merge__},
        {"coll/set_union", __coll_merge__},
        {"coll/set_intersect", __coll_set_intersect__},
        {"coll/set_difference", __coll_set_difference__},
        {"coll/set_is_subset", __coll_set_is_subset__},
        {"coll/keys", __coll_keys__},
        {"coll/map_values", __coll_map_values__},
        {"coll/map_items", __coll_map_items__},
        {"coll/set_items", __coll_keys__},
        {"coll/eq", __coll_eq__},
        // A sequence value in a stream position (`stream` in the prelude; streams cut, note 1.4).
        // Its answer is the recipe that holds the sequence (`operators/stream.cpp`), and a call of
        // it runs nothing.
        {"op/stream", __stream__},
        // Lowered to a JOIN in every call the builder sees; the entry names the operator the
        // declaration is checked against (`op/followed_by`).
        {"op/followed_by", __followed_by__},
        // The compiler's own terminal read for a loop state name; not a declaration of the library.
        {"op/ending", __ending__},
        // A second name of a mutable value (`copy` of `lib/std/prelude.cml`; plan 2.3, step 1): the
        // ordinary operator the COPY node kind becomes. Its answer is the one the three backends'
        // COPY arms already give (`operators/copy.cpp`).
        {"op/copy", __copy__},
        // The other three shapes plan 2.3, step 2 turns into operators -- a conversion, a
        // construction and a member read. Their kernels answer what the CAST, FILL and ACCS arms of
        // `lib/std/exec/shaped_operators.cpp` answer, with the parameters the node carried read
        // from the call instead: the target type is the result type, the fill kind is the target
        // type's, and the member's position or name is the call's first operand.
        {"op/cast", __cast_value__},
        // Entering, the fourth operation of this family and the one the compiler writes rather
        // than the program: the same step as a conversion with no safety table to ask, because a
        // step the compiler inserts to make two types meet always succeeds (design principles 5.1).
        {"op/enter", __enter_value__},
        {"op/fill", __fill_value__},
        {"op/access", __access_value__},
        // The member read by name is a second URI (prelude.cml says why): the same kernel, which
        // reads the string operand as the key.
        {"op/access_key", __access_value__},
        // The shape check a call site makes on an extent (design principles 5.4): the compiler
        // writes this call, no program does (`kRefineExtentOperatorUri` says why nothing declares
        // it). Its kernel is the conversion's own, so "what shape does this value have" is answered
        // in one place for `as` and for a call's check alike -- a type layer that changes what a
        // shape check does changes both, and a value that does not have the shape faults with the
        // array type's own words.
        {"op/refine_extent", __cast_value__},
    };
    for (const ConversionRegistration &conversion : kConversions) {
        map.emplace(conversion.name, conversion.impl);
    }
    return map;
}

} // namespace

const std::unordered_map<std::string, operator_t> &getOpsImplMap() {
    static const std::unordered_map<std::string, operator_t> map = makeOpsImplMap();
    return map;
}

namespace {
/// The built-in module's operators itemize their accesses (design principles 3.3), or the load
/// stops. One report for all of them: the repair is the same in each and
/// it is the module's, not the program's -- an operator that leaves its accesses out is read two
/// different ways (the graph builder read-modify-writes every operand; the declaration's readers
/// see one write of the global resource), and declaring what it touches settles both.
void requireDeclaredBuiltinAccesses(std::span<const std::string_view> names) {
    auto &registry = camel::core::OperatorTable::instance();
    std::string missing;
    for (std::string_view name : names) {
        const std::string uri =
            std::string(camel::core::kCoreOperatorProtocol) + ":" + std::string(name);
        const auto id = registry.lookup(uri);
        if (id.has_value() && registry.declaresAccesses(*id)) {
            continue;
        }
        missing += (missing.empty() ? "" : ", ") + uri;
    }
    if (!missing.empty()) {
        throw DiagnosticBuilder::of(SemanticDiag::OperatorAccessesUndeclared).commit(missing);
    }
}
} // namespace

void registerBuiltinOperatorTraits() {
    // The access list is the effect declaration (design principles 3.3; the record's fields are
    // docs/design/op-semantics/README.cn.md 4.2). This list is the operators of the table that
    // touch no resource at all,
    // so each of them declares the empty list and purity is derived from it -- never from the
    // shape of a name. The old rule read `op/`, `coll/` and `enum/` as prefixes, which cannot
    // say that two operators under one prefix differ: `op/set_index` returns a new array and
    // `op/set_index_in_place` writes it. The tables the registration is written in are per
    // family, and so is this one.
    //
    // Arithmetic, comparisons, logic, indexing and the assignment-free part of `op/` do not
    // change their arguments; `coll/` and `enum/` return a new value; the string and array
    // helpers return a new array where they return one (`append` and `extend` do, design
    // principles 11.3); a `tangent/` operator is inserted by autodiff into a gradient graph.
    // The conversions answer the same for a whole table, one value in and one value out, so
    // they are read from kConversions below rather than listed again.
    static const std::unordered_set<std::string_view> kAccessFree = {
        "coll/eq",
        "coll/has",
        "coll/keys",
        "coll/len",
        "coll/map_get",
        "coll/map_get_or",
        "coll/map_idx",
        "coll/map_items",
        "coll/map_put",
        "coll/map_values",
        "coll/merge",
        "coll/remove",
        "coll/set_add",
        "coll/set_contains",
        "coll/set_difference",
        "coll/set_intersect",
        "coll/set_is_subset",
        "coll/set_items",
        "coll/set_union",
        "enum/field",
        "enum/make",
        "enum/tag",
        // The two function-valued operators the compiler does not build: `:macro/cmp` answers
        // the null slot and `:struct/copy_arr` is the private copy a loop state starts from (its
        // `copyWithRoom` allocates a new array and leaves the argument as it was). Neither touches
        // a resource, so both are declared here, where the empty list is the declaration
        // (design principles 3.3).
        "macro/cmp",
        "struct/copy_arr",
        // The append the loop rewrite gives a state it knows is held alone: it appends inside that
        // storage and copies when the array has another holder, which is `:struct/append_arr`'s
        // own answer, and that one is in this list too.
        "struct/append_arr_owned",
        "op/add_bf",
        "op/add_bytes",
        "op/add_c",
        "op/add_d",
        "op/add_f",
        "op/add_f6",
        "op/add_i",
        "op/add_l",
        "op/add_s",
        "op/add_z",
        "op/and",
        "op/div",
        "op/div_bf",
        "op/div_c",
        "op/div_d",
        "op/div_f",
        "op/div_f6",
        "op/div_i",
        "op/div_l",
        "op/div_z",
        "op/eq",
        "op/eq_b",
        "op/eq_bf",
        "op/eq_bytes",
        "op/eq_c",
        "op/eq_d",
        "op/eq_f",
        "op/eq_f6",
        "op/eq_i",
        "op/eq_l",
        "op/eq_s",
        "op/eq_z",
        "op/error_new",
        "op/fail",
        "op/ge_bf",
        "op/ge_d",
        "op/ge_f",
        "op/ge_f6",
        "op/ge_i",
        "op/ge_l",
        "op/ge_s",
        "op/gt_bf",
        "op/gt_d",
        "op/gt_f",
        "op/gt_f6",
        "op/gt_i",
        "op/gt_l",
        "op/gt_s",
        "op/idx_arr",
        "op/idx_str",
        "op/idx_take",
        "op/inv_i",
        "op/inv_l",
        "op/le_bf",
        "op/le_d",
        "op/le_f",
        "op/le_f6",
        "op/le_i",
        "op/le_l",
        "op/le_s",
        "op/lt_bf",
        "op/lt_d",
        "op/lt_f",
        "op/lt_f6",
        "op/lt_i",
        "op/lt_l",
        "op/lt_s",
        // `op/mem_blocks` is not here: it reads the allocator's counters, so the call cannot be
        // folded, merged or dropped as a pure one. Its accesses are itemized where the effect is
        // declared -- `externalAmbient("heap", AccessMode::Read)` in the built-in module's
        // semantics, and `.pure = false` beside the other words below -- and an operator whose
        // accesses are itemized elsewhere is declared by that list, not by this one (design
        // principles 3.3). Listing it here as well was a leftover of the pure word and a second
        // statement of it: the record keeps the first statement it is given (a record is never
        // re-stated), so the two disagreed on the one operator -- `scripts/check-operator-uses.mjs`
        // prints that disagreement.
        "op/mod",
        "op/mod_i",
        "op/mod_l",
        "op/mul",
        "op/mul_bf",
        "op/mul_c",
        "op/mul_d",
        "op/mul_f",
        "op/mul_f6",
        "op/mul_i",
        "op/mul_l",
        "op/mul_z",
        "op/ne",
        "op/neg_bf",
        "op/neg_c",
        "op/neg_d",
        "op/neg_f",
        "op/neg_f6",
        "op/neg_i",
        "op/neg_l",
        "op/neg_z",
        "op/not",
        "op/or",
        "op/parse_float",
        "op/parse_int",
        "op/pow",
        "op/pow_bf",
        "op/pow_c",
        "op/pow_c_i",
        "op/pow_c_l",
        "op/pow_d",
        "op/pow_f",
        "op/pow_f6",
        "op/pow_i",
        "op/pow_l",
        "op/pow_z",
        "op/pow_z_i",
        "op/pow_z_l",
        // The shape check of a call site reads its operand and hands it on: it touches no
        // resource, so it declares the empty list here like the operators above, and its purity
        // is read off this declaration. It belongs in neither list on its other side: not in
        // `kConversions`, because it converts nothing -- the two types are one type once the
        // extents are read.
        "op/refine_extent",
        "op/set_field",
        "op/set_index",
        "op/slice_bytes",
        "op/slice_str",
        "op/slice_sub",
        "op/sub_bf",
        "op/sub_c",
        "op/sub_d",
        "op/sub_f",
        "op/sub_f6",
        "op/sub_i",
        "op/sub_l",
        "op/sub_z",
        "op/tag_error_info",
        "op/tag_error_value",
        "op/tag_is_error",
        "op/tag_is_null",
        "op/tag_null_value",
        "op/tag_throw",
        "op/tag_unwrap",
        "range/ints",
        "range/to_range",
        "str/format",
        "str/join",
        "struct/append_arr",
        "struct/concat_arr",
        "struct/contains_arr",
        "struct/contains_str",
        "struct/iter_str",
        "struct/is_empty_arr",
        "struct/last_arr",
        "struct/len_arr",
        "struct/len_bytes",
        "struct/len_str",
        "struct/range",
        "struct/zip",
        "tangent/add_arr",
        "tangent/init_arr",
        "tangent/last_arr",
        "tangent/scatter_add_arr",
        "tangent/scatter_slice_arr",
        "tangent/scatter_take_arr",
        "tangent/zeros_arr",
        "tangent/zeros_n",
        // The six added integer widths: the same operators as i32/int, touching no resource.
        "op/add_i8",
        "op/add_i16",
        "op/add_u8",
        "op/add_u16",
        "op/add_u32",
        "op/add_u64",
        "op/div_i8",
        "op/div_i16",
        "op/div_u8",
        "op/div_u16",
        "op/div_u32",
        "op/div_u64",
        "op/eq_i8",
        "op/eq_i16",
        "op/eq_u8",
        "op/eq_u16",
        "op/eq_u32",
        "op/eq_u64",
        "op/ge_i8",
        "op/ge_i16",
        "op/ge_u8",
        "op/ge_u16",
        "op/ge_u32",
        "op/ge_u64",
        "op/gt_i8",
        "op/gt_i16",
        "op/gt_u8",
        "op/gt_u16",
        "op/gt_u32",
        "op/gt_u64",
        "op/inv_i8",
        "op/inv_i16",
        "op/inv_u8",
        "op/inv_u16",
        "op/inv_u32",
        "op/inv_u64",
        "op/le_i8",
        "op/le_i16",
        "op/le_u8",
        "op/le_u16",
        "op/le_u32",
        "op/le_u64",
        "op/lt_i8",
        "op/lt_i16",
        "op/lt_u8",
        "op/lt_u16",
        "op/lt_u32",
        "op/lt_u64",
        "op/mod_i8",
        "op/mod_i16",
        "op/mod_u8",
        "op/mod_u16",
        "op/mod_u32",
        "op/mod_u64",
        "op/mul_i8",
        "op/mul_i16",
        "op/mul_u8",
        "op/mul_u16",
        "op/mul_u32",
        "op/mul_u64",
        "op/neg_i8",
        "op/neg_i16",
        "op/neg_u8",
        "op/neg_u16",
        "op/neg_u32",
        "op/neg_u64",
        "op/pow_i8",
        "op/pow_i16",
        "op/pow_u8",
        "op/pow_u16",
        "op/pow_u32",
        "op/pow_u64",
        "op/sub_i8",
        "op/sub_i16",
        "op/sub_u8",
        "op/sub_u16",
        "op/sub_u32",
        "op/sub_u64",
    };
    // The conversions of an array apply to each element on its own; every other conversion reads
    // and writes one value. Which ones take an array is the source type kConversions states.
    std::unordered_set<std::string_view> arrayConversions;
    std::unordered_set<std::string_view> conversionNames;
    for (const ConversionRegistration &conversion : kConversions) {
        conversionNames.insert(conversion.name);
        if (conversion.source == TypeCode::Array) {
            arrayConversions.insert(conversion.name);
        }
    }
    auto &registry = camel::core::OperatorTable::instance();
    for (const auto &[name, op] : getOpsImplMap()) {
        const std::string_view key(name);
        // An operator outside kAccessFree has an effect and does not itemize it here: it declares
        // that much and `declareBuiltinOperatorResources` says what it really touches (the
        // variable operators, the console, the profiler). An operator left out of both lists is
        // refused by the load below, not read as writing the global resource: two readers that
        // could disagree about such an operator (the builder read-modify-writing every operand,
        // the declaration's readers seeing one write of the global resource) are what this file
        // makes impossible instead of deciding differently. What keeps a node that must keep
        // running is its own declaration -- a run the program can observe is an effect the region
        // owes (design principles 3.4), not a resource guessed for it.
        registry.set(
            std::string(camel::core::kCoreOperatorProtocol) + ":" + std::string(name),
            {.pure        = kAccessFree.contains(key) || conversionNames.contains(key),
             .elementwise = arrayConversions.contains(key)});
    }
    // `extent_of` is the one operator declared without a kernel of its own: a call it accepts is
    // answered where it is built, so no path makes a node for a run to execute
    // (`src/kernel/builtin/operators/struct.h`). It is still an operator a program writes and a
    // module declares (`src/kernel/builtin/modules/globals.cpp#extentOfResolver`), so it states its
    // purity like every other one -- the loop above registers the operators that have an
    // implementation, and this one has none by design rather than by omission. It reads a type and
    // nothing else, so it is pure, it is not elementwise, and a run never reaches it to fault. The
    // three answers are one decision and not three defaults: if a kernel is ever written for this
    // operator, `mayFault` becomes a guard that says nothing about a path that now exists unless
    // all three are decided again together.
    registry.set("std:op/extent_of", {.pure = true, .elementwise = false, .mayFault = false});
    // What that answer is, in the record, is the same item stated at the other entrance
    // (design principles 3.9): `:op/extent_of` is one entry of the list in
    // `src/kernel/builtin/executors/builtin_semantics.cpp#declareBuiltinOperatorFaults`, which
    // states the fault table and the record's `panic` together.
    // A second name of a mutable value (`operators/copy.cpp`; plan 2.3, step 1): it clones a value
    // the collector traces and hands a scalar on, so it reads and writes nothing outside the
    // program's own values -- pure, not elementwise, and a copy of a value cannot fault. The loop
    // above registers every operator that has an implementation, and this one is outside
    // `kAccessFree` and outside `kConversions`, so its three answers are written here with the
    // kernel they belong to.
    registry.set("std:op/copy", {.pure = true, .elementwise = false, .mayFault = false});
    // The shape of it, which is a copy: the four statements below say what that fact is and why it
    // is written where the operator is registered.
    registry.declareShape("std:op/copy", camel::ops::OperShape::Clone);
    // A sequence value as a stream value (`operators/stream.cpp`; streams cut, note 1.4): it reads
    // the sequence the call hands it and answers the recipe that holds it, so it touches nothing
    // outside the call's own values and runs nothing that could stop the program -- pure, not
    // elementwise, and it cannot fault. Like the copy above it is outside `kAccessFree` and outside
    // `kConversions`, so its three answers are written here with the kernel they belong to. It has
    // no shape: what it answers is a value a loop reads through, not a slot a back end reads by
    // shape.
    registry.set("std:op/stream", {.pure = true, .elementwise = false, .mayFault = false});
    // `s->followed_by<f>` (`stream` note 2.3): the builder lowers the call to a two-segment JOIN,
    // so the registered operator names the declaration while the graph runs a JOIN. It is pure and
    // cannot fault, and has no shape: what it answers is a stream the caller's consumer reads.
    registry.set("std:op/followed_by", {.pure = true, .elementwise = false, .mayFault = false});
    // Reading the terminal a delivering loop's stream ends with (`std:op/ending`): the builder
    // emits it when a state name is read after the loop, so the read is a consumer of the stream
    // and runs it to its end once, answering the terminal together with the number of elements
    // that consumption delivered. The call's own type carries the stream's resources, as a
    // consumer's does; the operator itself only reads the terminal and the count of that run, which
    // is the sequence question `Last` it declares here.
    registry.set("std:op/ending", {.pure = true, .elementwise = false, .mayFault = false});
    registry.declareSequenceUse("std:op/ending", camel::core::SequenceUse::Last);
    // The record's `panic` for `:op/copy` is one entry of the same list
    // (`src/kernel/builtin/executors/builtin_semantics.cpp#declareBuiltinOperatorFaults`),
    // where the fault table and the record are stated from one list. The three shapes plan 2.3,
    // step 2 turns into operators (`operators/cast.cpp`, `operators/struct.cpp`). Each reads the
    // values of its own call and writes nothing outside them, so each is pure and none is
    // elementwise. A construction and a member read cannot fault, which is the answer their node
    // kinds gave them and the one this record states here (design principles 3.9): what a
    // construction does at run time is clone a constant template of the target type into a value of
    // that type, and the type is the one the call already states, so a run has nothing left to
    // check; a member read's place is a compile-time parameter of the call (its `with` argument),
    // so the member is the one the type has. A conversion is the one shape whose fault depends on
    // more than the operator -- it checks the value when the pair's types make it unsafe -- so
    // `mayFault` is stated per operator rather than per pair: a conversion of a pair whose types
    // make it safe is read as one that may fault, and a pass keeps it where it stands instead of
    // moving it
    // (`kernel/runtime/graph.cpp#nodeMayFault` asks this answer once the node is an OPER node).
    registry.set("std:op/cast", {.pure = true, .elementwise = false, .mayFault = true});
    // Entering: the fourth operation of this family and the one the compiler writes rather than
    // the program. It reads the values of its own call and writes nothing outside them, so it is
    // pure and not elementwise; and it cannot fault, as a construction and a member read cannot
    // either. The conversion above is the one shape that may: it states `mayFault` per operator
    // because a conversion of a pair the table calls unsafe is one the program asked to have
    // checked (design principles 5.1).
    registry.set("std:op/enter", {.pure = true, .elementwise = false, .mayFault = false});
    // A construction of a type and a read of a member that type has: the two shapes a run cannot
    // fail to finish, which is the answer their kinds gave before they became operators.
    registry.set("std:op/fill", {.pure = true, .elementwise = false, .mayFault = false});
    registry.set("std:op/access", {.pure = true, .elementwise = false, .mayFault = false});
    registry.set("std:op/access_key", {.pure = true, .elementwise = false, .mayFault = false});
    // Which of these each operator is: the one fact a reader of a graph asks instead of comparing
    // the letters of the URI (`camel/graph/oper_shape.h`). Written here, where the operator is
    // registered with the kernel that runs it, and at no second place.
    registry.declareShape("std:op/cast", camel::ops::OperShape::Conversion);
    // Entering and refining each have their own shape, and neither is a spelling of the conversion:
    // an entering takes one value as the type its call says and never asks the safety table, and a
    // refinement takes that value and checks the shape of the extent its call carries. A conversion
    // is what a program writes, and the safety table's answer is its fault (design principles 5.1,
    // 9.x); a refinement's fault is stated by its own fault table (`declareFaults` below). A reader
    // that only lowers or carries the value asks `takesItsOperandAsItsType`, which names all three;
    // one whose answer differs among them writes the shapes it means.
    registry.declareShape("std:op/enter", camel::ops::OperShape::Entering);
    registry.declareShape("std:op/refine_extent", camel::ops::OperShape::Refining);
    registry.declareShape("std:op/fill", camel::ops::OperShape::Construction);
    registry.declareShape("std:op/access", camel::ops::OperShape::Access);
    registry.declareShape("std:op/access_key", camel::ops::OperShape::Access);
    // The last element of a sequence (`prelude.cml`: `last` and `last_or`, over an array and over a
    // stream, all reach this operator). It is one of the two shapes that say which part of its
    // operand is read: the reader of a sequence that only needs the element a repetition's last
    // round left asks this record instead of the letters of the operator's name, and the name it
    // would have compared is not a second statement of the same fact.
    registry.declareShape("std:struct/last_arr", camel::ops::OperShape::LastElement);
    // The length of a sequence: `len(xs)`, which reads no element of it at all (a length is not an
    // element). A walk that needs to know whether anything reads the elements asks this record the
    // same way it asks the last element's, instead of naming this operator in a special case.
    registry.declareShape("std:struct/len_arr", camel::ops::OperShape::LengthOnly);
    // Whether a sequence has an element at all: `is_empty(xs)`. It reads no element, and the answer
    // a repetition's value can give for it is one place -- whether any round ran.
    registry.declareShape("std:struct/is_empty_arr", camel::ops::OperShape::Emptiness);
    // What each body-less native reader asks of a sequence's rounds (camel/core/sequence_use.h).
    // The shapes above say which part of the array is read; this says whether the reader is one
    // of the terminal readers a derivative can carry through a loop without lifting the whole
    // sequence's tangent. `last_or`, stream `last` and `first` have bodies: their question is the
    // program fact `core.sequenceUse`, derived from their own graphs, not declared here.
    registry.declareSequenceUse("std:struct/last_arr", camel::core::SequenceUse::Last);
    registry.declareSequenceUse("std:struct/len_arr", camel::core::SequenceUse::Count);
    registry.declareSequenceUse("std:struct/is_empty_arr", camel::core::SequenceUse::Count);
    // Which subscript form of the language each of these is: the fact a reader asks instead of the
    // letters of a URI when what it needs is not *which* operator the node names but *what kind of
    // form* it is -- how many ordinary operands it carries, and which one of them is the step
    // (camel/core/subscript_form.h). Written here, where the operators are registered with the
    // kernels that run them, and at no second place.
    //
    // These three forms deliberately have **no** id anywhere: an id says which operator it is, and
    // a list of ids for the forms would be the special case by name that
    // `camel::core::constructedOperators` leaves out -- kept in a second table, which is worse.
    // What the reader wants here is the form, which is a fact about what the operator does and
    // therefore lives on the operator's record beside its shape.
    //
    // `:op/idx` is the subscript's read of a position, and `:op/idx_arr` / `:op/idx_str` are the
    // two typed forms the prelude's declaration resolves it to; `:op/slice_sub`, `:op/slice_str`
    // and `:op/slice_bytes` are one form over three element kinds -- a view of one axis; and
    // `:struct/range` is the form that writes a step, in the same family even though no bracket
    // spells it.
    for (const char *uri : {"std:op/idx", "std:op/idx_arr", "std:op/idx_str"}) {
        registry.declareSubscriptForm(uri, camel::ops::SubscriptForm::Index);
    }
    for (const char *uri : {"std:op/slice_sub", "std:op/slice_str", "std:op/slice_bytes"}) {
        registry.declareSubscriptForm(uri, camel::ops::SubscriptForm::Slice);
    }
    registry.declareSubscriptForm("std:struct/range", camel::ops::SubscriptForm::Range);
    // Which types each conversion reads and writes: the fact a reader asks for instead of
    // decoding the letters of the URI (`camel/core/forward.h#ruleKeyOf`). Written here,
    // where the operator is registered, and at no second place.
    for (const ConversionRegistration &conversion : kConversions) {
        registry.declareConversion(
            std::string(camel::core::kCoreOperatorProtocol) + ":" + conversion.name,
            {conversion.source, conversion.target});
    }
    // The fault-isolation node calls the function it is given, and its result depends on
    // whether that call faults: never folded, merged or dropped as a pure call would be.
    registry.set(
        std::string(camel::execute::kFaultIsolationUri),
        {.pure = false, .callsGraphs = true});
    // The block counters are ambient state: two calls with the same arguments can return
    // different structs, so the call must not be folded, merged or dropped as a pure one.
    registry.set("std:op/mem_blocks", {.pure = false});
    // The collection changes the heap the counters count: two calls with the same arguments can
    // leave different counters behind them, so the call must not be folded, merged or dropped as
    // a pure one, and it is ordered against the readings it is asked for.
    registry.set(camel::core::kMemCollectOperatorUri, {.pure = false});
    // The in-place element set of a path assignment (Builder::pathAssignmentOf) writes the
    // array it is given and returns it; it changes nothing outside the program's own
    // values, and an index out of bounds is a fault.
    registry.set("std:op/set_index_in_place", {.stateOnly = true, .mayFault = true});
    registry.setInPlaceForm("std:op/set_index", "std:op/set_index_in_place");
    registry.declareReusesOperand("std:op/set_index_in_place");
    // The in-place form of `append` is the loop-state append: it appends inside storage the loop
    // holds alone and copies when the array has another holder (`__append_owned_arr__`).
    registry.setInPlaceForm("std:struct/append_arr", "std:struct/append_arr_owned");
    registry.declareReusesOperand("std:struct/append_arr_owned");
    // What a program writes for the loop-state append: `xs->append<v>`, the same name the plain
    // and in-place forms answer, because that is the call the program wrote and the form is what
    // the plan names for that update (`runtime::planLoopStateReuse`). This one had neither a call
    // shape nor an in-place form of its own, so a reader asking "what does a program write here"
    // had nothing to read and spelled the name out of the URI's tail instead -- which is the second
    // spelling this declaration retires. Written here, beside
    // the other two forms, because a declaration belongs where the operator is registered and not
    // in its reader.
    registry.declareCallForm(
        "std:struct/append_arr_owned",
        {.name = "append", .minArgs = 1, .declaredByModule = true});
    // The private copy a loop state starts from (`__copy_arr__`): its result is the holder's own
    // storage, which the rounds append to in place, and that is what `freshResult` states. A pass
    // that folded the call into a constant would leave every run of the graph one array, and the
    // in-place append would carry the first run's elements into the second (design principles
    // 11.3: writing in place needs the value to be no one else's). The fact is declared here, with
    // the operator, and both folds read it (`opt.cml`, `std/cxx/opt/generic`): neither knows this
    // name. `:struct/append_arr` is not marked -- it builds a new array without writing one, and
    // whether a pass may answer it is the foldable/written-slot question, not this one.
    registry.set("std:struct/copy_arr", {.pure = true, .freshResult = true});
    // What the compiler does at a call because of the operator (design principles log 2.17).
    // The message may be left out, so both arities take the position of the call.
    registry.declareCallSpec("std:op/error_new", {.callSiteAtArity = 2, .callSiteAtArityFrom = 1});

    for (const char *uri : {"std:io/print", "std:io/println"}) {
        registry.declareCallSpec(uri, {.formatWithArg = 0, .checkFormat = checkFormatPattern});
    }
    registry.declareCallSpec(
        "std:str/format",
        {.formatNormArg = 0, .checkFormat = checkFormatPattern});
    declareBuiltinOperatorSemantics();
    std::vector<std::string_view> names;
    for (const auto &[name, op] : getOpsImplMap()) {
        names.push_back(name);
    }
    declareBuiltinOperatorResources(names);
    // Every operator of the built-in module itemizes its accesses (design principles 3.3).
    // An operator that itemizes none was read as writing the global resource, while
    // the graph builder read the same operator as read-modify-writing every operand: one call was
    // on the sync chain for one reader and not for the other, and neither answer was a declaration.
    // The check is here, where the module's operators are registered and once, so a new one that
    // leaves its accesses out stops the load rather than being read two ways forever.
    requireDeclaredBuiltinAccesses(names);
    // What two of those operators answer when the value is not one of their own: the element read
    // hands on the slot the array holds, the field read the slot the variant holds and the member
    // read the slot the tuple or the struct holds, so the plan
    // counts them as carriers instead of reading a list of their names
    // (src/stdlib/std/exec/exec_plan.cpp, `forwardsItsValue`). Declared here, where the operators
    // are registered, and at no second place.
    registry.declareHandsOnOperandValue("std:enum/field");
    registry.declareHandsOnOperandValue("std:op/idx_arr", /*onlyOutsideArrays=*/true);
    registry.declareHandsOnOperandValue("std:op/access");
    registry.declareHandsOnOperandValue("std:op/access_key");
    // The last element is the array's own slot, as the element read above is, and the tagged
    // forms answer the payload or error slot the variant holds: the plan must take the reference
    // for these reads instead of treating the answer as a producer's own value.
    registry.declareHandsOnOperandValue("std:struct/last_arr");
    registry.declareHandsOnOperandValue("std:tangent/last_arr");
    registry.declareHandsOnOperandValue("std:op/tag_null_value");
    registry.declareHandsOnOperandValue("std:op/tag_unwrap");
    registry.declareHandsOnOperandValue("std:op/tag_error_value");
    registry.declareHandsOnOperandValue("std:op/tag_error_info");
    // And the operators that answer a value they make out of the values they read, where an
    // operand is of the type the result has: a string joined onto a string, the string a format
    // or a join builds, the array two arrays are concatenated into, the variant an enum's fields
    // are put into. None of these answers the operand it was given, so the plan must not read its
    // same-type operand as a second holder of a value that is new -- the reference it took for one
    // would never come back. (An operator that answers its operand in one case and a new value in
    // another is not one of these: `std:coll/set_add` of an element it already holds gives the
    // table it was handed back, and the plan's same-type reading is what counts that result.)
    // The plan reads this beside `handsOnOperandValue` (src/stdlib/std/exec/exec_plan.cpp,
    // `takesTheReferenceForItsValue`).
    registry.declareMakesItsValue("std:op/add_s");
    registry.declareMakesItsValue("std:str/format");
    registry.declareMakesItsValue("std:str/join");
    registry.declareMakesItsValue("std:struct/concat_arr");
    registry.declareMakesItsValue("std:enum/make");
}

BasicBuiltinExecutor::BasicBuiltinExecutor(context_ptr_t ctx) : Executor(ctx, getOpsImplMap()) {}

executor_ptr_t BasicBuiltinExecutor::create(context_ptr_t ctx) {
    return std::make_shared<BasicBuiltinExecutor>(ctx);
}

// The built-in operators' protocol that names no module: the executor answering it is this table,
// and the kernel's built-in entry registers it at install, so a host that installs the kernel and
// loads no module still has the core's operators. Nothing here runs while the library loads.
CAMEL_EXECUTOR_FACTORY(core, "", BasicBuiltinExecutor::create);
