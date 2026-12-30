// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The facts of the graph module: what the core knows of a graph or a node without the pass
 * computing it again (design 10). Reads go through the context's one fact store
 * (`camel/facts/facts.h`, `camel/facts/core_kinds.h`), so a fact asked for twice is computed once
 * and dropped when a rewrite changes what it read.
 *
 * A fact about a *draft* is the exception, and it is why every operator here starts at `viewOf`
 * (resolve.h) and not at the store. The store's anchor names a published graph, and a draft is not
 * one, so a fact asked about a draft node is answered by the draft at the operator that asks, and
 * not kept: a cache of a draft's facts would need a second answer to "when is this stale", which is
 * the one thing this module must not have two of. A published graph and a published node keep going
 * to the store exactly as before.
 *
 * `effects` is the one query with no draft answer at all: `effectwalk` walks a published GCGraph
 * (camel/runtime/effect_walk.h), so it is refused on a draft rather than answered about the graph
 * the draft was opened from (see effectsKernel).
 */

#include "facts.h"

#include "handle.h"
#include "resolve.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/facts/core_values.h"
#include "camel/facts/range.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/program.h"

using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::facts::Anchor;
using camel::runtime::EffectSummary;
using camel::runtime::kInvalidNodeRef;

namespace camel::graphmod {

namespace {

namespace mm   = camel::core::mm;
namespace err  = camel::core::error;
namespace fact = camel::runtime::fact;

/// The anchor of a published graph or node: what the store is keyed on. A draft has none (the
/// file comment), so a caller reaches this only once `viewOf` said the handle names no draft.
Anchor publishedAnchor(const Handle *handle, const char *site, bool node) {
    const camel::runtime::GCGraph &graph = graphOf(handle, site);
    if (node && (!graph.containsNodeRef(handle->index()) ||
                 graph.node(handle->index())->kind == camel::runtime::GCNodeKind::Dead)) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, site, "the handle names nothing");
    }
    return Anchor{
        &graph,
        node ? static_cast<camel::facts::NodeId>(handle->index()) : camel::facts::kWholeGraph};
}

/// What running the graph once does besides computing its value: an effect outside the
/// program's variables, a write to a variable, a possible fault, a possible non-termination.
slot_t effectsOfGraph(const camel::runtime::GCGraph &graph, Context &ctx) {
    const camel::facts::Anchor anchor{&graph, camel::facts::kWholeGraph};
    const auto summary =
        ctx.factsStore().obtain<EffectSummary>(camel::facts::effectsKind(), anchor);
    if (!summary) {
        err::throwRuntimeFault(err::RuntimeDiag::InvalidArgument, "graph.effects", "no summary");
    }
    StructType *type = effectsType();
    ::Struct *out    = ::Struct::create(type->size(), mm::autoSpace());
    out->set<bool>(0, summary->external, type);
    out->set<bool>(1, summary->writesVariables, type);
    out->set<bool>(2, summary->mayFault, type);
    out->set<bool>(3, summary->mayNotTerminate, type);
    return toSlot(out);
}

slot_t effectsKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    if (norm.type(0)->code() == TypeCode::Function) {
        return effectsOfGraph(graphOfFunction(norm.get<::Function *>(0), "graph.effects"), ctx);
    }
    const Handle *handle = norm.get<Handle *>(0);
    // A draft's effects are refused rather than answered. `effectwalk` walks a published GCGraph
    // and a draft is not one, and resolving the handle the old way would take the draft's GraphId
    // to the program it was opened on: the summary printed would be the one of the graph *before*
    // the edits, with no diagnostic and exit 0 -- a silently wrong answer, which is worse than a
    // refusal. A walk that reads the draft is a change of its own, not smaller than this one.
    if (handle->transaction() != nullptr) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.effects",
            "the effects of a draft are not computed: a draft has no published graph to walk");
    }
    return effectsOfGraph(graphOf(handle, "graph.effects"), ctx);
}

/// What the code the node stands for does to resources: the `core.footprint` fact of the published
/// graph the handle names. A draft is refused, as `effects` refuses one: the footprint is kept at a
/// published node, and a draft's answer would be the one of the graph before the edits.
slot_t footprintKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.footprint");
    if (node.isDraft()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.footprint",
            "the footprint of a draft is not computed: a draft has no published graph to read");
    }
    const camel::runtime::GCGraph &graph = graphOf(handle, "graph.footprint");
    const camel::runtime::RegionFootprint footprint =
        camel::runtime::fact::footprintOfNode(ctx.factsStore(), graph, handle->index());
    StructType *type = footprintType();
    ::Struct *out    = ::Struct::create(type->size(), mm::autoSpace());
    out->set<bool>(0, footprint.writes, type);
    out->set<bool>(1, footprint.unknown, type);
    out->set<bool>(2, footprint.external, type);
    return toSlot(out);
}

/// Whether two copies of the node's code commute: the `core.commute` fact of the published graph.
/// The two handles must name the same node of one graph -- the rounds of a loop are the question
/// the fact answers; two different nodes are two pieces of code, a region question with no answer
/// at a node.
slot_t commuteKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const Handle *a  = norm.get<Handle *>(0);
    const Handle *b  = norm.get<Handle *>(1);
    const NodeView x = viewOf(a, "graph.commute");
    const NodeView y = viewOf(b, "graph.commute");
    if (x.isDraft() || y.isDraft()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.commute",
            "the commutation of a draft is not computed: a draft has no published graph to read");
    }
    const camel::runtime::GCGraph &ga = graphOf(a, "graph.commute");
    const camel::runtime::GCGraph &gb = graphOf(b, "graph.commute");
    if (&ga != &gb || a->index() != b->index()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.commute",
            "commute is asked of one node and itself: whether two different pieces of code commute "
            "is a question about two regions, and a fact at a node answers only what that node's "
            "own code does");
    }
    return toSlot<Bool>(
        camel::runtime::fact::nodeCommutesWithItself(ctx.factsStore(), ga, a->index()));
}

/// Whether running the node is known to end: the `core.terminates` fact of the published graph.
slot_t terminatesKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.terminates");
    if (node.isDraft()) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.terminates",
            "the termination of a draft is not computed: a draft has no published graph to read");
    }
    const camel::runtime::GCGraph &graph = graphOf(handle, "graph.terminates");
    return toSlot<Bool>(
        camel::runtime::fact::nodeTerminates(ctx.factsStore(), graph, handle->index()));
}

/// The tensor shape of the node's value as text (`f32[2, 3]`), null when its value is no tensor.
slot_t shapeKernel(ArgsView &, ArgsView &norm, Context &) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.shape");
    std::optional<fact::TensorShape> shape;
    if (node.isDraft()) {
        // The draft's node carries the type the published node had and the edits that changed it
        // (NodeView::dataType), and the shape of a type is one reading for both representations
        // (core_facts.h, shapeOfType) -- so the draft answers without the store, and the text is
        // the text the published node prints.
        shape = fact::shapeOfType(node.dataType());
    } else {
        // The node the store's anchor names, asked of the store that keeps this kind
        // (`camel/facts/core_values.h`): a shape is the type of the node it is anchored on, and
        // both registries read that one type, so this is the same answer from the store that will
        // still have it (test::facts_compare, the `core.kinds` shape row).
        const Anchor anchor = publishedAnchor(handle, "graph.shape", true);
        shape =
            camel::facts::shapeOf(*anchor.graph, static_cast<camel::facts::NodeId>(anchor.node));
    }
    if (!shape || !shape->dtype) {
        return NullSlot;
    }
    ::String *text      = ::String::from(fact::toString(*shape), mm::autoSpace());
    const slot_t answer = makeSomeAt(
        std::source_location::current(),
        toSlot(text),
        TupleType::nullable(Type::String()));
    // The nullable keeps its own hold on the text; the hold the making left is given back, so the
    // answer is the only holder of the string (values-memory: the maker's one is handed back).
    text->releaseCount();
    return answer;
}

/// The numeric extents of the node's value, one entry per dimension, each an `int?` (`null` for an
/// extent nobody stated). The result is `null` when the value is not a tensor or its rank is
/// unknown; a rank-zero tensor is the empty array. This is the reading a cost function and a price
/// formula use; `shape_text` is for display only. The shape is the one `shape_text` reads: the
/// draft answers from the node's local type, the published node from the `core.shape` fact store.
slot_t shapeDimsKernel(ArgsView &, ArgsView &norm, Context &) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.shape_dims");
    std::optional<fact::TensorShape> shape;
    if (node.isDraft()) {
        shape = fact::shapeOfType(node.dataType());
    } else {
        const Anchor anchor = publishedAnchor(handle, "graph.shape_dims", true);
        shape =
            camel::facts::shapeOf(*anchor.graph, static_cast<camel::facts::NodeId>(anchor.node));
    }
    if (!shape || !shape->dtype || !shape->dims) {
        return NullSlot;
    }
    TupleType *nullableInt = TupleType::nullable(Type::Int64());
    ArrayType *arrayType   = ArrayType::create(nullableInt);
    Array *array           = Array::create(mm::autoSpace(), arrayType, shape->dims->size());
    for (size_t i = 0; i < shape->dims->size(); ++i) {
        const std::optional<int64_t> extent = (*shape->dims)[i];
        const slot_t element                = extent ? makeSomeAt(
                                                           std::source_location::current(),
                                                           toSlot<Int64>(static_cast<Int64>(*extent)),
                                                           nullableInt)
                                                     : NullSlot;
        array->set<slot_t>(i, element, arrayType);
        // The array keeps its own hold on the entry's box; the hold the making of the box took is
        // given back, so an entry the caller never sees is not counted twice.
        if (element != NullSlot) {
            fromSlot<::Tuple *>(element)->releaseCount();
        }
    }
    const slot_t answer =
        makeSomeAt(std::source_location::current(), toSlot(array), TupleType::nullable(arrayType));
    // The answer's box holds the array; the hold the making of the array took is given back.
    array->releaseCount();
    return answer;
}

/// The numeric permissions the program granted the node, as a bit set.
slot_t permissionsKernel(ArgsView &, ArgsView &norm, Context &) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.permissions");
    if (node.isDraft()) {
        // `tag::permissionsOf` is the one place a node's permission tags become bits (tags.h), and
        // it states both representations; the draft keeps the column and the writes that changed
        // it, so this is the published reading taken where the draft keeps it -- not a second one.
        return toSlot<Int64>(camel::core::tag::permissionsOf(node.draft(), node.ref));
    }
    const Anchor anchor = publishedAnchor(handle, "graph.permissions", true);
    // The same node the anchor names, asked of the store that keeps this kind
    // (`camel/facts/core_values.h`). `0` is "nothing granted", the number a missing fact already
    // produced here, so the value the caller sees does not change with the store it came from.
    return toSlot<Int64>(
        camel::facts::permissionsOf(*anchor.graph, static_cast<camel::facts::NodeId>(anchor.node)));
}

/// The interval of the integers a node's value can take, as the `Interval<T>` record the query
/// declares. A scalar node reads its own value range; a `Range` value reads the domain of the
/// elements it names. The answer is the frozen fact of the graph the rewrite started from, so a
/// node the draft changed still reads what it was before the change, and a node the draft made has
/// no value.
slot_t rangeKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const Handle *handle = norm.get<Handle *>(0);
    const NodeView node  = viewOf(handle, "graph.range");

    const camel::runtime::GCGraph *graph = nullptr;
    camel::facts::NodeId nodeId          = camel::facts::kWholeGraph;
    if (node.isDraft()) {
        // A draft node's number is not always the number the frozen graph gave it (a draft that
        // puts a new node where an erased one was); `sourceRefOf` is the one mapping back, and a
        // node that mapping does not name was made by an edit and has no frozen fact.
        const auto &draft                             = node.draft();
        const camel::runtime::gc_node_ref_t sourceRef = draft.sourceRefOf(node.ref);
        graph                                         = draft.baseGraph();
        if (graph == nullptr || sourceRef == camel::runtime::kInvalidNodeRef ||
            !graph->containsNodeRef(sourceRef) || graph->node(sourceRef) == nullptr ||
            graph->node(sourceRef)->kind == camel::runtime::GCNodeKind::Dead) {
            throw err::FactQueryNoValue(
                "the node was made by the rewrite and has no value range in the frozen graph");
        }
        nodeId = static_cast<camel::facts::NodeId>(sourceRef);
    } else {
        const Anchor anchor = publishedAnchor(handle, "graph.range", true);
        graph               = &graphOf(handle, "graph.range");
        nodeId              = anchor.node;
    }

    // The base program is frozen while a rewrite applies: the scope is solved once at the start
    // and every read of it in this rewrite sees that snapshot. A function the scope does not
    // reach still answers from the default scope rooted at its own graph, which is the local
    // computation of its facts.
    camel::facts::ProgramScope scope;
    const camel::runtime::Program *program = handle->closure();
    if (handle->function() != nullptr && handle->function()->graph() != nullptr) {
        program = ctx.programOfRuntimeGraphForFacts(
            *handle->function()->graph(),
            handle->function()->envTable());
    }
    if (program != nullptr && program->root() != nullptr) {
        scope = ctx.factsStore().beginProgramScope(*program->root());
    }
    const camel::facts::Anchor anchor{graph, nodeId};
    const std::span<const camel::facts::Anchor> anchors(&anchor, 1);
    std::shared_ptr<const void> raw;
    if (scope && scope.covers(*graph)) {
        raw = ctx.factsStore().getValue(camel::facts::rangeKind(), anchors);
    } else {
        raw = ctx.factsStore().obtainValue(camel::facts::rangeKind(), anchors);
    }
    const auto *range = raw ? static_cast<const camel::facts::Interval *>(raw.get()) : nullptr;
    if (range == nullptr || range->top || range->bottom) {
        throw err::FactQueryNoValue("the node has no known value range");
    }

    const auto *record = dynamic_cast<const StructType *>(norm.resultType());
    if (record == nullptr || record->size() != 2) {
        err::throwRuntimeFault(
            err::RuntimeDiag::InvalidArgument,
            "graph.range",
            "the result is not an Interval");
    }
    const auto fieldIsFloat = [&] {
        const TypeCode code = record->typeAt(0)->code();
        return code == TypeCode::Float32 || code == TypeCode::Float64;
    }();
    const bool domainIsFloat = range->domain == camel::facts::IntervalDomain::Float32 ||
                               range->domain == camel::facts::IntervalDomain::Float64;
    if (fieldIsFloat != domainIsFloat) {
        throw err::FactQueryNoValue("the node's value range is in another type family");
    }
    ::Struct *out = ::Struct::create(2, mm::autoSpace());
    for (std::size_t index = 0; index < 2; ++index) {
        const Type *field = record->typeAt(index);
        const bool lower  = index == 0;
        switch (field->code()) {
        case TypeCode::Int32:
            out->set<Int32>(index, static_cast<Int32>(lower ? range->lo : range->hi), record);
            break;
        case TypeCode::Int64:
            out->set<Int64>(index, lower ? range->lo : range->hi, record);
            break;
        case TypeCode::Float32:
            out->set<Float32>(index, static_cast<Float32>(lower ? range->flo : range->fhi), record);
            break;
        case TypeCode::Float64:
            out->set<Float64>(index, lower ? range->flo : range->fhi, record);
            break;
        default:
            err::throwRuntimeFault(
                err::RuntimeDiag::InvalidArgument,
                "graph.range",
                "the interval's bounds are not a scalar number");
        }
    }
    return toSlot(out);
}

struct FactOp {
    const char *name;
    operator_t kernel;
};

const std::vector<FactOp> &factOps() {
    static const std::vector<FactOp> ops = {
        {"effects", effectsKernel},
        // The function-value read takes no handle operand, so it is an operator of its own: the
        // handle read orders itself before the commit that writes the draft, which a function
        // value has no part in.
        {"effects_function", effectsKernel},
        {"footprint", footprintKernel},
        {"commute", commuteKernel},
        {"terminates", terminatesKernel},
        {"shape_text", shapeKernel},
        {"shape_dims", shapeDimsKernel},
        {"permissions", permissionsKernel},
        {"range", rangeKernel},
    };
    return ops;
}

} // namespace

StructType *effectsType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("external", Type::Bool());
        factory.add("writes_variables", Type::Bool());
        factory.add("may_fault", Type::Bool());
        factory.add("may_not_terminate", Type::Bool());
        return factory.build();
    }();
    return type;
}

StructType *footprintType() {
    static StructType *type = [] {
        StructTypeFactory factory;
        factory.add("writes", Type::Bool());
        factory.add("unknown", Type::Bool());
        factory.add("external", Type::Bool());
        return factory.build();
    }();
    return type;
}

const std::unordered_map<std::string, operator_t> &factKernels() {
    static const std::unordered_map<std::string, operator_t> kernels = [] {
        std::unordered_map<std::string, operator_t> out;
        for (const FactOp &op : factOps()) {
            out.emplace(op.name, op.kernel);
        }
        return out;
    }();
    return kernels;
}

} // namespace camel::graphmod
