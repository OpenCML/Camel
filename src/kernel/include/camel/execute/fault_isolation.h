// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Fault isolation (design principles 3.9; docs/technical/33_fault_isolation.md).
 *
 * In a program it is a fault boundary: a `try` block is an ordinary call of the block's body
 * graph, and the body graph carries the exit behaviour that turns its faults into error values.
 * The call inside it crosses one OPER node with the URI kFaultIsolationUri whose first input is
 * the callee and whose other inputs are the arguments of the call. A fault raised inside the call
 * becomes, at the node, the failed form of the node's `T!`. Every scheduler runs that node itself
 * (it declares how it calls its function: ElementShape::Isolate); this header holds what both
 * halves share: the names, the type rule of that node, and what a fault boundary's exit reads and
 * calls -- the type of the value its own exit node makes (`exitValueType`), the function that boxes
 * that value on the normal path (`wrapExitResult`) and the one that turns a fault into the failed
 * form (`faultToExitError`), which is where the exit's two outcomes are decided for every
 * scheduler.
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

namespace camel::runtime {
class GCGraph;
}

namespace camel::execute {

/// The URI of the marked call a fault boundary's callee is called through. It is a node and not a
/// transform: the call it makes is what a scheduler runs, so a scheduler reads this URI.
inline constexpr std::string_view kFaultIsolationUri = "std:mark/isolate";

/// The name the marked call's operator is registered under. No program writes it: no declaration
/// names it, and the call it stands for is made by the compiler at a fault boundary. A name no
/// program writes keeps it apart from the operators a program does write.
inline constexpr const char *kFaultIsolationOperatorName = "__isolate__";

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

/// One call across a fault boundary: the floor the callee's frames sit above is taken first, the
/// callee's frame is acquired before the scope opens, and the call runs inside the scope.
///
/// The order is the contract. `acquire` runs above the floor and outside the scope, so a guard it
/// raises is the caller's and leaves through this function untouched; putting `acquire` inside the
/// scope would turn a caller's mistake into the boundary's error value. `call` receives the frame
/// `acquire` returned.
///
/// What the call answers is the exit's value: `exitType` is the type of the node the callee's exit
/// makes (`exitValueType`), and the value is boxed at it when the caller stores the result.
/// `resultIsStored` is a fact of the call site, which the execution plan states -- one back end
/// spells "no destination" as slot zero and another has a slot zero that is a real one, so this
/// function never reads a destination. `exitType` must be non-null when `resultIsStored` is true:
/// the caller guarantees it, and a box at no type is refused here rather than reaching
/// `wrapExitResult`.
///
/// A fault the boundary turns (`core::error::isIsolatedFault`, the one list every executor asks)
/// becomes the error value of the exit type; any other fault is thrown on. A limit of the running
/// program, a recursion that is too deep, is not a fault a boundary turns (design principles 3.9,
/// resources exhausted), so a caller that checks its limits before opening the boundary and one
/// that checks after both keep their reading of who owns the limit.
///
/// Writing the slot and running the plan's rows at the call stay with the caller: they are the back
/// end's, not the boundary's. `exitType` is computed once per call -- the plan carries it for a
/// direct call, and a call through a function value reads it off the graph it reached -- never per
/// node.
template <typename Acquire, typename Call>
slot_t callAcrossFaultBoundary(
    core::context::FramePool &pool, const core::type::Type *exitType, bool resultIsStored,
    Acquire &&acquire, Call &&call) {
    GUARD(
        !resultIsStored || exitType != nullptr,
        "A result stored across a fault boundary needs the type of the exit's value.");
    const core::context::FramePool::IsolationFloor floor(pool);
    core::context::Frame *calleeFrame = acquire();
    slot_t value                      = NullSlot;
    try {
        core::error::FaultIsolationScope boundary;
        value = call(calleeFrame);
    } catch (const core::error::Diagnostic &fault) {
        if (!core::error::isIsolatedFault(fault)) {
            throw;
        }
        return faultToExitError(fault);
    }
    return resultIsStored ? wrapExitResult(value, exitType) : value;
}

} // namespace camel::execute
