// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/ref.h"

#include "camel/core/mm.h"
#include "camel/core/type/intern.h"
#include "camel/utils/assert.h"

#include <mutex>
#include <unordered_map>

using namespace camel::core::type;

namespace camel::core::type {

namespace {

/// The type code of every reference type: one code, so `int&` and `float&` are two instances of one
/// type, and a named reference is the same handle class with a name of its own. The value is a
/// handle -- an object the collector traces -- so the code is marked.
TypeCode refTypeCode() {
    static const TypeCode code = registerOtherType("state::Ref", TypeFlag::GC_Traced);
    return code;
}

/// One stable address per reference-type name, used as the name's part in the intern key. The map
/// is never erased: a name that was interned stays at the same address for the process.
const std::string &internRefName(const std::string &name) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::string> names;
    const std::lock_guard<std::mutex> lock(mutex);
    return names.try_emplace(name, name).first->second;
}

} // namespace

RefType::RefType(TypeCode code, Type *content, std::string resourceName, Type *owner)
    : OtherType(
          code, content == nullptr ? 0 : 1,
          content == nullptr
              ? nullptr
              : OtherType::copyParams(std::span<Type *const>(&content, std::size_t(1)))),
      resourceName_(std::move(resourceName)), owner_(owner) {}

RefType *RefType::get() {
    static RefType *bare = [] {
        const TypeCode code = refTypeCode();
        return static_cast<RefType *>(TypeTable::instance().internOther(
            code, std::span<const uintptr_t>(), [&]() -> Type * {
                void *mem = mm::permSpace().alloc(sizeof(RefType), alignof(RefType));
                ASSERT(mem != nullptr, "Failed to allocate RefType from permSpace");
                return new (mem) RefType(code, nullptr, std::string(), nullptr);
            }));
    }();
    return bare;
}

RefType *RefType::of(Type *content) {
    RefType *bare = get();
    if (content == nullptr) {
        return bare;
    }
    const uintptr_t parts[1] = {typeKeyWord(TypeTable::instance().canonical(content))};
    return static_cast<RefType *>(TypeTable::instance().internOther(
        bare->code(),
        std::span<const uintptr_t>(parts, 1),
        [&]() -> Type * {
            void *mem = mm::permSpace().alloc(sizeof(RefType), alignof(RefType));
            ASSERT(mem != nullptr, "Failed to allocate RefType from permSpace");
            return new (mem) RefType(bare->code(), content, std::string(), nullptr);
        }));
}

RefType *RefType::named(const std::string &resourceName, Type *content, Type *owner) {
    ASSERT(!resourceName.empty(), "A named reference type needs a name");
    RefType *bare               = get();
    const std::string &interned = internRefName(resourceName);
    const uintptr_t parts[3]    = {
        content == nullptr ? 0 : typeKeyWord(TypeTable::instance().canonical(content)),
        reinterpret_cast<uintptr_t>(&interned),
        owner == nullptr ? 0 : typeKeyWord(TypeTable::instance().canonical(owner))};
    return static_cast<RefType *>(TypeTable::instance().internOther(
        bare->code(),
        std::span<const uintptr_t>(parts, 3),
        [&]() -> Type * {
            void *mem = mm::permSpace().alloc(sizeof(RefType), alignof(RefType));
            ASSERT(mem != nullptr, "Failed to allocate RefType from permSpace");
            return new (mem) RefType(bare->code(), content, resourceName, owner);
        }));
}

std::string RefType::toString() const {
    if (isNamed()) {
        // The identity is the qualified name; a use writes the name alone, so the spelling a
        // diagnostic shows is the declaration's name without its module.
        const size_t separator = resourceName_.rfind("::");
        return separator == std::string::npos ? resourceName_ : resourceName_.substr(separator + 2);
    }
    Type *content = contentType();
    return content == nullptr ? std::string("Ref") : content->toString() + "&";
}

std::string RefType::mangle() const {
    Type *content = contentType();
    if (isNamed()) {
        return "state.RefNamed_" + resourceName_;
    }
    return content == nullptr ? std::string("state.Ref") : "state.Ref_" + content->mangle();
}

Type *RefType::clone(bool deep) const {
    (void)deep;
    if (isNamed()) {
        return const_cast<RefType *>(this);
    }
    return paramCount_ == 1 ? of(params_[0]) : get();
}

Type *RefType::unify(Type *other) const {
    const RefType *have = as(other);
    if (have == nullptr) {
        return nullptr;
    }
    if (isNamed() && have->isNamed()) {
        // Two named reference types have identity: only the same name unifies, and what it points
        // at must still unify. One named and one anonymous is the generic pattern `T&` meeting a
        // named argument: the formal's type variable binds to the named reference's content (the
        // anonymous branch below), which is how `get`, `set` and `update` read a named reference.
        if (resourceName_ != have->resourceName()) {
            return nullptr;
        }
        Type *mine   = contentType();
        Type *theirs = have->contentType();
        if (mine == nullptr || theirs == nullptr) {
            return const_cast<RefType *>(this);
        }
        Type *united = mine->unify(theirs);
        return united == nullptr
                   ? nullptr
                   : named(resourceName_, united, owner_ != nullptr ? owner_ : have->owner_);
    }
    Type *mine   = contentType();
    Type *theirs = have->contentType();
    if (mine == nullptr) {
        return const_cast<RefType *>(have);
    }
    if (theirs == nullptr) {
        return const_cast<RefType *>(this);
    }
    Type *united = mine->unify(theirs);
    return united == nullptr ? nullptr : of(united);
}

bool RefType::equals(Type *other) const {
    const RefType *have = as(other);
    if (have == nullptr) {
        return false;
    }
    if (isNamed() != have->isNamed()) {
        return false;
    }
    if (isNamed() && resourceName_ != have->resourceName()) {
        return false;
    }
    if (isNamed() && owner_ != have->owner_) {
        if (owner_ == nullptr || have->owner_ == nullptr || !owner_->equals(have->owner_)) {
            return false;
        }
    }
    Type *mine   = contentType();
    Type *theirs = have->contentType();
    if (mine == nullptr || theirs == nullptr) {
        return mine == theirs;
    }
    return mine->equals(theirs);
}

CastSafety RefType::castSafetyFrom(Type *source) const {
    return is(source) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool RefType::assignableFrom(Type *source) const {
    const RefType *have = as(source);
    if (have == nullptr) {
        return false;
    }
    if (isNamed() && have->isNamed()) {
        // A named reference has its own identity: only the same named type is assignable.
        return resourceName_ == have->resourceName();
    }
    // An anonymous `T&` is structural. A named reference can be made by `ref(v)` and viewed
    // through the `T&` operators, and an anonymous handle of matching content can be named by a
    // binding of that named type; the content types must agree.
    if ((isNamed() && have->owner_ != nullptr) ||
        (!isNamed() && have->isNamed() && have->owner_ != nullptr)) {
        return false;
    }
    Type *mine   = contentType();
    Type *theirs = have->contentType();
    if (mine == nullptr || theirs == nullptr) {
        return true;
    }
    return mine->assignableFrom(theirs);
}

OtherType *RefType::cloneWithParams(std::span<Type *const> params) const {
    if (isNamed()) {
        return const_cast<RefType *>(this);
    }
    if (params.empty()) {
        return get();
    }
    if (params.size() != 1) {
        return nullptr;
    }
    return of(params[0]);
}

Type *RefType::cloneWithArguments(std::span<const TypeArgument> arguments, std::string &error) const {
    if (isNamed()) {
        if (!arguments.empty()) {
            error = "a named reference type takes no type arguments: write the name alone";
            return nullptr;
        }
        return const_cast<RefType *>(this);
    }
    if (arguments.empty()) {
        return get();
    }
    if (arguments.size() != 1 || arguments[0].type == nullptr) {
        error = "a reference takes one type argument: the type of the value the box holds";
        return nullptr;
    }
    return of(arguments[0].type);
}

} // namespace camel::core::type