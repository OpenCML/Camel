// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Fusion group registry and the view a module's group kernel reads (see
 * camel/execute/fusion_group.h). The core keeps the attribute keys opaque: it stores what a
 * module registered and asks the module's kernel; it never interprets a key or a value.
 */

#include "camel/execute/fusion_group.h"

#include "camel/core/rtdata/base.h"
#include "camel/graph/graph_view.h"
#include "camel/profile/profile.h"
#include "camel/runtime/effect_liveness.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <mutex>
#include <shared_mutex>

namespace camel::execute {

namespace attr = camel::core::attr;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCOperBody;

namespace {

struct Registration {
    attr::AttrKey key = attr::kNoKey;
    std::string name;
    FusionGroupKernel kernel = nullptr;
};

struct Registry {
    std::shared_mutex mutex;
    // A deque: a registered name is handed out as a view (`FusionGroupRef::name`) that a back end
    // reads while the group runs, so a module that registers after it must not move it. The names
    // of the attribute keys are kept the same way (src/kernel/core/node_attrs.cpp).
    std::deque<Registration> entries;
};

Registry &registry() {
    static Registry instance;
    return instance;
}

bool among(std::span<const gc_node_ref_t> members, gc_node_ref_t node) {
    return std::find(members.begin(), members.end(), node) != members.end();
}

} // namespace

slot_t FusionGroupView::valueOf(gc_node_ref_t node) const {
    if (node >= plan_->dataIndexByRef.size()) {
        return NullSlot;
    }
    const camel::runtime::gc_data_idx_t index = plan_->dataIndexByRef[node];
    return index == 0 ? NullSlot : frame_->get<slot_t>(index);
}

void FusionGroupView::setValueOf(gc_node_ref_t node, slot_t value) const {
    if (node >= plan_->dataIndexByRef.size()) {
        return;
    }
    const camel::runtime::gc_data_idx_t index = plan_->dataIndexByRef[node];
    if (index != 0) {
        frame_->set(index, value);
    }
}

camel::core::OperId FusionGroupView::operOf(gc_node_ref_t node) const {
    const auto *record = graph_->node(node);
    if (record == nullptr || record->kind != camel::runtime::GCNodeKind::Oper) {
        return camel::core::kNoOper;
    }
    return graph_->nodeBodyAs<GCOperBody>(node)->oper;
}

bool FusionGroupView::isPrivateTo(gc_node_ref_t node, std::span<const gc_node_ref_t> members) const {
    if (node == graph_->outputNodeRef() || node == graph_->returnNodeRef() ||
        node == graph_->exitNodeRef()) {
        return false;
    }
    for (gc_node_ref_t user : graph_->view().users(node, camel::graph::PortGroup::Normal)) {
        if (!among(members, user)) {
            return false;
        }
    }
    // What is left is the question of what observes the node from outside the group. Two of the
    // three ways are 3.1's own and are answered by the one function that answers them
    // (camel/runtime/effect_liveness.h, `effectStandingOf`); the third -- something outside waits on
    // this node -- is not a credential and is not in that answer, so it is read here and named as
    // the extra it is. A node any of the three reaches must stay where it is: a fusion group runs as
    // one piece, so taking it in would move the observation with it.
    camel::runtime::EffectLivenessFacts facts;
    facts.hasDataUser = !graph_->view().users(node, camel::graph::PortGroup::Context).empty();
    facts.isSyncStatement =
        !graph_->view().predecessors(node, camel::graph::EdgeKind::Sync).empty();
    if (!facts.isSyncStatement) {
        facts.isSyncStatement =
            !graph_->view().successors(node, camel::graph::EdgeKind::Sync).empty();
    }
    const bool isWaitedOn = !graph_->waitUsersOf(node).empty();
    return camel::runtime::effectStandingOf(facts) == camel::runtime::EffectStanding::HasNoCredential &&
           !isWaitedOn;
}

void registerFusionGroup(attr::AttrKey key, std::string_view name, FusionGroupKernel kernel) {
    if (key == attr::kNoKey || name.empty() || kernel == nullptr) {
        return;
    }
    Registry &r = registry();
    std::unique_lock lock(r.mutex);
    for (Registration &entry : r.entries) {
        if (entry.key == key && entry.name == name) {
            entry.kernel = kernel;
            return;
        }
    }
    r.entries.push_back(Registration{key, std::string(name), kernel});
}

FusionGroupAction runFusionGroup(
    const camel::runtime::GCGraph &graph, camel::core::context::Frame &frame,
    const camel::runtime::ExecPlan &plan, gc_node_ref_t node,
    std::span<const gc_node_ref_t> deferred, std::vector<gc_node_ref_t> &members,
    FusionGroupRef &group) {
    const attr::AttrSetId attrs = graph.nodeAttrs(node);
    if (attrs == attr::kNoAttrs) {
        return FusionGroupAction::None;
    }
    // The registration itself, not a copy of it: `group.name` is a view of the registered name and
    // the back end reads it after this returns (a debugger's report, nodevm.cpp), so its bytes must
    // outlive the call. An entry's address is its own for the life of the process (see Registry),
    // and the kernel is taken here, under the lock, as it was before.
    const Registration *match = nullptr;
    FusionGroupKernel kernel  = nullptr;
    {
        Registry &r = registry();
        std::shared_lock lock(r.mutex);
        for (const Registration &entry : r.entries) {
            const attr::AttrValueId value = attr::valueOf(attrs, entry.key);
            if (value == attr::kNoValue) {
                continue;
            }
            if (attr::value(value).text != entry.name) {
                continue;
            }
            match  = &entry;
            kernel = entry.kernel;
            break;
        }
    }
    if (kernel == nullptr) {
        return FusionGroupAction::None;
    }
    // The key and the value stay available to the kernel without another lookup: the value is
    // the one the node carries under the key.
    const attr::AttrValueId value = attr::valueOf(attrs, match->key);
    const FusionGroupView view(graph, frame, plan, match->key, value);
    members.clear();
    group = FusionGroupRef{match->key, match->name, camel::runtime::kInvalidNodeRef};

    // The group's time is measured here, around the kernel call, and recorded as the group's
    // own row: it is not inside any operator call, so no operator row can carry it and no member
    // row can be added for it (profile.h). Off unless the session is recording.
    const bool recording = camel::profile::enabledInline();
    const auto started   = recording ? std::chrono::steady_clock::now()
                                     : std::chrono::steady_clock::time_point{};
    const FusionGroupAction action = kernel(view, node, deferred, members, group);

    if (action == FusionGroupAction::Ran && recording) {
        const uint64_t ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                      std::chrono::steady_clock::now() - started)
                                                      .count());
        // The operators the group computed, in execution order: the members the kernel reported
        // and the tail it ran them at. A thread-local scratch keeps the recording allocation-free
        // after the first group of a program.
        static thread_local std::vector<std::string_view> operators;
        operators.clear();
        operators.reserve(members.size() + 1);
        const auto push = [&](gc_node_ref_t member) {
            if (const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(member);
                body != nullptr) {
                operators.push_back(body->uri());
            }
        };
        for (const gc_node_ref_t member : members) {
            push(member);
        }
        push(node);
        camel::profile::fusionGroup(
            attr::keyName(group.key), group.name, operators, ns);
    }
    return action;
}

} // namespace camel::execute