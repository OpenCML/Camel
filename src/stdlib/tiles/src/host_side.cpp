// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Which values a device scope keeps on the host: the ones that decide its plan, its shapes or its
// control, and the computations on scalars that only a host effect reads.

#include "tiles/internal/host_side.h"

#include "camel/core/oper_shape.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/resources.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/regions.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::tiles {
namespace {

namespace rt = runtime;
namespace ty = core::type;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;

constexpr uint32_t kNoSlot = 0xFFFFFFFFu;

/// A scalar, a string, or a tuple of them: the values a host effect reads without computing an
/// element of an array.
bool scalarValue(const ty::Type *type) {
    if (type == nullptr)
        return false;
    switch (type->code()) {
    case ty::TypeCode::Int32:
    case ty::TypeCode::Int64:
    case ty::TypeCode::Float32:
    case ty::TypeCode::Float64:
    case ty::TypeCode::Bool:
    case ty::TypeCode::String:
        return true;
    default:
        return false;
    }
}

bool scalarAggregate(const ty::Type *type, int depth = 0) {
    if (type == nullptr || depth > 8)
        return false;
    if (scalarValue(type))
        return true;
    if (type->code() != ty::TypeCode::Tuple)
        return false;
    const auto *tuple = static_cast<const ty::TupleType *>(type);
    if (tuple->size() == 0)
        return false;
    for (size_t i = 0; i < tuple->size(); ++i)
        if (!scalarAggregate(tuple->typeAt(i), depth + 1))
            return false;
    return true;
}

bool readable(const ty::Type *type) {
    return scalarAggregate(type) || (type && type->code() == ty::TypeCode::Function);
}

} // namespace

struct HostValues::Data {
    enum Use : uint8_t { Transparent = 0, Gated, Effect, Escape, Argument };
    struct Edge {
        uint32_t from;
        uint32_t to;
        uint8_t use;
    };
    const rt::ResourceOwner *owner = nullptr;
    const rt::GCGraph *root        = nullptr;
    std::vector<const rt::GCGraph *> graphs;
    std::unordered_map<const rt::GCGraph *, size_t> indexOf;
    std::vector<uint32_t> offset;
    uint32_t total = 0;
    std::vector<ValueSource> source;
    std::vector<uint8_t> escaped;
    std::vector<uint8_t> escapedEffect;
    std::vector<uint32_t> calleeExit;
    std::vector<Edge> edges;
    std::vector<std::vector<uint32_t>> incoming;
    bool classified = false;

    uint32_t slot(const rt::GCGraph &g, rt::gc_node_ref_t node) const {
        const auto it = indexOf.find(&g);
        if (it == indexOf.end() || node >= g.nodeCount())
            return kNoSlot;
        return offset[it->second] + static_cast<uint32_t>(node);
    }
};

namespace {

struct Builder {
    HostValues::Data &d;
    const rt::ResourceOwner &graphs;
    const rt::GCGraph &root;
    ClosureTargets targets;
    std::vector<uint8_t> topPort;
    std::vector<std::vector<uint32_t>> portArgs;
    std::vector<std::vector<uint32_t>> innerArgs;

    Builder(HostValues::Data &data, const rt::ResourceOwner &g, const rt::GCGraph &r)
        : d(data), graphs(g), root(r), targets(g, r) {}

    uint32_t slotOf(size_t gi, Node node) const {
        return d.offset[gi] + static_cast<uint32_t>(node);
    }
    const rt::GCGraph &graphOf(size_t gi) const { return *d.graphs[gi]; }

    ValueSource at(size_t gi, Node node) const { return d.source[slotOf(gi, node)]; }

    /// A value every input of which is known: constants for all, a host value when one input is.
    ValueSource combine(const std::vector<uint32_t> &slots, size_t begin = 0) const {
        auto result = ValueSource::Constant;
        for (size_t i = begin; i < slots.size(); ++i) {
            const auto s = d.source[slots[i]];
            if (s == ValueSource::Unknown)
                return ValueSource::Unknown;
            if (s == ValueSource::Host)
                result = ValueSource::Host;
        }
        return result;
    }

    void index() {
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto p : g.normPorts())
                topPort[slotOf(gi, p)] = 1;
            for (auto p : g.withPorts())
                topPort[slotOf(gi, p)] = 1;
        }
    }

    void addArgument(const rt::GCGraph &callee, Node port, uint32_t valueSlot) {
        const auto slot = d.slot(callee, port);
        if (slot != kNoSlot && valueSlot != kNoSlot)
            portArgs[slot].push_back(valueSlot);
    }

    void collectSites() {
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                const auto kind = g.node(id)->kind;
                if (kind != Kind::Func && kind != Kind::Bind)
                    continue;
                if (!graphs.callee)
                    continue;
                const auto *target = dynamic_cast<const rt::GCGraph *>(graphs.callee(g, id));
                if (target == nullptr)
                    continue;
                const auto withPorts = target->withPorts();
                const auto context   = g.withInputsOf(id);
                for (size_t j = 0; j < context.size() && j < withPorts.size(); ++j)
                    addArgument(*target, withPorts[j], slotOf(gi, context[j]));
                if (kind == Kind::Bind)
                    continue;
                const auto normPorts = target->normPorts();
                const auto arguments = g.normInputsOf(id);
                for (size_t i = 0; i < arguments.size() && i < normPorts.size(); ++i)
                    addArgument(*target, normPorts[i], slotOf(gi, arguments[i]));
                d.calleeExit[slotOf(gi, id)] = d.slot(*target, target->exitNodeRef());
            }
        }
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                if (g.node(id)->kind != Kind::Call)
                    continue;
                const auto *target = targets.at(g, id);
                if (target == nullptr)
                    continue;
                const auto normPorts = target->normPorts();
                const auto arguments = g.normInputsOf(id);
                for (size_t i = 0; i < arguments.size() && i < normPorts.size(); ++i)
                    addArgument(*target, normPorts[i], slotOf(gi, arguments[i]));
                const auto withPorts = target->withPorts();
                const auto context   = g.withInputsOf(id);
                for (size_t j = 1; j < context.size() && j - 1 < withPorts.size(); ++j)
                    addArgument(*target, withPorts[j - 1], slotOf(gi, context[j]));
                d.calleeExit[slotOf(gi, id)] = d.slot(*target, target->exitNodeRef());
            }
        }
    }

    /// The value a port's caller passes: every site has to be a known one, and a graph a value can
    /// reach without a site (an escaped closure, a graph named as data) answers nothing.
    ValueSource portRule(const rt::GCGraph &g, size_t gi, Node port) const {
        if (&g == &root)
            return ValueSource::Unknown;
        if (targets.escapes(g))
            return ValueSource::Unknown;
        const auto slot = slotOf(gi, port);
        if (portArgs[slot].empty())
            return ValueSource::Unknown;
        return combine(portArgs[slot]);
    }

    void collectInnerPorts() {
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                if (g.node(id)->kind != Kind::Port || topPort[slotOf(gi, id)])
                    continue;
                Node owner  = rt::kInvalidNodeRef;
                auto region = g.nodeRegion(id);
                while (region != 0) {
                    const auto r    = g.view().region(region);
                    const auto kind = g.node(r.owner)->kind;
                    if (kind == Kind::Loop || kind == Kind::Each) {
                        owner = r.owner;
                        break;
                    }
                    region = r.parent;
                }
                if (owner == rt::kInvalidNodeRef)
                    continue;
                auto &slots      = innerArgs[slotOf(gi, id)];
                const auto outer = [&](Node value) {
                    auto r = g.nodeRegion(value);
                    while (r != 0) {
                        const auto entry = g.view().region(r);
                        if (entry.owner == owner)
                            return false;
                        r = entry.parent;
                    }
                    return true;
                };
                for (auto value : g.normInputsOf(owner))
                    if (outer(value))
                        slots.push_back(slotOf(gi, value));
                for (auto value : g.withInputsOf(owner))
                    if (outer(value))
                        slots.push_back(slotOf(gi, value));
            }
        }
    }

    ValueSource operRule(size_t gi, Node id) const {
        const auto &g        = graphOf(gi);
        const auto oper      = g.nodeBodyAs<rt::GCOperBody>(id)->oper;
        const auto args      = rt::kernelArgumentsOf(g, id);
        const auto allInputs = [&]() -> ValueSource {
            auto result = ValueSource::Constant;
            for (auto value : args.norm) {
                const auto s = at(gi, value);
                if (s == ValueSource::Unknown)
                    return ValueSource::Unknown;
                if (s == ValueSource::Host)
                    result = ValueSource::Host;
            }
            for (auto value : args.with) {
                const auto s = at(gi, value);
                if (s == ValueSource::Unknown)
                    return ValueSource::Unknown;
                if (s == ValueSource::Host)
                    result = ValueSource::Host;
            }
            return result;
        };
        if (!touchesNothing(oper)) {
            // A host effect's result is host-side when every value it reads is.
            for (auto value : args.norm)
                if (at(gi, value) == ValueSource::Unknown)
                    return ValueSource::Unknown;
            for (auto value : args.with)
                if (at(gi, value) == ValueSource::Unknown)
                    return ValueSource::Unknown;
            return ValueSource::Host;
        }
        if (const auto *recipe = operatorLowering(oper); recipe && recipe->supported()) {
            switch (recipe->kind) {
            case LoweringKind::StaticQuery:
                return ValueSource::Host;
            case LoweringKind::StaticShapeIndex: {
                const auto source = staticIndexSource(g, id, false);
                if (!source)
                    return ValueSource::Unknown;
                if (g.view().constantOf(*source))
                    return ValueSource::Constant;
                const auto *producer =
                    g.node(*source)->kind == Kind::Oper
                        ? operatorLowering(g.nodeBodyAs<rt::GCOperBody>(*source)->oper)
                        : nullptr;
                return producer && producer->kind == LoweringKind::StaticQuery &&
                               producer->opcode == "shape"
                           ? ValueSource::Host
                           : ValueSource::Unknown;
            }
            default:
                return ValueSource::Unknown;
            }
        }
        if (structuralOperator(oper)) {
            if (const auto read = transforms::memberReadOf(g, id)) {
                const auto *type = g.node(read->value)->dataType();
                if (type &&
                    (type->code() == ty::TypeCode::Tuple || type->code() == ty::TypeCode::Struct))
                    return at(gi, read->value);
                return ValueSource::Unknown; // reading an element computes on the array's elements
            }
            if (args.norm.empty())
                return ValueSource::Unknown;
            return allInputs();
        }
        const auto shape = rt::shapeOfOperator(oper);
        if (camel::ops::takesItsOperandAsItsType(shape)) {
            if (args.norm.empty())
                return ValueSource::Unknown;
            return allInputs();
        }
        if (shape == ops::OperShape::LengthOnly) {
            // A length is the extent of the array it names; it computes no element of it.
            if (args.norm.empty())
                return ValueSource::Unknown;
            return at(gi, args.norm.front());
        }
        if (shape != ops::OperShape::None)
            return ValueSource::Unknown;
        // An ordinary operation on host values, with no plan or control position of its own.
        if (!args.with.empty() || args.norm.empty())
            return ValueSource::Unknown;
        return allInputs();
    }

    void solveSources() {
        bool changed = true;
        while (changed) {
            changed = false;
            for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
                const auto &g = graphOf(gi);
                for (auto id : rt::liveNodesOf(g)) {
                    const auto slot    = slotOf(gi, id);
                    ValueSource answer = ValueSource::Unknown;
                    const auto *node   = g.node(id);
                    switch (node->kind) {
                    case Kind::Data:
                        answer =
                            g.view().constantOf(id) ? ValueSource::Constant : ValueSource::Unknown;
                        break;
                    case Kind::Port:
                        answer = topPort[slot] ? portRule(g, gi, id) : combine(innerArgs[slot]);
                        break;
                    case Kind::Pick:
                    case Kind::Gate: {
                        std::vector<uint32_t> slots;
                        for (auto value : g.normInputsOf(id))
                            slots.push_back(slotOf(gi, value));
                        answer = combine(slots);
                        break;
                    }
                    case Kind::Func:
                    case Kind::Call:
                        if (d.calleeExit[slot] != kNoSlot)
                            answer = d.source[d.calleeExit[slot]];
                        break;
                    case Kind::Bind:
                        break;
                    case Kind::Loop: {
                        std::vector<uint32_t> slots;
                        for (auto value : g.normInputsOf(id))
                            slots.push_back(slotOf(gi, value));
                        for (auto value : g.withInputsOf(id)) {
                            auto r = g.nodeRegion(value);
                            while (r != 0) {
                                const auto entry = g.view().region(r);
                                if (entry.owner == id)
                                    break;
                                r = entry.parent;
                            }
                            if (r == 0)
                                slots.push_back(slotOf(gi, value));
                        }
                        answer = combine(slots);
                        break;
                    }
                    case Kind::Each: {
                        std::vector<uint32_t> slots;
                        for (auto value : g.normInputsOf(id))
                            slots.push_back(slotOf(gi, value));
                        for (auto value : g.withInputsOf(id))
                            if (g.node(value)->kind != Kind::Port)
                                slots.push_back(slotOf(gi, value));
                        answer = combine(slots);
                        break;
                    }
                    case Kind::Oper:
                        answer = operRule(gi, id);
                        break;
                    default: {
                        const auto results = g.normInputsOf(id);
                        if (!results.empty()) {
                            std::vector<uint32_t> slots;
                            for (auto value : results)
                                slots.push_back(slotOf(gi, value));
                            answer = combine(slots);
                        }
                        break;
                    }
                    }
                    if (answer != d.source[slot]) {
                        // A value is never un-proven once proven: only the greatest answer counts.
                        if (static_cast<int>(answer) > static_cast<int>(d.source[slot])) {
                            d.source[slot] = answer;
                            changed        = true;
                        }
                    }
                }
            }
        }
    }

    uint8_t useOf(const rt::GCGraph &g, size_t gi, Node value, Node user) const {
        const auto kind = g.node(user)->kind;
        if (kind == Kind::Oper) {
            const auto oper = g.nodeBodyAs<rt::GCOperBody>(user)->oper;
            if (!touchesNothing(oper))
                return HostValues::Data::Effect;
            const auto args = rt::kernelArgumentsOf(g, user);
            for (size_t i = 0; i < args.norm.size(); ++i)
                if (args.norm[i] == value && planAttribute(oper, i))
                    return HostValues::Data::Gated;
            if (device[slotOf(gi, user)]) {
                return HostValues::Data::Escape;
            }
            return HostValues::Data::Transparent;
        }
        if (kind == Kind::Pick) {
            const auto inputs = g.normInputsOf(user);
            if (!inputs.empty() && inputs.front() == value)
                return HostValues::Data::Gated;
            return HostValues::Data::Transparent;
        }
        if (kind == Kind::Func || kind == Kind::Call || kind == Kind::Bind) {
            // An argument of a call answers to the callee's own use of its port: the link edge to
            // the port carries that answer, and the result the call escapes does not by itself
            // put its arguments on the device.
            const auto norm  = g.normInputsOf(user);
            const auto with  = g.withInputsOf(user);
            const bool found = std::find(norm.begin(), norm.end(), value) != norm.end() ||
                               std::find(with.begin(), with.end(), value) != with.end();
            if (found)
                return HostValues::Data::Argument;
        }
        if (device[slotOf(gi, user)])
            return HostValues::Data::Escape;
        return HostValues::Data::Transparent;
    }

    void link(uint32_t from, uint32_t to, uint8_t use) {
        if (from == kNoSlot || to == kNoSlot)
            return;
        d.edges.push_back({from, to, use});
    }

    std::vector<uint8_t> device;

    void buildEdges() {
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                for (auto user : g.view().successors(id, camel::graph::EdgeKind::Data))
                    link(slotOf(gi, id), slotOf(gi, user), useOf(g, gi, id, user));
            }
        }
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                const auto kind = g.node(id)->kind;
                if (kind != Kind::Func && kind != Kind::Bind) {
                    if (kind != Kind::Call)
                        continue;
                }
                const rt::GCGraph *target = kind == Kind::Call ? targets.at(g, id) : nullptr;
                if (kind != Kind::Call && graphs.callee)
                    target = dynamic_cast<const rt::GCGraph *>(graphs.callee(g, id));
                if (target == nullptr)
                    continue;
                const auto withPorts = target->withPorts();
                const auto context   = g.withInputsOf(id);
                if (kind == Kind::Bind) {
                    for (size_t j = 0; j < context.size() && j < withPorts.size(); ++j)
                        link(
                            slotOf(gi, context[j]),
                            d.slot(*target, withPorts[j]),
                            HostValues::Data::Transparent);
                    continue;
                }
                const auto begin = kind == Kind::Call ? 1u : 0u;
                for (size_t j = begin; j < context.size() && j - begin < withPorts.size(); ++j)
                    link(
                        slotOf(gi, context[j]),
                        d.slot(*target, withPorts[j - begin]),
                        HostValues::Data::Transparent);
                const auto normPorts = target->normPorts();
                const auto arguments = g.normInputsOf(id);
                for (size_t i = 0; i < arguments.size() && i < normPorts.size(); ++i)
                    link(
                        slotOf(gi, arguments[i]),
                        d.slot(*target, normPorts[i]),
                        HostValues::Data::Transparent);
            }
        }
        // The value a graph answers flows to the node that calls it.
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            const auto &g = graphOf(gi);
            for (auto id : rt::liveNodesOf(g)) {
                const auto kind = g.node(id)->kind;
                if (kind != Kind::Func && kind != Kind::Call)
                    continue;
                const auto exit = d.calleeExit[slotOf(gi, id)];
                if (exit != kNoSlot)
                    link(exit, slotOf(gi, id), HostValues::Data::Transparent);
            }
        }
        d.incoming.assign(d.total, {});
        for (uint32_t e = 0; e < d.edges.size(); ++e)
            d.incoming[d.edges[e].to].push_back(e);
    }
};

std::unique_ptr<HostValues::Data>
buildValues(const rt::ResourceOwner &graphs, const rt::GCGraph &root) {
    auto data   = std::make_unique<HostValues::Data>();
    data->owner = &graphs;
    data->root  = &root;
    for (const auto *g : rt::ownerGraphs(graphs)) {
        data->indexOf[g] = data->graphs.size();
        data->graphs.push_back(g);
    }
    data->offset.resize(data->graphs.size() + 1);
    uint32_t total = 0;
    for (size_t i = 0; i < data->graphs.size(); ++i) {
        data->offset[i] = total;
        total += static_cast<uint32_t>(data->graphs[i]->nodeCount());
    }
    data->offset[data->graphs.size()] = total;
    data->total                       = total;
    data->source.assign(total, ValueSource::Unknown);
    data->escaped.assign(total, 0);
    data->escapedEffect.assign(total, 0);

    Builder builder(*data, graphs, root);
    data->calleeExit.assign(total, kNoSlot);
    builder.topPort.assign(total, 0);
    builder.portArgs.assign(total, {});
    builder.innerArgs.assign(total, {});
    builder.index();
    builder.collectSites();
    builder.collectInnerPorts();
    builder.solveSources();
    return data;
}

} // namespace

HostValues::HostValues(const rt::ResourceOwner &graphs, const rt::GCGraph &root)
    : data_(buildValues(graphs, root)) {}

HostValues::~HostValues()                                 = default;
HostValues::HostValues(HostValues &&) noexcept            = default;
HostValues &HostValues::operator=(HostValues &&) noexcept = default;

ValueSource HostValues::source(const rt::GCGraph &graph, rt::gc_node_ref_t node) const {
    const auto slot = data_->slot(graph, node);
    return slot == kNoSlot ? ValueSource::Unknown : data_->source[slot];
}

void HostValues::classify(
    const std::function<bool(const rt::GCGraph &, rt::gc_node_ref_t)> &device,
    const std::function<bool(const rt::GCGraph &, rt::gc_node_ref_t)> &inScope) {
    Builder builder(*data_, *data_->owner, *data_->root);
    builder.device.assign(data_->total, 0);
    for (size_t gi = 0; gi < data_->graphs.size(); ++gi) {
        const auto &g = *data_->graphs[gi];
        for (auto id : rt::liveNodesOf(g)) {
            if (device && device(g, id))
                builder.device[data_->offset[gi] + static_cast<uint32_t>(id)] = 1;
        }
    }
    builder.buildEdges();

    const auto fromType = [&](uint32_t slot) -> const ty::Type * {
        const auto &d = *data_;
        for (size_t gi = 0; gi < d.graphs.size(); ++gi) {
            if (slot >= d.offset[gi] && slot < d.offset[gi + 1])
                return d.graphs[gi]->node(slot - d.offset[gi])->dataType();
        }
        return nullptr;
    };
    const auto inScopeOf = [&](uint32_t slot) -> bool {
        const auto &d = *data_;
        for (size_t gi = 0; gi < d.graphs.size(); ++gi)
            if (slot >= d.offset[gi] && slot < d.offset[gi + 1])
                return inScope &&
                       inScope(*d.graphs[gi], static_cast<rt::gc_node_ref_t>(slot - d.offset[gi]));
        return false;
    };
    std::vector<uint8_t> &escaped       = data_->escaped;
    std::vector<uint8_t> &escapedEffect = data_->escapedEffect;
    std::vector<uint32_t> queue;
    const auto mark = [&](std::vector<uint8_t> &set, uint32_t slot) {
        if (!set[slot]) {
            set[slot] = 1;
            queue.push_back(slot);
        }
    };

    // A host-proven value that reaches the device, a host effect that reads an array, or a host
    // effect outside every device scope (the host reading what the scope produced), is not a value
    // the host may compute for the scope.
    queue.clear();
    for (const auto &e : data_->edges) {
        if (e.use == Data::Escape) {
            mark(escaped, e.from);
        } else if (
            e.use == Data::Effect && (!scalarAggregate(fromType(e.from)) || !inScopeOf(e.to))) {
            mark(escaped, e.from);
        }
    }
    for (size_t head = 0; head < queue.size(); ++head) {
        const auto slot = queue[head];
        for (auto index : data_->incoming[slot]) {
            const auto &e = data_->edges[index];
            if (e.use == Data::Transparent)
                mark(escaped, e.from);
        }
    }
    // A computation on scalars may stay on the host only while what it feeds reads scalars: an
    // array element computation is the device's work even when its source is on the host, and a
    // value printed by the host outside the scope is the scope's result, not an observation.
    queue.clear();
    for (const auto &e : data_->edges) {
        if (e.use == Data::Escape || e.use == Data::Gated ||
            (e.use == Data::Effect && !inScopeOf(e.to)))
            mark(escapedEffect, e.from);
    }
    for (size_t head = 0; head < queue.size(); ++head) {
        const auto slot = queue[head];
        for (auto index : data_->incoming[slot]) {
            const auto &e = data_->edges[index];
            if (e.use == Data::Transparent && scalarAggregate(fromType(e.from)))
                mark(escapedEffect, e.from);
        }
    }
    data_->classified = true;
}

bool HostValues::staysHost(const rt::GCGraph &graph, rt::gc_node_ref_t node) const {
    if (!data_->classified)
        return false;
    const auto slot = data_->slot(graph, node);
    if (slot == kNoSlot)
        return false;
    if (data_->source[slot] != ValueSource::Unknown && !data_->escaped[slot])
        return true;
    const auto *record = graph.node(node);
    const auto *type   = record->dataType();
    if (!scalarAggregate(type))
        return false;
    if (record->kind == Kind::Oper) {
        const auto args = rt::kernelArgumentsOf(graph, node);
        for (auto value : args.norm)
            if (!readable(graph.node(value)->dataType()))
                return false;
        for (auto value : args.with)
            if (!readable(graph.node(value)->dataType()))
                return false;
    }
    return !data_->escapedEffect[slot];
}

} // namespace camel::tiles
