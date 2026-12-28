// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "fault.h"

#include "../std/cxx/opt/generic/rewrite.h"
#include "camel/core/rtdata/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/test/anchor.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/type_agreement.h"

#include <utility>
#include <vector>
#include "camel/core/operator_names.h"

using camel::passes::test::anchorNode;
using camel::passes::test::blankNode;

const Function *DropCallArgumentTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    using camel::runtime::GCNodeKind;
    camel::runtime::RuntimeGraphDraftSession session(context_, program);
    for (auto *owner : session.collectReachableRuntimeGraphs()) {
        auto &transaction = session.edit(owner);
        auto &draft       = transaction.edit();
        for (camel::runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            const auto *header = draft.header(id);
            if (!header || header->kind != GCNodeKind::Func || draft.normInputsOf(id).empty()) {
                continue;
            }
            // The FUNC now passes one argument fewer than its callee has parameters.
            draft.unlinkInput(
                camel::runtime::DraftEdgeKind::Data,
                id,
                draft.normInputsOf(id).back());
            return passResultFunction(session.commit());
        }
    }
    return passResultFunction(program);
}

namespace {

/// Runs `breakBranch(draft, pick, join)` on the first branch of `main` and commits.
template <typename Fn>
const camel::runtime::Program *breakFirstBranchOfMain(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    Fn breakBranch) {
    using camel::runtime::GCNodeKind;
    camel::runtime::RuntimeGraphDraftSession session(context, program);
    for (auto *owner : session.collectReachableRuntimeGraphs()) {
        if (owner->name() != "main") {
            continue;
        }
        auto &transaction = session.edit(owner);
        auto &draft       = transaction.edit();
        for (camel::runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            const auto *header = draft.header(id);
            if (!header || header->kind != GCNodeKind::Pick) {
                continue;
            }
            // The branch is its own value node: the two arguments name one node.
            breakBranch(transaction, id, id);
            return session.commit();
        }
    }
    return program;
}

} // namespace

const Function *LeakBranchArmTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(breakFirstBranchOfMain(
        context_,
        program,
        [](camel::runtime::GraphTransaction &transaction,
           camel::runtime::gc_node_ref_t pick,
           camel::runtime::gc_node_ref_t join) {
            auto &draft = transaction.edit();
            // A node of the first arm that waits on the PICK, which in turn waits on it: the branch
            // reads the results of its arms, so nothing in an arm may wait on the branch.
            // The first arm hands the branch its result, so the result is a node the program
            // reaches; it is made to wait on the PICK through a sync edge, which a GATE takes from
            // any statement of its region.
            const auto results = draft.view().armResultsOf(pick);
            if (results.empty()) {
                return;
            }
            const camel::runtime::gc_node_ref_t first = results[0];
            const auto stray = draft.addGateNode(camel::core::type::Type::Float32());
            draft.setNormInputs(stray, std::span<const camel::runtime::gc_node_ref_t>(&first, 1));
            draft.setNodeRegion(stray, draft.armRegionOf(pick, 0));
            draft.appendInput(camel::runtime::DraftEdgeKind::Sync, stray, pick);
            draft.setRegionResult(draft.armRegionOf(pick, 0), stray);
            std::vector<camel::runtime::gc_node_ref_t> inputs(
                draft.normInputsOf(pick).begin(),
                draft.normInputsOf(pick).end());
            inputs[1] = stray;
            draft.setNormInputs(pick, inputs);
            (void)join;
        }));
}

const Function *ShareBranchArmTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(breakFirstBranchOfMain(
        context_,
        program,
        [](camel::runtime::GraphTransaction &transaction,
           camel::runtime::gc_node_ref_t,
           camel::runtime::gc_node_ref_t join) {
            auto &draft = transaction.edit();
            // The second arm's result now depends on the first arm's.
            const auto tails = draft.view().armResultsOf(join);
            if (tails.size() >= 2 && tails[0] != tails[1]) {
                const auto first = tails[0], second = tails[1];
                draft.appendInput(camel::runtime::DraftEdgeKind::Sync, second, first);
            }
        }));
}

const Function *OrderOnlyEffectTestPass::apply(const camel::runtime::Program *program, std::ostream &out) {
    using camel::runtime::DraftEdgeKind;
    using camel::runtime::GCNodeKind;
    camel::runtime::RuntimeGraphDraftSession session(context_, program);
    for (auto *owner : session.collectReachableRuntimeGraphs()) {
        auto &transaction = session.edit(owner);
        auto &draft       = transaction.edit();
        for (camel::runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            const auto *header = draft.header(id);
            if (header == nullptr || header->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto uri = camel::passes::generic::operUriOf(transaction, id);
            // Not an effect: the strip is about what an effect stands on. `:io/` is the family of
            // operators whose running is observed (a print, a save); the others compute values.
            if (!uri.starts_with(camel::core::kCoreOperatorIoNamespace)) {
                continue;
            }
            // Identify the effect before stripping its credentials.
            out << "order_only_effect: node=" << id << " uri=" << uri
                << " runtimeFlags=" << static_cast<int>(header->runtimeFlags) << "\n";
            // A node to hang the order edge on: the effect's own chain predecessor when it has one,
            // its first value input otherwise. The edge is what keeps the effect in the graph (a
            // node with no edge at all is not a graph).
            camel::runtime::gc_node_ref_t anchor = camel::runtime::kInvalidNodeRef;
            // The predecessor this effect waits for, asked of the chain that carries a wait rather
            // than of the control kind: a control link is written as a sync edge once P0-2 lands,
            // and then the branch below would be empty for every node (P0-2 report, fault sample).
            const std::vector<camel::runtime::gc_node_ref_t> syncPreds =
                draft.view().predecessors(id, camel::graph::EdgeKind::Sync);
            if (!syncPreds.empty()) {
                anchor = syncPreds.front();
            } else if (!draft.normInputsOf(id).empty()) {
                anchor = draft.normInputsOf(id).front();
            }
            if (anchor == camel::runtime::kInvalidNodeRef) {
                continue;
            }
            // Every edge the effect stands on goes, both directions; what is left is one order
            // edge -- an edge that orders two nodes that both run and makes neither of them run
            // (docs/design/evaluation/evaluation.cn.md 2). Nothing reads the effect, no chain holds it,
            // no result returns it: the commit must refuse it.
            for (camel::runtime::gc_node_ref_t pred : draft.normInputsOf(id)) {
                draft.unlinkInput(DraftEdgeKind::Data, id, pred);
            }
            for (camel::runtime::gc_node_ref_t pred : draft.withInputsOf(id)) {
                draft.unlinkInput(DraftEdgeKind::Data, id, pred, camel::runtime::PortRole::Context);
            }
            for (camel::runtime::gc_node_ref_t pred :
                 draft.view().predecessors(id, camel::graph::EdgeKind::Sync)) {
                draft.unlinkInput(DraftEdgeKind::Sync, id, pred);
            }
            // Both directions: an effect another node reads, or a chain that holds it as its
            // predecessor, still stands on that edge, so those edges go too.
            for (camel::runtime::gc_node_ref_t user : draft.normUsersOf(id)) {
                draft.unlinkInput(DraftEdgeKind::Data, user, id);
            }
            for (camel::runtime::gc_node_ref_t user : draft.withUsersOf(id)) {
                draft.unlinkInput(DraftEdgeKind::Data, user, id, camel::runtime::PortRole::Context);
            }
            for (camel::runtime::gc_node_ref_t user : draft.syncUsersOf(id)) {
                draft.unlinkInput(DraftEdgeKind::Sync, user, id);
            }
            // The effect keeps one edge and only one: an order edge out of it, to a node of its own
            // region (an order edge that enters a region breaks docs/design/graph-model/model.cn.md 5.2 first, and that
            // refusal is not the one this instrument is for). Order is not a credential (3.1,
            // docs/design/evaluation/evaluation.cn.md 2); it only keeps the node from being dropped as dead before the
            // credential check sees it.
            camel::runtime::gc_node_ref_t other = camel::runtime::kInvalidNodeRef;
            for (camel::runtime::gc_node_ref_t candidate = 0; candidate < draft.nodeSlotCount();
                 ++candidate) {
                if (candidate == id || draft.header(candidate) == nullptr ||
                    draft.nodeRegion(candidate) != draft.nodeRegion(id)) {
                    continue;
                }
                other = candidate;
                break;
            }
            if (other != camel::runtime::kInvalidNodeRef &&
                draft.view().predecessors(other, camel::graph::EdgeKind::Order).empty()) {
                const camel::runtime::gc_node_ref_t orders[1] = {id};
                draft.setOrderInputs(other, orders);
            }
            return passResultFunction(session.commit());
        }
    }
    return passResultFunction(program);
}

namespace {

/// The static function a call's callee slot names, or nullptr. The walk is the one
/// `tryResolveStaticValue` makes for the same question (src/kernel/runtime/draft_inline.cpp): through the
/// GATE a `let`'s value gets and the COPY/CAST a rewrite leaves between a value and its user, to
/// the DATA node that stands for a constant of the static area. Only a callee this resolves is one
/// `std::cxx::devirtualize` can rewrite, which is what makes the retarget below a case about that
/// pass.
///
/// The draft is a template parameter rather than a named type: a signature that names the type is a
/// new direct connection to it, which the ledger of graph-store step 2 b counts
/// (test/plans/feat/runtime/graph_draft_ledger, baseline.json), and this pass needs a draft, not an
/// address of one.
template <typename Draft>
::Function *staticCalleeOf(const Draft &draft, camel::runtime::gc_node_ref_t ref) {
    using camel::runtime::gc_node_ref_t;
    using camel::runtime::GCNodeKind;
    using camel::runtime::kInvalidNodeRef;
    for (int hop = 0; hop < 8 && ref != kInvalidNodeRef; ++hop) {
        const auto *header = draft.header(ref);
        if (header == nullptr) {
            return nullptr;
        }
        if (header->kind == GCNodeKind::Gate) {
            const auto in = draft.normInputsOf(ref);
            if (in.empty()) {
                return nullptr;
            }
            ref = in.back();
            continue;
        }
        if (header->kind == GCNodeKind::Oper) {
            // A copy and a conversion are calls of :op/copy / :op/cast now, each with one
            // ordinary operand: the value they stand for.
            const auto payload = draft.payloadOf(ref);
            const std::string_view uri =
                payload.size() >= sizeof(camel::runtime::GCOperBody)
                    ? reinterpret_cast<const camel::runtime::GCOperBody *>(payload.data())->uri()
                    : std::string_view{};
            if (uri == camel::core::kCopyOperatorUri || uri == camel::core::kCastOperatorUri) {
                const auto in = draft.normInputsOf(ref);
                if (in.empty()) {
                    return nullptr;
                }
                ref = in.front();
                continue;
            }
        }
        if (header->kind != GCNodeKind::Data || header->dataIndex >= 0) {
            return nullptr;
        }
        // Only a value whose type says it is a function is one (the same test devirtualize makes
        // before it reads the slot: the static area holds every kind of constant).
        if (header->dataType == nullptr ||
            header->dataType->code() != camel::core::type::TypeCode::Function) {
            return nullptr;
        }
        const auto slots = draft.staticSlots();
        const auto index = static_cast<size_t>(-static_cast<int64_t>(header->dataIndex));
        if (index == 0 || index >= slots.size()) {
            return nullptr;
        }
        ::Function *function = camel::core::rtdata::fromSlot<::Function *>(slots[index]);
        return function != nullptr && function->graph() != nullptr ? function : nullptr;
    }
    return nullptr;
}

/// Whether calling `candidate` where `call` stands would be a call site that does not fit its
/// callee: a different number of ordinary arguments (`arity`), or the same number with an argument
/// no port takes. The judgement of "fits" is the repository's (`camel::runtime::typesCompatible`,
/// the relation the seal uses along an edge), so a case built with this pass asks about the same
/// relation the compiler asks about. The draft is a template parameter for the reason given above.
template <typename Draft>
bool givesMismatchedCall(
    const Draft &draft, camel::runtime::gc_node_ref_t call, const ::Function *candidate,
    bool arity) {
    const auto *target                    = candidate->graph();
    if (target == nullptr) {
        return false;
    }
    const auto args  = draft.normInputsOf(call);
    const auto ports = target->normPorts();
    if (arity) {
        return ports.size() != args.size();
    }
    if (ports.size() != args.size() || ports.empty()) {
        return false;
    }
    bool any = false;
    for (size_t i = 0; i < ports.size(); ++i) {
        const camel::runtime::GCNode *port = target->node(ports[i]);
        const auto *arg                    = draft.header(args[i]);
        if (port == nullptr || arg == nullptr) {
            return false;
        }
        if (!camel::runtime::typesCompatible(port->dataType(), arg->dataType)) {
            any = true;
        }
    }
    return any;
}

/// Points the first call through a static function at another static function of the same graph
/// whose signature the call site does not fit, and commits. Nothing else is touched: the arguments,
/// the result edge and the type the call hands on stay as they were, so the graph is a call site
/// that contradicts the type of the function it names.
const camel::runtime::Program *retargetFirstCall(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    bool arity) {
    using namespace camel::runtime;
    RuntimeGraphDraftSession session(context, program);
    for (auto *owner : session.collectReachableRuntimeGraphs()) {
        auto &transaction = session.edit(owner);
        auto &draft       = transaction.edit();
        // The static functions this graph holds, in node order: what a call of it may be pointed
        // at without adding anything to the graph.
        std::vector<std::pair<gc_node_ref_t, ::Function *>> functions;
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (::Function *function = staticCalleeOf(draft, id)) {
                functions.emplace_back(id, function);
            }
        }
        if (functions.size() < 2) {
            continue;
        }
        for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            const auto *header = draft.header(id);
            if (header == nullptr || header->kind != GCNodeKind::Call) {
                continue;
            }
            const auto withs = draft.withInputsOf(id);
            if (withs.empty() || staticCalleeOf(draft, withs.front()) == nullptr) {
                continue;
            }
            for (const auto &candidate : functions) {
                if (candidate.first == withs.front() ||
                    !givesMismatchedCall(draft, id, candidate.second, arity)) {
                    continue;
                }
                // The callee slot is the first `with` input (a CALL's inputs are the callee, then
                // its `with` arguments; a FUNC is the same list without the callee).
                draft.replaceInput(
                    DraftEdgeKind::Data,
                    id,
                    withs.front(),
                    candidate.first,
                    PortRole::Context);
                return session.commit();
            }
        }
    }
    return program;
}

} // namespace

const Function *RecalleeArityTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(retargetFirstCall(context_, program, /*arity=*/true));
}

const Function *RecalleeTypeTestPass::apply(const camel::runtime::Program *program, std::ostream &) {
    return passResultFunction(retargetFirstCall(context_, program, /*arity=*/false));
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(dropCallArgumentKernel, kDropCallArgumentPass, camel::execute::makePass<DropCallArgumentTestPass>());
CAMEL_PASS_KERNEL(leakBranchArmKernel, kLeakBranchArmPass, camel::execute::makePass<LeakBranchArmTestPass>());
CAMEL_PASS_KERNEL(shareBranchArmKernel, kShareBranchArmPass, camel::execute::makePass<ShareBranchArmTestPass>());
CAMEL_PASS_KERNEL(orderOnlyEffectKernel, kOrderOnlyEffectPass, camel::execute::makePass<OrderOnlyEffectTestPass>());
CAMEL_PASS_KERNEL(recalleeArityKernel, kRecalleeArityPass, camel::execute::makePass<RecalleeArityTestPass>());
CAMEL_PASS_KERNEL(recalleeTypeKernel, kRecalleeTypePass, camel::execute::makePass<RecalleeTypeTestPass>());
