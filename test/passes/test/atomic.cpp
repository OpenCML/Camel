// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The checks of `atomic.h`: the two use-site rules of `do atomic` at the commit -- an `exclusive`
// resource in an each-family body has to be in a block, and a block has to be in such a body -- and
// the lock manager.

#include "camel/passes/test/atomic.h"

#include "camel/core/mm.h"
#include "camel/core/error/diagnostics/base.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/execute/atomic_locks.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/atomic_region.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/resources.h"

#include <atomic>
#include <exception>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace camel::runtime;
namespace sem = camel::core::sem;

constexpr const char *kExclusiveRead = "semtest:exclusive_read";

struct Refusal {
    bool refused = false;
    std::string code;
    std::string text;
    /// The place rule's reading of the graph the commit produced, when it published one (a refused
    /// commit publishes nothing): the Atomic region the rule names, when that region stands outside
    /// the body of an each-family node. Read while the session still holds the program; a reading
    /// kept here survives the draft.
    std::optional<CommitViolation> placement;
};

/// Drafts an EACH node over an array of four integers whose one round reads the `exclusive`
/// resource `session`, inside an Atomic region of the body or directly in it, and commits it.
Refusal commitRound(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program, bool inAtomic, bool letTheRefusalEscape = false) {
    auto *const elementType = camel::core::type::Type::Int32();
    auto *const indexType   = camel::core::type::Type::Int64();
    auto *const arrayType   = camel::core::type::ArrayType::create(elementType);
    RuntimeGraphDraftSession session(context, program);
    auto &draft = session.edit(program->root()).edit();

    ::Array *spaceValue = ::Array::create(camel::core::mm::autoSpace(), arrayType, 4);
    for (int32_t i = 0; i < 4; ++i) {
        spaceValue->set<int32_t>(static_cast<size_t>(i), i + 1, arrayType);
    }
    const gc_node_ref_t space =
        draft.materializeStaticValue(camel::core::rtdata::toSlot(spaceValue), arrayType);
    draft.setInsertRegion(0);
    const gc_node_ref_t each = draft.addEachNode(GCEachBody{.join = EachJoin::Collect}, arrayType);
    draft.setNormInputs(each, std::span<const gc_node_ref_t>(&space, 1));
    const uint32_t body = draft.addRegion(GCRegionKind::EachBody, 0, each);
    draft.setInsertRegion(body);
    const gc_node_ref_t elementPort =
        draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
    const gc_node_ref_t indexPort =
        draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
    draft.setNodeRegion(elementPort, body);
    draft.setNodeRegion(indexPort, body);
    const gc_node_ref_t ports[] = {elementPort, indexPort};
    draft.setRegionPorts(body, std::span<const gc_node_ref_t>(ports, 2));
    if (inAtomic) {
        const uint32_t atomic = draft.addRegion(GCRegionKind::Atomic, body);
        draft.setInsertRegion(atomic);
        const AtomicLock session[] = {{.name = "session", .ambient = true}};
        setAtomicLocks(draft, atomic, session);
    }
    const gc_node_ref_t round = draft.addOperNode(elementType, nullptr, kExclusiveRead);
    draft.setRegionResult(body, round);
    draft.setInsertRegion(0);
    const gc_node_ref_t roundPort =
        draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
    const gc_node_ref_t with[] = {round, roundPort};
    draft.setWithInputs(each, std::span<const gc_node_ref_t>(with, 2));
    const gc_node_ref_t shown =
        draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
    draft.setNodeRegion(shown, 0);
    draft.setNormInputs(shown, std::span<const gc_node_ref_t>(&each, 1));
    const gc_node_ref_t exit = draft.exitNode();
    if (exit != kInvalidNodeRef) {
        // The print waits for the `each`, and the exit waits for the print. The edge is an order
        // one: the control kind this was written as is gone (docs/design/effects/edges.cn.md 1: a
        // graph's edges are data, sync and order), and an order edge is what orders without making
        // the predecessor used.
        draft.appendOrderDependency(exit, shown);
    }
    Refusal result;
    if (letTheRefusalEscape) {
        // The refusal leaves this pass as the exception the commit raises (`GraphCommitRefused`)
        // instead of being answered here: the pass runner records the diagnostic a refused commit
        // is, at the node and the edit the commit named (src/kernel/execute/pass.cpp). Nothing is
        // printed first -- the reading is the diagnostic.
        (void)session.commitChecked();
        return result;
    }
    try {
        (void)session.commitChecked();
        // The graph the commit produced is the one every later pass and back end sees, so the place
        // rule is read on it; a refused commit published nothing, and the catch leaves this empty.
        result.placement = atomicPlacementViolation(*session.program()->root());
    } catch (const std::exception &error) {
        result.refused = true;
        result.text    = error.what();
        if (const auto errors = context->rtmDiags()->errors(); !errors.empty()) {
            const camel::core::error::Diagnostic &last = *errors.back();
            result.code = camel::core::error::Diagnostic::hex8(last.diagCode());
            if (!last.message.empty()) {
                result.text = last.message;
            }
        }
    }
    return result;
}

/// What the operator the drafted round reads costs: an `exclusive` ambient read, which is what the
/// place rule is about. The declaration is the one the registry would make, and a pass that drafts the
/// round has to state it the same way -- a draft whose operator declares nothing has no effect for a
/// check to refuse.
void declareExclusiveRead() {
    auto &table = camel::core::OperatorTable::instance();
    table.set(kExclusiveRead, {.stateOnly = true});
    table.declareResources(
        kExclusiveRead,
        sem::ResourceSpec{
            .accesses = {sem::ambientAccess(
                "session", sem::AccessMode::Read, sem::ResourceModifiers{.exclusive = true})}});
}

void exclusiveRule(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program, std::ostream &os) {
    declareExclusiveRead();
    const Refusal outside = commitRound(context, program, false);
    os << "ATOMIC_RULE outside refused=" << (outside.refused ? "yes" : "no")
       << " code=" << outside.code << " text=" << outside.text << "\n";
    const Refusal inside = commitRound(context, program, true);
    os << "ATOMIC_RULE inside accepted=" << (inside.refused ? "no" : "yes");
    if (inside.refused) {
        os << " code=" << inside.code << " text=" << inside.text;
    }
    os << "\n";
}

/// Drafts the shortest graph that is otherwise right and holds an Atomic region somewhere it may not
/// be: an `exclusive` read and the print of its value inside an Atomic region of the graph's own
/// body. The region is the same shape as the one the accepted control has (`commitRound`, in the
/// EACH body), with the same lock; its place is the only difference, and the commit has to refuse
/// it for that.
Refusal commitAtomicOutside(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program) {
    auto *const elementType = camel::core::type::Type::Int32();
    RuntimeGraphDraftSession session(context, program);
    auto &draft = session.edit(program->root()).edit();
    draft.setInsertRegion(0);
    const uint32_t atomic = draft.addRegion(GCRegionKind::Atomic, 0);
    draft.setInsertRegion(atomic);
    const AtomicLock sessionLock[] = {{.name = "session", .ambient = true}};
    setAtomicLocks(draft, atomic, sessionLock);
    const gc_node_ref_t round = draft.addOperNode(elementType, nullptr, kExclusiveRead);
    const gc_node_ref_t shown =
        draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
    draft.setNormInputs(shown, std::span<const gc_node_ref_t>(&round, 1));
    const gc_node_ref_t exit = draft.exitNode();
    if (exit != kInvalidNodeRef) {
        draft.appendOrderDependency(exit, shown);
    }
    Refusal result;
    try {
        (void)session.commitChecked();
        // The graph the commit produced is the one every later pass and back end sees, so the place
        // rule is read on it; a refused commit published nothing, and the catch leaves this empty.
        result.placement = atomicPlacementViolation(*session.program()->root());
    } catch (const std::exception &error) {
        result.refused = true;
        result.text    = error.what();
        if (const auto errors = context->rtmDiags()->errors(); !errors.empty()) {
            const camel::core::error::Diagnostic &last = *errors.back();
            result.code = camel::core::error::Diagnostic::hex8(last.diagCode());
            if (!last.message.empty()) {
                result.text = last.message;
            }
        }
    }
    return result;
}

/// The name the catalogue gives the diagnostic a refused commit is reported as, for a print a plan
/// pins. It is the name and not the number the enum holds: `hex8` of `commitViolationDiag` prints the
/// section-relative value (`00000229`), which is not the code a report carries (`0x04000229`).
std::string placementDiagName(const CommitViolation &violation) {
    // `DiagInfo::name` is the name inside its section; the report prints the two together
    // (`RuntimeDiag::<name>`), so the print qualifies it the way a diagnostic's own name is.
    const auto type = camel::core::error::DiagType::RuntimeDiag;
    return camel::core::error::to_string(type) + "::" +
           camel::core::error::getDiagInfo(type, static_cast<uint32_t>(commitViolationDiag(violation)))
               .name;
}

/// One reading of the place rule: whether the graph names an Atomic region outside the body of an
/// each-family node, and when it does, the check that names it and the diagnostic that reading is
/// reported as -- so a plan pins the reading's identity, not only its wording.
void placementReading(std::ostream &os, const char *where, const Refusal &committed) {
    const std::optional<CommitViolation> &placed = committed.placement;
    os << "ATOMIC_PLACEMENT " << where << " reports=" << (placed ? 1 : 0);
    if (placed) {
        os << " check=" << commitCheckName(placed->check) << " diag=" << placementDiagName(*placed)
           << " text=" << placed->text;
    }
    os << "\n";
}

/// The place of an Atomic region: the reading first, on the graph the program already is -- the
/// front end makes an Atomic region only from `each ... do atomic`, so a program's own graph is
/// where the rule is seen saying nothing -- and then on the two graphs two commits produce from
/// drafts that differ in the place alone.
void placementRule(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program, std::ostream &os) {
    const std::optional<CommitViolation> placed = atomicPlacementViolation(*program->root());
    os << "ATOMIC_PLACEMENT program reports=" << (placed ? 1 : 0);
    if (placed) {
        os << " text=" << placed->text;
    }
    os << "\n";
    const Refusal outside = commitAtomicOutside(context, program);
    placementReading(os, "outside", outside);
    const Refusal inside = commitRound(context, program, true);
    placementReading(os, "inside", inside);
}

void lockManager(std::ostream &os) {
    using namespace camel::execute;
    int first = 0, second = 0;
    // The two handles are the two objects `first` and `second`: the lock of node 1 is the first, the
    // lock of node 2 the second, however the block wrote them.
    const auto identity = [&](gc_node_ref_t node) -> const void * {
        return node == 1 ? static_cast<const void *>(&first) : static_cast<const void *>(&second);
    };
    const std::vector<AtomicLock> forward{
        {.name = "a", .value = 1}, {.name = "b", .value = 2}, {.name = "console", .ambient = true}};
    const std::vector<AtomicLock> backward{
        {.name = "console", .ambient = true}, {.name = "b", .value = 2}, {.name = "a", .value = 1}};
    const auto one = atomicLockTargets(forward, identity);
    const auto two = atomicLockTargets(backward, identity);
    std::string order;
    for (const LockTarget &target : one) {
        order += (order.empty() ? "" : ",") + (target.ambient ? target.name : std::string("handle"));
    }
    os << "ATOMIC_LOCKS order=" << order
       << " same_for_both_written_orders=" << (one == two ? "yes" : "no");

    // Blocks from several threads that lock the same resources, written in different orders: the
    // counters they keep inside the block are exact and nothing deadlocks.
    constexpr int kThreads = 8, kRounds = 2000;
    long long counted = 0, other = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            const auto targets = atomicLockTargets(t % 2 == 0 ? forward : backward, identity);
            for (int i = 0; i < kRounds; ++i) {
                AtomicGuard guard(targets);
                ++counted;
                other += 2;
            }
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }
    const bool exact = counted == kThreads * kRounds && other == 2LL * kThreads * kRounds;
    os << " exact=" << (exact ? "yes" : "no");

    // A block that faults gives its resources back: another thread takes them afterwards.
    try {
        AtomicGuard guard(one);
        throw std::runtime_error("fault inside the block");
    } catch (const std::runtime_error &) {
    }
    std::atomic<bool> got{false};
    std::thread later([&] {
        AtomicGuard guard(one);
        got = true;
    });
    later.join();
    os << " released_on_fault=" << (got.load() ? "yes" : "no");

    // A block under another is refused rather than taken in a second step.
    bool refused = false;
    {
        AtomicGuard outer(one);
        try {
            AtomicGuard inner(one);
        } catch (const std::logic_error &) {
            refused = true;
        }
    }
    os << " nested=" << (refused ? "refused" : "taken") << "\n";
}

} // namespace

const camel::runtime::Program *
AtomicRefusalPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "ATOMIC_REFUSAL skip=no-program\n";
        return program;
    }
    // The operator the round reads is declared where the reading is written, and the refusal is the
    // pass's end: it is not answered here, so the diagnostic a refused commit is gets recorded by
    // the pass runner and rendered with the position the commit named. A pass that caught it would
    // read the refusal as a value and nothing would be recorded.
    declareExclusiveRead();
    (void)commitRound(context_, program, /*inAtomic=*/false, /*letTheRefusalEscape=*/true);
    return program;
}

const camel::runtime::Program *
DeclaredEffectPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "DECLARED_EFFECT skip=no-program\n";
        return program;
    }
    // The commit is asked the declaration's question: the body the program already has is published
    // under a concrete type that names nothing, so what the body reaches is beyond it. The
    // declaration adds its own question on top of the edit's (resources.cpp, `asksDeclaration`), so a
    // commit that edited nothing still answers it -- and it is not answered here: it leaves the pass
    // as the exception the commit raises, which is what the runner records.
    RuntimeGraphDraftSession session(context_, program);
    (void)session.edit(program->root());
    camel::core::sem::ResourceSignature declared;
    declared.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
    const camel::core::type::FunctionType *declaration =
        program->root()->funcType()->withResources(declared);
    (void)session.commit(/*detached=*/true, declaration, /*declarationStated=*/true);
    return program;
}

const camel::runtime::Program *
AtomicTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "ATOMIC skip=no-program\n";
        return program;
    }
    lockManager(os);
    exclusiveRule(context_, program, os);
    placementRule(context_, program, os);
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;


} // namespace


// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(atomicKernel, kAtomicTestPass, camel::execute::makePass<AtomicTestPass>());
CAMEL_PASS_KERNEL(
    atomicRefusalKernel, kAtomicRefusalPass, camel::execute::makePass<AtomicRefusalPass>());
CAMEL_PASS_KERNEL(
    declaredEffectKernel, kDeclaredEffectPass, camel::execute::makePass<DeclaredEffectPass>());
