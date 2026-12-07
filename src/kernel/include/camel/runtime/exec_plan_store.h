// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one thing `std.execPlan`'s reader cannot find by itself: the id of the kind.
 *
 * The kind is the registering module's (`std::exec`), and the kernel states how a kind is
 * registered and nothing else (camel/facts/facts.h): it does not name `std.execPlan`'s key. So the
 * id travels the one way that keeps the kernel from naming the module: the module installs it here
 * while the program loads, and the kernel reads it back when a back end asks a graph for its plan
 * (`execPlanOf`, camel/runtime/exec_plan.h). Before the installation the answer is
 * `facts::kNoKind`, which is what a reader that asked the key of an unregistered kind got before
 * this slot existed -- the same refusal, reached without the key.
 *
 * The shape is the one `graphCaller` already has (camel/execute/pass/detail/graph_caller.h): an
 * interface on the lower layer, installed by the module that implements it, so the lower layer is
 * built and understood without the higher one.
 */

#pragma once

#include "camel/facts/facts.h"

namespace camel::runtime {

/// Installs the id of the fact kind a plan is read from. Called once, by the module that registers
/// the kind (`std::exec`), while the program loads.
void setExecPlanKind(facts::KindId kind);

} // namespace camel::runtime