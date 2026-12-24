// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness of the draft's identity: a node handle outlives the builder that made it, the address
 * is handed to a later builder, and the handle is asked who it belongs to.
 *
 * A `DraftNodeRef` names its draft by the address *and* the epoch the draft was made with
 * (`include/camel/runtime/draft.h#isNamedBy`), because the address alone stops naming anything the
 * moment the allocator hands it to the next draft. Without the epoch the answer here is the wrong
 * graph and nothing says so: the pass prints the two answers side by side, so a reader who deletes
 * the epoch sees this case turn red instead of a comment nobody triggers.
 *
 * The control comes first. A node of the graph that holds the address must still resolve to that
 * graph; a refusal that also refuses the right handle would be a worse defect than the one guarded.
 */

#include "camel/passes/test/draft_node_owner.h"

#include "../../compile/src/gir/builder_support.h"

#include "camel/core/source/manager.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/graph_txn.h"

#include <format>
#include <memory>
#include <string_view>
#include <vector>
#include "camel/core/operator_names.h"

using namespace camel::compile::gir;

namespace {

/// The record of where an origin comes from, for a test that builds graphs of its own: a test
/// compiles nothing, so the record it needs is one it keeps itself.
camel::source::SourceContext &testSources() {
    static camel::source::SourceContext sources;
    return sources;
}


/// The reading of one step. It is the pass's output, so the plan can assert it: a line a person can
/// read in the log is worth more than a boolean nobody prints.
void say(std::ostream &os, std::string_view line) { os << "[DRAFT_NODE_OWNER] " << line << "\n"; }

} // namespace

const Function *DraftNodeOwnerTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // A registry of its own, with this thread's lookups pointed at it, as a context's builder
    // would point them at the context's: the test builds graphs by hand and has no Context to
    // take one from, but every builder it makes registers in this same table.
    DraftOwners owners;
    DraftOwnersScope activeOwners(owners);
    const auto make = [&owners]() {
        return std::make_shared<DraftGraphBuilder>(camel::runtime::GraphTransaction::open(
            static_cast<camel::runtime::GraphId>(1), camel::core::type::FunctionType::create()), testSources(), owners);
    };

    // A builder, and a handle taken out of it: node 0 of its draft, a Copy.
    compile_graph_ptr_t builderA = make();
    const node_handle_t stale     = builderA->addOperNode(camel::core::type::Type::Float32(), camel::core::kCopyOperatorUri);
    const void *staleDraft        = static_cast<const void *>(stale.draft);
    const int kindWhenMade        = static_cast<int>(nodeKindOf(stale));
    // The builder goes: nothing owns that address any more, and the handle is all that is left.
    builderA.reset();

    // The first question, asked while the address belongs to no draft at all: it has no owner, and
    // the answer must not be obtained by reading what is left at the address. The two states of the
    // code are compared on this line, and on the `[from_ref_probe]` line the old one prints.
    const bool releasedHasOwner = DraftGraphBuilder::fromRef(stale, owners) != nullptr;
    say(os, std::format("released_owner={}", releasedHasOwner ? "live" : "none"));

    // The question a table of handles is asked before it is walked, asked while the address belongs
    // to no draft at all. It answered `1` here before the answer was taken from the registration: the released
    // draft's epoch was still in the bytes the handle names, so the comparison passed on memory
    // nobody owned. `nodeDraftOf` and the semantic analyzer's `isNamedBy` were the same read; they
    // now refuse on the same question, and this line is what can be asked of them without aborting.
    say(os, std::format("current_of_released={}", nodeIsCurrent(stale) ? 1 : 0));

    // Something that lands on the address. Node 0 of the new draft is a Gate, not a Copy, so a
    // handle read through the new draft is visibly the wrong node rather than a matching one.
    std::vector<compile_graph_ptr_t> alive;
    DraftGraphBuilder *builderB = nullptr;
    node_handle_t liveB;
    std::size_t attempt = 0;
    for (std::size_t i = 0; i < 64 && builderB == nullptr; ++i) {
        compile_graph_ptr_t candidate = make();
        const node_handle_t candidateNode =
            candidate->addGateNode(camel::core::type::Type::Float32());
        alive.push_back(candidate);
        if (static_cast<const void *>(&candidate->view()) == staleDraft) {
            builderB = candidate.get();
            liveB    = candidateNode;
            attempt  = i + 1;
        }
    }
    if (builderB == nullptr) {
        // Not a silent pass: the case this pass exists for did not happen, and a witness that
        // cannot set up its case must say so instead of reporting nothing wrong.
        say(os, "MISSING the allocator never handed the address to a later draft");
        return passResultFunction(program);
    }

    // The control: a node of the graph that holds the address resolves to that graph.
    const bool liveOwned = DraftGraphBuilder::fromRef(liveB, owners) == builderB;
    say(os, std::format("live_owner={}", liveOwned ? "yes" : "no"));

    // The case: the same address, a different draft. `same_address=1` is the point of the whole
    // line -- the address alone answers "this graph", and the epoch is the only thing that says no.
    const bool sameAddress = stale.draft == &builderB->view();
    say(os, std::format("reused=1 attempt={} same_address={}", attempt, sameAddress ? 1 : 0));

    const bool staleIsNamed    = builderB->view().isNamedBy(stale);
    const bool staleHasOwner   = DraftGraphBuilder::fromRef(stale, owners) != nullptr;
    const int kindAtTheAddress = static_cast<int>(nodeKindOf(liveB));
    // The kinds are numbers that move with the enum (`GCNodeKind`): the copy kind this case was
    // written with is deleted, and a copy is a call of `:op/copy` now, so the number the node was
    // made with is not the one the table used to give it. What the case needs is not two numbers
    // but one fact: the kind the stale handle was made with is not the kind at the address now, so
    // a read through the stale handle would misname the node even if the epoch check were gone.
    const bool kindChanged = kindWhenMade != kindAtTheAddress;
    say(
        os,
        std::format(
            "kind_when_made={} kind_at_the_address_now={} kind_changed={}",
            kindWhenMade,
            kindAtTheAddress,
            kindChanged ? 1 : 0));
    say(
        os,
        std::format(
            "stale_is_named={} stale_owner={}",
            staleIsNamed ? 1 : 0,
            staleHasOwner ? "live" : "none"));
    if (!liveOwned || staleIsNamed || staleHasOwner || !sameAddress || !kindChanged) {
        say(os, "MISSING the stale handle resolved to the draft that holds its address");
        return passResultFunction(program);
    }
    // The refusal, in the words the guard would use: a handle names the draft it was made in, by
    // the epoch, and the address it was made at now holds a draft of another epoch.
    say(
        os,
        std::format(
            "Refused: handle made in epoch {} at {}, and the address now holds epoch {}",
            stale.epoch,
            staleDraft,
            builderB->view().epoch()));
    say(os, "ok");
    return passResultFunction(program);
}

namespace {




using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(draftNodeOwnerKernel, kDraftNodeOwnerTestPass, camel::execute::makePass<DraftNodeOwnerTestPass>());
