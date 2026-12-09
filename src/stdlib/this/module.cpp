// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "executor.h"
#include "operators.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

/*
 * The Zen of Camel, as a string value. Its signature is written once, in the declaration module
 * `stdlib/this.cml` (design principles 6.4); what is left here is the
 * kernel in operators.cpp, the executor that runs it, and the purity declared at load.
 */

ThisModule::ThisModule(context_ptr_t ctx) : BuiltinModule("this", ctx) {}

module_ptr_t ThisModule::create(context_ptr_t ctx) { return std::make_shared<ThisModule>(ctx); }

bool ThisModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::this_module::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3).
    camel::core::OperatorTable::instance().declare(
        "this",
        {
            // A constant text.
            {"zen", true},
        });
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_this(Context *ctx) { return new ThisModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(this, "this", createThisExecutor);
