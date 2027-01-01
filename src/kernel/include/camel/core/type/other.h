// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/extent.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace camel::core::data {
class Data;
}

namespace camel::core::type {

/// One argument of a parameterised type as it is written between `<` and `>`: a type
/// (`f32[..]`), a compile-time constant (`f32[3, 4]`), or a list of extents over
/// dimension names (`f32[n, 3]`). Exactly one member is set.
///
/// The core array type and the module types both take arguments; this is the one shape of an
/// argument, so `Type::applyArguments` can be the only entry point a type expression uses.
struct TypeArgument {
    Type *type = nullptr;
    std::shared_ptr<data::Data> data;
    /// An argument whose extents are linear forms over dimension names bound by the signature
    /// (design principles 7.4). A type that gives its extents a meaning reads this; a constant
    /// argument without names stays a `data`.
    std::shared_ptr<const std::vector<ExtentForm>> extents;
};

class OtherTypeRegistry {
  public:
    static TypeCode registerType(const std::string &typeName, TypeFlag flags);

    static std::string getTypeName(TypeCode code);

  private:
    static std::unordered_map<std::string, TypeCode> registry;
    static std::unordered_map<TypeCode, std::string> reverseRegistry;
    static std::mutex mtx;
    static std::atomic<uint32_t> counter;
};

/** Allow external modules (for example python.cmo) to register Other types without directly
 * depending on OtherTypeRegistry's static data and risking link failures. */
TypeCode registerOtherType(const std::string &typeName, TypeFlag flags);

class OtherType : public Type {
  public:
    OtherType() = delete;
    explicit OtherType(TypeCode code) : Type(code), paramCount_(0), params_(nullptr) {}
    virtual ~OtherType() noexcept = default;

    std::string typeName() const;

    /// The type's text in the identity form (`typeIdentityText`, camel/core/type/text.h): the
    /// spelling `toString` writes with every type argument named by that identity text, so that two
    /// types whose argument is a named type of two different modules do not read alike. A type
    /// whose text states no other type is its `toString`.
    virtual std::string identityText() const { return toString(); }

    size_t paramCount() const { return paramCount_; }
    Type *const *params() const { return params_; }
    std::span<Type *const> paramsSpan() const {
        return params_ ? std::span<Type *const>(params_, paramCount_) : std::span<Type *const>();
    }

    // A module type constructor may normalize to an ordinary structural type: a module's wrapper
    // over a tree stays a tree, each leaf wrapped in that module's own leaf type, rather than
    // becoming an opaque wrapper.
    virtual Type *cloneWithParams(std::span<Type *const> params) const = 0;
    /// The type `Name<args...>` denotes, arguments in source order. A type that gives its
    /// constant arguments a meaning overrides this; the default accepts type arguments only
    /// (and hands them to cloneWithParams). Returns nullptr with `error` set when the arguments
    /// are not ones the type accepts; the compiler reports that at the type expression.
    virtual Type *
    cloneWithArguments(std::span<const TypeArgument> arguments, std::string &error) const;

    /// Whether the arguments of this type are plain types and nothing else (`Map<K, V>`), as
    /// opposed to arguments the type gives a meaning of its own (`f32[3]`).
    /// When true, a type variable may be written among them, and the type-variable algebra
    /// (typevar.h) substitutes and binds through params() with cloneWithParams.
    virtual bool typeArguments() const { return false; }

    /// Whether a value of this type is a handle: one resource per value, named by the type, which
    /// a signature can name in its `uses` clause (design principles 3.3). A module type that is
    /// a state edits change (a transaction) says so; the name is the module and the type.
    virtual bool isResourceHandle() const { return false; }
    virtual std::string resourceHandleName() const { return {}; }

    /// Whether a value of this type is a handle of a graph: one resource per value, read by a
    /// view or an edit block and good only for as long as that block runs
    /// (`docs/design/graph-editing/edit.cn.md` 2). The graph module's handle type says so; a type
    /// that holds a graph handle without being one is not a handle itself (`containsGraphHandle`
    /// asks about the whole type). Which types are graph handles is the type's own answer, not its
    /// name.
    virtual bool isGraphHandle() const { return false; }

    /// Whether a value of this type is a draft: the graph handle an edit block opens on a
    /// function and commits (`Draft<F>`), whose own fields -- the exit node and the parameter
    /// ports -- an edit block reads and writes by path assignment. A published graph's handle is
    /// a graph handle and not a draft. Which types are drafts is the type's own answer, not its
    /// name: the compiler asks this one question where it reads or writes a draft's field, and
    /// the graph module's field operators ask the same of the draft they are handed.
    virtual bool isGraphDraft() const { return false; }

    /// The type as a program writes it, for diagnostics that suggest source text (`x as T`).
    /// toString() is the default; a type whose printed form is not its source form overrides.
    virtual std::string spelling() const { return toString(); }

    /// A module type states no extents of its own unless it overrides this; the core array type
    /// carries its dimensions on `ArrayType`.
    bool extentForms(std::vector<ExtentForm> &out) const override {
        (void)out;
        return false;
    }
    /// No extents, so nothing to substitute. A type that carries extents overrides this.
    const Type *withExtentValues(const ExtentValues &values, const ExtentPacks &packs) const override {
        (void)values;
        (void)packs;
        return nullptr;
    }
    /// `Name<args...>` for a module type: what its arguments mean is the type's business, and
    /// `cloneWithArguments` is where each kind of module type states it.
    const Type *
    applyArguments(std::span<const TypeArgument> arguments, std::string &error) const override;

    virtual std::string toString() const override                      = 0;
    virtual std::string mangle() const override                        = 0;
    virtual Type *clone(bool deep = false) const override              = 0;
    virtual bool equals(Type *type) const override                     = 0;
    virtual CastSafety castSafetyFrom(Type *sourceType) const override = 0;
    virtual bool assignableFrom(Type *sourceType) const                = 0;

  protected:
    OtherType(TypeCode code, size_t paramCount, Type **params)
        : Type(code), paramCount_(paramCount), params_(params) {}

    /** Helper for subclass cloneWithParams: allocate in permSpace and copy the params array,
     *
     * returning the new pointer. */
    static Type **copyParams(std::span<Type *const> params);

  protected:
    size_t paramCount_;
    Type **params_;
};

/// Whether `type` is a draft handle (`Draft<F>`). The answer is the type's own (`OtherType::
/// isGraphDraft`), never its name or a kind: a draft and a published graph are one handle kind,
/// and only a draft has the fields (`d.exit`, `d.ports`) the compiler reads and writes and the
/// graph module's field operators read and write. The checker, the graph builder and the field
/// operators ask this one function.
inline bool isGraphDraftType(const Type *type) {
    return type != nullptr && type->isOtherType() &&
           static_cast<const OtherType *>(type)->isGraphDraft();
}

/// Whether `type` is or holds a graph handle: a value of the graph module's handle type, or a
/// type built from one -- a tuple or record field (named records by their fields), an array
/// element, a stream's element or terminal value, a function's parameters (with and ordinary) or
/// result, the content of a reference, a field of an enum variant, an argument of a module type.
/// Which types are handles is the type's own answer (`OtherType::isGraphHandle`), so the graph
/// module's types decide it once and the checker and builder ask the same question. Visited types
/// are remembered, so a type that reaches itself ends the walk instead of recursing forever.
bool containsGraphHandle(const Type *type);

} // namespace camel::core::type
