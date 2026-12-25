// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "builder.h"

#include "builder_support.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/runtime/resources.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::gir {

namespace {

std::uint64_t mixHash(std::uint64_t hash, std::uint64_t value) {
    hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
    return hash;
}

} // namespace

runtime::ResourceOwner Builder::resourceOwner() {
    runtime::ResourceOwner owner;

    const auto builderOf = [this](const graph::Graph &graph) -> DraftGraphBuilder * {
        const auto *draft = dynamic_cast<const runtime::GraphDraft *>(&graph);
        return draft != nullptr ? draftOwners().find(draft) : nullptr;
    };
    const auto nodeRefOf = [this](const node_handle_t &handle) -> runtime::GraphNodeRef {
        DraftGraphBuilder *builder = DraftGraphBuilder::fromRef(handle, draftOwners());
        if (builder == nullptr) {
            return {};
        }
        return runtime::GraphNodeRef{&builder->view(), handle.id};
    };

    owner.callee = [this, builderOf](
                       const graph::Graph &graph,
                       runtime::gc_node_ref_t node) -> const graph::Graph * {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return nullptr;
        }
        node_handle_t handle = builder->view().ref(node);
        if (!handle) {
            return nullptr;
        }
        switch (graph.view().kindOf(node)) {
        case camel::graph::NodeKind::Func: {
            if (!builder->hasFuncTarget(handle)) {
                return nullptr;
            }
            const DraftGraphBuilder::FuncTarget &target = builder->funcTarget(handle);
            return target != nullptr ? &target->view() : nullptr;
        }
        case camel::graph::NodeKind::Bind: {
            DraftOwnersScope scope(draftOwners());
            const compile_graph_ptr_t target = functionValueGraphOf(handle);
            return target != nullptr ? &target->view() : nullptr;
        }
        default:
            return nullptr;
        }
    };

    owner.functionTarget = [this, builderOf](
                               const graph::Graph &graph,
                               runtime::gc_node_ref_t node) -> const graph::Graph * {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return nullptr;
        }
        node_handle_t handle = builder->view().ref(node);
        if (!handle) {
            return nullptr;
        }
        DraftOwnersScope scope(draftOwners());
        const compile_graph_ptr_t target = functionValueGraphOf(handle);
        return target != nullptr ? &target->view() : nullptr;
    };

    owner.liveSignature =
        [this, builderOf](
            const graph::Graph &graph) -> std::optional<camel::core::sem::ResourceSignature> {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return std::nullopt;
        }
        auto &effects    = this->effects();
        auto &inProgress = effects.inProgressReachFor(*this);
        if (const auto live = inProgress.find(builder); live != inProgress.end()) {
            effects.measuredThroughOpenCallee_ = true;
            return live->second;
        }
        const auto state = bodyStates_.find(builder);
        if (state != bodyStates_.end() && state->second == BodyState::Open) {
            effects.measuredThroughOpenCallee_ = true;
            camel::core::sem::ResourceSignature bottom;
            bottom.mode       = camel::core::sem::ResourceSignature::Mode::Concrete;
            const auto seeded = inProgress.try_emplace(builder, bottom);
            return seeded.first->second;
        }
        if (effects.inferredSignatures_.contains(builder)) {
            const auto inferred = effects.inferredResources_.find(builder);
            if (inferred != effects.inferredResources_.end()) {
                return inferred->second;
            }
        }
        return std::nullopt;
    };

    owner.bodyOpen = [this, builderOf](const graph::Graph &graph) -> bool {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return false;
        }
        if (effects().inProgressReachFor(*this).contains(builder)) {
            return true;
        }
        const auto state = bodyStates_.find(builder);
        return state != bodyStates_.end() && state->second == BodyState::Open;
    };

    owner.moduleVariable = [this, builderOf](
                               const graph::Graph &graph,
                               runtime::gc_node_ref_t node) -> std::optional<std::string> {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return std::nullopt;
        }
        node_handle_t handle = builder->view().ref(node);
        if (!handle) {
            return std::nullopt;
        }
        return effects().moduleVariableOf(builder->transaction(), handle.id);
    };

    owner.captureOrigin = [this, builderOf, nodeRefOf](
                              const graph::Graph &graph,
                              runtime::gc_node_ref_t node) -> std::optional<runtime::GraphNodeRef> {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return std::nullopt;
        }
        node_handle_t handle = builder->view().ref(node);
        if (!handle) {
            return std::nullopt;
        }
        const auto origin = program_->captureOriginOf_.find(handle);
        if (origin == program_->captureOriginOf_.end()) {
            return std::nullopt;
        }
        runtime::GraphNodeRef ref = nodeRefOf(origin->second);
        if (!ref.valid()) {
            return std::nullopt;
        }
        return ref;
    };

    owner.capturedValues = [this, builderOf, nodeRefOf](
                               const graph::Graph &graph) -> std::vector<runtime::GraphNodeRef> {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return {};
        }
        const auto values = program_->capturedValues_.find(builder);
        if (values == program_->capturedValues_.end()) {
            return {};
        }
        std::vector<runtime::GraphNodeRef> out;
        out.reserve(values->second.size());
        for (const CapturedValue &captured : values->second) {
            out.push_back(nodeRefOf(captured.origin));
        }
        return out;
    };

    struct RevisionState {
        std::function<std::uint64_t(const graph::Graph &)> compute;
        std::unordered_map<const graph::Graph *, std::uint64_t> memo;
        std::unordered_set<const graph::Graph *> active;
    };
    const auto revisionState = std::make_shared<RevisionState>();
    revisionState->compute =
        [this, builderOf, revisionState](const graph::Graph &graph) -> std::uint64_t {
        const auto cached = revisionState->memo.find(&graph);
        if (cached != revisionState->memo.end()) {
            return cached->second;
        }
        if (!revisionState->active.insert(&graph).second) {
            return 0;
        }
        std::uint64_t hash = mixHash(
            static_cast<std::uint32_t>(runtime::graphIdentity(graph)),
            runtime::graphRevision(graph));
        hash                       = mixHash(hash, effects().resourceGeneration_);
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder != nullptr) {
            DraftOwnersScope scope(draftOwners());
            const graph::GraphView &view = graph.view();
            for (runtime::gc_node_ref_t ref : view.nodes()) {
                node_handle_t handle = builder->view().ref(ref);
                if (!handle) {
                    continue;
                }
                switch (view.kindOf(ref)) {
                case camel::graph::NodeKind::Func: {
                    if (!builder->hasFuncTarget(handle)) {
                        break;
                    }
                    const DraftGraphBuilder::FuncTarget &target = builder->funcTarget(handle);
                    if (target != nullptr) {
                        hash = mixHash(hash, revisionState->compute(target->view()));
                    }
                    break;
                }
                default: {
                    const compile_graph_ptr_t target = functionValueGraphOf(handle);
                    if (target != nullptr) {
                        hash = mixHash(hash, revisionState->compute(target->view()));
                    }
                    break;
                }
                }
            }
            const auto addOrigin = [&](const node_handle_t &handle) {
                DraftGraphBuilder *origin = DraftGraphBuilder::fromRef(handle, draftOwners());
                if (origin != nullptr) {
                    hash = mixHash(hash, revisionState->compute(origin->view()));
                }
            };
            if (const auto captured = program_->capturedValues_.find(builder);
                captured != program_->capturedValues_.end()) {
                for (const CapturedValue &value : captured->second) {
                    addOrigin(value.origin);
                }
            }
            for (runtime::gc_node_ref_t ref : view.nodes()) {
                const auto origin = program_->captureOriginOf_.find(builder->view().ref(ref));
                if (origin != program_->captureOriginOf_.end()) {
                    addOrigin(origin->second);
                }
            }
        }
        revisionState->active.erase(&graph);
        revisionState->memo.emplace(&graph, hash);
        return hash;
    };

    owner.closureRevision = [revisionState](const graph::Graph &graph) -> std::uint64_t {
        return revisionState->compute(graph);
    };
    owner.cachedFootprint =
        [this, revisionState](const graph::Graph &graph) -> std::optional<runtime::GraphFootprint> {
        if (effects().settling_) {
            return std::nullopt;
        }
        const std::uint32_t id = static_cast<std::uint32_t>(runtime::graphIdentity(graph));
        if (id == 0) {
            return std::nullopt;
        }
        const auto found = effects().resourceFootprints_.find(id);
        if (found == effects().resourceFootprints_.end() ||
            found->second.closure != revisionState->compute(graph)) {
            return std::nullopt;
        }
        return found->second.footprint;
    };
    owner.cacheFootprint =
        [this, revisionState](const graph::Graph &graph, runtime::GraphFootprint footprint) {
            if (effects().settling_) {
                return;
            }
            const std::uint32_t id = static_cast<std::uint32_t>(runtime::graphIdentity(graph));
            if (id == 0) {
                return;
            }
            effects().resourceFootprints_[id] = EffectAnalysis::CachedResourceFootprint{
                .closure   = revisionState->compute(graph),
                .footprint = std::move(footprint),
            };
        };
    return owner;
}

} // namespace camel::compile::gir
