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

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/derivative.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/reachable.h"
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
using camel::core::type::TypeValue;

namespace {
camel::core::type::Type *emptyTupleType() { return camel::core::type::TupleType::create(); }

bool isEmptyTuple(const camel::core::type::Type *place) {
    if (place == nullptr || place->code() != TypeCode::Tuple) {
        return false;
    }
    const auto *tuple = tt::as_ptr<TupleType>(const_cast<camel::core::type::Type *>(place));
    return tuple != nullptr && tuple->size() == 0;
}
} // namespace

camel::core::type::Type *liftTangentOf(camel::core::type::Type *value) {
    if (value == nullptr) {
        return emptyTupleType();
    }
    camel::core::type::Type *const tangent = camel::core::gradientTypeOf(value);
    if (tangent == nullptr) {
        return emptyTupleType();
    }
    // The slot is the user's tangent where a caller can fill it: a value with a tangent space of
    // its own, an aggregate that moves member by member, or a discrete value whose zero the walk
    // can write (`isTypedZeroSlot`: a number, a boolean, a discrete array, an aggregate of those,
    // or an aggregate with a nullable tuple of them such as `Range`). A discrete value's tangent
    // only holds its place and no rule reads its content, so a nullable field is filled with none.
    // A value whose zero cannot be written has no direction to hand in, and its slot is the empty
    // tuple the same law gives a function; the declaration and the call then name one type.
    if (camel::core::tangentSpaceOf(value).hasSpace() || camel::core::hasPartialTangent(value) ||
        camel::core::isTypedZeroSlot(value)) {
        return tangent;
    }
    return emptyTupleType();
}

/// The type a value has in a lifted function's **value** place: a function is carried as its
/// lifted self (`liftedShapeOf`, the same law a lifted closure has), because a call of a lifted
/// function hands its lifted closure where the source handed the function. A value of any other
/// type is its own value -- its tangent, when it has one, travels in the tangent place beside it.
/// A function the law answers nothing for keeps its own type.
camel::core::type::Type *liftedValueTypeOf(camel::core::type::Type *type) {
    if (type != nullptr && type->code() == TypeCode::Function) {
        Type *const lifted = liftedShapeOf(type).type;
        return lifted != nullptr ? lifted : type;
    }
    return type;
}

/// The source-world type of value place `i` of a lifted signature: the original function's own
/// parameter type, which the `Jvp`/`JvpTangent` label names. A lifted signature types a function
/// value place by the value's lifted self, because lifted code holds the lifted closure there; a
/// `split` half is written in the source world and takes the value the source holds, so it types
/// the place by this answer. A signature that names no lifted function has no other world and keeps
/// its own place.
camel::core::type::Type *sourceValueTypeAt(camel::core::type::FunctionType *lifted, size_t i) {
    if (lifted == nullptr) {
        return nullptr;
    }
    if (isLiftedCalleeType(lifted)) {
        if (const auto layout = liftedCallLayoutOf(lifted, lifted->normTypesCount());
            layout.has_value() && layout->valuesFunction != nullptr) {
            const FunctionType *source = layout->valuesFunction;
            if (i < source->normTypesCount()) {
                return const_cast<Type *>(source->normTypeAt(i));
            }
            const size_t with = i - source->normTypesCount();
            if (with < source->withTypesCount()) {
                return const_cast<Type *>(source->withTypeAt(with));
            }
            return nullptr;
        }
    }
    if (i >= lifted->normTypesCount()) {
        return nullptr;
    }
    Type *place = const_cast<Type *>(lifted->normTypeAt(i));
    // A lifted signature with no application to name its source (the lift of an open function,
    // which has no identity to attach) still types a function value place by the value's lifted
    // self; `liftedValueTypeOf` labels that self with the source, so reading the label back
    // answers the source type the same way the application would have.
    if (place != nullptr && place->code() == TypeCode::Function) {
        auto *placeType = tt::as_ptr<FunctionType>(place);
        if (isLiftedCalleeType(placeType)) {
            if (const auto layout = liftedCallLayoutOf(placeType, placeType->normTypesCount());
                layout.has_value() && layout->valuesFunction != nullptr &&
                layout->valuesFunction->code() == TypeCode::Function &&
                layout->valuesFunction != placeType) {
                return const_cast<FunctionType *>(layout->valuesFunction);
            }
        }
    }
    return place;
}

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
/// **A function-typed `with` value is a value place in every lift that writes lifted code**, the
/// same as a function-typed ordinary parameter: in lifted code a function value has one form, its
/// lifted self (`liftedValueTypeOf`), and a caller hands it there whatever it captured. The place
/// in the lifted signature is therefore the lifted self, and the direction beside it is the empty
/// tangent (`liftTangentOf`) -- a function has no direction of its own, and its lifted self carries
/// the directions of its captures. Only the boundary `jvp(f)` keeps the source's own function type,
/// where a source caller hands the source function.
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
/// A value with no **user** gradient -- a string or a function -- keeps a *slot* in the tangent
/// half as `()`, for the reason a parameter does: the halves line up position by position, so a
/// reader that walks them together never has to know which values were left out. A discrete value
/// -- the `n` of `xs[n]` -- is not such a value: its tangent is its own type (`Tangent<int>` is
/// `int`), so its slot holds `int`, where a zero has a place to be written. Giving a value with no
/// gradient no slot at all is the alternative, and it is refused: that makes the halves two lists
/// of different lengths and leaves the pairing to arithmetic. The slot is the rule.
namespace {
/// The lifted signature's layout for `function`. `liftedPlaces` selects how a **value** place is
/// typed: `true` writes the value's lifted self (`liftedValueTypeOf`), which is the one form a
/// lifted closure holds, so lifted code, a lifted graph's own signature and a closure the lifted
/// computation made are all read from here; `false` writes the source's own value type, the
/// reading `Jvp<F>` has at the boundary a source program writes (`jvpSignature`). The tangent
/// half is the value's tangent in either world, and a `with` position is the source's own type in
/// both. The label names the world: a label with neither a moved prefix nor the captures bit
/// expands the boundary form, and a label with a moved prefix or the captures bit expands the
/// lifted form (`lift.h`).
FunctionType *buildLiftSignature(
    FunctionType *function, uint32_t movingWith, bool liftedPlaces, bool exitClosureMoves) {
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
    bool exitIsFunction =
        function->exitType() != nullptr && function->exitType()->code() == TypeCode::Function;
    Type *lifted =
        exitIsFunction && exitClosureMoves &&
                tt::as_ptr<FunctionType>(function->exitType())->normTypesCount() == 0
            ? liftSignature(tt::as_ptr<FunctionType>(function->exitType()), kMovingCaptures)
            : liftedShapeOf(function->exitType()).type;
    if (lifted == nullptr) {
        return nullptr;
    }
    // The value half, in the order a call passes it: the ordinary parameters, then the captures
    // that move.
    std::vector<Type *> values;
    values.reserve(function->normTypesCount());
    // A value of function type is typed in lifted code by its own lifted self
    // (`liftedValueTypeOf`): a closure parameter of a lifted function holds the lifted closure the
    // caller passes (a `Call` to a lifted value, a capture that moves, a member read of an answer),
    // so the port names the type that value has, not the type the source's closure parameter had. A
    // function the law answers nothing for keeps its own type; a parameter of any other type is its
    // own value. At the boundary (`liftedPlaces` false) a value place is the source's own type: the
    // caller of `jvp(f)` is source code and holds the function the source holds.
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        Type *const place = function->normTypeAt(i);
        values.push_back(liftedPlaces ? liftedValueTypeOf(place) : place);
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if ((movingWith >> i & 1U) != 0) {
            Type *const place = function->withTypeAt(i);
            values.push_back(liftedPlaces ? liftedValueTypeOf(place) : place);
        }
    }
    // Every value becomes two parameters, the value and its tangent, in the two halves described
    // above.
    camel::core::type::param_vec_t params;
    for (camel::core::type::Type *type : values) {
        params.emplace_back(type, false);
    }
    for (camel::core::type::Type *type : values) {
        // The tangent half is the **user's** tangent (`gradientTypeOf`, principle 12.1) where a
        // caller can fill it, not the machinery's space: a number and a boolean keep their own
        // type at zero, because a space that exists is not the same statement as a space with a
        // place to accumulate in, and `Lift<T>` is `(T, Tangent<T>)`. The slot is given even when
        // no rule writes in it -- the halves must stay two lists of one length -- and its type is
        // `liftTangentOf`'s one answer, the same answer the lifted graph's ports are made at and
        // `liftedParametersOf` and `valuePortsOf` read the shape back with.
        params.emplace_back(liftTangentOf(type), false);
    }
    const bool answersLiftedFunction =
        exitIsFunction && (exitClosureMoves || liftedShapeOf(function->exitType()).type != nullptr);
    if (params.empty() && (movingWith & kMovingCaptures) == 0 && !answersLiftedFunction) {
        // A function of no parameter and no moving capture has nothing to differentiate and is
        // refused here. Two exceptions keep a forward transform of their own: a closure whose
        // **captures** move, whose directions arrive with the captures
        // (`liftedCaptureLayoutOf`) rather than as parameters, and a function of no parameter whose
        // **answer is a function** that has a lift (`liftedShapeOf` is that function's own
        // signature). The answer closure's captured values are what move, and the lifted code
        // answers its lifted self; copying the call as a constant would leave the call through the
        // answer to the run-time lift, which cannot read the captures the answer was made over
        // (`jvp.cpp`, `liftFuncValue`: a call that answers a function is not a constant call).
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
    // identity, not of its structure. An open signature has no identity to attach yet. The label
    // names the original function and the moving set: the count of leading `with` parameters that
    // move in the low bits, and `kCapturesMoveLabel` when the value places are the lifted form --
    // the captures move, as they do for a closure the lifted computation made, or a value place is
    // itself a function and its lifted self differs from the source's function, so a lifted form
    // must not read as the boundary's `Jvp<F>` (`lift.h`, the `Jvp` type function). An unmoved
    // signature whose value places are each the source's own is `Jvp<F>` with no argument.
    if (function->isOpen()) {
        return liftedType;
    }
    size_t moved = 0;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        moved += (movingWith >> i & 1U) != 0 ? 1 : 0;
    }
    bool functionPlace = false;
    for (const Type *place : values) {
        functionPlace = functionPlace || (place != nullptr && place->code() == TypeCode::Function);
    }
    const int64_t captures =
        ((movingWith & kMovingCaptures) != 0 || (liftedPlaces && functionPlace))
            ? kCapturesMoveLabel
            : 0;
    Type *argument = function;
    if (moved == 0 && captures == 0) {
        return liftedType->withNominalApplication("Jvp", std::span<Type *const>(&argument, 1));
    }
    const TypeValue value = TypeValue::ofInt(static_cast<int64_t>(moved) | captures);
    return liftedType->withNominalApplication(
        "Jvp",
        std::span<Type *const>(&argument, 1),
        std::span<const TypeValue>(&value, 1));
}
} // namespace

FunctionType *liftSignature(FunctionType *function, uint32_t movingWith, bool exitClosureMoves) {
    return buildLiftSignature(function, movingWith, true, exitClosureMoves);
}

FunctionType *jvpBoundarySignature(FunctionType *function) {
    return buildLiftSignature(function, 0, false, false);
}

/// Whether `jvp(f)`'s boundary answer has a function argument it must lift into the lifted code's
/// form: a function-typed value place whose lifted self (`liftedValueTypeOf`) differs from the
/// source's own type. A function of no ordinary parameter has no lifted self and is carried as it
/// stands, so its place needs no lifting and does not make a layer (`jvp.cpp`,
/// `boundaryLayerNeeded`).
bool liftValuesAreFunctions(FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        Type *const place = function->normTypeAt(i);
        if (place != nullptr && place->code() == TypeCode::Function &&
            liftedValueTypeOf(place) != place) {
            return true;
        }
    }
    return false;
}

/// The signature `jvp(f)` has: `f`'s `with` list stays `f`'s own, so this answer and the declared
/// `Jvp<F>` (`stdlib/types.cml`) are one type -- which is what `vjp(f)` forwards to
/// `split(jvp(f))<..ws>(..xs)`. Its value places are the source's own: `jvp(f)` is called from
/// source code, which holds the functions the source holds. A lifted closure holds its functions
/// as their lifted selves (`liftSignature`, `liftedValueTypeOf`).
FunctionType *jvpSignature(FunctionType *function) { return jvpBoundarySignature(function); }

/// A helper variant's signature: the value projection's ordinary parameters, then the linear
/// arguments whose types are the members of `tangentArgs`, and the helper's result out. `function`
/// is the call's value-only projection, so its ordinary parameters are the values the helper reads.
/// The `with` list keeps the projection's own captures. `tangentArgs` is a tuple type: each member
/// is the type of one tangent argument; a tangent argument with no user gradient keeps an empty
/// tuple member, so `T`'s size is the number of tangent places even when one is empty. The type is
/// an application of `JvpTangent` to both arguments and, when `movingCount` is nonzero, to that
/// count of moving captures: the value segment is then `liftSignature(F, movingCount)`'s.
FunctionType *jvpTangentSignature(FunctionType *function, Type *tangentArgs, uint32_t movingCount) {
    if (function == nullptr || function->isOpen() || tangentArgs == nullptr ||
        tangentArgs->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *tangentTuple = static_cast<const TupleType *>(tangentArgs);
    if (tangentTuple->isCell() || tangentTuple->isTagged()) {
        return nullptr;
    }
    param_vec_t values;
    param_vec_t withs;
    if (movingCount == 0) {
        values.reserve(function->normTypesCount());
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            values.emplace_back(function->normTypeAt(i), false);
        }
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
    } else {
        const uint32_t movingMask =
            movingCount >= 32 ? 0xFFFFFFFFu : ((uint32_t(1) << movingCount) - 1U);
        FunctionType *const lifted = liftSignature(function, movingMask);
        if (lifted == nullptr) {
            return nullptr;
        }
        const LiftedParameters places = liftedParametersOf(lifted, true);
        if (!places.isLift) {
            return nullptr;
        }
        size_t valueCount = 0;
        for (const LiftedPlace place : places.places) {
            valueCount += place == LiftedPlace::Value ? 1 : 0;
        }
        for (size_t i = 0; i < valueCount; ++i) {
            values.emplace_back(lifted->normTypeAt(i), false);
        }
        for (size_t i = 0; i < lifted->withTypesCount(); ++i) {
            withs.emplace_back(lifted->withTypeAt(i), false);
        }
    }
    param_vec_t params;
    params.reserve(values.size() + tangentTuple->size());
    for (const auto &[type, mark] : values) {
        params.emplace_back(type, mark);
    }
    for (size_t i = 0; i < tangentTuple->size(); ++i) {
        params.emplace_back(tangentTuple->typeAt(i), false);
    }
    FunctionType *const signature = FunctionType::create(withs, params, function->exitType())
                                        ->withResources(function->resources());
    Type *arguments[2] = {function, tangentArgs};
    if (movingCount == 0) {
        return signature->withNominalApplication(
            "JvpTangent",
            std::span<Type *const>(arguments, 2));
    }
    const TypeValue value = TypeValue::ofInt(static_cast<int64_t>(movingCount));
    return signature->withNominalApplication(
        "JvpTangent",
        std::span<Type *const>(arguments, 2),
        std::span<const TypeValue>(&value, 1));
}

namespace {
/// The value segment of the lift a label expands to: `liftSignature(function, movingCount)` where
/// the label states how many captures move. The segment is the `Value` places the lift law reads;
/// it is not `function`'s parameter count. Any set of `movingCount` positions has the same number
/// of values, so the expansion is built from the first `movingCount` positions. A function whose
/// lift has an empty parameter list has no values.
std::optional<size_t> liftedValueCountOf(const FunctionType *function, size_t movingCount) {
    if (function == nullptr || movingCount > function->withTypesCount()) {
        return std::nullopt;
    }
    // The lift law puts the ordinary parameters first and the moved captures after them. A
    // value-only projection with no parameters has an empty value segment even when its lift has
    // nothing to build: a helper variant whose every argument is linear is such a projection, and
    // its label is still a `JvpTangent<F, T>` with no values before `T`.
    if (function->normTypesCount() == 0 && movingCount == 0) {
        return size_t(0);
    }
    const uint32_t movingMask =
        movingCount >= 32 ? 0xFFFFFFFFu : ((uint32_t(1) << movingCount) - 1U);
    FunctionType *const lifted = liftSignature(const_cast<FunctionType *>(function), movingMask);
    if (lifted == nullptr) {
        return std::nullopt;
    }
    const LiftedParameters places = liftedParametersOf(lifted, true);
    if (!places.isLift) {
        return std::nullopt;
    }
    size_t values = 0;
    for (const LiftedPlace place : places.places) {
        if (place == LiftedPlace::Value) {
            ++values;
        }
    }
    return values;
}

/// The count of leading `with` parameters a label's constant argument states; zero when it states
/// none. The captures bit (`kCapturesMoveLabel`) is not part of the count: a closure whose
/// captures move states how many of its `with` parameters move in the low bits and the captures
/// flag beside it, and the readers that ask for positions (`jvpValueCountOf`,
/// `liftedCallLayoutOf`) read the positions only. A constant with any other bit is not a label this
/// law wrote, and nothing is answered for it.
std::optional<size_t> movingCountOf(const FunctionType *callee) {
    const auto &values = callee->nominalValueArguments();
    if (values.empty()) {
        return size_t(0);
    }
    if (values.size() != 1 || !values.front().isInt() || values.front().number < 0 ||
        (values.front().number & ~(int64_t(0x7FFFFFFF) | kCapturesMoveLabel)) != 0) {
        return std::nullopt;
    }
    return static_cast<size_t>(values.front().number & 0x7FFFFFFF);
}
} // namespace

std::optional<size_t> jvpValueCountOf(const FunctionType *callee) {
    if (callee == nullptr) {
        return std::nullopt;
    }
    const auto &arguments = callee->nominalTypeArguments();
    if (callee->isInstanceOfTypeFunction("Jvp")) {
        if (arguments.size() != 1 || arguments[0] == nullptr ||
            arguments[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        const auto *function = static_cast<const FunctionType *>(arguments[0]);
        // `Jvp<F, m>` names the original function and the count of captures that move. Its
        // expansion is `liftSignature(F, m)`, and the value segment of that expansion is the count
        // the readers take; no difference of two `with` lists and no parameter count of `F`.
        const auto moving = movingCountOf(callee);
        if (!moving.has_value()) {
            return std::nullopt;
        }
        const auto values = liftedValueCountOf(function, *moving);
        if (!values.has_value() || callee->normTypesCount() != 2 * *values) {
            return std::nullopt;
        }
        return values;
    }
    if (!callee->isInstanceOfTypeFunction("JvpTangent")) {
        return std::nullopt;
    }
    if (arguments.size() != 2 || arguments[0] == nullptr || arguments[1] == nullptr ||
        arguments[0]->code() != TypeCode::Function || arguments[1]->code() != TypeCode::Tuple) {
        return std::nullopt;
    }
    const auto *tangentTypes = static_cast<const TupleType *>(arguments[1]);
    if (tangentTypes->isCell() || tangentTypes->isTagged()) {
        return std::nullopt;
    }
    const auto *function = static_cast<const FunctionType *>(arguments[0]);
    // `T` names only the tangents; the value count is the value segment of the label's own
    // expansion `liftSignature(F, m)`, the same reading as `Jvp`.
    const auto moving = movingCountOf(callee);
    if (!moving.has_value()) {
        return std::nullopt;
    }
    const auto values = liftedValueCountOf(function, *moving);
    if (!values.has_value() || callee->normTypesCount() != *values + tangentTypes->size()) {
        return std::nullopt;
    }
    return values;
}

bool isLiftedCalleeType(const FunctionType *callee) {
    return callee != nullptr && (callee->isInstanceOfTypeFunction("Jvp") ||
                                 callee->isInstanceOfTypeFunction("JvpTangent"));
}

std::optional<LiftedCallLayout> liftedCallLayoutOf(const FunctionType *callee, size_t ordinary) {
    if (callee == nullptr) {
        return std::nullopt;
    }
    const auto &arguments = callee->nominalTypeArguments();
    const auto valueCount = jvpValueCountOf(callee);
    if (!valueCount.has_value()) {
        return std::nullopt;
    }
    LiftedCallLayout layout;
    layout.valuesFunction = static_cast<const FunctionType *>(arguments[0]);
    layout.valueCount     = *valueCount;
    if (callee->isInstanceOfTypeFunction("Jvp")) {
        layout.tangentFunction = false;
        if (ordinary < layout.valueCount) {
            return std::nullopt;
        }
        layout.tangentCount = ordinary - layout.valueCount;
        return layout;
    }
    if (!callee->isInstanceOfTypeFunction("JvpTangent")) {
        return std::nullopt;
    }
    const auto *tangentTypes = static_cast<const TupleType *>(arguments[1]);
    layout.tangentFunction   = true;
    layout.tangentArguments  = tangentTypes;
    layout.tangentCount      = tangentTypes->size();
    if (ordinary != layout.valueCount + layout.tangentCount) {
        return std::nullopt;
    }
    return layout;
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
    // The tangent a caller receives is the user's answer (design principles 12.1): a number
    // or a boolean is its own tangent, with the value zero. The slot type comes from
    // `liftTangentOf`, the same one answer `liftSignature` writes; an empty slot means the user has
    // no gradient for this value, so `Lift` is not a pair. The machinery's narrower answer is what
    // the graph walk below uses, not what the lifted signature promises.
    camel::core::type::Type *const tangent = liftTangentOf(type);
    if (!isEmptyTuple(tangent)) {
        shape.type = TupleType::create(std::vector<Type *>{type, tangent});
        shape.pair = true;
        return shape;
    }
    // No tangent space: a function or a tuple. A function's lift is its lifted signature with the
    // **captures moving** (`kMovingCaptures`): a function value a lifted computation produces is a
    // closure its body made, so its captures are values the body computed and their directions
    // travel in the lifted closure's tuple beside them, and the type label says so. A function
    // of no ordinary parameter is carried as it stands: the law names no lift for a function with
    // no value and nothing moving, so its value places keep the source's own type and a call
    // through it stays the constant call it was (`liftedOperatorType` is null then; `jvp.cpp`,
    // the call through a value). A `with`-function with no ordinary parameter is the shape this
    // reads: its `with` is the caller's, not a capture the lifted computation closes over. A
    // tuple's lift is the tuple of its members' lifts -- the law applied to each member.
    if (type->code() == camel::core::type::TypeCode::Function) {
        FunctionType *const function = tt::as_ptr<FunctionType>(type);
        shape.type =
            function->normTypesCount() == 0 ? nullptr : liftSignature(function, kMovingCaptures);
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
    // gradient is the one `liftTangentOf` answer (design principles 12.1: a tangent has the shape
    // of the value it differentiates), so a value that is its own tangent space and a value whose
    // gradient keeps every member in its own place are both read here; an empty slot is "no
    // gradient", and no pair is a `Lift` member for it.
    camel::core::type::Type *const gradient = liftTangentOf(value);
    if (isEmptyTuple(gradient) ||
        !gradient->equals(const_cast<camel::core::type::Type *>(tangent))) {
        return read;
    }
    read.forward = value;
    read.tangent = tangent;
    read.value   = true;
    return read;
}

/// The operator's own signature as lifted code writes it, `(f: F) => Lift<F>`; null when `F` has no
/// forward transform. Its answer is the value's **lifted self** (`liftedValueTypeOf`), which is
/// what lifted code asks for and holds: lifted code passes lifted closures directly. It is the
/// **one** spelling of that type: the lift writes its `jvp(v)` node with it, and a cut writes its
/// `jvp(lin)` node with it, so neither can drift from the other. The resolver
/// (`jvp_operator.cpp#jvpOperatorSignature`) writes the boundary form instead, whose value places
/// are the source's own (`jvpSignature`). A function the law names no lifted self for (no ordinary
/// parameter; `liftedShapeOf`) has no forward transform and answers null.
FunctionType *liftedOperatorType(FunctionType *function) {
    if (function == nullptr || liftedValueTypeOf(function) == function) {
        return nullptr;
    }
    FunctionType *lifted = tt::as_ptr<FunctionType>(liftedValueTypeOf(function));
    if (lifted == nullptr) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(lifted);
    // The operator value is the callee of the call of the lifted function it answers, and a call is
    // judged by the clause its callee states: the operator states the lifted function's own, the
    // same clause the lifted signature carries (`buildLiftSignature`).
    return factory.build()->withResources(function->resources());
}

LiftedSource liftedSourceOf(const Function &lifted, camel::core::context::Context &ctx) {
    LiftedSource answer;
    if (lifted.graph() == nullptr || !camel::runtime::isValid(lifted.graph()->lineage())) {
        return answer;
    }
    const camel::runtime::GraphId from = lifted.graph()->lineage();
    const camel::runtime::Program *owner =
        camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
            *lifted.graph(),
            lifted.envTable());
    for (const auto &[graph, home] : camel::runtime::reachableGraphTables(lifted, owner)) {
        if (graph != nullptr && graph->id() == from) {
            answer.code       = graph;
            answer.namedTable = home;
            return answer;
        }
    }
    if (owner != nullptr) {
        camel::runtime::GCGraph *held = owner->graph(from);
        if (held != nullptr && held->id() == from) {
            answer.code = held;
        }
    }
    return answer;
}

} // namespace camel::transforms
