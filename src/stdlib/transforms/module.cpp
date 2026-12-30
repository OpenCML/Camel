// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * transforms module wiring: the operators of the module and the executor that runs their kernels.
 */

#include "module.h"

#include "camel/core/context/context.h"
#include "camel/runtime/node_operator_view.h"
#include "first_with_as_param_operator.h"
#include "jvp.h"
#include "jvp_operator.h"
#include "loop_pairs.h"
#include "reinterp_operator.h"
#include "split.h"
#include "split_operator.h"
#include "transpose_operator.h"
#include "vmap.h"
#include "vmap_operator.h"

#include "camel/compile/gir/rule_templates.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/forward.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/opt.h"
#include "camel/execute/pass/params.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"

#include <array>
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program.h"

#include "registrations.gen.h"
#include <algorithm>
#include <string>
#include <utility>

using namespace camel::core::context;
using namespace camel::core::module;

/// The executors this module's operators run on: `jvp`, `vmap` and `split`, whose kernels build the
/// transform's graph when the call runs (jvp_operator.cpp, vmap_operator.cpp, split_operator.cpp).
/// One executor per module, so the kernel tables are handed over as one.
class TransformsExecutor : public Executor {
  public:
    explicit TransformsExecutor(context_ptr_t ctx) : Executor(std::move(ctx), kernels()) {}

  private:
    static std::unordered_map<std::string, operator_t> kernels() {
        auto all = camel::transforms::operatorKernels();
        for (auto &[name, kernel] : camel::transforms::vmapOperatorKernels()) {
            all[name] = kernel;
        }
        for (auto &[name, kernel] : camel::transforms::splitOperatorKernels()) {
            all[name] = kernel;
        }
        for (auto &[name, kernel] : camel::transforms::reinterpOperatorKernels()) {
            all[name] = kernel;
        }
        for (auto &[name, kernel] : camel::transforms::firstWithAsParamOperatorKernels()) {
            all[name] = kernel;
        }
        return all;
    }
};

TransformsModule::TransformsModule(context_ptr_t ctx) : BuiltinModule("transforms", ctx) {
    // `jvp`, `vmap` and `split` are the module's operators, beside the pass: `reinterp<jvp>(f)`,
    // `reinterp<vmap>(f)` and `split(f)` are value-level transforms (jvp.h, vmap.h, split.h), so
    // they are reached as calls and not as passes.
    camel::transforms::registerOperatorMetadata();
    camel::transforms::registerVmapOperatorMetadata();
    camel::transforms::registerSplitOperatorMetadata();
    camel::transforms::registerTransposeOperatorMetadata();
    camel::transforms::registerReinterpOperatorMetadata();
    // `jvp` and `vmap` are not operators of this module: they are the library's `reinterp<jvp>` and
    // `reinterp<vmap>` (transforms.cml), and their hosts are registered beside the metadata below.
    // `transpose` is declared in `transforms.cml` (`transpose::<F>(f) => Transpose<F>`): the
    // declaration is its signature, and the value the call builds is the pullback of a linear
    // function's graph (transpose/walk.cpp), so the module exports no group for it here.
    // `reinterp<H>(f)`: the one entry of the transforms; `jvp` and `vmap` are rule sets it takes.
    for (const auto &group : camel::transforms::reinterpOperatorGroups()) {
        exportEntity(group->name(), group);
    }
    // `split` cuts a lifted function into the two halves `vjp` is written with (split.cpp).
    for (const auto &group : camel::transforms::splitOperatorGroups()) {
        exportEntity(group->name(), group);
    }
    // `first_with_as_param` reinterprets a signature: it answers a copy of the function's graph
    // whose first `with` port is an ordinary one (first_with_as_param_operator.cpp).
    camel::transforms::registerFirstWithAsParamOperatorMetadata();
    for (const auto &group : camel::transforms::firstWithAsParamOperatorGroups()) {
        exportEntity(group->name(), group);
    }
    // The mark `jvp` leaves on the loop it lifted, and the arrangement it names (loop_pairs.h):
    // a loop's collection slots are the values and their tangents only when a transform wrote that
    // there, and a reader that finds no mark treats the loop as the program's own. A symbol, one
    // per node, equal values only when two such loops are merged -- the mark is not something to be
    // granted to code that did not have it (the same shape as `repetition.ordered`).
    camel::core::attr::registerKey(
        camel::transforms::kTangentPairsKey,
        camel::core::attr::KeySpec{
            .kind    = camel::core::attr::ValueKind::Symbol,
            .combine = camel::core::attr::rules::inner(),
            .merge   = camel::core::attr::rules::equalOnly()});
}

module_ptr_t TransformsModule::create(context_ptr_t ctx) {
    return std::make_shared<TransformsModule>(ctx);
}

bool TransformsModule::load() {
    if (loaded_) {
        return true;
    }
    ::camel::registrations::transforms::installExecutorFactories(context_);
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_transforms(Context *ctx) {
    return new TransformsModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(transforms, "transforms", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<TransformsExecutor>(ctx);
});
