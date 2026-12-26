// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness of a draft node's origin: two drafts number their nodes from zero, so the number a
 * node is known by inside its draft is the number a node of the next draft is known by too.
 *
 * `test::draft_origin_identity` builds two drafts at once, binds a different origin to node 0 of
 * each, and asks each node for its own. The binding is the draft's, so the second draft cannot
 * answer for the first: a record the two shared answers the second binding to both questions and
 * `distinct=1` becomes `distinct=0`, so a reader who gives the record a holder both drafts share
 * sees this case turn red instead of a comment nobody triggers.
 *
 * The address case comes next. A draft is destroyed, a later one is built at the same address in
 * storage the test itself holds -- with the same node number and a different origin -- and the
 * handle left over the destroyed draft must name no draft: the epoch in the handle is what refuses
 * it (`include/camel/runtime/node_ref.h`), so there is no record left to ask. The test owns that
 * storage, so the second draft stands where the first one did by construction and not because an
 * allocator happened to hand the block back.
 *
 * Last is the number the drafts do not share. Four drafts each write a binding and die, and the
 * draft that comes after them reads nothing for its own node 0 and holds nothing of its own -- while
 * a draft that wrote one reads it back. A record that outlived the drafts would answer here.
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

#include <cstddef>
#include <format>
#include <memory>
#include <new>
#include <ostream>

using namespace camel::compile::gir;

namespace {

constexpr const char *kTag = "[DRAFT_ORIGIN] ";

void say(std::ostream &os, std::string_view line) { os << kTag << line << "\n"; }

/// The source context a draft is made with, for a test that builds graphs of its own: a test
/// compiles nothing, so the context it needs is one it keeps itself.
camel::source::SourceContext &testSources() {
    static camel::source::SourceContext sources;
    return sources;
}

/// Three origins of this pass's own: nothing compiles them, they only have to differ.
constexpr camel::source::origin_id_t kAlpha = 900001;
constexpr camel::source::origin_id_t kBeta  = 900002;
constexpr camel::source::origin_id_t kGamma = 900003;

compile_graph_ptr_t makeDraft(DraftOwners &owners) {
    return std::make_shared<DraftGraphBuilder>(
        camel::runtime::GraphTransaction::open(
            static_cast<camel::runtime::GraphId>(1), camel::core::type::FunctionType::create()),
        testSources(), owners);
}

/// The storage one draft is built in, for the case whose subject is the draft's address. The test
/// owns the bytes, so a later draft built here stands exactly where the first one did.
struct DraftStorage {
    alignas(camel::runtime::GraphDraft) std::byte bytes[sizeof(camel::runtime::GraphDraft)];

    camel::runtime::GraphDraft *draft() {
        return std::launder(reinterpret_cast<camel::runtime::GraphDraft *>(bytes));
    }
};

/// The draft `GraphTransaction::open` would build, placed in storage the test holds: the same three
/// settings `open` gives a new draft, with a transaction that borrows the draft rather than owning
/// it. The caller destroys the draft once the builder (and the transaction with it) is gone.
compile_graph_ptr_t makeDraftAt(DraftOwners &owners, DraftStorage &storage) {
    camel::runtime::GraphDraft *draft = new (storage.bytes) camel::runtime::GraphDraft();
    draft->setFuncType(camel::core::type::FunctionType::create());
    draft->setId(static_cast<camel::runtime::GraphId>(1));
    draft->holdStaticSlotCounts(true);
    return std::make_shared<DraftGraphBuilder>(
        camel::runtime::GraphTransaction::borrow(*draft), testSources(), owners);
}

/// The origin a node reads back, or 0 when the draft that holds it bound none. One number either
/// way, which is what lets the lines below be compared with the value that was bound.
unsigned long long originOf(node_handle_t node) {
    const auto origin = boundNodeOrigin(node);
    return origin == camel::source::kInvalidOriginId ? 0ULL : static_cast<unsigned long long>(origin);
}

/// Writes the binding the way a pass does: onto the draft that holds the node.
void bindOrigin(node_handle_t node, camel::source::origin_id_t origin) {
    nodeDraftOf(node)->setBoundNodeOrigin(node.id, origin);
}

const void *addressOf(node_handle_t node) { return static_cast<const void *>(node.draft); }

} // namespace

const Function *DraftOriginIdentityTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // The test builds drafts of its own, so it keeps the registry they register in and points this
    // thread's lookups at it, as a context's builder would.
    DraftOwners owners;
    DraftOwnersScope activeOwners(owners);
    // Two drafts, alive at once, each with its own node 0: the number is the same and the node is
    // not, which is the whole question.
    DraftStorage draftAStorage;
    compile_graph_ptr_t draftA = makeDraftAt(owners, draftAStorage);
    compile_graph_ptr_t draftB = makeDraft(owners);
    const node_handle_t nodeA = draftA->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    const node_handle_t nodeB = draftB->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    if (!nodeA || !nodeB) {
        say(os, "MISSING: a draft handed out no node.");
        return passResultFunction(program);
    }
    bindOrigin(nodeA, kAlpha);
    bindOrigin(nodeB, kBeta);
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

    // The address: a draft goes, a later one is built where it stood (the test holds that storage)
    // and binds a different origin to the same node number; the handle left over the first must
    // still name nothing even after the later one has taken its address and its number.
    const void *const addressA = addressOf(nodeA);
    const node_handle_t staleA = nodeA;
    draftA.reset();
    draftAStorage.draft()->~GraphDraft();

    compile_graph_ptr_t landed = makeDraftAt(owners, draftAStorage);
    const node_handle_t nodeLanded =
        landed->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    if (addressOf(nodeLanded) != addressA) {
        say(os, "MISSING: the later draft is not where the first one stood.");
        return passResultFunction(program);
    }
    bindOrigin(nodeLanded, kBeta);
    // Read after the later draft has taken the address: the handle is refused by its epoch, not by
    // the address standing empty.
    const unsigned long long staleOrigin = originOf(staleA);
    const unsigned long long landedOrigin = originOf(nodeLanded);
    say(
        os,
        std::format(
            "address_reused=1 same_id={} stale_origin={} landed_origin={} distinct={}",
            nodeLanded.id == staleA.id ? 1 : 0,
            staleOrigin,
            landedOrigin,
            (staleOrigin == 0 && landedOrigin == kBeta) ? 1 : 0));
    const bool addressReuseKeptApart = staleOrigin == 0 && landedOrigin == kBeta;

    // The number the drafts do not share: a draft that wrote a binding reads it back while it is
    // alive, and the draft that comes after four written-and-gone ones reads nothing for its own
    // node 0 and holds nothing of its own.
    landed.reset();
    draftAStorage.draft()->~GraphDraft();
    draftB.reset();

    compile_graph_ptr_t writer = makeDraft(owners);
    const node_handle_t writerNode =
        writer->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    bindOrigin(writerNode, kGamma);
    const unsigned long long heldOrigin = originOf(writerNode);
    writer.reset();

    constexpr int kDrafts = 4;
    for (int i = 0; i < kDrafts; ++i) {
        compile_graph_ptr_t draft = makeDraft(owners);
        const node_handle_t node =
            draft->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
        bindOrigin(node, kAlpha);
    }
    compile_graph_ptr_t later = makeDraft(owners);
    const node_handle_t laterNode =
        later->addOperNode(camel::core::type::Type::Float32(), camel::core::compilerNamedOperator("copy"));
    const unsigned long long laterOrigin = originOf(laterNode);
    const std::size_t laterHeld          = nodeDraftOf(laterNode)->boundNodeOriginCount();
    say(
        os,
        std::format(
            "drafts={} held={} later_origin={} later_held={} distinct={}",
            kDrafts,
            heldOrigin == kGamma ? 1 : 0,
            laterOrigin,
            laterHeld,
            (heldOrigin == kGamma && laterOrigin == 0 && laterHeld == 0) ? 1 : 0));
    const bool nothingHandedOn = heldOrigin == kGamma && laterOrigin == 0 && laterHeld == 0;

    if (!twoDraftsKeptApart || !addressReuseKeptApart || !nothingHandedOn) {
        say(os, "MISSING: a node read an origin that is not its own draft's, or a draft read one written before it.");
        return passResultFunction(program);
    }
    say(os, "ok");
    return passResultFunction(program);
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