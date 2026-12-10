// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The test-side module: a `.cmo` whose declaration module is `test/passes/impl_body.cml` beside it,
 * built for the plans that import it and not part of an install
 * (`test/passes/impl_body/CMakeLists.txt`).
 *
 * Its operator exists for the load-time judgement on the body of an `#impl` function
 * (`RuntimeDiag::ImplBodyBeyondDeclaration`): the judgement is what a program owes on a body the
 * operator's declaration does not cover, and a released module must not carry a body that writes
 * `console`, so the fixture lives here. What only C++ knows is below: the kernel is the divide,
 * while the body in the declaration module is `a * a` and writes `console`.
 *
 * The body that is within its declaration is `test/passes/impl_body_ok`, a module of its own: the
 * judgement is on every `#impl` body of the module as it loads, so one module cannot show both.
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

class ImplBodyExecutor final : public Executor {
  public:
    explicit ImplBodyExecutor(context_ptr_t ctx)
        : Executor(std::move(ctx), {{"op/impl_body_beyond_div_d", divideKernel}}) {}
};

class ImplBodyModule final : public BuiltinModule {
  public:
    explicit ImplBodyModule(context_ptr_t ctx) : BuiltinModule("impl_body", std::move(ctx)) {}

    bool load() override {
        if (loaded_)
            return true;
        ::camel::registrations::impl_body::installExecutorFactories(context_);
        // The kernel reads its two arguments and nothing else.
        camel::core::OperatorTable::instance().declare("impl_body", {{"op/impl_body_beyond_div_d", true}});
        // The declaration the body is judged against: a spec with no access, no allocation and no
        // external effect, which is the declaration of an operator that touches no resource (design
        // 8.1). The body writes `console`, so it is beyond it.
        camel::core::OperatorTable::instance().declareResources(
            "impl_body", {{"op/impl_body_beyond_div_d", camel::core::sem::ResourceSpec{}}});
        loaded_ = true;
        return true;
    }
};
} // namespace

extern "C" Module *camel_module_create_impl_body(Context *ctx) {
    return new ImplBodyModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(impl_body, "impl_body", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<ImplBodyExecutor>(std::move(ctx));
});