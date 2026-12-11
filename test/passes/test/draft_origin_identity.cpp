// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness of a draft node's origin: two drafts number their nodes from zero, so the number a
 * node is known by inside its draft is the number a node of the next draft is known by too.
 *
 * `test::draft_origin_identity` builds two drafts at once, binds a different origin to node 0 of
 * each, and asks each node for its own. A record keyed by the number alone answers the second
 * binding to both questions and `distinct=1` becomes `distinct=0`: the two lines below stop matching,
 * so a reader who deletes the draft from the key sees this case turn red instead of a comment nobody
 * triggers.
 *
 * The address case comes next. A draft is destroyed, a later one lands on the same address with the
 * same node number and a different origin, and the handle left over the destroyed draft must name no
 * draft: the epoch in the handle is what refuses it (`include/camel/runtime/draft.h#isNamedBy`).
 *
 * Last is the record's size across four drafts that each die right after they are written: what a
 * draft leaves behind is nothing, so the size before and after the four is the same number.
 */

#include "camel/passes/test/draft_origin_identity.h"

#include "../../compile/src/gir/builder_support.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/operator_names.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph_txn.h"

#include <format>
#include <memory>
#include <ostream>
#include <vector>

using namespace camel::compile::gir;

namespace {

constexpr const char *kTag = "[DRAFT_ORIGIN] ";

void say(std::ostream &os, std::string_view line) { os << kTag << line << "\n"; }

/// The record of where an origin comes from, for a test that builds graphs of its own: a test
/// compiles nothing, so the record it needs is one it keeps itself.
camel::source::SourceContext &testSources() {
    static camel::source::SourceContext sources;
    return sources;
}

/// Two origins of this pass's own: nothing compiles them, they only have to differ.
constexpr camel::source::origin_id_t kAlpha = 900001;
constexpr camel::source::origin_id_t kBeta  = 900002;

camel::source::SemanticBundle bundleOf(camel::source::origin_id_t origin) {
    camel::source::SemanticBundle bundle;
    bundle.mainOrigin = origin;
    return bundle;
}

compile_graph_ptr_t makeDraft() {
    return std::make_shared<DraftGraphBuilder>(
        camel::runtime::GraphTransaction::open(
            static_cast<camel::runtime::GraphId>(1), camel::core::type::FunctionType::create()),
        testSources());
}

/// The origin a node reads back, or 0 when the record has none for it. One number either way, which
/// is what lets the line below be compared with the value that was bound.
unsigned long long originOf(node_handle_t node) {
    const auto origin = testSources().resolveGirNodeOrigin(node);
    return origin == camel::source::kInvalidOriginId ? 0ULL : static_cast<unsigned long long>(origin);
}

const void *addressOf(node_handle_t node) { return static_cast<const void *>(node.draft); }

} // namespace

const camel::runtime::Program *
DraftOriginIdentityTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // Two drafts, alive at once, each with its own node 0: the number is the same and the node is
    // not, which is the whole question.
    compile_graph_ptr_t draftA = makeDraft();
    compile_graph_ptr_t draftB = makeDraft();
    const node_handle_t nodeA = draftA->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    const node_handle_t nodeB = draftB->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    if (!nodeA || !nodeB) {
        say(os, "MISSING: a draft handed out no node.");
        return program;
    }
    testSources().bindGirNodeDraftDebug(nodeA, kAlpha, bundleOf(kAlpha));
    testSources().bindGirNodeDraftDebug(nodeB, kBeta, bundleOf(kBeta));
    const unsigned long long readA = originOf(nodeA);
    const unsigned long long readB = originOf(nodeB);
    say(
        os,
        std::format(
            "same_id={} a_origin={} b_origin={} distinct={}",
            nodeA.id == nodeB.id ? 1 : 0,
            readA,
            readB,
            (readA == kAlpha && readB == kBeta) ? 1 : 0));
    const bool twoDraftsKeptApart = readA == kAlpha && readB == kBeta;

    // The address: a draft goes, a later one lands where it was, and the handle left over the first
    // must still name nothing.
    const void *const addressA = addressOf(nodeA);
    const node_handle_t staleA = nodeA;
    draftA.reset();
    const unsigned long long staleOrigin = originOf(staleA);

    std::vector<compile_graph_ptr_t> kept;
    compile_graph_ptr_t landed;
    std::size_t attempt = 0;
    for (; attempt < 64; ++attempt) {
        compile_graph_ptr_t candidate = makeDraft();
        if (addressOf(candidate->view().ref(0)) == addressA ||
            static_cast<const void *>(&candidate->view()) == addressA) {
            landed = std::move(candidate);
            break;
        }
        kept.push_back(std::move(candidate));
    }
    if (!landed) {
        say(os, "MISSING: no later draft landed on the address the first one had.");
        return program;
    }
    const node_handle_t nodeLanded =
        landed->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    testSources().bindGirNodeDraftDebug(nodeLanded, kBeta, bundleOf(kBeta));
    const unsigned long long landedOrigin = originOf(nodeLanded);
    say(
        os,
        std::format(
            "address_reused=1 attempt={} same_id={} stale_origin={} landed_origin={} distinct={}",
            attempt,
            nodeLanded.id == staleA.id ? 1 : 0,
            staleOrigin,
            landedOrigin,
            (staleOrigin == 0 && landedOrigin == kBeta) ? 1 : 0));
    const bool addressReuseKeptApart = staleOrigin == 0 && landedOrigin == kBeta;

    // What the drafts left behind: four of them, each written and then gone.
    landed.reset();
    kept.clear();
    draftB.reset();
    const std::size_t before = testSources().girDraftNodeOriginCount();
    constexpr int kDrafts = 4;
    for (int i = 0; i < kDrafts; ++i) {
        compile_graph_ptr_t draft = makeDraft();
        const node_handle_t node = draft->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
        testSources().bindGirNodeDraftDebug(node, kAlpha, bundleOf(kAlpha));
    }
    const std::size_t after = testSources().girDraftNodeOriginCount();
    say(
        os,
        std::format(
            "drafts={} before={} after={} grew={}", kDrafts, before, after, after > before ? 1 : 0));
    const bool nothingLeftBehind = after == before;

    if (!twoDraftsKeptApart || !addressReuseKeptApart || !nothingLeftBehind) {
        say(os, "MISSING: the record answered with a draft that is not the node's, or kept one.");
        return program;
    }
    say(os, "ok");
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header declares, so
/// the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(
    draftOriginIdentityKernel,
    kDraftOriginIdentityTestPass,
    camel::execute::makePass<DraftOriginIdentityTestPass>());