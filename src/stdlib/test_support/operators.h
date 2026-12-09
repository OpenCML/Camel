// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"
#include "camel/core/type.h"

#include <string>
#include <unordered_map>

namespace ctx = camel::core::context;

// The probes of the module: the meeting point the calls of a test wait at, the CPU time the
// process has used, and the count of the threads it has.
slot_t __test_support_rendezvous__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
slot_t __test_support_cpu_seconds__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
slot_t __test_support_thread_count__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// A native operator with a generic declaration and `with` parameters that have defaults: it gives
// back its three `with` values as one number, so a test reads which defaults a call was given.
slot_t __test_support_with_probe__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// The same for an array argument, so the operator is a set of two declarations.
slot_t __test_support_with_probe_array__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
slot_t __test_support_arity_two__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// A generic add under the operator names the #impl fixtures of the tests use: one kernel,
// registered once per fixture operator (the tests pin a direct call folding into one kernel call).
slot_t __test_support_add__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// The subtract the fixtures register; the second is deliberately wrong, which is what
// impl.disagreement is for.
slot_t __test_support_sub__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
slot_t __test_support_sub_wrong__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// The divide the gradient fixtures register.
slot_t __test_support_div__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);

std::unordered_map<std::string, operator_t> getTestSupportOpsMap();