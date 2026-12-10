// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Fault isolation (design principles 3.9; docs/technical/33_fault_isolation.md).
 *
 * In a program it is one operator of the name `attempt`, which is a function transform: applied
 * to a function `f` it gives the function `attempt(f)` whose parameters are `f`'s and whose
 * result is `f`'s result plus `!`. The value it gives holds one small graph of its own, and that
 * graph's body is one OPER node with the URI kFaultIsolationUri whose first input is the captured
 * `f` and whose other inputs are the arguments of the call: a marked call of the subgraph of
 * that function. A fault raised inside the call becomes, at the node, the failed form of the
 * node's `T!`. Every scheduler runs that node itself (it declares how it calls its function:
 * ElementShape::Isolate); this header holds what both halves share: the names, the two type
 * rules, and what a fault boundary's exit reads and calls -- the type of the value its own exit
 * node makes (`exitValueType`), the function that boxes that value on the normal path
 * (`wrapExitResult`) and the one that turns a fault into the failed form (`faultToExitError`),
 * which is where the exit's two outcomes are decided for every scheduler.
 */

#pragma once

#include "camel/core/context/frame.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type.h"
#include "camel/utils/assert.h"

#include <optional>
#include <string_view>
#include <utility>

namespace camel::runtime {
class GCGraph;
}

namespace camel::execute {

/// The name the operator has in a program: `attempt`, settled by design principles 3.9. This
/// is the only place it is written: everything else uses the URIs below, which do not
/// contain it.
inline constexpr const char *kFaultIsolationName = "attempt";

/// The URI of the transform `attempt(f)`. It is a function transform and not a node: the value it
/// gives is a closure whose body is the marked call below, so no scheduler sees this URI.
inline constexpr std::string_view kAttemptTransformUri = "std:mark/attempt";

/// The URI of the marked call the value of `attempt(f)` holds. Schedulers recognise it by its
/// declaration, not its name: it declares ElementShape::Isolate (camel/core/operator_semantics.h).
inline constexpr std::string_view kFaultIsolationUri = "std:mark/isolate";

/// The name the marked call's operator is registered under. No program writes it: the transform
/// above is what a program writes, and its value holds that call. A name no program writes keeps
/// the two apart, and being internal it is the one group no declaration writes either.
inline constexpr const char *kFaultIsolationOperatorName = "__isolate__";

/// The function `attempt(f)` gives: the parameters of `f`, and `f`'s result type plus `!`.
/// nullptr when the transform does not apply: `f` is null, takes a `with` parameter (the marked
/// call passes no `with` argument), takes a `var` parameter (the marked call is given values), or
/// declares no result type. The value carries no resource signature of `f`'s: it is built at the
/// call site out of a callee the type does not name, and a call through it reaches what the
/// callee of that call reaches (design effects plan 2.2).
core::type::FunctionType *attemptFunctionType(core::type::FunctionType *f);

/// The result type of the call `attempt(f)` -- the function above -- for the argument types
/// `norm` (the function value alone), or nullopt when it does not apply.
/// DESIGN-QUESTION(attempt-fallible-target)
std::optional<core::type::Type *>
resolveAttemptTransformType(const core::type::type_vec_t &with, const core::type::type_vec_t &norm);

/// The result type of the marked call for arguments of the types `norm` (the function value
/// first), or nullopt when it does not apply: `f: (A...) => T` gives `T!`; a function that
/// already returns `U!` gives `U!`.
/// DESIGN-QUESTION(attempt-fallible-target)
std::optional<core::type::Type *>
resolveFaultIsolationType(const core::type::type_vec_t &with, const core::type::type_vec_t &norm);

/// The static type of the value a graph hands its caller, read off the graph rather than off its
/// signature: the type of the node at its exit (`returnNode`), not the type the signature declares
/// and not the type a call's result is lowered to. The two differ wherever a fault boundary is
/// involved -- a `try` block's graph declares `T!` while its exit node makes a `T` -- and it is the
/// node's answer that decides the box (`wrapExitResult`), so a caller that must box reads the type
/// here and nowhere else. nullptr when the graph hands no value on (no return node, or the return
/// kind is `None`), and when the node states no type.
const core::type::Type *exitValueType(const camel::runtime::GCGraph &graph);

/// The value a `FaultsBecomeErrors` exit hands its caller on the normal path: `value` itself when
/// the node that produced it already gives the error value (`U!`), otherwise `value` put into
/// `U!`. Whether a box is made is read off the static type of the node that produced the value, so
/// the answer is settled when the graph is built and no scheduler asks the declaration at run time
/// (the declared type cannot tell `U` from `U!` apart: a `try` block declares the boxed form of the
/// value its body gives). `valueType` is that node's type -- for a fault boundary, the graph's
/// return node.
slot_t wrapExitResult(slot_t value, const core::type::Type *valueType);

/// The failed form of the exit's value for a fault that reached the boundary
/// (core::error::isIsolatedFault): kind is the diagnostic's name without its type prefix, message
/// its message, location `file:line:column` of the place it points at (the format
/// `error(kind, message)` records).
slot_t faultToExitError(const core::error::Diagnostic &fault);

/// One call across a fault boundary: the call runs inside the scope, a fault the boundary turns
/// becomes the error value of the exit, and a value the caller stores is boxed at the exit's type.
///
/// What the boundary owns is the scope down to the value: opening it, running the call inside it,
/// turning an isolatable fault into the exit's error value, and boxing the value the exit handed
/// on. What it does not own is everything around the call -- the frame, the pool floor the callee's
/// frames sit above, the thread the call runs on, and the order the frame is given back. Those stay
/// with the back end, because they are facts of the activation rather than of the boundary: a frame
/// acquired inside the scope would turn a caller's guard into the boundary's error value, and a
/// `prl` piece runs the call on the worker that took it, not on the thread that handed it out.
///
/// `exitType` is the type of the node the callee's exit makes (`exitValueType`). Which place the
/// caller read it from is the caller's business: the plan carries it for a call whose callee it
/// knows, and a call through a function value reads it off the graph it reached. `resultIsStored`
/// is a fact of the call site, which the execution plan states -- one back end spells "no
/// destination" as slot zero and another has a slot zero that is a real one, so this function never
/// reads a destination. `exitType` must be non-null when `resultIsStored` is true: the caller
/// guarantees it, and a box at no type is refused here rather than reaching `wrapExitResult`.
///
/// A fault the boundary turns (`core::error::isIsolatedFault`, the one list every executor asks)
/// becomes the error value of the exit type; any other fault is thrown on. A limit of the running
/// program, a recursion that is too deep, is not a fault a boundary turns (design principles 3.9,
/// resources exhausted), so a caller that checks its limits before opening the boundary and one
/// that checks after both keep their reading of who owns the limit.
///
/// `beforeError` runs on the turning path, after the fault is known to be the boundary's, before
/// the error value is built; a caller with nothing to hold while that value is made passes the
/// overload below. One caller has something to hold: a `prl` piece must re-enter its GC region,
/// because building the error value allocates.
///
/// Writing the slot and running the plan's rows at the call stay with the caller: they are the back
/// end's, not the boundary's.
template <typename Run, typename BeforeError>
slot_t runAcrossBoundary(
    const core::type::Type *exitType, bool resultIsStored, Run &&run, BeforeError &&beforeError) {
    GUARD(
        !resultIsStored || exitType != nullptr,
        "A result stored across a fault boundary needs the type of the exit's value.");
    slot_t value = NullSlot;
    try {
        core::error::FaultIsolationScope boundary;
        value = run();
    } catch (const core::error::Diagnostic &fault) {
        if (!core::error::isIsolatedFault(fault)) {
            throw;
        }
        beforeError();
        return faultToExitError(fault);
    }
    return resultIsStored ? wrapExitResult(value, exitType) : value;
}

template <typename Run>
slot_t runAcrossBoundary(const core::type::Type *exitType, bool resultIsStored, Run &&run) {
    return runAcrossBoundary(exitType, resultIsStored, std::forward<Run>(run), []() noexcept {});
}

} // namespace camel::execute
