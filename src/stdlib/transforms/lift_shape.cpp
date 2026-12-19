// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The Lift type law (`lift.h`) and the signature readings it answers with.
 *
 * `jvp.cpp` includes the compiler's rule templates; `split.cpp` and `fold_loop.cpp` do not, and
 * `onnx`'s static archive pulls them through `foldLoopOf`. These functions read only types, so they
 * live in this translation unit, which includes no compiler header: the lift and a cut read the
 * same definitions, and linking `foldLoopOf` no longer pulls `jvp.cpp`.
 */

#include "jvp.h"
#include "lift.h"

#include "camel/core/derivative.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/utils/type.h"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::core::type::FunctionType;
using camel::core::type::param_vec_t;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

namespace {
camel::core::type::Type *emptyTupleType() { return camel::core::type::TupleType::create(); }
} // namespace

/// The lifted signature of `function`: the ordinary parameters and their tangents, and `F`'s own
/// `with` list.
///
///     (..ParamsOf<F>, ..Tangent<ParamsOf<F>>) => (ResultOf<F>, Tangent<ResultOf<F>>)
///
/// which is the declared `Jvp<F>` (`stdlib/types.cml`) read as a graph's ports, so the graph and
/// the type cannot drift apart, and `vjp(f)` can hand `split(jvp(f))<..ws>(..xs)` exactly the list
/// it declares.
///
/// **The two halves are values first, then tangents**: the k-th tangent is the
/// tangent of the k-th value by position rather than by arithmetic on the pairs, and the halves are
/// equal in length because `split` reads the seam at `count / 2` (`split.cpp#valuePortsOf`,
/// `#parameterOfPort`, `#tangentArgumentsOf`). `jvp(f)(2.0, 1.0)` passes two numbers, so the graph
/// reads two ports; handing the pair in as one tuple would need a node that takes it apart.
///
/// A `with` value keeps its place in the `with` list in every lift but one (the exception is
/// below): the top-level one `jvp(f)` answers, and the `jvp_of_g` this transform writes for a call
/// it meets while lifting somebody else's body. A transform differentiates the ordinary parameters,
/// so a `with` value is a constant the lifted body reads and not a direction it receives: there is
/// no port in which a caller could hand one in, and no slot in the tangent half from which one
/// could be dropped. A `var` `with` parameter is a cell the body writes, listed as the variable it
/// is; the lift reads it and does not write it.
///
/// **A `with` value that moves is the exception, and it is a callee-only one.** `movingWith` is the
/// set of positions in the `with` list (bit `i` for the `i`-th) whose argument at a call site
/// carries a direction. Those `with` parameters are lifted as ordinary ones: they stand after the
/// declared parameters in both halves, so the direction goes in at a port like any other, and
/// `split` and `transpose` see a tangent where there is one. The rest keep their place in the
/// `with` list. `jvp(f)` itself takes no set (a caller of `jvp(f)` hands in no direction for a
/// weight, and `vjp` moves the weight to the parameter list first with `first_with_as_param`), so
/// its signature is the one above; a call site whose `with` argument moves lifts the callee for
/// that set, once per set.
///
/// A value with no tangent space -- the `n` of `xs[n]` -- keeps a *slot* in the tangent half as
/// `()`, for the reason a parameter does: the halves line up position by position, so a reader that
/// walks them together never has to know which values were left out. The empty slot is a place a
/// cotangent could be written with nothing to write in it. Giving such a parameter no slot at all
/// is the alternative, and it is refused: that makes the halves two lists of different lengths and
/// leaves the pairing to arithmetic. The slot is the rule.
FunctionType *liftSignature(FunctionType *function, uint32_t movingWith) {
    if (function == nullptr) {
        return nullptr;
    }
    // What a tangent's type is belongs to the value's type, not to this function: `tangentSpaceOf`
    // is the one answer (camel/core/tangent_space.h), and a float, an array of floats and a tuple
    // of them are each their own space. A result with no tangent space -- an `int`, a `string` --
    // has nothing to differentiate and is refused here, which is the same refusal as before for
    // every type that was refused, now asked once instead of written out per type.
    //
    // The result type is `Lift<ResultOf<F>>`, and that shape has **one** computation
    // (`liftedShapeOf` above): a result whose components all have tangent spaces lifts to the pair
    // `(result, Tangent<result>)` exactly as before, and a result that holds a function lifts by
    // component -- the function member to its own lifted self, through this same function one level
    // down. Nothing here names a type: the law does.
    Type *lifted = liftedShapeOf(function->exitType()).type;
    if (lifted == nullptr) {
        return nullptr;
    }
    // The value half, in the order a call passes it: the ordinary parameters, and nothing else.
    std::vector<Type *> values;
    values.reserve(function->normTypesCount());
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        values.push_back(function->normTypeAt(i));
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if ((movingWith >> i & 1U) != 0) {
            values.push_back(function->withTypeAt(i));
        }
    }
    // Every value becomes two parameters, the value and its tangent, in the two halves described
    // above.
    camel::core::type::param_vec_t params;
    for (camel::core::type::Type *type : values) {
        params.emplace_back(type, false);
    }
    for (camel::core::type::Type *type : values) {
        // The tangent half is the **user's** tangent (`gradientTypeOf`, principle 9.9), not the
        // machinery's space: a number and a boolean keep their own type at zero, because a space
        // that exists is not the same statement as a space with a place to accumulate in, and
        // `Lift<T>` is `(T, Tangent<T>)`. The slot is given even when no rule writes in it -- the
        // halves must stay two lists of one length -- and what it is typed is the law's answer.
        camel::core::type::Type *const tangent =
            camel::core::gradientTypeOf(const_cast<camel::core::type::Type *>(type));
        params.emplace_back(tangent != nullptr ? tangent : emptyTupleType(), false);
    }
    if (params.empty()) {
        return nullptr;
    }
    // The `with` list, in the declaration's order and of its own type: the body reads a weight
    // through a port, and a lifted graph that listed no `with` port would have nowhere for the
    // captured value to enter by.
    camel::core::type::param_vec_t withs;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        camel::core::type::Type *withType = function->withTypeAt(i);
        if (withType == nullptr) {
            return nullptr;
        }
        if ((movingWith >> i & 1U) != 0) {
            continue;
        }
        if (function->withIsVarAt(i)) {
            if (camel::core::type::Type *value = camel::core::type::valueTypeOf(withType)) {
                withType = value;
            }
        }
        withs.emplace_back(withType, false);
    }
    // The lifted graph does what the original does to the outside world, so it publishes the same
    // effects: an effectful function's lift is an effectful function (otherwise the run time treats
    // its print as an effect nothing depends on and does not execute it).
    FunctionType *const liftedType =
        FunctionType::create(withs, params, lifted)->withResources(function->resources());
    // The lift is an instance of the `Jvp` type function; the application is part of the type's
    // identity, not of its structure. An open signature has no identity to attach yet.
    if (function->isOpen()) {
        return liftedType;
    }
    Type *argument = function;
    return liftedType->withNominalApplication("Jvp", std::span<Type *const>(&argument, 1));
}

/// The signature `jvp(f)` has: `f`'s `with` list stays `f`'s own, so this answer and the declared
/// `Jvp<F>` (`stdlib/types.cml`) are one type -- which is what `vjp(f)` forwards to
/// `split(jvp(f))<..ws>(..xs)`.
FunctionType *jvpSignature(FunctionType *function) { return liftSignature(function); }

/// A helper variant's signature: the values tuple and the tangents tuple in, the helper's result
/// out. `function` is the call's value-only projection, so its ordinary parameters are the values
/// the helper reads and its result is the helper's result. The `with` list keeps the projection's
/// own captures, and a value with no tangent space keeps an empty slot so the two tuples line up.
FunctionType *jvpTangentSignature(FunctionType *function) {
    if (function == nullptr || function->isOpen()) {
        return nullptr;
    }
    std::vector<Type *> values;
    values.reserve(function->normTypesCount());
    std::vector<Type *> tangents;
    tangents.reserve(function->normTypesCount());
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        Type *value = function->normTypeAt(i);
        values.push_back(value);
        Type *const tangent = camel::core::gradientTypeOf(value);
        tangents.push_back(tangent != nullptr ? tangent : emptyTupleType());
    }
    param_vec_t params;
    params.emplace_back(TupleType::create(values), false);
    params.emplace_back(TupleType::create(tangents), false);
    param_vec_t withs;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        Type *withType = function->withTypeAt(i);
        if (withType == nullptr) {
            return nullptr;
        }
        if (function->withIsVarAt(i)) {
            if (Type *value = camel::core::type::valueTypeOf(withType)) {
                withType = value;
            }
        }
        withs.emplace_back(withType, false);
    }
    FunctionType *const signature = FunctionType::create(withs, params, function->exitType())
                                        ->withResources(function->resources());
    Type *argument                = function;
    return signature->withNominalApplication("JvpTangent", std::span<Type *const>(&argument, 1));
}

/// `Lift<T>`, the law `lift.h` states. Its three cases are the whole of it, and every shape a
/// lifted graph is written with -- a call's answer, a projection's type, a tuple's type, the exit's
/// type, and the shape a cut is willing to cut (`split.cpp`) -- is read from here, so a site that
/// needs to know whether a component is a function asks this, not a kind test of its own.
///
/// The function case answers `liftSignature`, which is the *same* function the lifted signature of
/// a callee is built by: `Lift<F>` for a function `F` is exactly the signature `jvp(F)` has. Mutual
/// with `liftSignature` (which asks this of a function's exit type); both are declared in `lift.h`
/// before either is defined.
LiftedShape liftedShapeOf(Type *type) {
    LiftedShape shape;
    if (type == nullptr) {
        return shape;
    }
    // The tangent a caller receives is the user's answer (design principles 9.9): a number
    // or a boolean is its own tangent, with the value zero. The machinery's narrower answer
    // is what the graph walk below uses, not what the lifted signature promises.
    camel::core::type::Type *space = camel::core::gradientTypeOf(type);
    if (space != nullptr) {
        shape.type = TupleType::create(std::vector<Type *>{type, space});
        shape.pair = true;
        return shape;
    }
    // No tangent space: a function or a tuple. A function's lift is its lifted signature, and a
    // tuple's is the tuple of its members' lifts -- the law applied to each member.
    if (type->code() == camel::core::type::TypeCode::Function) {
        shape.type = liftSignature(tt::as_ptr<FunctionType>(type));
        return shape;
    }
    if (type->code() != camel::core::type::TypeCode::Tuple) {
        return shape;
    }
    const auto *tuple = static_cast<const TupleType *>(type);
    std::vector<Type *> members;
    members.reserve(tuple->size());
    for (size_t index = 0; index < tuple->size(); ++index) {
        const LiftedShape member = liftedShapeOf(const_cast<Type *>(tuple->typeAt(index)));
        if (member.type == nullptr) {
            // A member the law does not answer for (a `bool` beside a function) leaves the whole
            // tuple unanswerable, rather than answering a tuple with a hole in it.
            return LiftedShape{};
        }
        members.push_back(member.type);
    }
    shape.type = TupleType::create(std::move(members));
    return shape;
}

/// One member of a lifted answer, read back (`lift.h` states the rule, and why it is unambiguous).
/// A reading of types only: it builds no node, takes no graph, and nothing calls it yet -- it is
/// the piece a component-wise cut needs before it can ask "is this member a value or a tangent?" of
/// `Lift<R>`, which is the only thing a cut holds.
LiftedMember liftedMemberOf(Type *member) {
    LiftedMember read;
    if (member == nullptr) {
        return read;
    }
    if (member->code() == camel::core::type::TypeCode::Function) {
        // A function component: `m` *is* `Lift<F>` for the source function `F`, and the forward
        // side keeps it as it stands -- a lifted function is a value. No tangent: a function is not
        // a vector space, and lifting the function component leaves that standing.
        read.forward = member;
        read.value   = false;
        return read;
    }
    if (member->code() != camel::core::type::TypeCode::Tuple) {
        return read;
    }
    const auto *pair = static_cast<const TupleType *>(member);
    if (pair->size() != 2) {
        return read;
    }
    Type *value   = const_cast<Type *>(pair->typeAt(0));
    Type *tangent = const_cast<Type *>(pair->typeAt(1));
    if (value == nullptr || tangent == nullptr) {
        return read;
    }
    // A value component is `(ti, Tangent<ti>)` **exactly**: the second half is the first half's
    // gradient type and nothing else. A member whose second half is not that gradient is not a form
    // `Lift` writes, so the law does not answer for it -- which is the refusal, not a guess. The
    // gradient is the type law's answer about the value (`gradientTypeOf`, design principles 9.9: a
    // tangent has the shape of the value it differentiates), so a value that is its own tangent
    // space and a value whose gradient keeps every member in its own place are both read here.
    camel::core::type::Type *const gradient =
        camel::core::gradientTypeOf(const_cast<camel::core::type::Type *>(value));
    if (gradient == nullptr || !gradient->equals(const_cast<camel::core::type::Type *>(tangent))) {
        return read;
    }
    read.forward = value;
    read.tangent = tangent;
    read.value   = true;
    return read;
}

/// The operator's own signature, `(f: F) => Lift<F>`; null when `F` has no forward transform. It is
/// the **one** spelling of that type: the lift writes its `jvp(v)` node with it, and a cut writes
/// its `jvp(lin)` node with it, so neither can drift from the other or from the resolver
/// (`jvp_operator.cpp#jvpOperatorSignature` builds the same shape from the same law).
FunctionType *liftedOperatorType(FunctionType *function) {
    FunctionType *lifted = jvpSignature(function);
    if (lifted == nullptr) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(lifted);
    return factory.build();
}

} // namespace camel::transforms
