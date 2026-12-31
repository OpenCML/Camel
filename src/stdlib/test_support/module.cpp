// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The facilities a test of the runtime uses, not a program: a meeting point that orders the calls
 * waiting at it, and the count of the threads this process has. Both make a property of the
 * scheduler visible.
 *
 * Their signatures are written once, in the declaration module `stdlib/test_support.cml` (design
 * principles 9.4). What is left here is what only C++ knows: the kernels in operators.cpp, the
 * executor that runs them, and the operator traits and resources declared at load. Neither
 * operator is pure: one waits for other calls and one reads the process.
 */

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "executor.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

TestSupportModule::TestSupportModule(context_ptr_t ctx) : BuiltinModule("test_support", ctx) {}

module_ptr_t TestSupportModule::create(context_ptr_t ctx) {
    return std::make_shared<TestSupportModule>(ctx);
}

bool TestSupportModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::test_support::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3).
    camel::core::OperatorTable::instance().declare(
        "test_support",
        {
            // Blocks until other calls arrive.
            {"rendezvous", false},
            // Reads the threads of this process.
            {"thread_count", false},
            // Reads the CPU time of this process.
            {"cpu_seconds", false},
            // The shape, data and device of this ordinary array are fixed.
            {"device_array", true},
            // Reads its with arguments and nothing else.
            {"with_probe", true},
            {"with_probe_array", true},
            // Reads its with arguments and nothing else.
            {"arity_two", true},
            // The add the #impl fixtures register: reads its two arguments and nothing else.
            {"op/impl_ordinary_add_l", true},
            {"op/impl_agreement_add_l", true},
            {"op/impl_differential_add_l", true},
            {"op/impl_generic_add_l", true},
            {"op/impl_kernel_arms_add_i", true},
            {"op/impl_kernel_arms_sub_i", true},
            {"op/impl_disagreement_sub_l", true},
            {"op/impl_disagreement_compile_sub_l", true},
            {"op/held_graphs_add_l", true},
            {"op/opt_keeps_body_div_d", true},
            {"op/impl_body_within_div_d", true},
            {"op/impl_grad_body_library_div_d", true},
            {"op/impl_grad_body_div_d", true},
            {"op/impl_grad_body_ambiguous_div_d", true},
            {"op/tag_below_sub_l", true},
            {"op/tag_below_add_l", true},
            {"op/tag_above_sub_l", true},
            {"op/tag_above_add_l", true},
            {"op/nondeterministic_sub_l", true},
            {"op/when_arms_disjoint_add_l", true},
            {"op/when_arms_disjoint_sub_i", true},
            {"op/impl_generic_fixed_add_l", true},
            {"op/at_add_l", true},
            {"op/at_private_add_l", true},
            {"op/impl_pass_optimizer_add_l", true},
            {"op/impl_kernel_arms_agreement_add_i", true},
            {"op/impl_kernel_arms_plain_sub_l", true},
            // The C++ add beside a same-named Camel body: reads its two arguments, nothing else.
            {"op/overload_set_add_l", true},
        });
    // What each touches (docs/design/operators/record.cn.md 1): the one meeting point of the
    // process, and the process itself. The declaration module names the same two resources.
    {
        using camel::core::sem::AccessMode;
        using camel::core::sem::externalAmbient;
        camel::core::OperatorTable::instance().declareResources(
            "test_support",
            {
                // The meeting point keeps no order between the calls that wait at it: what one of
                // them returns depends on which other call got there at the same time, not on
                // where it is written (design principles 3.3, "unordered resources"). The record
                // written here is the one `resource rendezvous_point unordered` in
                // `stdlib/test_support.cml` states, and the two are compared as text.
                {"rendezvous",
                 externalAmbient(
                     "rendezvous_point",
                     AccessMode::ReadModifyWrite,
                     camel::core::sem::ResourceModifiers{.unordered = true})},
                {"thread_count", externalAmbient("process:process", AccessMode::Read)},
                {"cpu_seconds", externalAmbient("process:process", AccessMode::Read)},
            });
    }
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_test_support(Context *ctx) {
    return new TestSupportModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(test_support, "test_support", createTestSupportExecutor);
