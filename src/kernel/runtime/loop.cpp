// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * LoopView, and the commit-time check of a LOOP node against its two graphs
 * (camel/runtime/loop.h). The view reads a `GraphView`, so a frozen graph and the draft of a
 * builder answer the same questions through it; the two entry points below build the adapter.
 */

#include "camel/runtime/loop.h"

#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/graph/draft_view.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <format>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace camel::runtime {

using namespace camel::core::type;
using camel::core::loopHasCondition;
using camel::core::loopHasIterable;
using camel::core::rtdata::fromSlot;
using camel::graph::DraftGraphAdapter;
using camel::graph::FrozenGraphAdapter;
using camel::graph::GraphView;
using camel::graph::kNoRegion;
using camel::graph::LoopForm;
using camel::graph::NodeKind;
using camel::graph::PortGroup;
using camel::graph::RegionId;
using camel::graph::RegionKind;
using camel::graph::RegionRecord;

namespace {

[[noreturn]] void loopFails(const GCGraph *graph, gc_node_ref_t node, const std::string &why) {
    throw std::runtime_error(
        std::format("Runtime graph '{}' has LOOP node {}: {}.", graph->name(), node, why));
}

std::string typeText(const Type *type) { return type ? type->toString() : std::string("none"); }

/// Where a LOOP's state begins, in the node's inputs and in each region's ports. A space written
/// as several sequences with a stream is handed over as the tuple it is written as, its shortest
/// counted component is linked after the space as the rounds' upper bound, and its body takes the
/// round's number and one port per stream component before the state. The two offsets keep that
/// bound out of the state count and the stream ports out of the state's ports; a space without a
/// stream field takes its state directly after the space and its count is the same.
struct LoopNodeShape {
    size_t iterableAt       = 0;
    size_t streamFields     = 0;
    size_t stateCount       = 0;
    size_t capExtra         = 0;
    size_t stateInputOffset = 0;
    size_t bodyStateOffset  = 0;
};

LoopNodeShape
loopNodeShapeOf(const GraphView &view, gc_node_ref_t node, LoopKind kind, RegionId bodyRegion) {
    LoopNodeShape shape;
    shape.iterableAt = loopHasIterable(kind) ? 1 : 0;
    const auto norm  = view.inputs(node, PortGroup::Normal);
    if (shape.iterableAt == 1 && !norm.empty()) {
        const Type *space = view.typeOf(norm.front());
        if (space != nullptr && space->code() == TypeCode::Tuple &&
            view.loopFormOf(node).iterableForm != camel::core::LoopIterableForm::Interval) {
            const auto *spaceTuple = static_cast<const TupleType *>(space);
            for (size_t field = 0; field < spaceTuple->size(); ++field) {
                Type *fieldType = spaceTuple->typeAt(field);
                if (fieldType != nullptr && fieldType->code() == TypeCode::Stream) {
                    ++shape.streamFields;
                }
            }
        }
    }
    shape.stateCount = norm.size() - shape.iterableAt;
    if (shape.streamFields > 0) {
        const auto ports = view.regionParameters(bodyRegion);
        if (ports.size() >= 1 + shape.streamFields) {
            const size_t fromPorts = ports.size() - 1 - shape.streamFields;
            if (shape.stateCount == fromPorts + 1 || shape.stateCount == fromPorts) {
                shape.capExtra   = shape.stateCount - fromPorts;
                shape.stateCount = fromPorts;
            }
        }
    }
    shape.stateInputOffset = shape.iterableAt + shape.capExtra;
    shape.bodyStateOffset  = shape.streamFields > 0 ? 1 + shape.streamFields : shape.iterableAt;
    return shape;
}

} // namespace

LoopView::LoopView(const GCGraph &graph, gc_node_ref_t node)
    : owned_(std::make_unique<FrozenGraphAdapter>(graph)), view_(*owned_), node_(node) {
    adopt();
}

LoopView::LoopView(const GraphDraft &draft, gc_node_ref_t node)
    : owned_(std::make_unique<DraftGraphAdapter>(draft)), view_(*owned_), node_(node) {
    adopt();
}

LoopView::LoopView(const GraphView &view, gc_node_ref_t node) : view_(view), node_(node) {
    adopt();
}

void LoopView::adopt() {
    GUARD(view_.contains(node_) && view_.kindOf(node_) == NodeKind::Loop,
          "LoopView of a node that is not a LOOP node.");
    const LoopForm form = view_.loopFormOf(node_);
    kind_               = form.kind;
    collectionCount_    = form.collectionCount;
    condRegion_         = 0;
    bodyRegion_         = 0;
    // The two parts are the regions the node owns, told apart by what they are: a LOOP names no
    // graph, so this is the whole of what it says about them (design principles 3.10).
    for (const RegionId id : view_.regionsOwnedBy(node_)) {
        const RegionRecord held = view_.region(id);
        if (held.kind == RegionKind::LoopCond) {
            condRegion_ = id;
        } else if (held.kind == RegionKind::LoopBody) {
            bodyRegion_ = id;
        }
    }
    GUARD(bodyRegion_ != 0, "A LOOP node has no body region.");
    const LoopNodeShape shape = loopNodeShapeOf(view_, node_, kind_, bodyRegion_);
    stateCount_               = shape.stateCount;
    stateInputOffset_         = shape.stateInputOffset;
    bodyStateOffset_          = shape.bodyStateOffset;
    layout_                   = LoopLayout{stateCount_, collectionCount_};
}

Type *LoopView::valueType() const {
    // What the node is written at. A type is interned and immutable, so the const handle the view
    // hands out is the one to read here.
    return const_cast<Type *>(view_.typeOf(node_));
}

Type *LoopView::stateType(size_t j) const {
    return const_cast<Type *>(view_.typeOf(bodyStateParam(j)));
}

Type *LoopView::collectionArrayType(size_t c) const {
    GUARD(c < collectionCount_, "LoopView: the loop has no such collection slot.");
    const auto *value = static_cast<const TupleType *>(valueType());
    GUARD(
        value != nullptr && value->size() == stateCount_ + collectionCount_,
        "LoopView: the loop's value type does not have the k + s components its shape says.");
    return value->typeAt(collectionValueIndex(c));
}

Type *LoopView::collectionElemType(size_t c) const {
    const Type *array = collectionArrayType(c);
    GUARD(
        array != nullptr && array->code() == TypeCode::Array,
        "LoopView: a collection slot's value type is not an array.");
    return static_cast<const ArrayType *>(array)->elemType();
}

std::optional<gc_node_ref_t> LoopView::iterable() const {
    if (!loopHasIterable(kind_)) {
        return std::nullopt;
    }
    return view_.inputs(node_, PortGroup::Normal).front();
}

gc_node_ref_t LoopView::initialState(size_t j) const {
    GUARD(j < stateCount_, "LoopView: no such value of the state.");
    return view_.inputs(node_, PortGroup::Normal)[j + stateInputOffset_];
}

gc_node_ref_t LoopView::condStateParam(size_t j) const {
    GUARD(condRegion_ != 0 && j < stateCount_, "LoopView: no such condition parameter.");
    return view_.regionParameters(condRegion_)[j];
}

std::optional<gc_node_ref_t> LoopView::bodyElementParam() const {
    if (!loopHasIterable(kind_)) {
        return std::nullopt;
    }
    return view_.regionParameters(bodyRegion_).front();
}

gc_node_ref_t LoopView::bodyStateParam(size_t j) const {
    GUARD(j < stateCount_, "LoopView: no such body parameter.");
    return view_.regionParameters(bodyRegion_)[j + bodyStateOffset_];
}

std::vector<gc_node_ref_t> LoopView::regionNodes() const {
    std::vector<gc_node_ref_t> nodes;
    const auto inParts = [&](RegionId region) {
        for (int guard = 0; region != kNoRegion && guard < 4096; ++guard) {
            if ((condRegion_ != 0 && region == condRegion_) || region == bodyRegion_) {
                return true;
            }
            region = view_.region(region).parent;
        }
        return false;
    };
    for (const gc_node_ref_t ref : view_.nodes()) {
        if (inParts(view_.regionOf(ref))) {
            nodes.push_back(ref);
        }
    }
    // The slot the rounds are counted in belongs to the loop.
    nodes.push_back(roundPort());
    std::sort(nodes.begin(), nodes.end());
    nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
    return nodes;
}

std::vector<gc_node_ref_t> LoopView::externalInputs(bool constants) const {
    std::vector<gc_node_ref_t> externals;
    const std::vector<gc_node_ref_t> nodes = regionNodes();
    std::unordered_set<gc_node_ref_t> inside(nodes.begin(), nodes.end());
    std::unordered_set<gc_node_ref_t> seen;
    for (const gc_node_ref_t ref : nodes) {
        for (const PortGroup group : {PortGroup::Normal, PortGroup::Context}) {
            for (const gc_node_ref_t input : view_.inputs(ref, group)) {
                // A constant is evaluated where it is read, in place, and is not a capture of the
                // loop: a DATA of the static area (a literal, a folded literal, a static value the
                // builder materialized) or any node the graph marks `constant`, which is the one
                // question `constantOf` answers.
                const bool constant =
                    view_.kindOf(input) == NodeKind::Data || view_.constantOf(input).has_value();
                if ((constants || !constant) && !inside.contains(input) &&
                    seen.insert(input).second) {
                    externals.push_back(input);
                }
            }
        }
    }
    return externals;
}

/// The first value the LOOP takes in is what its body hands on, and the next one what its
/// condition does: the node's two `With` inputs, in that order (the third is the round port).
/// The producers that rewrite a loop keep that list current -- `test::loop_collect` writes the
/// body's new result into entry 0 -- so it is the list, not the region record, that answers;
/// the record is the fallback for a node whose parts are not wired in yet.
gc_node_ref_t LoopView::bodyResult() const {
    const std::span<const gc_node_ref_t> with = view_.inputs(node_, PortGroup::Context);
    return with.empty() ? view_.region(bodyRegion_).result : with.front();
}

gc_node_ref_t LoopView::condResult() const {
    if (condRegion_ == 0) {
        return kInvalidNodeRef;
    }
    const std::span<const gc_node_ref_t> with = view_.inputs(node_, PortGroup::Context);
    return with.size() > 1 ? with[1] : view_.region(condRegion_).result;
}
/// The value a chain of GATEs forwards, `camel/runtime/graph.h#valueBehindGates` read over the
/// view: the first ordinary input, then the first context one, to the first node that is not a
/// gate.
gc_node_ref_t LoopView::nextState() const {
    gc_node_ref_t value = bodyResult();
    for (int guard = 0; guard < 4096 && view_.contains(value) &&
                        view_.kindOf(value) == NodeKind::Gate;
         ++guard) {
        const std::span<const gc_node_ref_t> norm = view_.inputs(value, PortGroup::Normal);
        if (!norm.empty()) {
            value = norm.front();
            continue;
        }
        const std::span<const gc_node_ref_t> with = view_.inputs(value, PortGroup::Context);
        if (with.empty()) {
            return kInvalidNodeRef;
        }
        value = with.front();
    }
    return value;
}

gc_node_ref_t LoopView::collectionSlotValue(size_t c) const {
    if (c >= collectionCount_) {
        return kInvalidNodeRef;
    }
    // The body's result is the construction whose values the state and the collected values are, in
    // that order (the state first; `bodyCollectionResultIndex` places a slot after it). One reader
    // takes those values -- the same one a consumer of the tuple reads.
    const std::vector<gc_node_ref_t> values =
        camel::transforms::constructionValuesOf(view_, nextState());
    const size_t index = layout_.bodyCollectionResultIndex(c);
    return index < values.size() ? values[index] : kInvalidNodeRef;
}

Type *LoopView::bodyResultType() const {
    return const_cast<Type *>(view_.typeOf(nextState()));
}

slot_t loopValueComponent(const LoopView &loop, slot_t value, size_t index) {
    if (!loop.valueIsTuple()) {
        GUARD(index == 0, "A loop that does not wrap its state has no other component.");
        return value;
    }
    GUARD(
        index < loop.valueComponentCount(),
        "A component outside the loop's value tuple was asked for.");
    return fromSlot<Tuple *>(value)->get<slot_t>(index);
}

slot_t loopStateValue(const LoopView &loop, slot_t value, size_t j) {
    GUARD(j < loop.stateCount(), "The loop has no such state value.");
    return loopValueComponent(loop, value, loop.stateValueIndex(j));
}

slot_t loopCollectedValue(const LoopView &loop, slot_t value, size_t c) {
    GUARD(c < loop.collectionCount(), "The loop has no such collection slot.");
    return loopValueComponent(loop, value, loop.collectionValueIndex(c));
}

void validateRuntimeLoopInterface(
    const Program &program, const GCGraph *graph, gc_node_ref_t node) {
    const LoopKind kind = graph->loopKindOf(node);
    // A loop names no graph: the condition and the body are regions of this graph (design
    // principles 3.10), so the form it declares is exactly the regions it has.
    (void)program;
    const uint32_t condRegion = graph->loopRegionOf(node, GCRegionKind::LoopCond);
    const uint32_t bodyRegion = graph->loopRegionOf(node, GCRegionKind::LoopBody);
    if (bodyRegion == 0 || (loopHasCondition(kind) != (condRegion != 0))) {
        loopFails(graph, node, "its parts do not match its form");
    }
    const auto norm         = graph->normInputsOf(node);
    const size_t iterableAt = loopHasIterable(kind) ? 1 : 0;
    // A `while` loop carries a state, so it has at least one value beside the form: a head with no
    // state is refused by the front end (`loop while c do ...`). A `for` loop may carry none --
    // `loop for x in xs do println(x)` walks the sequence for its effects -- and then the sequence
    // is the only value the node takes; the round hands on the state it already carries, the empty
    // tuple, and the loop's value is void (design principles 3.10).
    if (norm.size() < iterableAt) {
        loopFails(graph, node, "it has no state");
    }
    // A space written as several sequences, one of them a stream: the builder links the shortest
    // counted component -- the rounds' upper bound -- right after the space, so the state begins
    // one value later. Which the body's ports say: the round's number, one port per stream
    // component, then one per state. A space of counted sequences only is the interval form and
    // takes no bound. `LoopView` reads the same shape, so the check and the view cannot disagree
    // about where the state begins.
    const LoopNodeShape shape = loopNodeShapeOf(graph->view(), node, kind, bodyRegion);
    const size_t streamFields = shape.streamFields;
    const size_t k            = shape.stateCount;
    const size_t capExtra     = shape.capExtra;
    // The body's ports for a space of several sequences: the round's number, one per stream
    // component, then the state's; every other space's body takes the element and the state.
    const size_t bodyPortCount = streamFields > 0 ? 1 + streamFields + k : iterableAt + k;
    const size_t statePortBase = shape.bodyStateOffset;
    const size_t m = graph->withInputsOf(node).size();

    // The ports of the two parts: the element (body) and the k values of the state, as the ports
    // of the part's graph or of its region.
    const auto bodyPorts = [&]() -> std::span<const gc_node_ref_t> {
        return graph->regionPorts(bodyRegion);
    };
    const auto condPorts = [&]() -> std::span<const gc_node_ref_t> {
        return graph->regionPorts(condRegion);
    };
    const auto bodyType = [&](gc_node_ref_t port) { return graph->node(port)->dataType(); };
    const auto condType = [&](gc_node_ref_t port) { return graph->node(port)->dataType(); };

    // I19: the ports. Both parts take the k values of the state (the body the element first); a loop
    // captures nothing, because its parts read the values where they are (one frame), and its With
    // inputs are the results of the parts and the round.
    if (m != (condRegion != 0 ? 3u : 2u)) {
        loopFails(graph, node, "a loop has the results of its parts and its round as With inputs");
    }
    if (bodyPorts().size() != bodyPortCount) {
        loopFails(
            graph,
            node,
            std::format(
                "its body takes {} values, the node passes {}",
                bodyPorts().size(),
                bodyPortCount));
    }
    if (condRegion != 0 && condPorts().size() != k) {
        loopFails(
            graph,
            node,
            std::format("its condition takes {} values, the node passes {}", condPorts().size(), k));
    }

    // I18: the types. The state types are those of the body's state ports; the condition's
    // ports agree with them; each first value can be assigned to its state; the body returns
    // the state; the condition returns bool; the element port takes the array's elements.
    const bool hasCondPart = condRegion != 0;
    std::vector<Type *> stateTypes;
    for (size_t j = 0; j < k; ++j) {
        stateTypes.push_back(bodyType(bodyPorts()[statePortBase + j]));
        Type *initial = graph->node(norm[iterableAt + capExtra + j])->dataType();
        if (stateTypes[j] && initial && !stateTypes[j]->assignableFrom(initial)) {
            loopFails(
                graph,
                node,
                std::format(
                    "the first value of state {} is a '{}', the state is a '{}'",
                    j,
                    typeText(initial),
                    typeText(stateTypes[j])));
        }
        if (hasCondPart) {
            Type *condPortType = condType(condPorts()[j]);
            if (condPortType != stateTypes[j] &&
                !(condPortType && stateTypes[j] && condPortType->equals(stateTypes[j]))) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "state {} is a '{}' in the condition and a '{}' in the body",
                        j,
                        typeText(condPortType),
                        typeText(stateTypes[j])));
            }
        }
    }
    Type *valueType     = graph->node(node)->dataType();
    const bool terminalRecord = graph->node(node)->isTerminalRecord();
    const size_t s      = graph->loopCollectionCountOf(node);
    // A head of no state hands out what its body gives (design/release reference `repetition` 3.1):
    // where it delivers a stream, that value is the stream's element, not a state -- there is no
    // state at all. The builder writes the value type as `StreamType(body)`; the body check below
    // uses the same reading instead of comparing the body's value with the empty tuple.
    const bool deliversBodyValue =
        s == 0 && k == 0 && valueType != nullptr && valueType->code() == TypeCode::Stream;
    Type *expected      = nullptr;
    Type *expectedValue = nullptr;
    std::vector<Type *> collectedTypes;
    // Whether a round hands out a run (`...` where the body's value goes), read from the kind
    // of exit the body region records (`GCRegionExit`, so nothing here guesses at it from the
    // types): such a round hands out the whole array (or stream) its slot holds, and the tape
    // takes that run's elements, one per element appended. A round that hands out one value
    // hands out exactly an element of the tape, and is still held to that. This check holds the
    // graph, so it asks the record itself; the plan reads the same record once where it is
    // built (`ExecLoop::handsOutARun`), and the driver and the activities read the answer off the
    // plan, because a round does not ask again what its plan was built with.
    const GCRegion *bodyRecord = graph->region(bodyRegion);
    const bool handsOutARun    = bodyRecord != nullptr && bodyRecord->exit == GCRegionExit::Spread;
    Type *bodyExit             = graph->node(LoopView(*graph, node).nextState())->dataType();
    if (s == 0) {
        expected = k == 1 ? stateTypes.front() : static_cast<Type *>(TupleType::create(stateTypes));
        expectedValue = expected;
    } else if (terminalRecord) {
        // A terminal-record LOOP's node value is `(terminal, rounds)`, not the collecting form's
        // `(state..., array...)`; the state and collection layout it runs with is the body's
        // result, the same answer `exec_plan.cpp` takes for the plan (`ExecLoop::valueType`). The
        // body still returns the k state values and the s collected values.
        const auto *bodyTuple = dynamic_cast<const TupleType *>(bodyExit);
        if (bodyTuple == nullptr || bodyTuple->size() != k + s) {
            loopFails(
                graph,
                node,
                std::format(
                    "its body graph returns a '{}', the next state and collected values need {} "
                    "components",
                    typeText(bodyExit),
                    k + s));
        }
        expected      = bodyExit;
        expectedValue = bodyExit;
    } else if (valueType != nullptr && valueType->code() == TypeCode::Stream) {
        // A loop that delivers its sequence as a stream and hands out runs: its own value is the
        // stream of the runs' elements, while its body's result is still the k state values and
        // the run after them -- the layout the round needs to hand out the run and to carry the
        // state into the next round. The run is an array (the round built one) or a stream (a
        // round that spreads a stream), and its elements are the stream's element type.
        if (!handsOutARun || s != 1) {
            loopFails(
                graph,
                node,
                "a stream-delivering loop with a collection slot only exists for a round that "
                "hands "
                "out one run");
        }
        const auto *streamValue = static_cast<const StreamType *>(valueType);
        Type *runElement        = streamValue->elemType();
        const auto *bodyTuple   = dynamic_cast<const TupleType *>(bodyExit);
        if (runElement == nullptr || bodyTuple == nullptr || bodyTuple->size() != k + 1) {
            loopFails(
                graph,
                node,
                std::format(
                    "a stream-delivering spread loop's body must return its {} state values and "
                    "one run, not '{}'",
                    k,
                    typeText(bodyExit)));
        }
        for (size_t j = 0; j < k; ++j) {
            Type *component = bodyTuple->typeAt(j);
            if (component != stateTypes[j] &&
                !(component && stateTypes[j] && component->equals(stateTypes[j]))) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "component {} of its body is a '{}', the state is a '{}'",
                        j,
                        typeText(component),
                        typeText(stateTypes[j])));
            }
        }
        Type *run           = bodyTuple->typeAt(k);
        Type *runRunElement = nullptr;
        if (run != nullptr && run->code() == TypeCode::Array) {
            runRunElement = static_cast<const ArrayType *>(run)->firstDimensionElement();
        } else if (run != nullptr && run->code() == TypeCode::Stream) {
            runRunElement = static_cast<const StreamType *>(run)->elemType();
        }
        if (runRunElement == nullptr || !runRunElement->equals(runElement)) {
            loopFails(
                graph,
                node,
                std::format(
                    "its run slot is a '{}', whose elements are not the stream's element type '{}'",
                    typeText(run),
                    typeText(runElement)));
        }
        expected      = bodyExit;
        expectedValue = bodyExit;
    } else {
        // A collecting loop's state and its tapes travel together in one tuple: the k state
        // values first, so a consumer that ignores the tapes reads the state in the slots it looks
        // at.
        if (valueType == nullptr || valueType->code() != TypeCode::Tuple) {
            loopFails(
                graph,
                node,
                std::format(
                    "it collects {} values but its value is a '{}', not a tuple",
                    s,
                    typeText(valueType)));
        }
        const auto *valueTuple = static_cast<const TupleType *>(valueType);
        if (valueTuple->size() != k + s) {
            loopFails(
                graph,
                node,
                std::format(
                    "its value tuple has {} components, its {} state values and {} collection "
                    "slots need {}",
                    valueTuple->size(),
                    k,
                    s,
                    k + s));
        }
        for (size_t j = 0; j < k; ++j) {
            Type *component = valueTuple->typeAt(j);
            if (component != stateTypes[j] &&
                !(component && stateTypes[j] && component->equals(stateTypes[j]))) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "component {} of its value is a '{}', the state is a '{}'",
                        j,
                        typeText(component),
                        typeText(stateTypes[j])));
            }
        }
        for (size_t c = 0; c < s; ++c) {
            Type *array = valueTuple->typeAt(k + c);
            if (array == nullptr || array->code() != TypeCode::Array) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "component {} of its value is a '{}', a collection slot holds an array",
                        k + c,
                        typeText(array)));
            }
            collectedTypes.push_back(
                handsOutARun ? array : static_cast<ArrayType *>(array)->elemType());
            if (collectedTypes.back() == nullptr) {
                loopFails(graph, node, std::format("collection slot {} has no element type", c));
            }
        }
        std::vector<Type *> bodyTypes = stateTypes;
        bodyTypes.insert(bodyTypes.end(), collectedTypes.begin(), collectedTypes.end());
        expected                       = TupleType::create(std::move(bodyTypes));
        std::vector<Type *> valueTypes = stateTypes;
        for (size_t c = 0; c < s; ++c) {
            // A round that hands out a run leaves the slot's array as it is; a round that hands
            // out one value has the tape made of that value, so the slot is an array of it.
            valueTypes.push_back(
                handsOutARun ? valueTuple->typeAt(k + c) : ArrayType::create(collectedTypes[c]));
        }
        expectedValue = TupleType::create(std::move(valueTypes));
    }
    if (!deliversBodyValue && (bodyExit == nullptr || (s == 0 ? !expected->assignableFrom(bodyExit)
                                                              : !expected->equals(bodyExit)))) {
        loopFails(
            graph,
            node,
            std::format(
                "its body graph returns a '{}', the {} is '{}'",
                typeText(bodyExit),
                s == 0 ? "state" : "next state and collected values",
                typeText(expected)));
    }
    if (terminalRecord) {
        // The terminal record replaces the loop's own value only: `(terminal, rounds)`, where the
        // terminal is the final state (the state itself for one state, the tuple of states for
        // several) and the rounds member is an `int`. The state and its collection layout are
        // still the body's and were checked above.
        Type *terminal =
            k == 1 ? stateTypes.front() : static_cast<Type *>(TupleType::create(stateTypes));
        const auto *record = dynamic_cast<const TupleType *>(valueType);
        if (terminal == nullptr || record == nullptr || record->size() != 2 ||
            record->typeAt(0) == nullptr || !record->typeAt(0)->equals(terminal) ||
            record->typeAt(1) == nullptr || record->typeAt(1)->code() != TypeCode::Int64) {
            loopFails(
                graph,
                node,
                std::format(
                    "its value is a '{}', a terminal record is '(terminal, int)' with terminal "
                    "'{}'",
                    typeText(valueType),
                    typeText(terminal)));
        }
    } else if (valueType != nullptr && valueType->code() == TypeCode::Stream) {
        // A repetition whose own value is a stream delivers the values of its rounds as positions
        // instead of collecting them (design/release streams 1.1): what a round hands out is the
        // element type. A state the body carries but the head does not declare reaches the name
        // after the loop through the terminal, not through a position: positions are the declared
        // states, a leading part of the state tuple. Whether a loop may deliver
        // follows from its form and its space; the builder decides it, and the value type it wrote
        // is the one statement of the decision -- so this check reads the type instead of asking
        // for a flag beside it. A round that hands out a run (`...`) is the one exception to
        // "delivering means nothing is collected": its body carries the run in the one slot after
        // the states, so the layout is still present, but the node's value is the stream of that
        // run's elements, not the slot's tuple. A head of no state has no state to hand on: the
        // stream's element is the value its body gives, which the builder read while it still
        // stood as the body's result.
        Type *element        = static_cast<const StreamType *>(valueType)->elemType();
        const bool streamRun = s == 1 && handsOutARun;
        if (s != 0 && !streamRun) {
            loopFails(
                graph,
                node,
                "it collects values into arrays and hands out a stream, and a repetition's own "
                "value is one or the other");
        }
        bool elementAgrees =
            element != nullptr &&
            (deliversBodyValue ? (bodyExit != nullptr && bodyExit->code() != TypeCode::Void &&
                                  element->assignableFrom(bodyExit))
                               : (streamRun || element->equals(expectedValue)));
        const bool deliversStates = s == 0 && !deliversBodyValue && !streamRun;
        if (deliversStates && !elementAgrees && element != nullptr) {
            // The positions are the declared states: the first D state types, or just the first
            // one when D is one. The stateType the builder wrote carries the rest as cells.
            const auto *stateTuple = dynamic_cast<const TupleType *>(expectedValue);
            if (stateTuple != nullptr && stateTuple->size() == k) {
                if (element->equals(stateTuple->typeAt(0))) {
                    elementAgrees = true;
                } else if (element->code() == TypeCode::Tuple) {
                    const auto *positions = static_cast<const TupleType *>(element);
                    if (positions->size() >= 2 && positions->size() < stateTuple->size()) {
                        bool prefix = true;
                        for (size_t j = 0; j < positions->size(); ++j) {
                            Type *position = positions->typeAt(j);
                            Type *state    = stateTuple->typeAt(j);
                            if (position != state &&
                                !(position && state && position->equals(state))) {
                                prefix = false;
                                break;
                            }
                        }
                        elementAgrees = prefix;
                    }
                }
            }
        }
        if (deliversStates) {
            Type *terminal = static_cast<const StreamType *>(valueType)->terminalType();
            if (terminal == nullptr || !terminal->equals(expectedValue)) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "its terminal is '{}', the state is '{}'",
                        typeText(terminal),
                        typeText(expectedValue)));
            }
        }
        if (!elementAgrees) {
            loopFails(
                graph,
                node,
                std::format(
                    "its value is a stream of '{}', {}",
                    typeText(element),
                    deliversBodyValue ? std::format("the body gives '{}'", typeText(bodyExit))
                                      : std::format("the state is '{}'", typeText(expectedValue))));
        }
    } else if (valueType == nullptr || !valueType->equals(expectedValue)) {
        loopFails(
            graph,
            node,
            std::format(
                "its value is a '{}', the {} is '{}'",
                typeText(valueType),
                s == 0 ? "state" : "state and collected arrays",
                typeText(expectedValue)));
    }
    if (hasCondPart) {
        Type *condExit = graph->node(LoopView(*graph, node).condResult())->dataType();
        if (condExit == nullptr || condExit->code() != TypeCode::Bool) {
            loopFails(
                graph,
                node,
                std::format("its condition graph returns a '{}', not a bool", typeText(condExit)));
        }
    }
    if (iterableAt == 1) {
        Type *sequence = graph->node(norm.front())->dataType();
        const bool intervalIterable =
            graph->loopIterableFormOf(node) == camel::core::LoopIterableForm::Interval;
        // A stream in a `for` head is a space like an array: the sequence its recipe holds
        // already has its elements, so a round reads one by position and the element type is the
        // one the stream's type states (`exec_plan.h`, `ExecLoop::cursorSlot`).
        const bool streamIterable = sequence != nullptr && sequence->code() == TypeCode::Stream;
        const char *spaceName     = intervalIterable   ? "an interval"
                                    : streamFields > 0 ? "several sequences"
                                    : streamIterable   ? "a stream"
                                                       : "an array";
        Type *element = nullptr;
        if (intervalIterable) {
            // The sequence is the pair of the interval's two bounds, not an array of its
            // elements: `for i in a..b` is fused by the compiler (design principles 4.2).
            const auto *bounds = sequence != nullptr && sequence->code() == TypeCode::Tuple
                                     ? static_cast<const TupleType *>(sequence)
                                     : nullptr;
            if (bounds == nullptr || bounds->size() != 2 || bounds->typeAt(0) == nullptr ||
                bounds->typeAt(1) == nullptr || bounds->typeAt(0)->code() != TypeCode::Int64 ||
                bounds->typeAt(1)->code() != TypeCode::Int64) {
                loopFails(
                    graph,
                    node,
                    std::format(
                        "it iterates an interval written as a '{}', not as its two integers",
                        typeText(sequence)));
            }
            element = Type::Int64();
        } else if (streamFields > 0) {
            // A space of several sequences, one of them a stream: the run writes the round's number
            // into the body's first port and pulls one element per stream component into the ports
            // after it, so the first port is the number -- the position the region reads the
            // counted components at -- and not an element of any one component.
            element = Type::Int64();
        } else {
            if (sequence == nullptr || (!streamIterable && sequence->code() != TypeCode::Array)) {
                loopFails(graph, node, std::format("it iterates over a '{}'", typeText(sequence)));
            }
            element = streamIterable ? static_cast<StreamType *>(sequence)->elemType()
                                     : static_cast<ArrayType *>(sequence)->firstDimensionElement();
        }
        Type *port = bodyType(bodyPorts().front());
        if (port == nullptr || element == nullptr || !port->assignableFrom(element)) {
            loopFails(
                graph,
                node,
                std::format(
                    "its body takes elements of type '{}' from {} of '{}'",
                    typeText(port),
                    spaceName,
                    typeText(element)));
        }
    }
}

size_t fallBackToCopyingUpdates(GraphDraft &body, uint32_t region) {
    const auto &table = camel::core::OperatorTable::instance();
    size_t retargeted = 0;
    for (size_t id = 0; id < body.nodeSlotCount(); ++id) {
        const auto ref     = static_cast<gc_node_ref_t>(id);
        const DraftNode *n = body.node(ref);
        if (n == nullptr || n->header.kind != GCNodeKind::Oper) {
            continue;
        }
        if (region != 0 && !body.regionWithin(body.nodeRegion(ref), region)) {
            continue;
        }
        const auto payload = body.payloadOf(n);
        if (payload.size() < sizeof(GCOperBody)) {
            continue;
        }
        // The form a loop owns its state with is the in-place form of a plain operator, and the
        // table names the plain form (`plainForm`). The rewrite names it by URI --
        // `retargetOperNode` takes no id. The group this loop was built against is not in hand
        // here, so this write does not re-select: what it writes is the record the loop lowering
        // decided on.
        const auto oper = reinterpret_cast<const GCOperBody *>(payload.data())->oper;
        if (const auto plain = table.plainForm(table.uri(oper)); plain.has_value()) {
            body.retargetOperNode(ref, *plain);
            ++retargeted;
        }
    }
    return retargeted;
}

} // namespace camel::runtime
