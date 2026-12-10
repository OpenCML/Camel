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

#include "camel/core/error/diagnostics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type.h"

#include <optional>
#include <string_view>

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

} // namespace camel::execute
