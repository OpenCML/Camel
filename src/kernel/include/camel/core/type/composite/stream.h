// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/type/composite/composite.h"

namespace camel::core::type {

class FunctionType;

/**
 * Immutable StreamType: `T..` (design principles 5.4), the elements of `T` that arrive one
 * after another — a sequence produced on demand, possibly endless.
 *
 * `T..` is a type of its own, not the open-rank array `T[..]`: `T[..]` is an array whose extents
 * are a prefix, and all its elements exist at once; `T..` is a stream. The suffix is read left to
 * right, without a case for each combination: `T?..` is `(T?)..`, `T!..` is `(T!)..`, `T[3]..` is
 * the stream of `T[3]`, `T[..]..` is the stream of the open-rank array, and `T..?` is the possibly
 * absent stream. The one restriction comes from what a container holds: its element count is
 * fixed when it is built, while a stream's elements arrive as the place that consumes it reads
 * them, so a stream cannot be the element of an array, a map or a set, and the builder that builds
 * the container says so (SemanticDiag::StreamInContainer).
 *
 * Interned: one element type gives one object, so `T..` is one type however it is reached —
 * written as a suffix, named by a `type` alias, instantiated from a generic signature, or read
 * back from a graph. Equality, overload selection, `#impl` signature agreement and every
 * printed form follow from that one object.
 *
 * A stream is a value, and it is a recipe and nothing else. What a value of `T..` holds is the
 * construct that makes the elements (`RegionStream`) or the elements already made
 * (`SequenceStream`), and a consumption of it is opened from that recipe and belongs to the run
 * that pulls it (design principles 5.4; `camel/core/exec/stream_activity.h`). `T..` is not a
 * function and holds no function value: a stream is read by a `for` over it, never by calling it.
 * The step signature an earlier encoding had survives only as `stepType()`, a helper its last
 * readers still name, and it enters no type relation any more.
 *
 * So a stream is written in a signature, passed and returned, and it has a runtime representation
 * of its own (`camel/core/rtdata/stream.h`): a value of this type is a recipe, and nothing else is
 * one. `T..` accepts `T..`, and also the two values the language lets enter a stream position (an
 * array along its first dimension and a `Range`, front end insertion nodes); nothing enters it by
 * conversion.
 */
class StreamType : public CompositeType {
  public:
    // Direct construction is forbidden; use create.
    StreamType(const StreamType &)            = delete;
    StreamType &operator=(const StreamType &) = delete;

    /// `T..`: one interned object per element type.
    static StreamType *create(Type *elemType);

    /// The type of one element of the stream.
    Type *elemType() const { return elemType_; }

    /// `() => (T, T..)?`: the signature of one pull, as the second encoding spelled the value of a
    /// stream. It is **no longer the value of `T..`** and no longer what a value enters a stream
    /// position by (see the class comment and `assignableFrom`); what is left are its readers --
    /// `buildStreamLoop`'s old machine, `defunctionalize`, `jvp`, the `std::cpp` walk and the
    /// selftest -- and the signature goes with the last of them. Nothing
    /// new may be written against it.
    FunctionType *stepType() const;

    virtual Type *resolve(const type_vec_t &typeList) const override;
    virtual bool resolved() const override;
    virtual std::string toString() const override;
    virtual std::string mangle() const override;
    virtual Type *clone(bool deep = false) const override;
    virtual bool equals(Type *type) const override;
    virtual Type *unify(Type *other) const override;
    /// The widening a `var` binding needs: the element widens, the stream stays a stream.
    virtual Type *widened() const override;
    virtual bool castEntersFrom(Type *sourceType) const override;
    virtual CastSafety castSafetyFrom(Type *sourceType) const override;
    virtual bool assignableFrom(Type *sourceType) const override;
    /// A stream fixes no numeric type for a literal beside it: `x * 2.0` with `x: f32..` is not
    /// an operation on an element that has not arrived.
    virtual Type *literalOperandType() const override { return nullptr; }

  private:
    // Private constructor: called by create.
    explicit StreamType(Type *elemType) : CompositeType(TypeCode::Stream), elemType_(elemType) {}

    /// Interned construction.
    static StreamType *make(Type *elemType);

    Type *elemType_ = nullptr;
};

} // namespace camel::core::type
