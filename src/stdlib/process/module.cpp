// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The process and the machine it runs on: how long to wait (in seconds), when to end, who the user
 * is, how many hardware threads there are. The terminal is `io`'s.
 *
 * The signatures are written once, in the declaration module `stdlib/process.cml` (design
 * principles 9.4). What is left here is what only C++ knows: the
 * kernels in operators.cpp, the executor that runs them, and the operator traits declared at
 * load -- the purity and the resources (`clock`, `env`, `process`).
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

ProcessModule::ProcessModule(context_ptr_t ctx) : BuiltinModule("process", ctx) {}

module_ptr_t ProcessModule::create(context_ptr_t ctx) {
    return std::make_shared<ProcessModule>(ctx);
}

bool ProcessModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::process::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3).
    camel::core::OperatorTable::instance().declare(
        "process",
        {
            // The process and the machine it runs on. The terminal is `io`'s.
            {"exit", false},
            {"user_name", false},
            {"cpu_count", false},
        });
    // What each touches (docs/design/operators/record.cn.md 1): the process and the machine. A wait
    // is not one of them: it is `time::sleep`, a library function over `time::until`, and the clock
    // it waits on is the one `time` writes.
    {
        using camel::core::sem::AccessMode;
        using camel::core::sem::externalAmbient;
        using camel::core::sem::externalGlobal;
        camel::core::OperatorTable::instance().declareResources(
            "process",
            {
                // Ending the program writes every resource (design principles 3.3,
                // docs/design/evaluation/resources.cn.md 7): it writes the buffered output and
                // releases the external resources, and it is not an effect on one named resource.
                // No graph, scheduler or backend knows the operator's name for it; the ordering
                // rules do the whole job from this one access.
                {"exit", externalGlobal(AccessMode::Write)},
                {"user_name", externalAmbient("env", AccessMode::Read)},
                {"cpu_count", externalAmbient("env", AccessMode::Read)},
            });
    }
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_process(Context *ctx) {
    return new ProcessModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(process, "process", createProcessExecutor);
