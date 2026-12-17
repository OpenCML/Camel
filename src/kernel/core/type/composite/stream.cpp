// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/composite/stream.h"

#include "camel/core/mm.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/storage.h"
#include "camel/core/type/text.h"
#include "camel/utils/assert.h"

#include <span>
#include <vector>

namespace camel::core::type {

namespace {

// The resource signature's share of the intern key is its components, in the same order the
// function type uses: mode, parameter uses, captures, ambient uses, classes, result, allocation and
// the external bit. The spelling is not in the key: two signatures that differ only in how a
// printer writes them are one type, as they are for a function type. Parameter names are kept in
// the key because they print, and `equals` ignores them (text.cpp: sameTypeWith).
void appendResourceKey(std::vector<uintptr_t> &key, const sem::ResourceSignature &resources) {
    key.push_back(static_cast<uintptr_t>(resources.mode));
    key.push_back(resources.params.size());
    for (const auto &use : resources.params) {
        key.push_back(use.index);
        key.push_back(static_cast<uintptr_t>(use.cls));
        key.push_back(static_cast<uintptr_t>(use.mode));
        key.push_back(internSymbol(use.name));
    }
    key.push_back(resources.captures.size());
    for (uint8_t capture : resources.captures) {
        key.push_back(capture);
    }
    key.push_back(resources.ambient.size());
    for (const auto &use : resources.ambient) {
        key.push_back(internSymbol(use.name));
        key.push_back(static_cast<uintptr_t>(use.mode));
    }
    key.push_back(resources.anyOf.size());
    for (sem::ResourceClass cls : resources.anyOf) {
        key.push_back(static_cast<uintptr_t>(cls));
    }
    key.push_back(static_cast<uintptr_t>(resources.result.kind));
    key.push_back(resources.result.operand);
    key.push_back(resources.allocates ? 1 : 0);
    if (resources.allocates) {
        key.push_back(static_cast<uintptr_t>(resources.allocates->cls));
        key.push_back(internSymbol(resources.allocates->name));
    }
    key.push_back(resources.external ? 1 : 0);
}

} // namespace

StreamType *
StreamType::make(Type *elemType, const sem::ResourceSignature &resources, Type *terminalType) {
    if (elemType == nullptr) {
        elemType = Type::Void();
    }
    // The element type, the resource signature and the terminal type are the whole key: `int..`
    // written once and `int..` reached through a `type` alias, a generic instantiation or a graph
    // are one object, which is what makes equality, overload selection and `#impl` signature
    // agreement agree with each other. Two streams that differ only in the resources a pull
    // reaches, or only in the value they end with, are two types.
    Type *plainElement = TypeTable::instance().canonical(elemType);
    Type *plainTerminal =
        terminalType != nullptr ? TypeTable::instance().canonical(terminalType) : nullptr;
    std::vector<uintptr_t> words;
    words.push_back(typeKeyWord(elemType));
    appendResourceKey(words, resources);
    words.push_back(terminalType != nullptr ? typeKeyWord(terminalType) : uintptr_t{0});
    std::vector<uintptr_t> plain;
    plain.push_back(typeKeyWord(plainElement));
    appendResourceKey(plain, resources);
    plain.push_back(plainTerminal != nullptr ? typeKeyWord(plainTerminal) : uintptr_t{0});
    const auto createObject = [&](Type *element, Type *terminal) -> Type * {
        void *mem = allocTypeStorage<StreamType>(TypeStorageKind::Stream);
        return new (mem) StreamType(element, resources, terminal);
    };
    Type *type = TypeTable::instance().intern(
        TypeTable::Shape::Stream,
        std::span<const uintptr_t>(words.data(), words.size()),
        [&]() -> Type * { return createObject(elemType, terminalType); },
        TypeTable::Canonical{
            std::span<const uintptr_t>(plain.data(), plain.size()),
            [&]() -> Type * { return createObject(plainElement, plainTerminal); }});
    return static_cast<StreamType *>(type);
}

StreamType *StreamType::create(Type *elemType) {
    return make(elemType, sem::ResourceSignature{}, nullptr);
}

StreamType *StreamType::create(Type *elemType, const sem::ResourceSignature &resources) {
    return make(elemType, resources, nullptr);
}

StreamType *
StreamType::create(Type *elemType, const sem::ResourceSignature &resources, Type *terminalType) {
    return make(elemType, resources, terminalType);
}

// A stream is never written as a literal, so resolve() is reached only by a type that stands
// where an element or its terminal was still unknown (`Ref`). The type list resolves a lone
// component; the terminal is resolved from its own list once the element is known.
Type *StreamType::resolve(const type_vec_t &typeList) const {
    (void)typeList;
    return const_cast<StreamType *>(this);
}

bool StreamType::resolved() const {
    return elemType_->code() != TypeCode::Ref &&
           (terminalType_ == nullptr || terminalType_->code() != TypeCode::Ref);
}

std::string StreamType::toString() const { return typeToString(this); }

std::string StreamType::mangle() const { return typeMangle(this); }

Type *StreamType::clone(bool deep /* = false */) const {
    // Interned: a shallow clone is this very object, which is what an immutable type allows.
    if (!deep) {
        return const_cast<StreamType *>(this);
    }
    return create(
        elemType_->clone(true),
        resources_,
        terminalType_ != nullptr ? terminalType_->clone(true) : nullptr);
}

bool StreamType::equals(Type *other) const { return typeEquals(this, other); }

// Least common type at a branch join: two streams of element types that have a common type are
// streams of it, and the joined stream reaches what either arm reaches. A branch may take either
// arm, so its value names the union of the arms' resources; a branch with an open arm stays open.
// Anything else has no common type.
Type *StreamType::unify(Type *other) const {
    if (other == nullptr || other->code() != TypeCode::Stream) {
        return nullptr;
    }
    const auto *rhs = static_cast<const StreamType *>(other);
    Type *joined = elemType_->unify(rhs->elemType_);
    if (joined == nullptr) {
        return nullptr;
    }
    Type *terminal = nullptr;
    if (terminalType_ != nullptr && rhs->terminalType_ != nullptr) {
        terminal = terminalType_->unify(rhs->terminalType_);
        if (terminal == nullptr) {
            return nullptr;
        }
    }
    return create(joined, sem::both(resources_, rhs->resources_), terminal);
}

Type *StreamType::widened() const {
    return create(
        elemType_->widened(),
        resources_,
        terminalType_ != nullptr ? terminalType_->widened() : nullptr);
}

// A stream's value is a recipe (`camel/core/rtdata/stream.h`): the construct that makes the
// elements, or the elements already made. A value enters a stream position only as a stream of the
// same element type -- the array and the `Range` that may also stand there are front end insertion
// nodes of the language's own, not conversions of this type -- so nothing here has a case for a
// function value: `T..` is not a function, and the step function an earlier encoding had no longer
// enters it (design/release streams 3). The resources stand in the same relation as a function
// type's clause: an open target (`T..`) takes a stream that names resources, a `uses S` target
// takes any stream, and a `pure` target takes one that writes nothing. Those are the rules a call
// uses for a value whose type writes `uses S`, and a stream handed to such a position carries its
// producer's resource along with it.
bool StreamType::castEntersFrom(Type *sourceType) const {
    if (sourceType == nullptr) {
        return false;
    }
    if (equals(sourceType) || sourceType->code() == TypeCode::Never) {
        return true;
    }
    return assignableFrom(sourceType);
}

// A stream of the same element type and compatible resources becomes a stream, and what is handed
// on is the same recipe: nothing is converted, so nothing can move or fail.
CastSafety StreamType::castSafetyFrom(Type *sourceType) const {
    if (sourceType == nullptr) {
        return CastSafety::Forbidden;
    }
    return assignableFrom(sourceType) ? CastSafety::Safe : CastSafety::Forbidden;
}

// `T..` accepts `T..` with the same element type and nothing else: there is no covariance on the
// element. The resources follow the function type's direction (design effects plan 2.2, design
// principles 3.3): an open position takes any source; a position that writes `uses S` asks for at
// least S and takes a source that names more; a `pure` position takes only a source that writes
// nothing. A stream is a recipe (see the class comment), so no value of another type enters a
// stream position by conversion.
bool StreamType::assignableFrom(Type *sourceType) const {
    if (this == sourceType) {
        return true;
    }
    if (sourceType == nullptr || sourceType->code() != TypeCode::Stream) {
        return false;
    }
    const auto *other = static_cast<const StreamType *>(sourceType);
    if (!elemType_->equals(other->elemType_)) {
        return false;
    }
    if (other->resources_.mode == sem::ResourceSignature::Mode::Generic) {
        return true;
    }
    if (resources_.mode != sem::ResourceSignature::Mode::Generic && !resources_.pure()) {
        return true;
    }
    return sem::covers(resources_, other->resources_);
}

const StreamType *asStreamType(const Type *type) {
    if (type == nullptr || type->code() != TypeCode::Stream) {
        return nullptr;
    }
    return static_cast<const StreamType *>(type);
}

StreamType *asStreamType(Type *type) {
    return const_cast<StreamType *>(asStreamType(static_cast<const Type *>(type)));
}

} // namespace camel::core::type