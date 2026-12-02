// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Follow device leaves through value transport, then locate host element observations.

#include "tiles/internal/resident_flow.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/oper_shape.h"
#include "camel/runtime/reachable.h"
#include "src/stdlib/transforms/node_operator.h"
#include "tiles/device.h"
#include "tiles/internal/adam_decomposition.h"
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

Field memberIndex(const rt::GCGraph &graph, const transforms::MemberRead &read) {
    const auto *node = graph.node(read.value);
    auto *type       = node ? node->dataType() : nullptr;
    if (!type)
        return std::nullopt;
    if (read.kind == rt::GCAccsKind::TupleIndex && type->code() == ty::TypeCode::Tuple &&
        read.place < static_cast<ty::TupleType *>(type)->size())
        return read.place;
    if (read.kind == rt::GCAccsKind::StructKey && type->code() == ty::TypeCode::Struct)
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
            current->kind == rt::GCRegionKind::EachCond)
            return true;
        region = current->parent;
    }
    return false;
}

const rt::GCGraph *
functionAt(const rt::Program &program, Value value, Path fields = {}, size_t depth = 0);

const rt::GCGraph *calleeAt(const rt::Program &program, Value call, size_t depth = 0) {
    if (depth >= 64)
        return nullptr;
    if (const auto *direct = calleeGraphOf(program, *call.graph, call.node))
        return program.graph(direct->id());
    if (call.graph->node(call.node)->kind != Kind::Call)
        return nullptr;
    const auto inputs = call.graph->withInputsOf(call.node);
    return inputs.empty() ? nullptr
                          : functionAt(program, {call.graph, inputs.front()}, {}, depth + 1);
}

const rt::GCGraph *functionAt(const rt::Program &program, Value value, Path fields, size_t depth) {
    if (value.node == rt::kInvalidNodeRef || depth >= 64)
        return nullptr;
    const auto &graph = *value.graph;
    const auto *node  = graph.node(value.node);
    const auto norm   = graph.normInputsOf(value.node);
    if (node->kind == Kind::Gate)
        return functionAt(
            program,
            {&graph, rt::forwardedInputOf(graph, value.node)},
            std::move(fields),
            depth + 1);
    if (const auto read = transforms::memberReadOf(graph, value.node)) {
        const auto field = memberIndex(graph, *read);
        if (!field)
            return nullptr;
        fields.insert(fields.begin(), *field);
        return functionAt(program, {&graph, read->value}, std::move(fields), depth + 1);
    }
    if (const auto fill = transforms::fillPayloadOf(graph, value.node)) {
        if (fill->fillKind == rt::GCFillKind::FunctionClosure && fields.empty() && !norm.empty())
            return functionAt(program, {&graph, norm.front()}, {}, depth + 1);
        if (!fields.empty() && fill->slots.size() == fill->values.size()) {
            const auto field = std::ranges::find_if(fill->slots, [&](auto slot) {
                return slot >= 0 && static_cast<size_t>(slot) == fields.front();
            });
            if (field != fill->slots.end()) {
                fields.erase(fields.begin());
                return functionAt(
                    program,
                    {&graph, fill->values[field - fill->slots.begin()]},
                    std::move(fields),
                    depth + 1);
            }
        }
        return nullptr;
    }
    if (node->kind == Kind::Func || node->kind == Kind::Call) {
        const auto *callee = calleeAt(program, value, depth + 1);
        if (callee)
            return functionAt(
                program,
                {callee, returnedValue(*callee)},
                std::move(fields),
                depth + 1);
    }
    if (node->kind == Kind::Data && fields.empty()) {
        const auto target = graph.staticFunctionGraphOf(value.node);
        if (target.hasGraph())
            return program.graph(target.graph);
    }
    return nullptr;
}

class Analysis {
  public:
    Analysis(
        const rt::Program &program, const rt::GCGraph &root,
        std::span<const BlockCaptureInputs> captures)
        : program_(program), root_(root), captures_(captures) {
        const auto graphs = rt::collectReachableGraphs(program, program.graph(root.id()));
        for (auto *graph : graphs)
            facts_.emplace(graph, std::vector<Facts>(graph->nodeCount()));
        for (auto *graph : graphs)
            for (auto id : rt::liveNodesOf(*graph))
                addNode(*graph, id);
    }

    std::optional<std::vector<BlockObservation>> solve();

  private:
    void addNode(const rt::GCGraph &graph, Node id);
    bool addCall(const rt::GCGraph &graph, Node id);
    void addLoop(const rt::GCGraph &graph, Node id);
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

    const rt::Program &program_;
    const rt::GCGraph &root_;
    std::span<const BlockCaptureInputs> captures_;
    std::unordered_map<const rt::GCGraph *, std::vector<Facts>> facts_;
    std::vector<Edge> edges_;
    std::vector<BlockObservation> observers_;
    std::vector<Value> collected_;
    std::vector<const rt::GCGraph *> observedCallees_;
    bool bounded_ = true;
};

bool Analysis::addCall(const rt::GCGraph &graph, Node id) {
    const auto *callee = calleeAt(program_, {&graph, id});
    if (!callee || !facts_.contains(callee))
        return false;
    const auto refuseCall = [&] {
        observedCallees_.push_back(callee);
        return false;
    };
    if (placementOf(graph.view(), id).fact == "cpu" ||
        bodyPlacementOf(callee->view()).fact == "cpu")
        return refuseCall();
    const auto norm     = graph.normInputsOf(id);
    auto with           = graph.withInputsOf(id);
    const bool indirect = graph.node(id)->kind == Kind::Call;
    if (indirect && with.empty())
        return refuseCall();
    const auto closure = indirect ? with.front() : rt::kInvalidNodeRef;
    if (indirect)
        with = with.subspan(1);
    if (norm.size() != callee->normPorts().size() || with.size() != callee->withPorts().size() ||
        (!indirect && !callee->closureNodes().empty()))
        return refuseCall();
    for (size_t i = 0; i < norm.size(); ++i)
        edge({&graph, norm[i]}, {callee, callee->normPorts()[i]});
    for (size_t i = 0; i < with.size(); ++i)
        edge({&graph, with[i]}, {callee, callee->withPorts()[i]});
    if (indirect)
        for (size_t i = 0; i < callee->closureNodes().size(); ++i)
            edge({&graph, closure}, {callee, callee->closureNodes()[i]}, i);
    edge({callee, returnedValue(*callee)}, {&graph, id});
    return true;
}

void Analysis::addLoop(const rt::GCGraph &graph, Node id) {
    const rt::LoopView loop(graph, id);
    if (const auto iterable = loop.iterable())
        observe({&graph, *iterable}, id, rt::PortRole::Normal);
    for (size_t i = 0; i < loop.stateCount(); ++i) {
        const Field field = loop.valueIsTuple() ? Field(i) : std::nullopt;
        const Value body{&graph, loop.nextState()};
        const Value initial{&graph, loop.initialState(i)};
        const Value port{&graph, loop.bodyStateParam(i)};
        edge(initial, port);
        edge(body, port, field);
        if (loop.condRegion()) {
            const Value condition{&graph, loop.condStateParam(i)};
            edge(initial, condition);
            edge(body, condition, field);
        }
        edge(initial, {&graph, id}, {}, field);
        edge(body, {&graph, id}, field, field);
    }
    if (loop.collectionCount())
        collected_.push_back({&graph, id});
}

void Analysis::addNode(const rt::GCGraph &graph, Node id) {
    const auto *node = graph.node(id);
    const auto norm  = graph.normInputsOf(id);
    const auto with  = graph.withInputsOf(id);
    const Value out{&graph, id};
    if (node->kind == Kind::Data) {
        if (const auto *target = functionAt(program_, out))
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
    if (node->kind == Kind::Join) {
        for (auto arm : with)
            edge({&graph, arm}, out);
        return;
    }
    if (const auto read = transforms::memberReadOf(graph, id)) {
        if (const auto field = memberIndex(graph, *read)) {
            edge({&graph, read->value}, out, field);
            return;
        }
    }
    if (auto fill = transforms::fillPayloadOf(graph, id)) {
        if (fill->fillKind == rt::GCFillKind::FunctionClosure) {
            const auto replacement = std::ranges::find_if(captures_, [&](const auto &entry) {
                return entry.graph == &graph && entry.capture == id;
            });
            if (replacement != captures_.end())
                fill->values = replacement->inputs;
        }
        if ((aggregate(node->dataType()) || fill->fillKind == rt::GCFillKind::FunctionClosure) &&
            fill->slots.size() == fill->values.size() && !norm.empty() &&
            std::ranges::all_of(fill->slots, [](auto slot) { return slot >= 0; })) {
            edge({&graph, norm.front()}, out);
            for (size_t i = 0; i < fill->values.size(); ++i)
                edge({&graph, fill->values[i]}, out, {}, static_cast<size_t>(fill->slots[i]));
            return;
        }
    }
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
    }
    for (auto input : norm)
        observe({&graph, input}, id, rt::PortRole::Normal);
    for (auto input : with)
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
            if (!type || type->code() != ty::TypeCode::Tuple ||
                static_cast<ty::TupleType *>(type)->size() != 3) {
                bounded_ = false;
                return false;
            }
            arrayLeaves(static_cast<ty::TupleType *>(type)->typeAt(0), {0}, output.arrays);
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
    for (const auto value : collected_) {
        const rt::LoopView loop(*value.graph, value.node);
        const auto &facts    = at({value.graph, loop.nextState()});
        const auto collected = [&](const Path &path) {
            return !path.empty() && path.front() >= loop.stateCount();
        };
        if (std::ranges::any_of(facts.arrays, collected) ||
            std::ranges::any_of(facts.functions, [&](const auto &item) {
                return collected(item.first);
            }))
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
    for (const auto &entry : observers_) {
        if (at({entry.graph, entry.value}).arrays.empty())
            continue;
        if (inIndependentRound(*entry.graph, entry.reader) ||
            inIndependentRound(*entry.graph, entry.value))
            return std::nullopt;
        auto *type       = entry.graph->node(entry.value)->dataType();
        const auto *host = blockDownloadType(type);
        if (!host || !host->equals(type))
            return std::nullopt;
        if (emitted.emplace(entry.graph, entry.value, entry.reader, entry.role).second)
            result.push_back(entry);
    }
    return result;
}

} // namespace

std::optional<std::vector<BlockObservation>> planBlockObservations(
    const rt::Program &program, const rt::GCGraph &root,
    std::span<const BlockCaptureInputs> captures) {
    const auto *version = program.graph(root.id());
    return version ? Analysis(program, *version, captures).solve() : std::nullopt;
}

} // namespace camel::tiles
