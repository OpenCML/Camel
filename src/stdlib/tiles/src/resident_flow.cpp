// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Follow device leaves through value transport, then locate host element observations.

#include "tiles/internal/resident_flow.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "tiles/device.h"
#include "tiles/internal/adam_decomposition.h"
#include "tiles/internal/closure_targets.h"
#include "tiles/internal/lowering.h"
#include "tiles/internal/placement.h"
#include "tiles/internal/tree_transfer.h"

#include <algorithm>
#include <array>
#include <ranges>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::tiles {
namespace {
namespace rt = runtime;
namespace ty = core::type;
using Node   = rt::gc_node_ref_t;
using Kind   = rt::GCNodeKind;
using Field  = std::optional<size_t>;
using Path   = std::vector<size_t>;

struct Facts {
    std::set<Path> arrays;
    std::set<std::pair<Path, const rt::GCGraph *>> functions;
};
struct Value {
    const rt::GCGraph *graph;
    Node node;
};
struct Edge {
    Value input, output;
    Field select, place;
    enum Action { Forward, PackAdam, UnpackAdam } action = Forward;
};

bool aggregate(ty::Type *type) {
    return type && (type->code() == ty::TypeCode::Tuple || type->code() == ty::TypeCode::Struct);
}

void arrayLeaves(ty::Type *type, Path path, std::set<Path> &out) {
    if (deviceArrayType(type)) {
        out.insert(std::move(path));
        return;
    }
    if (!aggregate(type))
        return;
    const bool tuple   = type->code() == ty::TypeCode::Tuple;
    const size_t count = tuple ? static_cast<ty::TupleType *>(type)->size()
                               : static_cast<ty::StructType *>(type)->size();
    for (size_t field = 0; field < count; ++field) {
        path.push_back(field);
        arrayLeaves(
            tuple ? static_cast<ty::TupleType *>(type)->typeAt(field)
                  : static_cast<ty::StructType *>(type)->typeAt(field),
            path,
            out);
        path.pop_back();
    }
}

// A sequence a host value holds as a sequence of elements: a stream, or an array that is not
// one tensor block of its own. A fact path of such a value names the element.
ty::Type *elementTypeOf(ty::Type *type) {
    if (!type)
        return nullptr;
    if (type->code() == ty::TypeCode::Stream)
        return static_cast<ty::StreamType *>(type)->elemType();
    if (type->code() == ty::TypeCode::Array && !deviceArrayType(type))
        return static_cast<ty::ArrayType *>(type)->elemType();
    return nullptr;
}

Field memberIndex(const rt::GCGraph &graph, const transforms::MemberRead &read) {
    const auto *node = graph.node(read.value);
    auto *type       = node ? node->dataType() : nullptr;
    if (!type)
        return std::nullopt;
    if (read.kind == rt::MemberKind::TupleIndex && type->code() == ty::TypeCode::Tuple &&
        read.place < static_cast<ty::TupleType *>(type)->size())
        return read.place;
    if (read.kind == rt::MemberKind::StructKey && type->code() == ty::TypeCode::Struct)
        return static_cast<ty::StructType *>(type)->findField(read.key);
    return std::nullopt;
}

Node returnedValue(const rt::GCGraph &graph) {
    const auto *type = graph.funcType();
    if (!type || !type->hasExitType() || type->exitType() == ty::Type::Void() ||
        graph.returnKind() == rt::GCReturnKind::None)
        return rt::kInvalidNodeRef;
    return rt::valueBehindGates(graph, graph.returnNodeRef());
}

std::array<Node, 3> returns(const rt::GCGraph &graph) {
    std::array candidates{graph.outputNodeRef(), graph.exitNodeRef(), graph.returnNodeRef()};
    const auto value = returnedValue(graph);
    for (auto &ref : candidates)
        if (value == rt::kInvalidNodeRef || rt::valueBehindGates(graph, ref) != value)
            ref = rt::kInvalidNodeRef;
    return candidates;
}

bool inIndependentRound(const rt::GCGraph &graph, Node node) {
    if (node == rt::kInvalidNodeRef)
        return false;
    auto region = graph.nodeRegion(node);
    while (region != 0) {
        const auto *current = graph.region(region);
        if (!current)
            return true;
        if (current->kind == rt::GCRegionKind::EachBody ||
            current->kind == rt::GCRegionKind::EachCond ||
            current->kind == rt::GCRegionKind::EachKey)
            return true;
        region = current->parent;
    }
    return false;
}

class Analysis {
  public:
    Analysis(
        const rt::ResourceOwner &owner, const rt::GCGraph &root,
        std::span<const BlockCaptureInputs> captures)
        : owner_(owner), root_(root), captures_(captures),
          targets_(owner, root, ClosureTargetScope::GraphDependencies) {
        const auto *start = rt::ownerGraphById(owner, root.id());
        const auto graphs = rt::ownerReachableGraphs(owner, start != nullptr ? start : &root);
        for (const auto *graph : graphs)
            facts_.emplace(graph, std::vector<Facts>(graph->nodeCount()));
        for (const auto *graph : graphs)
            for (auto id : rt::liveNodesOf(*graph))
                addNode(*graph, id);
    }

    std::optional<std::vector<BlockObservation>> solve();

  private:
    void addNode(const rt::GCGraph &graph, Node id);
    bool addCall(const rt::GCGraph &graph, Node id);
    void addLoop(const rt::GCGraph &graph, Node id);
    std::vector<Node> hostCapturesFor(const BlockObservation &observation);
    void observe(Value input, Node reader, rt::PortRole role) {
        if (input.node != rt::kInvalidNodeRef)
            observers_.push_back({input.graph, input.node, reader, role});
    }
    void edge(
        Value in, Value out, Field select = {}, Field place = {},
        Edge::Action action = Edge::Forward) {
        if (in.node != rt::kInvalidNodeRef && out.node != rt::kInvalidNodeRef)
            edges_.push_back({in, out, select, place, action});
    }
    Facts &at(Value v) { return facts_.at(v.graph).at(v.node); }
    bool propagate(const Edge &edge);

    const rt::ResourceOwner &owner_;
    const rt::GCGraph &root_;
    std::span<const BlockCaptureInputs> captures_;
    ClosureTargets targets_;
    std::unordered_map<const rt::GCGraph *, std::vector<Facts>> facts_;
    std::vector<Edge> edges_;
    std::vector<BlockObservation> observers_;
    std::vector<const rt::GCGraph *> observedCallees_;
    bool bounded_ = true;
};

std::vector<Node> Analysis::hostCapturesFor(const BlockObservation &observation) {
    const auto &graph  = *observation.graph;
    const Node closure = observation.value, reader = observation.reader;
    if (reader == rt::kInvalidNodeRef || graph.node(reader)->kind != Kind::Oper ||
        graph.node(closure)->kind != Kind::Bind ||
        graph.nodeRegion(closure) != graph.nodeRegion(reader) || closure == graph.outputNodeRef() ||
        closure == graph.exitNodeRef() || closure == graph.returnNodeRef())
        return {};
    for (uint32_t region = 1; region < graph.regionCount(); ++region)
        if (graph.region(region)->result == closure)
            return {};
    const auto oper   = graph.nodeBodyAs<rt::GCOperBody>(reader)->oper;
    const auto traits = core::OperatorTable::instance().find(oper);
    if (!traits || !traits->callsGraphs || traits->readsGraphs)
        return {};
    const auto &view = graph.view();
    using camel::graph::EdgeKind;
    using camel::graph::PortGroup;
    const bool normal = observation.role == rt::PortRole::Normal;
    const auto direct = view.users(closure, normal ? PortGroup::Normal : PortGroup::Context);
    const auto other  = view.users(closure, normal ? PortGroup::Context : PortGroup::Normal);
    if (direct.size() != 1 || direct.front() != reader || !other.empty() ||
        !view.successors(closure, EdgeKind::Sync).empty() ||
        !view.successors(closure, EdgeKind::Order).empty())
        return {};

    auto bind = rt::bindOf(graph, closure);
    if (!bind || !view.predecessors(closure, EdgeKind::Sync).empty() ||
        !view.predecessors(closure, EdgeKind::Order).empty())
        return {};
    const auto *callee    = rt::ownerGraphById(owner_, bind->target);
    const auto &functions = at({&graph, closure}).functions;
    if (!callee || !facts_.contains(callee) || functions.size() != 1 ||
        !functions.begin()->first.empty() || functions.begin()->second != callee ||
        bind->captures.size() != callee->closureNodes().size())
        return {};

    // Marking the callback return must not affect another value bound to the same graph.
    for (const auto &[owner, _] : facts_)
        for (const auto id : rt::liveNodesOf(*owner)) {
            const auto kind = owner->node(id)->kind;
            if ((kind == Kind::Data && owner->staticFunctionGraphOf(id).graph == callee) ||
                (kind == Kind::Bind && (owner != &graph || id != closure) &&
                 owner->calleeIdOf(id) == callee->id()))
                return {};
            if ((kind == Kind::Func || kind == Kind::Call) &&
                (targets_.at(*owner, id) == callee || calleeGraphOf(owner_, *owner, id) == callee))
                return {};
        }

    const auto override = std::ranges::find_if(captures_, [&](const auto &entry) {
        return entry.graph == &graph && entry.capture == closure;
    });
    if (override != captures_.end())
        bind->captures = override->inputs;
    std::vector<Node> captures;
    for (const auto input : bind->captures) {
        if (at({&graph, input}).arrays.empty())
            continue;
        auto *type       = graph.node(input)->dataType();
        const auto *host = blockDownloadType(type);
        if (!host || !host->equals(type) || graph.nodeRegion(input) != graph.nodeRegion(reader))
            return {};
        if (std::ranges::find(captures, input) == captures.end())
            captures.push_back(input);
    }
    if (captures.empty())
        return {};

    // The reader's private host closure must use the value captured by the original BIND.
    // An interfering alias writer may fall between constructing that value and reading it.
    for (const auto id : rt::liveNodesOf(graph)) {
        if (id == reader || id == closure || rt::orderedBefore(graph, id, closure) ||
            rt::orderedBefore(graph, reader, id))
            continue;
        for (const auto &access : rt::resourcesOf(owner_, graph, id).accesses) {
            using namespace core::sem;
            if (writes(access.mode) &&
                (access.resource.cls == ResourceClass::Object ||
                 access.resource.cls == ResourceClass::Unknown) &&
                (access.anyValue || access.value == rt::kInvalidNodeRef ||
                 std::ranges::any_of(captures, [&](Node capture) {
                     return rt::mayAlias(owner_, graph, capture, access.value);
                 })))
                return {};
        }
    }
    return captures;
}

bool Analysis::addCall(const rt::GCGraph &graph, Node id) {
    const auto *callee = targets_.at(graph, id);
    if (!callee)
        callee = calleeGraphOf(owner_, graph, id);
    if (!callee || !facts_.contains(callee))
        return false;
    const auto refuseCall = [&] {
        observedCallees_.push_back(callee);
        return false;
    };
    if (placementOf(graph.view(), id).fact == "host" ||
        bodyPlacementOf(callee->view()).fact == "host")
        return refuseCall();
    const auto norm     = graph.normInputsOf(id);
    auto with           = graph.withInputsOf(id);
    const bool indirect = graph.node(id)->kind == Kind::Call;
    if (indirect && with.empty())
        return refuseCall();
    const auto closure = indirect ? with.front() : rt::kInvalidNodeRef;
    if (indirect)
        with = with.subspan(1);
    // A direct call hands the captures as trailing context arguments, after the declared `with`
    // ones; an indirect call reads them from the value's closure tuple.
    const size_t calleeWiths     = callee->withPorts().size();
    const size_t calleeCaptures  = callee->closureNodes().size();
    const size_t expectedContext = indirect ? calleeWiths : calleeWiths + calleeCaptures;
    if (norm.size() != callee->normPorts().size() || with.size() != expectedContext)
        return refuseCall();
    for (size_t i = 0; i < norm.size(); ++i)
        edge({&graph, norm[i]}, {callee, callee->normPorts()[i]});
    for (size_t i = 0; i < calleeWiths; ++i)
        edge({&graph, with[i]}, {callee, callee->withPorts()[i]});
    if (indirect)
        for (size_t i = 0; i < calleeCaptures; ++i)
            edge({&graph, closure}, {callee, callee->closureNodes()[i]}, i);
    else
        for (size_t i = 0; i < calleeCaptures; ++i)
            edge({&graph, with[calleeWiths + i]}, {callee, callee->closureNodes()[i]}, i);
    edge({callee, returnedValue(*callee)}, {&graph, id});
    return true;
}

void Analysis::addLoop(const rt::GCGraph &graph, Node id) {
    const rt::LoopView loop(graph, id);
    if (const auto iterable = loop.iterable()) {
        // A round takes the element of the sequence it iterates, and the element of a sequence
        // value is what the sequence's facts name. An array that is one tensor block is a device
        // value of its own: iterating it on the host reads the block back.
        const auto element = loop.bodyElementParam();
        if (element && elementTypeOf(graph.node(*iterable)->dataType()))
            edge({&graph, *iterable}, {&graph, *element});
        else
            observe({&graph, *iterable}, id, rt::PortRole::Normal);
    }
    // The loop's value hands out its state. A value that delivers a stream hands out its
    // positions: the state itself, or the field of the tuple those positions make.
    auto *valueType   = graph.node(id)->dataType();
    auto *streamValue = valueType && valueType->code() == ty::TypeCode::Stream
                            ? static_cast<ty::StreamType *>(valueType)
                            : nullptr;
    auto *element     = streamValue ? streamValue->elemType() : nullptr;
    bool wholeState   = element && element->code() == ty::TypeCode::Tuple &&
                        static_cast<ty::TupleType *>(element)->size() == loop.stateCount();
    for (size_t i = 0; wholeState && i < loop.stateCount(); ++i)
        wholeState = static_cast<ty::TupleType *>(element)->typeAt(i)->equals(loop.stateType(i));
    std::vector<Field> statePlace(loop.stateCount());
    std::vector<bool> stateCarried(loop.stateCount(), false);
    for (size_t i = 0; i < loop.stateCount(); ++i) {
        if (!streamValue) {
            stateCarried[i] = true;
            statePlace[i]   = loop.valueIsTuple() ? Field(i) : std::nullopt;
        } else if (wholeState) {
            stateCarried[i] = true;
            statePlace[i]   = i;
        } else if (element && element->equals(loop.stateType(i))) {
            stateCarried[i] = true;
        }
    }
    for (size_t i = 0; i < loop.stateCount(); ++i) {
        const Field stateOfBody = loop.valueIsTuple() ? Field(i) : std::nullopt;
        const Value body{&graph, loop.nextState()};
        const Value initial{&graph, loop.initialState(i)};
        const Value port{&graph, loop.bodyStateParam(i)};
        edge(initial, port);
        edge(body, port, stateOfBody);
        if (loop.condRegion()) {
            const Value condition{&graph, loop.condStateParam(i)};
            edge(initial, condition);
            edge(body, condition, stateOfBody);
        }
        if (stateCarried[i]) {
            edge(initial, {&graph, id}, {}, statePlace[i]);
            edge(body, {&graph, id}, statePlace[i], statePlace[i]);
        }
    }
    // A slot the loop collects holds the elements its rounds gave it, so the array there carries
    // what those elements carry. A round that hands out a run gives the slot the run, and the
    // value delivers the run's elements.
    for (size_t c = 0; c < loop.collectionCount(); ++c) {
        const Field field = loop.collectionValueIndex(c);
        if (streamValue)
            edge({&graph, loop.nextState()}, {&graph, id}, field, std::nullopt);
        else
            edge({&graph, loop.nextState()}, {&graph, id}, field, field);
    }
}

void Analysis::addNode(const rt::GCGraph &graph, Node id) {
    const auto *node = graph.node(id);
    const auto norm  = graph.normInputsOf(id);
    const auto with  = graph.withInputsOf(id);
    const Value out{&graph, id};
    if (node->kind == Kind::Data) {
        if (const auto *target = graph.staticFunctionGraphOf(id).graph;
            target != nullptr && rt::ownerHolds(owner_, *target))
            at(out).functions.emplace(Path{}, target);
        return;
    }
    if (node->kind == Kind::Loop) {
        addLoop(graph, id);
        return;
    }
    if ((node->kind == Kind::Func || node->kind == Kind::Call) && addCall(graph, id))
        return;
    if (node->kind == Kind::Gate) {
        edge({&graph, rt::forwardedInputOf(graph, id)}, out);
        return;
    }
    if (node->kind == Kind::Pick) {
        if (!norm.empty())
            observe({&graph, norm.front()}, id, rt::PortRole::Normal);
        for (auto key : with)
            observe({&graph, key}, id, rt::PortRole::Context);
        for (auto arm : graph.view().armResultsOf(id))
            edge({&graph, arm}, out);
        return;
    }
    if (const auto read = transforms::memberReadOf(graph, id)) {
        if (const auto field = memberIndex(graph, *read)) {
            edge({&graph, read->value}, out, field);
            return;
        }
    }
    if (auto bind = rt::bindOf(graph, id)) {
        const auto *target = rt::ownerGraphById(owner_, bind->target);
        if (target)
            at(out).functions.emplace(Path{}, target);
        const auto replacement = std::ranges::find_if(captures_, [&](const auto &entry) {
            return entry.graph == &graph && entry.capture == id;
        });
        const auto &values = replacement == captures_.end() ? bind->captures : replacement->inputs;
        const auto ports =
            target && facts_.contains(target) ? target->closureNodes() : std::span<const Node>{};
        for (size_t i = 0; i < values.size(); ++i) {
            edge({&graph, values[i]}, out, {}, i);
            // The binding fixes its target even when an invocation through the function value
            // does not resolve to one graph. Its captured blocks can reach that graph's readers.
            if (i < ports.size())
                edge({&graph, values[i]}, {target, ports[i]});
        }
        return;
    }
    if (auto fill = transforms::fillPayloadOf(graph, id)) {
        if (aggregate(node->dataType()) && fill->slots.size() == fill->values.size() &&
            !norm.empty() &&
            std::ranges::all_of(fill->slots, [](auto slot) { return slot >= 0; })) {
            edge({&graph, norm.front()}, out);
            for (size_t i = 0; i < fill->values.size(); ++i)
                edge({&graph, fill->values[i]}, out, {}, static_cast<size_t>(fill->slots[i]));
            return;
        }
    }
    std::vector<Node> carried;
    if (node->kind == Kind::Oper) {
        const auto oper = graph.nodeBodyAs<rt::GCOperBody>(id)->oper;
        const auto uri  = core::OperatorTable::instance().uri(oper);
        if (uri == "tiles:exec_block" || uri == "tiles:retain_block") {
            arrayLeaves(node->dataType(), {}, at(out).arrays);
            return;
        }
        if (uri == "tiles:download_block")
            return;
        if (classifyAdamOperator(oper) == AdamOperator::HostMetadata && norm.size() >= 2) {
            const bool pack = node->dataType()->code() != ty::TypeCode::Tuple;
            edge(
                {&graph, norm[pack ? 0 : 1]},
                out,
                {},
                {},
                pack ? Edge::PackAdam : Edge::UnpackAdam);
            if (pack && norm.size() == 3)
                edge({&graph, norm[2]}, out, {}, {}, Edge::PackAdam);
            return;
        }
        if (const auto *recipe = operatorLowering(oper);
            recipe && recipe->kind == LoweringKind::StaticQuery)
            return;
        const auto shape = rt::shapeOfOperator(oper);
        if (!norm.empty() &&
            (shape == camel::ops::OperShape::Entering || shape == camel::ops::OperShape::Refining ||
             (shape == camel::ops::OperShape::Conversion &&
              node->dataType()->equals(graph.node(norm.front())->dataType())))) {
            edge({&graph, norm.front()}, out);
            return;
        }
        // A length or the presence of an element reads no element of its operand, and the last
        // element is the one that is read: what the operand's elements carry goes on to the
        // value that read gives. A tensor array is one device block: its elements are read on
        // the host only when the block is read back.
        if (!norm.empty() && (shape == camel::ops::OperShape::Emptiness ||
                              shape == camel::ops::OperShape::LengthOnly))
            return;
        if (!norm.empty() && shape == camel::ops::OperShape::LastElement) {
            if (elementTypeOf(graph.node(norm.front())->dataType()))
                edge({&graph, norm.front()}, out);
            else
                observe({&graph, norm.front()}, id, rt::PortRole::Normal);
            return;
        }
        // An operator that builds a sequence out of elements, or out of sequences of those
        // elements, hands on what those operands' elements carry.
        if (auto *sequenceElement = elementTypeOf(node->dataType())) {
            const auto carries = [&](Node input) {
                auto *inputType = graph.node(input)->dataType();
                return inputType &&
                       (inputType->equals(node->dataType()) || inputType->equals(sequenceElement));
            };
            for (auto input : norm)
                if (carries(input)) {
                    edge({&graph, input}, out);
                    carried.push_back(input);
                }
            for (auto input : with)
                if (carries(input)) {
                    edge({&graph, input}, out);
                    carried.push_back(input);
                }
        }
    }
    for (auto input : norm)
        if (std::ranges::find(carried, input) == carried.end())
            observe({&graph, input}, id, rt::PortRole::Normal);
    for (auto input : with)
        if (std::ranges::find(carried, input) == carried.end())
            observe({&graph, input}, id, rt::PortRole::Context);
}

bool Analysis::propagate(const Edge &edge) {
    // A recurrence edge may point back into the same set. Snapshot its input before insertion.
    const auto input = at(edge.input);
    auto &output     = at(edge.output);
    if (edge.action == Edge::PackAdam)
        return !input.arrays.empty() && output.arrays.insert(Path{}).second;
    if (edge.action == Edge::UnpackAdam) {
        const auto previous = output.arrays.size();
        if (input.arrays.contains(Path{})) {
            auto *type = edge.output.graph->node(edge.output.node)->dataType();
            if (!type || type->code() != ty::TypeCode::Tuple) {
                bounded_ = false;
                return false;
            }
            const auto *layout = static_cast<ty::TupleType *>(type);
            if (layout->size() != 3 && layout->size() != 5) {
                bounded_ = false;
                return false;
            }
            arrayLeaves(layout->typeAt(0), {0}, output.arrays);
            if (layout->size() == 5)
                arrayLeaves(layout->typeAt(3), {3}, output.arrays);
        }
        return output.arrays.size() != previous;
    }
    const auto map = [&](const Path &path) -> std::optional<Path> {
        if (edge.select && (path.empty() || path.front() != *edge.select))
            return std::nullopt;
        if (edge.place && !edge.select && path.size() >= 64) {
            bounded_ = false;
            return std::nullopt;
        }
        Path result;
        if (edge.place)
            result.push_back(*edge.place);
        result.insert(result.end(), path.begin() + (edge.select ? 1 : 0), path.end());
        return result;
    };
    bool changed = false;
    for (const auto &path : input.arrays)
        if (auto mapped = map(path))
            changed |= output.arrays.insert(std::move(*mapped)).second;
    for (const auto &[path, target] : input.functions)
        if (auto mapped = map(path))
            changed |= output.functions.emplace(std::move(*mapped), target).second;
    return changed;
}

std::optional<std::vector<BlockObservation>> Analysis::solve() {
    // Each supported transport edge only inserts a field path. The cap also
    // catches malformed recurrences whose result encodes a growing field tree.
    const auto budget = std::max<size_t>(64, edges_.size() + 1);
    size_t pass       = 0;
    for (bool changed = true; changed;) {
        if (++pass > budget)
            return std::nullopt;
        changed = false;
        for (const auto &transfer : edges_)
            changed |= propagate(transfer);
        if (!bounded_)
            return std::nullopt;
    }

    observedCallees_.push_back(&root_);
    std::unordered_set<const rt::GCGraph *> hostReturns;
    for (const auto *graph : observedCallees_)
        if (hostReturns.insert(graph).second)
            for (auto value : returns(*graph))
                observe({graph, value}, rt::kInvalidNodeRef, rt::PortRole::Normal);
    for (size_t i = 0; i < observers_.size(); ++i) {
        const auto entry = observers_[i];
        for (const auto &[path, target] : at({entry.graph, entry.value}).functions) {
            if (facts_.contains(target) && hostReturns.insert(target).second)
                for (auto value : returns(*target))
                    observe({target, value}, rt::kInvalidNodeRef, rt::PortRole::Normal);
        }
    }
    std::vector<BlockObservation> result;
    std::set<std::tuple<const rt::GCGraph *, Node, Node, rt::PortRole>> emitted;
    for (auto entry : observers_) {
        if (at({entry.graph, entry.value}).arrays.empty())
            continue;
        if (inIndependentRound(*entry.graph, entry.reader) ||
            inIndependentRound(*entry.graph, entry.value))
            return std::nullopt;
        auto *type       = entry.graph->node(entry.value)->dataType();
        const auto *host = blockDownloadType(type);
        if (!host || !host->equals(type)) {
            entry.hostCaptures = hostCapturesFor(entry);
            if (entry.hostCaptures.empty())
                return std::nullopt;
        }
        if (emitted.emplace(entry.graph, entry.value, entry.reader, entry.role).second)
            result.push_back(entry);
    }
    return result;
}

} // namespace

std::optional<std::vector<BlockObservation>> planBlockObservations(
    const rt::ResourceOwner &graphs, const rt::GCGraph &root,
    std::span<const BlockCaptureInputs> captures) {
    const auto *version = rt::ownerGraphById(graphs, root.id());
    return version ? Analysis(graphs, *version, captures).solve() : std::nullopt;
}

} // namespace camel::tiles
