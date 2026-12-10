// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A module that exists for one reading: it registers an executor for the protocol `io`, which the
 * module `io` already registers.
 *
 * Two modules registering one protocol is the mistake the executor registry
 * (`setInstalledExecutorFactory`) refuses in every build: a protocol has one executor, so the
 * second registration replaces the first, and the operators of the replaced table answer "no such
 * operator" far from the module that made the mistake. This module makes that second registration
 * happen, and nothing else: it has no operators of its own and the table it registers is empty on
 * purpose.
 */

#include "camel/core/context/context.h"
#include "camel/core/module/builtin.h"
#include "camel/execute/executor.h"

#include "registrations.gen.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

using namespace camel::core::context;
using namespace camel::core::module;

namespace {

class DupProbeModule final : public BuiltinModule {
  public:
    explicit DupProbeModule(context_ptr_t ctx) : BuiltinModule("dup_probe", std::move(ctx)) {}

    bool load() override {
        if (loaded_) {
            return true;
        }
        ::camel::registrations::dup_probe::installExecutorFactories(context_);
        loaded_ = true;
        return true;
    }
};

} // namespace

extern "C" {
Module *camel_module_create_dup_probe(Context *ctx) {
    return new DupProbeModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers the protocol for the process when this module loads.
CAMEL_EXECUTOR_FACTORY(dup_probe, "io", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<Executor>(ctx, std::unordered_map<std::string, operator_t>{});
});
