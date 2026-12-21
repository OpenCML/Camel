// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `T&`: the core's handle type for one mutable box, one resource per value, and the named form
 * `type X& = T` / `type X&` / `type X& of P` that gives a reference type its own identity.
 *
 * A reference is a handle (design principles 3.3): `get` of it is a read, `set` and `update` are
 * writes. An anonymous reference `T&` is compared structurally; a named reference is identified by
 * its name and the module that declares it, so two differently named references are never the same
 * resource. A reference made by one `ref` call is one resource; two operations on one reference
 * keep the order they are written in. The type lives here, in the core, because that is what makes
 * the two rules about it -- one resource per value, and a content that holds no reference -- rules
 * of the language: the state module (`modules/state`) provides the operators and the box, and
 * `stdlib/state.cml` declares the operators over `T&`.
 *
 * The content is any type but one that holds a reference. The boxes are reclaimed by counting the
 * handles that point at them, so two boxes holding each other's handles would keep each other's
 * count above zero for ever. The compiler refuses such a content where the reference type is
 * written and where the reference is made (builder_refs.cpp), and it looks one layer at a time into
 * what `T` holds, a closure's captures included -- a function type does not spell them, but the
 * value that carries the closures does.
 */

#pragma once

#include "camel/core/type/other.h"

#include <span>
#include <string>

namespace camel::core::type {

class RefType final : public OtherType {
  public:
    /// The bare reference: a reference whose content type the program did not state.
    static RefType *get();
    /// Anonymous `T&`, one object per content type: compared structurally.
    static RefType *of(Type *content);
    /// Named `type X& = T`, `type X&`, or `type X& of P`. `resourceName` is the qualified name the
    /// declaration gives the handle; `owner` is the `P` of a derived reference, or null.
    static RefType *named(const std::string &resourceName, Type *content, Type *owner);
    static bool is(const Type *type) { return type != nullptr && type->code() == get()->code(); }
    static const RefType *as(const Type *type) {
        return is(type) ? static_cast<const RefType *>(type) : nullptr;
    }

    /// The type `T` of the box's content, or null when it is written without one.
    Type *contentType() const { return paramCount_ == 1 ? params_[0] : nullptr; }
    /// Whether this reference type has a name of its own (`type X&`).
    bool isNamed() const { return !resourceName_.empty(); }
    /// The qualified name a named reference type is identified by; empty for an anonymous one.
    const std::string &resourceName() const { return resourceName_; }
    /// The owning reference type of `type X& of P`, or null.
    Type *ownerType() const { return owner_; }

    /// A reference is a state its operations change: a handle type, one resource per value. An
    /// anonymous `T&` is named `state::Ref` in a signature's `uses` clause; a named reference is
    /// named by its declaration (`main::Counter`), the way a named reference type is.
    bool isResourceHandle() const override { return true; }
    std::string resourceHandleName() const override {
        return resourceName_.empty() ? std::string("state::Ref") : resourceName_;
    }

    /// The content type is an anonymous reference's one argument, so `T&` against `int&` binds `T`.
    /// A named reference has no arguments at a use: `Counter` is the whole name.
    bool typeArguments() const override { return resourceName_.empty(); }

    std::string toString() const override;
    std::string mangle() const override;
    Type *clone(bool deep = false) const override;
    Type *unify(Type *other) const override;
    bool equals(Type *other) const override;
    CastSafety castSafetyFrom(Type *source) const override;
    bool assignableFrom(Type *source) const override;
    OtherType *cloneWithParams(std::span<Type *const> params) const override;
    Type *cloneWithArguments(std::span<const TypeArgument> arguments, std::string &error)
        const override;

  private:
    RefType(TypeCode code, Type *content, std::string resourceName, Type *owner);
    std::string resourceName_;
    Type *owner_ = nullptr;
};

} // namespace camel::core::type