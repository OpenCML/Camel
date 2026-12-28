// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The edges of a replacement that a rewrite makes: taking a statement's place, and moving the
// values that read it. The passes that put an operator where a call (or a region of calls) stood
// share this file instead of each writing the rules of docs/design/evaluation/evaluation.cn.md 7
// again.

#include "camel/runtime/graph_edit.h"

namespace camel::runtime {

void moveStatementPlaceOnto(
    GraphTransaction &txn, std::span<const gc_node_ref_t> replaced, gc_node_ref_t call) {
    auto &draft = txn.edit();
    for (const gc_node_ref_t ref : replaced) {
        draft.takeStatementPlace(ref, call);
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