// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "builder.h"
#include "camel/core/resource_semantics.h"

#include "builder_support.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/resource_closure_revision.h"
#include "camel/runtime/resources.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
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

std::uint64_t closureRevisionOfGraphs(
    const graph::Graph &graph, const ClosureDependencies &dependencies, std::uint64_t generation) {
    // The whole reachable closure is hashed as one set, in pointer order: two bodies that reach
    // each other hash the same set, so a change to either changes both keys, and a caller that
    // reaches a callee includes the callee's revisions in its own key. Nothing is memoised: a graph
    // may still be edited while another body reads its footprint, and a key that remembered only
    // the graph it was first computed for would keep the stale reading the cache is meant to
    // refuse.
    std::vector<const graph::Graph *> seen;
    std::unordered_set<const graph::Graph *> visited;
    std::vector<const graph::Graph *> work{&graph};
    while (!work.empty()) {
        const graph::Graph *current = work.back();
        work.pop_back();
        if (current == nullptr || !visited.insert(current).second) {
            continue;
        }
        seen.push_back(current);
        dependencies(*current, [&](const graph::Graph &target) { work.push_back(&target); });
    }
    std::sort(seen.begin(), seen.end(), [](const graph::Graph *a, const graph::Graph *b) {
        return reinterpret_cast<std::uintptr_t>(a) < reinterpret_cast<std::uintptr_t>(b);
    });
    std::uint64_t hash = mixHash(0xcbf29ce484222325ULL, generation);
    for (const graph::Graph *member : seen) {
        hash = mixHash(hash, static_cast<std::uint32_t>(runtime::graphIdentity(*member)));
        hash = mixHash(hash, runtime::graphRevision(*member));
    }
    return hash;
}

} // namespace

std::string Builder::resolvedAmbientName(const std::string &name) const {
    if (name.empty() || name == "*") {
        return name;
    }
    // A clause names a resource of another module through that module (`random::rng`), or names a
    // resource of its own module bare (`r`); an operator record, and a signature a body inferred
    // from its walk, spell the module with one colon (`random:rng`). The reading states the
    // clause's spelling: a name that is already written that way stays, and one a record wrote is
    // read into it.
    if (name.find("::") != std::string::npos) {
        return name;
    }
    const size_t colon = name.find(':');
    if (colon != std::string::npos) {
        const std::string module   = name.substr(0, colon);
        const std::string resource = name.substr(colon + 1);
        // A resource of the module being checked is written bare there, the way its own clause
        // and its operators' records name it.
        if (module_ != nullptr && std::string(module_->name()) == module &&
            module_->resource(resource) != nullptr) {
            return resource;
        }
        return module + "::" + resource;
    }
    if (camel::core::sem::isStandardResource(name)) {
        return name;
    }
    if (module_ != nullptr) {
        // A resource the reading module declares is named bare there, the way its own clause and
        // its operators' records name it. A resource reached through a named import or an imported
        // namespace is the one the module that declares it names, and that is what a signature
        // written there states bare.
        if (module_->resource(name) != nullptr) {
            return name;
        }
        if (const auto source = module_->importedSource(Reference(name))) {
            return source->first->name() + "::" + source->second.toString();
        }
        for (const auto &entry : module_->importedNamespaces()) {
            const auto &mod = entry.second;
            if (mod != nullptr && mod->resource(name) != nullptr) {
                return mod->name() + "::" + name;
            }
        }
    }
    return name;
}

runtime::GraphBodyPlace Builder::graphBodyPlace(const DraftGraphBuilder *graph) const {
    // One judgment of "does this graph have a body", read by every site that asks it (the owner's
    // `bodyFacts` hook, `Resolver::callBodyFacts` and the atomic-reach walk). A hit's declaration
    // graph is a placeholder whose record carries the facts; a native function's declaration and a
    // rule's binding graph write no body at all; anything else has its body here, or is a graph
    // being built from source -- never a placeholder, so it never reads a record. No node
    // counting: a declaration graph is made with a port node for every parameter.
    if (graph == nullptr) {
        return runtime::GraphBodyPlace::Here;
    }
    if (graph->isCachedPlaceholder()) {
        return runtime::GraphBodyPlace::Record;
    }
    if (program_ != nullptr) {
        const auto known =
            program_->topLevelFunctions_.find(const_cast<DraftGraphBuilder *>(graph));
        if (known != program_->topLevelFunctions_.end() && known->second != nullptr &&
            known->second->gct != nullptr &&
            (known->second->gct->nativeDeclaration() || known->second->gct->ruleBinding())) {
            return runtime::GraphBodyPlace::NativeDeclaration;
        }
    }
    return runtime::GraphBodyPlace::Here;
}

runtime::ResourceOwner Builder::resourceOwner() {
    runtime::ResourceOwner owner;

    const auto builderOf = [this](const graph::Graph &graph) -> DraftGraphBuilder * {
        return draftOwners().find(graph);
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
            const core::type::Type *type = nodeTypeOf(handle);
            if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
                return nullptr;
            }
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
        const core::type::Type *type = nodeTypeOf(handle);
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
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

    // Where a graph's body facts are read from: the one judgment every reader of "does this graph
    // have a body" asks (graphBodyPlace), so this hook, `Resolver::callBodyFacts` and the
    // atomic-reach walk cannot disagree. A graph being built from source is not a placeholder and
    // never reads a record.
    owner.graphBodyPlace = [this, builderOf](const graph::Graph &graph) -> runtime::GraphBodyPlace {
        return graphBodyPlace(builderOf(graph));
    };
    // A graph whose body a cache hit left unbuilt answers where its result comes from, what it
    // allocates and whether it reaches an atomic region from the record, before its body is
    // loaded: a caller reading it as fresh would drop a write through the result. What says the
    // body is not here is that the hit left the graph a placeholder (graphBodyPlace answers
    // `Record`) -- not an empty node list and not a graph without nodes: a declaration graph
    // carries a port node for every parameter, and a hit's declaration graph keeps those ports and
    // is never given a body (the loaded body is a graph of its own, placed at the declaration's
    // number). A graph the program built (or is building) from source is read by walking it,
    // never from a record of what its body was in another run; a body-less declaration (a native
    // function's declaration or a rule's binding graph) has neither a body nor a record and
    // answers unknown. A hit's placeholder without recorded facts is the compiler's own defect:
    // the record names every fact for every declared graph, and a record that does not is not a
    // hit.
    owner.bodyFacts =
        [this, builderOf](const graph::Graph &graph) -> std::optional<runtime::GraphBodyFacts> {
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr || graphBodyPlace(builder) != runtime::GraphBodyPlace::Record) {
            return std::nullopt;
        }
        const auto &facts = effects().bodyFactsGraphs_;
        if (const auto found = facts.find(builder); found != facts.end()) {
            return found->second;
        }
        reportInternalError(
            nullptr,
            std::format(
                "The cached graph '{}' of unit '{}' has no body and no recorded facts: a "
                "record that does not name a graph's result, allocation and atomic reach is "
                "not a hit.",
                builder->name(),
                builder->cachedPlaceholderUnit()));
        return std::nullopt;
    };

    // A graph of another unit that has already settled answers with the summary its own unit
    // took: the body is not entered again, and the result's origin and allocation come with the
    // summary. A graph of the caller's own group is still measured through its body, because the
    // group settles as one unit and the bodies of its members are read together.
    owner.cachedFootprint =
        [this, builderOf](const graph::Graph &graph) -> std::optional<runtime::GraphFootprint> {
        if (program_ == nullptr) {
            return std::nullopt;
        }
        DraftGraphBuilder *builder = builderOf(graph);
        if (builder == nullptr) {
            return std::nullopt;
        }
        // The unit that owns the graph: the one whose top graph encloses its outer chain. A graph
        // the chain leads to a root belongs to no unit of this program, a check graph included.
        const ModuleUnit *owned = ownerUnitOfGraph(builder);
        if (owned == nullptr) {
            return std::nullopt;
        }
        const ModuleUnit *here = currentUnit();
        if (here == nullptr || here == owned) {
            return std::nullopt;
        }
        const auto &groups     = effects().unitGroupOf_;
        const auto calleeGroup = groups.find(owned);
        const auto hereGroup   = groups.find(here);
        if (calleeGroup == groups.end() || hereGroup == groups.end() ||
            calleeGroup->second == hereGroup->second) {
            return std::nullopt;
        }
        const auto found = effects().unitFootprints_.find(builder);
        if (found == effects().unitFootprints_.end()) {
            return std::nullopt;
        }
        return found->second;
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

    return owner;
}

runtime::ResourceOwner Builder::resolvingResourceOwner() {
    runtime::ResourceOwner owner = resourceOwner();
    owner.ambientName = [this](const std::string &name) { return resolvedAmbientName(name); };
    return owner;
}

std::uint64_t closureRevisionOf(
    const graph::Graph &graph, const ClosureDependencies &dependencies, std::uint64_t generation) {
    return closureRevisionOfGraphs(graph, dependencies, generation);
}

} // namespace camel::compile::gir
