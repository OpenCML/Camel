// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `Lift<T>` -- the type a value of type `T` has after a forward transform, and **the one place**
 * that shape is computed. A function value lifts by type, so `Lift<A ⇒ B>` is `Lift<A> ⇒ Lift<B>`.
 *
 *     Lift<T>        = (T, Tangent<T>)        for a `T` that has a tangent space -- unchanged
 *     Lift<A => B>   = Lift<A> => Lift<B>     a function lifts to its lifted self
 *     Lift<(T0…Tn)>  = (Lift<T0> … Lift<Tn>)  a result that holds a function lifts by component
 *
 * The third case is the shape that had no answer before. `tangentSpaceOf` answers `None` for a pair
 * with a function member (a function has none, and an aggregate with one member without a space has
 * none either), so a forward transform had nothing to say about `split`'s forward half handing out
 * `(float, (float) => float)`, and every reader of that shape refused. **No tangent is invented for
 * the function**: a function is not a vector space and has no tangent vector (design
 * principles 12.1), and a transform whose implementation *did* hand a function a tangent vector
 * would have implemented the wrong thing. What lifts is the *value*: a value component becomes its
 * own pair, and a function component becomes that function's lift, which is its lifted signature --
 * this same law one level down.
 *
 * The law has two readers: `split`'s forward half hands out a lifted shape such as
 * `(float, (float) => float)`, and `transpose` recognizes the lifted function components the same
 * way. The two readers are the transform that writes the lifted graph (`jvp.cpp`, which also
 * *defines* this function through `lift_shape.cpp`), and the cut that reads a lifted signature
 * (`split.cpp`). Both ask this one question, so the type a lifted node is written with and the
 * shape a cut is willing to cut
 * cannot drift apart. Nothing about `Lift<T>` is restated at a call site: a site that needs to know
 * whether a member is a function asks this law, not its own kind test.
 *
 * The law writes a parameter list as well as an answer: `Lift<F>`'s parameters are `F`'s, each one
 * followed by its tangent. `liftedParametersOf` is that half of the law read backwards, and it is
 * the one entry a reader asks to know which places are values and which are the places a cotangent
 * is answered for -- the question `transpose` decides its ports, its participating places and its
 * answer from. The cut asks the same question of the same shape (`split.cpp#valuePortsOf`), so the
 * value half `split` hands out and the value places `transpose` fills are one reading of one type.
 */

#pragma once

#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class Function;

namespace camel::core::context {
class Context;
}

namespace camel::runtime {
class GCGraph;
class EnvTable;
} // namespace camel::runtime

namespace camel::transforms {

struct LiftedShape {
    /// `Lift<T>`, or null when the law answers nothing for `T` (an `int`, a `string`, a `bool`).
    camel::core::type::Type *type = nullptr;
    /// Whether `Lift<T>` is the pair `(T, Tangent<T>)` -- the shape a forward transform carries as
    /// two halves (`valueOf`/`tangentOf`). False for a lifted function and for a tuple that lifts by
    /// component: their lifted value *is* the value, and there is no separate tangent half to carry.
    bool pair = false;
};

/// `Lift<T>`; the definition lives in `lift_shape.cpp`, beside the signature law that its function
/// case answers with (`liftSignature`), so the two are one reader of the type system and not two,
/// and a static closure that only reaches `foldLoopOf` does not pull `jvp.cpp` (which includes the
/// compiler's rule templates).
LiftedShape liftedShapeOf(camel::core::type::Type *type);

/// The lifted signature of `function`: parameters followed by their tangents, and `F`'s own `with`
/// list. `movingWith` names the with-list positions that move (bit `i` for the `i`-th). Its value
/// places are the lifted form (`liftedValueTypeOf`), the one form a lifted closure holds; the
/// boundary `Jvp<F>` a source program writes is `jvpBoundarySignature`. Defined in
/// `lift_shape.cpp`; `jvpSignature` (`jvp.h`) is the boundary, and `liftedValueTypeOf` is this with
/// the captures moving.
camel::core::type::FunctionType *liftSignature(
    camel::core::type::FunctionType *function, uint32_t movingWith = 0,
    bool exitClosureMoves = false);

/// The signature of `jvp(f)` at the boundary a source program writes: every value place is the
/// source's own type (`F`'s parameter type), so the source calls `jvp(f)`'s answer with the values
/// the source holds. `liftSignature` writes the lifted self there instead; the two agree wherever
/// the source's value is its own lifted self, and differ when a value place is a function. The
/// label is `Jvp<F>` with no argument.
camel::core::type::FunctionType *jvpBoundarySignature(camel::core::type::FunctionType *function);

/// Whether an ordinary parameter of `function` is a function: the boundary `Jvp<F>` and the lifted
/// form `Lift<F>` then differ, so `jvp(f)` hands out a boundary layer that lifts each function
/// argument once, while a function of no function parameter hands out its lifted code as it stands.
bool liftValuesAreFunctions(camel::core::type::FunctionType *function);

/// The bit of `movingWith` that says the **captures** of the lifted function move too
/// (nested-transforms 2.2/2.4). A closure made in a body captures values the body computed, and
/// when those depend on the differentiated parameters the closure's lift differentiates through
/// them: its code gets a second port per captured value that has a tangent space, after the
/// captures, and the lifted closure is built over `(captures, their tangents)`. The `with`
/// positions use the low bits, so the flag never collides with a position a `with` list could
/// reach; it is a flag, not a count, and a signature whose moving values are carries alone is
/// still a lift (`liftSignature` answers it with no parameter). A closure with no parameter but a
/// moving capture therefore has a forward transform of its own, which is how a call of it hands
/// the capture's direction in.
constexpr uint32_t kMovingCaptures = 1U << 31;

/// The constant a lifted value's type label carries: `Jvp<F, m>`, where `m`'s low 31 bits are the
/// number of `F`'s leading `with` parameters that move and bit 31 is `kCapturesMoveLabel`. The
/// label and its expansion are one fact read from two sides: `liftSignature` writes the constant,
/// and the `Jvp` type function resolves it back, so the two cannot disagree. A label with no moved
/// prefix and no captures bit is the **boundary** form (`jvpBoundarySignature`): its value places
/// are the source's own. A label with a moved prefix or the captures bit is the **lifted** form
/// (`liftSignature`): its value places are the lifted self of each value. The captures bit says the
/// lifted form is not the source's shape -- the captures move, as they do for a closure the lifted
/// computation made, or a value place is itself a function, whose lifted self is not the source's
/// function. It is why a closure of no ordinary parameter has a lifted type of its own only there,
/// and why a lifted form whose value places are functions does not read as the boundary `Jvp<F>`.
constexpr int64_t kCapturesMoveLabel = static_cast<int64_t>(kMovingCaptures);

/// The type a value has in a **value** place of a lifted signature: a function is typed by its
/// lifted self (`liftedShapeOf`), because lifted code holds the lifted closure where the source
/// held the function, and every other value is its own type. This is the one definition of a
/// lifted function's value places: `liftSignature` writes it into its signature and a lifted
/// graph's port nodes are made at the same type, so the signature and the ports cannot disagree.
camel::core::type::Type *liftedValueTypeOf(camel::core::type::Type *type);

/// The type a value has in the **source** world for value place `i` of a lifted signature: the
/// original function's own parameter type (`Jvp`/`JvpTangent`'s label names it), which is the
/// reading that undoes `liftedValueTypeOf` for the value places the lift types by the lifted self.
/// A `split` half is written in the source world -- its ports and the values it takes are the ones
/// the source holds -- so it types a value place by this one answer and not by the lifted type the
/// signature writes. A signature that names no lifted function falls back to its own place, and an
/// index no value place holds answers null.
camel::core::type::Type *sourceValueTypeAt(camel::core::type::FunctionType *lifted, size_t i);

/// The tangent slot `Lift` writes for a **value**: the value's **user** tangent
/// (`gradientTypeOf`) when a caller can fill it -- the value has a tangent space of its own
/// (`tangentSpaceOf`), moves member by member (`hasPartialTangent`), or is a discrete value whose
/// zero this code can write (`isTypedZeroSlot`: a number, a boolean, a discrete array, an
/// aggregate of those, or an aggregate with a nullable tuple of them, each being its own type at
/// zero) -- and the empty tuple where it has none (a string or a function) or where no zero can
/// be written. A discrete value's tangent only holds its place and no rule reads its content, so
/// a nullable field is filled with none. This is the one definition of a value's tangent slot:
/// `liftSignature` writes it into the tangent half, a lifted graph's tangent ports are made at the
/// same type, and `liftedParametersOf` and the cut's `valuePortsOf` read the shape back through
/// it, so a writer and a reader cannot ask two different questions. A null value (which no
/// well-formed signature has) takes the empty slot.
camel::core::type::Type *liftTangentOf(camel::core::type::Type *value);

/// Whether a callee's type is an application of `Jvp` or `JvpTangent`. The application is the
/// fact a call reader starts from: the type names the value function `F` and, for the helper
/// variant, the tangent tuple `T`; the call's ordinary argument list is then read as `F`'s value
/// parameters followed by the tangent arguments, in that flat order.
bool isLiftedCalleeType(const camel::core::type::FunctionType *callee);

/// The number of value places in a lifted callee's expansion: the **one** shared reading of
/// "how many values does `Jvp<F, m>` / `JvpTangent<F, T, m>` put before its tangents". The label is
/// the whole fact: `m` is the number of `F`'s captures that move, the expansion is
/// `liftSignature(F, m)`, and its value segment is the `Value` places `liftedParametersOf` reads.
/// A `JvpTangent` label adds `T`'s members as tangents. Nothing reads `F`'s parameter count and
/// nothing subtracts two `with` lists. Returns nothing for a type that is not a well-formed lifted
/// application.
std::optional<size_t> jvpValueCountOf(const camel::core::type::FunctionType *callee);

/// How a call to a lifted callee splits its ordinary arguments. Returns nothing when the callee is
/// not an application of `Jvp` or `JvpTangent`, or when the call cannot have the shape the
/// application names (fewer ordinary arguments than `F`'s parameters, or a `JvpTangent` call whose
/// argument count does not match `F` and `T`). A caller that must refuse a malformed call asks
/// `isLiftedCalleeType` first to tell "not a lift" from "a lift whose call does not fit".
struct LiftedCallLayout {
    /// `F`, the value projection: its ordinary parameters are the values the call passes first.
    const camel::core::type::FunctionType *valuesFunction = nullptr;
    /// `T`, the tangent tuple of a `JvpTangent` application; null for `Jvp`.
    const camel::core::type::TupleType *tangentArguments = nullptr;
    size_t valueCount                                    = 0;
    size_t tangentCount                                  = 0;
    /// Whether the callee is a `JvpTangent` helper variant rather than a `Jvp` lifted function.
    bool tangentFunction = false;

    bool hasTangents() const { return tangentCount != 0; }
};
std::optional<LiftedCallLayout>
liftedCallLayoutOf(const camel::core::type::FunctionType *callee, size_t ordinary);

/// One member of a lifted answer, **read back** into the source member it came from. This is `Lift`'s
/// inverse on the answer side, and it is what a cut needs: `split` holds `jvp(F)`'s type, whose exit
/// is `Lift<R>`, and it does **not** hold `R`, so "is this member a value or a tangent?" cannot be
/// asked of `R`. It can be asked of the member, because `Lift` writes each member one of two ways:
///
///     Lift<ti> = (ti, Tangent<ti>)   a member with a tangent space -- a pair, both halves named
///     Lift<F>  = liftSignature(F)    a function member -- the lifted function itself, no tangent
///
/// so for a non-pair `Lift<R>` each member `m` is read as:
///
///   - `m` a function            -> a function component: the forward side keeps `m` as it stands (a
///                                  lifted function is a value), the backward side takes nothing;
///   - `m` a two-member tuple `(a, b)` with `b == Tangent<a>` -> a value component: the forward side
///                                  keeps `a`, the backward side takes `b`;
///   - anything else             -> the law does not answer, and neither does this.
///
/// **Why this is unambiguous** (the thing that makes it a reading and not a guess): a member that is
/// genuinely a two-tuple in `R` does not appear as `(x, y)` inside `Lift<R>` -- it appears
/// **doubled**, as `((x, y), (x, y))` = `Lift<(x, y)>`, so it reads as the single source member
/// `(x, y)` and not as two. The pair form and the doubled form are different types, so a member is
/// decoded one way only.
struct LiftedMember {
    /// What the **forward** side answers for this member: `ti` for a value component, the lifted
    /// function itself for a function component, null when the member is not readable.
    camel::core::type::Type *forward = nullptr;
    /// What the **backward** side answers for this member: `Tangent<ti>` for a value component and
    /// null for a function component -- a function has no tangent space, and no tangent is invented
    /// for it (design principles 12.1).
    camel::core::type::Type *tangent = nullptr;
    /// Whether the member is a value component (a pair) rather than a function component.
    bool value = false;
};

/// Reads one member of a non-pair `Lift<R>` back into its source member; `forward == nullptr` when
/// the law does not answer for that member.
LiftedMember liftedMemberOf(camel::core::type::Type *member);

/// The type of the expression `jvp(f)` for a function of this type: `(f: F) => Lift<F>`. Named once,
/// here, because a lifted graph and a cut both write a node for `jvp(lin)` -- a cut's value half
/// hands a call's linear half on **lifted** -- and a second reconstruction of the operator's
/// signature at either site would be a second answer to the same question.
camel::core::type::FunctionType *liftedOperatorType(camel::core::type::FunctionType *function);

/// What one place of a parameter list is, when the list is read as `Lift`'s: the lift writes a
/// parameter that has a **user** tangent (`gradientTypeOf`) as **two** places -- the value and its
/// tangent -- and a parameter with no user gradient as its value and the empty slot `()`. A
/// discrete parameter is the first case: its tangent is its own type (`int`), while only a string
/// or a function leaves the empty slot.
enum class LiftedPlace {
    /// A place the caller **fills with a value**: the value half of a lift, and (in a signature
    /// that is not a lift) a parameter whose type holds no cotangent, such as an `int`.
    Value,
    /// A place **a cotangent is answered for**: the tangent half of a lift, and (in a signature
    /// that is not a lift) every parameter whose type has a tangent space.
    Tangent,
    /// `()`: the empty slot a parameter with no user gradient leaves in the tangent half. It is an
    /// answer with nothing in it, never a port -- nobody can pass a value where there is none.
    Unit,
};

/// One parameter list, read the way `Lift` writes it: which places are values and which are the
/// places a cotangent is answered for. This is `liftSignature` read backwards, and it is **the one
/// reader** of that split -- `transpose`'s participating places, its value ports, and its answer
/// are all this answer, so the ports a member takes and the places it answers a cotangent for
/// cannot be decided by two different tests.
///
///     Lift<G>'s places = (each parameter's value) then (each one's user Tangent, `()` where none)
///
/// so a parameter list **is** a lift exactly when its second half is the first half's tangents
/// position for position -- the test the cut reads as well (`valuePortsOf`), so a type a transform
/// writes and a reading of that type cannot drift apart. Which of the two readings applies is not
/// decided here: the law's shape is one thing, and a graph's own record of having been lifted is
/// another (`asLift` below), because the same shape is also what a plain two-parameter cut's
/// backward half has.
///
/// A list that is not a lift is read the ordinary way, and that case is not a second law: a
/// parameter whose type holds no cotangent is a value the caller passes and no answer is given for
/// it, and one whose type has a cotangent is answered for. `isLift` says which of the two readings
/// the answer came from, because a caller that has a *graph* in hand may need to say so as well;
/// nothing decides the places itself.
struct LiftedParameters {
    /// Whether the parameter list is `Lift<G>`'s as the law writes it.
    bool isLift = false;
    /// One entry per parameter, in order. Empty only when the type is null.
    std::vector<LiftedPlace> places;

    /// Whether a cotangent is answered for the parameter at `at`.
    bool answers(size_t at) const {
        return at < places.size() && places[at] == LiftedPlace::Tangent;
    }
    /// Whether the parameter at `at` is a value the caller fills.
    bool fills(size_t at) const {
        return at < places.size() && places[at] == LiftedPlace::Value;
    }
    /// Whether any place of this list is a value, which is what "not every place is a tangent"
    /// means to a reader that has to know whether it is transposing the whole list.
    bool hasValues() const {
        return std::find(places.begin(), places.end(), LiftedPlace::Value) != places.end();
    }
};

/// The places of `type`'s parameter list, read by the law above. `asLift` is the caller's fact
/// about the **graph** the signature belongs to: a forward transform wrote it (`GCGraph::lineage`),
/// so its parameter list is `Lift<G>`'s and the first half is the values. No type says that on its
/// own, and the two readings overlap on one shape -- a cut's backward half for a two-parameter
/// function is
/// `(f32, f32) => f32` and a two-parameter function's *lifted* parameter list is `(f32, f32)` as
/// well -- so a reader that guessed from the type would read an ordinary backward half as a lift
/// and answer one cotangent where the caller hands in one cotangent per parameter. A caller without
/// that fact passes false, and the ordinary reading is the answer.
LiftedParameters liftedParametersOf(
    const camel::core::type::FunctionType *type, bool asLift);

/// The code of the function a lifted value was lifted from: the graph its lineage names.
///
/// The one reader of "this function value is a lift" where its graph is in hand (nested-transforms
/// 2.5): a forward transform wrote the record where it made the graph (`GCGraph::lineage`), so a
/// reader asks here and not the shape of the value's type -- an ordinary function has the same
/// signature as its lifted self, and a reading by shape batches the wrong one. The `Jvp` label a
/// lifted *type* carries (`isLiftedCalleeType`) says the same of a type a value holds; a lifted
/// graph's own signature carries it only when the lift was made from a closed signature. A lift of
/// a declaration is made from the declaration's open signature (`Builder::openSignature_`), and an
/// open signature cannot carry a type function application (`FunctionType::withNominalApplication`
/// guards `!open_`), so that graph has no label to read and the record is what a kernel handed the
/// graph reads. The run-time `::Function` value holds no signature type of its own
/// (`rtdata/func.h`), so the graph's type and this record are the two facts such a kernel has.
/// `LiftedSource::code` is null when the value is no lift.
///
/// A source a table of the value names is reached by the closure walk (`reachableGraphTables`):
/// the lift of a module function, or of a graph the library built before the lift. A lift the run
/// time made of a graph the run time made -- `jvp` of a lifted answer, `split_transpose` of one --
/// has a source no table names: the group that made the lift was opened over the primal value's
/// program and holds the primal's closure, so the program the lifted value was made in holds the
/// source under the lineage's id. The walk is asked first; the program that holds the value is
/// asked second, and only for the graph it keeps under that id.
struct LiftedSource {
    camel::runtime::GCGraph *code              = nullptr;
    const camel::runtime::EnvTable *namedTable = nullptr;
};

LiftedSource liftedSourceOf(const Function &lifted, camel::core::context::Context &ctx);

} // namespace camel::transforms