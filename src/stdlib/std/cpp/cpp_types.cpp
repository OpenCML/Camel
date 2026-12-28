// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cpp_types.h"

#include "function_emitter.h"

#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <set>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace camel::passes::cpp {

using camel::core::type::TypeCode;

bool isVoid(const Type *type) { return type != nullptr && type->code() == TypeCode::Void; }

bool isValueType(const Type *type) {
    return type != nullptr && !isVoid(type) && type->code() != TypeCode::Never;
}

bool endsFlow(const Type *type) { return type != nullptr && type->code() == TypeCode::Never; }

std::string cppStringLiteral(std::string_view bytes) {
    std::string out = "\"";
    for (unsigned char c : bytes) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c >= 0x20 && c < 0x7F) {
                // '?' twice could start a trigraph before C++17; spelled out anyway.
                if (c == '?') {
                    out += "\\?";
                } else {
                    out.push_back(static_cast<char>(c));
                }
            } else {
                out += std::format("\\{:03o}", c);
            }
            break;
        }
    }
    out += '"';
    return out;
}

namespace {

template <typename T> std::string floatLiteral(T value, const char *typeName, const char *suffix) {
    if (std::isnan(value)) {
        return std::format("std::numeric_limits<{}>::quiet_NaN()", typeName);
    }
    if (std::isinf(value)) {
        return std::format("{}std::numeric_limits<{}>::infinity()", value < 0 ? "-" : "", typeName);
    }
    std::array<char, 64> buffer{};
    const auto [end, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    std::string text(buffer.data(), ec == std::errc() ? end : buffer.data());
    // Shortest digits may have neither a point nor an exponent ("3"): make it a float literal.
    if (text.find_first_of(".eEn") == std::string::npos) {
        text += ".0";
    }
    return text + suffix;
}

} // namespace

std::string cppFloatLiteral(double value) { return floatLiteral(value, "double", ""); }
std::string cppFloatLiteral(float value) { return floatLiteral(value, "float", "f"); }

std::string cppIntLiteral(int64_t value) {
    if (value == std::numeric_limits<int64_t>::min()) {
        // -9223372036854775808 is a negation of a literal that does not fit.
        return "std::numeric_limits<int64_t>::min()";
    }
    // A bare literal: the helpers of the standalone runtime are overloaded so that an int64
    // operand next to a literal selects the int64 form (camel/rt/num.h).
    return std::to_string(value);
}

std::string cppIntLiteral(int32_t value) {
    if (value == std::numeric_limits<int32_t>::min()) {
        return "std::numeric_limits<int32_t>::min()";
    }
    return std::to_string(value);
}

std::string cppIdentifier(std::string_view name) {
    static const std::set<std::string, std::less<>> kKeywords = {
        "alignas",
        "alignof",
        "and",
        "and_eq",
        "asm",
        "auto",
        "bitand",
        "bitor",
        "bool",
        "break",
        "case",
        "catch",
        "char",
        "char8_t",
        "char16_t",
        "char32_t",
        "class",
        "compl",
        "concept",
        "const",
        "consteval",
        "constexpr",
        "constinit",
        "const_cast",
        "continue",
        "co_await",
        "co_return",
        "co_yield",
        "decltype",
        "default",
        "delete",
        "do",
        "double",
        "dynamic_cast",
        "else",
        "enum",
        "explicit",
        "export",
        "extern",
        "false",
        "float",
        "for",
        "friend",
        "goto",
        "if",
        "inline",
        "int",
        "long",
        "mutable",
        "namespace",
        "new",
        "noexcept",
        "not",
        "not_eq",
        "nullptr",
        "operator",
        "or",
        "or_eq",
        "private",
        "protected",
        "public",
        "register",
        "reinterpret_cast",
        "requires",
        "return",
        "short",
        "signed",
        "sizeof",
        "static",
        "static_assert",
        "static_cast",
        "struct",
        "switch",
        "template",
        "this",
        "thread_local",
        "throw",
        "true",
        "try",
        "typedef",
        "typeid",
        "typename",
        "union",
        "unsigned",
        "using",
        "virtual",
        "void",
        "volatile",
        "wchar_t",
        "while",
        "xor",
        "xor_eq",
        "main",
        "rt",
        "std",
        "depth",
    };
    std::string out;
    out.reserve(name.size());
    bool lastUnderscore = false;
    for (unsigned char c : name) {
        const bool keep = std::isalnum(c) != 0;
        if (keep) {
            out.push_back(static_cast<char>(c));
            lastUnderscore = false;
        } else if (!lastUnderscore && !out.empty()) {
            out.push_back('_');
            lastUnderscore = true;
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    if (out.empty()) {
        out = "value";
    }
    if (std::isdigit(static_cast<unsigned char>(out.front())) != 0) {
        out.insert(out.begin(), '_');
    }
    // A double underscore anywhere, or an underscore and a capital at the start, is reserved.
    if (kKeywords.contains(out) || (out.size() > 1 && out[0] == '_' && std::isupper(out[1]))) {
        out += '_';
    }
    return out;
}

std::string NameScope::unique(const std::string &base) {
    if (used_.insert(base).second) {
        return base;
    }
    for (size_t n = 2;; ++n) {
        std::string candidate = std::format("{}_{}", base, n);
        if (used_.insert(candidate).second) {
            return candidate;
        }
    }
}

// ---- Types ----

namespace {

using camel::core::type::ArrayType;
using camel::core::type::EnumType;
using camel::core::type::FunctionType;
using camel::core::type::StreamType;
using camel::core::type::StructType;
using camel::core::type::TupleType;

const TupleType *asTuple(const Type *type) {
    return type != nullptr && type->code() == TypeCode::Tuple ? static_cast<const TupleType *>(type)
                                                              : nullptr;
}

/// Whether a value of `member` holds a value of the type `key` names, however deep: the walk
/// follows every position that holds a value (a struct's fields, a tuple's items, an array's
/// elements) and stops at a type it has already gone through. A member that comes back to the
/// struct being declared is the one case the C++ declaration cannot write in the order the
/// members are read: the name has to be in scope before the walk starts.
bool holdsSelf(const Type *member, const std::string &key, std::set<std::string> &seen) {
    if (member == nullptr) {
        return false;
    }
    if (member->mangle() == key) {
        return true;
    }
    if (!seen.insert(member->mangle()).second) {
        return false;
    }
    if (const TupleType *tuple = asTuple(member); tuple != nullptr) {
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (holdsSelf(tuple->typeAt(i), key, seen)) {
                return true;
            }
        }
        return false;
    }
    if (member->code() == TypeCode::Array) {
        return holdsSelf(static_cast<const ArrayType *>(member)->elemType(), key, seen);
    }
    if (member->code() == TypeCode::Struct) {
        const auto *record = static_cast<const StructType *>(member);
        for (size_t i = 0; i < record->size(); ++i) {
            if (holdsSelf(record->typeAt(i), key, seen)) {
                return true;
            }
        }
    }

    return false;
}

/// The C++ name of the struct declaration of a named struct type: the declaration's name,
/// module-qualified as the type system writes it (`models::Point` becomes `models_Point`), with
/// the instance's type arguments when it is generic (`Pair<int>` becomes `Pair_int`). The name
/// scope of the generated file makes it unique.
std::string declaredStructName(const Type *type) {
    const auto *record        = static_cast<const StructType *>(type);
    const std::string stated  = record->decl()->name();
    const std::string spelled = type->toString();
    std::string name          = cppIdentifier(stated);
    if (spelled != stated && spelled.starts_with(stated)) {
        name += "_";
        for (char c : spelled.substr(stated.size())) {
            name += std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '_';
        }
    }
    return name;
}

/// Whether `root` is `owner` or contains it through the fields of a composite or the variants
/// of an enum. A recursive enum closes the graph, so the walk keeps a visited set; it is an
/// explicit stack because a type's nesting is not bounded by anything but the source.
bool containsEnumType(const Type *root, const Type *owner) {
    if (root == nullptr) {
        return false;
    }
    std::vector<const Type *> work{root};
    std::unordered_set<const Type *> seen;
    while (!work.empty()) {
        const Type *type = work.back();
        work.pop_back();
        if (type == nullptr) {
            continue;
        }
        if (type == owner) {
            return true;
        }
        if (!seen.insert(type).second) {
            continue;
        }
        switch (type->code()) {
        case TypeCode::Array:
            work.push_back(static_cast<const ArrayType *>(type)->elemType());
            break;
        case TypeCode::Tuple:
            for (const Type *member : static_cast<const TupleType *>(type)->types()) {
                work.push_back(member);
            }
            break;
        case TypeCode::Struct:
            for (const Type *member : static_cast<const StructType *>(type)->types()) {
                work.push_back(member);
            }
            break;
        case TypeCode::Function: {
            const auto *fn = static_cast<const FunctionType *>(type);
            for (const Type *member : fn->withTypesSpan()) {
                work.push_back(member);
            }
            for (const Type *member : fn->normTypesSpan()) {
                work.push_back(member);
            }
            if (fn->hasExitType()) {
                work.push_back(fn->exitType());
            }
            break;
        }
        default:
            break;
        }
        if (const auto *coll = camel::core::type::asCollectionTypeOrPrototype(type)) {
            for (const Type *member : coll->paramsSpan()) {
                work.push_back(member);
            }
        }
        if (const auto *enumType =
                camel::core::type::asEnumTypeOrPrototype(const_cast<Type *>(type))) {
            for (const auto &variant : enumType->variants()) {
                for (const Type *member : variant.fieldTypes) {
                    work.push_back(member);
                }
            }
        }
    }
    return false;
}

/// The scalar types whose C++ value is stored in one heap slot as it stands.
bool isBoxScalar(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::BFloat16:
    case TypeCode::Float16:
    case TypeCode::Bool:
    case TypeCode::Complex64:
    case TypeCode::Complex128:
        return true;
    default:
        return false;
    }
}

std::string boxScalarCpp(TypeCode code) {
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
    case TypeCode::Float32:
        return "float";
    case TypeCode::Float64:
        return "double";
    case TypeCode::BFloat16:
        return "camel::rt::BF16";
    case TypeCode::Float16:
        return "camel::rt::F16";
    case TypeCode::Bool:
        return "bool";
    case TypeCode::Complex64:
        return "std::complex<float>";
    case TypeCode::Complex128:
        return "std::complex<double>";
    default:
        return "void";
    }
}

std::string boxScalarTypeExpr(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
        return "camel::core::type::Type::Int8()";
    case TypeCode::Int16:
        return "camel::core::type::Type::Int16()";
    case TypeCode::Int32:
        return "camel::core::type::Type::Int32()";
    case TypeCode::Int64:
        return "camel::core::type::Type::Int64()";
    case TypeCode::UInt8:
        return "camel::core::type::Type::UInt8()";
    case TypeCode::UInt16:
        return "camel::core::type::Type::UInt16()";
    case TypeCode::UInt32:
        return "camel::core::type::Type::UInt32()";
    case TypeCode::UInt64:
        return "camel::core::type::Type::UInt64()";
    case TypeCode::Float32:
        return "camel::core::type::Type::Float32()";
    case TypeCode::Float64:
        return "camel::core::type::Type::Float64()";
    case TypeCode::BFloat16:
        return "camel::core::type::Type::BFloat16()";
    case TypeCode::Float16:
        return "camel::core::type::Type::Float16()";
    case TypeCode::Bool:
        return "camel::core::type::Type::Bool()";
    case TypeCode::Complex64:
        return "camel::core::type::Type::Complex64()";
    case TypeCode::Complex128:
        return "camel::core::type::Type::Complex128()";
    default:
        return "nullptr";
    }
}

/// Whether the kernel box can represent every value of `t` as a heap object: only pure data and
/// nested pure aggregates, and the `T?` of such a value. Arrays, strings, functions and the other
/// handles are the standard library's own values until they move into the kernel; an enum whose
/// field would be a shared pointer is recursive and has no value form here. `T!` keeps an Error
/// (three string handles) in its second slot, so it is not pure either.
bool isBoxPure(const Type *t, std::set<const Type *> &active) {
    if (t == nullptr) {
        return false;
    }
    if (isBoxScalar(t->code())) {
        return true;
    }
    if (const TupleType *tuple = asTuple(t); tuple != nullptr) {
        if (tuple->isCell()) {
            return false;
        }
        if (tuple->isNullable()) {
            return isBoxPure(tuple->payloadType(), active);
        }
        if (tuple->isFallible()) {
            return false;
        }
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (!isBoxPure(tuple->typeAt(i), active)) {
                pure = false;
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    if (t->code() == TypeCode::Struct) {
        if (t == camel::core::type::errorType()) {
            return false;
        }
        const auto *record = static_cast<const StructType *>(t);
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (size_t i = 0; i < record->size(); ++i) {
            if (!isBoxPure(record->typeAt(i), active)) {
                pure = false;
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    if (t->code() == EnumType::typeCode()) {
        const auto *enumType = static_cast<const EnumType *>(t);
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (const auto &variant : enumType->variants()) {
            for (const Type *member : variant.fieldTypes) {
                if (!isBoxPure(member, active)) {
                    pure = false;
                    break;
                }
            }
            if (!pure) {
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    return false;
}

/// The scalars whose value is the whole slot: complex is excluded because its C++ form is wider
/// than one slot even though the heap box can hold it as two parts.
bool isSlotScalar(TypeCode code) {
    return isBoxScalar(code) && code != TypeCode::Complex64 && code != TypeCode::Complex128;
}

/// Whether the slot interface carries `t` as a scalar in the slot or as a boxed pure aggregate.
/// The aggregate form is the same one the generated box/unbox specializations cover.
bool isSlotPure(const Type *t, std::set<const Type *> &active) {
    if (t == nullptr) {
        return false;
    }
    if (isSlotScalar(t->code())) {
        return true;
    }
    if (isBoxScalar(t->code())) {
        return false;
    }
    if (const TupleType *tuple = asTuple(t); tuple != nullptr) {
        if (tuple->isCell() || tuple->isFallible()) {
            return false;
        }
        if (tuple->isNullable()) {
            return isSlotPure(tuple->payloadType(), active);
        }
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (!isSlotPure(tuple->typeAt(i), active)) {
                pure = false;
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    if (t->code() == TypeCode::Struct) {
        if (t == camel::core::type::errorType()) {
            return false;
        }
        const auto *record = static_cast<const StructType *>(t);
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (size_t i = 0; i < record->size(); ++i) {
            if (!isSlotPure(record->typeAt(i), active)) {
                pure = false;
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    if (t->code() == EnumType::typeCode()) {
        const auto *enumType = static_cast<const EnumType *>(t);
        if (!active.insert(t).second) {
            return false;
        }
        bool pure = true;
        for (const auto &variant : enumType->variants()) {
            for (const Type *member : variant.fieldTypes) {
                if (!isSlotPure(member, active)) {
                    pure = false;
                    break;
                }
            }
            if (!pure) {
                break;
            }
        }
        active.erase(t);
        return pure;
    }
    return false;
}

} // namespace

std::optional<std::string> ProgramValues::type(const Type *t, std::string_view prefix) {
    if (t == nullptr) {
        return std::nullopt;
    }
    // A `Bytes` is a run of bytes and nothing else (camel/core/rtdata/bytes.h): a length and the
    // bytes. It is carried as the array of bytes, `rt::Array<uint8_t>` -- the source array's own
    // representation, rank one, its extent the length -- and not as a class of its own. `rt`'s
    // text of that array is the interpreter's text of the `Bytes` (`Bytes[00 01]`), which is why
    // the two print alike. A `u8[]` takes the same representation, so its text currently follows
    // that of `Bytes`; keeping the two apart means giving `Bytes` a representation of its own.
    if (camel::core::type::isBytesType(t)) {
        return "rt::Array<uint8_t>";
    }
    switch (t->code()) {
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
    case TypeCode::Float32:
        return "float";
    case TypeCode::Float64:
        return "double";
    // A reduced-precision number: sixteen bits of storage, computed on as f32 and rounded once on
    // store (include/camel/rt/half.h, design principles 8.3).
    case TypeCode::BFloat16:
        return "rt::BF16";
    case TypeCode::Float16:
        return "rt::F16";
    case TypeCode::Bool:
        return "bool";
    // A complex number is std::complex of its parts' width (include/camel/rt/complex.h).
    case TypeCode::Complex64:
        return "std::complex<float>";
    case TypeCode::Complex128:
        return "std::complex<double>";
    case TypeCode::String:
        return "rt::Str";
    case TypeCode::Void:
        return "void";
    // The bottom type `never` (design principles 3.6): the type nothing inhabits, which stands
    // where any type is wanted (camel/rt/core.h). A call that never returns is emitted as
    // one that returns it, so the value of a `fail` can be an arm, a `let`'s right or an argument.
    case TypeCode::Never:
        return "rt::Never";
    default:
        break;
    }
    const std::string key = t->mangle();
    if (t->code() == TypeCode::Tuple || t->code() == TypeCode::Struct ||
        t->code() == camel::core::type::EnumType::typeCode()) {
        typeNodes_.emplace(key, t);
    }
    const TupleType *tuple = asTuple(t);
    // A name this module declares -- a struct, a named tuple or an enum -- is written bare in the
    // program namespace and qualified only in a spelling for another namespace (`prefix`): the
    // wrappers of the exported functions live in their own namespace and call the module's
    // functions, whose parameters and results are these types. The cached spellings stay bare; a
    // composite over declared names builds the qualified spelling from the parts, which are found
    // cached bare.
    const bool declaresName =
        (t->code() == TypeCode::Struct && t != camel::core::type::errorType()) ||
        (tuple != nullptr && !tuple->isCell() && !tuple->isNullable() && !tuple->isFallible()) ||
        t->code() == camel::core::type::EnumType::typeCode();
    if (auto it = types_.find(key); it != types_.end()) {
        if (prefix.empty() || declaresName) {
            return prefix.empty() ? it->second : std::string(prefix) + it->second;
        }
    }
    // A payload of `void` (a `void!`, the value of a branch without else) is kept as rt::Unit.
    auto payload = [&](const Type *p, std::string_view pre) -> std::optional<std::string> {
        return isVoid(p) ? std::optional<std::string>("rt::Unit") : type(p, pre);
    };

    std::optional<std::string> out;
    if (t->code() == TypeCode::Array) {
        const Type *elem = static_cast<const ArrayType *>(t)->elemType();
        if (auto e = payload(elem, prefix)) {
            out = std::format("rt::Array<{}>", *e);
        }
    } else if (tuple != nullptr && tuple->isCell()) {
        if (auto v = type(tuple->typeAt(0), prefix); v && !isVoid(tuple->typeAt(0))) {
            out = std::format("rt::Cell<{}>", *v);
        }
    } else if (tuple != nullptr && tuple->isNullable()) {
        if (auto p = payload(tuple->payloadType(), prefix)) {
            out = std::format("rt::Opt<{}>", *p);
        }
    } else if (tuple != nullptr && tuple->isFallible()) {
        if (auto p = payload(tuple->payloadType(), prefix)) {
            out = std::format("rt::Fallible<{}>", *p);
        }
    } else if (t->code() == TypeCode::Struct && t == camel::core::type::errorType()) {
        out = "rt::Error";
    } else if (tuple != nullptr || t->code() == TypeCode::Struct) {
        // A struct of the generated file, declared after the types of its members. Values with
        // the same layout have the same C++ representation: an anonymous struct value enters a
        // named type of that layout without moving (design principles 7.2), so the two must be
        // one C++ type, and a named type is another name for that type. The layout is the field
        // names and the C++ types of their values, in order (the declaration's order for a
        // named type, the written order for an anonymous one).
        const bool isTuple = tuple != nullptr;
        const auto *record = static_cast<const StructType *>(t);
        const size_t n     = isTuple ? tuple->size() : record->size();
        // A struct that holds a value of itself (`Node { children: Node[] }`, design principles
        // 7.2) would walk its own members forever: its name is registered before the walk, as an
        // enum's is below, and the layout -- which only the walk can give -- is recorded once the
        // declaration is written. Such a type is the only claimant of that layout, so no other
        // type is made an alias of it.
        bool holdsItself = false;
        for (size_t i = 0; i < n && !holdsItself; ++i) {
            std::set<std::string> seen;
            holdsItself = holdsSelf(isTuple ? tuple->typeAt(i) : record->typeAt(i), key, seen);
        }
        std::string name;
        if (holdsItself) {
            name = isTuple               ? names_.unique("Tuple")
                   : record->named()     ? names_.unique(declaredStructName(t))
                                         : names_.unique("Record");
            types_.emplace(key, name);
            representations_.emplace(key, name);
        }
        struct Member {
            const Type *type = nullptr;
            std::string cpp;
            std::string name;
        };
        std::vector<Member> members;
        std::string layout = isTuple ? "T;" : "S;";
        for (size_t i = 0; i < n; ++i) {
            const Type *m = isTuple ? tuple->typeAt(i) : record->typeAt(i);
            auto mt       = payload(m, {});
            if (!mt) {
                return std::nullopt;
            }
            Member member{m, *mt, fieldName(t, i)};
            // A member that is itself a struct is keyed by the representation it denotes, not
            // by the name this use happens to give it.
            if (m != nullptr && m->code() == TypeCode::Struct) {
                if (auto r = representation(m)) {
                    member.cpp = *r;
                }
            }
            layout += std::format("{}:{}={};", member.name.size(), member.name, member.cpp);
            members.push_back(std::move(member));
        }
        if (const auto existing = layouts_.find(layout);
            !holdsItself && existing != layouts_.end()) {
            // One C++ struct already has this layout. A named type gets a name of its own for
            // it (the declaration's); an anonymous one is simply that struct.
            if (!isTuple && record->named()) {
                const std::string canonical = existing->second;
                std::string alias           = declaredStructName(t);
                // A named type is declared once per program; the name still has to avoid the
                // names the file already uses.
                alias = names_.unique(alias);
                declarations_ +=
                    std::format("/// {}\nusing {} = {};\n\n", t->toString(), alias, canonical);
                types_.emplace(key, alias);
                representations_.emplace(key, canonical);
                return prefix.empty() ? alias : std::string(prefix) + alias;
            }
            types_.emplace(key, existing->second);
            representations_.emplace(key, existing->second);
            return prefix.empty() ? existing->second : std::string(prefix) + existing->second;
        }
        if (!holdsItself) {
            if (isTuple) {
                name = names_.unique("Tuple");
            } else if (record->named()) {
                name = names_.unique(declaredStructName(t));
            } else {
                name = names_.unique("Record");
            }
        }
        std::string decl = std::format("/// {}\nstruct {} {{\n", t->toString(), name);
        for (const Member &member : members) {
            decl += std::format("    {} {};\n", member.cpp, member.name);
        }
        decl += std::format("    bool operator==(const {} &) const = default;\n}};\n", name);
        // Its text, as the runtime prints it: `(1, a)`, `{ x: 1, y: 2.5 }`, and `{}` for a struct
        // with no fields -- the two braces with nothing between them, because the spaces around
        // the fields are the fields' own and there is nothing to separate. A tuple with no fields
        // prints `()`, and the interpreter writes `{}` for a loop state that carries nothing
        // (loops/zero_leaf_state.cml).
        decl += std::format("inline void appendText(std::string &out, const {} &v) {{\n", name);
        if (members.empty()) {
            decl += std::format(
                "    (void)v;\n    out += \"{}\";\n}}\n\n", isTuple ? "()" : "{}");
            declarations_ += decl;
            layouts_.emplace(layout, name);
            representations_.emplace(key, name);
            out = name;
            return out;
        }
        decl += std::format("    out += \"{}\";\n", isTuple ? "(" : "{ ");
        for (size_t i = 0; i < members.size(); ++i) {
            if (i > 0) {
                decl += "    out += \", \";\n";
            }
            if (!isTuple) {
                decl += std::format("    out += \"{}: \";\n", record->fieldName(i));
            }
            decl += std::format("    appendText(out, v.{});\n", members[i].name);
        }
        decl += std::format("    out += \"{}\";\n", isTuple ? ")" : " }");
        decl += "}\n\n";
        declarations_ += decl;
        layouts_.emplace(layout, name);
        representations_.emplace(key, name);
        out = name;
    } else if (t->code() == camel::core::type::EnumType::typeCode()) {
        const auto *enumType = static_cast<const camel::core::type::EnumType *>(t);
        if (enumType->pending() || !enumType->complete()) {
            return std::nullopt; // a prototype, or an instance whose argument is a hole
        }
        const auto &variants         = enumType->variants();
        const std::string &shortName = enumType->decl()->shortName();
        // A name of its own per instance: `Option_int` for `Option<int>`.
        std::string base          = cppIdentifier(shortName);
        const std::string spelled = t->toString();
        if (spelled != shortName) {
            base += "_";
            for (char c : spelled.substr(shortName.size())) {
                base += (std::isalnum(static_cast<unsigned char>(c)) != 0) ? c : '_';
            }
        }
        const std::string name = names_.unique(cppIdentifier(base));
        // The name is registered before the fields are walked: a recursive enum's field names
        // the enum itself, and that lookup must find the name being declared (see text.h).
        types_.emplace(key, name);
        // The payload of each variant is a struct of its own, nested in the enum's: a tuple
        // variant's fields are `_0`, `_1`, a struct variant's keep their names. A field whose
        // type contains this enum cannot be held by value (the type would be infinite); it is
        // held through `std::shared_ptr`, the one indirection C++ needs for a recursive type.
        struct FieldPlan {
            bool boxed = false;
            bool direct = false; // the field is the enum itself: print/compare iteratively
            std::string cppType;
            std::string field;
            const Type *type = nullptr;
        };
        std::vector<std::vector<FieldPlan>> plans;
        bool anyBoxed  = false;
        bool anyDirect = false;
        for (size_t tag = 0; tag < variants.size(); ++tag) {
            const auto &variant = variants[tag];
            plans.emplace_back();
            for (size_t i = 0; i < variant.fieldCount(); ++i) {
                const Type *fieldType = variant.fieldTypes[i];
                auto ft               = type(fieldType);
                if (!ft) {
                    return std::nullopt;
                }
                FieldPlan plan;
                plan.direct = fieldType == enumType;
                plan.boxed  = plan.direct || containsEnumType(fieldType, enumType);
                plan.cppType = plan.boxed ? std::format("std::shared_ptr<{}>", *ft) : *ft;
                plan.field   = variant.shape == camel::core::type::VariantShape::Struct
                                   ? cppIdentifier(variant.fieldNames[i])
                                   : std::format("_{}", i);
                plan.type    = fieldType;
                anyBoxed |= plan.boxed;
                anyDirect |= plan.direct;
                plans.back().push_back(std::move(plan));
            }
        }
        std::vector<std::string> payloadNames;
        std::string decl = std::format("/// {}\nstruct {} {{\n", spelled, name);
        for (size_t tag = 0; tag < variants.size(); ++tag) {
            const auto &variant       = variants[tag];
            const std::string payload = cppIdentifier(variant.name);
            payloadNames.push_back(payload);
            bool payloadBoxed = false;
            for (const FieldPlan &plan : plans[tag]) {
                payloadBoxed |= plan.boxed;
            }
            decl += std::format("    struct {} {{\n", payload);
            for (const FieldPlan &plan : plans[tag]) {
                decl += std::format("        {} {};\n", plan.cppType, plan.field);
            }
            // A boxed member may hold a type that is only complete once the enum is; its
            // defaulted `==` would instantiate that type where the payload is defined. The
            // enum's own operator== compares boxed members itself.
            if (!payloadBoxed) {
                decl += std::format(
                    "        bool operator==(const {} &) const = default;\n", payload);
            }
            decl += "    };\n";
        }
        decl += "    int32_t tag = 0;\n    std::variant<std::monostate";
        for (const std::string &payload : payloadNames) {
            decl += ", " + payload;
        }
        decl += "> value;\n";
        if (!anyBoxed) {
            decl += std::format("    bool operator==(const {} &) const = default;\n", name);
        }
        // Construction: `Shape::make<1>(2.0, 3.0)`. The tag is a constant of the program.
        decl += "    template <std::size_t Tag, typename... Fs>\n    static ";
        decl += std::format("{} make(Fs &&...fs) {{\n", name);
        decl += "        auto args = std::make_tuple(std::forward<Fs>(fs)...);\n";
        decl += std::format("        {} out;\n", name);
        decl += "        out.tag = static_cast<int32_t>(Tag);\n";
        for (size_t tag = 0; tag < variants.size(); ++tag) {
            std::string init = payloadNames[tag] + "{";
            for (size_t i = 0; i < plans[tag].size(); ++i) {
                if (i > 0) {
                    init += ", ";
                }
                const FieldPlan &plan = plans[tag][i];
                if (plan.boxed) {
                    const std::string boxed = plan.cppType.substr(
                        std::string("std::shared_ptr<").size(),
                        plan.cppType.size() - std::string("std::shared_ptr<").size() - 1);
                    init += std::format("rt::box<{}>(std::get<{}>(args))", boxed, i);
                } else {
                    init += std::format("std::get<{}>(args)", i);
                }
            }
            init += "}";
            decl += std::format(
                "        {}if constexpr (Tag == {}) {{\n            out.value = "
                "{};\n        }}\n",
                tag == 0 ? "" : "else ",
                tag,
                init);
        }
        decl += "        return out;\n    }\n";
        // Reading a field: `v.get<1, 0>()`. The tag and the index are constants as well; a
        // boxed field is given back by value, as the graph's `:enum/field` gives it.
        decl += "    template <std::size_t Tag, std::size_t Index>\n    auto get() const {\n";
        size_t branch = 0; // the first field read is the `if`, the others `else if`
        for (size_t tag = 0; tag < variants.size(); ++tag) {
            for (size_t i = 0; i < variants[tag].fieldCount(); ++i) {
                const FieldPlan &plan = plans[tag][i];
                const std::string access =
                    std::format("std::get<{}>(value).{}", tag + 1, plan.field);
                const std::string result = plan.boxed ? "*" + access : access;
                decl += std::format(
                    "        {}if constexpr (Tag == {} && Index == {}) {{\n            return "
                    "{};\n        }}\n",
                    branch++ == 0 ? "" : "else ",
                    tag,
                    i,
                    result);
            }
        }
        decl += "    }\n";
        // A recursive value frees its children without native recursion: the destructor hands
        // each boxed child to the runtime's pending list and the outermost destructor drains it
        // (camel/standalone/recursive.h).
        if (anyBoxed) {
            decl += "    ~" + name + "() {\n        const bool outermost = rt::beginDestroy();\n";
            decl += "        switch (tag) {\n";
            for (size_t tag = 0; tag < variants.size(); ++tag) {
                const bool hasBoxed = std::any_of(
                    plans[tag].begin(), plans[tag].end(), [](const FieldPlan &plan) {
                        return plan.boxed;
                    });
                if (!hasBoxed) {
                    continue;
                }
                decl += std::format("        case {}:\n", tag);
                for (const FieldPlan &plan : plans[tag]) {
                    if (plan.boxed) {
                        decl += std::format(
                            "            rt::boxToStack(std::get<{}>(value).{});\n",
                            tag + 1,
                            plan.field);
                    }
                }
                decl += "            break;\n";
            }
            decl += "        }\n        if (outermost) {\n            rt::drainDestroyed();\n";
            decl += "        }\n        rt::endDestroy();\n    }\n";
        }
        // Equality by content: a boxed child is compared through the pointer, and a chain of
        // them is compared on an explicit stack, so a very long chain does not recurse.
        if (anyBoxed) {
            decl += std::format("    bool operator==(const {} &other) const {{\n", name);
            decl += "        std::vector<std::pair<const ";
            decl += name + " *, const " + name + " *>> pending{{this, &other}};\n";
            decl += "        while (!pending.empty()) {\n";
            decl += "            const auto [a, b] = pending.back();\n";
            decl += "            pending.pop_back();\n";
            decl += "            if (a == b) continue;\n";
            decl += "            if (a->tag != b->tag) return false;\n";
            decl += "            switch (a->tag) {\n";
            for (size_t tag = 0; tag < variants.size(); ++tag) {
                if (plans[tag].empty()) {
                    continue;
                }
                decl += std::format("            case {}: {{\n", tag);
                for (const FieldPlan &plan : plans[tag]) {
                    const std::string left =
                        std::format("std::get<{}>(a->value).{}", tag + 1, plan.field);
                    const std::string right =
                        std::format("std::get<{}>(b->value).{}", tag + 1, plan.field);
                    if (plan.direct) {
                        decl += "                {\n";
                        decl += std::format("                    auto &x = {};\n", left);
                        decl += std::format("                    auto &y = {};\n", right);
                        decl += "                    if (!x || !y) {\n";
                        decl += "                        if (x != y) return false;\n";
                        decl += "                    } else {\n";
                        decl += "                        pending.emplace_back(x.get(), y.get());\n";
                        decl += "                    }\n";
                        decl += "                }\n";
                    } else if (plan.boxed) {
                        decl += std::format(
                            "                if (!rt::boxedEqual({}, {})) return false;\n",
                            left,
                            right);
                    } else {
                        decl += std::format(
                            "                if (!({} == {})) return false;\n", left, right);
                    }
                }
                decl += "                break;\n            }\n";
            }
            decl += "        }\n        }\n        return true;\n    }\n";
        }
        decl += "};\n";
        // Its text, as the interpreter prints it: `Shape::Circle(1.0)`,
        // `Shape::Rect { w: 2.0, h: 3.0 }`, `Shape::Empty`. A direct recursive field is printed
        // from an explicit work list, so a long chain does not recurse.
        decl += std::format("inline void appendText(std::string &out, const {} &root) {{\n", name);
        if (anyDirect) {
            decl += "    std::vector<std::function<void()>> todo;\n";
            decl += std::format("    std::function<void(const {} &)> emit = [&](const {} &v) {{\n",
                                name, name);
            decl += "        switch (v.tag) {\n";
            for (size_t tag = 0; tag < variants.size(); ++tag) {
                const auto &variant = variants[tag];
                decl += std::format("        case {}: {{\n", tag);
                std::string prefix = std::format("{}::{}", shortName, variant.name);
                if (variant.shape == camel::core::type::VariantShape::Tuple) {
                    prefix += "(";
                } else if (variant.shape == camel::core::type::VariantShape::Struct) {
                    prefix += variant.fieldCount() == 0 ? " {}" : " { ";
                }
                decl += std::format("            out += \"{}\";\n", prefix);
                std::string suffix;
                if (variant.shape == camel::core::type::VariantShape::Tuple) {
                    suffix = ")";
                } else if (
                    variant.shape == camel::core::type::VariantShape::Struct &&
                    variant.fieldCount() > 0) {
                    suffix = " }";
                }
                if (!suffix.empty()) {
                    decl += std::format(
                        "            todo.push_back([&out] {{ out += \"{}\"; }});\n", suffix);
                }
                for (size_t i = variant.fieldCount(); i-- > 0;) {
                    const FieldPlan &plan = plans[tag][i];
                    std::string lead;
                    if (i > 0) {
                        lead = ", ";
                    }
                    if (variant.shape == camel::core::type::VariantShape::Struct) {
                        lead += std::string(variant.fieldNames[i]) + ": ";
                    }
                    const std::string access =
                        std::format("std::get<{}>(v.value).{}", tag + 1, plan.field);
                    if (plan.direct) {
                        decl += std::format(
                            "            todo.push_back([&out, &emit, p = {}.get()] "
                            "{{ out += \"{}\"; if (p) {{ emit(*p); }} else {{ out += \"null\"; }} "
                            "}});\n",
                            access,
                            lead);
                    } else if (plan.boxed) {
                        decl += std::format(
                            "            todo.push_back([&out, &v] {{ out += \"{}\"; appendText(out, "
                            "*{}); }});\n",
                            lead,
                            access);
                    } else {
                        decl += std::format(
                            "            todo.push_back([&out, &v] {{ out += \"{}\"; appendText(out, "
                            "{}); }});\n",
                            lead,
                            access);
                    }
                }
                decl += "            break;\n        }\n";
            }
            decl += "        }\n    };\n";
            decl += "    emit(root);\n";
            decl += "    while (!todo.empty()) {\n";
            decl += "        auto action = std::move(todo.back());\n";
            decl += "        todo.pop_back();\n";
            decl += "        action();\n";
            decl += "    }\n";
        } else {
            decl += "    switch (root.tag) {\n";
            for (size_t tag = 0; tag < variants.size(); ++tag) {
                const auto &variant = variants[tag];
                decl += std::format("    case {}:\n", tag);
                decl += std::format("        out += \"{}::{}\";\n", shortName, variant.name);
                if (variant.shape == camel::core::type::VariantShape::Tuple) {
                    decl += "        out += \"(\";\n";
                } else if (variant.shape == camel::core::type::VariantShape::Struct) {
                    decl += variant.fieldCount() == 0 ? "        out += \" {}\";\n"
                                                      : "        out += \" { \";\n";
                }
                for (size_t i = 0; i < variant.fieldCount(); ++i) {
                    if (i > 0) {
                        decl += "        out += \", \";\n";
                    }
                    const FieldPlan &plan = plans[tag][i];
                    if (variant.shape == camel::core::type::VariantShape::Struct) {
                        decl += std::format("        out += \"{}: \";\n", variant.fieldNames[i]);
                    }
                    const std::string access =
                        std::format("std::get<{}>(root.value).{}", tag + 1, plan.field);
                    decl += std::format(
                        "        appendText(out, {});\n", plan.boxed ? "*" + access : access);
                }
                if (variant.shape == camel::core::type::VariantShape::Tuple) {
                    decl += "        out += \")\";\n";
                } else if (
                    variant.shape == camel::core::type::VariantShape::Struct &&
                    variant.fieldCount() > 0) {
                    decl += "        out += \" }\";\n";
                }
                decl += "        break;\n";
            }
            decl += "    }\n";
        }
        decl += "}\n\n";
        declarations_ += decl;
        out = name;
    } else if (t->code() == TypeCode::Stream) {
        // `T..` is a recipe and has no C++ spelling here: the function-value spelling it used to
        // have (`() => (T, T..)?`) was the second encoding, which `T..` no longer is
        // (docs/internals/exec-relation.cn.md 9). A stream is a value no source this pass writes
        // can hold, so the program is refused where the construct that holds one is written, and
        // the refusal says which type it was about: leaving the type unspelled would refuse the
        // program far from the construct that asked for it.
        throw Refusal{
            nullptr,
            camel::runtime::kInvalidNodeRef,
            "a stream type (a recipe, `T..`) is a value this pass has no source for: std::cpp has "
            "no spelling for a stream type, so a program that holds one cannot be translated",
            true};
    } else if (t->code() == TypeCode::Function) {
        const auto *fn = static_cast<const FunctionType *>(t);
        auto result    = type(fn->loweredExitType(), prefix);
        std::string args;
        bool ok = result.has_value();
        // A `var` parameter is written with the type its port has, as the function's own
        // parameter list writes it: where the value is a variable's cell, the type already says
        // so (a cell is a tuple type, `isCell()` above), so marking the parameter `var` adds
        // nothing. Reading the flag here as well made the signature of a function value disagree
        // with the parameter list the function is written with.
        auto add = [&](const Type *p) {
            auto pt = type(p, prefix);
            ok      = ok && pt.has_value() && !isVoid(p);
            if (ok) {
                args += (args.empty() ? "" : ", ") + *pt;
            }
        };
        for (size_t i = 0; i < fn->normTypesSpan().size(); ++i) {
            add(fn->normTypesSpan()[i]);
        }
        for (size_t i = 0; i < fn->withTypesSpan().size(); ++i) {
            add(fn->withTypesSpan()[i]);
        }
        if (ok) {
            out = std::format("rt::Fn<{}({})>", *result, args);
        }
    }
    if (out) {
        if (prefix.empty() || declaresName) {
            types_.emplace(key, *out);
        }
    }
    if (out && !prefix.empty() && declaresName) {
        return std::string(prefix) + *out;
    }
    return out;
}

std::optional<std::string> ProgramValues::representation(const Type *t) {
    if (t == nullptr) {
        return std::nullopt;
    }
    std::optional<std::string> cpp = type(t);
    if (!cpp) {
        return std::nullopt;
    }
    if (t->code() == TypeCode::Struct) {
        if (const auto it = representations_.find(t->mangle()); it != representations_.end()) {
            return it->second;
        }
    }
    return cpp;
}

bool ProgramValues::sameRepresentation(const Type *a, const Type *b) {
    const auto left  = representation(a);
    const auto right = representation(b);
    return left.has_value() && right.has_value() && *left == *right;
}

std::string ProgramValues::fieldName(const Type *t, size_t i) const {
    if (t->code() == TypeCode::Struct) {
        return cppIdentifier(static_cast<const StructType *>(t)->fieldName(i));
    }
    return std::format("_{}", i);
}

bool ProgramValues::slotConvertible(const Type *t) const {
    if (t == nullptr) {
        return false;
    }
    if (isSlotScalar(t->code())) {
        return true;
    }
    if (!typeNodes_.contains(t->mangle())) {
        return false;
    }
    std::set<const Type *> active;
    return isSlotPure(t, active);
}

bool ProgramValues::slotScalar(const Type *t) const {
    return t != nullptr && isSlotScalar(t->code());
}

std::string ProgramValues::boxDefinitions(const std::string &programNamespace) const {
    struct BoxField {
        const Type *type = nullptr;
        std::string name;
        std::optional<size_t> child;
    };
    struct BoxVariant {
        std::string name;
        camel::core::type::VariantShape shape = camel::core::type::VariantShape::Unit;
        std::vector<BoxField> fields;
    };
    struct BoxRecord {
        enum class Kind { Tuple, Struct, Enum, Nullable };
        Kind kind        = Kind::Tuple;
        const Type *type = nullptr;
        std::string cpp;
        const Type *payload = nullptr;
        std::optional<size_t> payloadChild;
        std::vector<BoxField> fields;
        std::vector<BoxVariant> variants;
    };

    std::vector<BoxRecord> records;
    std::map<std::string, size_t> byKey;
    std::function<std::optional<size_t>(const Type *)> recordFor;
    recordFor = [&](const Type *t) -> std::optional<size_t> {
        if (t == nullptr) {
            return std::nullopt;
        }
        std::set<const Type *> active;
        if (!isBoxPure(t, active)) {
            return std::nullopt;
        }
        BoxRecord rec;
        rec.type = t;
        std::string key;
        if (const TupleType *tuple = asTuple(t); tuple != nullptr) {
            if (tuple->isNullable()) {
                key         = "?" + t->mangle();
                rec.kind    = BoxRecord::Kind::Nullable;
                rec.payload = tuple->payloadType();
            } else {
                const auto found = representations_.find(t->mangle());
                if (found == representations_.end()) {
                    return std::nullopt;
                }
                key      = "g:" + found->second;
                rec.kind = BoxRecord::Kind::Tuple;
                rec.cpp  = found->second;
                for (size_t i = 0; i < tuple->size(); ++i) {
                    rec.fields.push_back(BoxField{tuple->typeAt(i), fieldName(t, i), std::nullopt});
                }
            }
        } else if (t->code() == TypeCode::Struct) {
            const auto found = representations_.find(t->mangle());
            if (found == representations_.end()) {
                return std::nullopt;
            }
            const auto *record = static_cast<const StructType *>(t);
            key                = "g:" + found->second;
            rec.kind           = BoxRecord::Kind::Struct;
            rec.cpp            = found->second;
            for (size_t i = 0; i < record->size(); ++i) {
                rec.fields.push_back(BoxField{record->typeAt(i), fieldName(t, i), std::nullopt});
            }
        } else if (t->code() == EnumType::typeCode()) {
            const auto found = types_.find(t->mangle());
            if (found == types_.end()) {
                return std::nullopt;
            }
            const auto *enumType = static_cast<const EnumType *>(t);
            key                  = "e:" + found->second;
            rec.kind             = BoxRecord::Kind::Enum;
            rec.cpp              = found->second;
            for (const auto &variant : enumType->variants()) {
                BoxVariant planned;
                planned.name  = cppIdentifier(variant.name);
                planned.shape = variant.shape;
                for (size_t i = 0; i < variant.fieldTypes.size(); ++i) {
                    const std::string name =
                        variant.shape == camel::core::type::VariantShape::Struct &&
                                i < variant.fieldNames.size()
                            ? cppIdentifier(variant.fieldNames[i])
                            : std::format("_{}", i);
                    planned.fields.push_back(BoxField{variant.fieldTypes[i], name, std::nullopt});
                }
                rec.variants.push_back(std::move(planned));
            }
        } else {
            return std::nullopt;
        }
        if (const auto found = byKey.find(key); found != byKey.end()) {
            return found->second;
        }
        const size_t id = records.size();
        records.push_back(std::move(rec));
        byKey.emplace(key, id);
        if (records[id].kind == BoxRecord::Kind::Nullable) {
            const std::optional<size_t> child = recordFor(records[id].payload);
            records[id].payloadChild          = child;
        }
        for (size_t i = 0; i < records[id].fields.size(); ++i) {
            const std::optional<size_t> child = recordFor(records[id].fields[i].type);
            records[id].fields[i].child       = child;
        }
        for (size_t tag = 0; tag < records[id].variants.size(); ++tag) {
            for (size_t i = 0; i < records[id].variants[tag].fields.size(); ++i) {
                const std::optional<size_t> child =
                    recordFor(records[id].variants[tag].fields[i].type);
                records[id].variants[tag].fields[i].child = child;
            }
        }
        return id;
    };
    for (const auto &[key, type] : typeNodes_) {
        (void)key;
        recordFor(type);
    }
    if (records.empty()) {
        return {};
    }

    std::string helpers;
    std::string helperBodies;
    std::string boxDecls;
    std::string boxDefs;
    const auto helperName = [](size_t id) { return std::format("camel_box_type_{}", id); };
    const auto helperRef  = [&](size_t id) { return helperName(id) + "()"; };
    std::function<std::string(size_t)> cppOfRecord;
    std::function<std::string(const BoxField &)> cppOfField;
    std::function<std::string(const BoxField &)> fieldTypeExpr;
    cppOfRecord = [&](size_t id) -> std::string {
        const BoxRecord &rec = records[id];
        if (rec.kind == BoxRecord::Kind::Nullable) {
            const std::string payload = rec.payloadChild ? cppOfRecord(*rec.payloadChild)
                                                         : boxScalarCpp(rec.payload->code());
            return std::format("camel::standalone::Opt<{}>", payload);
        }
        return std::format("{}::{}", programNamespace, rec.cpp);
    };
    cppOfField = [&](const BoxField &field) -> std::string {
        return field.child ? cppOfRecord(*field.child) : boxScalarCpp(field.type->code());
    };
    fieldTypeExpr = [&](const BoxField &field) -> std::string {
        return field.child ? helperRef(*field.child) : boxScalarTypeExpr(field.type->code());
    };
    const auto boxExpression = [&](const BoxField &field, const std::string &expr) -> std::string {
        if (field.child) {
            return std::format(
                "camel::core::rtdata::toSlot(camel::rt::heap::box<{}>({}))",
                cppOfField(field),
                expr);
        }
        return std::format("camel::core::rtdata::toSlot({})", expr);
    };
    const auto slotRead = [&](const BoxField &field, const std::string &slot) -> std::string {
        return std::format("camel::core::rtdata::fromSlot<{}>({})", cppOfField(field), slot);
    };

    // The specializations are part of every pure aggregate's translation, but a generated
    // program does not call one unless it boxes or unboxes a value. `inline` lets a translation
    // unit that never calls them leave their bodies, and the kernel symbols those bodies name,
    // out of the program: a standalone build holding only the installation's headers still
    // builds. A call into one still uses the definition and the kernel runtime its manifest names.
    for (size_t id = 0; id < records.size(); ++id) {
        const BoxRecord &rec     = records[id];
        const std::string helper = helperName(id);
        helpers += std::format("inline camel::core::type::Type *{}();\n", helper);
        helperBodies += std::format(
            "inline camel::core::type::Type *{}() {{\n"
            "    static camel::core::type::Type *value = []() -> camel::core::type::Type * {{\n",
            helper);
        if (rec.kind == BoxRecord::Kind::Tuple) {
            helperBodies += "        return camel::core::type::TupleType::create("
                            "std::vector<camel::core::type::Type *>{";
            for (size_t i = 0; i < rec.fields.size(); ++i) {
                helperBodies += (i == 0 ? "" : ", ") + fieldTypeExpr(rec.fields[i]);
            }
            helperBodies += "});\n";
        } else if (rec.kind == BoxRecord::Kind::Struct) {
            helperBodies += "        camel::core::type::StructTypeFactory factory;\n";
            for (const BoxField &field : rec.fields) {
                helperBodies += std::format(
                    "        factory.add({}, {});\n",
                    cppStringLiteral(field.name),
                    fieldTypeExpr(field));
            }
            helperBodies += "        return factory.build();\n";
        } else if (rec.kind == BoxRecord::Kind::Enum) {
            helperBodies += std::format(
                "        camel::core::type::EnumDecl *decl = "
                "camel::core::type::EnumDecl::create({}, "
                "std::vector<std::string>{{}});\n"
                "        std::vector<camel::core::type::EnumVariant> variants;\n",
                cppStringLiteral(rec.type->toString()));
            for (const BoxVariant &variant : rec.variants) {
                const char *shape = variant.shape == camel::core::type::VariantShape::Unit ? "Unit"
                                    : variant.shape == camel::core::type::VariantShape::Tuple
                                        ? "Tuple"
                                        : "Struct";
                helperBodies += "        {\n"
                                "            camel::core::type::EnumVariant v;\n";
                helperBodies += std::format(
                    "            v.name = {};\n"
                    "            v.shape = camel::core::type::VariantShape::{};\n",
                    cppStringLiteral(variant.name),
                    shape);
                if (!variant.fields.empty()) {
                    helperBodies += "            v.fieldNames = {";
                    for (size_t i = 0; i < variant.fields.size(); ++i) {
                        helperBodies +=
                            (i == 0 ? "" : ", ") + cppStringLiteral(variant.fields[i].name);
                    }
                    helperBodies += "};\n            v.fieldTypes = {";
                    for (size_t i = 0; i < variant.fields.size(); ++i) {
                        helperBodies += (i == 0 ? "" : ", ") + fieldTypeExpr(variant.fields[i]);
                    }
                    helperBodies += "};\n";
                }
                helperBodies += "            variants.push_back(std::move(v));\n"
                                "        }\n";
            }
            helperBodies += "        decl->define(std::move(variants));\n"
                            "        return camel::core::type::EnumType::get(decl, {});\n";
        } else {
            helperBodies += std::format(
                "        return camel::core::type::TupleType::nullable({});\n",
                rec.payloadChild ? helperRef(*rec.payloadChild)
                                 : boxScalarTypeExpr(rec.payload->code()));
        }
        helperBodies += "    }();\n    return value;\n}\n\n";
    }

    for (size_t id = 0; id < records.size(); ++id) {
        const BoxRecord &rec     = records[id];
        const std::string cpp    = cppOfRecord(id);
        const std::string helper = helperRef(id);
        boxDecls += std::format(
            "template <> inline\n"
            "camel::core::rtdata::Object *box<{}>(const {} &value, camel::core::mm::IAllocator "
            "&allocator);\n"
            "template <> inline {} unbox<{}>(camel::core::rtdata::Object *boxed);\n\n",
            cpp,
            cpp,
            cpp,
            cpp);

        if (rec.kind == BoxRecord::Kind::Struct || rec.kind == BoxRecord::Kind::Tuple) {
            const bool isStruct          = rec.kind == BoxRecord::Kind::Struct;
            const std::string objectType = isStruct ? "Struct" : "Tuple";
            const std::string descriptorType =
                isStruct ? "camel::core::type::StructType" : "camel::core::type::TupleType";
            boxDefs += std::format(
                "template <> inline\n"
                "camel::core::rtdata::Object *box<{}>(const {} &value, "
                "camel::core::mm::IAllocator &allocator) {{\n"
                "    ::{} *object = ::{}::createAt(std::source_location::current(), {}, "
                "allocator);\n"
                "    object->setType(static_cast<const {} *>({}));\n",
                cpp,
                cpp,
                objectType,
                objectType,
                rec.fields.size(),
                descriptorType,
                helper);
            for (size_t i = 0; i < rec.fields.size(); ++i) {
                boxDefs += std::format(
                    "    object->data()[{}] = {};\n",
                    i,
                    boxExpression(rec.fields[i], "value." + rec.fields[i].name));
            }
            boxDefs += "    return object;\n}\n\n";
        } else if (rec.kind == BoxRecord::Kind::Nullable) {
            BoxField payloadField{rec.payload, {}, rec.payloadChild};
            boxDefs += std::format(
                "template <> inline\n"
                "camel::core::rtdata::Object *box<{}>(const {} &value, "
                "camel::core::mm::IAllocator &allocator) {{\n"
                "    if (!value.hasValue()) {{\n"
                "        return nullptr;\n"
                "    }}\n"
                "    ::Tuple *tuple = ::Tuple::createAt(std::source_location::current(), 1, "
                "allocator);\n"
                "    tuple->setType(static_cast<const camel::core::type::TupleType *>({}));\n"
                "    tuple->data()[0] = {};\n"
                "    return tuple;\n"
                "}}\n\n",
                cpp,
                cpp,
                helper,
                boxExpression(payloadField, "value.value()"));
        } else {
            boxDefs += std::format(
                "template <> inline\n"
                "camel::core::rtdata::Object *box<{}>(const {} &value, "
                "camel::core::mm::IAllocator &allocator) {{\n"
                "    std::size_t fields = 0;\n"
                "    switch (value.tag) {{\n",
                cpp,
                cpp);
            for (size_t tag = 0; tag < rec.variants.size(); ++tag) {
                boxDefs += std::format(
                    "    case {}: fields = {}; break;\n",
                    tag,
                    rec.variants[tag].fields.size());
            }
            boxDefs += std::format(
                "    default: break;\n"
                "    }}\n"
                "    auto *variant = camel::core::rtdata::Variant::createAt("
                "std::source_location::current(), static_cast<uint32_t>(value.tag), fields, "
                "allocator);\n"
                "    variant->setType(static_cast<const camel::core::type::EnumType *>({}));\n"
                "    switch (value.tag) {{\n",
                helper);
            for (size_t tag = 0; tag < rec.variants.size(); ++tag) {
                const BoxVariant &variant = rec.variants[tag];
                if (variant.fields.empty()) {
                    boxDefs += std::format("    case {}: break;\n", tag);
                    continue;
                }
                boxDefs += std::format(
                    "    case {}: {{\n"
                    "        const auto &payload = std::get<{}>(value.value);\n",
                    tag,
                    tag + 1);
                for (size_t i = 0; i < variant.fields.size(); ++i) {
                    boxDefs += std::format(
                        "        variant->data()[{}] = {};\n",
                        i,
                        boxExpression(variant.fields[i], "payload." + variant.fields[i].name));
                }
                boxDefs += "        break;\n    }\n";
            }
            boxDefs += "    default: break;\n    }\n    return variant;\n}\n\n";
        }

        if (rec.kind == BoxRecord::Kind::Struct || rec.kind == BoxRecord::Kind::Tuple) {
            const bool isStruct          = rec.kind == BoxRecord::Kind::Struct;
            const std::string objectType = isStruct ? "Struct" : "Tuple";
            boxDefs += std::format(
                "template <> inline\n"
                "{} unbox<{}>(camel::core::rtdata::Object *boxed) {{\n"
                "    {} out{{}};\n"
                "    if (boxed == nullptr) {{\n"
                "        return out;\n"
                "    }}\n"
                "    auto *object = static_cast<::{} *>(boxed);\n"
                "    const bool direct = detail::boxOwnsFieldsDirectly(object);\n"
                "    slot_t *slots = object->data();\n",
                cpp,
                cpp,
                cpp,
                objectType);
            for (size_t i = 0; i < rec.fields.size(); ++i) {
                const BoxField &field = rec.fields[i];
                if (field.child) {
                    boxDefs += std::format(
                        "    camel::core::rtdata::Object *child_{} = "
                        "camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slots[{}]);\n"
                        "    if (!direct && child_{} != nullptr) {{\n"
                        "        child_{}->retainCount();\n"
                        "    }}\n"
                        "    out.{} = unbox<{}>(child_{});\n",
                        i,
                        i,
                        i,
                        i,
                        field.name,
                        cppOfField(field),
                        i);
                } else {
                    boxDefs += std::format(
                        "    out.{} = {};\n",
                        field.name,
                        slotRead(field, std::format("slots[{}]", i)));
                }
            }
            if (!rec.fields.empty()) {
                boxDefs += "    if (direct) {\n";
                for (size_t i = 0; i < rec.fields.size(); ++i) {
                    boxDefs += std::format("        slots[{}] = NullSlot;\n", i);
                }
                boxDefs += "    }\n";
            }
            boxDefs += "    detail::releaseTakenBox(object);\n    return out;\n}\n\n";
        } else if (rec.kind == BoxRecord::Kind::Nullable) {
            BoxField payloadField{rec.payload, {}, rec.payloadChild};
            if (payloadField.child) {
                boxDefs += std::format(
                    "template <> inline\n"
                    "{} unbox<{}>(camel::core::rtdata::Object *boxed) {{\n"
                    "    if (boxed == nullptr) {{\n"
                    "        return {}{{}};\n"
                    "    }}\n"
                    "    auto *tuple = static_cast<::Tuple *>(boxed);\n"
                    "    const bool direct = detail::boxOwnsFieldsDirectly(tuple);\n"
                    "    slot_t *slots = tuple->data();\n"
                    "    camel::core::rtdata::Object *child = "
                    "camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(slots[0]);\n"
                    "    if (!direct && child != nullptr) {{\n"
                    "        child->retainCount();\n"
                    "    }}\n"
                    "    {} out{{unbox<{}>(child)}};\n"
                    "    if (direct) {{\n"
                    "        slots[0] = NullSlot;\n"
                    "    }}\n"
                    "    detail::releaseTakenBox(tuple);\n"
                    "    return out;\n"
                    "}}\n\n",
                    cpp,
                    cpp,
                    cpp,
                    cpp,
                    cppOfField(payloadField));
            } else {
                boxDefs += std::format(
                    "template <> inline\n"
                    "{} unbox<{}>(camel::core::rtdata::Object *boxed) {{\n"
                    "    if (boxed == nullptr) {{\n"
                    "        return {}{{}};\n"
                    "    }}\n"
                    "    auto *tuple = static_cast<::Tuple *>(boxed);\n"
                    "    const bool direct = detail::boxOwnsFieldsDirectly(tuple);\n"
                    "    slot_t *slots = tuple->data();\n"
                    "    {} out{{{}}};\n"
                    "    if (direct) {{\n"
                    "        slots[0] = NullSlot;\n"
                    "    }}\n"
                    "    detail::releaseTakenBox(tuple);\n"
                    "    return out;\n"
                    "}}\n\n",
                    cpp,
                    cpp,
                    cpp,
                    cpp,
                    slotRead(payloadField, "slots[0]"));
            }
        } else {
            boxDefs += std::format(
                "template <> inline\n"
                "{} unbox<{}>(camel::core::rtdata::Object *boxed) {{\n"
                "    {} out{{}};\n"
                "    if (boxed == nullptr) {{\n"
                "        return out;\n"
                "    }}\n"
                "    auto *variant = static_cast<camel::core::rtdata::Variant *>(boxed);\n"
                "    const uint32_t tag = variant->tag();\n"
                "    const bool direct = detail::boxOwnsFieldsDirectly(variant);\n"
                "    slot_t *slots = variant->data();\n"
                "    out.tag = static_cast<int32_t>(tag);\n"
                "    switch (tag) {{\n",
                cpp,
                cpp,
                cpp);
            for (size_t tag = 0; tag < rec.variants.size(); ++tag) {
                const BoxVariant &variant = rec.variants[tag];
                if (variant.fields.empty()) {
                    boxDefs += std::format(
                        "    case {}: {{\n"
                        "        out.value = std::monostate{{}};\n"
                        "        break;\n"
                        "    }}\n",
                        tag);
                    continue;
                }
                boxDefs += std::format("    case {}: {{\n", tag);
                for (size_t i = 0; i < variant.fields.size(); ++i) {
                    const BoxField &field = variant.fields[i];
                    if (field.child) {
                        boxDefs += std::format(
                            "        camel::core::rtdata::Object *child_{} = "
                            "camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>("
                            "slots[{}]);\n"
                            "        if (!direct && child_{} != nullptr) {{\n"
                            "            child_{}->retainCount();\n"
                            "        }}\n",
                            i,
                            i,
                            i,
                            i);
                    }
                }
                boxDefs += std::format("        out.value = {}::{}{{", cpp, variant.name);
                for (size_t i = 0; i < variant.fields.size(); ++i) {
                    const BoxField &field = variant.fields[i];
                    if (i != 0) {
                        boxDefs += ", ";
                    }
                    if (field.child) {
                        boxDefs += std::format("unbox<{}>(child_{})", cppOfField(field), i);
                    } else {
                        boxDefs += slotRead(field, std::format("slots[{}]", i));
                    }
                }
                boxDefs += "};\n        break;\n    }\n";
            }
            boxDefs += "    default: break;\n    }\n"
                       "    if (direct) {\n"
                       "        for (size_t i = 0; i < variant->fieldCount(); ++i) {\n"
                       "            slots[i] = NullSlot;\n"
                       "        }\n"
                       "    }\n"
                       "    detail::releaseTakenBox(variant);\n"
                       "    return out;\n"
                       "}\n\n";
        }
    }

    return std::format(
        "namespace camel::rt::heap {{\n\nnamespace {{\n\n{}{}}} // namespace\n\n{}{}}} // "
        "namespace camel::rt::heap\n\n",
        helpers,
        helperBodies,
        boxDecls,
        boxDefs);
}

// ---- Constants ----

std::string ProgramValues::string(std::string_view text) {
    const std::string expr =
        std::format("std::string_view({}, {})", cppStringLiteral(text), text.size());
    // A name that says what the text is, when the text is a short word or two.
    std::string hint;
    for (unsigned char c : text.substr(0, 24)) {
        hint.push_back(std::isalnum(c) != 0 ? static_cast<char>(std::tolower(c)) : '_');
    }
    std::string base = "str";
    if (const std::string word = cppIdentifier(hint);
        hint.find_first_not_of('_') != std::string::npos && word != "value") {
        base += "_" + word;
    }
    return hoist("rt::Str", expr, base);
}

std::string
ProgramValues::hoist(const std::string &type, const std::string &expr, const std::string &hint) {
    const std::string key = type + "\n" + expr;
    if (auto it = constants.find(key); it != constants.end()) {
        return it->second;
    }
    // In the namespace `lit`: a name there cannot be hidden by a parameter or a local.
    const std::string name = constantNames_.unique(cppIdentifier(hint));
    constants.emplace(key, "lit::" + name);
    constants_ += std::format("const {} {}{{{}}};\n", type, name, expr);
    return "lit::" + name;
}

std::optional<std::string> ProgramValues::constant(slot_t slot, const Type *t) {
    if (t == nullptr) {
        return std::nullopt;
    }
    using camel::core::rtdata::fromSlot;
    switch (t->code()) {
    case TypeCode::Int8:
        return std::format("int8_t{{{}}}", static_cast<int>(fromSlot<int8_t>(slot)));
    case TypeCode::Int16:
        return std::format("int16_t{{{}}}", static_cast<int>(fromSlot<int16_t>(slot)));
    case TypeCode::Int32:
        return cppIntLiteral(fromSlot<int32_t>(slot));
    case TypeCode::Int64:
        return cppIntLiteral(fromSlot<int64_t>(slot));
    case TypeCode::UInt8:
        return std::format("uint8_t{{{}}}", static_cast<unsigned>(fromSlot<uint8_t>(slot)));
    case TypeCode::UInt16:
        return std::format("uint16_t{{{}}}", static_cast<unsigned>(fromSlot<uint16_t>(slot)));
    case TypeCode::UInt32:
        return std::format("uint32_t{{{}}}", fromSlot<uint32_t>(slot));
    case TypeCode::UInt64:
        return std::format("uint64_t{{{}}}", fromSlot<uint64_t>(slot));
    case TypeCode::Float32:
        return cppFloatLiteral(fromSlot<float>(slot));
    case TypeCode::Float64:
        return cppFloatLiteral(fromSlot<double>(slot));
    case TypeCode::Bool:
        return fromSlot<bool>(slot) ? "true" : "false";
    // A complex constant is a std::complex of the two parts' literals (the shortest round-trip
    // digits; the c64 parts are exactly f32 values).
    case TypeCode::Complex64: {
        const auto *value = fromSlot<camel::core::rtdata::Complex *>(slot);
        return std::format(
            "std::complex<float>{{{}, {}}}",
            cppFloatLiteral(value != nullptr ? value->realF() : 0.0f),
            cppFloatLiteral(value != nullptr ? value->imaginaryF() : 0.0f));
    }
    case TypeCode::Complex128: {
        const auto *value = fromSlot<camel::core::rtdata::Complex *>(slot);
        return std::format(
            "std::complex<double>{{{}, {}}}",
            cppFloatLiteral(value != nullptr ? value->real() : 0.0),
            cppFloatLiteral(value != nullptr ? value->imaginary() : 0.0));
    }
    case TypeCode::Void:
        return "rt::Unit{}";
    // A reduced-precision constant is its pattern, written as one: the bits a slot holds in its low
    // half are the bits the standalone value stores, so the literal is exact for every pattern a
    // program can write, a NaN's payload included.
    case TypeCode::BFloat16:
        return std::format(
            "rt::BF16::fromBits(uint16_t{{{}}})", camel::core::rtdata::halfBitsOfSlot(slot));
    case TypeCode::Float16:
        return std::format(
            "rt::F16::fromBits(uint16_t{{{}}})", camel::core::rtdata::halfBitsOfSlot(slot));
    case TypeCode::String: {
        const auto *str = fromSlot<String *>(slot);
        return string(str != nullptr ? str->view() : std::string_view());
    }
    default:
        break;
    }
    const auto cpp = type(t);
    if (!cpp) {
        return std::nullopt;
    }
    // The elements of a composite constant, each a constant of its own type.
    auto elements = [&](size_t n, auto slotAt, auto typeAt) -> std::optional<std::string> {
        std::string out;
        for (size_t i = 0; i < n; ++i) {
            auto e = constant(slotAt(i), typeAt(i));
            if (!e) {
                return std::nullopt;
            }
            out += (i ? ", " : "") + *e;
        }
        return out;
    };
    if (t->code() == TypeCode::Array) {
        const auto *array = fromSlot<::Array *>(slot);
        const Type *elem  = static_cast<const ArrayType *>(t)->elemType();
        // Every element of the run, not `size()`: for a value of several dimensions the runtime
        // answers the first extent there and the element count in `numel()` (rtdata/array.h), and
        // reading the first extent wrote the first row's worth of a literal and no more.
        auto items = elements(
            array != nullptr ? static_cast<size_t>(array->numel()) : 0,
            [&](size_t i) { return array->get<slot_t>(i); },
            [&](size_t) { return elem; });
        if (!items) {
            return std::nullopt;
        }
        const size_t rank = array != nullptr ? array->rank() : 0;
        // A value of one dimension carries the one dimension it has, whatever it holds: the type of
        // open rank (`float[..]`) says nothing about the rank, but the value does, and `push` and
        // `Array::element` (standalone/array.h) are what record it. A value of no rank is the
        // rank-zero value a position of open rank promises (5.4: a rank-zero array *is* the
        // element), and `element` is how it is written. Neither branch counts elements. The two-list
        // constructor is written as a call, not as a braced pair: with an element type an `{n}` can
        // itself stand for (`rt::Array<T>`, a struct of one field) the initializer would read `{3}`
        // as one more element.
        if (rank == 0 && array != nullptr && array->numel() != 0 &&
            static_cast<const ArrayType *>(t)->anyRank()) {
            // A value of no rank, in a position of open rank, is the element itself: `element` says
            // so, where an appended array is one dimension of what it holds (standalone/array.h). A
            // value of one dimension keeps that and prints as the literal.
            return hoist(*cpp, std::format("{}::element({})", *cpp, *items), "array");
        }
        const bool oneDimension = rank == 1;
        if (oneDimension) {
            return hoist(
                *cpp,
                std::format(
                    "{}::shaped({{{}}}, {{{}}})", *cpp, *items, std::to_string(array->dim(0))),
                "array");
        }
        if (rank == 0 && array != nullptr && array->numel() == 1 &&
            static_cast<const ArrayType *>(t)->anyRank()) {
            // A value of no dimensions: the empty shape is written, so the block records it and the
            // value prints as its element (`rt::Array::zeroDimensional`, format.h), the way the
            // interpreter's zero-dimensional value does. `f32[..]` is the type that admits one (a
            // field filled from a literal); a one-dimensional type of one element is still a run,
            // which the branch above keeps in brackets. Written as the call the one-dimensional
            // branch writes: a braced pair would read `{}` as one more element.
            return hoist(*cpp, std::format("{}::shaped({{{}}}, {{}})", *cpp, *items), "array");
        }
        if (rank >= 2) {
            // The shape travels with the elements (rt::Array's block holds both): the rows of the
            // literal are what `appendText` prints, and `len` answers the first extent.
            std::string shape;
            for (size_t i = 0; i < rank; ++i) {
                shape += (i > 0 ? ", " : "") + std::to_string(array->dim(i));
            }
            return hoist(*cpp, std::format("{{{}}}, {{{}}}", *items, shape), "array");
        }
        return hoist(*cpp, *items, "array");
    }
    if (const TupleType *tuple = asTuple(t); tuple != nullptr && tuple->isNullable()) {
        if (camel::core::rtdata::isNullWord(slot)) {
            return std::format("{}{{}}", *cpp);
        }
        auto payload = constant(camel::core::rtdata::nullablePayload(slot), tuple->payloadType());
        return payload ? std::optional(std::format("{}({})", *cpp, *payload)) : std::nullopt;
    } else if (tuple != nullptr && !tuple->isTagged() && !tuple->isCell()) {
        const auto *value = fromSlot<::Tuple *>(slot);
        if (value == nullptr) {
            return std::nullopt; // a place a construction fills in (FILL)
        }
        auto items = elements(
            tuple->size(),
            [&](size_t i) { return value->get<slot_t>(i); },
            [&](size_t i) { return tuple->typeAt(i); });
        return items ? std::optional(hoist(*cpp, *items, "tuple")) : std::nullopt;
    }
    if (t->code() == TypeCode::Struct) {
        const auto *record = static_cast<const StructType *>(t);
        const auto *value  = fromSlot<::Struct *>(slot);
        if (value == nullptr) {
            return std::nullopt;
        }
        auto items = elements(
            record->size(),
            [&](size_t i) { return value->get<slot_t>(i); },
            [&](size_t i) { return record->typeAt(i); });
        return items ? std::optional(hoist(*cpp, *items, "record")) : std::nullopt;
    }
    if (t->code() == camel::core::type::EnumType::typeCode()) {
        const auto *enumType = static_cast<const camel::core::type::EnumType *>(t);
        const auto *value    = fromSlot<camel::core::rtdata::Variant *>(slot);
        if (value == nullptr || enumType->pending() || value->tag() >= enumType->variantCount()) {
            return std::nullopt;
        }
        std::string fields;
        for (size_t i = 0; i < value->fieldCount(); ++i) {
            auto f = constant(value->get(i), enumType->fieldType(value->tag(), i));
            if (!f) {
                return std::nullopt;
            }
            fields += (i ? ", " : "") + *f;
        }
        return hoist(*cpp, std::format("{}::make<{}>({})", *cpp, value->tag(), fields), "enum");
    }
    return std::nullopt;
}

} // namespace camel::passes::cpp
