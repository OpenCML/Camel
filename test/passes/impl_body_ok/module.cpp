// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The control of the test-side module: the same shape as `test/passes/impl_body` and a body that stays
 * within what its operator declares, so loading it is not the judgement.
 *
 * A `.cmo` whose declaration module is `test/passes/impl_body_ok.cml` beside it, built for the plans
 * that import it and not part of an install (`test/passes/impl_body_ok/CMakeLists.txt`). A control
 * that no released module can serve: the body of an `#impl` function is judged for the module it is
 * written in, and a program cannot declare the kernel to hang one on.
 */

#include "camel/core/context/context.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/execute/executor.h"
#include "registrations.gen.h"

namespace {
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::rtdata;

// The kernel is the divide, which the body in the declaration module does not compute (`a * a`), so a
// call that reached the kernel is told apart from one that ran the body.
slot_t divideKernel(ArgsView &, ArgsView &norm, Context &) {
    return toSlot(norm.get<double>(0) / norm.get<double>(1));
}

class ImplBodyOkExecutor final : public Executor {
  public:
    explicit ImplBodyOkExecutor(context_ptr_t ctx)
        : Executor(std::move(ctx), {{"op/impl_body_within_div_d", divideKernel}}) {}
};

class ImplBodyOkModule final : public BuiltinModule {
  public:
    explicit ImplBodyOkModule(context_ptr_t ctx) : BuiltinModule("impl_body_ok", std::move(ctx)) {}

    bool load() override {
        if (loaded_)
            return true;
        ::camel::registrations::impl_body_ok::installExecutorFactories(context_);
        // The kernel reads its two arguments and nothing else.
        camel::core::OperatorTable::instance().declare("impl_body_ok", {{"op/impl_body_within_div_d", true}});
        // The declaration the body is judged against: no access, no allocation, no external effect.
        // The body computes and touches nothing, so it is within it.
        camel::core::OperatorTable::instance().declareResources(
            "impl_body_ok", {{"op/impl_body_within_div_d", camel::core::sem::ResourceSpec{}}});
        loaded_ = true;
        return true;
    }
};
} // namespace

extern "C" Module *camel_module_create_impl_body_ok(Context *ctx) {
    return new ImplBodyOkModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(impl_body_ok, "impl_body_ok", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<ImplBodyOkExecutor>(std::move(ctx));
});