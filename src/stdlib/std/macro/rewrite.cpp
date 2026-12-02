// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Macro draft rewriting.
 *
 * Evaluated macro values are materialized into the graph one transaction owns. Source
 * runtime graphs remain read-only; RuntimeGraphDraftSession commit later
 * rebuilds the reachable runtime closure and remaps static function carriers.
 */

#include "runtime.h"

#include "camel/core/rtdata/func.h"
#include "camel/runtime/node_operator.h"
#include "camel/utils/log.h"

#include <span>
#include <vector>

namespace camel::execute::macro_runtime {

namespace {

using camel::runtime::gc_node_ref_t;
using camel::runtime::GCNodeKind;

gc_node_ref_t bridgeMacroRewriteControl(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t replacedNodeId,
    gc_node_ref_t valueNodeId) {
    auto &draft = transaction.edit();
    const std::vector<gc_node_ref_t> ctrlPreds(
        draft.ctrlInputsOf(replacedNodeId).begin(),
        draft.ctrlInputsOf(replacedNodeId).end());
    // The node a macro rewrote may be a statement of a `sync` block: the gate then takes its place
    // in the chain (takeStatementPlace, called by the caller), so a gate is needed even when
    // nothing ordered the node (docs/design/effects/edges.cn.md 1.5). The chain itself answers
    // whether the node has a place to hand over.
    const bool wasStatement = !draft.syncUsersOf(replacedNodeId).empty() ||
                              camel::runtime::isBlockValue(draft, replacedNodeId);
    // Something may also have ordered the replaced node: an effect written between two others on
    // one resource carries an order edge, and the edges move with the node (takeStatementPlace ->
    // replaceOrderEdgesAt). A materialized value is the work's result and not the work, so it is a
    // node nothing orders and no order edge may sit on (design principles 4.6): the gate is what
    // keeps the place the value may not take.
    const bool wasOrdered =
        !draft.orderInputsOf(replacedNodeId).empty() || !draft.orderUsersOf(replacedNodeId).empty();
    if (!wasStatement && !wasOrdered && draft.normUsersOf(replacedNodeId).empty() &&
        draft.withUsersOf(replacedNodeId).empty()) {
        return valueNodeId;
    }

    const auto *valueHeader = draft.header(valueNodeId);
    GUARD(valueHeader != nullptr, "Macro rewrite bridge requires a materialized value node.");
    camel::runtime::DraftNodeInit gateInit{
        .dataIndex  = valueHeader->dataIndex,
        .dataType   = valueHeader->dataType,
        .kind       = GCNodeKind::Gate,
        .region     = draft.nodeRegion(replacedNodeId),
        .normInputs = std::span<const gc_node_ref_t>(&valueNodeId, 1),
        .ctrlInputs = ctrlPreds,
    };
    return draft.addNode(gateInit);
}

} // namespace

bool applyMacroRewrite(
    camel::runtime::RuntimeGraphDraftSession &session, const MacroCandidate &candidate,
    const MacroEvalResult &result, std::ostream &os) {
    if (!candidate.runtimeGraph || candidate.nodeRef == camel::runtime::kInvalidNodeRef ||
        !result.valid()) {
        return false;
    }

    const auto *runtimeNode = candidate.runtimeGraph->node(candidate.nodeRef);
    if (!runtimeNode) {
        return false;
    }

    auto &transaction               = session.edit(candidate.runtimeGraph);
    auto &draft                     = transaction.edit();
    // The rewrite is one `replace` of that graph (8.1): the value it materializes and the bridge it
    // may put beside it are recorded once, with the regions they touched, and the low-level writes
    // under this boundary fold into it instead of each recording on its own.
    camel::runtime::GraphDraft::NamedEdit edit(draft, camel::runtime::EditKind::Replace);
    const gc_node_ref_t draftNodeId = draft.draftIdOfSourceRef(candidate.nodeRef);
    if (draftNodeId == camel::runtime::kInvalidNodeRef || !draft.alive(draftNodeId)) {
        return false;
    }

    gc_node_ref_t valueNodeId = camel::runtime::kInvalidNodeRef;
    if (result.closureOperand != camel::runtime::kInvalidNodeRef) {
        // The answer is the code of a closure whose captures are values of the program: the same
        // captures, closed over the answer's code.
        const gc_node_ref_t operand = draft.draftIdOfSourceRef(result.closureOperand);
        if (operand == camel::runtime::kInvalidNodeRef || !draft.alive(operand)) {
            return false;
        }
        const auto bound = camel::runtime::bindOf(draft, operand);
        auto *answer     = camel::core::rtdata::fromSlot<::Function *>(result.value());
        if (!bound.has_value() || answer == nullptr || answer->graph() == nullptr) {
            return false;
        }
        // The answer is a graph of a program of its own (the transform reserves one), and the graphs
        // it calls live there too: the session takes all of them in, so the bind names a graph the
        // commit encodes with everything it reaches.
        if (answer->program() != nullptr) {
            session.adoptProgram(*answer->program());
        }
        session.adoptGraph(answer->graph());
        valueNodeId = draft.addBindNode(answer->graph()->id(), result.type, bound->captures);
        draft.addDependency(answer->graph()->id());
        draft.setNodeRegion(valueNodeId, draft.nodeRegion(draftNodeId));
    } else {
        valueNodeId = draft.materializeStaticValue(result.value(), result.type, result.runtimeFlags);
    }
    const gc_node_ref_t replacementNodeId =
        bridgeMacroRewriteControl(transaction, draftNodeId, valueNodeId);

    draft.takeStatementPlace(draftNodeId, replacementNodeId);
    draft.replaceAllValueUses(draftNodeId, replacementNodeId);
    draft.replaceAllCtrlUses(draftNodeId, replacementNodeId);
    if (replacementNodeId != valueNodeId && draft.syncUsersOf(replacementNodeId).empty()) {
        const std::vector<gc_node_ref_t> users(
            draft.ctrlUsersOf(replacementNodeId).begin(),
            draft.ctrlUsersOf(replacementNodeId).end());
        for (gc_node_ref_t user : users) {
            if (camel::runtime::isChainStatement(draft, user) &&
                camel::runtime::sameSyncBlock(draft, user, replacementNodeId)) {
                (void)draft.appendChainStatement(user, replacementNodeId);
                break;
            }
        }
    }
    if (draft.outputNode() == draftNodeId) {
        draft.setOutputNode(replacementNodeId);
    }
    if (draft.returnNode() == draftNodeId) {
        draft.setReturnNode(replacementNodeId, camel::runtime::GCReturnKind::Self);
    }
    // What the replaced call called is no longer called by this graph: the table of graphs it
    // depends on says so too, or the graph the macro was written in (a library instance such as the
    // body of `with_grad`) stays reachable from the program it was expanded out of.
    const auto *replacedHeader = draft.header(draftNodeId);
    const bool calledAGraph    = replacedHeader != nullptr &&
                              (replacedHeader->kind == GCNodeKind::Func ||
                               replacedHeader->kind == GCNodeKind::Bind);
    const camel::runtime::GraphId replacedCallee =
        calledAGraph ? draft.calleeIdOf(draftNodeId) : camel::runtime::kInvalidGraphId;
    draft.eraseNode(draftNodeId);
    if (camel::runtime::isValid(replacedCallee)) {
        draft.dropUncalledGraphs(std::span<const camel::runtime::GraphId>(&replacedCallee, 1));
    }

    (void)os;
    CAMEL_LOG_INFO_S(
        "Macro",
        "Rewrote {}::ref#{} -> draft#{}.",
        candidate.runtimeGraph->name(),
        candidate.nodeRef,
        replacementNodeId);
    return true;
}

} // namespace camel::execute::macro_runtime
