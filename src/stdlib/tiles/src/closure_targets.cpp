// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Transport possible function graphs over graph value edges, including closure captures.

#include "tiles/internal/closure_targets.h"

#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/tree.h"
#include "camel/runtime/oper_shape.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "src/stdlib/transforms/node_operator.h"
#include "tiles/internal/placement.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace camel::tiles {
namespace {
namespace rt = runtime;
namespace ty = core::type;
namespace td = core::rtdata;
using Graph  = const rt::GCGraph;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;
using Path   = std::vector<size_t>;
using Set    = std::set<Graph *>; // nullptr is an unknown target, not an empty set.
using Facts  = std::map<Path, Set>;
constexpr size_t maxFieldDepth = 64;

struct Value {
    Graph *graph;
    Node node;
};

bool aggregate(const ty::Type *type) {
    return type && (type->code() == ty::TypeCode::Tuple || type->code() == ty::TypeCode::Struct);
}

bool unknownLeaves(ty::Type *type, Path &path, Facts &facts) {
    if (path.size() > maxFieldDepth)
        return false;
    if (!type)
        return true;
    if (type->code() == ty::TypeCode::Function) {
        facts[path].insert(nullptr);
    } else if (aggregate(type)) {
        for (size_t i = 0; i < *ty::tree::arity(type); ++i) {
            path.push_back(i);
            const bool complete = unknownLeaves(ty::tree::childType(type, i), path, facts);
            path.pop_back();
            if (!complete)
                return false;
        }
    }
    return true;
}

std::optional<size_t> fieldOf(Graph &graph, const transforms::MemberRead &read) {
    const auto *type = graph.node(read.value)->dataType();
    if (!type)
        return std::nullopt;
    if (read.kind == rt::MemberKind::TupleIndex && type->code() == ty::TypeCode::Tuple)
        return read.place;
    if (read.kind == rt::MemberKind::StructKey && type->code() == ty::TypeCode::Struct)
        return static_cast<const ty::StructType *>(type)->findField(read.key);
    return std::nullopt;
}

class Flow {
  public:
    Flow(const rt::Program &program, Graph &root) : program_(program), root_(root) {
        for (auto *graph : rt::collectReachableGraphs(program, program.graph(root.id()))) {
            graphs_.push_back(graph);
            values_.emplace(graph, std::vector<Facts>(graph->nodeCount()));
            live_.emplace(graph, rt::liveNodesOf(*graph));
        }
        activateWithUnknownCaptures(&root);
    }

    bool solve() {
        // Facts only grow. Cap field depth and iteration on malformed or growing recursion.
        size_t nodes = 0;
        for (const auto &[graph, live] : live_)
            nodes += live.size();
        for (bool resolveUnknown : {false, true}) {
            size_t round = 0;
            do {
                changed_ = false;
                for (auto *graph : graphs_) {
                    if (!active_.contains(graph))
                        continue;
                    for (auto node : live_.at(graph))
                        advance(*graph, node, resolveUnknown);
                }
                escape({&root_, root_.returnNodeRef()});
                for (auto *graph : detachedEntries_)
                    escape({graph, graph->returnNodeRef()});
            } while (changed_ && bounded_ && ++round <= nodes);
            if (changed_ || !bounded_)
                return false;
        }
        return true;
    }

    bool solveDependencies() {
        // A device rewrite also changes retained graph dependencies that this run never calls.
        // Analyze those families from their entrances, with unknown input functions, so their
        // private nested calls can retain the capture facts supplied by their own callers.
        const auto seed = [&](Graph *graph) {
            detachedEntries_.push_back(graph);
            activateWithUnknownCaptures(graph);
        };
        while (active_.size() < graphs_.size()) {
            std::unordered_set<Graph *> hasDetachedParent;
            for (auto *graph : graphs_)
                if (!active(*graph))
                    program_.traceGraphs(*graph, [&](Graph *child) {
                        if (child != graph && !active(*child))
                            hasDetachedParent.insert(child);
                    });
            bool seeded = false;
            for (auto *graph : graphs_)
                if (!active(*graph) && !hasDetachedParent.contains(graph)) {
                    seed(graph);
                    seeded = true;
                }
            // A detached cycle has no known entrance. Give each possible entrance unknown
            // formals instead of treating any of the cycle's capture bindings as proved.
            if (!seeded)
                for (auto *graph : graphs_)
                    if (!active(*graph))
                        seed(graph);
            if (!solve())
                return false;
        }
        return true;
    }

    const std::vector<Graph *> &graphs() const { return graphs_; }
    const std::vector<Node> &live(Graph &graph) const { return live_.at(&graph); }
    bool active(Graph &graph) const { return active_.contains(&graph); }
    Set targets(Graph &graph, Node node) const {
        if (const auto *direct = calleeGraphOf(program_, graph, node))
            return {program_.graph(direct->id())};
        const auto arguments = graph.withInputsOf(node);
        if (graph.node(node)->kind != Kind::Call || arguments.empty())
            return {};
        const auto &facts = values_.at(&graph).at(arguments.front());
        const auto found  = facts.find({});
        return found == facts.end() ? Set{} : found->second;
    }
    // A detached dependency is also analyzed with external formals; that seed alone
    // does not let a BIND of it escape. Track actual function-value escapes separately.
    bool valueEscapes(Graph &graph) const { return escapedValues_.contains(&graph); }
    bool escapes(Graph &graph) const { return escaping_.contains(&graph); }

  private:
    Facts &facts(Value value) { return values_.at(value.graph).at(value.node); }

    void activate(Graph *graph, bool escapes) {
        if (!graph || !values_.contains(graph))
            return;
        changed_ |= active_.insert(graph).second;
        if (!escapes || !escaping_.insert(graph).second)
            return;
        changed_ = true;
        for (auto ports : {graph->normPorts(), graph->withPorts()})
            for (auto port : ports)
                unknown({graph, port});
    }

    void activateWithUnknownCaptures(Graph *graph) {
        activate(graph, true);
        if (graph && values_.contains(graph) && unknownEnvironments_.insert(graph).second)
            for (auto port : graph->closureNodes())
                unknown({graph, port});
    }

    void unknown(Value value) {
        Path path;
        Facts unknowns;
        bounded_ &= unknownLeaves(value.graph->node(value.node)->dataType(), path, unknowns);
        for (const auto &[field, targets] : unknowns)
            changed_ |= facts(value)[field].insert(nullptr).second;
    }

    void constant(ty::Type *type, slot_t slot, Value out, Path &path) {
        if (!type)
            return;
        if (path.size() > maxFieldDepth) {
            bounded_ = false;
            return;
        }
        if (type->code() == ty::TypeCode::Function) {
            auto *function     = slot == NullSlot ? nullptr : td::fromSlot<::Function *>(slot);
            const auto *target = function ? program_.graph(function->graphId()) : nullptr;
            changed_ |= facts(out)[path].insert(target).second;
            if (target && function->tuple() && function->tupleType()) {
                for (size_t i = 0; i < function->tuple()->size(); ++i) {
                    path.push_back(i);
                    constant(
                        function->tupleType()->typeAt(i),
                        function->tuple()->get<slot_t>(i),
                        out,
                        path);
                    path.pop_back();
                }
            }
            return;
        }
        if (!aggregate(type))
            return;
        const bool tuple = type->code() == ty::TypeCode::Tuple;
        for (size_t i = 0; i < *ty::tree::arity(type); ++i) {
            const auto field = slot == NullSlot ? NullSlot
                               : tuple          ? td::fromSlot<::Tuple *>(slot)->get<slot_t>(i)
                                                : td::fromSlot<::Struct *>(slot)->get<slot_t>(i);
            path.push_back(i);
            constant(ty::tree::childType(type, i), field, out, path);
            path.pop_back();
        }
    }

    void escape(Value value) {
        if (value.node == rt::kInvalidNodeRef)
            return;
        const auto input = facts(value);
        for (const auto &[field, targets] : input)
            for (auto *target : targets) {
                if (!target || !values_.contains(target))
                    continue;
                escapedValues_.insert(target);
                if (targets.size() != 1) {
                    activateWithUnknownCaptures(target);
                    continue;
                }
                activate(target, true);
                // An external caller supplies arguments to an escaped closure. Its
                // environment was already bound. Join the captured function targets
                // from every such value that can reach this graph's capture ports.
                const auto ports = target->closureNodes();
                if (ports.empty())
                    continue;
                for (const auto &[path, leaves] : input) {
                    if (path.size() <= field.size() ||
                        !std::equal(field.begin(), field.end(), path.begin()))
                        continue;
                    const auto slot = path[field.size()];
                    if (slot >= ports.size())
                        continue;
                    Path rest(path.begin() + field.size() + 1, path.end());
                    auto &known = facts({target, ports[slot]})[rest];
                    for (auto *leaf : leaves)
                        changed_ |= known.insert(leaf).second;
                }
            }
    }

    void copy(
        Value input, Value output, std::optional<size_t> select = {},
        std::optional<size_t> insert = {}, std::span<const rt::gc_slot_idx_t> replaced = {}) {
        if (input.node == rt::kInvalidNodeRef)
            return;
        const auto source = facts(input);
        for (const auto &[field, targets] : source) {
            if (select && (field.empty() || field.front() != *select))
                continue;
            if (!field.empty() && std::ranges::any_of(replaced, [&](auto slot) {
                    return slot >= 0 && static_cast<size_t>(slot) == field.front();
                }))
                continue;
            Path path(field.begin() + (select ? 1 : 0), field.end());
            if (insert) {
                if (path.size() >= maxFieldDepth) {
                    bounded_ = false;
                    return;
                }
                path.insert(path.begin(), *insert);
            }
            for (auto *target : targets)
                changed_ |= facts(output)[path].insert(target).second;
        }
    }

    bool call(Graph &graph, Node id, bool resolveUnknown) {
        const auto kind = graph.node(id)->kind;
        if (kind != Kind::Func && kind != Kind::Call)
            return false;
        const auto norm     = graph.normInputsOf(id);
        const auto with     = graph.withInputsOf(id);
        const bool indirect = kind == Kind::Call;
        const auto context  = indirect && !with.empty() ? with.subspan(1) : with;
        const auto possible = targets(graph, id);
        bool unresolved     = possible.contains(nullptr) || (resolveUnknown && possible.empty());
        for (auto *callee : possible) {
            if (!callee)
                continue;
            if (!values_.contains(callee) || callee->normPorts().size() != norm.size() ||
                callee->withPorts().size() != context.size() ||
                (!indirect && !callee->closureNodes().empty())) {
                unresolved = true;
                activateWithUnknownCaptures(callee);
                continue;
            }
            if (possible.size() == 1)
                activate(callee, false);
            else
                activateWithUnknownCaptures(callee);
            for (size_t i = 0; i < norm.size(); ++i)
                copy({&graph, norm[i]}, {callee, callee->normPorts()[i]});
            for (size_t i = 0; i < context.size(); ++i)
                copy({&graph, context[i]}, {callee, callee->withPorts()[i]});
            if (indirect && !with.empty())
                for (size_t i = 0; i < callee->closureNodes().size(); ++i)
                    copy({&graph, with.front()}, {callee, callee->closureNodes()[i]}, i);
            copy({callee, callee->returnNodeRef()}, {&graph, id});
        }
        return !unresolved;
    }

    void advance(Graph &graph, Node id, bool resolveUnknown) {
        const auto *node = graph.node(id);
        const Value out{&graph, id};
        const auto norm = graph.normInputsOf(id);
        const auto with = graph.withInputsOf(id);
        if (node->kind == Kind::Data) {
            if (const auto slot = graph.view().constantOf(id)) {
                Path path;
                constant(node->dataType(), *slot, out, path);
            } else {
                unknown(out);
            }
            return;
        }
        if (node->kind == Kind::Port)
            return;
        if (node->kind == Kind::Gate) {
            copy({&graph, rt::forwardedInputOf(graph, id)}, out);
            return;
        }
        if (const auto bind = rt::bindOf(graph, id)) {
            changed_ |= facts(out)[{}].insert(program_.graph(bind->target)).second;
            for (size_t i = 0; i < bind->captures.size(); ++i)
                copy({&graph, bind->captures[i]}, out, {}, i);
            return;
        }
        if (node->kind == Kind::Brch) {
            for (auto arm : graph.view().armResultsOf(id))
                copy({&graph, arm}, out);
            return;
        }
        if (const auto read = transforms::memberReadOf(graph, id)) {
            if (const auto slot = fieldOf(graph, *read)) {
                copy({&graph, read->value}, out, slot);
                return;
            }
        }
        if (const auto fill = transforms::fillPayloadOf(graph, id)) {
            if (aggregate(node->dataType()) && !norm.empty() &&
                fill->slots.size() == fill->values.size() &&
                std::ranges::all_of(fill->slots, [](auto slot) { return slot >= 0; })) {
                copy({&graph, norm.front()}, out, {}, {}, fill->slots);
                for (size_t i = 0; i < fill->values.size(); ++i)
                    copy({&graph, fill->values[i]}, out, {}, static_cast<size_t>(fill->slots[i]));
                return;
            }
        }
        if (call(graph, id, resolveUnknown))
            return;
        if (node->kind == Kind::Oper && !norm.empty()) {
            const auto shape = rt::shapeOfOperator(graph.nodeBodyAs<rt::GCOperBody>(id)->oper);
            if (shape == camel::ops::OperShape::Clone || shape == camel::ops::OperShape::Entering ||
                shape == camel::ops::OperShape::Refining ||
                (shape == camel::ops::OperShape::Conversion && node->dataType() &&
                 node->dataType()->equals(graph.node(norm.front())->dataType()))) {
                copy({&graph, norm.front()}, out);
                return;
            }
        }
        unknown(out);
        for (auto inputs : {norm, with})
            for (auto input : inputs)
                escape({&graph, input});
    }

    const rt::Program &program_;
    Graph &root_;
    std::vector<Graph *> graphs_;
    std::vector<Graph *> detachedEntries_;
    std::unordered_map<Graph *, std::vector<Node>> live_;
    std::unordered_map<Graph *, std::vector<Facts>> values_;
    std::unordered_set<Graph *> active_, escaping_, escapedValues_, unknownEnvironments_;
    bool changed_ = false, bounded_ = true;
};

} // namespace

ClosureTargets::ClosureTargets(
    const rt::Program &program, const rt::GCGraph &root, ClosureTargetScope scope) {
    Flow flow(program, root);
    complete_ =
        flow.solve() && (scope == ClosureTargetScope::RuntimeCalls || flow.solveDependencies());
    if (!complete_)
        return;
    for (auto *graph : flow.graphs()) {
        if (!flow.active(*graph))
            continue;
        if (flow.escapes(*graph))
            escaping_.insert(graph);
        auto &targets = targets_[graph];
        targets.resize(graph->nodeCount());
        for (auto node : flow.live(*graph)) {
            const auto possible = flow.targets(*graph, node);
            if (possible.size() == 1 && !possible.contains(nullptr))
                targets[node] = *possible.begin();
            for (auto *target : possible)
                if (target)
                    callers_[target].push_back({graph, node});
        }
    }
    if (scope == ClosureTargetScope::GraphDependencies)
        for (auto *graph : flow.graphs())
            if (graph != &root && !flow.valueEscapes(*graph) && !callers_.contains(graph))
                uninvoked_.insert(graph);
}

const rt::GCGraph *ClosureTargets::at(const rt::GCGraph &graph, Node call) const {
    const auto found = targets_.find(&graph);
    return found == targets_.end() ? nullptr : found->second.at(call);
}

std::span<const ClosureCallSite> ClosureTargets::callers(const rt::GCGraph &target) const {
    const auto found = callers_.find(&target);
    return found == callers_.end() ? std::span<const ClosureCallSite>{} : found->second;
}

bool ClosureTargets::uninvoked(const rt::GCGraph &target) const {
    return uninvoked_.contains(&target);
}

bool ClosureTargets::escapes(const rt::GCGraph &target) const {
    return !complete_ || escaping_.contains(&target);
}

} // namespace camel::tiles
