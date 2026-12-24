// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Native operators re-enter this VM through the same frames and recursion counters as HOFs.

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/execute/function_call.h"
#include "camel/execute/operator_call.h"
#include "camel/runtime/exec_plan.h"
#include "fastvm.h"
#include <utility>

bool FastVMSchedPass::invokeArrivalHook(
    const Bytecode &bc, ctx::Frame &frame, camel::core::sem::ArrivalRequest &request) {
    const auto oper = static_cast<camel::core::OperId>(*bc.extra2());
    const auto hook = camel::core::OperatorTable::instance().arrivalHook(oper);
    if (hook == nullptr) {
        return false;
    }
    const data_arr_t withArgs   = bc.wargs();
    const data_arr_t normalArgs = bc.nargs();
    ctx::FrameArgsView withView(frame, withArgs);
    ctx::FrameArgsView normalView(frame, normalArgs);
    withView.setResultType(frame.typeAt<type::Type>(bc.result));
    normalView.setResultType(withView.resultType());
    withView.setAttrs(*bc.operAttrs());
    normalView.setAttrs(*bc.operAttrs());
    setCallOperator(withView, normalView, oper);
    return hook(withView, normalView, *context_, request);
}

slot_t FastVMSchedPass::completeWaitingOperator(
    const Bytecode &bc, ctx::Frame &frame, size_t pc, double arrival, bool parallelChains) {
    const auto oper             = static_cast<camel::core::OperId>(*bc.extra2());
    const data_arr_t withArgs   = bc.wargs();
    const data_arr_t normalArgs = bc.nargs();
    ctx::FrameArgsView withView(frame, withArgs);
    ctx::FrameArgsView normalView(frame, normalArgs);
    withView.setResultType(frame.typeAt<type::Type>(bc.result));
    normalView.setResultType(withView.resultType());
    withView.setAttrs(*bc.operAttrs());
    normalView.setAttrs(*bc.operAttrs());
    setCallOperator(withView, normalView, oper);
    // The kernel does not run again: the wait's arrival is the value this node produces, and the
    // completion rows run around that value exactly as they would have around the kernel's answer.
    camel::execute::FunctionCallScope scope(*context_, {});
    const bool anchorWanted = camel::core::mm::allocatorChecks().printForeignResources;
    camel::runtime::CountedBoxesBracket boxes;
    if (anchorWanted) {
        boxes.begin();
    }
    const slot_t result = camel::execute::callOperator(
        camel::execute::siteOfSlot(frame, bc.result, camel::execute::planOf(frame)),
        [&] { return camel::core::rtdata::toSlot(arrival); },
        parallelChains);
    if (anchorWanted) {
        camel::runtime::noteCountedCreationAt(frame.graph(), pc, boxes.sinceBegin());
    }
    return result;
}

slot_t FastVMSchedPass::invokeNativeOperator(
    const Bytecode &bc, ctx::Frame &frame, size_t pc, bool runRows, bool parallelChains) {
    const auto oper             = static_cast<camel::core::OperId>(*bc.extra2());
    const auto function         = bc.extra()->func;
    const data_arr_t withArgs   = bc.wargs();
    const data_arr_t normalArgs = bc.nargs();
    ctx::FrameArgsView withView(frame, withArgs);
    ctx::FrameArgsView normalView(frame, normalArgs);
    withView.setResultType(frame.typeAt<type::Type>(bc.result));
    normalView.setResultType(withView.resultType());
    // What a pass recorded about this node (design principles 9.6); the operator's module reads
    // its own keys, the scheduler knows none.
    withView.setAttrs(*bc.operAttrs());
    normalView.setAttrs(*bc.operAttrs());
    // And which node it is: the operator the bytecode was compiled for (camel/core/operator.h).
    setCallOperator(withView, normalView, oper);
    camel::execute::FunctionInvoker invoker;
    if (camel::core::OperatorTable::instance().callsGraphs(oper)) {
        invoker = [&](Function *callee,
                      const camel::runtime::Program *closure,
                      std::span<const slot_t>
                          with,
                      std::span<const slot_t>
                          normal) {
            requireNestedCallRoom(&frame);
            programs_.note(closure);
            const auto site = higherOrderCallSite(callee, closure);
            auto *child     = framePool_.acquire(site.runtimeGraph->frameLayout());
            populateMarkedCallFrame(child, callee, normal, with);
            // callElement increments nestedCalls_ before entering compiled/interpreted code.
            // Restore it on faults as well, so an outer isolation boundary can continue.
            struct RestoreDepth {
                size_t &depth;
                size_t before;
                ~RestoreDepth() { depth = before; }
            } restore{nestedCalls_, nestedCalls_};
            return callElement(site, child);
        };
    }
    camel::execute::FunctionCallScope scope(*context_, std::move(invoker));
    // The anchor's site for every back end that runs bytecode -- std::fvm's two interpreter loops,
    // std::jit's native operator call, and a std::prl graph that was handed to the interpreter as
    // an image: they all reach the operator here, so the question is asked once rather than in each
    // of them. A `Ref` box made while this operator ran has to be a value the plan names the node
    // of this instruction as producing, and the node is found through the counted-site table the
    // compile kept with the plan, because bytecode has a pc here and not a node. Asked only while
    // --gc-check wants the counted blocks, bracketed on this thread (a scheduler may run several),
    // and reported only: the value has already been made and is returned either way.
    const bool anchorWanted = camel::core::mm::allocatorChecks().printForeignResources;
    camel::runtime::CountedBoxesBracket boxes;
    if (anchorWanted) {
        boxes.begin();
    }
    // The operator runs through the one hook every back end calls one through
    // (camel/execute/operator_call.h). The count's rows at this instruction's position run in the
    // hook, except on the JIT's inline path, where the compiled code stores the result and runs
    // the rows itself; `runRows` selects that. This is the site all three bytecode paths reach --
    // std::fvm's two interpreter loops and std::jit's compiled code through the trampoline --
    // because they all reach the operator here. The site's node comes from the plan's own slot
    // table, because bytecode has a destination slot and not a node; the value the operator makes
    // is handed to the rows rather than read back, because the caller publishes it into the slot
    // after this returns.
    const auto site = camel::execute::siteOfSlot(frame, bc.result, camel::execute::planOf(frame));
    const auto run  = [&] { return function(withView, normalView, *context_); };
    const slot_t result = runRows ? camel::execute::callOperator(site, run, parallelChains)
                                  : camel::execute::runNodeWithoutRows(site, run);
    // The anchor reads its bracket after the rows as well as after the call: a row disposes a box
    // and never makes one, so what it reports is what the operator made.
    if (anchorWanted) {
        camel::runtime::noteCountedCreationAt(frame.graph(), pc, boxes.sinceBegin());
    }
    return result;
}
