// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Derivative registry (see derivative.h).
 */

#include "camel/core/derivative.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <format>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace camel::core {

vjp_node_t VjpBuilder::addStaticFloat(double value) {
    return addStatic(rtdata::toSlot<rtdata::Float64>(value), type::Type::Float64());
}

vjp_node_t VjpBuilder::addAccess(vjp_node_t aggregate, size_t index) {
    (void)aggregate;
    (void)index;
    throw std::logic_error("VjpBuilder::addAccess is not implemented by this builder");
}

void noGradient(VjpBuilder &builder, const VjpCall &call) {
    (void)builder;
    (void)call;
}

DerivativeRegistry &DerivativeRegistry::instance() {
    static DerivativeRegistry registry;
    return registry;
}

std::vector<std::string> DerivativeRegistry::tangentSpaceDescriptions() const {
    std::shared_lock lock(mutex_);
    std::vector<std::string> lines;
    for (const auto &[code, spaces] : tangents_) {
        for (const TangentSpace &space : spaces) {
            lines.push_back(std::format(
                "code={} owns={} add={}",
                static_cast<int>(code),
                space.owns == nullptr ? "all" : "subset",
                space.addUri));
        }
    }
    // One order, whatever the map did: the readers are diagnostics and tests.
    std::sort(lines.begin(), lines.end());
    return lines;
}

void DerivativeRegistry::setRule(std::string_view uri, VjpRule rule) {
    // The module writes the operator's name; the map is keyed by the operator, which is what a
    // reader holds when it stands at a node (camel/core/operator_record.h: a rule's key "is an
    // OperId like every other key in this file -- never the URI text a rule happens to be named
    // after"). Interning here is what makes the two meet, including for a rule registered before
    // the operator was first mentioned.
    const OperId id = OperatorTable::instance().intern(uri);
    std::unique_lock lock(mutex_);
    rules_.insert_or_assign(id, rule);
}

VjpRule DerivativeRegistry::findRule(OperId id) const {
    std::shared_lock lock(mutex_);
    auto it = rules_.find(id);
    return it == rules_.end() ? nullptr : it->second;
}

void DerivativeRegistry::setTangentSpace(type::TypeCode code, TangentSpace space) {
    std::unique_lock lock(mutex_);
    auto &spaces = tangents_[code];
    // One entry per owner, replaced in place. The registry is one per process: a second `Context`
    // registers the core's spaces again, and a module registers its own once, so an owner's entry
    // is replaced rather than the whole code cleared -- clearing takes a module's subset entry (a
    // narrower `owns`) with it, and those values then fall back to the generic space for the rest
    // of the process. Replacement keeps the registration order the lookup reads.
    for (TangentSpace &existing : spaces) {
        if (existing.owns == space.owns) {
            existing = std::move(space);
            return;
        }
    }
    spaces.push_back(std::move(space));
}

const TangentSpace *DerivativeRegistry::findTangentSpace(const type::Type *type) const {
    if (type == nullptr) {
        return nullptr;
    }
    std::shared_lock lock(mutex_);
    auto it = tangents_.find(type->code());
    if (it == tangents_.end()) {
        return nullptr;
    }
    // The last space that owns the value: a module that claimed a subset of a shared code is
    // registered after the code's own space, and its values are the ones it answers for.
    for (auto space = it->second.rbegin(); space != it->second.rend(); ++space) {
        if (space->owns == nullptr || space->owns(type)) {
            return &*space;
        }
    }
    return nullptr;
}

void DerivativeRegistry::setDiscretePredicate(
    type::TypeCode code, bool (*predicate)(const type::Type *)) {
    std::unique_lock lock(mutex_);
    discrete_.insert_or_assign(code, predicate);
}

bool DerivativeRegistry::isDiscrete(const type::Type *type) const {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case type::TypeCode::Int32:
    case type::TypeCode::Int64:
    case type::TypeCode::Bool:
        return true;
    default:
        break;
    }
    std::shared_lock lock(mutex_);
    auto it = discrete_.find(type->code());
    return it != discrete_.end() && it->second(type);
}

// ---------------------------------------------------------------- tangent types

using type::ArrayType;
using type::StructType;
using type::StructTypeFactory;
using type::TupleType;
using type::Type;
using type::TypeCode;

namespace {

/// Who the answer is for. This -- and not the aggregate's shape -- is what the two questions
/// differ by: "the distinction is who it is for, not struct or tuple". `User` is the gradient of
/// a parameter the user differentiates;
/// `Machinery` is a value the transform carries itself, which the user never sees.
enum class Audience { User, Machinery };

Type *computeTangent(Type *primal, Audience audience);

/// The element at `index` of an aggregate: a struct's field, a tuple's element.
Type *elementAt(Type *aggregate, size_t index) {
    return aggregate->code() == TypeCode::Struct
               ? tt::as_ptr<StructType>(aggregate)->typeAt(index)
               : tt::as_ptr<TupleType>(aggregate)->typeAt(index);
}

/// Whether the tangent the *machinery* carries for `aggregate` keeps element `index`: the
/// machinery's own question, "does this value need a gradient", not the language's. A member
/// whose gradient is zero whatever the program does (a discrete one) needs no channel, and
/// neither does a function or any other member with no tangent of its own. A struct and a tuple
/// answer by the same rule -- they are the same kind of aggregate to the transform -- and a
/// member's shape is not what decides.
bool keepsInTangent(Type *aggregate, size_t index) {
    return computeTangent(elementAt(aggregate, index), Audience::Machinery) != nullptr;
}

Type *computeTangent(Type *primal, Audience audience) {
    switch (primal->code()) {
    case TypeCode::Struct:
    case TypeCode::Tuple: {
        // One rule for both shapes. What decides how a member is treated is the audience: the
        // user's gradient keeps every member in its place, the machinery keeps only the members
        // that need a gradient.
        const bool isStruct = primal->code() == TypeCode::Struct;
        StructTypeFactory factory;
        std::vector<Type *> elements;
        size_t kept        = 0;
        bool everyKeptSame = true;
        for (size_t i = 0; i < aggregateSize(primal); ++i) {
            Type *member = elementAt(primal, i);
            Type *answer = computeTangent(member, audience);
            if (answer == nullptr) {
                if (audience == Audience::User) {
                    // A gradient is taken member by member, so one member without a gradient
                    // (`s: string`, a function) makes the aggregate itself have none.
                    return nullptr;
                }
                // The machinery drops it: the member carries no gradient, so nothing is lost.
                everyKeptSame = false;
                continue;
            }
            if (answer != member) {
                everyKeptSame = false;
            }
            if (isStruct) {
                factory.add(
                    std::string(tt::as_ptr<StructType>(primal)->fieldName(i)), answer);
            } else {
                elements.push_back(answer);
            }
            ++kept;
        }
        if (kept == 0) {
            // An aggregate with no member left carries nothing. (A struct with no field at all,
            // and a machinery aggregate whose every member is discrete, are both this.)
            return nullptr;
        }
        if (everyKeptSame) {
            // Every member's tangent is the member itself, in its own place, so the aggregate's
            // tangent *is* the aggregate -- the named struct a caller holds, and not a second type
            // with the same fields. The same reading an array takes below when its element's answer
            // is the element: a tangent space has the shape of the space it differentiates, and a
            // gradient of a struct is the struct (principle 12.1).
            return primal;
        }
        return isStruct ? static_cast<Type *>(factory.build())
                        : static_cast<Type *>(TupleType::create(std::move(elements)));
    }
    case TypeCode::Stream: {
        // The tangent of a stream is the array of its positions' tangents: a stream is a sequence
        // whose positions a consumer pulls one at a time, and a finite one has as many of them as
        // its producer's rounds (design principles 12.1). The tangent space is the element's
        // alone: the terminal is the value handed over when the stream ends, read through the
        // terminal port and not a position, so it is no part of the sequence's tangent. An element
        // without a tangent leaves the stream without one too.
        const auto *stream  = type::asStreamType(primal);
        Type *elem          = stream->elemType();
        Type *elementAnswer = elem ? computeTangent(elem, audience) : nullptr;
        if (elementAnswer == nullptr) {
            return nullptr;
        }
        return ArrayType::create(elementAnswer);
    }
    case TypeCode::Array: {
        const ArrayType *array = tt::as_ptr<ArrayType>(primal);
        Type *elem             = array->elemType();
        Type *elementAnswer    = elem ? computeTangent(elem, audience) : nullptr;
        // A numeric array is a tensor, and a tensor's tangent is a tensor of the same shape:
        // building it from the element's tangent -- the array of the elements' tangents -- leaves
        // out the extents of the value's own outermost dimension. `f32[2, 3]` came back as
        // `f32[]` that way, and that is what a loop over the array scattered its rounds' row
        // gradients into: the zero tangent and the scatter were typed one rank short of the array
        // they accumulate into, and the gradient was two uninitialized floats where the hand
        // adjoint is six ones
        // (test/cases/modules/autodiff/loop_grad_refuse_slice_iterable.cml, `shape(d)` was `[2]`
        // while the value is `[2, 3]`). The construction still answers for an array whose elements
        // are arrays *as values* -- a nested array, whose elements' tangents are arrays of their
        // elements' tangents -- and such an array is not a numeric array. Whether the elements have
        // an answer at all is still the element's answer, for the same audience: an array of
        // strings has none, and an array of integers has none *to the machinery* -- it must not be
        // handed one just because its element type is numeric (a discrete loop's state).
        if (isNumericArrayType(primal) && elementAnswer != nullptr) {
            return primal;
        }
        if (elementAnswer == nullptr) {
            // An array whose element has no answer has none of its own: its coproduct is
            // the elements' coproducts, and they are nothing.
            return nullptr;
        }
        // The tangent of an array is an array of the same shape: a tangent space has the shape of
        // the space it differentiates, and `gradientOf` compares the gradient of a parameter with
        // the parameter's own tangent type. An array of a tangent scalar that forgot the shape
        // (`ArrayType::create(tangent)`, one unknown extent) is the tangent of nothing but a rank-1
        // value, and made `nn::sgd` refuse a rank-2 parameter's gradient as a different type. The
        // element type of the value is always in its type, so the element's tangent is the only
        // thing to take: a kind that would state a tangent of its own states a whole tangent
        // *space* instead, and that is what the lookup below answers.
        return elementAnswer == elem ? const_cast<ArrayType *>(array)
                                     : array->withElementType(elementAnswer);
    }
    default:
        break;
    }
    const auto *space = DerivativeRegistry::instance().findTangentSpace(primal);
    if (space != nullptr) {
        return space->tangentType ? space->tangentType(primal) : primal;
    }
    if (audience == Audience::User && DerivativeRegistry::instance().isDiscrete(primal)) {
        // A number and a boolean are their own gradient, with the value zero: the gradient of such
        // a parameter is the parameter's own type (`with <n: int>` gets an `int` back, and a
        // discrete field of a model is kept in its place). The machinery drops these members
        // instead -- their gradient is zero whatever the program does -- so it does not ask this.
        return primal;
    }
    return nullptr;
}

} // namespace

namespace {

/// The answer of `computeTangent` for one audience, cached. A type is its structure (design
/// principles 7.2): the mapping is cached by canonical id, so `f32[n]` and `f32[m]` are one entry
/// and one answer, and a comparison of a gradient type with a parameter type never meets two
/// objects of one type. The two audiences keep separate tables, since one type answers two
/// different questions. A type the table does not hold is computed each time.
Type *cachedTangent(Type *primal, Audience audience) {
    if (primal == nullptr) {
        return nullptr;
    }
    const type::TypeId key = type::TypeTable::instance().canonicalId(primal);
    if (key == type::kNoTypeId) {
        return computeTangent(primal, audience);
    }
    static std::mutex mutex;
    static std::unordered_map<type::TypeId, Type *> forUser;
    static std::unordered_map<type::TypeId, Type *> forMachinery;
    auto &cache = audience == Audience::User ? forUser : forMachinery;
    {
        std::lock_guard lock(mutex);
        if (auto it = cache.find(key); it != cache.end()) {
            return it->second;
        }
    }
    Type *tangent = computeTangent(primal, audience);
    std::lock_guard lock(mutex);
    cache.emplace(key, tangent);
    return tangent;
}

} // namespace

std::optional<slot_t> zeroTangentConstantOf(const type::Type *type) {
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(type);
    if (space == nullptr) {
        return std::nullopt;
    }
    return space->zero;
}

std::optional<slot_t> discreteZeroSlot(const type::Type *type) {
    if (type == nullptr) {
        return std::nullopt;
    }
    // The builtin scalar codes, and only the ones a constant can state: a module type's discrete
    // zero is its own operator's, of the value's shape, and this function has no value to give.
    switch (type->code()) {
    case type::TypeCode::Int32:
        return rtdata::toSlot<int32_t>(0);
    case type::TypeCode::Int64:
        return rtdata::toSlot<int64_t>(0);
    case type::TypeCode::Bool:
        return rtdata::toSlot<bool>(false);
    default:
        return std::nullopt;
    }
}

std::string discreteZeroOperatorOf(const type::Type *type) {
    if (type == nullptr || type->code() != type::TypeCode::Array ||
        !DerivativeRegistry::instance().isDiscrete(type)) {
        return {};
    }
    const TangentSpace *space = DerivativeRegistry::instance().findTangentSpace(type);
    return space != nullptr ? space->zerosLikeUri : std::string();
}

bool isDiscreteScalarAggregate(const type::Type *type) {
    if (type == nullptr || !isAggregate(type)) {
        return false;
    }
    const size_t count = aggregateSize(const_cast<Type *>(type));
    for (size_t i = 0; i < count; ++i) {
        const Type *member = aggregateElement(const_cast<Type *>(type), i);
        if (!discreteZeroSlot(member).has_value() && !isDiscreteScalarAggregate(member)) {
            return false;
        }
    }
    return count != 0;
}

bool isTypedZeroSlot(const type::Type *type) {
    return discreteZeroSlot(type).has_value() || !discreteZeroOperatorOf(type).empty() ||
           isDiscreteScalarAggregate(type);
}

Type *gradientTypeOf(Type *parameter) {
    return cachedTangent(parameter, Audience::User);
}

Type *machineryTangentTypeOf(Type *primal) {
    return cachedTangent(primal, Audience::Machinery);
}

bool isAggregate(const Type *t) {
    return t != nullptr && (t->code() == TypeCode::Struct || t->code() == TypeCode::Tuple);
}

size_t aggregateSize(Type *aggregate) {
    return aggregate->code() == TypeCode::Struct ? tt::as_ptr<StructType>(aggregate)->size()
                                                 : tt::as_ptr<TupleType>(aggregate)->size();
}

Type *aggregateElement(Type *aggregate, size_t index) { return elementAt(aggregate, index); }

std::optional<size_t> gradientElementIndex(Type *aggregate, size_t index) {
    // Every member of an aggregate that has a gradient has one, and stands in its own place: the
    // grading is the same shape as the aggregate being graded. An aggregate with no gradient has
    // no positions at all.
    if (gradientTypeOf(aggregate) == nullptr || index >= aggregateSize(aggregate)) {
        return std::nullopt;
    }
    return index;
}

std::optional<size_t> machineryTangentElementIndex(Type *aggregate, size_t index) {
    if (!keepsInTangent(aggregate, index)) {
        return std::nullopt;
    }
    size_t position = 0;
    for (size_t i = 0; i < index; ++i) {
        if (keepsInTangent(aggregate, i)) {
            ++position;
        }
    }
    return position;
}

bool carriesGradient(Type *type) {
    if (type == nullptr || machineryTangentTypeOf(type) == nullptr) {
        return false;
    }
    if (const ArrayType *array = type::asArrayType(type)) {
        return carriesGradient(array->elemType());
    }
    if (type->code() == TypeCode::Stream) {
        // A stream carries a gradient exactly when its positions do: its tangent is the array of
        // their tangents, so the elements' answer is the whole question.
        return carriesGradient(type::asStreamType(type)->elemType());
    }
    if (isAggregate(type)) {
        for (size_t i = 0; i < aggregateSize(type); ++i) {
            if (machineryTangentElementIndex(type, i) &&
                carriesGradient(aggregateElement(type, i))) {
                return true;
            }
        }
        return false;
    }
    return DerivativeRegistry::instance().findTangentSpace(type) != nullptr;
}

} // namespace camel::core

camel::core::tangent_node_t camel::core::TangentBuilder::addAccess(tangent_node_t aggregate, size_t index) {
    (void)aggregate;
    (void)index;
    throw std::logic_error("TangentBuilder::addAccess is not implemented by this builder");
}

camel::core::tangent_node_t camel::core::TangentBuilder::addStaticFloat(double value) {
    return addStatic(rtdata::toSlot<rtdata::Float64>(value), type::Type::Float64());
}
