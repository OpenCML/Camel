// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/composite/tuple.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/storage.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/assert.h"
#include "camel/utils/log.h"
#include "camel/utils/type.h"

#include <functional>
#include <mutex>

namespace mm = camel::core::mm;
using namespace std;
using namespace camel::core::type;

namespace {

bool isRuntimeReferenceSlot(Type *type) {
    if (!type) {
        return false;
    }
    return type->isGCTraced() || type->code() == TypeCode::Ref;
}

TupleTypeLayout computeLayout(size_t size, size_t refCount) {
    size_t typesSize     = size * sizeof(Type *);
    size_t typeCodesSize = size * sizeof(TypeCode);
    size_t refsSize      = refCount * sizeof(size_t);
    size_t aTypes        = mm::alignUp(typesSize, alignof(TypeCode));
    size_t aTypeCodes    = mm::alignUp(typeCodesSize, alignof(size_t));
    size_t totalSize     = sizeof(TupleType) + aTypes + aTypeCodes + refsSize;
    return TupleTypeLayout{
        .totalSize            = totalSize,
        .size                 = size,
        .refCount             = refCount,
        .alignedTypesSize     = aTypes,
        .alignedTypeCodesSize = aTypeCodes,
    };
}

} // namespace

TupleType *TupleTypeFactory::build() { return TupleType::fromFactory(*this); }

TupleType::TupleType(const TupleTypeLayout &layout, const std::vector<Type *> &types)
    : CompositeType(TypeCode::Tuple), size_(layout.size), refCount_(layout.refCount) {
    auto p        = layout.ptrs(data_);
    typesPtr_     = p.types;
    typeCodesPtr_ = p.typeCodes;
    refsPtr_      = p.refs;
    size_t refIdx = 0;
    for (size_t i = 0; i < size_; ++i) {
        Type *t        = types[i];
        p.types[i]     = t;
        p.typeCodes[i] = t->code();
        if (isRuntimeReferenceSlot(t)) {
            p.refs[refIdx++] = i;
        }
    }
}

TupleType *TupleType::allocate(const std::vector<Type *> &types) {
    size_t refCount = 0;
    for (Type *t : types) {
        if (isRuntimeReferenceSlot(t))
            ++refCount;
    }
    TupleTypeLayout layout = computeLayout(types.size(), refCount);
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "TupleType",
        "Allocating TupleType: size={}, refCount={}, totalSize: {} bytes",
        layout.size,
        layout.refCount,
        layout.totalSize));
    void *mem = allocTypeStorage<TupleType>(TypeStorageKind::Tuple, layout.totalSize);
    return new (mem) TupleType(layout, types);
}

namespace {
/// Defined below; the tuple constructors are the first thing in this file that needs it.
Type *internMembers(
    TypeTable::Shape shape, std::span<Type *const> members,
    const std::function<Type *(const std::vector<Type *> &)> &make);
} // namespace

TupleType *TupleType::create() { return create(std::vector<Type *>{}); }

TupleType *TupleType::create(const std::vector<Type *> &types) {
    return create(std::span<Type *const>(types.data(), types.size()));
}

TupleType *TupleType::create(std::vector<Type *> &&types) { return create(types); }

TupleType *TupleType::create(std::span<Type *const> types) {
    // One object per sequence of element type objects (see intern.h). Frame and static-area
    // layouts are asked for again at every commit of a rewrite, for graphs it did not change
    // too, and the many small graphs of a program (branch arms above all) share a handful of
    // them; a tuple type a program writes is shared by every place that writes it.
    static_assert(sizeof(Type *) == sizeof(uintptr_t));
    // Keyed by the component ids, so two places that write the same tuple are one object (the
    // components are interned before the tuple that holds them). A component that carries names
    // (`(f32[n], int)`) stays in the key, and the canonical id points at the tuple of the same
    // shape whose components are name-erased: that is what `equals` compares.
    return static_cast<TupleType *>(internMembers(
        TypeTable::Shape::Tuple, types,
        [](const std::vector<Type *> &from) -> Type * { return allocate(from); }));
}

TupleType *TupleType::layout(std::span<Type *const> slotTypes) { return create(slotTypes); }

namespace {

size_t runtimeReferenceCount(std::span<Type *const> types) {
    size_t refCount = 0;
    for (Type *t : types) {
        if (isRuntimeReferenceSlot(t)) {
            ++refCount;
        }
    }
    return refCount;
}

} // namespace

size_t TupleType::frameLayoutBytes(std::span<Type *const> slotTypes) {
    return mm::alignUp(
        computeLayout(slotTypes.size(), runtimeReferenceCount(slotTypes)).totalSize,
        alignof(TupleType));
}

TupleType *TupleType::constructFrameLayout(void *memory, std::span<Type *const> slotTypes) {
    GUARD(memory != nullptr, "A frame layout needs memory to be built in.");
    const TupleTypeLayout layout =
        computeLayout(slotTypes.size(), runtimeReferenceCount(slotTypes));
    return new (memory) TupleType(layout, std::vector<Type *>(slotTypes.begin(), slotTypes.end()));
}

namespace {

/// Interns a form whose members are `members`: the key is the member ids and the canonical key is
/// their canonical ids (see intern.h). `make` builds the object from the member objects it is
/// handed; it runs under the table's lock and must not call back into the table.
Type *internMembers(
    TypeTable::Shape shape, std::span<Type *const> members,
    const std::function<Type *(const std::vector<Type *> &)> &make) {
    const std::vector<Type *> named(members.begin(), members.end());
    std::vector<uintptr_t> key(named.size());
    std::vector<uintptr_t> plain(named.size());
    std::vector<Type *> plainMembers(named.size());
    for (size_t i = 0; i < named.size(); ++i) {
        Type *canonical = TypeTable::instance().canonical(named[i]);
        key[i]          = typeKeyWord(named[i]);
        plain[i]        = typeKeyWord(canonical);
        plainMembers[i] = canonical;
    }
    return TypeTable::instance().intern(
        shape, key, [&]() -> Type * { return make(named); },
        TypeTable::Canonical{plain, [&]() -> Type * { return make(plainMembers); }});
}

} // namespace

TupleType *TupleType::cell(Type *valueType) {
    GUARD(valueType != nullptr, "A variable cell needs a value type.");
    // One cell per value type (see intern.h): a `var` cell is a tuple of one field, and the table
    // holds one object per structure like every other type, so it needs no list of its own.
    Type *members[] = {valueType};
    return static_cast<TupleType *>(internMembers(
        TypeTable::Shape::Cell, members, [](const std::vector<Type *> &from) -> Type * {
            TupleType *created = allocate(from);
            created->cell_     = true;
            return created;
        }));
}

TupleType *TupleType::nullable(Type *payloadType) {
    GUARD(payloadType != nullptr, "A nullable type needs a payload type.");
    Type *members[] = {payloadType};
    return static_cast<TupleType *>(internMembers(
        TypeTable::Shape::Nullable, members, [](const std::vector<Type *> &from) -> Type * {
            TupleType *created = allocate(from);
            created->tag_      = Tag::Nullable;
            return created;
        }));
}

TupleType *TupleType::fallible(Type *payloadType) {
    GUARD(payloadType != nullptr, "A fallible type needs a payload type.");
    Type *members[] = {payloadType, errorType()};
    return static_cast<TupleType *>(internMembers(
        TypeTable::Shape::Fallible, members, [](const std::vector<Type *> &from) -> Type * {
            TupleType *created = allocate(from);
            created->tag_      = Tag::Fallible;
            return created;
        }));
}

StructType *camel::core::type::errorType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("kind", Type::String());
        factory.add("message", Type::String());
        factory.add("location", Type::String());
        return factory.build();
    }();
    return type;
}

size_t camel::core::type::errorFieldIndex(std::string_view name) {
    const auto index = errorType()->findField(name);
    GUARD(index.has_value(), "Unknown field of the built-in error structure.");
    return *index;
}

TupleType *TupleType::fromFactory(TupleTypeFactory &factory) { return create(factory.types_); }

TupleType *TupleType::slice(size_t start, size_t end) const {
    GUARD(start <= end && end <= size_, "TupleType slice indices out of range");
    std::vector<Type *> slicedTypes;
    slicedTypes.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        slicedTypes.push_back(typesPtr_[i]);
    }
    return TupleType::create(std::move(slicedTypes));
}

Type *TupleType::resolve(const type_vec_t &typeList) const {
    GUARD(typeList.size() > 0, "Type list is empty");
    GUARD(!resolved(), "TupleType is already resolved");
    std::vector<Type *> types;
    types.reserve(size_);
    for (size_t i = 0; i < size_; ++i) {
        types.push_back(typesPtr_[i]);
    }
    size_t i = 0, j = 0;
    while (i < types.size() && j < typeList.size()) {
        if (types[i]->code() == TypeCode::Ref) {
            types[i] = typeList[j];
            j++;
        }
        i++;
    }
    GUARD(j == typeList.size(), "Not all types in typeList are used");
    auto newTuple = TupleType::create(std::move(types));
    GUARD(newTuple->resolved(), "TupleType is not fully resolved");
    return newTuple;
}

bool TupleType::resolved() const {
    for (size_t i = 0; i < size_; ++i) {
        if (typesPtr_[i]->code() == TypeCode::Ref) {
            return false;
        }
    }
    return true;
}

string TupleType::toString() const { return typeToString(this); }

std::string TupleType::mangle() const { return typeMangle(this); }

Type *TupleType::clone(bool deep /* = false */) const {
    if (cell_ || isTagged()) {
        return const_cast<TupleType *>(this);
    }
    std::vector<Type *> clonedTypes;
    clonedTypes.reserve(size_);
    if (deep) {
        for (size_t i = 0; i < size_; ++i) {
            clonedTypes.push_back(typesPtr_[i]->clone(true));
        }
    } else {
        for (size_t i = 0; i < size_; ++i) {
            clonedTypes.push_back(typesPtr_[i]);
        }
    }
    return TupleType::create(std::move(clonedTypes));
}

bool TupleType::equals(Type *other) const { return typeEquals(this, other); }

CastSafety TupleType::castSafetyFrom(Type *sourceType) const {
    // Converting a value to its own type is legal and does nothing (design principles 5.1):
    // decided by structure, so `t as (int, int)` passes for `t: (int, int)`.
    if (equals(sourceType))
        return CastSafety::Safe;
    // A type that still holds the `Ref` placeholder is not one a value can have, so nothing is
    // converted to or from it: the conversion refuses it here for the reason
    // TupleType::assignableFrom states, instead of asking whether the member types fit (which
    // that comparison cannot answer).
    if (!resolved() || (sourceType != nullptr && sourceType->code() == TypeCode::Tuple &&
                        !static_cast<const TupleType *>(sourceType)->resolved())) {
        return CastSafety::Forbidden;
    }
    if (cell_ && sourceType != nullptr && sourceType->code() == TypeCode::Tuple) {
        const auto *source = static_cast<const TupleType *>(sourceType);
        if (source->cell_) {
            // A cell is one box, and a `var` argument is passed as the cell type the callee's
            // port states. Two cell types whose content types accept each other's values are
            // that one box seen as either type: nothing moves, and neither side can write a
            // value the other cannot hold (design principles 3.5).
            return typesPtr_[0]->assignableFrom(source->typesPtr_[0]) &&
                           source->typesPtr_[0]->assignableFrom(typesPtr_[0])
                       ? CastSafety::Safe
                       : CastSafety::Forbidden;
        }
    }
    if (isTagged() && sourceType != nullptr) {
        // `null` is the literal of every nullable type.
        if (isNullable() && sourceType->code() == TypeCode::Void) {
            return CastSafety::Safe;
        }
        // A value enters the form: `v as T?`, `v as T!` (also a tagged one: `T?` into `T?!`).
        if (typesPtr_[0]->assignableFrom(sourceType)) {
            return CastSafety::Safe;
        }
        if (TupleType *source = asTagged(sourceType)) {
            // The compiler retypes a value it knows has failed as another `T!` where an error
            // is passed on (the error arm of a `match`, an error returned from a function): sound
            // only there, so it is Unsafe, which the builder takes from the compiler's own casts
            // and never from an `as` a program writes (builder_expr: only a module type or an
            // array may be entered by an Unsafe conversion).
            return source->tag_ == tag_ && isFallible() ? CastSafety::Unsafe
                                                        : CastSafety::Forbidden;
        }
    }
    return CastSafety::Forbidden;
}

bool TupleType::castEntersFrom(Type *sourceType) const {
    // The form this type states is the one a value enters by its structure -- `T` into `T?` / `T!`,
    // `null` into `T?`, a failed value into a `T!`, one box into a cell of its own content type --
    // and nothing of that is a conversion, so the conversion table is not asked here (design
    // principles 5.1, "entering is not a conversion": that table answers the conversions a program
    // writes and the values they have to check, and it is not a name this judgement mentions).
    if (sourceType == nullptr) {
        return false;
    }
    if (equals(sourceType)) {
        return true;
    }
    if (sourceType->code() == TypeCode::Never) {
        return true;
    }
    if (cell_) {
        // A cell is one box (design principles 3.5): two cell types whose content types accept each
        // other's values are that one box seen as either type, and the step moves nothing.
        if (sourceType->code() != TypeCode::Tuple) {
            return false;
        }
        const auto *source = static_cast<const TupleType *>(sourceType);
        return source->cell_ && typesPtr_[0]->assignableFrom(source->typesPtr_[0]) &&
               source->typesPtr_[0]->assignableFrom(typesPtr_[0]);
    }
    if (!isTagged()) {
        return false;
    }
    // `null` is the literal of every nullable type: putting it in the form reaches no payload.
    if (isNullable() && sourceType->code() == TypeCode::Void) {
        return true;
    }
    // A value of the payload enters the form, one level at a time (`T` -> `T?`, `T` -> `T!`, a
    // tagged value into the form over it: `T?` -> `T?!`). The payload's own relation decides, so a
    // value that does not fit the payload does not enter the form either.
    if (typesPtr_[0]->assignableFrom(sourceType)) {
        return true;
    }
    // A value the compiler knows has failed, passed on where another `T!` is expected: `->`, the
    // error arm of a `match`, a `return` of an error value. It is the same object handed on
    // (`castSlotFrom`), so it cannot fail either -- and it is the one entering whose pair the
    // safety table calls `Unsafe`, which is why the table is not what this judgement asks.
    const TupleType *from = asTagged(sourceType);
    return from != nullptr && from->tag_ == tag_ && isFallible() && from->isFallible();
}

slot_t
TupleType::castSlotFrom(slot_t value, Type *sourceType, const std::source_location &site) const {
    if (sourceType == nullptr) {
        return Type::castSlotFrom(value, sourceType);
    }
    if (equals(sourceType)) {
        return value; // a conversion to the value's own type does nothing
    }
    if (cell_ && sourceType != nullptr && sourceType->code() == TypeCode::Tuple &&
        static_cast<const TupleType *>(sourceType)->cell_) {
        return value; // one box: the conversion of a cell into another cell type moves nothing
    }
    if (!isTagged()) {
        return Type::castSlotFrom(value, sourceType);
    }
    if (isNullable() && sourceType->code() == TypeCode::Void) {
        return NullSlot;
    }
    if (asTagged(sourceType) != nullptr && !typesPtr_[0]->assignableFrom(sourceType)) {
        // A failed value retyped (see castSafetyFrom): the same object.
        return value;
    }
    ::Tuple *box = ::Tuple::createAt(site, size_, camel::rt::detail::valueAllocator());
    box->set<slot_t>(0, value, this);
    return camel::core::rtdata::toSlot(box);
}

// Elements are immutable, so a tuple accepts any same-length tuple of assignable element types.
bool TupleType::assignableFrom(Type *sourceType) const {
    if (this == sourceType) {
        return true;
    }
    if (!sourceType || sourceType->code() != TypeCode::Tuple) {
        return false;
    }
    const TupleType &other = static_cast<const TupleType &>(*sourceType);
    if (size_ != other.size_ || cell_ != other.cell_ || tag_ != other.tag_) {
        return false;
    }
    // A type that still holds the `Ref` placeholder is not one a value can have (design
    // principles 5.1: every value has a determined type, and no type is undetermined after
    // compilation). `resolved()` names that state, and `resolve` is what turns it into a type
    // from the computed elements of a literal. Nothing is assignable to it and it is assignable
    // to nothing, so the answer is `false` -- not a comparison of the placeholder with a member
    // type, which the primitive comparison cannot answer and asserts on.
    if (!resolved() || !other.resolved()) {
        return false;
    }
    if (cell_) {
        // A cell is written through every reference to it: the content types must be equal.
        return typesPtr_[0]->equals(other.typesPtr_[0]);
    }
    for (size_t i = 0; i < size_; i++) {
        if (!typesPtr_[i]->assignableFrom(other.typesPtr_[i])) {
            return false;
        }
    }
    return true;
}

// Least common type at a branch join: tuples of the same form and size whose members have a
// common type each are a tuple of those (`([1, 2], 0)` and `([1, 2, 3], 0)` are `(int[], int)`);
// two `T?` give the nullable of their payloads' common type, two `T!` the fallible one. A
// nullable and a fallible, a cell and a value, and tuples of other sizes have none.
Type *TupleType::unify(Type *other) const {
    if (other == nullptr || other->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *rhs = static_cast<const TupleType *>(other);
    if (size_ != rhs->size_ || cell_ != rhs->cell_ || tag_ != rhs->tag_) {
        return nullptr;
    }
    if (equals(other)) {
        return const_cast<TupleType *>(this);
    }
    if (cell_) {
        // A cell is read and written through every reference: only the same content type.
        return nullptr;
    }
    std::vector<Type *> members;
    members.reserve(size_);
    for (size_t i = 0; i < size_; ++i) {
        if (typesPtr_[i] == nullptr || rhs->typesPtr_[i] == nullptr) {
            return nullptr;
        }
        Type *member = typesPtr_[i]->unify(rhs->typesPtr_[i]);
        if (member == nullptr) {
            return nullptr;
        }
        members.push_back(member);
    }
    if (isTagged()) {
        return isNullable() ? nullable(members[0]) : fallible(members[0]);
    }
    return create(members);
}

Type *TupleType::widened() const {
    if (cell_) {
        return const_cast<TupleType *>(this);
    }
    if (isTagged()) {
        Type *payload = typesPtr_[0]->widened();
        if (payload == typesPtr_[0]) {
            return const_cast<TupleType *>(this);
        }
        return isNullable() ? nullable(payload) : fallible(payload);
    }
    std::vector<Type *> types;
    bool changed = false;
    for (size_t i = 0; i < size_; i++) {
        types.push_back(typesPtr_[i]->widened());
        changed = changed || types.back() != typesPtr_[i];
    }
    return changed ? TupleType::create(std::move(types)) : const_cast<TupleType *>(this);
}

namespace {

bool isEmptyArrayLiteralType(Type *type) { return isUntypedArrayType(type); }

/// The walk `unstatedBindingOf` is, named apart from it: a variable a position of the parameters
/// writes stands where a type is stated, and the argument there describes it as `void` -- the "no
/// value" marker rather than an element type -- so it is not a type the call can be made at until
/// something else fixes the variable (design principles 5.1, 5.2). Nesting is followed through
/// arrays, streams, tuples and structs, so the variable named is the one at the position the
/// argument's unstated type stands in.
std::string unstatedBindingIn(Type *pattern, Type *actual) {
    if (pattern == nullptr || actual == nullptr) {
        return {};
    }
    if (pattern->code() == TypeCode::TypeVar) {
        const auto *var = static_cast<const TypeVarType *>(pattern);
        return actual->code() == TypeCode::Void ? var->name() : std::string();
    }
    if (pattern->code() != actual->code()) {
        return {};
    }
    switch (pattern->code()) {
    case TypeCode::Array:
        // An array with no element type in the argument (`[]`, `void[]`): the element type is
        // what the variable would take, and the argument states none.
        if (isUntypedArrayType(actual)) {
            const auto *want = static_cast<const ArrayType *>(pattern);
            std::vector<std::string> here;
            collectTypeVars(const_cast<ArrayType *>(want), here);
            return here.empty() ? std::string() : here.front();
        }
        return unstatedBindingIn(
            static_cast<const ArrayType *>(pattern)->elemType(),
            static_cast<const ArrayType *>(actual)->elemType());
    case TypeCode::Stream:
        if (isUntypedArrayType(actual)) {
            return {};
        }
        return unstatedBindingIn(
            static_cast<const StreamType *>(pattern)->elemType(),
            static_cast<const StreamType *>(actual)->elemType());
    case TypeCode::Tuple: {
        const auto *want = static_cast<const TupleType *>(pattern);
        const auto *have = static_cast<const TupleType *>(actual);
        if (want->size() != have->size()) {
            return {};
        }
        for (size_t i = 0; i < want->size(); ++i) {
            if (std::string name = unstatedBindingIn(want->typeAt(i), have->typeAt(i));
                !name.empty()) {
                return name;
            }
        }
        return {};
    }
    case TypeCode::Struct: {
        const auto *want = static_cast<const StructType *>(pattern);
        const auto *have = static_cast<const StructType *>(actual);
        if (want->named() && have->named() &&
            (want->decl() != have->decl() || want->typeArgCount() != have->typeArgCount())) {
            return {};
        }
        const std::span<Type *const> wantArgs = want->named() ? want->typeArgs() : want->types();
        const std::span<Type *const> haveArgs = have->named() ? have->typeArgs() : have->types();
        if (wantArgs.size() != haveArgs.size()) {
            return {};
        }
        for (size_t i = 0; i < wantArgs.size(); ++i) {
            if (std::string name = unstatedBindingIn(wantArgs[i], haveArgs[i]); !name.empty()) {
                return name;
            }
        }
        return {};
    }
    default:
        return {};
    }
}

} // namespace

std::string camel::core::type::unstatedBindingOf(Type *pattern, Type *actual) {
    return unstatedBindingIn(pattern, actual);
}

bool camel::core::type::entersImplicitly(Type *target, Type *source) {
    if (target == nullptr || source == nullptr) {
        return false;
    }
    // `void` (and so `void[]`, the type of `[]`) is assignable from anything; nothing enters
    // "no value", and nothing but `[]` is a `[]`.
    if (target->code() == TypeCode::Void || isEmptyArrayLiteralType(target)) {
        return target->equals(source);
    }
    if (target->assignableFrom(source)) {
        return true;
    }
    // An unnamed struct value whose fields are a named type's fields enters it, by name, even
    // when the two write them in another order (design principles 5.2): the entrance is worth a
    // field-by-field copy (camel/compile/gir, convertStructValue). Two named types, and two
    // unnamed types in different written orders, are different types and nothing enters.
    if (target->code() == TypeCode::Struct && source->code() == TypeCode::Struct &&
        structFieldsMatchByName(
            static_cast<const StructType *>(target), static_cast<const StructType *>(source))) {
        return true;
    }
    if (TupleType *tagged = asTagged(target)) {
        if (tagged->isNullable() && source->code() == TypeCode::Void) {
            return true; // null
        }
        // A tagged value of the same form with another payload is not put into the form
        // again: `int?` does not enter `float?`, and never `int??`.
        if (TupleType *from = asTagged(source);
            from != nullptr && from->isNullable() == tagged->isNullable()) {
            return false;
        }
        return entersImplicitly(tagged->payloadType(), source);
    }
    return target->code() == TypeCode::Array && isEmptyArrayLiteralType(source);
}

Type *camel::core::type::joinTypes(Type *a, Type *b) {
    if (a == nullptr || b == nullptr) {
        return nullptr;
    }
    // The bottom type `never` has no value, so the other side decides what the join is
    // (design principles 3.9): an arm that leaves the function joins with the arm that gives
    // a value, and the branch is that value's type.
    if (a->code() == TypeCode::Never) {
        return b;
    }
    if (b->code() == TypeCode::Never) {
        return a;
    }
    if (Type *unified = a->unify(b)) {
        return unified;
    }
    // A value and `null`: the value's type, nullable. (Asked first: `void` is assignable
    // from anything, which is not what joining with `null` means.)
    // Design principles 3.7: an arm without a value (`void`: the literal `null`, a call of
    // a function that returns nothing, an empty block) and an arm of type `T` make the
    // branch a `T?`; the arm without a value gives `null`.
    if (a->code() == TypeCode::Void || b->code() == TypeCode::Void) {
        Type *value = a->code() == TypeCode::Void ? b : a;
        return asNullable(value) != nullptr ? value : TupleType::nullable(value);
    }
    // A named struct and an unnamed one with its fields: the named type, whichever arm comes
    // first (design principles 5.2, the unnamed value enters the named type).
    if (a->code() == TypeCode::Struct && b->code() == TypeCode::Struct) {
        const bool aNamed = static_cast<const StructType *>(a)->named();
        const bool bNamed = static_cast<const StructType *>(b)->named();
        if (aNamed != bNamed) {
            Type *named = aNamed ? a : b;
            Type *other = aNamed ? b : a;
            return entersImplicitly(named, other) ? named : nullptr;
        }
    }
    if (entersImplicitly(a, b)) {
        return a;
    }
    if (entersImplicitly(b, a)) {
        return b;
    }
    return nullptr;
}

namespace camel::core::type {

TupleTypeLayout::DataPtrs TupleTypeLayout::ptrs(uint8_t *data) const {
    return {
        reinterpret_cast<Type **>(data),
        reinterpret_cast<TypeCode *>(data + alignedTypesSize),
        reinterpret_cast<size_t *>(data + alignedTypesSize + alignedTypeCodesSize),
    };
}

} // namespace camel::core::type
