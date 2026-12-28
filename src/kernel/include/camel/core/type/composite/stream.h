// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/resource_semantics.h"
#include "camel/core/type/composite/composite.h"

namespace camel::core::type {

/**
 * Immutable StreamType: `T..` (design principles 5.1), the elements of `T` that arrive one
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
 * The types a stream's consumption reaches are part of its type, the way a function type's clause
 * is (docs/reference/streams.cn.md 4; design principles 3.3): `T.. uses fs` is the stream of `T`
 * whose producer reads or writes `fs` while a consumer pulls it, and a consumer's footprint
 * includes that resource. The clause is the type's own, not a term the consumer adds at the call:
 * `T..` is an open position and `T.. uses fs` names what pulling it reaches.
 *
 * Interned: one element type and one resource signature give one object, so `T..` is one type
 * however it is reached — written as a suffix, named by a `type` alias, instantiated from a generic
 * signature, or read back from a graph. Equality, overload selection, `#impl` signature agreement
 * and every printed form follow from that one object.
 *
 * A stream is a value, and it is a recipe and nothing else. What a value of `T..` holds is the
 * construct that makes the elements (`RegionStream`) or the elements already made
 * (`SequenceStream`), and a consumption of it is opened from that recipe and belongs to the run
 * that pulls it (design principles 5.3; `camel/core/exec/stream_activity.h`). `T..` is not a
 * function and holds no function value: a stream is read by a `for` over it, never by calling it.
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

    /// `T..`: one interned object per element type, resource signature and terminal type.
    static StreamType *create(Type *elemType);
    static StreamType *create(Type *elemType, const sem::ResourceSignature &resources);
    static StreamType *
    create(Type *elemType, const sem::ResourceSignature &resources, Type *terminalType);

    /// The type of one element of the stream.
    Type *elemType() const { return elemType_; }

    /// The type of the value the stream hands over when it reaches its normal end, or null when
    /// the type does not state one (a written `T..`, a function signature). The surface spelling
    /// of a stream does not change: the terminal is part of the type's identity, not a suffix.
    Type *terminalType() const { return terminalType_; }
    bool hasTerminal() const { return terminalType_ != nullptr; }

    /// The resources pulling this stream reaches (`T.. uses fs`); an empty Generic signature is
    /// the open `T..`, whose consumers are conservative about what the pull reaches.
    const sem::ResourceSignature &resources() const { return resources_; }
    /// The same stream with the resources a position fixes (the instantiation of a `T..` position
    /// by a stream whose own type names them).
    StreamType *withResources(const sem::ResourceSignature &resources) const {
        return create(elemType_, resources, terminalType_);
    }
    /// The same stream with the terminal a position or a construct gives it.
    StreamType *withTerminal(Type *terminalType) const {
        return create(elemType_, resources_, terminalType);
    }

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
    StreamType(Type *elemType, const sem::ResourceSignature &resources, Type *terminalType)
        : CompositeType(TypeCode::Stream), elemType_(elemType), resources_(resources),
          terminalType_(terminalType) {}

    /// Interned construction.
    static StreamType *
    make(Type *elemType, const sem::ResourceSignature &resources, Type *terminalType);

    Type *elemType_ = nullptr;
    sem::ResourceSignature resources_;
    Type *terminalType_ = nullptr;
};

/// `type` as a stream type, or nullptr when it is not a stream.
const StreamType *asStreamType(const Type *type);
StreamType *asStreamType(Type *type);

/// The stream type a position writes: the elements and resources of `declared`, with the terminal
/// the value's own stream type carries. A written `T..` narrows how the value is read; the value
/// node keeps the terminal its producer gave it so the step that consumes it can still see the
/// end. A value whose own type states no terminal is read with the one the declaration states.
/// `resources`, when given, replaces the declaration's (a return whose open resources were filled).
inline StreamType *narrowStreamByDeclaration(
    const StreamType *declared, const StreamType *value,
    const sem::ResourceSignature *resources = nullptr) {
    if (declared == nullptr) {
        return nullptr;
    }
    Type *terminal = value != nullptr && value->terminalType() != nullptr
                         ? value->terminalType()
                         : declared->terminalType();
    return StreamType::create(
        declared->elemType(),
        resources != nullptr ? *resources : declared->resources(),
        terminal);
}

} // namespace camel::core::type
