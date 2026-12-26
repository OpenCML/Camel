// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/slot.h"
#include "camel/core/type/extent.h"

#include <memory>
#include <optional>
#include <source_location>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::core::type {

namespace type_impl = ::camel::core::type;

/*
 TypeCode (32 bits) encoding layout:

 bit31      bit30      bit29      bit28      bit27 ............... bit0
 +----------+----------+----------+----------+------------------------+
 |OtherType |Composite |GC_Traced |Auxiliary |      ID (28 bits)      |
 +----------+----------+----------+----------+------------------------+
 ^          ^          ^          ^          ^
 |          |          |          |          └─ Class-unique ID (0x0000000 ~ 0x0FFFFFFF)
 |          |          |          └─ bit28: auxiliary type (no actual data storage)
 |          |          └─ bit29: GC-traced type flag
 |          └─ bit30: composite type flag (Struct / Array / Tuple / ...)
 └─ bit31: third-party type flag (non-built-in type)

 Notes:
 - High-bit flags can be combined, e.g. Composite | GC_Traced
 - ID distinguishes concrete type numbers; only the low 28 bits are used
*/

enum class TypeFlag : uint32_t {
    Primitive = 0,        // Built-in primitive type: neither composite nor GC-traced.
    OtherType = 1u << 31, // Third-party type; actual IDs are registered at runtime.
    Composite = 1u << 30, // Composite type made from multiple types.
    GC_Traced = 1u << 29, // GC-traced type whose data object holds GC-managed references.
    Auxiliary = 1u << 28, // Auxiliary type used for resolution but with no data object.
    // Reference = 1u << 27  // Reserved reference type.
};

constexpr TypeFlag operator|(TypeFlag a, TypeFlag b) {
    return static_cast<TypeFlag>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr uint32_t makeTypeCode(TypeFlag flags, uint32_t id) {
    return static_cast<uint32_t>(flags) | (id & 0x0FFFFFFF); // Store the ID in the low 28 bits.
}

enum class TypeCode : uint32_t {
    Int32    = makeTypeCode(TypeFlag::Primitive, 0x000),
    Int64    = makeTypeCode(TypeFlag::Primitive, 0x001),
    Float32  = makeTypeCode(TypeFlag::Primitive, 0x002),
    Float64  = makeTypeCode(TypeFlag::Primitive, 0x003),
    Bool     = makeTypeCode(TypeFlag::Primitive, 0x004),
    Void     = makeTypeCode(TypeFlag::Primitive, 0x005),
    String   = makeTypeCode(TypeFlag::Primitive | TypeFlag::GC_Traced, 0x006),
    Array    = makeTypeCode(TypeFlag::Composite | TypeFlag::GC_Traced, 0x007),
    Tuple    = makeTypeCode(TypeFlag::Composite | TypeFlag::GC_Traced, 0x008),
    Struct   = makeTypeCode(TypeFlag::Composite | TypeFlag::GC_Traced, 0x009),
    Function = makeTypeCode(TypeFlag::Composite | TypeFlag::GC_Traced, 0x00A),
    Ref      = makeTypeCode(TypeFlag::Primitive | TypeFlag::Auxiliary, 0x00B),
    // 0x00C was `any`, removed (design principles 5.10): no value has a type that is
    // undetermined after compilation. 0x00D was the union type `A | B`, retired (5.3): a sum
    // of types is an `enum`.
    // Compile-time only (camel/core/type/typevar.h): a type variable of a generic function
    // or of a parameterised type declaration, and a parameterised type declaration itself.
    // Neither is the type of a node of a graph.
    TypeVar  = makeTypeCode(TypeFlag::Primitive | TypeFlag::Auxiliary, 0x00E),
    TypeFunc = makeTypeCode(TypeFlag::Primitive | TypeFlag::Auxiliary, 0x00F),
    // The argument of a pending enum instance that its value does not determine (`Option<_>`).
    // Compile time only: no value has this type.
    EnumHole = makeTypeCode(TypeFlag::Primitive | TypeFlag::Auxiliary, 0x010),
    // Complex numbers (design principles 5.1): two IEEE parts, `c64` (two f32) and `c128` (two
    // f64). They are numbers, but not primitive in the encoding's sense: a value does not fit
    // in one slot (c128 is 16 bytes, c64 needs a box so that a number is one kind of value),
    // so the data object is GC-traced like a String. `isComplex` below is the predicate to
    // ask instead of `isPrimitive`.
    Complex64  = makeTypeCode(TypeFlag::Primitive | TypeFlag::GC_Traced, 0x011),
    Complex128 = makeTypeCode(TypeFlag::Primitive | TypeFlag::GC_Traced, 0x012),
    // Reduced-precision floating types (design principles 7.3): `bf16` and `f16`, the
    // element types of `bf16[..]` and `f16[..]` and scalar types of the language as
    // well — a literal has one, and it has the written conversion, the arithmetic and the
    // comparisons of any other float (camel/core/rtdata/half.h). A value of one fits in a slot
    // as its two-byte pattern in the low half, computed on as f32 and rounded once on store.
    // The bit patterns are not the low 16 bits of their type code, so a consumer that indexes a
    // table by `code & 0xF` must handle them first (castSafetyFrom does).
    BFloat16 = makeTypeCode(TypeFlag::Primitive, 0x014),
    Float16  = makeTypeCode(TypeFlag::Primitive, 0x015),
    // The stream `T..` (design principles 5.4): the elements of `T` that arrive one after
    // another, produced on demand. A type of its own, not the open-rank array `T[..]`: the
    // rule (-stream-type-surface) makes the stream a core type and
    // keeps the two suffix readings apart. GC-traced, like an array: a stream value holds the
    // producer of its elements.
    Stream = makeTypeCode(TypeFlag::Composite | TypeFlag::GC_Traced, 0x016),
    // The bottom type `never` (design principles 3.9): the type of an expression that gives the
    // function no value (`fail<...>`, `exit`, a call that never returns) and of no value at all.
    // Auxiliary, like `Ref`: nothing in a graph is ever of this type, and it is assignable to
    // every type.
    Never = makeTypeCode(TypeFlag::Primitive | TypeFlag::Auxiliary, 0x017),
    // The narrow and unsigned integer types (design/release/operators/integers, section 1):
    // `i8`, `i16`, `u8`, `u16`, `u32` and `u64`. Each lives in one slot as its value, like the
    // two integers above, and has the arithmetic, comparisons and conversions of an integer.
    // `int` remains the name `i64` is written and printed under.
    Int8   = makeTypeCode(TypeFlag::Primitive, 0x018),
    Int16  = makeTypeCode(TypeFlag::Primitive, 0x019),
    UInt8  = makeTypeCode(TypeFlag::Primitive, 0x01A),
    UInt16 = makeTypeCode(TypeFlag::Primitive, 0x01B),
    UInt32 = makeTypeCode(TypeFlag::Primitive, 0x01C),
    UInt64 = makeTypeCode(TypeFlag::Primitive, 0x01D),
    Other  = makeTypeCode(TypeFlag::OtherType, 0x000),
};

inline constexpr bool hasFlag(uint32_t code, TypeFlag flag) {
    return (code & static_cast<uint32_t>(flag)) != 0;
}

// Note: isPrimitive means
// !isComposite && !isOtherType && !isAuxiliary
template <typename T> inline constexpr bool isPrimitive(T code) {
    // Primitive types have no flags set, i.e. the upper four bits are all 0.
    return (static_cast<uint32_t>(code) & 0xF0000000) == 0;
}

template <typename T> inline constexpr bool isOtherType(T code) {
    return hasFlag(static_cast<uint32_t>(code), TypeFlag::OtherType);
}

template <typename T> inline constexpr bool isComposite(T code) {
    return hasFlag(static_cast<uint32_t>(code), TypeFlag::Composite);
}

template <typename T> inline constexpr bool isGCTraced(T code) {
    return hasFlag(static_cast<uint32_t>(code), TypeFlag::GC_Traced);
}

template <typename T> inline constexpr bool isAuxiliary(T code) {
    return hasFlag(static_cast<uint32_t>(code), TypeFlag::Auxiliary);
}

/// A complex number type (`c64`, `c128`). Complex values are numbers but are boxed and
/// GC-traced, so `isPrimitive` is false for them; every numeric test that must include them
/// asks this.
template <typename T> inline constexpr bool isComplex(T code) {
    return code == TypeCode::Complex64 || code == TypeCode::Complex128;
}

/// A floating-point scalar type: `f32`, `float`, and the two reduced-precision floating types
/// `bf16` and `f16`, which are floating types of the language with a range and a precision of
/// their own (design principles 7.3). Every test that asks "is this floating point" asks this,
/// not `code == Float32 || code == Float64`: a question about a family must name the family, or
/// the next member of it is silently left out of the answer.
template <typename T> inline constexpr bool isFloatingScalar(T code) {
    return code == TypeCode::Float32 || code == TypeCode::Float64 || code == TypeCode::BFloat16 ||
           code == TypeCode::Float16;
}

/// An integer scalar type: the signed `i8`..`i64` and the unsigned `u8`..`u64` (design/release/
/// operators/integers, section 1). Every question about the integer family asks this, so a new
/// width is one entry here and not a search for the pairs that named the old two.
template <typename T> inline constexpr bool isIntegerScalar(T code) {
    return code == TypeCode::Int8 || code == TypeCode::Int16 || code == TypeCode::Int32 ||
           code == TypeCode::Int64 || code == TypeCode::UInt8 || code == TypeCode::UInt16 ||
           code == TypeCode::UInt32 || code == TypeCode::UInt64;
}

/// An unsigned integer scalar type: `u8`, `u16`, `u32`, `u64`. The signed members of the family
/// are `isIntegerScalar(code) && !isUnsignedIntegerScalar(code)`.
template <typename T> inline constexpr bool isUnsignedIntegerScalar(T code) {
    return code == TypeCode::UInt8 || code == TypeCode::UInt16 || code == TypeCode::UInt32 ||
           code == TypeCode::UInt64;
}

/// A numeric scalar type: an integer or a floating-point one (`isFloatingScalar`), the complex
/// numbers excluded as `isComplex` excludes them everywhere else.
template <typename T> inline constexpr bool isNumericScalar(T code) {
    return isIntegerScalar(code) || isFloatingScalar(code);
}

/// The width in bits of an integer scalar type, or 0 for any other code.
template <typename T> inline constexpr int integerBitWidth(T code) {
    if (code == TypeCode::Int8 || code == TypeCode::UInt8) {
        return 8;
    }
    if (code == TypeCode::Int16 || code == TypeCode::UInt16) {
        return 16;
    }
    if (code == TypeCode::Int32 || code == TypeCode::UInt32) {
        return 32;
    }
    if (code == TypeCode::Int64 || code == TypeCode::UInt64) {
        return 64;
    }
    return 0;
}

enum class CastSafety {
    Safe      = 1,
    Unsafe    = -1,
    Forbidden = 0,
};

/// The name of a type as a program writes it (design principles 5.1): `int` and `float`
/// for the 64-bit integer and floating-point types, which the compiler knows by their width
/// (`i64`, `f64`; a program may write those too). This function and sourceTypeSpelling are
/// the one place the mapping is written: everything that prints a type (diagnostics, the
/// names and annotations of graphs, `inspect`, the language server) prints this.
std::string typeCodeToString(TypeCode code);
/// `text` with the type names the compiler uses internally replaced by the names of source
/// text, word by word (`(x: i64) => f64` gives `(x: int) => float`). For signatures written
/// by hand as text (the type rules of built-in operators); a Type prints itself that way.
std::string sourceTypeSpelling(std::string_view text);

/// Whether `T(x)` / `x as T` is a conversion of the reviewed scalar conversion table
/// (design/release/operators/integers, section 4): a number or a bool read as a number, a text
/// read as a number, a number read as a text, or a number or bool written as text. A number is
/// not a bool, a text is not a bool, and a complex number is not converted by `as`.
bool isScalarConversionPair(TypeCode target, TypeCode source);

/// Whether a conversion of the pair `source` -> `target` by `T(x)` / `x as T` can fault: the rule
/// of the reviewed conversion table (design/release/operators/integers, section 4). Integer to
/// wider integer of the same sign, integer to float, float to float and bool to number always
/// succeed and say so in their operator records; integer to narrower or other-sign integer,
/// float to integer and text to number may fault and declare `panic`. A pair that is not a
/// conversion answers false (no conversion happens, so none faults).
bool conversionMayFault(TypeCode target, TypeCode source);

class Type;
using type_vec_t = std::vector<Type *>;

/// One argument of a parameterised type (camel/core/type/other.h): a type, a compile-time
/// constant, or a list of extents over dimension names. Declared here because `Type` routes
/// `Name<args...>` to the type itself (`applyArguments`), and defined with the module types.
struct TypeArgument;

/// Index of a type in the TypeTable (camel/core/type/intern.h). Equal non-zero ids mean the
/// same type object.
using TypeId = uint32_t;
/// The id of a type that is not in the table.
inline constexpr TypeId kNoTypeId = 0;

class Type {
    friend class TypeTable;

  protected:
    TypeCode code_;

  private:
    // Set once by the TypeTable, before the object is handed to anyone else. `canonicalId_` is
    // this type's own id when its key names nothing, and the id of the same structure with the
    // naming words erased when it does (camel/core/type/intern.h).
    TypeId typeId_      = kNoTypeId;
    TypeId canonicalId_ = kNoTypeId;

  public:
    Type() = delete;
    Type(TypeCode type);
    virtual ~Type() noexcept = default;

    const TypeCode &code() const;

    /// The id of this type in the TypeTable, or kNoTypeId when it is not interned (see
    /// intern.h for which types are). Lock-free. A frozen node records this id, so the object
    /// keeps the names it was written with for printing.
    TypeId typeId() const { return typeId_; }
    /**
     * The id of the same type with the naming words of its key erased (a dimension name, a pack
     * name, a parameter name): two types that `equals` are equal here, so this is the id the
     * graph's invariants, its content hashes and the e-graph's expression classes compare, and
     * it is the structural hash the type module does not otherwise have. kNoTypeId when the
     * table does not hold the type. Lock-free.
     */
    TypeId canonicalId() const { return canonicalId_; }
    /// True when the TypeTable holds this object: it is the one object of its structure (as
    /// far as its components are interned) and must not be modified.
    bool isInterned() const { return typeId_ != kNoTypeId; }

    inline bool isPrimitive() const { return type_impl::isPrimitive(code_); }
    inline bool isOtherType() const { return type_impl::isOtherType(code_); }
    inline bool isComposite() const { return type_impl::isComposite(code_); }
    inline bool isGCTraced() const { return type_impl::isGCTraced(code_); }
    inline bool isAuxiliary() const { return type_impl::isAuxiliary(code_); }

    virtual std::string toString() const;
    virtual std::string mangle() const;
    virtual Type *clone(bool deep = false) const;

    /**
     * The type a frozen graph records for this type: itself for every type that is a type. The
     * one exception is an open signature (function.h), which a compiler still writes and which is
     * not a type yet: its frozen form is the signature as it stands, interned (func.cpp). A graph
     * names the type table's entry for a node's type, so this is what makes `typeIdOf` total.
     */
    virtual Type *closed() const { return const_cast<Type *>(this); }

    virtual bool equals(Type *type) const;
    /**
     * Least common type of `this` and `other`, used where control flow merges
     * values (branch joins). The default accepts only equal types and returns
     * nullptr otherwise; types with a refinement lattice (for example tensors
     * with partially known shapes) override it to widen instead of failing.
     */
    virtual Type *unify(Type *other) const;
    /**
     * The type given to a mutable (`var`) binding initialized with a value of
     * this type. Refinement-carrying types widen to their general form so that
     * later assignments are not restricted to the initializer's exact
     * refinement. The default is the type itself.
     */
    virtual Type *widened() const;
    /**
     * The type a literal operand takes beside a value of this type (design principles 5.1): in a
     * binary operation the literal takes the type of the other operand, and the value an
     * operation on a numeric array is about is an element of it (`x * 2.0` with `x` an `f32`
     * tensor is the f32 product `x * 2.0f`, not an f64 product that no device program has).
     * A numeric scalar gives itself; a numeric array gives its element type; a type that fixes
     * neither (a `Tensor` whose element type is open, a `string`) gives none, and the literal
     * keeps its own type.
     */
    virtual Type *literalOperandType() const;
    virtual CastSafety castSafetyFrom(Type *sourceType) const;
    /// Whether a value of `sourceType` is accepted as a value of this type function type.
    /// Only a generic function type takes values: its compatibility is the structure of its
    /// function body and condition, while a type function declaration remains a type and takes
    /// no value.
    virtual bool assignableAsFunctionValue(Type *sourceType) const { return false; }
    /**
     * Whether a value of `sourceType` **enters** this type -- whether the step that puts it into
     * this type is one that cannot fail (design principles 5.1, "entering is not a conversion").
     *
     * Entering is not a conversion: it is the step the compiler inserts to make two types meet,
     * it always succeeds, and it goes through neither `:op/cast` nor `castSafetyFrom`. This
     * judgement is the one place that says which steps those are, and the compiler inserts a step
     * only where it answers true: where making the types meet would need a real conversion that
     * may fail, the program is a type error at compile time and nothing is inserted, so what the
     * compiler puts in a graph never fails at run time with a conversion fault.
     *
     * It is answered by the **structure** of the two types: a value already of this type
     * (`equals`), `never` (which has no value to convert), and the forms the composites state for
     * themselves -- a value entering `T?` / `T!`, `null` into `T?`, a failed value into a `T!`
     * (TupleType), the rank-zero slot and the open rank of an array (ArrayType), a struct whose
     * fields are this type's in its order (StructType), an enum instance this one completes
     * (EnumType). The conversion table is not what this asks: it answers the conversions a
     * **program** writes (`x as T`, `T(x)`, `cast::<T, U>(x)`), and a pair it calls `Safe` is not
     * an entering for being safe. A shape only the value knows (an open rank read as its element)
     * is a check (`:op/refine_extent`) and may fail, so it is not an entering either.
     */
    virtual bool castEntersFrom(Type *sourceType) const;
    virtual slot_t castSlotFrom(
        slot_t value, Type *sourceType,
        const std::source_location &site = std::source_location::current()) const;
    bool assignableFrom(Type *sourceType) const;
    /**
     * Whether an argument of this type gives a type parameter of a generic function the type it
     * binds (design principles 5.9). A value of the type does; a handle into a program or a draft
     * (`graph::Node` and the other handle kinds) does not: it stands for a value of the program
     * being rewritten and says nothing about which type that value has, so a fact asked for with
     * one (`range(n)`) has its type arguments written out (`range::<int>(n)`) rather than read off
     * the handle.
     */
    virtual bool determinesTypeParameters() const { return true; }

    /**
     * The dimensions this type states, in declaration order, as compile-time extents (design
     * principles 5.4): a constant, unknown, or a linear form over dimension names. Returns
     * false when the type has no dimensions to state (the default). A type with a trailing
     * pack (`T[n, ..rest]`) reports its prefix here and the pack name through packName();
     * `openRank()` says whether the prefix covers the whole shape.
     */
    virtual bool extentForms(std::vector<ExtentForm> &out) const;
    /// The name of the trailing pack (`T[..rest]`), empty for an anonymous pack or none.
    virtual std::string_view packName() const;
    /**
     * True when the rank is not fixed by this type (`T[..]`, `T[3, ..]`): extents() is then a
     * prefix that any rank at least that long satisfies. The call site relies on it to tell
     * an argument whose trailing dimensions are unknown, where it binds no pack.
     */
    virtual bool openRank() const;
    /**
     * This type with the extent names in `values` replaced by their bound extents and the pack
     * names in `packs` replaced by the dimensions they stood for at a call. Returns `this`
     * when nothing was bound. A type that loses its last dimension this way (a bare pack
     * `T[..rest]` bound to no dimensions) denotes its element type, which is a scalar.
     */
    virtual const Type *
    withExtentValues(const ExtentValues &values, const ExtentPacks &packs) const;
    /**
     * `Name<args...>`: the type these arguments denote. The default refuses every argument
     * (`this type takes no arguments`). A type whose arguments carry meaning overrides it.
     */
    virtual const Type *
    applyArguments(std::span<const TypeArgument> arguments, std::string &error) const;

    bool operator==(Type *other) const = delete;
    bool operator!=(Type *other) const = delete;

    /**
     * The one object of a bare type of this code, held by the type table: two `f32`s written in
     * two places are one type, one id. Every caller that asks for a primitive dtype asks here,
     * so no dart thrown at a code makes a second object of it.
     */
    static Type *create(TypeCode code);
    static Type *Int8();
    static Type *Int16();
    static Type *Int32();
    static Type *Int64();
    static Type *Int();
    static Type *Float32();
    static Type *Float64();
    static Type *Float();
    static Type *Bool();
    static Type *Void();
    /// The bottom type `never` (design principles 3.9): no value has it, and it is assignable
    /// to every type.
    static Type *Never();
    static Type *String();
    static Type *Complex64();
    static Type *Complex128();
    static Type *BFloat16();
    static Type *Float16();
    static Type *UInt8();
    static Type *UInt16();
    static Type *UInt32();
    static Type *UInt64();
    static Type *Ref();
};

/**
 * The stream that stands where `position` reads a value, or nullptr.
 *
 * A stream is read one element at a time by the region that consumes it, so a place that reads a
 * whole value has no answer for one: only a position declared as a stream (`T..`) takes a stream,
 * while a type parameter `T`, an array `T[]` and every value type read a value (design reference
 * repetition 5, docs/design/release/reference/repetition.cn.md). The position is whatever the
 * place that reads it wrote -- the parameter of a call, a returned type, a field, an element -- so
 * each such place asks this one question and none writes the comparison itself.
 */
inline Type *streamInValuePosition(Type *actual, Type *position) {
    if (actual == nullptr || actual->code() != TypeCode::Stream) {
        return nullptr;
    }
    if (position != nullptr && position->code() == TypeCode::Stream) {
        return nullptr;
    }
    return actual;
}

/// What binding the dimension names of one argument did (design principles 5.4).
enum class ExtentBinding {
    /// The parameter states no dimension names (or the actual type carries none the parameter
    /// can be bound from): the ordinary argument check decides, as it did before.
    NotDimensioned,
    /// Every name the actual type fixes has been bound into `values`/`packs`.
    Bound,
    /// A name was already bound to a different extent: `mismatch` holds the actual extent.
    Mismatch,
};

/**
 * Binds the dimension names a parameter type states from one argument type (`T[n, ..rest]`
 * against `f32[3, 4, 5]` binds `n = 3` and `rest = [4, 5]`). `values` and `packs` accumulate
 * over the arguments of one call, so a dimension can be fixed by a later argument than the one
 * that mentions it (`f(a: f32[?, n], b: f32[n])`). Extents the argument leaves unknown bind
 * nothing; the checked conversion at the call then enforces them when it runs.
 *
 * The rules are those of design principles 5.4 as the compiler already applied them to tensor
 * types: a constant argument extent binds, an unknown one does not, a contradiction is a
 * mismatch, and a pack is bound only when the argument's rank is fixed.
 */
ExtentBinding bindExtents(
    const Type *parameter, const Type *actual, ExtentValues &values, ExtentPacks &packs,
    std::string &mismatch);

} // namespace camel::core::type
