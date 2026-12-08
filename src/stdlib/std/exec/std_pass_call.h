// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <string>
#include <unordered_map>

#include "camel/execute/executor.h"

/*
 * The `std` protocol's operator table, beside the operator that answers those operators' calls
 * (`pass_call_operator.cpp`): the protocol is the standard library's own, so its table is not a
 * builtin module's -- it is registered with the runtime, not by a module's load.
 */

/// The operators the `std` protocol answers: the optimization passes a program may name as
/// values (`std.cml`, `namespace cxx`). A call to one of them runs that pass over the program the
/// function value belongs to, through `applyRegisteredPass` -- the entry a pipeline word takes --
/// so a program's call and a pipeline's word are one implementation rather than two that agree
/// today, and the pass's own output goes to the run's stdout, the stream the pipeline hands it.
///
/// The map holds those passes and nothing else. Every other name of `std` is answered exactly as it
/// was before this executor existed: the protocol has an executor, that executor has no such
/// operator, and the answer is "no operator" either way.
const std::unordered_map<std::string, operator_t> &getStdProtocolOpsMap();

/// Declares those operators' traits: a call to a pass yields a program and reads nothing else, so
/// it is pure (design principles 3.4: what a pass may arrange). Called once, when the runtime is
/// installed, before any declaration that names one of them is compiled.
void declareStdPassCallTraits();