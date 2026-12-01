// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A pass taken as a value and called: `let p = transforms::reinterp; p(subject)` (design
 * principles 9.1 -- a pass is a function transform, so it is a function value).
 *
 * The call's operator is the pass's own URI (`transforms:reinterp`), and the kernel is the one the
 * module filed for it (`registerModulePass`, kept by the executor layer). What a call needs beyond
 * the kernel is an *operator* in the executor of its protocol: `Executor::find` answers one for
 * every filed kernel (`pass_call_operator`, installed in `executor.cpp`), because the kernel and
 * the call are the same thing said once -- a pass a program may name is a pass its module
 * registered.
 *
 * What runs is `applyRegisteredPass`, the entry a pipeline word takes, so a program's call and the
 * command line's word are one implementation rather than two that agree today.
 */

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/operator.h"

namespace camel::execute {

/// Applies the pass the call names to the function value it is given: the operator's URI is the
/// pass (`std:cxx::cse`, `transforms:reinterp`), the ordinary argument is the function, and the
/// answer is a function value of the same type -- `(f: F) => F!`.
slot_t applyPassToFunctionValue(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

/// The operator every filed pass kernel answers a call with. One function for all of them, because
/// the pass is the URI the call names and not a property of the operator entry: an executor that
/// has no entry of its own for a name answers this one when the module filed a kernel for it.
slot_t passCallOperator(ArgsView &, ArgsView &norm, camel::core::context::Context &ctx);

} // namespace camel::execute