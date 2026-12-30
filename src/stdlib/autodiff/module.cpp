// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * autodiff module wiring.
 */

#include "module.h"

#include "builtin_rules.h"
#include "operators.h"

#include <mutex>

#include "camel/core/context/context.h"
#include "camel/core/node_attrs.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

namespace {

/// The declaration tag of a custom derivative rule (design principles 9.2, 9.8):
/// `export tag vjp::<F>(rule: F) on func when is_function::<F>()`. Its fact is the graph
/// reference of the rule function; the GIR builder keeps that graph in the reference table of
/// the function's graph (kGraphRefRule), and this module reads it while it builds a gradient.
/// No pipeline pass reads it, so it names no reader: it is read by the operators of this
/// module.
constexpr std::string_view kVjpTag = "autodiff::vjp";

class AutodiffExecutor : public Executor {
  public:
    explicit AutodiffExecutor(context_ptr_t ctx)
        : Executor(std::move(ctx), camel::autodiff::operatorKernels()) {}
};

} // namespace

AutodiffModule::AutodiffModule(context_ptr_t ctx) : BuiltinModule("autodiff", ctx) {
    // The reverse rules of the builtin arithmetic are the engine's: a context that never loads
    // this module does not change the shared registry.
    static std::once_flag rulesRegistered;
    std::call_once(rulesRegistered, [] { registerBuiltinVjpRules(); });
    camel::autodiff::registerOperatorMetadata();
    for (const auto &group : camel::autodiff::operatorGroups()) {
        exportEntity(group->name(), group);
    }
    // The tag is declared and exported by stdlib/autodiff.cml
    // (`export tag vjp::<F>(rule: F) on func when is_function::<F>()`); what stays here is the
    // fact the module reads it as, which a tag declaration cannot carry: the rule is a graph.
    camel::core::attr::registerKey(kVjpTag, {.kind = camel::core::attr::ValueKind::Graph});
}

module_ptr_t AutodiffModule::create(context_ptr_t ctx) {
    return std::make_shared<AutodiffModule>(ctx);
}

bool AutodiffModule::load() {
    if (loaded_) {
        return true;
    }
    ::camel::registrations::autodiff::installExecutorFactories(context_);
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_autodiff(Context *ctx) {
    return new AutodiffModule(ctx->shared_from_this());
}
// The same engine binary is also installed where the dotted, explicit module name
// `std.cxx.autodiff` resolves (`stdlib/std/cxx/autodiff.cmo`). That name is not a C identifier, so
// it has no `camel_module_create_<name>` entry; the loader asks for the generic entry second
// (design principles 9.4; module/dynamic.cpp). The declaration module beside the file is what
// carries the name and the signatures; this entry only makes the implementation load.
Module *camel_module_create(Context *ctx) { return new AutodiffModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(autodiff, "autodiff", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<AutodiffExecutor>(ctx);
});
