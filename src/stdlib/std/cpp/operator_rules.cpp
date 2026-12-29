// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "operator_rules.h"

#include "builtin/operators/struct.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/members.h"
#include "camel/graph/oper_shape.h"
#include "fault_sites.h"

#include <format>
#include <set>
#include <string>
#include <unordered_map>

namespace camel::passes::cpp {

using camel::core::error::RuntimeDiag;
using camel::core::type::ArrayType;
using camel::core::type::asArrayType;
using camel::core::type::asStreamType;
using camel::core::type::TupleType;
using camel::core::type::TypeCode;

std::string OperatorCall::operand(size_t i) const {
    const CppValue &v = norm(i);
    if (!v.literal || normType(i) == nullptr || normType(i)->code() != TypeCode::Int64) {
        return v.text;
    }
    for (size_t k = 0; k < normCount(); ++k) {
        if (!norm(k).literal) {
            return v.text; // the other operand fixes the overload
        }
    }
    return std::format("int64_t{{{}}}", v.text);
}

namespace {

/// The plan's answer for an update, as the tag the standalone runtime takes (`rt::Reuse`,
/// camel/standalone/array.h). The verdict is the reading's (`updateVerdictOf`,
/// camel/runtime/storage_reuse.h), and this is the only place it is named for the generated code,
/// so a row of `camel inspect --copies` and the argument of the call it describes cannot drift.
/// `Declared` -- an operator that only claims it reuses its operand -- is the block's count here
/// too: the claim *is* that the leaf asks the array, which is what such a declaration promises
/// (design principles 8.8).
std::string reuseTag(OperatorCall &call) {
    const std::optional<camel::runtime::UpdateVerdict> verdict = call.reuseVerdict();
    if (!verdict.has_value()) {
        // The node is not an update: asking the block is the answer that never writes storage
        // another value holds.
        return "rt::Reuse::ByCount";
    }
    switch (*verdict) {
    case camel::runtime::UpdateVerdict::InPlace:
        return "rt::Reuse::InPlace";
    case camel::runtime::UpdateVerdict::Copied:
    case camel::runtime::UpdateVerdict::Undecided:
        // `Copied`: the plan proved the copy. `Undecided`: the plan holds the node and decided
        // nothing -- the copying form allocates the result by construction, and that is what the
        // runtime entry does with `Copy`. The reading keeps the two apart; the call this rule
        // writes is the same one, because the two rows describe one run and the form is the same.
        return "rt::Reuse::Copy";
    case camel::runtime::UpdateVerdict::ByCount:
    case camel::runtime::UpdateVerdict::Declared:
        break;
    }
    return "rt::Reuse::ByCount";
}

using Rules = std::unordered_map<std::string, OperatorRule, std::hash<std::string>>;

/// The marks of the first `n` values a runtime function passes to fault().
std::vector<std::string> marks(size_t n) {
    std::vector<std::string> out;
    for (size_t k = 0; k < n; ++k) {
        out.push_back(SiteTable::valueMark(k));
    }
    return out;
}

/// The element type of an integer array the elementwise rules below translate (`+ - * / % ^`,
/// unary `-`, comparisons), or null for anything else: a non-array, or an array whose element is
/// not one of the eight integer widths (a float array, a bool array, a struct array).
const Type *integerArrayElementType(const Type *type) {
    const ArrayType *array = asArrayType(type);
    if (array == nullptr || array->elemType() == nullptr ||
        !camel::core::type::isIntegerScalar(array->elemType()->code())) {
        return nullptr;
    }
    return array->elemType();
}

/// The C++ name of an integer scalar of `code` (`int8_t` ... `uint64_t`), the element type a
/// `rt::Array<T>` of it is spelt with; null for anything that is not one of the eight widths.
const char *integerScalarCppName(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
        return "int8_t";
    case TypeCode::Int16:
        return "int16_t";
    case TypeCode::Int32:
        return "int32_t";
    case TypeCode::Int64:
        return "int64_t";
    case TypeCode::UInt8:
        return "uint8_t";
    case TypeCode::UInt16:
        return "uint16_t";
    case TypeCode::UInt32:
        return "uint32_t";
    case TypeCode::UInt64:
        return "uint64_t";
    default:
        return nullptr;
    }
}

/// The Site of the fault a reduction raises for an axis written negative: the operator is named and
/// the axis is in the sentence, which is the interpreter's own (`reduceAxis`, "the axis -1 is
/// negative: an axis is a position counted from 0" -- design principles 7.4), so a program faults
/// the same way on whichever back end runs it. The axis is the one value the fault passes.
std::string negativeAxis(OperatorCall &call, const char *name) {
    return call.site(
        RuntimeDiag::InvalidArgument,
        {name,
         std::format(
             "the axis {} is negative: an axis is a position counted from 0",
             SiteTable::valueMark(0))});
}

std::string joinedNorm(OperatorCall &call, size_t from = 0) {
    std::string out;
    for (size_t i = from; i < call.normCount(); ++i) {
        if (!out.empty()) {
            out += ", ";
        }
        out += call.norm(i).text;
    }
    return out;
}

std::string joinedWith(OperatorCall &call, size_t from = 0) {
    std::string out;
    for (size_t i = from; i < call.withCount(); ++i) {
        if (!out.empty()) {
            out += ", ";
        }
        out += call.with(i).text;
    }
    return out;
}

OperatorRule infix(const char *symbol) {
    return {
        [symbol](OperatorCall &c) -> std::optional<std::string> {
            return std::format("({} {} {})", c.norm(0).text, symbol, c.norm(1).text);
        },
        true,
    };
}

OperatorRule prefix(const char *symbol) {
    return {
        [symbol](OperatorCall &c) -> std::optional<std::string> {
            // Parenthesized, and the operand too when it starts with an operator itself
            // (`-(-x)`, never `--x`).
            const std::string &x = c.norm(0).text;
            const bool bare      = !x.empty() && x.find_first_of("+-!~(") != 0;
            return bare ? std::format("({}{})", symbol, x) : std::format("({}({}))", symbol, x);
        },
        true,
    };
}

/// An operator of the standalone runtime that cannot fault: `rt::name(a, b, ...)`.
OperatorRule runtimeFunction(const char *name, bool inlinable = true) {
    return {
        [name](OperatorCall &c) -> std::optional<std::string> {
            std::string args;
            for (size_t i = 0; i < c.normCount(); ++i) {
                args += (i ? ", " : "") + c.operand(i);
            }
            return std::format("rt::{}({})", name, args);
        },
        inlinable,
    };
}

/// One that can: `rt::name(a, b, ..., site)`, the site's report taking `values` values.
OperatorRule faultingFunction(const char *name, RuntimeDiag kind, size_t values) {
    return {
        [name, kind, values](OperatorCall &c) -> std::optional<std::string> {
            std::string args;
            for (size_t i = 0; i < c.normCount(); ++i) {
                args += c.operand(i) + ", ";
            }
            return std::format("rt::{}({}{})", name, args, c.site(kind, marks(values)));
        },
        false,
    };
}

/// `rt::name(x, w)`: the value and the one `with` argument (`xs->append<x>`).
OperatorRule withArgument(const char *name) {
    return {
        [name](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::{}({}, {})", name, c.norm(0).text, c.with(0).text);
        },
        true,
    };
}

/// The element type of an array type, or null when `type` is not one.
const Type *arrayElementOf(const Type *type) {
    const ArrayType *array = asArrayType(type);
    return array != nullptr ? array->elemType() : nullptr;
}

/// The C++ element type an empty literal (`[]`, of type `void[]`) takes from the position it fills,
/// or nothing when the operand is not one: an empty literal has no element type of its own, so the
/// position's -- `position` is the element type that position gives -- is the one it is written
/// with. `rt::Array<void>` is not an array any operator takes, and C++ cannot convert one.
std::string emptyLiteralElement(OperatorCall &c, const Type *position) {
    const Type *element = arrayElementOf(c.normType(0));
    if (element == nullptr || element->code() != TypeCode::Void) {
        return {};
    }
    if (position == nullptr || position->code() == TypeCode::Void) {
        return {};
    }
    const std::string written = c.cppType(position);
    return written == "void" ? std::string() : written;
}

/// `x.name()`: a part of a tagged value (opt.h).
OperatorRule method(const char *name) {
    return {
        [name](OperatorCall &c) -> std::optional<std::string> {
            return std::format("{}.{}()", c.norm(0).text, name);
        },
        true,
    };
}

OperatorRule cast(const char *type) {
    return {
        [type](OperatorCall &c) -> std::optional<std::string> {
            return std::format("static_cast<{}>({})", type, c.norm(0).text);
        },
        true,
    };
}

OperatorRule identity() {
    return {[](OperatorCall &c) -> std::optional<std::string> { return c.norm(0).text; }, true};
}

/// A number as a complex value of the width `to` (`c64(x)`, `c128(x)`):
/// `rt::complexFromReal<float>(x)` (include/camel/rt/complex.h).
OperatorRule complexFromReal(const char *to) {
    return {
        [to](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::complexFromReal<{}>({})", to, c.norm(0).text);
        },
        true,
    };
}

/// A complex value in the width `to` (`c64(z)`, `c128(z)`): `rt::complexFromComplex<double>(z)`.
OperatorRule complexFromComplex(const char *to) {
    return {
        [to](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::complexFromComplex<{}>({})", to, c.norm(0).text);
        },
        true,
    };
}

/// A conversion that can fault (cast.cpp, camel/core/numeric_convert.h): `rt::fn<To>(x,
/// "target", site)`; the report has three values (numeric_convert.h names them).
OperatorRule
checkedConversion(const char *function, const char *to, const char *target, RuntimeDiag kind) {
    return {
        [function, to, target, kind](OperatorCall &c) -> std::optional<std::string> {
            return std::format(
                "rt::{}<{}>({}, \"{}\", {})",
                function,
                to,
                c.norm(0).text,
                target,
                c.site(kind, marks(3)));
        },
        false,
    };
}

/// A text conversion that can fault with either cause (cast.cpp, camel/core/numeric_convert.h):
/// `rt::fn<To>(x, invalidSite, rangeSite)`. The two reports say what a text that is not a number
/// is refused with, and what a number the type cannot hold is refused with (the target, what the
/// text must be, and the range are in the rendered messages); only the text itself is a value
/// when the fault happens.
OperatorRule checkedTextConversion(
    const char *function, const char *to, const char *target, const char *what,
    std::string rangeReason) {
    return {
        [function, to, target, what, rangeReason = std::move(rangeReason)](
            OperatorCall &c) -> std::optional<std::string> {
            const std::string text = SiteTable::valueMark(0);
            return std::format(
                "rt::{}<{}>({}, {}, {})",
                function,
                to,
                c.norm(0).text,
                c.site(RuntimeDiag::InvalidNumberText, {text, target, what}),
                c.site(RuntimeDiag::ConversionOutOfRange, {"'" + text + "'", target, rangeReason}));
        },
        false};
}

/// A bf16 or an f16 read from a text (`bf16(s)`; cast.cpp __stobf__): `rt::halfFromText<To>(x,
/// invalidSite, rangeSite)`. The text is read as f32 first, so a text that is not a number and one
/// beyond f32 are the f32 refusals, with the element type's name in them as the runtime's own path
/// puts it; the third report is the range of the element type itself (camel/core/
/// numeric_convert_half.h, the same sentences).
///
/// The last two are one diagnostic at one place, so they are one site: the range sits in the
/// message as a value, and the runtime fills in the range it met -- f32's for a text beyond f32,
/// the element type's for a number f32 holds and the type does not. Two sites of one kind at one
/// node are one site (`SiteTable::siteFor` is keyed by node and kind), and asking for both would
/// hand the second the first's text.
OperatorRule halfFromTextRule(const char *to, const char *target) {
    return {
        [to, target](OperatorCall &c) -> std::optional<std::string> {
            const std::string text  = SiteTable::valueMark(0);
            const std::string range = SiteTable::valueMark(1);
            return std::format(
                "rt::halfFromText<{}>({}, {}, {})",
                to,
                c.norm(0).text,
                c.site(RuntimeDiag::InvalidNumberText, {text, target, "a number"}),
                c.site(
                    RuntimeDiag::ConversionOutOfRange,
                    {"'" + text + "'",
                     target,
                     std::format("the value is outside the range of {} ({})", target, range)}));
        },
        false};
}

/// `std::f(x)` of <cmath> (modules/math/operators.cpp). With `toFloat`, an integer argument
/// is converted first, as __math_sqrt__ does: an i32 to f32, an int to float.
OperatorRule cmath(const char *function, bool toFloat = false) {
    return {
        [function, toFloat](OperatorCall &c) -> std::optional<std::string> {
            const Type *t = c.normType(0);
            std::string x = c.norm(0).text;
            if (toFloat && t != nullptr && t->code() == TypeCode::Int32) {
                x = std::format("static_cast<float>({})", x);
            } else if (toFloat && t != nullptr && t->code() == TypeCode::Int64) {
                x = std::format("static_cast<double>({})", x);
            } else if (c.norm(0).literal && t != nullptr && t->code() == TypeCode::Int64) {
                x = std::format("int64_t{{{}}}", x);
            }
            return std::format("std::{}({})", function, x);
        },
        true,
    };
}

/// Whether a value of `type` holds a stream somewhere in it: a tuple's or struct's field, an
/// array's element, a nullable's payload, an enum's variant field -- the positions
/// camel/core/type/members.h lists. A function value's parameters are not walked: its text is its
/// signature, which holds no value of the capture.
bool holdsStream(const Type *type, std::set<const Type *> &seen) {
    if (type == nullptr || !seen.insert(type).second) {
        return false;
    }
    if (type->code() == TypeCode::Stream) {
        return true;
    }
    if (type->code() == TypeCode::Function) {
        return false;
    }
    bool found = false;
    camel::core::type::forEachTypeMember(type, [&](const Type *member) {
        if (!found && holdsStream(member, seen)) {
            found = true;
        }
    });
    return found;
}

bool holdsStream(const Type *type) {
    std::set<const Type *> seen;
    return holdsStream(type, seen);
}

/// `==` and `!=` on a value that holds a stream: the interpreter compares the recipe itself (a
/// sequence's count, or the graph and construct a recipe was made from), which the translation's
/// stream value does not carry, so the rule says no and the translator refuses the comparison,
/// naming the operator and the value's type (docs/design/targets/cpp.cn.md 7). A comparison of
/// values that hold no stream is the plain C++ operator on their parts.
OperatorRule equality(const char *symbol) {
    return {
        [symbol](OperatorCall &c) -> std::optional<std::string> {
            for (size_t i = 0; i < c.normCount(); ++i) {
                if (holdsStream(c.normType(i))) {
                    return std::nullopt;
                }
            }
            return std::format("({} {} {})", c.norm(0).text, symbol, c.norm(1).text);
        },
        true,
    };
}

/// `string(x)` (cast.cpp, `std:op/atos`): the text of a value of any type. A value that holds a
/// stream has no text this target can write -- the interpreter's names the run (a sequence's
/// count, or the graph and construct of a recipe) -- so the rule says no and the translator
/// refuses the conversion; any other value's text is `rt::toText`.
OperatorRule toText() {
    return {
        [](OperatorCall &c) -> std::optional<std::string> {
            for (size_t i = 0; i < c.normCount(); ++i) {
                if (holdsStream(c.normType(i))) {
                    return std::nullopt;
                }
            }
            std::string args;
            for (size_t i = 0; i < c.normCount(); ++i) {
                args += (i ? ", " : "") + c.operand(i);
            }
            return std::format("rt::toText({})", args);
        },
        true,
    };
}

/// `println` and `print` (src/kernel/builtin/operators/io.cpp): without a format string the texts
/// separated by blanks; with one (the `with` argument) the formatted text. A value that holds a
/// stream has no text this target can write: the interpreter's names the run (a sequence's count,
/// or the graph and construct of a recipe), and a recipe value holds none of those, so the rule
/// says no and the translator refuses the call, naming the operator and the value's type.
OperatorRule printing(const char *plain, const char *formatted) {
    return {
        [plain, formatted](OperatorCall &c) -> std::optional<std::string> {
            for (size_t i = 0; i < c.normCount(); ++i) {
                if (holdsStream(c.normType(i))) {
                    return std::nullopt;
                }
            }
            if (c.withCount() == 0) {
                return std::format("rt::{}({})", plain, joinedNorm(c));
            }
            const std::string values = joinedNorm(c);
            return std::format(
                "rt::{}({}, {}{}{})",
                formatted,
                c.with(0).text,
                c.site(RuntimeDiag::FormatFailed, marks(2)),
                values.empty() ? "" : ", ",
                values);
        },
        false,
    };
}

/// `debug::print` (src/kernel/builtin/operators/io.cpp, __op_debug_print__): the observation of a
/// value on its way through a pipeline. What it writes is what `print` writes -- the arguments' own
/// text, or the text their format makes of them -- on the standard error, after the place the call
/// was written, and its first argument is what it gives back (design principles 3.1). The place is
/// the last ordinary argument, which the compiler fills in (debug.cml, CallSpec::callSiteAtArity);
/// the runtime writes `[place] text` and a line end, so a program that writes the operator without
/// a place -- the interpreter's own rule is that more than one ordinary argument makes the last one
/// the place -- reads as `[] text`, and the two agree.
OperatorRule debugPrinting() {
    return {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() < 2) {
                return std::nullopt;
            }
            for (size_t i = 0; i + 1 < c.normCount(); ++i) {
                if (holdsStream(c.normType(i))) {
                    return std::nullopt;
                }
            }
            std::string values;
            for (size_t i = 0; i + 1 < c.normCount(); ++i) {
                values += (i ? ", " : "") + c.norm(i).text;
            }
            const std::string place = c.norm(c.normCount() - 1).text;
            if (c.withCount() == 0) {
                return std::format("rt::debugPrint({}, {})", place, values);
            }
            return std::format(
                "rt::debugPrintFormatted({}, {}{}{})",
                place,
                c.with(0).text,
                values.empty() ? "" : ", ",
                values);
        },
        false,
    };
}

Rules buildRules() {
    Rules r;

    // ---- Arithmetic (ops.cpp: __builtin__add_ll__ ... __builtin__pow__) ----
    // Every integer width has its own rule: `+`, `-`, `*`, unary `-` and bitwise `~` wrap or
    // complement at that width, and the runtime helpers take both operands at that width (an infix
    // expression would be promoted to `int` for the narrow widths).
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        r[std::format("std:op/add_{}", t)] = runtimeFunction("add");
        r[std::format("std:op/sub_{}", t)] = runtimeFunction("sub");
        r[std::format("std:op/mul_{}", t)] = runtimeFunction("mul");
        r[std::format("std:op/neg_{}", t)] = runtimeFunction("neg");
        r[std::format("std:op/mod_{}", t)] =
            faultingFunction("mod", RuntimeDiag::DivisionByZero, 0);
        r[std::format("std:op/inv_{}", t)] = runtimeFunction("inv");
    }
    for (const char *t : {"f", "d"}) {
        r[std::format("std:op/add_{}", t)] = infix("+");
        r[std::format("std:op/sub_{}", t)] = infix("-");
        r[std::format("std:op/mul_{}", t)] = infix("*");
        r[std::format("std:op/neg_{}", t)] = prefix("-");
    }
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        // An integer division by zero is a fault; a float one is the IEEE division and cannot
        // fault, so it takes no site (design principles 8.1). An integer power of a zero base
        // with a negative exponent is the same division by zero (operators/integers section 2),
        // so the integer power carries a site too.
        r[std::format("std:op/div_{}", t)] =
            faultingFunction("div", RuntimeDiag::DivisionByZero, 0);
        r[std::format("std:op/pow_{}", t)] =
            faultingFunction("pow", RuntimeDiag::DivisionByZero, 0);
    }
    for (const char *t : {"f", "d"}) {
        r[std::format("std:op/div_{}", t)] = runtimeFunction("div");
        r[std::format("std:op/pow_{}", t)] = runtimeFunction("pow");
    }

    // ---- Reduced-precision arithmetic (half_ops.cpp; include/camel/rt/half.h) ----
    // The operators of the standalone type compute in f32 and round once on store, which is the one
    // arithmetic path of the element type (design principles 8.3), so `+`, `-`, `*` and unary `-`
    // are written as the f32 ones are. `/` is rt::div for the same reason: it computes in f32 and
    // rounds once, and a zero divisor is that division's infinity or NaN, never a fault. `^` is
    // rt::pow, whose result is rounded once like every other, and a comparison is the comparison of
    // the widened values: the two zeros are equal and a NaN is ordered against nothing.
    for (const char *t : {"bf", "f6"}) {
        r[std::format("std:op/add_{}", t)] = infix("+");
        r[std::format("std:op/sub_{}", t)] = infix("-");
        r[std::format("std:op/mul_{}", t)] = infix("*");
        r[std::format("std:op/neg_{}", t)] = prefix("-");
        r[std::format("std:op/div_{}", t)] = runtimeFunction("div");
        r[std::format("std:op/pow_{}", t)] = runtimeFunction("pow");
        r[std::format("std:op/lt_{}", t)]  = infix("<");
        r[std::format("std:op/le_{}", t)]  = infix("<=");
        r[std::format("std:op/gt_{}", t)]  = infix(">");
        r[std::format("std:op/ge_{}", t)]  = infix(">=");
        r[std::format("std:op/eq_{}", t)]  = infix("==");
    }

    // ---- Complex numbers (ops.cpp complexBinary, complexPower; include/camel/standalone/
    // complex.h) ----
    // `+`, `-`, `*`, unary `-`, `==` and `!=` are std::complex's, whose arithmetic is the two
    // parts' arithmetic in the value's width; `/` is that division too, so a zero divisor is an
    // infinity or a NaN and not a fault (design principles 8.1); `^` is the runtime's
    // complexPower, an integer exponent by repeated squaring and any other through std::pow.
    for (const char *t : {"c", "z"}) {
        r[std::format("std:op/add_{}", t)] = infix("+");
        r[std::format("std:op/sub_{}", t)] = infix("-");
        r[std::format("std:op/mul_{}", t)] = infix("*");
        r[std::format("std:op/neg_{}", t)] = prefix("-");
        r[std::format("std:op/div_{}", t)] = runtimeFunction("complexDiv");
        r[std::format("std:op/eq_{}", t)]  = infix("==");
        r[std::format("std:op/pow_{}", t)] = runtimeFunction("pow");
        for (const char *e : {"i", "l"}) {
            r[std::format("std:op/pow_{}_{}", t, e)] = runtimeFunction("pow");
        }
    }

    // ---- Comparisons (ops.cpp: __builtin__eq__, __builtin__lt_s__, ...) ----
    // Floats compare as numbers (NaN equals nothing); strings by their bytes.
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64", "f", "d", "s"}) {
        r[std::format("std:op/lt_{}", t)] = infix("<");
        r[std::format("std:op/le_{}", t)] = infix("<=");
        r[std::format("std:op/gt_{}", t)] = infix(">");
        r[std::format("std:op/ge_{}", t)] = infix(">=");
    }
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64", "f", "d", "b", "s"}) {
        r[std::format("std:op/eq_{}", t)] = infix("==");
    }
    r["std:op/eq"] = equality("==");
    r["std:op/ne"] = equality("!=");

    // ---- Booleans: `&` and `|` evaluate both sides (design principles 6.2); here both
    // operands are values already, so && and || compute the same.
    r["std:op/not"] = prefix("!");
    r["std:op/and"] = infix("&&");
    r["std:op/or"]  = infix("||");

    // ---- Numbers between types (cast.cpp) ----
    r["std:op/itoi"] = identity();
    r["std:op/ltol"] = identity();
    r["std:op/ftof"] = identity();
    r["std:op/dtod"] = identity();
    r["std:op/atos"] = toText();
    r["std:op/itol"] = cast("int64_t");
    r["std:op/itof"] = cast("float");
    r["std:op/ltof"] = cast("float");
    r["std:op/dtof"] = cast("float");
    r["std:op/itod"] = cast("double");
    r["std:op/ltod"] = cast("double");
    r["std:op/ftod"] = cast("double");
    r["std:op/ltoi"] =
        checkedConversion("narrow", "int32_t", "i32", RuntimeDiag::ConversionOutOfRange);
    r["std:op/ftoi"] =
        checkedConversion("truncate", "int32_t", "i32", RuntimeDiag::ConversionOutOfRange);
    r["std:op/dtoi"] =
        checkedConversion("truncate", "int32_t", "i32", RuntimeDiag::ConversionOutOfRange);
    r["std:op/ftol"] =
        checkedConversion("truncate", "int64_t", "int", RuntimeDiag::ConversionOutOfRange);
    r["std:op/dtol"] =
        checkedConversion("truncate", "int64_t", "int", RuntimeDiag::ConversionOutOfRange);
    r["std:op/stoi"] = checkedTextConversion(
        "integerFromText",
        "int32_t",
        "i32",
        "an integer",
        camel::core::integerRangeReason<int32_t>("i32"));
    r["std:op/stol"] = checkedTextConversion(
        "integerFromText",
        "int64_t",
        "int",
        "an integer",
        camel::core::integerRangeReason<int64_t>("int"));
    r["std:op/stof"] = checkedTextConversion(
        "floatFromText",
        "float",
        "f32",
        "a number",
        camel::core::floatRangeReason<float>("f32"));
    r["std:op/stod"] = checkedTextConversion(
        "floatFromText",
        "double",
        "float",
        "a number",
        camel::core::floatRangeReason<double>("float"));
    for (const char *t : {"i", "l", "f", "d"}) {
        r[std::format("std:op/{}tos", t)] = runtimeFunction("toText");
    }
    // A bf16 or an f16 (cast.cpp): a written conversion rounds once into the element type -- a
    // literal of the language arrives this way -- and no numeric permission is involved, because
    // the type the program wrote is the precision it asked for. The compute precision of the type
    // is f32, which is what a static_cast of these values goes through; the widening directions
    // are exact, and a value beyond the type is an infinity as it is for f32 (no fault).
    r["std:op/bftobf"] = identity();
    r["std:op/f6tof6"] = identity();
    for (const char *from : {"i", "l", "f", "d"}) {
        r[std::format("std:op/{}tobf", from)] = cast("rt::BF16");
        r[std::format("std:op/{}tof6", from)] = cast("rt::F16");
    }
    r["std:op/bftof"] = cast("float");
    r["std:op/f6tof"] = cast("float");
    r["std:op/bftod"] = cast("double");
    r["std:op/f6tod"] = cast("double");
    r["std:op/bftoi"] =
        checkedConversion("truncate", "int32_t", "i32", RuntimeDiag::ConversionOutOfRange);
    r["std:op/f6toi"] =
        checkedConversion("truncate", "int32_t", "i32", RuntimeDiag::ConversionOutOfRange);
    r["std:op/bftol"] =
        checkedConversion("truncate", "int64_t", "int", RuntimeDiag::ConversionOutOfRange);
    r["std:op/f6tol"] =
        checkedConversion("truncate", "int64_t", "int", RuntimeDiag::ConversionOutOfRange);
    r["std:op/stobf"] = halfFromTextRule("rt::BF16", "bf16");
    r["std:op/stof6"] = halfFromTextRule("rt::F16", "f16");
    // Conversions of the integer widths (design `operators/integers` 4): the type name is the
    // conversion, and the rule of a pair is fixed by what the pair is -- always-succeeding
    // widening within one sign is a cast, a narrowing or cross-sign conversion is checked against
    // the target range, a float to an integer truncates and is checked, a text is parsed by its
    // whole-number rule, and a bool is 0 or 1. The table is written once, from the token of each
    // type, because the same matrix holds for every width; the eight integer widths, the four
    // float widths and bool/string as sources are all of it (`i8`..`u64`, `f32`, `f64`, `bf16`,
    // `f16`). A pair of the older types keeps the rule it had; a pair with a new width, the
    // cross-half pair and bool to an older number are the rows this table adds.
    {
        enum class ScalarKind { Int, Float, String, Bool };
        struct ScalarToken {
            const char *uri;
            const char *cpp;
            const char *name;
            ScalarKind kind;
            int bits;
            bool isSigned;
        };
        const ScalarToken kTargets[] = {
            {"i8", "int8_t", "i8", ScalarKind::Int, 8, true},
            {"i16", "int16_t", "i16", ScalarKind::Int, 16, true},
            {"i32", "int32_t", "i32", ScalarKind::Int, 32, true},
            {"i64", "int64_t", "int", ScalarKind::Int, 64, true},
            {"u8", "uint8_t", "u8", ScalarKind::Int, 8, false},
            {"u16", "uint16_t", "u16", ScalarKind::Int, 16, false},
            {"u32", "uint32_t", "u32", ScalarKind::Int, 32, false},
            {"u64", "uint64_t", "u64", ScalarKind::Int, 64, false},
            {"f32", "float", "f32", ScalarKind::Float, 32, true},
            {"f64", "double", "float", ScalarKind::Float, 64, true},
            {"bf16", "rt::BF16", "bf16", ScalarKind::Float, 16, true},
            {"f16", "rt::F16", "f16", ScalarKind::Float, 16, true},
        };
        const ScalarToken kSources[] = {
            {"i8", "int8_t", "i8", ScalarKind::Int, 8, true},
            {"i16", "int16_t", "i16", ScalarKind::Int, 16, true},
            {"i32", "int32_t", "i32", ScalarKind::Int, 32, true},
            {"i64", "int64_t", "int", ScalarKind::Int, 64, true},
            {"u8", "uint8_t", "u8", ScalarKind::Int, 8, false},
            {"u16", "uint16_t", "u16", ScalarKind::Int, 16, false},
            {"u32", "uint32_t", "u32", ScalarKind::Int, 32, false},
            {"u64", "uint64_t", "u64", ScalarKind::Int, 64, false},
            {"f32", "float", "f32", ScalarKind::Float, 32, true},
            {"f64", "double", "float", ScalarKind::Float, 64, true},
            {"bf16", "rt::BF16", "bf16", ScalarKind::Float, 16, true},
            {"f16", "rt::F16", "f16", ScalarKind::Float, 16, true},
            {"string", nullptr, "string", ScalarKind::String, 0, false},
            {"bool", "bool", "bool", ScalarKind::Bool, 0, false},
        };
        const auto isNewWidth = [](const char *uri) {
            const std::string_view token(uri);
            return token == "i8" || token == "i16" || token == "u8" || token == "u16" ||
                   token == "u32" || token == "u64";
        };
        const auto integerRangeReason = [](const ScalarToken &token) -> std::string {
            if (token.isSigned) {
                switch (token.bits) {
                case 8:
                    return camel::core::integerRangeReason<int8_t>(token.name);
                case 16:
                    return camel::core::integerRangeReason<int16_t>(token.name);
                case 32:
                    return camel::core::integerRangeReason<int32_t>(token.name);
                default:
                    return camel::core::integerRangeReason<int64_t>(token.name);
                }
            }
            switch (token.bits) {
            case 8:
                return camel::core::integerRangeReason<uint8_t>(token.name);
            case 16:
                return camel::core::integerRangeReason<uint16_t>(token.name);
            case 32:
                return camel::core::integerRangeReason<uint32_t>(token.name);
            default:
                return camel::core::integerRangeReason<uint64_t>(token.name);
            }
        };
        for (const ScalarToken &target : kTargets) {
            for (const ScalarToken &source : kSources) {
                const std::string_view from(source.uri);
                const std::string_view to(target.uri);
                const bool crossHalf =
                    (from == "f16" && to == "bf16") || (from == "bf16" && to == "f16");
                const bool boolToOlderNumber =
                    source.kind == ScalarKind::Bool && !isNewWidth(target.uri);
                if (!isNewWidth(target.uri) && !isNewWidth(source.uri) && !crossHalf &&
                    !boolToOlderNumber) {
                    continue;
                }
                const std::string uri =
                    camel::core::coreOperatorUri(std::format("op/{}to{}", source.uri, target.uri));
                if (from == to) {
                    r[uri] = identity();
                } else if (target.kind == ScalarKind::Int) {
                    if (source.kind == ScalarKind::Int) {
                        if (source.isSigned == target.isSigned && source.bits < target.bits) {
                            r[uri] = cast(target.cpp);
                        } else {
                            r[uri] = checkedConversion(
                                "narrow",
                                target.cpp,
                                target.name,
                                RuntimeDiag::ConversionOutOfRange);
                        }
                    } else if (source.kind == ScalarKind::Float) {
                        r[uri] = checkedConversion(
                            "truncate",
                            target.cpp,
                            target.name,
                            RuntimeDiag::ConversionOutOfRange);
                    } else if (source.kind == ScalarKind::Bool) {
                        r[uri] = cast(target.cpp);
                    } else {
                        r[uri] = checkedTextConversion(
                            "integerFromText",
                            target.cpp,
                            target.name,
                            "an integer",
                            integerRangeReason(target));
                    }
                } else {
                    // A floating target: a number or a bool rounds into it and never faults; a
                    // text is read as the whole number it writes.
                    if (source.kind == ScalarKind::String) {
                        if (to == "bf16" || to == "f16") {
                            r[uri] = halfFromTextRule(target.cpp, target.name);
                        } else {
                            r[uri] = checkedTextConversion(
                                "floatFromText",
                                target.cpp,
                                target.name,
                                "a number",
                                target.bits == 32
                                    ? camel::core::floatRangeReason<float>(target.name)
                                    : camel::core::floatRangeReason<double>(target.name));
                        }
                    } else {
                        r[uri] = cast(target.cpp);
                    }
                }
            }
        }
    }
    // A number to a complex value, and a complex value to the other width (cast.cpp, the c64
    // and c128 groups of globals.cpp): the imaginary part of a number is zero.
    r["std:op/ctoc"] = identity();
    r["std:op/ztoz"] = identity();
    for (const char *from : {"i", "l", "f", "d"}) {
        r[std::format("std:op/{}toc", from)] = complexFromReal("float");
        r[std::format("std:op/{}toz", from)] = complexFromReal("double");
    }
    r["std:op/ztoc"] = complexFromComplex("float");
    r["std:op/ctoz"] = complexFromComplex("double");

    // ---- Strings (ops.cpp __builtin__add_ss__, __builtin__idx__; struct.cpp) ----
    r["std:op/add_s"]            = infix("+");
    r["std:struct/len_str"]      = runtimeFunction("length");
    r["std:op/idx_str"]          = faultingFunction("charAt", RuntimeDiag::IndexOutOfRange, 3);
    r["std:struct/iter_str"]     = runtimeFunction("chars");
    r["std:str/join"]            = withArgument("join");
    r["std:struct/contains_str"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::contains({}, {})", c.norm(0).text, c.with(0).text);
        },
        true,
    };

    // ---- Output and text (io.cpp, str.cpp) ----
    r["std:io/println"] = printing("println", "printlnFormatted");
    r["std:io/print"]   = printing("print", "printFormatted");
    // A value watched on its way through a pipeline (debug.cml): the same text as `print`, on the
    // standard error, after the place of the call, and the value itself given back.
    r["debug:print"] = debugPrinting();
    r["std:str/format"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            for (size_t i = 0; i < c.withCount(); ++i) {
                if (holdsStream(c.withType(i))) {
                    return std::nullopt;
                }
            }
            const std::string values = joinedWith(c);
            return std::format(
                "rt::format({}, {}{}{})",
                c.norm(0).text,
                c.site(RuntimeDiag::FormatFailed, marks(2)),
                values.empty() ? "" : ", ",
                values);
        },
        false,
    };

    // ---- Arrays (struct.cpp, ops.cpp __builtin__idx__) ----
    // A position is the element itself on a value of one dimension (`rt::at`) and the row, one
    // dimension less, on a value of several (`rt::atRow`): the shape travels with the value, so the
    // row's extent is the value's own. An open rank is still not translated: its position may be an
    // element or a row of any dimension, and a value that is sometimes an element and sometimes an
    // array has no single C++ type. The axis word a call of the index writes is the same answer's:
    // only the first dimension's position, the two-word call, is this rule's.
    r["std:op/idx_arr"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || c.normCount() < 2 || c.normCount() > 3) {
                return std::nullopt;
            }
            if (value->anyRank()) {
                return std::nullopt;
            }
            const std::string site = c.site(RuntimeDiag::IndexOutOfRange, marks(3));
            if (c.normCount() == 3) {
                // The axis is written: the position drops the dimension it names, and every other
                // dimension is kept whole (`m[1, 2]` of a rank-2 value is the position on axis 1
                // and then the position on axis 0, design principles 7.4).
                if (value->rank() < 2) {
                    return std::nullopt;
                }
                return std::format(
                    "rt::atAxis({}, {}, {}, {})",
                    c.operand(0),
                    c.operand(1),
                    c.operand(2),
                    site);
            }
            if (value->rank() >= 2) {
                return std::format("rt::atRow({}, {}, {})", c.operand(0), c.operand(1), site);
            }
            return std::format("rt::at({}, {}, {})", c.operand(0), c.operand(1), site);
        },
        false,
    };
    // A store into an element or a field as a value (`xs[i] = v`, `s.x = v` of the plain form,
    // set_value.cpp): the array or the record with that place changed. The store into a
    // variable's own array or field is the assignment's (see lowerSetIndexInPlace), and this is
    // the same change without a variable to hand over.
    r["std:op/set_index"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || value->anyRank() || value->rank() != 1 || c.normCount() != 3) {
                return std::nullopt;
            }
            return std::format(
                "rt::setAt({}, {}, {}, {}, {})",
                c.operand(0),
                c.operand(1),
                c.operand(2),
                reuseTag(c),
                c.site(RuntimeDiag::IndexOutOfRange, marks(3)));
        },
        false,
    };
    // The in-place form (OperatorTable::setInPlaceForm) is the same change: an array here is a
    // value, so the form that may reuse its array has nothing to do in C++ but the store, and the
    // plan's answer for the node travels with the call as `rt::Reuse`.
    r["std:op/set_index_in_place"] = r["std:op/set_index"];
    // The field a store writes is an index, so the record's C++ member name is the type's: the
    // member pointer the runtime takes is that field's (camel/standalone/record.h).
    r["std:op/set_field"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const std::string field = c.fieldName(1);
            if (c.normCount() != 3 || field.empty()) {
                return std::nullopt;
            }
            return std::format(
                "rt::setField({}, &{}::{}, {})",
                c.norm(0).text,
                c.cppType(c.normType(0)),
                field,
                c.operand(2));
        },
        false,
    };
    // `shape(xs)` (`stdlib/array.cml`, `stdlib/tensor.cml`): the value's dimensions, one `int` per
    // dimension, which is what the interpreter's `int[]` is. The shape travels with the value, so
    // the answer is read off it and is a new array of its own -- a value, not a view.
    //
    // An open rank is translated: what `shape` asks for is a property of the value, and the value
    // carries it -- `rt::shapeOf` reads the rank and the extents off the block, so a value of no
    // dimension answers `[]` and one whose block records no shape answers the one dimension of its
    // size, which is what the interpreter answers for both. ("Open rank" is a fact about the type;
    // "the shape is not known yet" is a fact about a value, and this back end has no such value:
    // every `rt::Array` either records its shape or is read as one dimension of what it holds.)
    for (const char *uri : {"array:shape", "tensor:shape"}) {
        r[uri] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                const ArrayType *value = asArrayType(c.normType(0));
                if (c.normCount() != 1 || (value != nullptr && value->elemType() == nullptr)) {
                    return std::nullopt;
                }
                return std::format("rt::shapeOf({})", c.operand(0));
            },
            false,
        };
    }
    // `xs[positions]` (:op/idx_take, struct.cpp __idx_take_arr__, design principles 7.4): the
    // elements the positions name, in that order. Only a rank-1 value read by rank-1 positions is
    // a flat run here (an rt::Array has no shape, cpp_types.cpp): a value of several dimensions
    // keeps them, and one of an open rank has none, so both run through the bridge. The axis word
    // a call writes names a dimension, and a rank-1 value has the one.
    r["std:op/idx_take"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value     = asArrayType(c.normType(0));
            const ArrayType *positions = asArrayType(c.normType(1));
            if (c.normCount() != 2 || value == nullptr || positions == nullptr ||
                value->anyRank() || value->rank() != 1 || positions->anyRank() ||
                positions->rank() != 1 || positions->elemType() == nullptr ||
                positions->elemType()->code() != TypeCode::Int64) {
                return std::nullopt;
            }
            return std::format(
                "rt::take({}, {}, {})",
                c.operand(0),
                c.operand(1),
                c.site(RuntimeDiag::IndexOutOfRange, marks(3)));
        },
        false,
    };
    // The last element (:struct/last_arr, struct.cpp __last_arr__): of the empty array, the fault a
    // read of the position -1 gives, named with the position that is not there.
    r["std:struct/last_arr"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (c.normCount() != 1 || value == nullptr || value->anyRank() || value->rank() != 1) {
                return std::nullopt;
            }
            return std::format(
                "rt::last({}, {})",
                c.operand(0),
                c.site(RuntimeDiag::IndexOutOfRange, marks(3)));
        },
        false,
    };
    // The stream of an array (`->stream`, `stream::<T>` in src/stdlib/prelude.cml, std:op/stream):
    // a stream value over the array's elements in order -- a recipe holding the array and a cursor,
    // opened anew for each consumption (camel/standalone/stream.h, rt::streamOf). One dimension
    // only: the rows of a value of several dimensions are what its stream hands out, and the flat
    // array of this back end cannot spare them; that is left to the default refusal.
    r[std::string(camel::core::kStreamOperatorUri)] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *items = asArrayType(c.normCount() == 1 ? c.normType(0) : nullptr);
            if (items == nullptr || items->anyRank() || items->rank() != 1 ||
                asStreamType(c.resultType()) == nullptr) {
                return std::nullopt;
            }
            return std::format("rt::streamOf({})", c.operand(0));
        },
        false,
    };
    // The ending of a stream (`->ending`, std:op/ending; __ending__ in
    // src/kernel/builtin/operators/stream.cpp): one consumption drained to its end, answering the
    // record (terminal, rounds) -- the terminal the stream ends with and the number of elements
    // this consumption delivered (docs/reference/streams.cn.md 3.7; camel/standalone/stream.h,
    // rt::ending). A terminal type that states `()` ends with `()`, whether or not the producer
    // left one; a type that states a terminal and a stream that ends without it faults at the
    // read. The record's type is what the read states, so the fault and the empty tuple are
    // decided by it, as the operator decides them by its result type.
    r[std::string(camel::core::kEndingOperatorUri)] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const auto *stream = c.normCount() == 1 ? asStreamType(c.normType(0)) : nullptr;
            const auto *record = dynamic_cast<const TupleType *>(c.resultType());
            if (stream == nullptr || record == nullptr || record->size() != 2 ||
                record->typeAt(0) == nullptr || record->typeAt(1) == nullptr ||
                record->typeAt(1)->code() != TypeCode::Int64) {
                return std::nullopt;
            }
            const Type *terminal     = record->typeAt(0);
            const bool emptyTerminal = terminal->code() == TypeCode::Tuple &&
                                       static_cast<const TupleType *>(terminal)->size() == 0;
            return std::format(
                "rt::ending<{}, {}>({}, {}, {})",
                c.cppType(record),
                c.cppType(terminal),
                c.operand(0),
                c.site(
                    RuntimeDiag::RuntimeError,
                    {"the stream ended without the terminal its type states"}),
                emptyTerminal ? "true" : "false");
        },
        false,
    };
    // The reductions and layouts of a module that name their element type in the operator
    // (`array:sum_d`, ...; src/kernel/builtin/operators/array_reduce.cpp): one line per element
    // type, because the executor takes exactly one and the name is what picked it. Rank 1 only, as
    // the arrays of this back end are a flat run: a value of several dimensions keeps its own.
    r["array:sum_d"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (c.normCount() != 1 || value == nullptr || value->anyRank() || value->rank() != 1 ||
                value->elemType() == nullptr || value->elemType()->code() != TypeCode::Float64) {
                return std::nullopt;
            }
            return std::format("rt::sum({})", c.operand(0));
        },
        false,
    };
    // `array:elements` (src/kernel/builtin/operators/array_axis.cpp): the elements in row-major
    // order as an array of one dimension. An rt::Array keeps the shape the type stated, so a value
    // of several dimensions -- or one whose rank the type leaves open -- is flattened here
    // (rt::flatten); a run of one dimension already is the answer. Without that, an operator
    // reading "the length" of the result reads the first dimension of a shaped value: the mean of
    // a 2x2 value divided by 2 instead of by 4, and printed half its answer.
    r["array:elements"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1) {
                return std::nullopt;
            }
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr) {
                return std::nullopt;
            }
            if (value->anyRank() || value->rank() != 1) {
                return std::format("rt::flatten({})", c.operand(0));
            }
            return c.norm(0).text;
        },
        false,
    };
    // `array:sort_*` and the rest of the module's kernels are below, one rule per declaration
    // (`array:sort_d` is one of the four the loop writes).
    // `array:argsort_bf` and `array:argsort_f6` (src/kernel/builtin/operators/array.cpp): the
    // positions of the elements in the order `min` and `max` use, ties where they stand -- the
    // order `array:sort_d` states, read as positions instead of values (rt::halfArgsort). The
    // element type of the array decides which of the family is called, and every one of them
    // returns an index, so this is what a program of a half asks for when it wants `argmax`,
    // `argmin` or a sort rather than a total: `array::argmax` is a loop over `precedes(a, b) =
    // argsort([b, a])[0] == 1`, and the array it sorts is as short as two.
    for (const char *t : {"bf", "f6"}) {
        r[std::format("array:argsort_{}", t)] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                const ArrayType *value = asArrayType(c.normType(0));
                if (c.normCount() != 1 || value == nullptr || value->anyRank() ||
                    value->rank() != 1 || value->elemType() == nullptr ||
                    (value->elemType()->code() != TypeCode::BFloat16 &&
                     value->elemType()->code() != TypeCode::Float16)) {
                    return std::nullopt;
                }
                return std::format("rt::halfArgsort({})", c.operand(0));
            },
            false,
        };
    }
    // The rest of the `array` module's kernels (src/kernel/builtin/operators/array.cpp and
    // array_reduce.cpp), each on the element type its declaration names and on a run of one
    // dimension: the sorts and their atoms, the whole-array reductions and `dim`. The order, the
    // summation and the comparison are the interpreter's own statements (rt::numberLess,
    // rt::sorted, rt::argsort, rt::sumAll, rt::minOf/maxOf), so a program they translate is the
    // same program and not merely one that compiles.
    const std::pair<const char *, TypeCode> numberTypes[] = {
        {"i", TypeCode::Int32},
        {"l", TypeCode::Int64},
        {"f", TypeCode::Float32},
        {"d", TypeCode::Float64},
    };
    // A run of `count` arrays of one element type, one dimension each: what the declarations of
    // these kernels are (`int[]`, `float[]`). A shaped value is no value of this target, so a
    // dimension above one is refused rather than flattened.
    const auto runOf = [](const OperatorCall &c, TypeCode code, size_t count) {
        if (c.normCount() != count) {
            return false;
        }
        for (size_t i = 0; i < count; ++i) {
            const ArrayType *value = asArrayType(c.normType(i));
            if (value == nullptr || (!value->anyRank() && value->rank() > 1) ||
                value->elemType() == nullptr || value->elemType()->code() != code) {
                return false;
            }
        }
        return true;
    };
    for (const auto &[suffix, code] : numberTypes) {
        // `sort_<t>` and `sort_<t>_in_place`: the same elements in the order `min` and `max` use,
        // ties where they stand. The in-place form is the store's (`xs = xs->sort`), and a value is
        // a copy either way, so the returning form says the same thing; the plan's answer for the
        // node travels with the call as `rt::Reuse`, which is what makes a row of
        // `camel inspect --copies` findable in the code it describes.
        for (const char *form : {"", "_in_place"}) {
            r[std::string("array:sort_") + suffix + form] = {
                [code, runOf](OperatorCall &c) -> std::optional<std::string> {
                    if (!runOf(c, code, 1)) {
                        return std::nullopt;
                    }
                    return std::format("rt::sorted({}, {})", c.operand(0), reuseTag(c));
                },
                false,
            };
        }
        // `merge_sorted_<t>`: the elements of both runs in ascending order, `sort(concat(xs, ys))`.
        r[std::format("array:merge_sorted_{}", suffix)] = {
            [code, runOf](OperatorCall &c) -> std::optional<std::string> {
                if (!runOf(c, code, 2)) {
                    return std::nullopt;
                }
                return std::format("rt::mergeSorted({}, {})", c.operand(0), c.operand(1));
            },
            false,
        };
        // `sum_<t>`: the elements added from +0 in the order they lie -- an integer in itself,
        // wrapping, and a float in f64 rounded once (rt::sumAll is that statement).
        r[std::format("array:sum_{}", suffix)] = {
            [code, runOf](OperatorCall &c) -> std::optional<std::string> {
                if (!runOf(c, code, 1)) {
                    return std::nullopt;
                }
                return std::format("rt::sumAll({})", c.operand(0));
            },
            true,
        };
        // `min_<t>` and `max_<t>`: the fold with `min`/`max`, a NaN giving NaN and -0 below +0; a
        // reduction over no element is InvalidArgument, and the report is the interpreter's own.
        for (const char *form : {"min", "max"}) {
            const bool minimum                             = std::string(form) == "min";
            r[std::string("array:") + form + "_" + suffix] = {
                [code, runOf, minimum](OperatorCall &c) -> std::optional<std::string> {
                    if (!runOf(c, code, 1)) {
                        return std::nullopt;
                    }
                    return std::format(
                        "rt::{}({}, {})",
                        minimum ? "minOf" : "maxOf",
                        c.operand(0),
                        c.site(
                            RuntimeDiag::InvalidArgument,
                            {minimum ? "array.min" : "array.max", "a reduction over no elements"}));
                },
                false,
            };
        }
    }
    // `argsort_<t>` for the keys a standalone program can order: the four number types, bool and
    // string (a bf16 or an f16 keeps its own rule above). One element type has one declaration and
    // one executor, so the rule reads the type rather than the value.
    for (const char *suffix : {"i", "l", "f", "d", "b", "s"}) {
        r[std::format("array:argsort_{}", suffix)] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                if (c.normCount() != 1) {
                    return std::nullopt;
                }
                const ArrayType *value = asArrayType(c.normType(0));
                if (value == nullptr || (!value->anyRank() && value->rank() > 1) ||
                    value->elemType() == nullptr) {
                    return std::nullopt;
                }
                return std::format("rt::argsort({})", c.operand(0));
            },
            false,
        };
    }
    // `rand:shuffle_<t>` (modules/random/operators.cpp): `xs[permutation(k, len(xs))]`, the
    // kernel of that body -- one uniform draw for each position, the positions ordered by (draw,
    // position) -- which is what rt::randomShuffle states. Any other uniform shuffle is a different
    // permutation, so the reading is the interpreter's, element for element.
    for (const char *suffix : {"i", "l", "f", "d"}) {
        r[std::string("rand:shuffle_") + suffix] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                if (c.normCount() != 1 || c.withCount() != 1) {
                    return std::nullopt;
                }
                const ArrayType *value = asArrayType(c.normType(0));
                if (value == nullptr || (!value->anyRank() && value->rank() > 1) ||
                    value->elemType() == nullptr) {
                    return std::nullopt;
                }
                return std::format("rt::randomShuffle({}, {})", c.operand(0), c.with(0).text);
            },
            false,
        };
    }
    // `tensor:dim`: the extent of one axis, an axis being a position counted from 0 -- a negative
    // one is refused, with the sentence the interpreter's reader raises -- and an axis outside the
    // rank InvalidArgument, with the two numbers in the sentence the interpreter prints.
    r["tensor:dim"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.withCount() != 1) {
                return std::nullopt;
            }
            return std::format(
                "rt::dim({}, {}, {}, {})",
                c.operand(0),
                c.with(0).text,
                negativeAxis(c, "tensor:dim"),
                c.site(
                    RuntimeDiag::InvalidArgument,
                    {"tensor:dim",
                     std::format(
                         "the axis {} is outside the rank {}",
                         SiteTable::valueMark(0),
                         SiteTable::valueMark(1))}));
        },
        false,
    };
    // ---- Binary data: `Bytes` (stdlib/bytes.cml, modules/bytes/module.cpp) ----
    // A `Bytes` is carried as the array of bytes (`ProgramValues::type`: `rt::Array<uint8_t>`),
    // rank one and its extent the length -- the source array's own representation, not a class of
    // its own -- so the module's four kernels and the crossing `array:to_bytes` are statements
    // about that one type: the text's UTF-8 bytes, the values in 0..255 (a fault naming the
    // element outside it), the values back, the elements' own bytes, and the decoding that is a
    // value-level error and not a fault (`EncodingError` at the byte that is not UTF-8, the
    // interpreter's own kind and message).
    r["bytes:encode"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.normType(0) == nullptr ||
                c.normType(0)->code() != TypeCode::String) {
                return std::nullopt;
            }
            return std::format("rt::bytesOfText({})", c.operand(0));
        },
        false,
    };
    r["bytes:from_array"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = c.normCount() == 1 ? asArrayType(c.normType(0)) : nullptr;
            if (value == nullptr || (!value->anyRank() && value->rank() > 1) ||
                value->elemType() == nullptr || value->elemType()->code() != TypeCode::Int64) {
                return std::nullopt;
            }
            return std::format(
                "rt::bytesOfValues({}, {})",
                c.operand(0),
                c.site(
                    RuntimeDiag::InvalidArgument,
                    {"bytes.from_array",
                     std::format("element {} is outside 0..255", SiteTable::valueMark(0))}));
        },
        false,
    };
    r["bytes:to_array"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.normType(0) == nullptr ||
                !camel::core::type::isBytesType(c.normType(0))) {
                return std::nullopt;
            }
            return std::format("rt::valuesOfBytes({})", c.operand(0));
        },
        false,
    };
    r["bytes:decode"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.normType(0) == nullptr ||
                !camel::core::type::isBytesType(c.normType(0))) {
                return std::nullopt;
            }
            return std::format("rt::textOfBytes({})", c.operand(0));
        },
        false,
    };
    // `array:to_bytes` (stdlib/array.cml): the elements' own bytes, little-endian, row-major. The
    // element types are the ones whose C++ form is the value itself, so `sizeof` is the width the
    // interpreter writes -- one byte for a bool, two for a half, four for an `i32`/`f32`, eight for
    // an `i64`/`f64`/`c64`, sixteen for a `c128` -- and a shaped run lies flat, as it does in the
    // array. A string or a struct of them is `is_plain` but not one of these, and has no rule.
    r["array:to_bytes"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = c.normCount() == 1 ? asArrayType(c.normType(0)) : nullptr;
            if (value == nullptr || value->elemType() == nullptr) {
                return std::nullopt;
            }
            switch (value->elemType()->code()) {
            case TypeCode::Int32:
            case TypeCode::Int64:
            case TypeCode::Float32:
            case TypeCode::Float64:
            case TypeCode::Bool:
            case TypeCode::BFloat16:
            case TypeCode::Float16:
            case TypeCode::Complex64:
            case TypeCode::Complex128:
                return std::format("rt::bytesOfElements({})", c.operand(0));
            default:
                return std::nullopt;
            }
        },
        false,
    };
    // `len(b)` and `a + b` of two `Bytes` (:struct/len_bytes, :op/add_bytes): the length in bytes
    // and the bytes of one followed by the bytes of the other -- the array's own length and
    // concat, which is what the interpreter's kernels do on the byte run.
    // `str:codepoints` and `str:find` (modules/str/operators.cpp): the code points as `int[]`, and
    // the position of a needle counted in characters (`camel::utf8::count`, the interpreter's own)
    // or the null. Neither is a value type: the first is the array of numbers the target already
    // carries, the second the `int?` it already carries (`rt::Opt<int64_t>`).
    r["str:codepoints"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.normType(0) == nullptr ||
                c.normType(0)->code() != TypeCode::String) {
                return std::nullopt;
            }
            return std::format("rt::codePoints({})", c.operand(0));
        },
        false,
    };
    r["str:from_codepoints"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = c.normCount() == 1 ? asArrayType(c.normType(0)) : nullptr;
            if (value == nullptr || value->elemType() == nullptr ||
                value->elemType()->code() != TypeCode::Int64) {
                return std::nullopt;
            }
            return std::format("rt::textOfCodePoints({})", c.operand(0));
        },
        false,
    };
    // `str:split` (modules/str/operators.cpp): the parts, `string[]` -- an array of strings, which
    // the target carries; the cuts keep the empty parts, and an empty separator cuts by code point.
    r["str:split"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.withCount() != 1) {
                return std::nullopt;
            }
            return std::format("rt::splitText({}, {})", c.operand(0), c.with(0).text);
        },
        false,
    };
    r["str:find"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.withCount() != 1) {
                return std::nullopt;
            }
            return std::format("rt::findText({}, {})", c.operand(0), c.with(0).text);
        },
        false,
    };
    // `str:to_upper` and `str:to_lower` (modules/str/operators.cpp, __str_to_upper__ and
    // __str_to_lower__): the unconditional Unicode case mappings of the text, which are generated
    // from the same data the runtime's own tables come from (scripts/gen-case-tables.mjs writes
    // both), so a program of either name answers the interpreter's text and needs no Camel
    // library (standalone/case_tables.h).
    r["str:to_upper"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1) {
                return std::nullopt;
            }
            return std::format("rt::toUpperCase({})", c.operand(0));
        },
        false,
    };
    r["str:to_lower"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1) {
                return std::nullopt;
            }
            return std::format("rt::toLowerCase({})", c.operand(0));
        },
        false,
    };
    r["std:struct/len_bytes"] = runtimeFunction("length");
    // `a == b` of two `Bytes`: byte for byte, which is the array's `==` (a different length is a
    // different value, the same length compares the elements in order).
    r["std:op/eq_bytes"]  = infix("==");
    r["std:op/add_bytes"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 2) {
                return std::nullopt;
            }
            return std::format("rt::concat({}, {})", c.operand(0), c.operand(1));
        },
        false,
    };
    // `tensor:to_bytes` (stdlib/tensor.cml): the same statement as `array:to_bytes` -- the
    // elements' own bytes in row-major order -- and the value it runs on is an array, not a
    // device buffer, so the target carries it. The element types are the ones whose C++ form is
    // the value itself; a `P[]` of a struct has its layout's bytes, which this target does not
    // pin, and keeps its refusal.
    r["tensor:to_bytes"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = c.normCount() == 1 ? asArrayType(c.normType(0)) : nullptr;
            if (value == nullptr || value->elemType() == nullptr) {
                return std::nullopt;
            }
            switch (value->elemType()->code()) {
            case TypeCode::Int32:
            case TypeCode::Int64:
            case TypeCode::Float32:
            case TypeCode::Float64:
            case TypeCode::Bool:
            case TypeCode::BFloat16:
            case TypeCode::Float16:
            case TypeCode::Complex64:
            case TypeCode::Complex128:
                return std::format("rt::bytesOfElements({})", c.operand(0));
            default:
                return std::nullopt;
            }
        },
        false,
    };
    // `tensor:reshape` (modules/tensor/kernels/layout.cpp): the same elements in row-major order in
    // another shape. The shape travels with the value now (rt::Array holds it), so a target of
    // several dimensions is faithful too -- printing it gives its rows, `[[1.0, 2.0], [3.0, 4.0]]`,
    // which the run alone cannot say. What the operator still owes is its count check: a target
    // that changes the element count is a fault before anything is read, and the report states the
    // input's own shape.
    r["tensor:reshape"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *target = asArrayType(c.resultType());
            if (c.normCount() != 1 || target == nullptr || target->anyRank() ||
                target->rank() == 0) {
                return std::nullopt;
            }
            // A shape the program computes (`reshape<[n, 3]>(y)`) is the operator's second
            // argument, a value. The extents read below are the *result type's*, which the caller's
            // contract may have filled in ([2, 3] where `exact` wants `f32[2, 3]`) rather than the
            // shape the program meant ([3, 3] with n = 3) -- so a call written from it checks the
            // count of a shape the program did not ask for, and a reshape that should fault goes
            // through. Such a reshape is handed to the runtime, whose check reads the values it was
            // given and reports the count it sees (`reshape changes tensor element count: [6] ->
            // [3, 3]`, the interpreter's own sentence; bridge.h carries an int array for this
            // reason).
            if (c.withCount() > 0 && !c.withIsConstant(0)) {
                // The target's extents are the program's values, so the count check is written
                // against them: `rt::reshapeBy` reads the shape it is handed and reports the two
                // shapes the interpreter reports (`[6] -> [3, 3]`), both slots filled at run time.
                return std::format(
                    "rt::reshapeBy({}, {}, {})",
                    c.norm(0).text,
                    c.with(0).text,
                    c.site(
                        RuntimeDiag::DimensionMismatch,
                        {"reshape",
                         std::format(
                             "reshape changes tensor element count: [{}] -> [{}]",
                             SiteTable::valueMark(0),
                             SiteTable::valueMark(1))}));
            }
            // The constant target shape is consumed here: the extents written below are the result
            // type's, and the `with` value is never named. See `translationOnlyWith` on the rule.
            std::string words;
            std::string shape;
            int64_t count = 1;
            for (const core::type::ExtentForm &extent : target->extents()) {
                if (!extent.isConstant()) {
                    return std::nullopt;
                }
                words += (words.empty() ? "" : ", ") + std::to_string(extent.constant());
                shape += (count == 1 ? "" : ", ") + std::to_string(extent.constant());
                count *= extent.constant();
            }
            const std::string site = c.site(
                RuntimeDiag::DimensionMismatch,
                {"reshape",
                 std::format(
                     "reshape changes tensor element count: [{}] -> [{}]",
                     SiteTable::valueMark(0),
                     shape)});
            return std::format(
                "rt::reshape({}, {{{}}}, {}, {})",
                c.norm(0).text,
                words,
                count,
                site);
        },
        false,
        {0},
    };
    // `tensor:mean` of the whole value (modules/tensor/ops/reduction_ops.cpp, meanAllKernel): the
    // sum divided by the number of elements, the sum in the accumulation `sum` uses and the
    // division in f64, and the answer's element type reached by one conversion -- the definition
    // `sum(x) / float(numel(x))` (stdlib/tensor_definitions.cml). A mean keeps the element type
    // (design principles: `mean` answers `T`), so a mean of integers is `int(sum / numel)` -- the
    // conversion `int(·)` already has, `[1, 2, 4]` giving `2` -- and a mean of f32 elements is not
    // the f32 sum divided again: the sum is the f64 one, exactly as the interpreter's `sumAll`
    // returns it. A value with no element has no mean: `mean` has no unit element, so the site is
    // that fault (`InvalidArgument`, "a reduction over no elements") for every element type, which
    // is what the interpreter raises and what the axis form raises -- not a division by zero, since
    // there is no value to divide.
    //
    // The answer's element type is the one the operator states, which is not always the source's,
    // so it is passed as the runtime template argument: the one place in this file where the rule
    // reads the result's type to write the call.
    r["tensor:mean"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (c.normCount() != 1 || value == nullptr || value->elemType() == nullptr ||
                c.resultType() == nullptr) {
                return std::nullopt;
            }
            const TypeCode element = value->elemType()->code();
            if (element != TypeCode::Int64 && element != TypeCode::Int32 &&
                element != TypeCode::Float32 && element != TypeCode::Float64) {
                return std::nullopt;
            }
            return std::format(
                "rt::meanAll<{}>({}, {})",
                c.cppType(c.resultType()),
                c.operand(0),
                c.site(RuntimeDiag::InvalidArgument, {"mean", "a reduction over no elements"}));
        },
        false,
    };
    // `tensor:sum` of the whole value (modules/tensor/ops/reduction_ops.cpp): the elements added
    // from +0 in the order they lie, answering the element type -- an integer result exactly in
    // int64 (int32 truncated once into its own width) and a float one by the f64 accumulator
    // converted once. The total of a value of several dimensions is the total of its run and reads
    // none of its dimensions, so every rank is this one rule, the open one included: what a rank
    // would be needed for is the result's own shape, and this operator's answer has none. The axis
    // form
    // (`tensor:sum_axis`) is the one that reads a dimension, and it is a step of its own.
    // ---- Integer arrays: `+ - * / % ^`, unary `-` and comparisons, elementwise ----
    //
    // An integer array's operators are the tensor module's (modules/tensor/ops/
    // elementwise_ops.cpp; kernels in modules/tensor/kernels/elementwise.cpp), with the scalar
    // operators' semantics in the array's own element type: wrapping `+ - *` and unary `-`,
    // truncating `/` and `%`, DivisionByZero at a zero divisor and at `0 ^ -n`, and a comparison
    // answering a `bool` array. The module's kernels are not part of the standalone runtime, so
    // each rule writes the helper of camel/standalone/array.h that does that same arithmetic over
    // `rt::Array<T>` (arrayAdd ... arrayStrictNeq): the operands are arrays of the same integer
    // width, or one such array and a scalar of that width (a literal takes the array's element
    // type, design principles 7.1), which is the zero-dimensional array `rt::Array<T>::element`
    // the broadcast reads; the answer has the broadcast shape (a shape mismatch is the kernels'
    // DimensionMismatch with the same two values). A float array, a bool array and a mixed pair
    // are not translated here.
    const auto integerArrayBinary = [](const char *helper, bool faults) -> OperatorRule {
        return OperatorRule{
            [helper, faults](OperatorCall &c) -> std::optional<std::string> {
                if (c.normCount() != 2 || c.resultType() == nullptr) {
                    return std::nullopt;
                }
                const Type *left  = integerArrayElementType(c.normType(0));
                const Type *right = integerArrayElementType(c.normType(1));
                if (left == nullptr && right == nullptr) {
                    return std::nullopt;
                }
                const Type *element  = left != nullptr ? left : right;
                const bool leftArray = left != nullptr;
                if (left != nullptr && right != nullptr && left->code() != right->code()) {
                    return std::nullopt;
                }
                std::string leftText  = c.operand(0);
                std::string rightText = c.operand(1);
                if (left == nullptr || right == nullptr) {
                    const Type *other = c.normType(leftArray ? 1 : 0);
                    if (other == nullptr || other->code() != element->code() ||
                        asArrayType(other) != nullptr) {
                        return std::nullopt;
                    }
                    const char *name = integerScalarCppName(element->code());
                    if (name == nullptr) {
                        return std::nullopt;
                    }
                    std::string &text = leftArray ? rightText : leftText;
                    text              = std::format("rt::Array<{}>::element({})", name, text);
                }
                const std::string shape = c.site(RuntimeDiag::DimensionMismatch, marks(2));
                if (!faults) {
                    return std::format("rt::{}({}, {}, {})", helper, leftText, rightText, shape);
                }
                const std::string zero = c.site(RuntimeDiag::DivisionByZero, marks(0));
                return std::format(
                    "rt::{}({}, {}, {}, {})",
                    helper,
                    leftText,
                    rightText,
                    shape,
                    zero);
            },
            false};
    };
    r["tensor:add"]        = integerArrayBinary("arrayAdd", false);
    r["tensor:subtract"]   = integerArrayBinary("arraySub", false);
    r["tensor:multiply"]   = integerArrayBinary("arrayMul", false);
    r["tensor:divide"]     = integerArrayBinary("arrayDiv", true);
    r["tensor:mod"]        = integerArrayBinary("arrayMod", true);
    r["tensor:pow"]        = integerArrayBinary("arrayPow", true);
    r["tensor:lt"]         = integerArrayBinary("arrayLt", false);
    r["tensor:le"]         = integerArrayBinary("arrayLe", false);
    r["tensor:gt"]         = integerArrayBinary("arrayGt", false);
    r["tensor:ge"]         = integerArrayBinary("arrayGe", false);
    r["tensor:strict_eq"]  = integerArrayBinary("arrayStrictEq", false);
    r["tensor:strict_neq"] = integerArrayBinary("arrayStrictNeq", false);
    // Unary `-` over an integer array (`tensor:neg`, elementwise.cpp `unaryInt(UnaryOp::Neg)`):
    // the negation wraps at the element width and the shape is the operand's.
    r["tensor:neg"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.resultType() == nullptr ||
                integerArrayElementType(c.normType(0)) == nullptr) {
                return std::nullopt;
            }
            return std::format("rt::arrayNeg({})", c.operand(0));
        },
        false,
    };
    // `!` over a bool array (`tensor:not`, elementwise.cpp `unaryInt(UnaryOp::Not)`), which is also
    // the last step of `!==` (`!(===)`): each mask negated, the answer keeping the array's shape.
    r["tensor:not"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.resultType() == nullptr) {
                return std::nullopt;
            }
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || value->elemType() == nullptr ||
                value->elemType()->code() != TypeCode::Bool) {
                return std::nullopt;
            }
            return std::format("rt::arrayNot({})", c.operand(0));
        },
        false,
    };
    r["tensor:sum"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (c.normCount() != 1 || value == nullptr || value->elemType() == nullptr) {
                return std::nullopt;
            }
            const TypeCode element = value->elemType()->code();
            if (element != TypeCode::Int64 && element != TypeCode::Int32 &&
                element != TypeCode::Float32 && element != TypeCode::Float64 &&
                element != TypeCode::Bool && element != TypeCode::BFloat16 &&
                element != TypeCode::Float16) {
                return std::nullopt;
            }
            return std::format("rt::sumAll({})", c.operand(0));
        },
        false,
    };
    // `tensor:sum_axis` (modules/tensor/kernels/reduce.cpp, reduceAxis): the lanes along one
    // dimension added from +0 in ascending order, rounded into the element type once -- the one
    // reduction that does read a dimension, and the one that cannot be written by flattening the
    // value.
    //
    // One refusal stays: an open rank, because its rank is a property of the value, so the shape
    // the answer keeps cannot be stated -- and not because such a value is not an array, which it
    // is, and the operator reads it as one. A rank of one is *not* refused: what its one lane sums
    // to is the answer itself (design principles 7.4), a value of no dimension, and the open rank
    // of the result's type writes that like any other answer.
    //
    // What that answer is *written as* is a second question, and the answer is `rt::sumAll`.
    // Writing it as `rt::sumAxis` hands an array to a node whose type is the element, and the C++
    // compiler rejects `const int64_t v = rt::sumAxis(...)` -- the defect the census reported
    // against `test/cases/modules/tensor/int64_sum.cml`. The shortcut is taken only when the axis
    // is the one the value has (0 or -1) and the flag is the constant `false`; a computed flag, an
    // operand axis, or `keepDims` true keeps `rt::sumAxis`, which writes those shapes as arrays.
    r["tensor:sum_axis"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || value->anyRank() || value->rank() < 1 ||
                value->elemType() == nullptr) {
                return std::nullopt;
            }
            const TypeCode element = value->elemType()->code();
            if (element != TypeCode::Int64 && element != TypeCode::Int32 &&
                element != TypeCode::Float32 && element != TypeCode::Float64) {
                return std::nullopt;
            }
            // The axis and the flag arrive on one of two roads: as arguments of the call
            // (`sum<1, false>(xs)`) or as the constant the callee was written with
            // (`sum<1>(xs)`), which the graph keeps beside the value rather than among the
            // arguments (`with`). Either road names the same two things, and the rule reads
            // whichever carried them.
            std::string axis;
            std::string keepDims = "false";
            if (c.normCount() >= 2) {
                axis = c.operand(1);
                if (c.normCount() > 2) {
                    keepDims = c.operand(2);
                }
            } else if (c.withCount() >= 1) {
                axis = c.with(0).text;
                if (c.withCount() > 1) {
                    keepDims = c.with(1).text;
                }
            } else {
                return std::nullopt;
            }
            // A rank-1 value has one lane, and what it sums to *is* the answer (design principles
            // 7.4). Which shape that answer takes is the node's type, not the rule's choice: the
            // template form `sum<0>(xs)` answers the element (printed `8.0`), while
            // `sum<0, false>(xs)` -- whose signature says `T[..]` -- answers an open-rank
            // array whose recorded shape is `[]` (test/cases/trans/cpp/sum_axis_rank.cml is that
            // reading). So the rule asks the node's own type: an element is `rt::sumAll` (the
            // lanes from +0 in ascending order, the same walk), an array is `rt::sumAxis`. Writing
            // the array form into the element's declaration was the defect the census reported
            // against test/cases/modules/tensor/int64_sum.cml.
            const bool answersArray = asArrayType(c.resultType()) != nullptr;
            if (value->rank() == 1 && !answersArray) {
                if (keepDims != "false" || (axis != "0" && axis != "-1")) {
                    // An element answer is the whole sum and nothing else; a kept dimension or an
                    // axis the rule cannot name is not that answer, so the rule refuses instead of
                    // writing one.
                    return std::nullopt;
                }
                if (axis == "0") {
                    return std::format("rt::sumAll({})", c.operand(0));
                }
                // `-1` names no lane of a value with one lane: it is a negative axis, which the
                // interpreter refuses, and the walk it is handed to raises that fault.
                return std::format(
                    "rt::sumAxis({}, -1, false, {}, {})[0]",
                    c.operand(0),
                    negativeAxis(c, "tensor:sum_axis"),
                    c.site(RuntimeDiag::InvalidArgument, marks(2)));
            }
            return std::format(
                "rt::sumAxis({}, {}, {}, {}, {})",
                c.operand(0),
                axis,
                keepDims,
                negativeAxis(c, "tensor:sum_axis"),
                c.site(RuntimeDiag::InvalidArgument, marks(2)));
        },
        false,
    };
    // `tensor:mean_axis` (modules/tensor/kernels/reduce.cpp, reduceAxis): the mean is the sum's own
    // two steps and not a second average -- each lane summed by the accumulation `sum_axis` uses
    // (f64 from +0 for every float element type, the exact `uint64_t` accumulator for an integer),
    // the unrounded total divided by the extent in `double`, that quotient rounded into the element
    // type once. So the rule emits the runtime's mean, which walks the lanes the same way and
    // rounds the same single time; "the sum divided by a count" computed in the element type would
    // be a different number for an `f32` lane.
    //
    // An integer element type is written too: `mean` answers `T` (design principles), so the answer
    // of an integer lane is `int(sum / numel)` -- `[1, 2, 4]` giving `2`.
    // `bool` stays out because `mean` is declared `when is_numeric::<T>()`.
    //
    // A lane with no element has no mean: `mean` has no unit element, so it is the same
    // `InvalidArgument` ("a reduction over no elements") the whole form raises, reported at this
    // call -- the interpreter's own answer (`reduceAxis`, `ReduceOp::Mean` with `split.extent ==
    // 0`), and one program answers one way on every back end (design principles 3.6). The four
    // extremes refuse an empty lane too, at their own sentence; this is the mean's.
    //
    // The site is written where the fault is raised, not where the values are: which extent a
    // lane has is a fact of the run, so the report is put together by the runtime from the two
    // parts the diagnostic's own message is made of. That is why the call takes `empty` beside
    // `invalid`, and why `meanAxis` reads it before it walks a lane.
    r["tensor:mean_axis"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || value->anyRank() || value->rank() < 1 ||
                value->elemType() == nullptr) {
                return std::nullopt;
            }
            const TypeCode element = value->elemType()->code();
            if (element != TypeCode::Int64 && element != TypeCode::Int32 &&
                element != TypeCode::Float32 && element != TypeCode::Float64) {
                return std::nullopt;
            }
            std::string axis;
            std::string keepDims = "false";
            if (c.normCount() >= 2) {
                axis = c.operand(1);
                if (c.normCount() > 2) {
                    keepDims = c.operand(2);
                }
            } else if (c.withCount() >= 1) {
                axis = c.with(0).text;
                if (c.withCount() > 1) {
                    keepDims = c.with(1).text;
                }
            } else {
                return std::nullopt;
            }
            // A value of one dimension has one lane and nothing beside it, so what that lane's mean
            // is *is* the answer (design principles 7.4), and the graph states that answer as the
            // element rather than as an array of one. The lane walk answers the array that holds it
            // and states no rank (`axisReduce` -> `Array::shapeReduced`), so the element is read
            // out of it -- the answer, not a position in an answer. Any other element answer would
            // mean a rank the value does not have, so the rule refuses instead of writing one.
            if (asArrayType(c.resultType()) == nullptr && c.resultType() != nullptr) {
                if (value->rank() != 1 || keepDims != "false" || (axis != "0" && axis != "-1")) {
                    return std::nullopt;
                }
                return std::format(
                    "rt::meanAxis({}, {}, false, {}, {}, {})[0]",
                    c.operand(0),
                    axis,
                    negativeAxis(c, "tensor:mean_axis"),
                    c.site(RuntimeDiag::InvalidArgument, marks(2)),
                    c.site(RuntimeDiag::InvalidArgument, {"mean", "a reduction over no elements"}));
            }
            return std::format(
                "rt::meanAxis({}, {}, {}, {}, {}, {})",
                c.operand(0),
                axis,
                keepDims,
                negativeAxis(c, "tensor:mean_axis"),
                c.site(RuntimeDiag::InvalidArgument, marks(2)),
                c.site(RuntimeDiag::InvalidArgument, {"mean", "a reduction over no elements"}));
        },
        false,
    };
    // `tensor:max_axis` / `tensor:min_axis` (modules/tensor/kernels/reduce.cpp, reduceAxis): the
    // same lanes as the sum, folded from the operation's identity instead of from +0, with the one
    // comparison the interpreter makes -- a NaN on either side gives the canonical quiet NaN and -0
    // is below +0 (camel/core/math/minmax.h), so a single NaN element makes the answer NaN and no
    // order or grouping changes the bits. Nothing is rounded here and no accumulator takes part.
    //
    // `tensor:argmax_axis` / `tensor:argmin_axis` are the same fold answering the position of that
    // extreme instead of its value: the first element equal to it, or the first NaN, taken by
    // `beyondExtreme` -- so +0 is above -0 and on a tie the earlier position stays. Their answer is
    // an int64 value whatever the source holds, which is why the rule emits a different runtime
    // element type and why the lane walk states two element types.
    //
    // A lane with no element has no extreme and no position, and the interpreter refuses it naming
    // the operator and the axis; that refusal is the only one these four have that the sum does
    // not. A value of one dimension is a value with one axis and nothing beside it: what that one
    // lane reduces to *is* the answer (design principles 7.4), so the answer is a value of no
    // dimension -- an element, not an array of one -- and the graph's own type says so: `max<0,
    // false>(flat)` of a `f32[3]` is an `f32`, and only a *kept* dimension or an open rank leaves
    // an array. The two answers are written differently, for the same reason `sum_axis`'s are
    // (`rt::sumAll` against `rt::sumAxis`): an element answer is the lane walk of a value whose one
    // lane is the whole run, read out of the array that walk answers, so the fault a lane with no
    // element raises keeps its words; an array answer is the lane walk itself. Only an open rank
    // keeps no shape -- its rank is not known when the program is written -- and that is the one
    // these four stay refused on.
    {
        struct AxisRule {
            const char *uri;
            const char *name;
            bool position;
            bool maximum;
        };
        for (const AxisRule axis : {
                 AxisRule{"tensor:max_axis", "maxAxis", false, true},
                 AxisRule{"tensor:min_axis", "minAxis", false, false},
                 AxisRule{"tensor:argmax_axis", "argmaxAxis", true, true},
                 AxisRule{"tensor:argmin_axis", "argminAxis", true, false},
             }) {
            r[axis.uri] = {
                [axis](OperatorCall &c) -> std::optional<std::string> {
                    const ArrayType *value = asArrayType(c.normType(0));
                    if (value == nullptr || value->anyRank() || value->rank() < 1 ||
                        value->elemType() == nullptr) {
                        return std::nullopt;
                    }
                    const TypeCode element = value->elemType()->code();
                    if (element != TypeCode::Int64 && element != TypeCode::Int32 &&
                        element != TypeCode::Float32 && element != TypeCode::Float64) {
                        return std::nullopt;
                    }
                    // The answer's own type says which of the two forms to write, and it also
                    // judges the answer these four can state: an array of positions (or of
                    // extremes) is the lane walk, while a type that is not an array is the answer
                    // itself -- the position, or the extreme, of the whole run. A position is an
                    // int64 and an extreme is the operand's element type; an answer of any other
                    // kind is not one this rule writes.
                    const ArrayType *answer   = asArrayType(c.resultType());
                    const bool answersElement = c.resultType() != nullptr && answer == nullptr;
                    if (axis.position) {
                        const bool positions = answer != nullptr && answer->elemType() != nullptr &&
                                               answer->elemType()->code() == TypeCode::Int64;
                        const bool onePosition =
                            answersElement && c.resultType()->code() == TypeCode::Int64;
                        if (!positions && !onePosition) {
                            return std::nullopt;
                        }
                    } else if (answersElement) {
                        const TypeCode code = c.resultType()->code();
                        if (code != TypeCode::Int64 && code != TypeCode::Int32 &&
                            code != TypeCode::Float32 && code != TypeCode::Float64) {
                            return std::nullopt;
                        }
                    }
                    std::string axisText;
                    std::string keepDims = "false";
                    if (c.normCount() >= 2) {
                        axisText = c.operand(1);
                        if (c.normCount() > 2) {
                            keepDims = c.operand(2);
                        }
                    } else if (c.withCount() >= 1) {
                        axisText = c.with(0).text;
                        if (c.withCount() > 1) {
                            keepDims = c.with(1).text;
                        }
                    } else {
                        return std::nullopt;
                    }
                    // A value of one dimension reduced on its only axis, with the dimension not
                    // kept, is the answer itself: the whole-run fold, not the lane walk. Any other
                    // element answer would mean a rank the value does not have, so the rule refuses
                    // instead of writing one.
                    if (answersElement) {
                        if (value->rank() != 1 || keepDims != "false" ||
                            (axisText != "0" && axisText != "-1")) {
                            return std::nullopt;
                        }
                        // The lane walk of a value with one lane is the whole run, and what that
                        // run reduces to *is* the answer (design principles 7.4): the array the
                        // walk answers holds that one value and states no rank (`axisReduce` ->
                        // `Array::shapeReduced`), so the answer is read out of it. The axis the
                        // walk is given is the one the rule just checked (0, whose negation is the
                        // same lane), and the dimension is not kept, so both travel as constants.
                        return std::format(
                            "rt::{}({}, {}, false, {}, {}, {})[0]",
                            axis.name,
                            c.operand(0),
                            axisText,
                            negativeAxis(c, axis.uri),
                            c.site(RuntimeDiag::InvalidArgument, marks(2)),
                            c.site(RuntimeDiag::InvalidArgument, marks(2)));
                    }
                    return std::format(
                        "rt::{}({}, {}, {}, {}, {}, {})",
                        axis.name,
                        c.operand(0),
                        axisText,
                        keepDims,
                        negativeAxis(c, axis.uri),
                        c.site(RuntimeDiag::InvalidArgument, marks(2)),
                        c.site(RuntimeDiag::InvalidArgument, marks(2)));
                },
                false,
            };
        }
    }
    // `numel(xs)` (`stdlib/array.cml`): how many elements the value has. It needs no dimension of
    // the value -- only the count -- so a value of several dimensions and one of an open rank are
    // both read off the run it keeps: `numel` of a rank-zero value is one, as the interpreter's is.
    for (const char *uri : {"array:numel", "tensor:numel"}) {
        r[uri] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                if (c.normCount() != 1 || asArrayType(c.normType(0)) == nullptr) {
                    return std::nullopt;
                }
                return std::format("rt::numel({})", c.operand(0));
            },
            false,
        };
    }
    // The slice of one dimension of a value, whichever spelling wrote it (design principles 7.4):
    // the five words are the value, the axis, the two bounds and the step, and a call that leaves
    // the step out stands for 1. A bound the source left out is null, and null stands for the
    // axis' own end on that side by the step's direction: the port is `int?`, so a bound the
    // program wrote is a word of that type and the one it left out is a `void` word, which the
    // emitted source spells `std::nullopt` -- the slot a `void` word holds is the zero slot
    // (`camel/core/slot.h`), so the word's type, not its slot, is what makes it null. A written
    // word of the port's `int?` is an `rt::Opt<int64_t>` in the generated code while the runtime's
    // slice takes a `std::optional<int64_t>`, so it crosses through `rt::toOptional` -- the one
    // place the two representations meet (camel/standalone/opt.h). The dimension the axis names is
    // the one sliced and every other one is kept whole -- `m[0..2]` of a rank-2 value is its first
    // two rows, `m[.., 1]` its second column -- which is what the runtime's slice does now that
    // the shape travels with the value. An open rank is still not translated: its rank is a
    // property of the value, and a slice of it may keep or drop any number of dimensions.
    r["std:op/slice_sub"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const ArrayType *value = asArrayType(c.normType(0));
            if (value == nullptr || value->anyRank() || c.normCount() < 4 || c.normCount() > 5) {
                return std::nullopt;
            }
            const auto bound = [&c](size_t index) -> std::string {
                const Type *type = c.normType(index);
                if (type == nullptr) {
                    return c.operand(index);
                }
                if (type->code() == TypeCode::Void) {
                    return std::string("std::nullopt");
                }
                if (type->code() == TypeCode::Tuple &&
                    static_cast<const TupleType *>(type)->isNullable()) {
                    return std::format("rt::toOptional({})", c.operand(index));
                }
                return c.operand(index);
            };
            return std::format(
                "rt::sliceSub({}, {}, {}, {}, {}, {}, {})",
                c.operand(0),
                c.operand(1),
                bound(2),
                bound(3),
                c.normCount() > 4 ? c.operand(4) : std::string("int64_t{1}"),
                c.site(RuntimeDiag::SliceOutOfRange, marks(4)),
                c.site(RuntimeDiag::InvalidArgument, marks(2)));
        },
        false,
    };
    // A type name applied to a one-dimensional numeric array converts every element, at every
    // element type this back end has -- bf16 and f16 included, now that the runtime holds them
    // A value with several dimensions or an open rank is not a flat run
    // here, so it is refused the way the other array operators refuse a shape they were not
    // written for.
    for (const auto &[uri, element] :
         {std::pair<const char *, const char *>{"std:op/atoi", "int32_t"},
          {"std:op/atol", "int64_t"},
          {"std:op/atof", "float"},
          {"std:op/atod", "double"},
          {"std:op/atobf", "rt::BF16"},
          {"std:op/atof6", "rt::F16"}}) {
        r[uri] = {
            [element](OperatorCall &c) -> std::optional<std::string> {
                const ArrayType *value = asArrayType(c.normType(0));
                // The rank is the value's, not the conversion's: the elements are converted and
                // the shape stays where it was (rt::convertArray), so a value whose rank is only
                // known at run time -- `f32[..]` converted by `atof6` -- is carried too.
                if (c.normCount() != 1 || value == nullptr || value->elemType() == nullptr) {
                    return std::nullopt;
                }
                return std::format("rt::convertArray<{}>({})", element, c.operand(0));
            },
            true,
        };
    }
    for (const auto &[token, element] :
         {std::pair<const char *, const char *>{"i8", "int8_t"},
          {"i16", "int16_t"},
          {"u8", "uint8_t"},
          {"u16", "uint16_t"},
          {"u32", "uint32_t"},
          {"u64", "uint64_t"}}) {
        r[camel::core::coreOperatorUri(std::format("op/arrayto{}", token))] = {
            [element](OperatorCall &c) -> std::optional<std::string> {
                const ArrayType *value = asArrayType(c.normType(0));
                if (c.normCount() != 1 || value == nullptr || value->elemType() == nullptr) {
                    return std::nullopt;
                }
                return std::format("rt::convertArray<{}>({})", element, c.operand(0));
            },
            true,
        };
    }
    r["std:struct/len_arr"]    = runtimeFunction("length");
    r["std:struct/concat_arr"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const std::string empty = emptyLiteralElement(c, arrayElementOf(c.resultType()));
            if (!empty.empty()) {
                return std::format("rt::concat(rt::Array<{}>{{}}, {})", empty, c.norm(1).text);
            }
            return std::format("rt::concat({}, {})", c.norm(0).text, c.norm(1).text);
        },
        false,
    };
    // An empty literal (`[]`) is of type `void[]`: it has no element type of its own, and the one
    // the position gives -- the array the result is, the element the operator names -- is the type
    // it is written with. Written from its own type, `rt::Array<void>` is not an array these
    // operators take, and the C++ compiler rejected the call.
    r["std:struct/append_arr"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const std::string empty = emptyLiteralElement(c, arrayElementOf(c.resultType()));
            if (!empty.empty()) {
                return std::format(
                    "rt::append(rt::Array<{}>{{}}, {}, {})",
                    empty,
                    c.with(0).text,
                    reuseTag(c));
            }
            return std::format(
                "rt::append({}, {}, {})",
                c.norm(0).text,
                c.with(0).text,
                reuseTag(c));
        },
        false,
    };
    // The loop-state form: writing in place is an optimisation of `append`, and this back end has
    // only the copying form, which gives the same values. The plan's answer for the node travels
    // with the call as `rt::Reuse`: the decision is made once, in the plan, and a row of
    // `camel inspect --copies` names the same word.
    r["std:struct/append_arr_owned"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const std::string empty = emptyLiteralElement(c, arrayElementOf(c.resultType()));
            if (!empty.empty()) {
                return std::format(
                    "rt::append(rt::Array<{}>{{}}, {}, {})",
                    empty,
                    c.with(0).text,
                    reuseTag(c));
            }
            return std::format(
                "rt::append({}, {}, {})",
                c.norm(0).text,
                c.with(0).text,
                reuseTag(c));
        },
        false,
    };
    // The private copy one state of a loop starts from, which the plan's answer names per state
    // (`runtime::planLoopStateReuse`): an Array here is a value, and `append` copies a block that
    // another holder shares, so the copy itself has nothing to do (rt::append takes the array by
    // value).
    r["std:struct/copy_arr"]     = identity();
    r["std:struct/contains_arr"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const std::string empty = emptyLiteralElement(c, c.withType(0));
            if (!empty.empty()) {
                return std::format("rt::contains(rt::Array<{}>{{}}, {})", empty, c.with(0).text);
            }
            return std::format("rt::contains({}, {})", c.norm(0).text, c.with(0).text);
        },
        false,
    };
    r["std:struct/zip"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            std::string args;
            for (size_t i = 0; i < c.normCount(); ++i) {
                args += ", " + c.norm(i).text;
            }
            return std::format(
                "rt::zip<{}>({}{})",
                c.cppType(c.resultType()),
                c.site(RuntimeDiag::InvalidArgument, marks(2)),
                args);
        },
        false,
    };
    r["std:range/to_range"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            // The range as its own value (design principles 6.2, 7.4): a record of the three
            // numbers, made by the one helper that writes the record's shape (record.h). The array
            // of the same integers is `to_array`, which walks the range in Camel and writes the
            // loop the way any other walk of a range writes it. A step written out may be 0, and
            // then there is no walk to name: the helper faults at the site the array form does,
            // and a step of one (`a..b`) carries no site at all.
            // An end is the record's own `int?` field, and the endpoint the source leaves out is a
            // `void` word (`a..`, `..b`, `..`): the emitted field is a null `rt::Opt<int64_t>`,
            // not the `std::nullopt` a `std::optional` parameter would take, because the record's
            // field is the library's `T?` and the shape is written once, in record.h. A written end
            // is already an `int` or an `rt::Opt<int64_t>` and is passed through.
            const auto end = [&c](size_t index) -> std::string {
                const Type *type = c.normType(index);
                if (type != nullptr && type->code() == TypeCode::Void) {
                    return std::string("rt::Opt<int64_t>()");
                }
                return c.operand(index);
            };
            if (c.normCount() > 2) {
                return std::format(
                    "rt::makeRange<{}>({}, {}, {}, {})",
                    c.cppType(c.resultType()),
                    end(0),
                    end(1),
                    c.norm(2).text,
                    c.site(RuntimeDiag::InvalidArgument, marks(2)));
            }
            return std::format(
                "rt::makeRange<{}>({}, {}, 1)",
                c.cppType(c.resultType()),
                end(0),
                end(1));
        },
        false,
    };
    r["std:struct/range"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            // `range(a, b, s)`: the same record `:range/to_range` makes, with the step written out
            // (`range(a, b, s)` and `to_range(a, b, s)` are one value, design principles 6.2, 7.4).
            return std::format(
                "rt::makeRange<{}>({}, {}, {}, {})",
                c.cppType(c.resultType()),
                c.norm(0).text,
                c.norm(1).text,
                c.normCount() > 2 ? c.norm(2).text : std::string("1"),
                c.site(RuntimeDiag::InvalidArgument, marks(2)));
        },
        false,
    };
    r[kRangeIntsUri] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            // The integers a step names, as an array: the form the compiler builds where it needs
            // them as an array (the reverse walk of a transposed loop), never a name a program
            // writes -- `to_array` is the program's conversion.
            return std::format(
                "rt::range({}, {}, {}, {})",
                c.norm(0).text,
                c.norm(1).text,
                c.normCount() > 2 ? c.norm(2).text : std::string("1"),
                c.site(RuntimeDiag::InvalidArgument, marks(2)));
        },
        false,
    };

    // ---- T?, T! and the error value (tagged.cpp) ----
    r["std:op/tag_is_null"]     = method("isNull");
    r["std:op/tag_null_value"]  = method("value");
    r["std:op/tag_is_error"]    = method("failed");
    r["std:op/tag_error_value"] = method("value");
    r["std:op/tag_error_info"]  = method("error");
    r["std:op/tag_throw"]       = {
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format("{}::failure({})", c.cppType(c.resultType()), c.norm(0).text);
        },
        true,
    };
    r["std:op/error_new"]   = runtimeFunction("makeError");
    r["std:op/parse_int"]   = runtimeFunction("parseInt", false);
    r["std:op/parse_float"] = runtimeFunction("parseFloat", false);

    // ---- Modules with a standalone translation ----
    r["time:now"] = runtimeFunction("now", false);
    // `time:strftime` (modules/time/operators.cpp, __time_strftime__): the C library's `strftime`
    // over the UTC `std::tm` of the moment, which is the library's own path (standalone/clock.h).
    // Its two refusals are the interpreter's -- a timestamp outside the range of calendar time and
    // a format that writes no text or more than the buffer -- and each report carries one value,
    // the timestamp and the format.
    r["time:strftime"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1 || c.withCount() != 1) {
                return std::nullopt;
            }
            const std::string mark = SiteTable::valueMark(0);
            const std::string range =
                std::format("the timestamp {} is outside the range of calendar time", mark);
            const std::string text =
                std::format("the format '{}' gives no text, or more than 127 characters", mark);
            return std::format(
                "rt::formatTime({}, {}, {}, {})",
                c.operand(0),
                c.with(0).text,
                c.site(RuntimeDiag::TimeFormatFailed, {"time.strftime", range}),
                c.site(RuntimeDiag::TimeFormatFailed, {"time.strftime", text}));
        },
        false,
    };
    r["env:get_env"] = runtimeFunction("getEnv", false);
    // The random module (modules/random): the global stream's two operators and the keyed
    // primitive, through camel/utils/philox.h (standalone/random.h). Keyed random is pure, so its
    // expressions may be inlined and shared (design principles 14.6).
    r["rand:seed"]     = runtimeFunction("randomSeed", false);
    r["rand:next_key"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::randomNextKey<{}>()", c.cppType(c.resultType()));
        },
        false,
    };
    r["rand:philox"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format(
                "rt::randomPhilox<{}, {}>({}, {})",
                c.cppType(c.resultType()),
                c.cppType(c.normType(0)),
                c.norm(0).text,
                c.operand(1));
        },
        true,
    };
    r["math:sqrt"] = cmath("sqrt", true);
    // The typed square root (math:sqrt_f, math:sqrt_d): std::sqrt answers what the library's
    // answers, including outside the domain -- a negative operand and a NaN operand both give a
    // NaN and not a fault, which is what std::fvm answers and what math_sqrt_domain.cml pins.
    for (const char *t : {"f", "d"}) {
        r[std::format("math:sqrt_{}", t)] = cmath("sqrt", true);
    }
    // The integer absolute value is two's complement, not `std::abs`: the smallest integer has
    // no positive counterpart, and the library's answer for it is itself -- `gcd` finds it by
    // asking `abs(a) < 0` (stdlib/math.cml), so the answer is load-bearing. `std::abs` is
    // undefined there and the test that depends on it can be optimized away
    // (fault_gcd_overflow.cml: exit 0 where the interpreter refuses the value).
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        r[std::format("math:abs_{}", t)] = runtimeFunction("intAbs");
    }
    for (const char *t : {"f", "d"}) {
        r[std::format("math:abs_{}", t)]   = cmath("fabs");
        r[std::format("math:exp_{}", t)]   = cmath("exp");
        r[std::format("math:round_{}", t)] = cmath("round");
        r[std::format("math:ceil_{}", t)]  = cmath("ceil");
        r[std::format("math:floor_{}", t)] = cmath("floor");
    }
    // The logarithms (`math:log_f`, `math:log_d` and the log2, log10 and log1p forms): the C
    // library functions of the same names, on the operand as it is typed, which is the answer the
    // library's own __math_log__ and its neighbours give (modules/math/operators.cpp,
    // CAMEL_MATH_FN widens nothing here). A negative operand is a NaN, not a fault -- both the
    // library and the C library answer so.
    for (const char *t : {"f", "d"}) {
        r[std::format("math:log_{}", t)]   = cmath("log");
        r[std::format("math:log2_{}", t)]  = cmath("log2");
        r[std::format("math:log10_{}", t)] = cmath("log10");
        r[std::format("math:log1p_{}", t)] = cmath("log1p");
    }
    // `math::min`, `math::max` and `math::abs` of a bf16 or an f16 (modules/math/operators.cpp,
    // camel/core/math/minmax.h): the IEEE 754-2019 comparison of the values widened to f32, whose
    // answer is one of the two operands (a NaN gives the canonical quiet NaN, -0 is below +0), and
    // the sign bit cleared for abs. Neither rounds, so `rt::halfMin` and friends return a pattern
    // rather than a computed value.
    //
    // A half crosses no bridge: bridge.h carries numbers, booleans and strings, and a sixteen-bit
    // value is none of them, so these are the rules that let a program of either type stay
    // standalone. The f32 and f64 forms are written here for the same reason and not because they
    // are missing from the bridge -- the library's own `min` and `max` widen a bf16 to `float`
    // before comparing (stdlib/math.cml), so a fold over a bf16 passes through the f64 comparison,
    // and leaving that one bridged linked libcamel into a program of nothing but narrow floats.
    for (const char *t : {"bf", "f6"}) {
        r[std::format("math:min_{}", t)] = runtimeFunction("halfMin");
        r[std::format("math:max_{}", t)] = runtimeFunction("halfMax");
        r[std::format("math:abs_{}", t)] = runtimeFunction("halfAbs");
    }
    for (const char *t : {"f", "d"}) {
        r[std::format("math:min_{}", t)] = runtimeFunction("ieeeMin");
        r[std::format("math:max_{}", t)] = runtimeFunction("ieeeMax");
    }
    // The integers (math:min_i, math:min_l and their max forms): the library compares them the
    // plain way -- no NaN to answer, no signed zero to order (camel/core/math/minmax.h) -- and the
    // two values are the only answer either way, so this is not the IEEE pair above.
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        r[std::format("math:min_{}", t)] = runtimeFunction("intMin");
        r[std::format("math:max_{}", t)] = runtimeFunction("intMax");
    }
    // The bit operations of the integers (math:bit_and_i, math:bit_or_l and the xor forms):
    // two's complement of the operand's width, which the C++ operation on the same values answers
    // once its result is converted back to that width (modules/math/numeric.cpp,
    // CAMEL_MATH_INTEGER). The conversion matters for the unsigned widths: C++ promotes `u8(0) &
    // x` to `int`, and the result is a value of the operand's type again. Nothing is answered
    // differently, so there is no fault and the expression is pure.
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        for (const auto &[name, op] :
             {std::pair{"bit_and", "&"}, std::pair{"bit_or", "|"}, std::pair{"bit_xor", "^"}}) {
            r[std::format("math:{}_{}", name, t)] = {
                [op = op](OperatorCall &c) -> std::optional<std::string> {
                    return std::format(
                        "static_cast<{}>({} {} {})",
                        c.cppType(c.resultType()),
                        c.norm(0).text,
                        op,
                        c.norm(1).text);
                },
                true};
        }
    }
    // The quotient and remainder that round toward negative infinity (math:floor_div_i8,
    // math:floor_mod_u64, ...): rt::floorDiv / rt::floorMod (camel/rt/num.h) compute them at the
    // operand's width and raise the DivisionByZero report on a zero divisor, which is what the
    // interpreter's __math_floor_div__ and __math_floor_mod__ answer.
    for (const char *t : {"i", "l", "i8", "i16", "u8", "u16", "u32", "u64"}) {
        r[std::format("math:floor_div_{}", t)] =
            faultingFunction("floorDiv", RuntimeDiag::DivisionByZero, 0);
        r[std::format("math:floor_mod_{}", t)] =
            faultingFunction("floorMod", RuntimeDiag::DivisionByZero, 0);
    }
    // The shifts (math:shl_i, math:shr_l, ...): the count is the declaration's angle-bracket
    // argument, so it is the one `with` value, and a count outside 0..width-1 is a fault the
    // interpreter raises as InvalidArgument naming the operator and the count (modules/math/
    // numeric.cpp, shiftByWith). rt::intShl / rt::intShr (camel/rt/num.h) do the same shift --
    // the left one through the unsigned value, the right one arithmetic for a signed width and
    // logical for an unsigned one -- and raise the same report, the count being the one value in
    // it.
    for (const auto &[t, width] :
         {std::pair{"i", 32},
          std::pair{"l", 64},
          std::pair{"i8", 8},
          std::pair{"i16", 16},
          std::pair{"u8", 8},
          std::pair{"u16", 16},
          std::pair{"u32", 32},
          std::pair{"u64", 64}}) {
        for (const bool left : {true, false}) {
            const char *name       = left ? "shl" : "shr";
            const std::string what = std::format(
                "the shift count {} is not in 0..{} for a {}-bit integer",
                SiteTable::valueMark(0),
                width - 1,
                width);
            r[std::format("math:{}_{}", name, t)] = {
                [name, what](OperatorCall &c) -> std::optional<std::string> {
                    return std::format(
                        "rt::int{}<{}>({}, {}, {})",
                        name == std::string_view("shl") ? "Shl" : "Shr",
                        c.cppType(c.resultType()),
                        c.norm(0).text,
                        c.with(0).text,
                        c.site(RuntimeDiag::InvalidArgument, {std::string("math.") + name, what}));
                },
                false};
        }
    }
    // The complex functions (modules/math/operators.cpp): abs is hypot of the parts, exp is
    // std::exp of a std::complex, conj negates the imaginary part, re and im read one part.
    for (const char *t : {"c", "z"}) {
        r[std::format("math:abs_{}", t)]  = runtimeFunction("complexAbs");
        r[std::format("math:exp_{}", t)]  = cmath("exp");
        r[std::format("math:conj_{}", t)] = cmath("conj");
        r[std::format("math:re_{}", t)]   = runtimeFunction("complexReal");
        r[std::format("math:im_{}", t)]   = runtimeFunction("complexImag");
    }

    // ---- The end of the program (`process::exit(n)`) ----
    for (const char *uri : {"process:exit"}) {
        r[uri] = {
            [](OperatorCall &c) -> std::optional<std::string> {
                return std::format("rt::exit({})", c.norm(0).text);
            },
            false,
        };
    }
    // ---- Enums (:enum/make, :enum/tag, :enum/field; the type carries the construction) ----
    // The tag of a construction and the tag and index of a field read are constants of the
    // program, so the first and second are template arguments of the generated helpers.
    r["std:enum/make"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            const Type *result = c.resultType();
            if (result == nullptr || c.normCount() == 0) {
                return std::nullopt;
            }
            const std::string type = c.cppType(result);
            if (type.empty() || type == "void") {
                return std::nullopt;
            }
            std::string fields;
            for (size_t i = 1; i < c.normCount(); ++i) {
                fields += (i > 1 ? ", " : "") + c.norm(i).text;
            }
            return std::format("{}::make<{}>({})", type, c.norm(0).text, fields);
        },
        true,
    };
    r["std:enum/tag"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::enumTag({})", c.norm(0).text);
        },
        true,
    };
    r["std:enum/field"] = {
        [](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 3) {
                return std::nullopt;
            }
            return std::format(
                "rt::enumField<{}, {}>({})",
                c.norm(0).text,
                c.norm(1).text,
                c.norm(2).text);
        },
        true,
    };

    // ---- The results the runtime owns (tensor:*, design note 9) ----
    // `tensor:ones` and `tensor:zeros`: the tensor's element type is the call's and its shape is
    // the `int[]` it is given, and both are things this back end can write without the runtime --
    // the result is a `T[..]`, which has one representation here, the shaped array `rt::Array<T>`
    // (docs/design/targets/cpp.cn.md 3) a literal of the same type is. So the rule
    // builds that array: `rt::filledArray<T>(shape, fill, op, site)`, every element the fill.
    //
    // This is not a bridged call. A bridge was right for the tensors whose value is a
    // runtime object -- a handle, `rt::Foreign` -- but a tensor the program only reads as elements
    // is data, and data no runtime has to make. The one thing the runtime still answers here is the
    // shape's own refusal: a negative extent is a fault, and `filledArray` raises it with the
    // kernel's own words ("<op>: Shape cannot contain negative values"), measured against std::fvm
    // rather than guessed -- the first sentence this rule carried was not the one the interpreter
    // prints, and a fault printed differently is a program that disagrees.
    //
    // The element types are the ones the tensor module itself stores (modules/tensor/dtype.h):
    // f32, f64, i32, i64 and the two reduced-precision floats, whose fill is a value of their own
    // type rounded once from 1.0/0.0 (`rt::BF16(1.0f)`), so the tensor a program reads is one
    // array whatever its width. What is left out never reaches this rule, and it is left out by
    // the language, not by this target: the signature's `when is_numeric` (`stdlib/signatures/
    // tensor.cml`) says a tensor's element is a number, and `is_numeric::<string>()` and
    // `is_numeric::<bool>()` are both false, so there is no string or bool tensor on any backend
    // -- the same `NoMatchingFunction` comes from std::fvm. `c64`/`c128` do not even match the
    // signature although `is_numeric` admits them: the tensor type for a complex element cannot be
    // formed, and that disagreementis open.
    // So the `default` below is a branch
    // that does not run: it is a backstop, not a refusal this rule makes, and no element type is
    // turned away with a written call that would be a second answer.
    auto tensorBuilder = [](bool ones) {
        return [ones](OperatorCall &c) -> std::optional<std::string> {
            if (c.normCount() != 1) {
                return std::nullopt;
            }
            const ArrayType *result = asArrayType(c.resultType());
            if (result == nullptr || result->elemType() == nullptr) {
                return std::nullopt;
            }
            const char *fill = nullptr;
            switch (result->elemTypeCode()) {
            case TypeCode::Float32:
            case TypeCode::Float64:
                fill = ones ? "1.0" : "0.0";
                break;
            case TypeCode::Int32:
            case TypeCode::Int64:
                fill = ones ? "1" : "0";
                break;
            case TypeCode::BFloat16:
                fill = ones ? "rt::BF16(1.0f)" : "rt::BF16(0.0f)";
                break;
            case TypeCode::Float16:
                fill = ones ? "rt::F16(1.0f)" : "rt::F16(0.0f)";
                break;
            default:
                return std::nullopt;
            }
            return std::format(
                "rt::filledArray<{}>({}, {}, \"{}\", {})",
                c.cppType(result->elemType()),
                c.operand(0),
                fill,
                ones ? "ones" : "zeros",
                c.site(RuntimeDiag::RuntimeError, marks(1)));
        };
    };
    r["tensor:ones"]  = {tensorBuilder(true), false};
    r["tensor:zeros"] = {tensorBuilder(false), false};

    return r;
}

/// The rule for an operator whose record states a shape: the registry owns the operator's identity,
/// and the shape says how a lowering treats its one operand, so this table writes the operator
/// without naming it -- a second operator of the same shape takes the same rule.
const OperatorRule *ruleOfShape(camel::ops::OperShape shape) {
    // Whether the array has any element at all: `rt::length` answers the extent of the first
    // dimension, which is the extent `struct.cpp`'s `__is_empty_arr__` reads as `size()`, so
    // nothing at all is that extent being zero. Not inlined: the answer is a comparison, and a
    // caller that negates it would read `!rt::length(x) == 0` for `!(rt::length(x) == 0)`.
    static const OperatorRule emptiness{
        [](OperatorCall &c) -> std::optional<std::string> {
            return std::format("rt::length({}) == 0", c.operand(0));
        },
        false,
    };
    return shape == camel::ops::OperShape::Emptiness ? &emptiness : nullptr;
}

} // namespace

const OperatorRule *findOperatorRule(std::string_view uri) {
    static const Rules rules = buildRules();
    auto it                  = rules.find(std::string(uri));
    if (it != rules.end()) {
        return &it->second;
    }
    // A rule this table does not key by name: an operator the record states a shape for. The lookup
    // asks the registry for the identity the graph's node already holds (`OperId`), never for the
    // operator's name; one nobody declared a shape for answers None and has no rule, as before.
    const auto id = camel::core::OperatorTable::instance().lookup(uri);
    return id ? ruleOfShape(camel::runtime::shapeOfOperator(*id)) : nullptr;
}

} // namespace camel::passes::cpp
