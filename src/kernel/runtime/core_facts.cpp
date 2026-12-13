// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The core's kinds of graph fact (camel/runtime/core_facts.h): their registration, computation,
 * text and encoded forms.
 *
 * Encoded forms (persist.h) are short and process-independent: no OperId, TypeId or pointer.
 * A type code is its name (typeCodeToString), read back by comparing with every code's name.
 */

#include "camel/runtime/core_facts.h"

#include "camel/runtime/oper_shape.h"

#include "effect_walk.h"

#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/operator_instance.h"
#include "camel/utils/log.h"

#include <charconv>
#include <format>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>

namespace camel::runtime::fact {

namespace sem = camel::core::sem;
using camel::core::type::TypeCode;

namespace {

// ---- Shape readers -------------------------------------------------------------------------

struct ShapeReaders {
    std::shared_mutex mutex;
    std::vector<ShapeReader> readers;
};

ShapeReaders &shapeReaders() {
    static ShapeReaders instance;
    return instance;
}

// ---- Small text helpers --------------------------------------------------------------------

std::string flags(std::initializer_list<bool> bits) {
    std::string out;
    for (bool bit : bits) {
        out += bit ? '1' : '0';
    }
    return out;
}

std::optional<std::vector<bool>> unflags(std::string_view text, size_t count) {
    if (text.size() != count) {
        return std::nullopt;
    }
    std::vector<bool> bits;
    for (char c : text) {
        if (c != '0' && c != '1') {
            return std::nullopt;
        }
        bits.push_back(c == '1');
    }
    return bits;
}

std::optional<int64_t> integer(std::string_view text) {
    int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

/// The type code named `name` (typeCodeToString), among the codes a tensor's elements have.
std::optional<TypeCode> typeCodeNamed(std::string_view name) {
    for (TypeCode code : {TypeCode::Int32, TypeCode::Int64, TypeCode::Float32, TypeCode::Float64,
                          TypeCode::Bool}) {
        if (camel::core::type::typeCodeToString(code) == name) {
            return code;
        }
    }
    return std::nullopt;
}

} // namespace

// ---- core.shape ------------------------------------------------------------------------------

/// "float32|2,3", "-|2,-1" (unknown element type; an extent nobody stated is -1, the spelling this
/// form has always used), "float32|?" (unknown rank).
std::string encodeShape(const TensorShape &shape) {
    std::string out = shape.dtype ? camel::core::type::typeCodeToString(*shape.dtype) : "-";
    out += '|';
    if (!shape.dims) {
        return out + "?";
    }
    for (size_t i = 0; i < shape.dims->size(); ++i) {
        out += std::format("{}{}", i ? "," : "", (*shape.dims)[i].value_or(-1));
    }
    return out;
}

std::optional<TensorShape> decodeShape(std::string_view text) {
    const size_t bar = text.find('|');
    if (bar == std::string_view::npos) {
        return std::nullopt;
    }
    TensorShape shape;
    if (const std::string_view code = text.substr(0, bar); code != "-") {
        shape.dtype = typeCodeNamed(code);
        if (!shape.dtype) {
            return std::nullopt;
        }
    }
    std::string_view dims = text.substr(bar + 1);
    if (dims == "?") {
        return shape;
    }
    shape.dims.emplace();
    while (!dims.empty()) {
        const size_t comma = dims.find(',');
        const auto extent  = integer(dims.substr(0, comma));
        if (!extent) {
            return std::nullopt;
        }
        // -1 is the spelling this form gives an extent nobody stated; a real extent is never
        // negative, so the two cannot be confused.
        shape.dims->push_back(*extent < 0 ? std::nullopt : std::optional<int64_t>(*extent));
        dims = comma == std::string_view::npos ? std::string_view{} : dims.substr(comma + 1);
    }
    return shape;
}

std::string encodeReorder(const Reorder &r) {
    return flags({r.regroup, r.permute, r.blockIdentity, r.contract, r.changePrecision});
}

std::optional<Reorder> decodeReorder(std::string_view text) {
    const auto bits = unflags(text, 5);
    if (!bits) {
        return std::nullopt;
    }
    return Reorder{(*bits)[0], (*bits)[1], (*bits)[2], (*bits)[3], (*bits)[4]};
}

namespace {

// ---- core.effects ----------------------------------------------------------------------------

std::string encodeEffects(const EffectSummary &e) {
    return flags({e.external, e.writesVariables, e.mayFault, e.mayNotTerminate});
}

std::optional<EffectSummary> decodeEffects(std::string_view text) {
    const auto bits = unflags(text, 4);
    if (!bits) {
        return std::nullopt;
    }
    return EffectSummary{
        .external        = (*bits)[0],
        .writesVariables = (*bits)[1],
        .mayFault        = (*bits)[2],
        .mayNotTerminate = (*bits)[3],
    };
}

// ---- core.nodeEffects, core.regionEffects, core.operatorEffects -------------------------------

std::optional<EffectSummary> computeNodeEffects(std::span<const Anchor> anchors) {
    return effectwalk::ofNode(*anchors[0].program, anchors[0].graph, anchors[0].node);
}

/// A region is not something a fact can be anchored on, so the answer is stored at the node that
/// owns the regions and each field is that region's own summary.  merge's arms and a LOOP's body
/// and condition are all of the regions a node of a graph can run; the walk is the same one the
/// graph's summary takes (`effectwalk::ofRegion` is `EffectWalk::ofNodes` at a region), so a reader
/// here and `core.effects` cannot disagree about the nodes they both cover.
std::optional<RegionEffects> computeRegionEffects(std::span<const Anchor> anchors) {
    const Program &program = *anchors[0].program;
    const GCGraph &graph   = *anchors[0].graph;
    const gc_node_ref_t node = anchors[0].node;
    // The view answers "is this a node of this graph" and "which kind it is": a removed record is
    // not a node of the view (`contains`), and the dispatch below asks the same face, so this read
    // does not touch the record's `kind` column at all.
    if (!graph.view().contains(node)) {
        return std::nullopt;
    }
    RegionEffects effects;
    switch (graph.view().kindOf(node)) {
    case camel::graph::NodeKind::Pick: {
        for (const uint32_t arm : ControlRegions(graph).armsOf(node)) {
            if (arm != 0) {
                effects.arms |= effectwalk::ofRegion(program, &graph, arm);
            }
        }
        return effects;
    }
    case camel::graph::NodeKind::Loop: {
        const LoopView view(graph, node);
        effects.body = effectwalk::ofRegion(program, &graph, view.bodyRegion());
        effects.cond = effectwalk::ofRegion(program, &graph, view.condRegion());
        return effects;
    }
    case camel::graph::NodeKind::Each: {
        // An each runs its body, and its condition when a comprehension wrote an `if`; both are
        // regions of this graph, so each field is that region's own summary exactly as the loop's
        // are. An each without an `if` has no condition region (0), and a field for a region that
        // is not there stays empty: reading region 0 would answer with the graph's own body.
        const ControlRegions control(graph);
        const uint32_t body = control.eachBodyOf(node);
        const uint32_t cond = control.eachCondOf(node);
        if (body != 0) {
            effects.body = effectwalk::ofRegion(program, &graph, body);
        }
        if (cond != 0) {
            effects.cond = effectwalk::ofRegion(program, &graph, cond);
        }
        return effects;
    }
    // The ten kinds are written out, the seven that run no region included: a kind added later is
    // a compile error (-Wswitch), and a reader cannot quietly stop knowing about one.
    case camel::graph::NodeKind::Data:
    case camel::graph::NodeKind::Port:
    case camel::graph::NodeKind::Oper:
    case camel::graph::NodeKind::Func:
    case camel::graph::NodeKind::Call:
    case camel::graph::NodeKind::Bind:
    case camel::graph::NodeKind::Gate:
        // A node that runs no region has no answer here: an empty one would read as "asked, and
        // its regions have no effects" rather than "this node runs no regions".
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<EffectSummary> computeOperatorEffects(std::span<const Anchor> anchors) {
    const GCGraph &graph = *anchors[0].graph;
    // Whether the place is a node and whether it is an OPER are both the view's answers.
    if (!graph.view().contains(anchors[0].node) ||
        graph.view().kindOf(anchors[0].node) != camel::graph::NodeKind::Oper) {
        return std::nullopt;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(anchors[0].node);
    if (body == nullptr) {
        return std::nullopt;
    }
    // The operator's effect at this node -- the union of the accesses its declaration states and
    // the ones its function operand brings (design principles 3.3). Asking it at the node is what
    // makes this fact and `core.nodeEffects` one answer about that node.
    return effectSummaryOfOperator(body->oper, &graph, anchors[0].node);
}

/// The three effect kinds are read at the anchors a pass names -- the node whose effects it is
/// about, the node whose regions it runs -- and nothing reads them in bulk. Saying so here keeps
/// `computeFacts` from walking every node of every graph to fill a store no consumer asks, and
/// keeps the shape of the dump (how many facts a graph has of which kind) what it was: a reader
/// that wants one asks one.
std::vector<std::vector<Anchor>> noBulkAnchors(const Program &, const GCGraph &) { return {}; }

// ---- core.portNeedsWholeSequence -------------------------------------------------------------

/// Whether the operation at `ref` states that it takes only the last element of its ordinary
/// operand. The statement is the operator's shape (`shapeOfOperation`), which is the one reading
/// that says what a node does rather than what its name is.
bool operatorTakesOnlyTheLast(const GCGraph &graph, gc_node_ref_t ref) {
    return shapeOfOperation(graph, ref) == OperShape::LastElement;
}

/// The operator `ref` names, or `kNoOper` when the node runs none.
camel::core::OperId operatorOf(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Oper || !node->hasPayload()) {
        return camel::core::kNoOper;
    }
    const auto *body = graph.nodeBodyAs<GCOperBody>(ref);
    return body == nullptr ? camel::core::kNoOper : body->oper;
}

/// Whether the index `ref` names is computed from the length of the value `port` carries -- the
/// `len(x) - 1` a reader writes to take a sequence's last element by index. A constant or a number
/// taken from anywhere else is not a statement that only the last element is read.
bool indexComesFromTheLength(const GCGraph &graph, gc_node_ref_t port, gc_node_ref_t ref) {
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    bool fromTheLength                      = false;
    for (gc_node_ref_t operand : graph.normInputsOf(ref)) {
        const camel::core::OperId oper = operatorOf(graph, operand);
        if (oper == camel::core::kNoOper) {
            continue; // a constant: a step, not a read of the value
        }
        if (table.uri(oper) != camel::core::uri::StructLenArr) {
            return false;
        }
        const auto of = graph.normInputsOf(operand);
        if (of.size() != 1 || of[0] != port) {
            return false;
        }
        fromTheLength = true;
    }
    return fromTheLength;
}

/// Whether `ref` reads the value `port` carries only through its last element: the shape that says
/// so, the length (a length is not an element, and a reader that asks it reads no element at all),
/// or an element read whose index is computed from that length. Every other reader -- the value
/// passed on whole, iterated (`for e in x`), compared, returned -- reads the sequence.
bool nodeReadsOnlyTheLast(const GCGraph &graph, gc_node_ref_t port, gc_node_ref_t ref) {
    if (operatorTakesOnlyTheLast(graph, ref)) {
        return true;
    }
    const camel::core::OperId oper = operatorOf(graph, ref);
    if (oper == camel::core::kNoOper) {
        return false;
    }
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    const std::string_view uri              = table.uri(oper);
    if (uri == camel::core::uri::StructLenArr) {
        return true;
    }
    if (uri != camel::core::uri::IndexArr) {
        return false;
    }
    const auto inputs = graph.normInputsOf(ref);
    if (inputs.size() != 2 || inputs[0] != port) {
        return false;
    }
    return indexComesFromTheLength(graph, port, inputs[1]);
}

/// The ports of a body graph are where `core.portNeedsWholeSequence` has an answer: a PORT node is
/// where the body names one of its parameters, so the reading is asked at the port and stored
/// there.
std::vector<std::vector<Anchor>> portAnchors(const Program &program, const GCGraph &graph) {
    std::vector<std::vector<Anchor>> all;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        if (graph.view().kindOf(ref) != camel::graph::NodeKind::Port) {
            continue;
        }
        all.push_back({Anchor{&program, &graph, ref}});
    }
    return all;
}

std::optional<bool> computePortNeedsWholeSequence(std::span<const Anchor> anchors) {
    const GCGraph &graph     = *anchors[0].graph;
    const gc_node_ref_t port = anchors[0].node;
    if (!graph.view().contains(port) || graph.view().kindOf(port) != camel::graph::NodeKind::Port) {
        return std::nullopt;
    }
    CAMEL_LOG_DEBUG(
        "core.portNeedsWholeSequence computes graph '{}' port {}",
        graph.name(),
        static_cast<unsigned>(port));
    // A port nothing reads hands the sequence to nobody, so nothing needs it whole.
    for (gc_node_ref_t user : graph.uses().norm(port)) {
        if (!nodeReadsOnlyTheLast(graph, port, user)) {
            return true;
        }
    }
    for (gc_node_ref_t user : graph.uses().with(port)) {
        if (!nodeReadsOnlyTheLast(graph, port, user)) {
            return true;
        }
    }
    return false;
}

// ---- core.loopDomain -------------------------------------------------------------------------

/// The number of elements a `for` takes along the first dimension of the array `node` holds as a
/// constant: `shape[0]`, which is the element count of a rank-1 array and the row count of a
/// higher-rank one (design principles 5.4: `t[i]` takes the i-th along the first dimension).
/// The extent is stated once: "`core.loopDomain`'s `extent` is
/// `shape[0]`, the rows of a constant array and the element count at rank 1, and every reader
/// shares that one fact". A numeric array is the tensor kind and the `for` takes its elements
/// itself, so the iterable of a loop over an array is the array, and its length is read where the
/// value is written.
std::optional<int64_t> constantLength(const GCGraph &graph, gc_node_ref_t node) {
    const GCNode *n = graph.node(node);
    if (n == nullptr) {
        return std::nullopt;
    }
    // The kind is the view's answer; the slot index and the type below are the record's payload,
    // which this read still asks of the record (a constant's static half is not a kind question).
    if (!graph.view().contains(node) || graph.view().kindOf(node) != camel::graph::NodeKind::Data ||
        n->dataIndex >= 0 || graph.staticArea() == nullptr || n->dataType() == nullptr ||
        n->dataType()->code() != TypeCode::Array) {
        return std::nullopt;
    }
    const auto *array = camel::core::rtdata::fromSlot<::Array *>(
        graph.staticArea()->get<slot_t>(size_t(-n->dataIndex)));
    // `size()` is the first dimension (`extents_[0]`), the number of rows the loop walks, for an
    // array of any rank (runtime/rtdata/array.h).
    return array ? std::optional<int64_t>(static_cast<int64_t>(array->size())) : std::nullopt;
}

std::optional<LoopDomain> computeLoopDomain(std::span<const Anchor> anchors) {
    const GCGraph &graph = *anchors[0].graph;
    // A place the graph does not have is not a LOOP: the view answers whether it holds a node at
    // all and which kind it is, so the record read below is reached only for a node the view names.
    if (anchors.size() != 2 || !graph.view().contains(anchors[0].node) ||
        graph.view().kindOf(anchors[0].node) != camel::graph::NodeKind::Loop) {
        return std::nullopt;
    }
    const LoopView loop(graph, anchors[0].node);
    if (anchors[1].graph != &graph) {
        return std::nullopt;
    }
    LoopDomain domain{.kind = loop.kind()};
    if (const auto iterable = loop.iterable()) {
        domain.iterable    = *iterable;
        domain.extent      = constantLength(graph, *iterable);
        domain.elementPort = loop.bodyElementParam();
    }
    return domain;
}

std::vector<std::vector<Anchor>> loopAnchors(const Program &program, const GCGraph &graph) {
    std::vector<std::vector<Anchor>> all;
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        // A removed record answers Data to the view, so it is skipped here as it was skipped
        // when the record's kind was read directly.
        if (graph.view().kindOf(ref) != camel::graph::NodeKind::Loop) {
            continue;
        }
        const LoopView loop(graph, ref);
        all.push_back(
            {Anchor{&program, &graph, ref},
             Anchor{&program, &graph, loop.bodyElementParam().value_or(kInvalidNodeRef)}});
    }
    return all;
}

CoreKinds registerCoreKinds() {
    CoreKinds k{};
    k.effects = registerKind(KindSpec<EffectSummary>{
        .key     = "core.effects",
        .owner   = "core",
        .scope   = Scope::Graph,
        .compute = [](std::span<const Anchor> anchors) -> std::optional<EffectSummary> {
            return effectwalk::ofGraph(*anchors[0].program, anchors[0].graph);
        },
        .print  = [](const EffectSummary &e) { return toString(e); },
        .encode = encodeEffects,
        .decode = decodeEffects,
    });
    k.nodeEffects = registerKind(KindSpec<EffectSummary>{
            .key       = "core.nodeEffects",
            .owner     = "core",
            .scope     = Scope::Node,
            .compute   = computeNodeEffects,
            .print     = [](const EffectSummary &e) { return toString(e); },
            .anchorsIn = noBulkAnchors,
    });
    k.regionEffects = registerKind(KindSpec<RegionEffects>{
            .key       = "core.regionEffects",
            .owner     = "core",
            .scope     = Scope::Node,
            .compute   = computeRegionEffects,
            .print     = [](const RegionEffects &e) { return toString(e); },
            .anchorsIn = noBulkAnchors,
    });
    k.operatorEffects = registerKind(KindSpec<EffectSummary>{
            .key       = "core.operatorEffects",
            .owner     = "core",
            .scope     = Scope::Node,
            .compute   = computeOperatorEffects,
            .print     = [](const EffectSummary &e) { return toString(e); },
            .anchorsIn = noBulkAnchors,
    });
    k.loopDomain = registerKind(KindSpec<LoopDomain>{
        .key       = "core.loopDomain",
        .owner     = "core",
        .scope     = Scope::CrossGraph,
        .readsDeclarations = false,
        .compute   = computeLoopDomain,
        .print     = [](const LoopDomain &d) { return toString(d); },
        .anchorsIn = loopAnchors,
    });
    k.resources   = registerKind(KindSpec<NodeResources>{
          .key     = "core.resources",
          .owner   = "core",
          .compute = [](std::span<const Anchor> anchors) -> std::optional<NodeResources> {
            NodeResources r = resourcesOf(*anchors[0].program, *anchors[0].graph, anchors[0].node);
            return r.none() ? std::nullopt : std::optional<NodeResources>(std::move(r));
        },
          .print = [](const NodeResources &r) { return toString(r); },
          .anchorsIn =
            [](const Program &program, const GCGraph &graph) {
                std::vector<std::vector<Anchor>> all;
                for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
                    if (!resourcesOf(program, graph, ref).none()) {
                        all.push_back({Anchor{&program, &graph, ref}});
                    }
                }
                return all;
            },
    });
    k.portNeedsWholeSequence = registerKind(
        KindSpec<bool>{
            .key       = "core.portNeedsWholeSequence",
            .owner     = "core",
            .scope     = Scope::Node,
            .compute   = computePortNeedsWholeSequence,
            .print     = [](bool whole) { return std::string(whole ? "whole" : "end"); },
            .anchorsIn = portAnchors,
        });
    return k;
}

} // namespace

void registerShapeReader(ShapeReader reader) {
    ShapeReaders &r = shapeReaders();
    std::unique_lock lock(r.mutex);
    r.readers.push_back(std::move(reader));
}

std::optional<TensorShape> shapeOfType(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return std::nullopt;
    }
    ShapeReaders &r = shapeReaders();
    std::shared_lock lock(r.mutex);
    for (const ShapeReader &reader : r.readers) {
        if (auto shape = reader(type)) {
            return shape;
        }
    }
    return std::nullopt;
}

const CoreKinds &coreKinds() {
    static const CoreKinds kinds = registerCoreKinds();
    return kinds;
}

// ---- Readers ------------------------------------------------------------------------------------
//
// The one way a pass, a module or a tool gets an effect answer. Each asks the fact store and never
// computes: `effect_walk.h` is not reachable from outside this file, so "the reader computes its own
// copy" is not a mistake a later change can make quietly. The answer is absent only when the kind
// has nothing at the anchor -- a red, because a reader that guessed would be a second answer to the
// question this one is asked.

namespace {

[[noreturn]] void rejectMissing(const char *kind, const GCGraph &graph, gc_node_ref_t node) {
    throw std::logic_error(std::format(
        "{} has no answer for node {} of graph '{}': nothing may compute a second one here",
        kind,
        static_cast<unsigned>(node),
        graph.name()));
}

} // namespace

EffectSummary graphEffects(FactStore &facts, const Program &program, const GCGraph *graph) {
    if (graph == nullptr) {
        return {};
    }
    const Anchor anchor{&program, graph, kInvalidNodeRef};
    const auto summary = facts.obtain<EffectSummary>(coreKinds().effects, anchor);
    if (!summary) {
        throw std::logic_error(std::format(
            "core.effects has no answer for graph '{}': nothing may compute a second one here",
            graph->name()));
    }
    return *summary;
}

EffectSummary nodeEffects(
    FactStore &facts, const Program &program, const GCGraph &graph, gc_node_ref_t node) {
    const Anchor anchor{&program, &graph, node};
    const auto summary = facts.obtain<EffectSummary>(coreKinds().nodeEffects, anchor);
    if (!summary) {
        rejectMissing("core.nodeEffects", graph, node);
    }
    return *summary;
}

std::optional<NodeResources>
nodeResourcesOf(FactStore &facts, const Program &program, const GCGraph &graph, gc_node_ref_t node) {
    const Anchor anchor{&program, &graph, node};
    const auto resources = facts.obtain<NodeResources>(coreKinds().resources, anchor);
    return resources ? std::optional<NodeResources>(*resources) : std::nullopt;
}

RegionEffects regionEffectsOf(
    FactStore &facts, const Program &program, const GCGraph &graph, gc_node_ref_t node) {
    const Anchor anchor{&program, &graph, node};
    const auto effects = facts.obtain<RegionEffects>(coreKinds().regionEffects, anchor);
    if (!effects) {
        rejectMissing("core.regionEffects", graph, node);
    }
    return *effects;
}

EffectSummary operatorEffectsOf(
    FactStore &facts, const Program &program, const GCGraph &graph, gc_node_ref_t node) {
    const Anchor anchor{&program, &graph, node};
    const auto summary = facts.obtain<EffectSummary>(coreKinds().operatorEffects, anchor);
    if (!summary) {
        rejectMissing("core.operatorEffects", graph, node);
    }
    return *summary;
}

bool portNeedsWholeSequence(
    FactStore &facts, const Program &program, const GCGraph &graph, gc_node_ref_t port) {
    const Anchor anchor{&program, &graph, port};
    const auto whole = facts.obtain<bool>(coreKinds().portNeedsWholeSequence, anchor);
    return whole ? *whole : true;
}

std::string toString(const TensorShape &shape) {
    std::string out = shape.dtype ? camel::core::type::typeCodeToString(*shape.dtype) : "?";
    if (!shape.dims) {
        return out + " [rank ?]";
    }
    out += " [";
    for (size_t i = 0; i < shape.dims->size(); ++i) {
        const std::optional<int64_t> extent = (*shape.dims)[i];
        out += (i ? ", " : "") + (extent ? std::to_string(*extent) : std::string("?"));
    }
    return out + "]";
}

std::string toString(const Reorder &r) {
    std::string out;
    for (const auto &[on, name] : {std::pair{r.regroup, "regroup"},
                                   std::pair{r.permute, "permute"},
                                   std::pair{r.blockIdentity, "block_identity"},
                                   std::pair{r.contract, "contract"},
                                   std::pair{r.changePrecision, "change_precision"}}) {
        if (on) {
            out += (out.empty() ? "" : ", ") + std::string(name);
        }
    }
    return out.empty() ? "in order" : out;
}

std::string toString(const RegionEffects &e) {
    return std::format("arms({}) body({}) cond({})", toString(e.arms), toString(e.body), toString(e.cond));
}

std::string toString(const EffectSummary &e) {
    std::string out;
    for (const auto &[on, name] : {std::pair{e.external, "external"},
                                   std::pair{e.writesVariables, "writes variables"},
                                   std::pair{e.mayFault, "may fault"},
                                   std::pair{e.mayNotTerminate, "may not terminate"}}) {
        if (on) {
            out += (out.empty() ? "" : ", ") + std::string(name);
        }
    }
    return out.empty() ? "none" : out;
}

std::string toString(const LoopDomain &d) {
    std::string out = camel::core::loopKindName(d.kind);
    if (!d.iterable) {
        return out + ": rounds unbounded (no sequence)";
    }
    out += std::format(": t sequential, t < len(node {})", *d.iterable);
    if (d.extent) {
        out += std::format(" = {}", *d.extent);
    }
    if (d.elementPort) {
        out += std::format("; element port {} reads xs(t)", *d.elementPort);
    }
    return out;
}

} // namespace camel::runtime::fact

