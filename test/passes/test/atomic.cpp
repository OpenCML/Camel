// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The checks of `atomic.h`: the use-site rule of `exclusive` at the commit, and the lock manager.

#include "camel/passes/test/atomic.h"

#include "camel/core/mm.h"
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
};

/// Drafts an EACH node over an array of four integers whose one round reads the `exclusive`
/// resource `session`, inside an Atomic region of the body or directly in it, and commits it.
Refusal commitRound(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program, bool inAtomic) {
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
    const gc_node_ref_t each = draft.addEachNode(GCEachBody{.join = EachJoin::Collect, .unordered = 1}, arrayType);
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
    try {
        (void)session.commitChecked();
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

void exclusiveRule(
    const std::shared_ptr<camel::core::context::Context> &context,
    const camel::runtime::Program *program, std::ostream &os) {
    auto &table = camel::core::OperatorTable::instance();
    table.set(kExclusiveRead, {.stateOnly = true});
    table.declareResources(
        kExclusiveRead,
        sem::ResourceSpec{
            .accesses = {sem::ambientAccess(
                "session", sem::AccessMode::Read, sem::ResourceModifiers{.exclusive = true})}});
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
AtomicTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "ATOMIC skip=no-program\n";
        return program;
    }
    lockManager(os);
    exclusiveRule(context_, program, os);
    return program;
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

const PassKernel atomicKernel(kAtomicTestPass, makePass<AtomicTestPass>());

} // namespace
