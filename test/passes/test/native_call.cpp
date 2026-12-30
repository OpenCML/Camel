// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Replace only the explicit fixture helper with an original-graph native callback.

#include "camel/runtime/env_table.h"
#include "native_call.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/execute/executor.h"
#include "camel/execute/function_call.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"
#include <array>
#include <stdexcept>

namespace {
slot_t invokeOriginal(ArgsView &, ArgsView &norm, camel::core::context::Context &context) {
    const std::array<slot_t, 1> arguments{norm.slot(1)};
    return camel::execute::invokeFunction(context, norm.get<::Function *>(0), {}, arguments);
}
} // namespace

const Function *NativeCallbackTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    namespace rt       = camel::runtime;
    constexpr auto uri = "test:native_callback";
    camel::core::OperatorTable::instance().set(
        uri,
        {.pure = false, .callsGraphs = true, .readsGraphs = true});
    // What it touches is the function value it is handed and calls (ordinary operand 0,
    // `invokeOriginal`), so the declaration names that operand instead of leaving the operator
    // with the coarse "reaches outside, itemizing nothing" one nobody declared gets (design
    // principles 3.3: a function operand's accesses are read off the value the node carries).
    camel::core::OperatorTable::instance().declareResources(
        uri,
        camel::core::sem::ResourceSpec{
            .functionSlots = {camel::core::sem::ResourceBinding{
                .kind = camel::core::sem::ResourceBinding::Kind::Norm}}});
    // Schedulers resolve the URI through the executor manager, independently of the function
    // pointer retained in the graph payload; the protocol's factory is this module's table's
    // (`CAMEL_EXECUTOR_FACTORY` at the end of this file), installed when the module loads.
    rt::RuntimeGraphDraftSession session(context_, program);
    bool changed = false;
    for (auto *owner : session.collectReachableRuntimeGraphs()) {
        for (rt::gc_node_ref_t id = 0; id < owner->nodeCount(); ++id) {
            if (owner->node(id)->kind != rt::GCNodeKind::Func)
                continue;
            auto *callee = session.work().calleeOf(session.work().enclosingTable(*owner), *owner, id);
            if (!callee || callee->name() != "native_callback")
                continue;
            if (owner->normInputsOf(id).size() != 2 || !owner->withInputsOf(id).empty())
                throw std::runtime_error("test native_callback helper must take (function, int)");
            auto &draft = session.edit(owner).edit();
            auto *type  = owner->node(id)->dataType();
            const auto call =
                draft.addOperNode(type, &invokeOriginal, uri, draft.allocateRuntimeSlot(type));
            // Earlier replacements in this owner may already have forwarded the
            // current call's inputs. The frozen owner still names erased nodes.
            draft.setNormInputs(call, draft.normInputsOf(id));
            draft.setNodeOrigin(call, owner->nodeOrigin(id));
            draft.replaceAllValueUses(id, call);
            // The call takes the place the helper held in its block's chain and the order edges that met
            // at it: the replacement keeps what ordered the node it replaces.
            draft.takeStatementPlace(id, call);
            draft.replaceCompletionRefs(id, call);
            if (draft.outputNode() == id)
                draft.setOutputNode(call);
            if (draft.exitNode() == id)
                draft.setExitNode(call);
            if (draft.returnNode() == id)
                draft.setReturnNode(call, draft.returnKind());
            draft.eraseNode(id);
            changed = true;
        }
    }
    return passResultFunction(changed ? session.commit() : program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(nativeCallbackKernel, kNativeCallbackTestPass, camel::execute::makePass<NativeCallbackTestPass>());

// The executor factory of this pass's protocol: the operator the pass replaces calls through, and
// the context the executor is built for. The table generated from this macro registers it when the
// module loads.
CAMEL_EXECUTOR_FACTORY(
    native_callback,
    "test",
    [](::camel::core::context::context_ptr_t ctx) -> executor_ptr_t {
        return std::make_shared<Executor>(
            std::move(ctx),
            std::unordered_map<std::string, operator_t>{{"native_callback", &invokeOriginal}});
    });

