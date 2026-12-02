// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The edges of a replacement that a rewrite makes: taking a statement's place, and moving the
// values that read it. The passes that put an operator where a call (or a region of calls) stood
// share this file instead of each writing the rules of docs/design/effects/edges.cn.md 4 again.

#include "camel/runtime/graph_edit.h"

#include <algorithm>
#include <vector>

namespace camel::runtime {

void moveStatementPlaceOnto(
    GraphTransaction &txn, const GCGraph &graph, std::span<const gc_node_ref_t> replaced,
    gc_node_ref_t call) {
    auto &draft           = txn.edit();
    const auto isReplaced = [replaced](gc_node_ref_t ref) {
        return std::find(replaced.begin(), replaced.end(), ref) != replaced.end();
    };
    std::vector<gc_node_ref_t> controls;
    for (const gc_node_ref_t ref : replaced) {
        draft.takeStatementPlace(ref, call);
        // The control inputs a statement the replaced node ordered names it by; only that name
        // moves, everything else the user refers to stays where it is.
        for (const gc_node_ref_t user : graph.waitUsersOf(ref)) {
            if (isReplaced(user) || !draft.alive(user)) {
                continue;
            }
            std::vector<gc_node_ref_t> ordered(
                draft.ctrlInputsOf(user).begin(),
                draft.ctrlInputsOf(user).end());
            bool moved = false;
            for (auto &input : ordered) {
                if (input != ref) {
                    continue;
                }
                input = call;
                moved = true;
            }
            if (moved) {
                draft.setCtrlInputs(user, ordered);
            }
        }
        // A control predecessor written outside the replaced set: with the statements gone it is
        // the call's, and one entry per predecessor is enough.
        for (const gc_node_ref_t pred : graph.waitInputsOf(ref)) {
            if (isReplaced(pred) ||
                std::find(controls.begin(), controls.end(), pred) != controls.end()) {
                continue;
            }
            controls.push_back(pred);
        }
    }
    for (const gc_node_ref_t pred : controls) {
        const auto ctrl = draft.ctrlInputsOf(call);
        if (std::find(ctrl.begin(), ctrl.end(), pred) != ctrl.end()) {
            continue;
        }
        std::vector<gc_node_ref_t> grown(ctrl.begin(), ctrl.end());
        grown.push_back(pred);
        draft.setCtrlInputs(call, grown);
    }
}

void replaceValueUsesOnto(GraphTransaction &txn, gc_node_ref_t replaced, gc_node_ref_t call) {
    auto &draft = txn.edit();
    draft.replaceAllValueUses(replaced, call);
    if (draft.outputNode() == replaced) {
        draft.setOutputNode(call);
    }
    if (draft.exitNode() == replaced) {
        draft.setExitNode(call);
    }
    if (draft.returnNode() == replaced) {
        draft.setReturnNode(call, draft.returnKind());
    }
}

} // namespace camel::runtime