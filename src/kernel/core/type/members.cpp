// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/members.h"
#include "camel/core/resource_semantics.h"

#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/text.h"

#include <unordered_set>
#include <vector>

namespace camel::core::type {

void forEachTypeMember(const Type *type, const std::function<void(const Type *)> &visit) {
    if (type == nullptr) {
        return;
    }
    if (type->code() == TypeCode::Array) {
        if (const auto *array = static_cast<const ArrayType *>(type);
            array->elemType() != nullptr) {
            visit(array->elemType());
        }
        return;
    }
    if (type->code() == TypeCode::Tuple) {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (tuple->typeAt(i) != nullptr) {
                visit(tuple->typeAt(i));
            }
        }
        return;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *structure = static_cast<const StructType *>(type);
        for (Type *field : structure->types()) {
            if (field != nullptr) {
                visit(field);
            }
        }
        for (Type *arg : structure->typeArgs()) {
            if (arg != nullptr) {
                visit(arg);
            }
        }
        return;
    }
    if (type->code() == TypeCode::Function) {
        const auto *function = static_cast<const FunctionType *>(type);
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            if (function->withTypeAt(i) != nullptr) {
                visit(function->withTypeAt(i));
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            if (function->normTypeAt(i) != nullptr) {
                visit(function->normTypeAt(i));
            }
        }
        if (function->hasExitType() && function->exitType() != nullptr) {
            visit(function->exitType());
        }
        return;
    }
    if (type->code() == TypeCode::Stream) {
        const auto *stream = static_cast<const StreamType *>(type);
        if (stream->elemType() != nullptr) {
            visit(stream->elemType());
        }
        if (stream->terminalType() != nullptr) {
            visit(stream->terminalType());
        }
        return;
    }
    if (type->code() == TypeCode::Ref) {
        const auto *ref = static_cast<const RefType *>(type);
        if (ref->contentType() != nullptr) {
            visit(ref->contentType());
        }
        return;
    }
    if (type->code() == EnumType::typeCode()) {
        const auto *enumeration = asEnumType(type);
        if (enumeration != nullptr) {
            if (enumeration->complete() && !enumeration->pending()) {
                for (const EnumVariant &variant : enumeration->variants()) {
                    for (Type *fieldType : variant.fieldTypes) {
                        if (fieldType != nullptr) {
                            visit(fieldType);
                        }
                    }
                }
            }
            for (Type *arg : enumeration->paramsSpan()) {
                if (arg != nullptr) {
                    visit(arg);
                }
            }
        }
        return;
    }
    if (hasFlag(static_cast<uint32_t>(type->code()), TypeFlag::OtherType)) {
        const auto *other = static_cast<const OtherType *>(type);
        for (Type *arg : other->paramsSpan()) {
            if (arg != nullptr) {
                visit(arg);
            }
        }
    }
}

namespace {

/// Where a position's fill reads its clause from: the actual value a call passes, or the host's
/// global signature. One source travels through the whole walk; what a position's kind reads from
/// it is decided at the position, never by a separate switch per reader.
struct FillSource {
    enum class Kind : uint8_t { Value, Global };

    Kind kind                            = Kind::Value;
    const Type *value                    = nullptr;
    const sem::ResourceSignature *global = nullptr;

    static FillSource ofValue(const Type *actual) {
        FillSource source;
        source.kind  = Kind::Value;
        source.value = actual;
        return source;
    }

    static FillSource ofGlobal(const sem::ResourceSignature &signature) {
        FillSource source;
        source.kind   = Kind::Global;
        source.global = &signature;
        return source;
    }

    bool isGlobal() const { return kind == Kind::Global; }
};

/// What a member position reads under: the same source when it is global (the host fills every
/// position the walk reaches), and a value source carrying the actual member `theirs` otherwise.
/// A value source with no member there fills nothing at that position.
FillSource memberSource(const FillSource &source, const Type *theirs) {
    return source.isGlobal() ? source : FillSource::ofValue(theirs);
}

/// Whether a position's source says anything at all: a global signature always does, a value
/// source only when the actual value has a member at the position.
bool hasSource(const FillSource &source) { return source.isGlobal() || source.value != nullptr; }

/// The clause a position takes. A position that writes no clause takes the actual value's
/// clause; one that writes `uses S` takes the union of S and the actual clause; a `pure` position
/// keeps its promise and takes nothing. The actual clause has to be concrete itself: what is not
/// determined is not filled. The host's global signature replaces an open clause and leaves every
/// written clause as it is.
sem::ResourceSignature fillClause(
    const sem::ResourceSignature &declared, const sem::ResourceSignature *actual,
    const FillSource &source) {
    if (source.isGlobal()) {
        return declared.mode == sem::ResourceSignature::Mode::Generic ? *source.global : declared;
    }
    if (actual == nullptr || actual->mode != sem::ResourceSignature::Mode::Concrete) {
        return declared;
    }
    if (declared.mode == sem::ResourceSignature::Mode::Generic) {
        return *actual;
    }
    if (!declared.pure()) {
        return sem::both(declared, *actual);
    }
    return declared;
}

/// The positions a fill is inside, so a type that reaches itself (a named struct holding an array
/// of itself) is visited once per path and the walk terminates. A pair that is already active is
/// read as it stands: the value source keeps the actual type there, the global source keeps the
/// pattern (what the cycle re-enters is the position it started at).
struct Filling {
    struct Entry {
        const Type *pattern;
        const Type *value;
        const sem::ResourceSignature *global;
    };
    std::vector<Entry> active;

    bool entered(const Type *pattern, const FillSource &source) {
        if (!hasSource(source)) {
            return false;
        }
        for (const Entry &entry : active) {
            if (entry.pattern == pattern && entry.value == source.value &&
                entry.global == source.global) {
                return false;
            }
        }
        return true;
    }
};

Type *fillType(Filling &state, Type *pattern, const FillSource &source);

/// A function type's own clause, its `with` and ordinary parameters and its exit. The parameters
/// and the exit are positions of the same walk: a host fills the callback inside the callback it
/// passes, and a callback entering the position fills its parameters from the value the call
/// gives it. Counts that differ leave a position with no actual member to read.
Type *fillFunction(
    Filling &state, FunctionType *pattern, const FunctionType *actual, const FillSource &source) {
    FunctionType *result = pattern;
    const sem::ResourceSignature declared = pattern->resources();
    const sem::ResourceSignature filled =
        fillClause(declared, actual != nullptr ? &actual->resources() : nullptr, source);
    if (!(filled == declared)) {
        result = result->withResources(filled);
    }
    const bool countsMatch = actual != nullptr &&
                             pattern->withTypesCount() == actual->withTypesCount() &&
                             pattern->normTypesCount() == actual->normTypesCount();
    for (size_t i = 0; i < pattern->withTypesCount(); ++i) {
        const Type *theirs = countsMatch ? actual->withTypeAt(i) : nullptr;
        Type *member       = fillType(state, pattern->withTypeAt(i), memberSource(source, theirs));
        if (member != pattern->withTypeAt(i)) {
            result = result->withWithTypeAt(i, member);
        }
    }
    for (size_t i = 0; i < pattern->normTypesCount(); ++i) {
        const Type *theirs = countsMatch ? actual->normTypeAt(i) : nullptr;
        Type *member       = fillType(state, pattern->normTypeAt(i), memberSource(source, theirs));
        if (member != pattern->normTypeAt(i)) {
            result = result->withNormTypeAt(i, member);
        }
    }
    if (pattern->hasExitType()) {
        const Type *theirs = countsMatch && actual->hasExitType() ? actual->exitType() : nullptr;
        Type *exit         = fillType(state, pattern->exitType(), memberSource(source, theirs));
        if (exit != pattern->exitType()) {
            result = result->withExitType(exit);
        }
    }
    return result;
}

/// `pattern` with every open clause its source says filled in. One walk reads the positions a
/// resource clause can sit at, in the order `forEachTypeMember` lists the members (a function's
/// own clause first, then the members): an array's element, a tuple's fields, a nullable or
/// fallible payload, a struct's fields and type arguments, a function's parameters and exit, a
/// stream's element and terminal, an enum's variant fields and type arguments, and the arguments
/// of the other parameterised types. The two fills and `isOpenResource` all go through this walk,
/// so the predicate and both fills read one set of positions.
///
/// A reference's content and a cell's content are not among them and the walk stops there, as a
/// leaf: a cell is a box that can be rewritten after the first write, so what its content's
/// function types say is not trusted, and a reference's content is that same box, rewritten
/// through it.
Type *fillType(Filling &state, Type *pattern, const FillSource &source) {
    if (pattern == nullptr || !hasSource(source)) {
        return pattern;
    }
    if (!state.entered(pattern, source)) {
        return source.isGlobal() ? pattern : const_cast<Type *>(source.value);
    }
    state.active.push_back({pattern, source.value, source.global});

    Type *result = pattern;
    if (pattern->code() == TypeCode::Function) {
        const auto *actualFunction = !source.isGlobal() && source.value != nullptr &&
                                             source.value->code() == TypeCode::Function
                                         ? static_cast<const FunctionType *>(source.value)
                                         : nullptr;
        result = fillFunction(state, static_cast<FunctionType *>(pattern), actualFunction, source);
    } else if (pattern->code() == TypeCode::Stream) {
        auto *stream                           = static_cast<StreamType *>(pattern);
        const auto *actualStream               = !source.isGlobal() && source.value != nullptr &&
                                                         source.value->code() == TypeCode::Stream
                                                     ? static_cast<const StreamType *>(source.value)
                                                     : nullptr;
        const sem::ResourceSignature resources = fillClause(
            stream->resources(),
            actualStream != nullptr ? &actualStream->resources() : nullptr,
            source);
        Type *elem = fillType(
            state,
            stream->elemType(),
            memberSource(source, actualStream != nullptr ? actualStream->elemType() : nullptr));
        Type *terminal =
            stream->terminalType() != nullptr
                ? fillType(
                      state,
                      stream->terminalType(),
                      memberSource(
                          source,
                          actualStream != nullptr ? actualStream->terminalType() : nullptr))
                : nullptr;
        if (resources == stream->resources() && elem == stream->elemType() &&
            terminal == stream->terminalType()) {
            result = pattern;
        } else {
            result = StreamType::create(elem, resources, terminal);
        }
    } else if (pattern->code() == TypeCode::Struct) {
        auto *structure          = static_cast<StructType *>(pattern);
        const auto *actualStruct = !source.isGlobal() && source.value != nullptr &&
                                           source.value->code() == TypeCode::Struct
                                       ? static_cast<const StructType *>(source.value)
                                       : nullptr;
        // A named struct reads its type arguments from the actual only when both are instances of
        // the same declaration; the host's global signature has no instance to read them from, so
        // it fills every argument it reaches.
        const bool sameDeclaration = structure->named() && actualStruct != nullptr &&
                                     actualStruct->named() &&
                                     structure->decl() == actualStruct->decl() &&
                                     structure->typeArgCount() == actualStruct->typeArgCount();
        bool changedArgs           = false;
        std::vector<Type *> args;
        args.reserve(structure->typeArgCount());
        for (size_t i = 0; i < structure->typeArgCount(); ++i) {
            const Type *theirs = sameDeclaration ? actualStruct->typeArgAt(i) : nullptr;
            Type *filled = fillType(state, structure->typeArgAt(i), memberSource(source, theirs));
            args.push_back(filled);
            changedArgs = changedArgs || filled != structure->typeArgAt(i);
        }
        if (changedArgs) {
            result = StructType::get(structure->decl(), args);
        }
        auto *fieldOwner = result == pattern ? structure : static_cast<StructType *>(result);
        bool changed     = false;
        std::vector<Type *> fields;
        fields.reserve(structure->size());
        for (size_t i = 0; i < structure->size(); ++i) {
            Type *field             = structure->typeAt(i);
            const Type *actualField = nullptr;
            if (actualStruct != nullptr) {
                if (structure->named() && actualStruct->named()) {
                    if (const auto index = actualStruct->findField(structure->fieldName(i))) {
                        actualField = actualStruct->typeAt(*index);
                    }
                } else if (
                    i < actualStruct->size() &&
                    actualStruct->fieldName(i) == structure->fieldName(i)) {
                    actualField = actualStruct->typeAt(i);
                }
            }
            Type *filled = fillType(state, field, memberSource(source, actualField));
            fields.push_back(filled);
            changed = changed || filled != field;
        }
        if (changed) {
            result = fieldOwner->withFieldTypes(fields);
        }
    } else if (pattern->code() == TypeCode::Array) {
        auto *array = static_cast<ArrayType *>(pattern);
        const auto *actualArray =
            !source.isGlobal() && source.value != nullptr && source.value->code() == TypeCode::Array
                ? static_cast<const ArrayType *>(source.value)
                : nullptr;
        Type *elem = fillType(
            state,
            array->elemType(),
            memberSource(source, actualArray != nullptr ? actualArray->elemType() : nullptr));
        if (elem != array->elemType()) {
            result = array->withElementType(elem);
        }
    } else if (pattern->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(pattern);
        if (tuple->isCell()) {
            // A cell's content is a box rewritten through the variable that names it: the type
            // says nothing about what the next write stores, so the walk stops at the cell and
            // does not enter its content.
            result = pattern;
        } else if (tuple->isTagged()) {
            const auto *actualTuple = !source.isGlobal() && source.value != nullptr &&
                                              source.value->code() == TypeCode::Tuple
                                          ? static_cast<const TupleType *>(source.value)
                                          : nullptr;
            // A nullable or fallible position can be read from the value it wraps: a plain
            // callback entering `T?` is the payload of that position, so its resources fill it.
            const Type *actualPayload = actualTuple != nullptr && actualTuple->isTagged()
                                            ? actualTuple->payloadType()
                                            : (source.isGlobal() ? nullptr : source.value);
            Type *payload =
                fillType(state, tuple->payloadType(), memberSource(source, actualPayload));
            if (payload != tuple->payloadType()) {
                result = tuple->isNullable() ? TupleType::nullable(payload)
                                             : TupleType::fallible(payload);
            }
        } else {
            const auto *actualTuple = !source.isGlobal() && source.value != nullptr &&
                                              source.value->code() == TypeCode::Tuple
                                          ? static_cast<const TupleType *>(source.value)
                                          : nullptr;
            const bool sameTuple = actualTuple != nullptr && !actualTuple->isCell() &&
                                   !actualTuple->isTagged() && tuple->size() == actualTuple->size();
            bool changed = false;
            std::vector<Type *> members;
            members.reserve(tuple->size());
            for (size_t i = 0; i < tuple->size(); ++i) {
                const Type *theirs = sameTuple ? actualTuple->typeAt(i) : nullptr;
                Type *filled = fillType(state, tuple->typeAt(i), memberSource(source, theirs));
                members.push_back(filled);
                changed = changed || filled != tuple->typeAt(i);
            }
            if (changed) {
                result = TupleType::create(members);
            }
        }
    } else if (RefType::is(pattern)) {
        // A reference's content is the box rewritten through the reference: the walk stops here
        // and treats the reference as a leaf.
        result = pattern;
    } else if (pattern->code() == EnumType::typeCode()) {
        auto *enumeration = asEnumType(pattern);
        if (enumeration != nullptr) {
            const auto *actualEnum = !source.isGlobal() && source.value != nullptr &&
                                             source.value->code() == EnumType::typeCode()
                                         ? asEnumType(source.value)
                                         : nullptr;
            const bool sameEnum    = actualEnum != nullptr &&
                                     enumeration->decl() == actualEnum->decl() &&
                                     enumeration->paramCount() == actualEnum->paramCount();
            bool changedArgs = false;
            std::vector<Type *> args;
            args.reserve(enumeration->paramCount());
            for (size_t i = 0; i < enumeration->paramCount(); ++i) {
                const Type *theirs = sameEnum ? actualEnum->paramsSpan()[i] : nullptr;
                Type *filled =
                    fillType(state, enumeration->paramsSpan()[i], memberSource(source, theirs));
                args.push_back(filled);
                changedArgs = changedArgs || filled != enumeration->paramsSpan()[i];
            }
            if (changedArgs) {
                result = EnumType::get(enumeration->decl(), args);
            }
            auto *fieldOwner = result == pattern ? enumeration : asEnumType(result);
            if (fieldOwner != nullptr && fieldOwner->complete() && !fieldOwner->pending()) {
                bool changed = false;
                std::vector<std::vector<Type *>> variants;
                variants.reserve(fieldOwner->variantCount());
                for (size_t tag = 0; tag < fieldOwner->variantCount(); ++tag) {
                    const EnumVariant &mine   = fieldOwner->variant(tag);
                    const bool hasTheirs      = sameEnum && actualEnum->complete() &&
                                                !actualEnum->pending() &&
                                                tag < actualEnum->variantCount();
                    const EnumVariant *theirs = hasTheirs ? &actualEnum->variant(tag) : nullptr;
                    std::vector<Type *> fields;
                    fields.reserve(mine.fieldTypes.size());
                    for (size_t i = 0; i < mine.fieldTypes.size(); ++i) {
                        const Type *actualField = theirs != nullptr && i < theirs->fieldTypes.size()
                                                      ? theirs->fieldTypes[i]
                                                      : nullptr;
                        Type *filled =
                            fillType(state, mine.fieldTypes[i], memberSource(source, actualField));
                        fields.push_back(filled);
                        changed = changed || filled != mine.fieldTypes[i];
                    }
                    variants.push_back(std::move(fields));
                }
                if (changed) {
                    result = fieldOwner->withVariantFieldTypes(variants);
                }
            }
        }
    } else if (hasFlag(static_cast<uint32_t>(pattern->code()), TypeFlag::OtherType)) {
        auto *other = static_cast<OtherType *>(const_cast<Type *>(pattern));
        const auto *actualOther =
            !source.isGlobal() && source.value != nullptr && source.value->code() == pattern->code()
                ? static_cast<const OtherType *>(source.value)
                : nullptr;
        bool changed = false;
        std::vector<Type *> params;
        params.reserve(other->paramCount());
        for (size_t i = 0; i < other->paramCount(); ++i) {
            const Type *theirs = actualOther != nullptr && i < actualOther->paramCount()
                                     ? actualOther->paramsSpan()[i]
                                     : nullptr;
            Type *filled = fillType(state, other->paramsSpan()[i], memberSource(source, theirs));
            params.push_back(filled);
            changed = changed || filled != other->paramsSpan()[i];
        }
        if (changed) {
            result = other->cloneWithParams(params);
        }
    }
    state.active.pop_back();
    return result;
}

} // namespace

bool isOpenResource(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    // The same walk the two fills take: a position is open exactly when filling it with a
    // concrete signature changes it. The signature only has to be concrete; which resources it
    // names does not enter the answer, so the predicate and both fills read one set of positions
    // (a reference's content and a cell's content are not among them; see `fillType`).
    sem::ResourceSignature concrete;
    concrete.mode = sem::ResourceSignature::Mode::Concrete;
    Filling state;
    return fillType(state, const_cast<Type *>(type), FillSource::ofGlobal(concrete)) != type;
}

bool hasOpenResourceParameter(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (isOpenResource(function->withTypeAt(i))) {
            return true;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (isOpenResource(function->normTypeAt(i))) {
            return true;
        }
    }
    return false;
}

namespace {

bool hasOpenFunctionVisiting(const Type *type, std::unordered_set<const Type *> &visited) {
    if (type == nullptr || visited.contains(type)) {
        return false;
    }
    if (type->code() == TypeCode::Function) {
        const sem::ResourceSignature &signature =
            static_cast<const FunctionType *>(type)->resources();
        // A callback whose clause uses its own parameter or a captured value, names classes
        // without a resource, or reaches outside the program without naming what it reaches does
        // not have a resource set the caller can name. An open signature is the same. A callback
        // whose only resources are named ambient ones (a named ambient resource carries `external`
        // in its signature) has a set that can be named.
        if (signature.mode != sem::ResourceSignature::Mode::Concrete || !signature.params.empty() ||
            !signature.captures.empty() || !signature.anyOf.empty() ||
            !signature.typeUses.empty() || (signature.external && signature.ambient.empty())) {
            return true;
        }
    }
    visited.insert(type);
    bool open = false;
    forEachTypeMember(type, [&](const Type *member) {
        if (!open && hasOpenFunctionVisiting(member, visited)) {
            open = true;
        }
    });
    return open;
}

} // namespace

bool hasOpenFunctionParameter(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    std::unordered_set<const Type *> visited;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (hasOpenFunctionVisiting(function->withTypeAt(i), visited)) {
            return true;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (hasOpenFunctionVisiting(function->normTypeAt(i), visited)) {
            return true;
        }
    }
    return false;
}

Type *fillOpenResources(Type *pattern, const Type *actual) {
    if (pattern == nullptr || actual == nullptr) {
        return pattern;
    }
    Filling state;
    return fillType(state, pattern, FillSource::ofValue(actual));
}

FunctionType *fillOpenResourceParameters(FunctionType *pattern, const FunctionType *expected) {
    if (pattern == nullptr || expected == nullptr) {
        return pattern;
    }
    FunctionType *result = pattern;
    if (pattern->withTypesCount() == expected->withTypesCount()) {
        for (size_t i = 0; i < pattern->withTypesCount(); ++i) {
            Type *filled = fillOpenResources(pattern->withTypeAt(i), expected->withTypeAt(i));
            if (filled != pattern->withTypeAt(i)) {
                result = result->withWithTypeAt(i, filled);
            }
        }
    }
    if (pattern->normTypesCount() == expected->normTypesCount()) {
        for (size_t i = 0; i < pattern->normTypesCount(); ++i) {
            Type *filled = fillOpenResources(pattern->normTypeAt(i), expected->normTypeAt(i));
            if (filled != pattern->normTypeAt(i)) {
                result = result->withNormTypeAt(i, filled);
            }
        }
    }
    if (pattern->hasExitType() && expected->hasExitType()) {
        Type *filled = fillOpenResources(pattern->exitType(), expected->exitType());
        if (filled != pattern->exitType()) {
            result = result->withExitType(filled);
        }
    }
    return result;
}

Type *fillOpenResourcesWith(Type *pattern, const sem::ResourceSignature &global) {
    if (pattern == nullptr) {
        return nullptr;
    }
    Filling state;
    return fillType(state, pattern, FillSource::ofGlobal(global));
}

namespace {

std::string resourceBindingTextOf(const Type *type, size_t depth) {
    if (type == nullptr) {
        return "?";
    }
    std::string text = type->toString();
    if (depth > 8) {
        return text;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *structure = static_cast<const StructType *>(type);
        if (structure->named()) {
            text += "{";
            for (size_t i = 0; i < structure->size(); ++i) {
                if (i > 0) {
                    text += ", ";
                }
                text += structure->fieldName(i);
                text += ": ";
                text += resourceBindingTextOf(structure->typeAt(i), depth + 1);
            }
            text += "}";
        }
        return text;
    }
    if (type->code() == EnumType::typeCode()) {
        const auto *enumeration = asEnumType(type);
        if (enumeration != nullptr && enumeration->complete() && !enumeration->pending()) {
            text += "{";
            for (const EnumVariant &variant : enumeration->variants()) {
                text += variant.name;
                text += "(";
                for (size_t i = 0; i < variant.fieldTypes.size(); ++i) {
                    if (i > 0) {
                        text += ", ";
                    }
                    text += resourceBindingTextOf(variant.fieldTypes[i], depth + 1);
                }
                text += ");";
            }
            text += "}";
        }
        return text;
    }
    return text;
}

} // namespace

std::string resourceBindingText(const Type *type) { return resourceBindingTextOf(type, 0); }

namespace {

/// `resourceBindingTextOf` in the identity form: the type's identity text with the fields or
/// payloads of a named struct or enum written after it, each member named by the same form.
std::string resourceBindingIdentityTextOf(const Type *type, size_t depth) {
    if (type == nullptr) {
        return "?";
    }
    std::string text = typeIdentityText(type);
    if (depth > 8) {
        return text;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *structure = static_cast<const StructType *>(type);
        if (structure->named()) {
            text += "{";
            for (size_t i = 0; i < structure->size(); ++i) {
                if (i > 0) {
                    text += ", ";
                }
                text += structure->fieldName(i);
                text += ": ";
                text += resourceBindingIdentityTextOf(structure->typeAt(i), depth + 1);
            }
            text += "}";
        }
        return text;
    }
    if (type->code() == EnumType::typeCode()) {
        const auto *enumeration = asEnumType(type);
        if (enumeration != nullptr && enumeration->complete() && !enumeration->pending()) {
            text += "{";
            for (const EnumVariant &variant : enumeration->variants()) {
                text += variant.name;
                text += "(";
                for (size_t i = 0; i < variant.fieldTypes.size(); ++i) {
                    if (i > 0) {
                        text += ", ";
                    }
                    text += resourceBindingIdentityTextOf(variant.fieldTypes[i], depth + 1);
                }
                text += ");";
            }
            text += "}";
        }
        return text;
    }
    return text;
}

} // namespace

std::string resourceBindingIdentityText(const Type *type) {
    return resourceBindingIdentityTextOf(type, 0);
}

} // namespace camel::core::type
