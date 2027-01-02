// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/stable.h"

#include "camel/core/module/module.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/extent.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>

namespace camel::core::type {

namespace {

using namespace camel::core::sem;

// ---------------------------------------------------------------------------------------------
// Bytes
// ---------------------------------------------------------------------------------------------

constexpr std::uint32_t kResourceCountCeiling  = 1u << 20;
constexpr std::uint32_t kResourceStringCeiling = 1u << 24;
constexpr int kMaxTypeDepth                    = 256;

std::optional<StableOtherTypeHooks> findHooks(const std::string &typeName);

void appendByte(std::string &out, std::uint8_t value) { out.push_back(static_cast<char>(value)); }

void appendWord(std::string &out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFFu));
    out.push_back(static_cast<char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<char>((value >> 16) & 0xFFu));
    out.push_back(static_cast<char>((value >> 24) & 0xFFu));
}

void appendU64(std::string &out, std::uint64_t value) {
    for (int index = 0; index < 8; ++index) {
        out.push_back(static_cast<char>((value >> (index * 8)) & 0xFFu));
    }
}

void appendI64(std::string &out, std::int64_t value) {
    appendU64(out, static_cast<std::uint64_t>(value));
}

bool takeByte(std::string_view &in, std::uint8_t &value) {
    if (in.empty()) {
        return false;
    }
    value = static_cast<std::uint8_t>(in.front());
    in.remove_prefix(1);
    return true;
}

bool takeWord(std::string_view &in, std::uint32_t &value) {
    if (in.size() < 4) {
        return false;
    }
    value = static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[0])) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[1])) << 8) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[2])) << 16) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[3])) << 24);
    in.remove_prefix(4);
    return true;
}

bool takeU64(std::string_view &in, std::uint64_t &value) {
    if (in.size() < 8) {
        return false;
    }
    value = 0;
    for (int index = 0; index < 8; ++index) {
        value |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(in[index])) << (index * 8);
    }
    in.remove_prefix(8);
    return true;
}

bool takeI64(std::string_view &in, std::int64_t &value) {
    std::uint64_t raw = 0;
    if (!takeU64(in, raw)) {
        return false;
    }
    value = static_cast<std::int64_t>(raw);
    return true;
}

bool appendCount(std::string &out, std::size_t count, std::string &detail) {
    if (count > kResourceCountCeiling) {
        detail = "a list is larger than a stable type description may carry";
        return false;
    }
    appendWord(out, static_cast<std::uint32_t>(count));
    return true;
}

bool appendText(std::string &out, std::string_view text, std::string &detail) {
    if (text.size() > kResourceStringCeiling) {
        detail = "a name is larger than a stable type description may carry";
        return false;
    }
    appendWord(out, static_cast<std::uint32_t>(text.size()));
    out.append(text.data(), text.size());
    return true;
}

bool takeText(std::string_view &in, std::string &text, std::string &detail) {
    std::uint32_t size = 0;
    if (!takeWord(in, size) || size > kResourceStringCeiling || in.size() < size) {
        detail = "a name runs past the stable type description";
        return false;
    }
    text.assign(in.data(), size);
    in.remove_prefix(size);
    return true;
}

bool takeCount(std::string_view &in, std::uint32_t &count, std::string &detail) {
    if (!takeWord(in, count) || count > kResourceCountCeiling) {
        detail = "a list count is not one a stable type description writes";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Resources (the one grammar the unit cache's record also uses)
// ---------------------------------------------------------------------------------------------

bool encodeResourceBytes(
    const ResourceSignature &resources, std::string &out, std::string &detail) {
    out.clear();
    appendByte(out, static_cast<std::uint8_t>(resources.mode));
    if (!appendCount(out, resources.params.size(), detail)) {
        return false;
    }
    for (const auto &use : resources.params) {
        appendByte(out, use.index);
        appendByte(out, static_cast<std::uint8_t>(use.kind));
        appendByte(out, static_cast<std::uint8_t>(use.cls));
        if (!appendText(out, use.name, detail)) {
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(use.mode));
    }
    if (!appendCount(out, resources.captures.size(), detail)) {
        return false;
    }
    for (const std::uint8_t capture : resources.captures) {
        appendByte(out, capture);
    }
    if (!appendCount(out, resources.ambient.size(), detail)) {
        return false;
    }
    for (const auto &use : resources.ambient) {
        if (!appendText(out, use.name, detail)) {
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(use.mode));
        std::uint8_t words = 0;
        for (std::size_t index = 0; index < 6; ++index) {
            if (use.modifiers.hasModifier(index)) {
                words = static_cast<std::uint8_t>(words | (1u << index));
            }
        }
        appendByte(out, words);
    }
    if (!appendCount(out, resources.anyOf.size(), detail)) {
        return false;
    }
    for (const sem::AnyUse &use : resources.anyOf) {
        appendByte(out, static_cast<std::uint8_t>(use.cls));
        appendByte(out, static_cast<std::uint8_t>(use.mode));
    }
    appendByte(out, resources.anyResource.has_value() ? 1 : 0);
    if (resources.anyResource.has_value()) {
        appendByte(out, static_cast<std::uint8_t>(*resources.anyResource));
    }
    appendByte(out, resources.external ? 1 : 0);
    appendByte(out, resources.spelling ? 1 : 0);
    appendByte(out, resources.onlySet ? 1 : 0);
    if (resources.onlySet) {
        if (!appendCount(out, resources.onlySelectors.size(), detail)) {
            return false;
        }
        for (const auto &selector : resources.onlySelectors) {
            appendByte(out, static_cast<std::uint8_t>(selector.kind()));
            appendByte(out, selector.writable() ? 1 : 0);
            if (!appendText(out, std::string(selector.name()), detail)) {
                return false;
            }
        }
    }
    // The type parameters the clause names (`uses F`): a signature that names none still writes
    // its empty list, so the record stays one grammar the reader can take apart the same way.
    if (!appendCount(out, resources.typeUses.size(), detail)) {
        return false;
    }
    for (const auto &use : resources.typeUses) {
        if (!appendText(out, use.name, detail)) {
            return false;
        }
        appendByte(out, use.failed ? 1 : 0);
    }
    return true;
}

bool decodeResourceBytes(
    std::string_view bytes, ResourceSignature &resources, std::string &detail) {
    using AccessMode    = camel::core::sem::AccessMode;
    using ResourceClass = camel::core::sem::ResourceClass;
    resources           = ResourceSignature{};
    std::string_view in = bytes;
    std::uint8_t mode   = 0;
    if (!takeByte(in, mode) ||
        mode > static_cast<std::uint8_t>(ResourceSignature::Mode::Concrete)) {
        detail = "the resources' mode is not one this encoding writes";
        return false;
    }
    resources.mode      = static_cast<ResourceSignature::Mode>(mode);
    std::uint32_t count = 0;
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        ResourceSignature::ParamUse use;
        std::uint8_t kind   = 0;
        std::uint8_t cls    = 0;
        std::uint8_t access = 0;
        if (!takeByte(in, use.index) || !takeByte(in, kind) || !takeByte(in, cls) ||
            !takeText(in, use.name, detail) || !takeByte(in, access) ||
            kind > static_cast<std::uint8_t>(ResourceSignature::ParamKind::Function) ||
            cls > static_cast<std::uint8_t>(ResourceClass::Handle) ||
            access > static_cast<std::uint8_t>(AccessMode::AtomicUpdate)) {
            detail = "a parameter use is not one this encoding writes";
            return false;
        }
        use.kind = static_cast<ResourceSignature::ParamKind>(kind);
        use.cls  = static_cast<ResourceClass>(cls);
        use.mode = static_cast<AccessMode>(access);
        resources.params.push_back(std::move(use));
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint8_t capture = 0;
        if (!takeByte(in, capture)) {
            detail = "the captures run past the resources";
            return false;
        }
        resources.captures.push_back(capture);
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        ResourceSignature::AmbientUse use;
        std::uint8_t access = 0;
        std::uint8_t words  = 0;
        if (!takeText(in, use.name, detail) || !takeByte(in, access) || !takeByte(in, words) ||
            access > static_cast<std::uint8_t>(AccessMode::AtomicUpdate) || (words & 0xC0u) != 0) {
            detail = "an ambient use is not one this encoding writes";
            return false;
        }
        use.mode = static_cast<AccessMode>(access);
        for (std::size_t bit = 0; bit < 6; ++bit) {
            use.modifiers.setModifier(bit, (words & (1u << bit)) != 0);
        }
        resources.ambient.push_back(std::move(use));
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint8_t cls  = 0;
        std::uint8_t mode = 0;
        if (!takeByte(in, cls) || cls > static_cast<std::uint8_t>(ResourceClass::Handle)) {
            detail = "an `any` resource class is not one this encoding writes";
            return false;
        }
        if (!takeByte(in, mode) || mode > static_cast<std::uint8_t>(AccessMode::AtomicUpdate)) {
            detail = "an `any` resource access is not one this encoding writes";
            return false;
        }
        resources.anyOf.push_back({static_cast<ResourceClass>(cls), static_cast<AccessMode>(mode)});
    }
    std::uint8_t anyStar = 0;
    if (!takeByte(in, anyStar) || anyStar > 1) {
        detail = "the `*` flag is not one this encoding writes";
        return false;
    }
    if (anyStar != 0) {
        std::uint8_t access = 0;
        if (!takeByte(in, access) || access > static_cast<std::uint8_t>(AccessMode::AtomicUpdate)) {
            detail = "the `*` access is not one this encoding writes";
            return false;
        }
        resources.anyResource = static_cast<AccessMode>(access);
    }
    std::uint8_t external = 0;
    std::uint8_t spelling = 0;
    if (!takeByte(in, external) || !takeByte(in, spelling) || external > 1 || spelling > 1) {
        detail = "the external or spelling flag is not one this encoding writes";
        return false;
    }
    resources.external = external != 0;
    resources.spelling = spelling != 0;
    std::uint8_t only  = 0;
    if (!takeByte(in, only) || only > 1) {
        detail = "the only flag is not one this encoding writes";
        return false;
    }
    resources.onlySet = only != 0;
    if (resources.onlySet) {
        if (!takeCount(in, count, detail)) {
            return false;
        }
        for (std::uint32_t index = 0; index < count; ++index) {
            std::uint8_t kind     = 0;
            std::uint8_t writable = 0;
            std::string name;
            if (!takeByte(in, kind) || !takeByte(in, writable) || !takeText(in, name, detail) ||
                writable > 1 ||
                kind > static_cast<std::uint8_t>(
                           camel::core::sem::resource::SelectorKind::Properties) ||
                kind == static_cast<std::uint8_t>(
                            camel::core::sem::resource::SelectorKind::Properties)) {
                detail = "an only selector is not one this encoding writes";
                return false;
            }
            using Kind = camel::core::sem::resource::SelectorKind;
            switch (static_cast<Kind>(kind)) {
            case Kind::Star:
                resources.onlySelectors.push_back(
                    camel::core::sem::resource::Selector::any(writable != 0));
                break;
            case Kind::Handle:
                resources.onlySelectors.push_back(
                    camel::core::sem::resource::Selector::handles(writable != 0));
                break;
            case Kind::Name:
                resources.onlySelectors.push_back(
                    camel::core::sem::resource::Selector::named(std::move(name), writable != 0));
                break;
            case Kind::Properties:
                break; // rejected above
            }
        }
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        ResourceSignature::TypeUse use;
        std::uint8_t failed = 0;
        if (!takeText(in, use.name, detail) || !takeByte(in, failed) || failed > 1) {
            detail = "a type parameter use is not one this encoding writes";
            return false;
        }
        use.failed = failed != 0;
        resources.typeUses.push_back(std::move(use));
    }
    if (!in.empty()) {
        detail = "the resources have bytes after their last field";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// The type grammar
// ---------------------------------------------------------------------------------------------

enum class Tag : std::uint8_t {
    Int32               = 1,
    Int64               = 2,
    Float32             = 3,
    Float64             = 4,
    Bool                = 5,
    Void                = 6,
    String              = 7,
    Complex64           = 8,
    Complex128          = 9,
    BFloat16            = 10,
    Float16             = 11,
    Never               = 12,
    Int8                = 13,
    Int16               = 14,
    UInt8               = 15,
    UInt16              = 16,
    UInt32              = 17,
    UInt64              = 18,
    Array               = 20,
    Tuple               = 21,
    Function            = 22,
    Stream              = 23,
    NamedStruct         = 24,
    AnonymousStruct     = 25,
    NamedEnum           = 26,
    Map                 = 27,
    Set                 = 28,
    Ref                 = 29,
    Other               = 30,
    Bytes               = 31,
    FunctionApplication = 32,
    /// An application that also carries compile-time values (`Jvp<F, m>`). The bytes of an
    /// application of types alone keep `FunctionApplication`, so what was written before constant
    /// arguments existed is unchanged.
    FunctionApplicationValues = 33,
    /// A named reference type: its qualified name, its content (if stated) and its owner (if
    /// derived). Anonymous `T&` keeps `Ref`, so its description is unchanged.
    RefNamed = 34,
    /// A type a C++ module registered by its module and name (`registerNativeType`): its
    /// declaration is outside a module, so the pair is the only identity it has. A reader resolves
    /// the pair in its own process and gets the type that module registered.
    Native = 35,
    /// A declared type variable: its name and whether the occurrence binds it. A declaration's
    /// signature is written over the variables its head names, so a description of a declaration's
    /// signature states them too; a variable is interned by name and binding mark, and a reader
    /// gets the same variable its own type table holds.
    TypeVar = 36,
};

std::optional<Tag> primitiveTag(TypeCode code) {
    switch (code) {
    case TypeCode::Int8:
        return Tag::Int8;
    case TypeCode::Int16:
        return Tag::Int16;
    case TypeCode::UInt8:
        return Tag::UInt8;
    case TypeCode::UInt16:
        return Tag::UInt16;
    case TypeCode::UInt32:
        return Tag::UInt32;
    case TypeCode::UInt64:
        return Tag::UInt64;
    case TypeCode::Int32:
        return Tag::Int32;
    case TypeCode::Int64:
        return Tag::Int64;
    case TypeCode::Float32:
        return Tag::Float32;
    case TypeCode::Float64:
        return Tag::Float64;
    case TypeCode::Bool:
        return Tag::Bool;
    case TypeCode::Void:
        return Tag::Void;
    case TypeCode::String:
        return Tag::String;
    case TypeCode::Complex64:
        return Tag::Complex64;
    case TypeCode::Complex128:
        return Tag::Complex128;
    case TypeCode::BFloat16:
        return Tag::BFloat16;
    case TypeCode::Float16:
        return Tag::Float16;
    case TypeCode::Never:
        return Tag::Never;
    default:
        return std::nullopt;
    }
}

std::optional<TypeCode> primitiveCode(Tag tag) {
    switch (tag) {
    case Tag::Int8:
        return TypeCode::Int8;
    case Tag::Int16:
        return TypeCode::Int16;
    case Tag::UInt8:
        return TypeCode::UInt8;
    case Tag::UInt16:
        return TypeCode::UInt16;
    case Tag::UInt32:
        return TypeCode::UInt32;
    case Tag::UInt64:
        return TypeCode::UInt64;
    case Tag::Int32:
        return TypeCode::Int32;
    case Tag::Int64:
        return TypeCode::Int64;
    case Tag::Float32:
        return TypeCode::Float32;
    case Tag::Float64:
        return TypeCode::Float64;
    case Tag::Bool:
        return TypeCode::Bool;
    case Tag::Void:
        return TypeCode::Void;
    case Tag::String:
        return TypeCode::String;
    case Tag::Complex64:
        return TypeCode::Complex64;
    case Tag::Complex128:
        return TypeCode::Complex128;
    case Tag::BFloat16:
        return TypeCode::BFloat16;
    case Tag::Float16:
        return TypeCode::Float16;
    case Tag::Never:
        return TypeCode::Never;
    default:
        return std::nullopt;
    }
}

bool encodeExtentExpr(const ExtentExpr &expr, std::string &out, std::string &detail, int depth);

bool encodeExtent(const ExtentForm &form, std::string &out, std::string &detail, int depth) {
    if (depth > kMaxTypeDepth) {
        detail = "an extent nests deeper than a stable type description may carry";
        return false;
    }
    switch (form.kind()) {
    case ExtentForm::Kind::Unknown:
        appendByte(out, 0);
        return true;
    case ExtentForm::Kind::Constant:
        appendByte(out, 1);
        appendI64(out, form.constant());
        return true;
    case ExtentForm::Kind::Linear: {
        appendByte(out, 2);
        appendI64(out, form.constant());
        if (!appendCount(out, form.terms().size(), detail)) {
            return false;
        }
        for (const auto &[name, coefficient] : form.terms()) {
            if (!appendText(out, name, detail)) {
                return false;
            }
            appendI64(out, coefficient);
        }
        return true;
    }
    case ExtentForm::Kind::Computed:
        appendByte(out, 3);
        if (!form.expression()) {
            detail = "a computed extent has no expression";
            return false;
        }
        return encodeExtentExpr(*form.expression(), out, detail, depth + 1);
    }
    detail = "an extent has a kind this description does not know";
    return false;
}

bool encodeExtentExpr(const ExtentExpr &expr, std::string &out, std::string &detail, int depth) {
    if (depth > kMaxTypeDepth) {
        detail = "an extent expression nests deeper than a stable type description may carry";
        return false;
    }
    if (expr.op == ExtentExpr::Op::Call) {
        detail = "a computed extent calls a function, which the stable description cannot state";
        return false;
    }
    appendByte(out, static_cast<std::uint8_t>(expr.op));
    switch (expr.op) {
    case ExtentExpr::Op::Constant:
        appendI64(out, expr.value);
        return true;
    case ExtentExpr::Op::Name:
        return appendText(out, expr.name, detail);
    case ExtentExpr::Op::Add:
    case ExtentExpr::Op::Sub:
    case ExtentExpr::Op::Mul:
    case ExtentExpr::Op::Div:
    case ExtentExpr::Op::Mod:
        if (!expr.lhs || !expr.rhs) {
            detail = "a binary extent expression is missing an operand";
            return false;
        }
        return encodeExtentExpr(*expr.lhs, out, detail, depth + 1) &&
               encodeExtentExpr(*expr.rhs, out, detail, depth + 1);
    case ExtentExpr::Op::Neg:
        if (!expr.lhs) {
            detail = "a negated extent expression is missing its operand";
            return false;
        }
        return encodeExtentExpr(*expr.lhs, out, detail, depth + 1);
    case ExtentExpr::Op::Call:
        break;
    }
    detail = "an extent expression has an operation this description does not know";
    return false;
}

bool decodeExtentExpr(
    std::string_view &in, std::shared_ptr<const ExtentExpr> &out, std::string &detail);
bool decodeExtent(std::string_view &in, ExtentForm &out, std::string &detail);

bool decodeExtentExpr(
    std::string_view &in, std::shared_ptr<const ExtentExpr> &out, std::string &detail) {
    std::uint8_t op = 0;
    if (!takeByte(in, op) || op > static_cast<std::uint8_t>(ExtentExpr::Op::Neg)) {
        detail = "an extent expression has an operation this description does not know";
        return false;
    }
    switch (static_cast<ExtentExpr::Op>(op)) {
    case ExtentExpr::Op::Constant: {
        std::int64_t value = 0;
        if (!takeI64(in, value)) {
            detail = "an extent constant runs past the description";
            return false;
        }
        out = ExtentExpr::makeConstant(value);
        return true;
    }
    case ExtentExpr::Op::Name: {
        std::string name;
        if (!takeText(in, name, detail)) {
            return false;
        }
        out = ExtentExpr::makeName(std::move(name));
        return true;
    }
    case ExtentExpr::Op::Add:
    case ExtentExpr::Op::Sub:
    case ExtentExpr::Op::Mul:
    case ExtentExpr::Op::Div:
    case ExtentExpr::Op::Mod: {
        std::shared_ptr<const ExtentExpr> lhs;
        std::shared_ptr<const ExtentExpr> rhs;
        if (!decodeExtentExpr(in, lhs, detail) || !decodeExtentExpr(in, rhs, detail)) {
            return false;
        }
        out = ExtentExpr::make(static_cast<ExtentExpr::Op>(op), std::move(lhs), std::move(rhs));
        return true;
    }
    case ExtentExpr::Op::Neg: {
        std::shared_ptr<const ExtentExpr> lhs;
        if (!decodeExtentExpr(in, lhs, detail)) {
            return false;
        }
        out = ExtentExpr::make(ExtentExpr::Op::Neg, std::move(lhs));
        return true;
    }
    case ExtentExpr::Op::Call:
        break;
    }
    detail = "a call extent is not part of the stable description";
    return false;
}

bool decodeExtent(std::string_view &in, ExtentForm &out, std::string &detail) {
    std::uint8_t kind = 0;
    if (!takeByte(in, kind) || kind > static_cast<std::uint8_t>(ExtentForm::Kind::Computed)) {
        detail = "an extent has a kind this description does not know";
        return false;
    }
    switch (static_cast<ExtentForm::Kind>(kind)) {
    case ExtentForm::Kind::Unknown:
        out = ExtentForm::unknown();
        return true;
    case ExtentForm::Kind::Constant: {
        std::int64_t value = 0;
        if (!takeI64(in, value)) {
            detail = "an extent constant runs past the description";
            return false;
        }
        out = ExtentForm::constant(value);
        return true;
    }
    case ExtentForm::Kind::Linear: {
        std::int64_t constant = 0;
        if (!takeI64(in, constant)) {
            detail = "an extent constant runs past the description";
            return false;
        }
        std::uint32_t count = 0;
        if (!takeCount(in, count, detail)) {
            return false;
        }
        std::vector<std::pair<std::string, std::int64_t>> terms;
        terms.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            std::string name;
            std::int64_t coefficient = 0;
            if (!takeText(in, name, detail) || !takeI64(in, coefficient)) {
                detail = "a linear extent is cut short";
                return false;
            }
            terms.emplace_back(std::move(name), coefficient);
        }
        out = ExtentForm::linear(constant, std::move(terms));
        return true;
    }
    case ExtentForm::Kind::Computed: {
        std::shared_ptr<const ExtentExpr> expr;
        if (!decodeExtentExpr(in, expr, detail)) {
            return false;
        }
        out = ExtentForm::computed(std::move(expr));
        return true;
    }
    }
    detail = "an extent has a kind this description does not know";
    return false;
}

bool encodeType(const Type *type, std::string &out, std::string &detail, int depth);

bool encodeResourceBlob(const ResourceSignature &resources, std::string &out, std::string &detail) {
    std::string bytes;
    if (!encodeResourceBytes(resources, bytes, detail)) {
        return false;
    }
    return appendText(out, bytes, detail);
}

bool decodeResourceBlob(std::string_view &in, ResourceSignature &resources, std::string &detail) {
    std::string bytes;
    if (!takeText(in, bytes, detail)) {
        return false;
    }
    return decodeResourceBytes(bytes, resources, detail);
}

// A type a C++ module registered is named by its module and name: its declaration says nothing
// about a module (an enum prototype, a handle class, a module's own type), so the registration is
// the one identity a reader can resolve. Answers false, with `out` unchanged, when the type is not
// one a module registered.
bool encodeNativeType(const Type *type, std::string &out, std::string &detail) {
    std::string module;
    std::string name;
    if (!findNativeTypeName(type, module, name)) {
        return false;
    }
    appendByte(out, static_cast<std::uint8_t>(Tag::Native));
    return appendText(out, module, detail) && appendText(out, name, detail);
}

bool encodeType(const Type *type, std::string &out, std::string &detail, int depth) {
    if (depth > kMaxTypeDepth) {
        detail = "a type nests deeper than a stable type description may carry";
        return false;
    }
    if (type == nullptr) {
        detail = "the type is null";
        return false;
    }
    if (const auto primitive = primitiveTag(type->code())) {
        appendByte(out, static_cast<std::uint8_t>(*primitive));
        return true;
    }
    if (type->code() == TypeCode::TypeVar) {
        const auto *var = static_cast<const TypeVarType *>(type);
        appendByte(out, static_cast<std::uint8_t>(Tag::TypeVar));
        if (!appendText(out, var->name(), detail)) {
            return false;
        }
        appendByte(out, var->binder() ? 1u : 0u);
        return true;
    }
    if (const auto *array = asArrayType(type)) {
        appendByte(out, static_cast<std::uint8_t>(Tag::Array));
        if (!encodeType(array->elemType(), out, detail, depth + 1)) {
            return false;
        }
        appendByte(out, array->anyRank() ? 1u : 0u);
        if (!appendCount(out, array->extents().size(), detail)) {
            return false;
        }
        for (const ExtentForm &extent : array->extents()) {
            if (!encodeExtent(extent, out, detail, depth + 1)) {
                return false;
            }
        }
        return appendText(out, array->packName(), detail);
    }
    if (const auto *tuple =
            type->code() == TypeCode::Tuple ? static_cast<const TupleType *>(type) : nullptr) {
        if (tuple == nullptr) {
            detail = "a tuple type could not be read";
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(Tag::Tuple));

        const bool tagged = tuple->tag() != TupleType::Tag::None;
        // A tagged form is described by its tag and its payload type. `T!` states its error type in
        // the form itself -- `(T, Error)` is what the form is -- so the description writes one type
        // for both forms, and a reader rebuilds `T?` or `T!` from that payload. The form's own
        // member layout is not the description: a fallible tuple holds two members at run time.
        if (tagged && tuple->size() != (tuple->isNullable() ? 1u : 2u)) {
            detail = "a tagged tuple's members are not the payload and error its tag names";
            return false;
        }
        const std::size_t described = tagged ? 1u : tuple->size();
        appendByte(out, static_cast<std::uint8_t>(tuple->tag()));
        if (!appendCount(out, described, detail)) {
            return false;
        }
        for (std::size_t index = 0; index < described; ++index) {
            if (!encodeType(tuple->typeAt(index), out, detail, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (const auto *func = asFunctionType(type)) {
        const bool hasApplication = func->hasNominalApplication();
        const bool hasValues      = hasApplication && !func->nominalValueArguments().empty();
        appendByte(
            out,
            static_cast<std::uint8_t>(
                hasValues ? Tag::FunctionApplicationValues
                          : (hasApplication ? Tag::FunctionApplication : Tag::Function)));
        if (hasApplication) {
            if (!appendText(out, func->nominalTypeFunction(), detail) ||
                !appendCount(out, func->nominalTypeArguments().size(), detail)) {
                return false;
            }
            for (const Type *argument : func->nominalTypeArguments()) {
                if (!encodeType(argument, out, detail, depth + 1)) {
                    return false;
                }
            }
            if (hasValues) {
                const auto &values = func->nominalValueArguments();
                if (!appendCount(out, values.size(), detail)) {
                    return false;
                }
                for (const TypeValue &value : values) {
                    appendByte(out, static_cast<std::uint8_t>(value.kind));
                    switch (value.kind) {
                    case TypeValue::Kind::Int:
                        appendI64(out, value.number);
                        break;
                    case TypeValue::Kind::Bool:
                        appendByte(out, value.truth ? 1u : 0u);
                        break;
                    case TypeValue::Kind::Param:
                        if (!appendText(out, value.parameter, detail)) {
                            return false;
                        }
                        break;
                    case TypeValue::Kind::Static:
                        if (!appendText(out, value.staticKind, detail) ||
                            !appendText(out, value.staticKey, detail) ||
                            !appendText(out, value.staticText, detail)) {
                            return false;
                        }
                        break;
                    }
                }
            }
        }
        if (func->isOpen() || !func->closed()->isInterned()) {
            detail = "an open function type has no stable description";
            return false;
        }
        const bool hasNames = func->hasArgNames();
        appendByte(out, hasNames ? 1u : 0u);
        if (!appendCount(out, func->withTypesCount(), detail) ||
            !appendCount(out, func->normTypesCount(), detail)) {
            return false;
        }
        for (std::size_t index = 0; index < func->withTypesCount(); ++index) {
            std::uint8_t marks = 0;
            if (func->withIsVarAt(index)) {
                marks = static_cast<std::uint8_t>(marks | 0x01u);
            }
            if (func->withIsConstasAt(index)) {
                marks = static_cast<std::uint8_t>(marks | 0x02u);
            }
            if (func->withNeedsCompileTimeAt(index)) {
                marks = static_cast<std::uint8_t>(marks | 0x04u);
            }
            const bool isRest = func->hasWithRest() && index + 1 == func->withTypesCount();
            if (isRest) {
                marks = static_cast<std::uint8_t>(marks | 0x08u);
            }
            appendByte(out, marks);
            if (!encodeType(func->withTypeAt(index), out, detail, depth + 1)) {
                return false;
            }
            if (hasNames && !appendText(out, func->argNameAt(index), detail)) {
                return false;
            }
        }
        for (std::size_t index = 0; index < func->normTypesCount(); ++index) {
            std::uint8_t marks = 0;
            if (func->normIsVarAt(index)) {
                marks = static_cast<std::uint8_t>(marks | 0x01u);
            }
            if (func->normIsConstasAt(index)) {
                marks = static_cast<std::uint8_t>(marks | 0x02u);
            }
            const bool isRest = func->hasRest() && index + 1 == func->normTypesCount();
            if (isRest) {
                marks = static_cast<std::uint8_t>(marks | 0x08u);
            }
            appendByte(out, marks);
            if (!encodeType(func->normTypeAt(index), out, detail, depth + 1)) {
                return false;
            }
            if (hasNames &&
                !appendText(out, func->argNameAt(func->withTypesCount() + index), detail)) {
                return false;
            }
        }
        appendByte(out, func->hasExitType() ? 1u : 0u);
        if (func->hasExitType() && !encodeType(func->exitType(), out, detail, depth + 1)) {
            return false;
        }
        return encodeResourceBlob(func->resources(), out, detail);
    }
    if (const auto *stream = asStreamType(type)) {
        appendByte(out, static_cast<std::uint8_t>(Tag::Stream));
        if (!encodeType(stream->elemType(), out, detail, depth + 1)) {
            return false;
        }
        appendByte(out, stream->hasTerminal() ? 1u : 0u);
        if (stream->hasTerminal() && !encodeType(stream->terminalType(), out, detail, depth + 1)) {
            return false;
        }
        return encodeResourceBlob(stream->resources(), out, detail);
    }
    if (const auto *structType =
            type->code() == TypeCode::Struct ? static_cast<const StructType *>(type) : nullptr) {
        if (structType->named()) {
            const StructDecl *decl = structType->decl();
            if (decl == nullptr || decl->module() == nullptr) {
                if (encodeNativeType(type, out, detail)) {
                    return true;
                }
                detail = "a named struct has no declaration in a module";
                return false;
            }
            if (decl->generic() && structType->typeArgCount() == 0) {
                detail = "a generic struct is named without its type arguments";
                return false;
            }
            // The declaration is named by its module's identity (`moduleIdentityText`, the producer
            // `typeIdentityText` names a declaration's module by) and not by the module's name:
            // two units of one program may share a name, and the reader still has one of them to
            // name by the identity the writer wrote.
            appendByte(out, static_cast<std::uint8_t>(Tag::NamedStruct));
            if (!appendText(out, moduleIdentityText(decl->module()), detail) ||
                !appendText(out, decl->name(), detail) ||
                !appendCount(out, structType->typeArgCount(), detail)) {
                return false;
            }
            for (const Type *arg : structType->typeArgs()) {
                if (!encodeType(arg, out, detail, depth + 1)) {
                    return false;
                }
            }
            return true;
        }
        appendByte(out, static_cast<std::uint8_t>(Tag::AnonymousStruct));
        if (!appendCount(out, structType->size(), detail)) {
            return false;
        }
        for (std::size_t index = 0; index < structType->size(); ++index) {
            const std::string_view name = structType->fieldName(index);
            if (!appendText(out, name, detail) ||
                !encodeType(structType->typeAt(index), out, detail, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (const auto *enumType = asEnumType(type)) {
        const EnumDecl *decl = enumType->decl();
        if (decl == nullptr || decl->module() == nullptr) {
            if (encodeNativeType(type, out, detail)) {
                return true;
            }
            detail = "an enum has no declaration in a module";
            return false;
        }
        if (enumType->prototype() || !enumType->complete() || enumType->pending()) {
            detail = "an enum instance is not complete and concrete";
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(Tag::NamedEnum));
        if (!appendText(out, moduleIdentityText(decl->module()), detail) ||
            !appendText(out, decl->name(), detail) ||
            !appendCount(out, enumType->paramCount(), detail)) {
            return false;
        }
        for (const Type *arg : enumType->paramsSpan()) {
            if (!encodeType(arg, out, detail, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    if (const auto *map = asMapType(type)) {
        appendByte(out, static_cast<std::uint8_t>(Tag::Map));
        return encodeType(map->keyType(), out, detail, depth + 1) &&
               encodeType(map->valueType(), out, detail, depth + 1);
    }
    if (const auto *set = asSetType(type)) {
        appendByte(out, static_cast<std::uint8_t>(Tag::Set));
        return encodeType(set->keyType(), out, detail, depth + 1);
    }
    if (const auto *ref = RefType::as(type)) {
        if (ref->isNamed()) {
            appendByte(out, static_cast<std::uint8_t>(Tag::RefNamed));
            if (!appendText(out, ref->resourceName(), detail)) {
                return false;
            }
            const bool hasContent = ref->contentType() != nullptr;
            appendByte(out, hasContent ? 1u : 0u);
            if (hasContent && !encodeType(ref->contentType(), out, detail, depth + 1)) {
                return false;
            }
            const bool hasOwner = ref->ownerType() != nullptr;
            appendByte(out, hasOwner ? 1u : 0u);
            return !hasOwner || encodeType(ref->ownerType(), out, detail, depth + 1);
        }
        appendByte(out, static_cast<std::uint8_t>(Tag::Ref));
        const bool hasContent = ref->contentType() != nullptr;
        appendByte(out, hasContent ? 1u : 0u);
        return !hasContent || encodeType(ref->contentType(), out, detail, depth + 1);
    }
    if (isBytesType(type)) {
        appendByte(out, static_cast<std::uint8_t>(Tag::Bytes));
        return true;
    }
    if (type->code() == TypeCode::Array || type->code() == TypeCode::Tuple ||
        type->code() == TypeCode::Struct || type->code() == TypeCode::Function ||
        type->code() == TypeCode::Stream) {
        detail = "a composite type did not have the shape its code names";
        return false;
    }
    if (isOtherType(type->code())) {
        const auto *other          = static_cast<const OtherType *>(type);
        const std::string typeName = other->typeName();
        if (const std::optional<StableOtherTypeHooks> hooks = findHooks(typeName);
            hooks.has_value()) {
            appendByte(out, static_cast<std::uint8_t>(Tag::Other));
            if (!appendText(out, typeName, detail)) {
                return false;
            }
            std::string payload;
            if (!hooks->encode(*other, payload, detail)) {
                return false;
            }
            return appendText(out, payload, detail);
        }
        if (encodeNativeType(type, out, detail)) {
            return true;
        }
        detail = std::format("the type '{}' has no stable description registered", typeName);
        return false;
    }
    detail = std::format(
        "the type '{}' (code {}) is not part of the stable description",
        type->toString(),
        static_cast<std::uint32_t>(type->code()));
    return false;
}

bool decodeType(
    std::string_view &in, Type *&type, std::string &detail, const StableTypeContext *context,
    int depth);

bool decodeType(
    std::string_view &in, Type *&type, std::string &detail, const StableTypeContext *context,
    int depth) {
    if (depth > kMaxTypeDepth) {
        detail = "a type nests deeper than a stable type description may carry";
        return false;
    }
    std::uint8_t rawTag = 0;
    if (!takeByte(in, rawTag)) {
        detail = "a type description is empty";
        return false;
    }
    const auto tag = static_cast<Tag>(rawTag);
    if (const auto code = primitiveCode(tag)) {
        type = Type::create(*code);
        if (type == nullptr) {
            detail = "a primitive type could not be made";
            return false;
        }
        return true;
    }
    switch (tag) {
    case Tag::Array: {
        Type *elemType = nullptr;
        if (!decodeType(in, elemType, detail, context, depth + 1)) {
            return false;
        }
        std::uint8_t anyRank = 0;
        if (!takeByte(in, anyRank) || anyRank > 1) {
            detail = "an array's rank flag is not one this description writes";
            return false;
        }
        std::uint32_t count = 0;
        if (!takeCount(in, count, detail)) {
            return false;
        }
        std::vector<ExtentForm> extents;
        extents.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            ExtentForm extent;
            if (!decodeExtent(in, extent, detail)) {
                return false;
            }
            extents.push_back(std::move(extent));
        }
        std::string pack;
        if (!takeText(in, pack, detail)) {
            return false;
        }
        if (anyRank == 0) {
            if (!pack.empty()) {
                detail = "an array with a pack name is not open rank";
                return false;
            }
            type = ArrayType::create(elemType, extents, pack);
        } else if (pack.empty()) {
            type = ArrayType::openRank(elemType, extents);
        } else {
            type = ArrayType::create(elemType, extents, pack);
            if (type != nullptr && !static_cast<const ArrayType *>(type)->anyRank()) {
                detail = "an array with a pack name is not open rank";
                type   = nullptr;
            }
        }
        return type != nullptr;
    }
    case Tag::Tuple: {
        std::uint8_t rawTupleTag = 0;
        if (!takeByte(in, rawTupleTag) ||
            rawTupleTag > static_cast<std::uint8_t>(TupleType::Tag::Fallible)) {
            detail = "a tuple's tag is not one this description writes";
            return false;
        }
        const auto tupleTag = static_cast<TupleType::Tag>(rawTupleTag);
        std::uint32_t count = 0;
        if (!takeCount(in, count, detail)) {
            return false;
        }
        if (tupleTag != TupleType::Tag::None && count != 1) {
            detail = "a tagged tuple does not hold exactly one payload type";
            return false;
        }
        std::vector<Type *> types;
        types.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            Type *element = nullptr;
            if (!decodeType(in, element, detail, context, depth + 1)) {
                return false;
            }
            types.push_back(element);
        }
        switch (tupleTag) {
        case TupleType::Tag::None:
            type = TupleType::create(std::move(types));
            break;
        case TupleType::Tag::Nullable:
            type = TupleType::nullable(types.front());
            break;
        case TupleType::Tag::Fallible:
            type = TupleType::fallible(types.front());
            break;
        }
        return type != nullptr;
    }
    case Tag::Function:
    case Tag::FunctionApplication:
    case Tag::FunctionApplicationValues: {
        std::string nominalName;
        std::vector<Type *> nominalArgs;
        std::vector<TypeValue> nominalValues;
        if (tag != Tag::Function) {
            if (!takeText(in, nominalName, detail)) {
                return false;
            }
            std::uint32_t argumentCount = 0;
            if (!takeCount(in, argumentCount, detail)) {
                return false;
            }
            nominalArgs.reserve(argumentCount);
            for (std::uint32_t index = 0; index < argumentCount; ++index) {
                Type *argument = nullptr;
                if (!decodeType(in, argument, detail, context, depth + 1)) {
                    return false;
                }
                nominalArgs.push_back(argument);
            }
            if (tag == Tag::FunctionApplicationValues) {
                std::uint32_t valueCount = 0;
                if (!takeCount(in, valueCount, detail)) {
                    return false;
                }
                nominalValues.reserve(valueCount);
                for (std::uint32_t index = 0; index < valueCount; ++index) {
                    std::uint8_t kind = 0;
                    if (!takeByte(in, kind) || kind > 3) {
                        detail = "a type function application's value kind is not one this "
                                 "description writes";
                        return false;
                    }
                    TypeValue value;
                    value.kind = static_cast<TypeValue::Kind>(kind);
                    switch (value.kind) {
                    case TypeValue::Kind::Int:
                        if (!takeI64(in, value.number)) {
                            return false;
                        }
                        break;
                    case TypeValue::Kind::Bool: {
                        std::uint8_t truth = 0;
                        if (!takeByte(in, truth) || truth > 1) {
                            return false;
                        }
                        value.truth = truth != 0;
                        break;
                    }
                    case TypeValue::Kind::Param:
                        if (!takeText(in, value.parameter, detail)) {
                            return false;
                        }
                        break;
                    case TypeValue::Kind::Static:
                        if (!takeText(in, value.staticKind, detail) ||
                            !takeText(in, value.staticKey, detail) ||
                            !takeText(in, value.staticText, detail)) {
                            return false;
                        }
                        break;
                    }
                    nominalValues.push_back(std::move(value));
                }
            }
        }
        std::uint8_t hasNames = 0;
        if (!takeByte(in, hasNames) || hasNames > 1) {
            detail = "a function type's name flag is not one this description writes";
            return false;
        }
        std::uint32_t withCount = 0;
        std::uint32_t normCount = 0;
        if (!takeCount(in, withCount, detail) || !takeCount(in, normCount, detail)) {
            return false;
        }
        FunctionTypeFactory factory;
        factory.setHasCompileInfo(hasNames != 0);
        for (std::uint32_t index = 0; index < withCount; ++index) {
            std::uint8_t marks = 0;
            if (!takeByte(in, marks) || (marks & ~0x0Fu) != 0) {
                detail = "a with parameter's marks are not ones this description writes";
                return false;
            }
            Type *paramType = nullptr;
            if (!decodeType(in, paramType, detail, context, depth + 1)) {
                return false;
            }
            std::string name;
            if (hasNames && !takeText(in, name, detail)) {
                return false;
            }
            const bool isVar     = (marks & 0x01u) != 0;
            const bool isConstas = (marks & 0x02u) != 0;
            const bool records   = (marks & 0x04u) != 0;
            const bool isRest    = (marks & 0x08u) != 0;
            if (isRest && index + 1 != withCount) {
                detail = "a with rest parameter is not the last with parameter";
                return false;
            }
            if (isRest && (isConstas || records || isVar)) {
                detail = "a with rest parameter carries marks a rest parameter cannot have";
                return false;
            }
            if (isConstas && records) {
                detail = "a with parameter is both constas and compile-time recorded";
                return false;
            }
            if (isRest) {
                factory.addWithRest(name, paramType);
            } else if (isConstas) {
                factory.addWithConstasArg(name, paramType);
            } else {
                factory.addWithArg(name, paramType, isVar, records);
            }
        }
        for (std::uint32_t index = 0; index < normCount; ++index) {
            std::uint8_t marks = 0;
            if (!takeByte(in, marks) || (marks & ~0x0Fu) != 0 || (marks & 0x04u) != 0) {
                detail = "a parameter's marks are not ones this description writes";
                return false;
            }
            Type *paramType = nullptr;
            if (!decodeType(in, paramType, detail, context, depth + 1)) {
                return false;
            }
            std::string name;
            if (hasNames && !takeText(in, name, detail)) {
                return false;
            }
            const bool isVar     = (marks & 0x01u) != 0;
            const bool isConstas = (marks & 0x02u) != 0;
            const bool isRest    = (marks & 0x08u) != 0;
            if (isRest && index + 1 != normCount) {
                detail = "a rest parameter is not the last ordinary parameter";
                return false;
            }
            if (isRest && (isConstas || isVar)) {
                detail = "a rest parameter carries marks a rest parameter cannot have";
                return false;
            }
            if (isRest) {
                factory.addRestArg(name, paramType);
            } else if (isConstas) {
                factory.addConstasArg(name, paramType);
            } else {
                factory.addNormArg(name, paramType, isVar);
            }
        }
        std::uint8_t hasExit = 0;
        if (!takeByte(in, hasExit) || hasExit > 1) {
            detail = "a function type's exit flag is not one this description writes";
            return false;
        }
        if (hasExit) {
            Type *exitType = nullptr;
            if (!decodeType(in, exitType, detail, context, depth + 1)) {
                return false;
            }
            factory.setExitType(exitType);
        }
        ResourceSignature resources;
        if (!decodeResourceBlob(in, resources, detail)) {
            return false;
        }
        factory.setResources(resources);
        type = factory.build();
        if (type != nullptr && tag != Tag::Function) {
            type = static_cast<FunctionType *>(type)->withNominalApplication(
                nominalName,
                nominalArgs,
                nominalValues);
        }
        return type != nullptr;
    }
    case Tag::Stream: {
        Type *elemType = nullptr;
        if (!decodeType(in, elemType, detail, context, depth + 1)) {
            return false;
        }
        std::uint8_t hasTerminal = 0;
        if (!takeByte(in, hasTerminal) || hasTerminal > 1) {
            detail = "a stream's terminal flag is not one this description writes";
            return false;
        }
        Type *terminal = nullptr;
        if (hasTerminal && !decodeType(in, terminal, detail, context, depth + 1)) {
            return false;
        }
        ResourceSignature resources;
        if (!decodeResourceBlob(in, resources, detail)) {
            return false;
        }
        type = StreamType::create(elemType, resources, terminal);
        return type != nullptr;
    }
    case Tag::NamedStruct:
    case Tag::NamedEnum: {
        std::string moduleIdentity;
        std::string name;
        if (!takeText(in, moduleIdentity, detail) || !takeText(in, name, detail)) {
            return false;
        }
        std::uint32_t count = 0;
        if (!takeCount(in, count, detail)) {
            return false;
        }
        std::vector<Type *> args;
        args.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            Type *arg = nullptr;
            if (!decodeType(in, arg, detail, context, depth + 1)) {
                return false;
            }
            args.push_back(arg);
        }
        if (context == nullptr || !context->named) {
            detail = std::format(
                "the named type '{}::{}' needs a declaration table to be read",
                moduleIdentity,
                name);
            return false;
        }
        std::string why;
        type = context->named(tag == Tag::NamedEnum, moduleIdentity, name, args, why);
        if (type == nullptr) {
            detail = why.empty() ? std::format(
                                       "the named type '{}::{}' is not declared in this program",
                                       moduleIdentity,
                                       name)
                                 : why;
            return false;
        }
        const bool isEnum = tag == Tag::NamedEnum;
        if (isEnum ? asEnumType(type) == nullptr
                   : (type->code() != TypeCode::Struct ||
                      static_cast<const StructType *>(type)->decl() == nullptr)) {
            detail = std::format(
                "the declaration table answered '{}::{}' with a different kind of type",
                moduleIdentity,
                name);
            return false;
        }
        return true;
    }
    case Tag::AnonymousStruct: {
        std::uint32_t count = 0;
        if (!takeCount(in, count, detail)) {
            return false;
        }
        StructTypeFactory factory;
        for (std::uint32_t index = 0; index < count; ++index) {
            std::string name;
            Type *fieldType = nullptr;
            if (!takeText(in, name, detail) ||
                !decodeType(in, fieldType, detail, context, depth + 1)) {
                return false;
            }
            if (!factory.add(name, fieldType)) {
                detail = std::format("an anonymous struct writes the field '{}' twice", name);
                return false;
            }
        }
        type = factory.build();
        return type != nullptr;
    }
    case Tag::Map: {
        Type *keyType   = nullptr;
        Type *valueType = nullptr;
        if (!decodeType(in, keyType, detail, context, depth + 1) ||
            !decodeType(in, valueType, detail, context, depth + 1)) {
            return false;
        }
        type = MapType::get(keyType, valueType);
        return type != nullptr;
    }
    case Tag::Set: {
        Type *elemType = nullptr;
        if (!decodeType(in, elemType, detail, context, depth + 1)) {
            return false;
        }
        type = SetType::get(elemType);
        return type != nullptr;
    }
    case Tag::Ref: {
        std::uint8_t hasContent = 0;
        if (!takeByte(in, hasContent) || hasContent > 1) {
            detail = "a reference's content flag is not one this description writes";
            return false;
        }
        Type *content = nullptr;
        if (hasContent && !decodeType(in, content, detail, context, depth + 1)) {
            return false;
        }
        type = hasContent ? static_cast<Type *>(RefType::of(content)) : RefType::get();
        return type != nullptr;
    }
    case Tag::RefNamed: {
        std::string name;
        if (!takeText(in, name, detail)) {
            return false;
        }
        std::uint8_t hasContent = 0;
        if (!takeByte(in, hasContent) || hasContent > 1) {
            detail = "a reference's content flag is not one this description writes";
            return false;
        }
        Type *content = nullptr;
        if (hasContent && !decodeType(in, content, detail, context, depth + 1)) {
            return false;
        }
        std::uint8_t hasOwner = 0;
        if (!takeByte(in, hasOwner) || hasOwner > 1) {
            detail = "a reference's owner flag is not one this description writes";
            return false;
        }
        Type *owner = nullptr;
        if (hasOwner && !decodeType(in, owner, detail, context, depth + 1)) {
            return false;
        }
        type = RefType::named(name, content, owner);
        return type != nullptr;
    }
    case Tag::Bytes:
        type = BytesType::get();
        return type != nullptr;
    case Tag::Other: {
        std::string typeName;
        if (!takeText(in, typeName, detail)) {
            return false;
        }
        std::string payload;
        if (!takeText(in, payload, detail)) {
            return false;
        }
        const std::optional<StableOtherTypeHooks> hooks = findHooks(typeName);
        if (!hooks.has_value()) {
            detail = std::format("the type '{}' has no stable description registered", typeName);
            return false;
        }
        std::string_view payloadIn = payload;
        type                       = hooks->decode(payloadIn, context, detail);
        if (type == nullptr) {
            return false;
        }
        if (!payloadIn.empty()) {
            detail =
                std::format("the description of '{}' has bytes after its last field", typeName);
            return false;
        }
        return true;
    }
    case Tag::Native: {
        std::string module;
        std::string name;
        if (!takeText(in, module, detail) || !takeText(in, name, detail)) {
            return false;
        }
        type = findNativeType(module, name);
        if (type == nullptr) {
            detail = std::format(
                "the native type '{}::{}' is not registered in this program",
                module,
                name);
            return false;
        }
        return true;
    }
    case Tag::TypeVar: {
        std::string name;
        std::uint8_t binder = 0;
        if (!takeText(in, name, detail) || !takeByte(in, binder) || binder > 1) {
            return false;
        }
        type = TypeVarType::create(name, binder != 0);
        if (type == nullptr) {
            detail = "a type variable could not be made";
            return false;
        }
        return true;
    }
    default:
        break;
    }
    detail = std::format(
        "a type description has the tag {} this build does not know",
        static_cast<std::uint32_t>(rawTag));
    return false;
}

// The hook table is one process-wide registry: a module registers its type's hooks when the type
// is first made, and any reader can be asked for a description after that.
std::mutex &hooksMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<std::string, StableOtherTypeHooks> &hooksTable() {
    static std::unordered_map<std::string, StableOtherTypeHooks> table;
    return table;
}

std::optional<StableOtherTypeHooks> findHooks(const std::string &typeName) {
    std::lock_guard<std::mutex> lock(hooksMutex());
    const auto found = hooksTable().find(typeName);
    if (found == hooksTable().end()) {
        return std::nullopt;
    }
    return found->second;
}

} // namespace

StableOtherTypeHooks::StableOtherTypeHooks(Encode encode, Decode decode)
    : encode(std::move(encode)), decode(std::move(decode)) {
    GUARD(
        this->encode != nullptr && this->decode != nullptr,
        "a registered type gives both the writer and the reader of its stable description");
}

void registerStableOtherType(std::string_view typeName, StableOtherTypeHooks hooks) {
    std::lock_guard<std::mutex> lock(hooksMutex());
    hooksTable().insert_or_assign(std::string(typeName), std::move(hooks));
}

bool encodeStableResources(
    const ResourceSignature &resources, std::string &bytes, std::string &detail) {
    return encodeResourceBytes(resources, bytes, detail);
}

bool decodeStableResources(
    std::string_view bytes, ResourceSignature &resources, std::string &detail) {
    return decodeResourceBytes(bytes, resources, detail);
}

bool encodeStableType(const Type *type, std::string &out, std::string &detail) {
    return encodeType(type, out, detail, 0);
}

bool decodeStableType(
    std::string_view bytes, Type *&type, std::string &detail, const StableTypeContext *context) {
    type                = nullptr;
    std::string_view in = bytes;
    if (!decodeType(in, type, detail, context, 0)) {
        type = nullptr;
        return false;
    }
    if (!in.empty()) {
        detail = "the type description has bytes after its last field";
        type   = nullptr;
        return false;
    }
    return true;
}

bool internStableType(
    std::string_view bytes, TypeId &id, std::string &detail, const StableTypeContext *context) {
    id         = kNoTypeId;
    Type *type = nullptr;
    std::string why;
    if (!decodeStableType(bytes, type, why, context)) {
        detail = why;
        return false;
    }
    if (type == nullptr || !TypeTable::instance().holds(type->typeId())) {
        detail = "the described type was not interned in this process's type table";
        return false;
    }
    id = type->typeId();
    return true;
}

bool StableTypeTableWriter::indexOf(TypeId id, std::uint32_t &index, std::string &detail) {
    if (id == kNoTypeId) {
        index = 0;
        return true;
    }
    TypeTable &table = TypeTable::instance();
    if (!table.holds(id)) {
        detail = std::format("the type id {} is not in this process's type table", id);
        return false;
    }
    const auto known = byId_.find(id);
    if (known != byId_.end()) {
        index = known->second;
        return true;
    }
    const Type *type = table.get(id);
    std::string bytes;
    std::string why;
    if (!encodeStableType(type, bytes, why)) {
        detail = std::format(
            "the type '{}' has no stable description: {}",
            type != nullptr ? type->toString() : std::string("<null>"),
            why);
        return false;
    }
    // An entry an adopted table already holds is reused by the description it holds, so a type
    // keeps the index the rows that named it already state.
    for (std::size_t at = 0; at < entries_.size(); ++at) {
        if (entries_[at] == bytes) {
            const std::uint32_t known = static_cast<std::uint32_t>(at + 1);
            byId_.emplace(id, known);
            index = known;
            return true;
        }
    }
    if (entries_.size() >= kResourceCountCeiling) {
        detail = "a unit body names more types than its table counts";
        return false;
    }
    const std::uint32_t next = static_cast<std::uint32_t>(entries_.size() + 1);
    entries_.push_back(std::move(bytes));
    byId_.emplace(id, next);
    index = next;
    return true;
}

void StableTypeTableWriter::adopt(std::vector<std::string> entries) {
    entries_ = std::move(entries);
    byId_.clear();
}

void StableTypeTableWriter::clear() {
    entries_.clear();
    byId_.clear();
}

} // namespace camel::core::type