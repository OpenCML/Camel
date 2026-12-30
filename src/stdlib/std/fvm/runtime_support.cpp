// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Shared FastVM interpreter helpers.
 *
 * The switch-based and computed-goto interpreters must agree on bytecode
 * control-flow semantics. Consolidating the PICK decision logic here prevents
 * them from drifting apart when branch matching rules evolve.
 */

#include "runtime_support.h"

#include "camel/core/rtdata/base.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/operator_call.h"

using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;

namespace camel::passes::sched::fastvm {

size_t selectBranchArm(const Bytecode &bc, Frame *frame, bool parallelChains) {
    GUARD(frame != nullptr, "FastVM branch selection requires a frame.");

    const data_arr_t nargs = bc.nargs();
    const data_arr_t wargs = bc.wargs();
    GUARD(nargs.size() == 1, "FastVM PICK opcode must have exactly one norm operand.");

    size_t chosen = 0;
    if (bc.withCnt() == 0) {
        chosen = frame->get<bool>(nargs[0]) ? 0 : 1;
    } else {
        const TypeCode condType = frame->codeAt(nargs[0]);
        if (isGCTraced(condType)) {
            Type *condTypePtr = frame->typeAt<Type>(nargs[0]);
            auto *condData    = frame->get<Object *>(nargs[0]);
            chosen            = bc.withCnt();
            for (size_t i = 0; i < bc.withCnt(); ++i) {
                auto *caseData = frame->get<Object *>(wargs[i]);
                if (condData->equals(caseData, condTypePtr, false)) {
                    chosen = i;
                    break;
                }
            }
        } else {
            const slot_t condData = frame->get<slot_t>(nargs[0]);
            chosen                = bc.withCnt();
            for (size_t i = 0; i < bc.withCnt(); ++i) {
                if (condData == frame->get<slot_t>(wargs[i])) {
                    chosen = i;
                    break;
                }
            }
        }
    }
    if (frame->frameLayout() != nullptr) {
        const camel::runtime::ExecPlan &plan = camel::execute::planOf(*frame);
        // A plan whose arms are given by the row table releases what each path leaves in its rows;
        // the old arm releases must not run beside them.
        if (!plan.armReleaseActions.empty() && !plan.slotRowRefusal.empty()) {
            if (const camel::runtime::ExecBranch *branch = plan.branchByChoiceSlot(bc.result)) {
                camel::runtime::releaseUnselectedArmRefs(
                    plan,
                    frame,
                    *branch,
                    chosen,
                    parallelChains);
            }
        }
    }
    return chosen;
}

} // namespace camel::passes::sched::fastvm
