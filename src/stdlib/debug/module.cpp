// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * debug module wiring.
 *
 * The module is one Camel file (`src/stdlib/debug.cml`: the observed channel and the two forms
 * of `debug::print`) plus one native operator. The kernel is C++ because a write is a kernel:
 * the text of a value, the place of a call and a write to the standard error are not expressions
 * the language writes. Everything a reader looks for in this module -- the resource, the
 * declaration of the two forms -- is Camel; this file exists because a kernel is C++.
 */

#include "module.h"

#include "operators.h"

#include "camel/core/context/context.h"
#include "camel/execute/executor.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

namespace {

class DebugExecutor : public Executor {
  public:
    explicit DebugExecutor(context_ptr_t ctx)
        : Executor(std::move(ctx), camel::debug::operatorKernels()) {}
};

} // namespace

DebugModule::DebugModule(context_ptr_t ctx) : BuiltinModule("debug", ctx) {
    // The traits, the resources, the position of a call and the derivative rule of the module's
    // own operator, published when the module is created: the front end compares the declaration
    // in `debug.cml` against them, one word at a time.
    camel::debug::registerOperatorMetadata();
}

module_ptr_t DebugModule::create(context_ptr_t ctx) { return std::make_shared<DebugModule>(ctx); }

bool DebugModule::load() {
    if (loaded_) {
        return true;
    }
    ::camel::registrations::debug::installExecutorFactories(context_);
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_debug(Context *ctx) { return new DebugModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(debug, "debug", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<DebugExecutor>(ctx);
});
