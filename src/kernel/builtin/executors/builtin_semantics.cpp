// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The semantics of the built-in scalar arithmetic (`:op/` operators on i32, int, f32 and
 * float): their stable keys, numeric semantics and faults (camel/core/operator_semantics.h,
 * docs/design/op-semantics section 6.2, design principles 7.1).
 *
 *   integer + - * neg, comparisons    exact (two's complement, wrapping)
 *   integer / %                       exact; a zero divisor is a fault
 *   float + - *                       one correctly rounded IEEE step in the operand type
 *   float /                           the same; a divisor of +0 or -0 is an infinity or a NaN,
 *                                     not a fault (7.1), and so the operation has no fault path
 *   float neg, comparisons            exact
 *
 * Every operator is declared at version 1.0. Operators not listed here (pow, the untyped
 * `op/mul` and `op/div`, string operators) have no declaration and read as opaque.
 *
 * The faults of the built-in operators are declared here too, in one table
 * (declareBuiltinOperatorSemantics below): the arithmetic that faults on a zero divisor, and the
 * operators with no fault path at all, which an empty table states. Nothing outside this file
 * says whether a built-in operator may fault; the traits and the node-level answer
 * (`src/kernel/runtime/graph.cpp#nodeMayFault`) are both read off this table, and so is the
 * record's `panic` -- an operator declared to raise nothing states `panic = false` in the same
 * place, because the two are one item in two places (design principles 3.9).
 *
 * The built-in operators that touch resources declare them (docs/design/op-semantics 8,
 * declareBuiltinOperatorResources): the variable operators and the assignments their cell,
 * the console and the profiler their ambient state. The rest declare an empty access list, which
 * is what makes them pure (src/kernel/builtin/executors/builtin.cpp#kAccessFree). The higher-order
 * `:mark/` operators run the functions they are given and are left to the conservative reading.
 */

#include "builtin.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/ops/operator_record.h"

#include <bit>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using camel::core::OperatorTable;
using namespace camel::core::sem;
using camel::core::type::TypeCode;

/// The numeric suffixes of the typed `:op/` operators and their types: the eight integer widths
/// (`operators/integers` section 1) and the two scalar float widths.
struct NumericType {
    const char *suffix = nullptr;
    TypeCode type      = TypeCode::Int32;
    bool isFloat       = false;
    bool isComplex     = false;
};
constexpr NumericType kNumericTypes[] = {
    {"i8", TypeCode::Int8, false},
    {"i16", TypeCode::Int16, false},
    {"i", TypeCode::Int32, false},
    {"l", TypeCode::Int64, false},
    {"u8", TypeCode::UInt8, false},
    {"u16", TypeCode::UInt16, false},
    {"u32", TypeCode::UInt32, false},
    {"u64", TypeCode::UInt64, false},
    {"f", TypeCode::Float32, true},
    {"d", TypeCode::Float64, true},
};
/// A complex number is two IEEE parts: an operation rounds each part once, in the part's own
/// type (f32 for c64, f64 for c128). No slot bit pattern names a complex zero (a complex value
/// is a boxed object, and each part has a signed zero), so no complex law declares a neutral
/// element.
constexpr NumericType kComplexTypes[] = {
    {"c", TypeCode::Complex64, true, true},
    {"z", TypeCode::Complex128, true, true},
};

/// The bit pattern of `value` in the type: what a neutral element is declared as.
uint64_t bitsOf(const NumericType &t, int value) {
    if (!t.isFloat) {
        return static_cast<uint64_t>(value);
    }
    if (t.type == TypeCode::Float32) {
        return std::bit_cast<uint32_t>(static_cast<float>(value));
    }
    return std::bit_cast<uint64_t>(static_cast<double>(value));
}

/// The laws of `+`, `-` and `*` over one numeric type (design section 7b): a sum is commutative
/// and, on wrapping integers, exactly associative; a float sum has a neutral element of -0 for
/// the sum and +0 for the difference; the product distributes over the sum; the difference is
/// the sum of the negation.
std::optional<BinaryAlgebra> binaryLaws(const std::string &name, const NumericType &t) {
    const std::string sum = std::string("std:op/add_") + t.suffix;
    BinaryLaw law{.element = t.type};
    if (name == "add") {
        law.commutative      = true;
        law.exactAssociative = !t.isFloat;
        law.neutralBits =
            t.isComplex
                ? std::nullopt
                : std::optional<uint64_t>(
                      t.isFloat ? (t.type == TypeCode::Float32 ? std::bit_cast<uint32_t>(-0.0f)
                                                               : std::bit_cast<uint64_t>(-0.0))
                                : 0);
    } else if (name == "sub") {
        law.subtractionOf = sum;
        law.neutralBits   = t.isComplex ? std::nullopt : std::optional<uint64_t>(bitsOf(t, 0));
    } else if (name == "mul") {
        law.commutative      = true;
        law.exactAssociative = !t.isFloat;
        law.neutralBits      = t.isComplex ? std::nullopt : std::optional<uint64_t>(bitsOf(t, 1));
        law.distributesOver  = sum;
    } else {
        return std::nullopt;
    }
    return BinaryAlgebra{.laws = {law}};
}

/// The statement "this width's multiplication distributes over this width's sum", added to the
/// record the operator already has (a fault table, from the list below). It is the one law stated
/// for the half widths, and it is stated because a reader asks the table "is this operator a
/// multiplication" -- the transform skeleton's rule expansion asks exactly that question before it
/// drops a product whose coefficient is a structural zero (`rule_expand.cpp`, `isProduct`), and
/// `std/cxx/opt/generic/algebra.cpp` asks it in the same words. The width's `+`, `-` and `/` state
/// no law: their arithmetic is described by the fault table alone, and a product whose sum states
/// nothing forms no arithmetic family, so the algebra pass gains no rewrite it did not have. The
/// neutral element is left unstated for the reason the complex products leave it unstated: what
/// this statement is for is which sum the product distributes over.
void declareProductLaw(std::string_view suffix, TypeCode element) {
    const std::string uri = std::string("std:op/mul_") + std::string(suffix);
    BinaryLaw law{.element = element};
    law.commutative      = true;
    law.exactAssociative = false;
    law.distributesOver  = std::string("std:op/add_") + std::string(suffix);
    OperatorTable::instance().declareSemantics(
        uri,
        OperatorSemantics{
            .key    = OperatorKey::of(uri),
            .binary = BinaryAlgebra{.laws = {law}},
            .range  = RangeTransfer::Mul,
        });
}

/// The range transfer the built-in arithmetic operator named `name` declares. The operator table
/// owns this answer; a range reader never asks the URI.
RangeTransfer rangeTransferOf(const std::string &name) {
    if (name == "add") {
        return RangeTransfer::Add;
    }
    if (name == "sub") {
        return RangeTransfer::Sub;
    }
    if (name == "mul") {
        return RangeTransfer::Mul;
    }
    if (name == "neg") {
        return RangeTransfer::Neg;
    }
    if (name == "div") {
        return RangeTransfer::Div;
    }
    if (name == "mod") {
        return RangeTransfer::Mod;
    }
    return RangeTransfer::None;
}

RangeComparison comparisonOf(const std::string &name) {
    if (name == "lt") {
        return RangeComparison::Lt;
    }
    if (name == "le") {
        return RangeComparison::Le;
    }
    if (name == "gt") {
        return RangeComparison::Gt;
    }
    if (name == "ge") {
        return RangeComparison::Ge;
    }
    return RangeComparison::None;
}

/// The element range of the two operators that build a `Range` value from its bounds: the closed
/// `a..b` form and the form that writes a step. The declaration says their ordinary operands are
/// the bounds, so a range reader asks the operator table for the meaning of the value's elements
/// instead of the operator's name.
void declareRangeConstructors() {
    auto &table = OperatorTable::instance();
    for (const char *uri : {"std:range/to_range", "std:struct/range"}) {
        table.declareSemantics(
            uri,
            OperatorSemantics{
                .key           = OperatorKey::of(uri),
                .rangeElements = RangeElements::FromBounds,
            });
    }
}

/// Declares `:op/<name>_<suffix>` with the given numeric semantics and faults.
void declare(
    const std::string &name, const NumericType &t, NumericSemantics numeric,
    std::optional<std::vector<FaultSpec>> faults) {
    const std::string uri = "std:op/" + name + "_" + t.suffix;
    // An empty table is the statement "this operator can raise nothing" (the comment on
    // declareBuiltinOperatorFaults says why that is written at all). The record's `panic` states
    // the same item, from the list that names every such operator once.
    OperatorTable::instance().declareSemantics(
        uri,
        OperatorSemantics{
            .key        = OperatorKey::of(uri),
            .numeric    = std::move(numeric),
            .binary     = binaryLaws(name, t),
            .range      = rangeTransferOf(name),
            .comparison = comparisonOf(name),
            .faults     = std::move(faults),
        });
}

/// No rounding: integer arithmetic and float sign and comparison operations. A float one can
/// still be changed by the finite_math assumptions (a flushed subnormal, the sign of a zero,
/// a comparison with a NaN assumed away); an integer one by nothing.
NumericSemantics exact(const NumericType &t, std::string algorithm) {
    return NumericSemantics{
        .cls         = NumericClass::Exact,
        .compute     = t.isFloat ? t.type : TypeCode::Void,
        .sensitiveTo = t.isFloat ? kFiniteMath : kNoPermissions,
        .algorithm   = std::move(algorithm),
    };
}

/// One correctly rounded IEEE operation in the operand type.
NumericSemantics rounded(const NumericType &t, PermissionMask sensitiveTo, std::string algorithm) {
    return NumericSemantics{
        .cls         = NumericClass::CorrectlyRounded,
        .compute     = t.type,
        .sensitiveTo = sensitiveTo,
        .algorithm   = std::move(algorithm),
    };
}

/// The scalar conversions whose result is the converted operand, each with the target type read
/// from the node: a range reader converts the operand's interval into that type and leaves the
/// conversions whose target or source is outside the interval domain (strings, half widths) at the
/// top. The kernels are the language's conversion functions (`int`, `i32`, `float`, `f32`), not
/// `:op/cast`: a numeric conversion is a function call and says so in the operator table.
void declareConversionRanges() {
    for (const char *uri :
         {"std:op/itoi",
          "std:op/ltoi",
          "std:op/itol",
          "std:op/ltol",
          "std:op/ftoi",
          "std:op/dtoi",
          "std:op/ftol",
          "std:op/dtol",
          "std:op/itof",
          "std:op/ltof",
          "std:op/ftof",
          "std:op/dtof",
          "std:op/itod",
          "std:op/ltod",
          "std:op/ftod",
          "std:op/dtod"}) {
        OperatorTable::instance().declareSemantics(
            uri,
            OperatorSemantics{
                .key   = OperatorKey::of(uri),
                .range = RangeTransfer::Cast,
            });
    }
}

/**
 * How the higher-order operator calls its function (design principles 3.6), the one place a
 * scheduler or a code generator learns it from. The fault boundary's marked call runs its
 * function once and keeps its faults; the library's `map`, `filter`, `fold` and `foreach` are
 * written in Camel and are not operators.
 */
void declareElementCalls() {
    constexpr std::string_view uri = "std:mark/isolate";
    auto &table                    = OperatorTable::instance();
    OperatorSemantics record{.key = OperatorKey::of(uri)};
    if (const auto id = table.lookup(uri); id && table.semantics(*id) != nullptr) {
        record = *table.semantics(*id);
    }
    record.elementCalls = ElementCalls{.shape = ElementShape::Isolate};
    table.declareSemantics(uri, std::move(record));
}

/// One operator the built-in module declares never to fault, as stated at the C++ entrance: the
/// URI it answers on and the record's `panic` answer for it. The URI is the whole one (the empty
/// prefix is the core), and both fields are literals, so a reader of the source can enumerate the
/// statements: `scripts/check-operator-panic.mjs` compares this entrance with each operator's
/// implementation and reads literals, not the values expressions are computed to.
struct CppPanicStatement {
    std::string_view uri;
    bool panic; // false: a call of it raises nothing
};

/// One operator's `cost`: the whole URI and the number, both as literals, for the reason the
/// fault table above writes them as literals -- a statement a check can read in the source.
struct CppCostStatement {
    std::string_view uri;
    double cost; // one run of it, next to the cheapest run of the same machine
};

/**
 * The fault table of the built-in operators (docs/design/op-semantics/README.cn.md 4.2): an
 * operator that can raise nothing declares an empty table, and that is the one place "never faults"
 * is written. declare above states the faults of the numeric operators; this states the empty table
 * of the operators that have no numeric semantics of their own, and the record's `panic` for the
 * same operators -- the one item at the two entrances design principles 3.9 gives it, written from
 * one list so that neither entrance can say one thing where the other says another.
 */
void declareBuiltinOperatorFaults() {
    auto &table = OperatorTable::instance();
    // The operators whose implementation has no fault path at all: an empty fault table is how
    // a declaration says "this can raise nothing", and it is the one place that is said --
    // design principles 3.3 leaves "may fault" undeclared-means-yes, and design principles 3.4
    // reads the answer when it decides whether a computation may be scheduled freely. The
    // passes do act on it: `src/kernel/runtime/graph.cpp#nodeMayFault` reads the trait derived from
    // this table, and `core.arrangeable` hands that answer to whoever may drop, move or
    // recompute a node -- a computation left out of this table is a running the program
    // observes, so `std::opt` keeps it alive with `:op/keep` when a removal takes its last
    // read (`src/stdlib/std/cxx/opt/generic/rewrite.cpp#isObservedRun`). Integer arithmetic wraps,
    // floating-point arithmetic rounds and a comparison only compares; the predicates over a
    // collection walk one and build no value; `pow` of the scalar and complex types is the
    // library call of the same name, which returns inf or NaN outside its domain. Each entry
    // is one operator whose implementation is read against this table.
    //
    // The same list is the record's `panic`: each entry carries its whole URI and its answer as
    // literals, because that entrance states one item per operator and a check reads it from the
    // source. A registration written in a loop over bare names is a statement no check can see.
    static constexpr CppPanicStatement kCppPanicStatements[] = {
        // `+ - *` and negation, in every numeric type: the four scalar suffixes, the two complex
        // ones (each part rounded once in its own type) and the two boxed ones.
        {"std:op/add_i", false},
        {"std:op/add_l", false},
        {"std:op/add_f", false},
        {"std:op/add_d", false},
        {"std:op/add_c", false},
        {"std:op/add_z", false},
        {"std:op/add_bf", false},
        {"std:op/add_f6", false},
        {"std:op/sub_i", false},
        {"std:op/sub_l", false},
        {"std:op/sub_f", false},
        {"std:op/sub_d", false},
        {"std:op/sub_c", false},
        {"std:op/sub_z", false},
        {"std:op/sub_bf", false},
        {"std:op/sub_f6", false},
        {"std:op/mul_i", false},
        {"std:op/mul_l", false},
        {"std:op/mul_f", false},
        {"std:op/mul_d", false},
        {"std:op/mul_c", false},
        {"std:op/mul_z", false},
        {"std:op/mul_bf", false},
        {"std:op/mul_f6", false},
        {"std:op/neg_i", false},
        {"std:op/neg_l", false},
        {"std:op/neg_f", false},
        {"std:op/neg_d", false},
        {"std:op/neg_c", false},
        {"std:op/neg_z", false},
        {"std:op/neg_bf", false},
        {"std:op/neg_f6", false},
        // The comparisons: IEEE comparison on the float types, ordinary comparison on the rest,
        // and content comparison on strings.
        {"std:op/lt_i", false},
        {"std:op/lt_l", false},
        {"std:op/lt_f", false},
        {"std:op/lt_d", false},
        {"std:op/lt_s", false},
        {"std:op/lt_bf", false},
        {"std:op/lt_f6", false},
        {"std:op/le_i", false},
        {"std:op/le_l", false},
        {"std:op/le_f", false},
        {"std:op/le_d", false},
        {"std:op/le_s", false},
        {"std:op/le_bf", false},
        {"std:op/le_f6", false},
        {"std:op/gt_i", false},
        {"std:op/gt_l", false},
        {"std:op/gt_f", false},
        {"std:op/gt_d", false},
        {"std:op/gt_s", false},
        {"std:op/gt_bf", false},
        {"std:op/gt_f6", false},
        {"std:op/ge_i", false},
        {"std:op/ge_l", false},
        {"std:op/ge_f", false},
        {"std:op/ge_d", false},
        {"std:op/ge_s", false},
        {"std:op/ge_bf", false},
        {"std:op/ge_f6", false},
        // Equality: numbers by value, strings and bytes by content, complex numbers part by
        // part.
        {"std:op/eq_i", false},
        {"std:op/eq_l", false},
        {"std:op/eq_f", false},
        {"std:op/eq_d", false},
        {"std:op/eq_b", false},
        {"std:op/eq_s", false},
        {"std:op/eq_c", false},
        {"std:op/eq_z", false},
        // `pow` of the float and complex types is the library call of the same name, which
        // returns inf or NaN outside its domain. The integer powers follow operators/integers 2
        // and are stated in the faulting list: `0 ^ -n` is DivisionByZero.
        {"std:op/pow_f", false},
        {"std:op/pow_d", false},
        {"std:op/pow_c", false},
        {"std:op/pow_c_i", false},
        {"std:op/pow_c_l", false},
        {"std:op/pow_z", false},
        {"std:op/pow_z_i", false},
        {"std:op/pow_z_l", false},
        {"std:op/pow_bf", false},
        {"std:op/pow_f6", false},
        // Division of two floats is its IEEE quotient: a zero divisor gives an infinity or a NaN
        // and raises nothing (design principles 7.1), so no width of it can fault. The semantic
        // declarations state the empty fault table for the scalar and the complex widths and the
        // Camel declarations of the two half widths state no `panic`; this entrance states the same
        // item, which the node reading (`runtime::nodeMayFault`, the record's `panic`) asks.
        {"std:op/div_f", false},
        {"std:op/div_d", false},
        {"std:op/div_bf", false},
        {"std:op/div_f6", false},
        {"std:op/div_c", false},
        {"std:op/div_z", false},
        // A compound assignment on a float or a complex value: the divisor is that type's own
        // division, so a zero one is an infinity or a NaN and there is no fault path (design
        // principles 7.1). Only the integer forms can fault, and they state that below.
        {"std:op/assn_div_f", false},
        {"std:op/assn_div_d", false},
        {"std:op/assn_div_c", false},
        {"std:op/assn_div_z", false},
        {"std:op/assn_div_bf", false},
        {"std:op/assn_div_f6", false},
        // Logic, and the two operators whose answer is a property of a value rather than a
        // computation over one.
        {"std:op/and", false},
        {"std:op/or", false},
        {"std:op/not", false},
        {"std:op/extent_of", false},
        {"std:op/copy", false},
        // Entering has no fault path at all, and that is the design principle it exists for: a step
        // the compiler inserts to make two types meet always succeeds (design principles 5.1). The
        // empty table says the same thing the operator's record and `Type::castEntersFrom` say.
        {"std:op/enter", false},
        // The predicates and measures over a collection walk one and build no value.
        {"std:struct/len_arr", false},
        {"std:struct/len_str", false},
        {"std:struct/len_bytes", false},
        {"std:struct/contains_arr", false},
        {"std:struct/contains_str", false},
        {"std:coll/len", false},
        {"std:coll/has", false},
        {"std:coll/set_contains", false},
        {"std:coll/eq", false},
        {"std:coll/set_is_subset", false},
        {"std:op/eq_bytes", false},
        {"std:op/i8toi8", false},
        {"std:op/booltoi8", false},
        {"std:op/i8toi16", false},
        {"std:op/i16toi16", false},
        {"std:op/booltoi16", false},
        {"std:op/i8toi32", false},
        {"std:op/i16toi32", false},
        {"std:op/booltoi32", false},
        {"std:op/i8toi64", false},
        {"std:op/i16toi64", false},
        {"std:op/booltoi64", false},
        {"std:op/u8tou8", false},
        {"std:op/booltou8", false},
        {"std:op/u8tou16", false},
        {"std:op/u16tou16", false},
        {"std:op/booltou16", false},
        {"std:op/u8tou32", false},
        {"std:op/u16tou32", false},
        {"std:op/u32tou32", false},
        {"std:op/booltou32", false},
        {"std:op/u8tou64", false},
        {"std:op/u16tou64", false},
        {"std:op/u32tou64", false},
        {"std:op/u64tou64", false},
        {"std:op/booltou64", false},
        {"std:op/i8tof32", false},
        {"std:op/i16tof32", false},
        {"std:op/u8tof32", false},
        {"std:op/u16tof32", false},
        {"std:op/u32tof32", false},
        {"std:op/u64tof32", false},
        {"std:op/booltof32", false},
        {"std:op/i8tof64", false},
        {"std:op/i16tof64", false},
        {"std:op/u8tof64", false},
        {"std:op/u16tof64", false},
        {"std:op/u32tof64", false},
        {"std:op/u64tof64", false},
        {"std:op/booltof64", false},
        {"std:op/i8tobf16", false},
        {"std:op/i16tobf16", false},
        {"std:op/u8tobf16", false},
        {"std:op/u16tobf16", false},
        {"std:op/u32tobf16", false},
        {"std:op/u64tobf16", false},
        {"std:op/booltobf16", false},
        {"std:op/f16tobf16", false},
        {"std:op/i8tof16", false},
        {"std:op/i16tof16", false},
        {"std:op/u8tof16", false},
        {"std:op/u16tof16", false},
        {"std:op/u32tof16", false},
        {"std:op/u64tof16", false},
        {"std:op/booltof16", false},
        {"std:op/bf16tof16", false},
        {"std:op/arraytoi8", false},
        {"std:op/arraytoi16", false},
        {"std:op/arraytou8", false},
        {"std:op/arraytou16", false},
        {"std:op/arraytou32", false},
        {"std:op/arraytou64", false},

        // Conversions whose value always fits the target type (design/release/operators/integers,
        // section 4); the existing pairs are stated here too.
        {"std:op/itoi", false},
        {"std:op/itol", false},
        {"std:op/ltol", false},
        {"std:op/itof", false},
        {"std:op/ltof", false},
        {"std:op/ftof", false},
        {"std:op/dtof", false},
        {"std:op/itod", false},
        {"std:op/ltod", false},
        {"std:op/ftod", false},
        {"std:op/dtod", false},
        {"std:op/itobf", false},
        {"std:op/ltobf", false},
        {"std:op/ftobf", false},
        {"std:op/dtobf", false},
        {"std:op/bftobf", false},
        {"std:op/itof6", false},
        {"std:op/ltof6", false},
        {"std:op/ftof6", false},
        {"std:op/dtof6", false},
        {"std:op/f6tof6", false},
        {"std:op/bftof", false},
        {"std:op/bftod", false},
        {"std:op/f6tof", false},
        {"std:op/f6tod", false},
        {"std:op/itoc", false},
        {"std:op/ltoc", false},
        {"std:op/ftoc", false},
        {"std:op/dtoc", false},
        {"std:op/ctoc", false},
        {"std:op/ztoc", false},
        {"std:op/itoz", false},
        {"std:op/ltoz", false},
        {"std:op/ftoz", false},
        {"std:op/dtoz", false},
        {"std:op/ctoz", false},
        {"std:op/ztoz", false},
        {"std:op/atos", false},
        // The six added integer widths: wrapping arithmetic, negation and comparisons never fault
        // (operators/integers section 2); their division, power and compound assignments that can
        // fault are stated in the faulting list below.
        {"std:op/add_i8", false},
        {"std:op/add_i16", false},
        {"std:op/add_u8", false},
        {"std:op/add_u16", false},
        {"std:op/add_u32", false},
        {"std:op/add_u64", false},
        {"std:op/sub_i8", false},
        {"std:op/sub_i16", false},
        {"std:op/sub_u8", false},
        {"std:op/sub_u16", false},
        {"std:op/sub_u32", false},
        {"std:op/sub_u64", false},
        {"std:op/mul_i8", false},
        {"std:op/mul_i16", false},
        {"std:op/mul_u8", false},
        {"std:op/mul_u16", false},
        {"std:op/mul_u32", false},
        {"std:op/mul_u64", false},
        {"std:op/neg_i8", false},
        {"std:op/neg_i16", false},
        {"std:op/neg_u8", false},
        {"std:op/neg_u16", false},
        {"std:op/neg_u32", false},
        {"std:op/neg_u64", false},
        {"std:op/eq_i8", false},
        {"std:op/eq_i16", false},
        {"std:op/eq_u8", false},
        {"std:op/eq_u16", false},
        {"std:op/eq_u32", false},
        {"std:op/eq_u64", false},
        {"std:op/lt_i8", false},
        {"std:op/lt_i16", false},
        {"std:op/lt_u8", false},
        {"std:op/lt_u16", false},
        {"std:op/lt_u32", false},
        {"std:op/lt_u64", false},
        {"std:op/le_i8", false},
        {"std:op/le_i16", false},
        {"std:op/le_u8", false},
        {"std:op/le_u16", false},
        {"std:op/le_u32", false},
        {"std:op/le_u64", false},
        {"std:op/gt_i8", false},
        {"std:op/gt_i16", false},
        {"std:op/gt_u8", false},
        {"std:op/gt_u16", false},
        {"std:op/gt_u32", false},
        {"std:op/gt_u64", false},
        {"std:op/ge_i8", false},
        {"std:op/ge_i16", false},
        {"std:op/ge_u8", false},
        {"std:op/ge_u16", false},
        {"std:op/ge_u32", false},
        {"std:op/ge_u64", false},
    };
    for (const CppPanicStatement &statement : kCppPanicStatements) {
        // The table the passes read and the record's `panic`: the same answer, written once.
        // For the operators `declare` above already gave an empty table (the two complex types'
        // `+ - *` and negation) this states the same empty table again, not a second one.
        table.declareFaults(statement.uri, {});
        camel::ops::CppRegistration registration(statement.uri, statement.panic);
        camel::ops::Registry::instance().registerOperator(registration);
        // Read both stores back, per operator. One item in two places is one statement only while
        // the two agree, and a load that left them disagreeing would be read two different ways by
        // two readers of one graph; this refuses the load and names the operator instead.
        const std::optional<camel::core::OperatorTraits> traits = table.find(statement.uri);
        const auto id                                           = table.lookup(statement.uri);
        const camel::ops::Record *record = id ? table.recordOf(*id) : nullptr;
        const bool tableAnswer           = traits.has_value() ? traits->mayFault : true;
        const bool recordAnswer          = record == nullptr ? true : record->mayFault();
        if (tableAnswer != recordAnswer) {
            throw std::invalid_argument(
                "The operator '" + std::string(statement.uri) +
                "' states `panic` one way at the record and the other in its fault table.");
        }
    }
    // How dear a run of the arithmetic is, relative to the cheapest run of the same machine: the
    // property a cost function reads instead of the operator's name (design principles 9.11, "the
    // cost of an extraction"). A division and a remainder cost eight, a multiplication three, and
    // everything else is left silent and therefore costs one (`Record::relativeCostOf`). The
    // numbers are the ones the kernel's retired `weighted` model held, stated here -- where the
    // operator's owner says it -- instead of by comparing the letters of a URI.
    static constexpr CppCostStatement kCppCostStatements[] = {
        {"std:op/div_i", 8.0},  {"std:op/div_l", 8.0},  {"std:op/div_f", 8.0},
        {"std:op/div_d", 8.0},  {"std:op/div_c", 8.0},  {"std:op/div_z", 8.0},
        {"std:op/div_bf", 8.0}, {"std:op/div_f6", 8.0}, {"std:op/mod_i", 8.0},
        {"std:op/mod_l", 8.0},  {"std:op/mod_f", 8.0},  {"std:op/mod_d", 8.0},
        {"std:op/mod_bf", 8.0}, {"std:op/mod_f6", 8.0}, {"std:op/mul_i", 3.0},
        {"std:op/mul_l", 3.0},  {"std:op/mul_f", 3.0},  {"std:op/mul_d", 3.0},
        {"std:op/mul_c", 3.0},  {"std:op/mul_z", 3.0},  {"std:op/mul_bf", 3.0},
        {"std:op/mul_f6", 3.0},
    };
    for (const CppCostStatement &statement : kCppCostStatements) {
        camel::ops::CppRegistration registration(statement.uri);
        registration.relativeCost(statement.cost);
        camel::ops::Registry::instance().registerOperator(registration);
    }
    // The same statement for the operators that can fault and that no Camel declaration names: the
    // core's own syntax forms (the compound assignments, the generic divisor forms, the two index
    // writes), the enum tag, and the tangent arrays autodiff inserts. The C++ entrance is the only
    // one they have, so `panic` is written here; the fault table is not, because `declare` above
    // states the arithmetic ones and the rest are left at the conservative default. The read-back
    // is the same one the list above takes: the table and the record must answer alike, and a
    // faulting operator whose fault table says otherwise refuses the load instead of loading with
    // two answers.
    static constexpr CppPanicStatement kCppPanicStatementsFaulting[] = {
        // `enum:tag` refuses a value of another tag (operators/enum.h).
        {"std:enum/tag", true},
        // A compound assignment on an integer divides or takes a remainder: a divisor of zero is a
        // fault, as it is for integer `/` and `%`. The float and complex forms are stated as
        // never-faulting in the list above, a zero divisor there being the IEEE infinity or NaN.
        {"std:op/assn_div_i", true},
        {"std:op/assn_div_l", true},
        {"std:op/assn_div_i8", true},
        {"std:op/assn_div_i16", true},
        {"std:op/assn_div_u8", true},
        {"std:op/assn_div_u16", true},
        {"std:op/assn_div_u32", true},
        {"std:op/assn_div_u64", true},
        {"std:op/assn_mod_i", true},
        {"std:op/assn_mod_l", true},
        {"std:op/assn_mod_i8", true},
        {"std:op/assn_mod_i16", true},
        {"std:op/assn_mod_u8", true},
        {"std:op/assn_mod_u16", true},
        {"std:op/assn_mod_u32", true},
        {"std:op/assn_mod_u64", true},
        // A power on an integer width can fault at `0 ^ -n` (operators/integers section 2); the
        // compound form follows the power it is written as.
        {"std:op/pow_i", true},
        {"std:op/pow_l", true},
        {"std:op/pow_i8", true},
        {"std:op/pow_i16", true},
        {"std:op/pow_u8", true},
        {"std:op/pow_u16", true},
        {"std:op/pow_u32", true},
        {"std:op/pow_u64", true},
        {"std:op/assn_pow_i", true},
        {"std:op/assn_pow_l", true},
        {"std:op/assn_pow_i8", true},
        {"std:op/assn_pow_i16", true},
        {"std:op/assn_pow_u8", true},
        {"std:op/assn_pow_u16", true},
        {"std:op/assn_pow_u32", true},
        {"std:op/assn_pow_u64", true},
        // The generic forms the compiler emits before the numeric type is known.
        {"std:op/div", true},
        {"std:op/mod", true},
        // A write at an index outside the array, and a member of a shape at a position it has not.
        {"std:op/set_field", true},
        {"std:op/set_index", true},
        {"std:op/set_index_in_place", true},
        // The tangent arrays autodiff inserts (operators/struct.cpp): a scatter whose index is out
        // of the array is a fault.
        {"std:tangent/add_arr", true},
        {"std:tangent/init_arr", true},
        {"std:tangent/last_arr", true},
        {"std:tangent/scatter_slice_arr", true},
        {"std:tangent/zeros_arr", true},
        {"std:tangent/zeros_n", true},
        // The shape check a call site makes on an extent (design principles 5.4): the value's
        // shape against the extents the call fixed, made where the call runs. It states `panic`
        // because it exists only where the two static types do not settle the question -- there is
        // no call of it that cannot fail. Its kernel is `:op/cast`'s own
        // (`operators/cast.cpp#__cast_value__`), which raises nothing in its own text: what
        // refuses a value of another shape is the type layer's conversion to the parameter's type
        // (`src/kernel/core/type/composite/array.cpp`), so the raise is not in the kernel's file.
        // That is the position `:op/cast` is in, and the reading `scripts/check-operator-panic.mjs`
        // takes of both: the check follows the kernel's call into the class that declares
        // `Type::castSlotFrom` and reaches the raise in that class's overrides, so both read as
        // `panic` kept -- see "the second reading" in the check's header.
        {"std:op/refine_extent", true},
        {"std:op/i16toi8", true},
        {"std:op/i32toi8", true},
        {"std:op/i64toi8", true},
        {"std:op/u8toi8", true},
        {"std:op/u16toi8", true},
        {"std:op/u32toi8", true},
        {"std:op/u64toi8", true},
        {"std:op/f32toi8", true},
        {"std:op/f64toi8", true},
        {"std:op/bf16toi8", true},
        {"std:op/f16toi8", true},
        {"std:op/stringtoi8", true},
        {"std:op/i32toi16", true},
        {"std:op/i64toi16", true},
        {"std:op/u8toi16", true},
        {"std:op/u16toi16", true},
        {"std:op/u32toi16", true},
        {"std:op/u64toi16", true},
        {"std:op/f32toi16", true},
        {"std:op/f64toi16", true},
        {"std:op/bf16toi16", true},
        {"std:op/f16toi16", true},
        {"std:op/stringtoi16", true},
        {"std:op/u8toi32", true},
        {"std:op/u16toi32", true},
        {"std:op/u32toi32", true},
        {"std:op/u64toi32", true},
        {"std:op/u8toi64", true},
        {"std:op/u16toi64", true},
        {"std:op/u32toi64", true},
        {"std:op/u64toi64", true},
        {"std:op/i8tou8", true},
        {"std:op/i16tou8", true},
        {"std:op/i32tou8", true},
        {"std:op/i64tou8", true},
        {"std:op/u16tou8", true},
        {"std:op/u32tou8", true},
        {"std:op/u64tou8", true},
        {"std:op/f32tou8", true},
        {"std:op/f64tou8", true},
        {"std:op/bf16tou8", true},
        {"std:op/f16tou8", true},
        {"std:op/stringtou8", true},
        {"std:op/i8tou16", true},
        {"std:op/i16tou16", true},
        {"std:op/i32tou16", true},
        {"std:op/i64tou16", true},
        {"std:op/u32tou16", true},
        {"std:op/u64tou16", true},
        {"std:op/f32tou16", true},
        {"std:op/f64tou16", true},
        {"std:op/bf16tou16", true},
        {"std:op/f16tou16", true},
        {"std:op/stringtou16", true},
        {"std:op/i8tou32", true},
        {"std:op/i16tou32", true},
        {"std:op/i32tou32", true},
        {"std:op/i64tou32", true},
        {"std:op/u64tou32", true},
        {"std:op/f32tou32", true},
        {"std:op/f64tou32", true},
        {"std:op/bf16tou32", true},
        {"std:op/f16tou32", true},
        {"std:op/stringtou32", true},
        {"std:op/i8tou64", true},
        {"std:op/i16tou64", true},
        {"std:op/i32tou64", true},
        {"std:op/i64tou64", true},
        {"std:op/f32tou64", true},
        {"std:op/f64tou64", true},
        {"std:op/bf16tou64", true},
        {"std:op/f16tou64", true},
        {"std:op/stringtou64", true},

        // Conversions that can fail: narrowing or cross-sign integers, a float read as an integer,
        // a text read as a number (design/release/operators/integers, section 4), the existing
        // pairs included.
        {"std:op/ltoi", true},
        {"std:op/ftoi", true},
        {"std:op/dtoi", true},
        {"std:op/stoi", true},
        {"std:op/bftoi", true},
        {"std:op/f6toi", true},
        {"std:op/ftol", true},
        {"std:op/dtol", true},
        {"std:op/stol", true},
        {"std:op/bftol", true},
        {"std:op/f6tol", true},
        {"std:op/stof", true},
        {"std:op/stod", true},
        {"std:op/stobf", true},
        {"std:op/stof6", true},
    };
    // The one operator whose fault is a shape rather than an operand's value: the check a call site
    // makes on an extent fails when the value's shape is not the one the call fixed, and nothing
    // else about it fails (`FaultKind::ShapeMismatch`, the value being operand 0). The read-back in
    // the loop below is what says the record agrees with the table that a call can fault; this
    // states *how*.
    table.declareFaults("std:op/refine_extent", {{FaultKind::ShapeMismatch, 0}});
    for (const CppPanicStatement &statement : kCppPanicStatementsFaulting) {
        camel::ops::CppRegistration registration(statement.uri, statement.panic);
        camel::ops::Registry::instance().registerOperator(registration);
        const std::optional<camel::core::OperatorTraits> traits = table.find(statement.uri);
        const auto id                                           = table.lookup(statement.uri);
        const camel::ops::Record *record = id ? table.recordOf(*id) : nullptr;
        const bool tableAnswer           = traits.has_value() ? traits->mayFault : true;
        const bool recordAnswer          = record == nullptr ? true : record->mayFault();
        if (tableAnswer != recordAnswer) {
            throw std::invalid_argument(
                "The operator '" + std::string(statement.uri) +
                "' states `panic` at the C++ entrance while its fault table states that a call "
                "cannot fault.");
        }
    }
    // `:op/tag_unwrap` is the one operator of the tagged forms that faults: a null where the tag
    // has already been read (`src/kernel/builtin/operators/tagged.cpp`). The fault is of no
    // operand's value -- it is the absence of one -- and it is the compiler's own error, so it
    // names no arithmetic kind.
    table.declareFaults("std:op/tag_unwrap", {{FaultKind::Other, 0}});
    // The operators written to see a failure and decide for it: `!!`'s two halves
    // (`:op/tag_is_error` reads which arm a `T!` is, `:op/tag_error_value` the payload of an ok)
    // and `case error`'s (`:op/tag_error_info` reads the error). One declaration here, where the
    // operators are registered, and the run reads it instead of the name: a failure at a position
    // the node's own signature does not read as `T!` keeps an operator from running unless its
    // operator says it was written for one (camel/execute/operator_call.h, `faultAmongInputs`;
    // docs/design/release/internals/exec-relation.cn.md). A failure on a `T!` parameter of the
    // chosen signature is the operator's own to read and needs no declaration.
    for (const std::string_view reader :
         {"std:op/tag_is_error", "std:op/tag_error_value", "std:op/tag_error_info"}) {
        table.declareHandlesFaults(reader);
    }
}

} // namespace

void declareBuiltinOperatorSemantics() {
    const std::vector<FaultSpec> none;
    const std::vector<FaultSpec> zeroDivisor = {{FaultKind::DivisionByZero, 1}};
    // + - * on floats: a chain of them may be reassociated (a sum is a reduction) or contracted
    // into fused multiply-adds, computed at another precision, or rewritten under the
    // finite_math assumptions, each only with the permission.
    constexpr PermissionMask kAddMul = kReassociate | kContract | kChangePrecision | kFiniteMath;
    // Division: an approximate reciprocal or division is approx_math.
    constexpr PermissionMask kDiv = kApproxMath | kChangePrecision | kFiniteMath;
    // `+ - *`, negation and the comparisons have no fault path: integer arithmetic wraps,
    // floating-point arithmetic rounds and a comparison only compares. An integer `div` and the
    // `%` are the two of a numeric type that fault (a zero divisor); a float `div` has no fault
    // path either, a zero divisor being the IEEE infinity or NaN (design principles 7.1). The
    // scalar `mul` and `neg` state the empty table themselves; the never-faulting operators that
    // have no numeric semantics of their own are in the table `declareBuiltinOperatorFaults` below.
    for (const NumericType &t : kNumericTypes) {
        if (t.isFloat) {
            declare("add", t, rounded(t, kAddMul, "a + b, rounded once"), none);
            declare("sub", t, rounded(t, kAddMul, "a - b, rounded once"), none);
            declare("mul", t, rounded(t, kAddMul, "a * b, rounded once"), none);
            declare(
                "div",
                t,
                rounded(t, kDiv, "a / b, rounded once; b = +0 or -0 gives infinity or NaN"),
                none);
        } else {
            declare("add", t, exact(t, "a + b, wrapping"), none);
            declare("sub", t, exact(t, "a - b, wrapping"), none);
            declare("mul", t, exact(t, "a * b, wrapping"), none);
            declare(
                "div",
                t,
                exact(t, "a / b truncated toward zero; b = 0 is a fault"),
                zeroDivisor);
            declare("mod", t, exact(t, "the remainder of a / b; b = 0 is a fault"), zeroDivisor);
        }
        declare("neg", t, exact(t, t.isFloat ? "-a: the sign flipped" : "-a, wrapping"), none);
        for (const char *cmp : {"lt", "le", "gt", "ge"}) {
            declare(
                cmp,
                t,
                exact(
                    t,
                    t.isFloat ? "IEEE comparison (false when either side is NaN)" : "comparison"),
                none);
        }
    }
    // The complex numbers: `+ - * /` and negation, each part rounded once in its own type. No
    // ordering and no `%` (cf. design principles 5.1); equality is content equality of the
    // parts and has no numeric semantics of its own.
    for (const NumericType &t : kComplexTypes) {
        const TypeCode part = t.type == TypeCode::Complex64 ? TypeCode::Float32 : TypeCode::Float64;
        NumericSemantics add =
            rounded(t, kAddMul, "a + b: each part added and rounded once in the part's type");
        add.compute = part;
        NumericSemantics sub =
            rounded(t, kAddMul, "a - b: each part subtracted and rounded once in the part's type");
        sub.compute = part;
        NumericSemantics mul =
            rounded(t, kAddMul, "a * b: (ac - bd) + (ad + bc)i, each part rounded once");
        mul.compute = part;
        NumericSemantics div =
            rounded(t, kDiv, "a / b: each part divided and rounded once in the part's type");
        div.compute = part;
        declare("add", t, std::move(add), none);
        declare("sub", t, std::move(sub), none);
        // Each part is rounded, never range-checked, so none of these has a fault path -- a zero
        // divisor is the parts' IEEE division, an infinity or a NaN (design principles 7.1); the
        // complex operators have no entry in the trait, so the list is written here.
        declare("mul", t, std::move(mul), none);
        declare("div", t, std::move(div), none);
        declare(
            "neg",
            t,
            NumericSemantics{
                .cls         = NumericClass::Exact,
                .compute     = TypeCode::Void,
                .sensitiveTo = kFiniteMath,
                .algorithm   = "-a: the sign of each part flipped",
            },
            none);
    }
    // The half widths' product (design principles 7.3: `bf16` and `f16` are floating types of the
    // language, and a rule that multiplies their tangents by a coefficient is the same rule). The
    // statement is the multiplication's alone -- see `declareProductLaw` for what it is for and
    // what is deliberately left unsaid.
    declareProductLaw("bf", TypeCode::BFloat16);
    declareProductLaw("f6", TypeCode::Float16);
    declareConversionRanges();
    declareBuiltinOperatorFaults();
    declareElementCalls();
    declareRangeConstructors();
}

bool storesIntoCell(std::string_view name) { return name.starts_with("op/assn"); }

void declareBuiltinOperatorResources(std::span<const std::string_view> names) {
    auto &table     = OperatorTable::instance();
    const auto cell = [](AccessMode mode) {
        return operandAccess(ResourceClass::Variable, 0, mode);
    };
    // The assignments: `=` stores its second operand into the cell, and a compound assignment
    // reads the cell, combines and stores. What either gives is the version of the variable --
    // the cell itself (design principles 2.1: a write produces this version's cell,
    // and the value it wrote is its second operand, where a position that wants the value takes
    // it) -- so the result names operand 0, the cell, and never the value written or an object
    // that value holds. The cell is the resource: two writes of one variable are one resource
    // and two variables are two (design principles 3.3 and 10.5), which is what lets a read of
    // one variable be told from a read of another.
    const auto cellResult = [] {
        return ResultAlias{.kind = ResultAlias::Kind::Same, .operand = 0};
    };
    for (std::string_view name : names) {
        if (!storesIntoCell(name)) {
            continue;
        }
        const std::string uri =
            std::string(camel::core::kCoreOperatorProtocol) + ":" + std::string(name);
        const std::string_view rest = name.substr(std::string_view("op/assn").size());
        // Writing a variable is not an effect (design principles 3.1 and 3.5):
        // the cell is one of the program's own variables, so an assignment is
        // state-only -- it changes what the program keeps and nothing outside it. The access list
        // below says the same thing one operand at a time; this is the word that keeps the reading
        // from falling back to "an effect was declared and nothing itemized, so it reaches
        // everything".
        table.set(uri, {.stateOnly = true});
        ResourceSpec spec;
        if (rest.empty() || (rest.size() == 2 && rest[0] == '_')) {
            spec = ResourceSpec{.accesses = {cell(AccessMode::Write)}, .result = cellResult()};
        } else {
            spec = ResourceSpec{
                .accesses = {cell(AccessMode::ReadModifyWrite)},
                .result   = cellResult()};
        }
        table.declareResources(uri, std::move(spec));
    }
    // The in-place element set of a path assignment: it changes the array it was given
    // and returns it, whole.
    table.declareResources(
        "std:op/set_index_in_place",
        ResourceSpec{
            .accesses = {operandAccess(ResourceClass::Object, 0, AccessMode::ReadModifyWrite)},
            .result   = ResultAlias{.kind = ResultAlias::Kind::Same, .operand = 0}});
    // The console and the profiler: state outside the values, visible outside the program.
    // The console is one resource with three channels (design principles 3.3): standard output,
    // standard error and standard input all reach the person at the terminal, so a writer of any
    // of them names the one resource, and the order the writes are written in is the order they
    // reach that person.
    for (const char *uri : {"std:io/print", "std:io/println"}) {
        table.declareResources(
            uri,
            ResourceSpec{
                .accesses       = {ambientAccess("console", AccessMode::Write)},
                .externalEffect = true});
    }
    table.declareResources(
        "std:io/eprintln",
        ResourceSpec{
            .accesses       = {ambientAccess("console", AccessMode::Write)},
            .externalEffect = true});
    for (const char *uri :
         {"std:profiler/begin",
          "std:profiler/end",
          "std:profiler/instant",
          "std:profiler/enable"}) {
        table.declareResources(
            uri,
            ResourceSpec{
                .accesses       = {ambientAccess("profiler", AccessMode::ReadModifyWrite)},
                .externalEffect = true});
    }
    // The private copy of an array that one state of a loop whose body only appends to it starts
    // from -- the plan decides that state (`runtime::planLoopStateReuse`) -- is pure and declared
    // in the pure list of
    // `registerBuiltinOperatorTraits`: `copyWithRoom` allocates a new array, fills it with the
    // elements of the one it is given and leaves that one exactly as it was. The loop-state append
    // (`:struct/append_arr_owned`) sits in the same list, for the reason `:struct/append_arr` is:
    // it appends inside storage the program holds alone and copies when it does not, so what a
    // program with a second holder of the array sees does not change. Its parameter is ordinary,
    // not `var` -- it promises nothing about the array it is handed -- and a declared write through
    // an ordinary parameter is refused by the declaration check, which is the same answer.

    // `std::mem::blocks()` reports the block counters of the process: state outside the program,
    // read and never written. Reads are dependencies and not effects, so the call is ordered by the
    // values it gives -- and it is not pure, because those values change without an argument
    // changing (design principles 3.3: an observer of a counter the program does not own).
    table.declareResources("std:op/mem_blocks", externalAmbient("heap", AccessMode::Read));
    // `std::mem::collect()` runs one collection of that same heap: it takes back what nothing
    // holds any more, so the blocks the counters count change. The access is a write of the same
    // ambient state the counters are read from -- that is what orders a reading taken after it
    // against it, and what keeps it from being hoisted, folded or dropped.
    table.declareResources(
        camel::core::kMemCollectOperatorUri,
        externalAmbient("heap", AccessMode::Write));
    // `:macro/cmp` is pure and declared in the pure list of `registerBuiltinOperatorTraits`: its
    // executor answers the null slot and the compiler makes no node of it
    // (src/compile/src/gct/builder.cpp, `ReservedDataOp::Comp`), and the two operands are function
    // values it never calls.
    // The marked call a fault boundary makes gives what the callee gave, which may be an object
    // the callee holds: nothing is known about the result, and the accesses are the function's.
    // Its function is the first ordinary operand (operator_semantics.h, `ElementCalls`, and the
    // resolver of the marked call in tagged.cpp).
    table.declareResources(
        "std:mark/isolate",
        ResourceSpec{
            .result          = ResultAlias{.kind = ResultAlias::Kind::Unknown},
            .functionOperand = ResourceBinding{.kind = ResourceBinding::Kind::Norm}});
}
