// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The four shaped operators' fast paths (see camel/execute/shaped_operators.h). One function per
 * shape, written next to the operator it runs and shared by every back end that runs a frame, so
 * that no back end writes a branch of its own for a conversion, a copy, a construction or a member
 * read.
 *
 * The bodies are the ones the node VM, the macro evaluator and the parallel scheduler each carried
 * a copy of. A caller that reports a failed conversion differently (the parallel scheduler reports
 * it at the node) keeps that in its own call site: the failure model belongs to the back end.
 */

#include "camel/execute/shaped_operators.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/reachable.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

#include <source_location>

namespace camel::execute {

namespace {

using camel::core::context::Frame;
using camel::core::rtdata::Object;
using camel::runtime::gc_data_idx_t;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;
using camel::runtime::GCNode;

/// Whether the plan of `graph` accepted its slot rows. An accepted plan's rows install the counted
/// members of a construction and the counted captures of a bind; a refused plan has no rows, so the
/// operator kernel itself writes them. When every plan accepts its rows this question and the
/// switch beside it go, with the old road.
bool rowsRunFor(const GCGraph &graph) {
    const camel::runtime::FrameLayout *layout = graph.frameLayout();
    if (layout == nullptr) {
        return false;
    }
    return camel::runtime::execPlanAtVersion(*layout).slotRowRefusal.empty();
}

/// The data slot of `ref` in the frame of its graph. Every plan caches this per node
/// (`ExecPlan::dataIndexByRef`), and the cache is filled with exactly this reading, so a node's own
/// record is the one place the answer comes from.
gc_data_idx_t slotOf(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    GUARD(node != nullptr, "a shaped operator's input resolved to no node.");
    return node->dataIndex;
}

/// CAST: the value converted to the type the node says it produces. A conversion that fails raises
/// the fault the conversion itself raises; where that fault is reported is the calling back end's
/// policy, so nothing is caught here.
slot_t runConversion(
    const GCGraph &graph, const camel::runtime::ExecNode &node, Frame &frame) {
    const auto inputs = node.normInputs();
    GUARD(!inputs.empty(), "a conversion must have one ordinary input.");
    const gc_data_idx_t srcIndex = slotOf(graph, inputs.front());
    camel::core::type::Type *srcType = frame.typeAt<camel::core::type::Type>(srcIndex);
    camel::core::type::Type *tgtType = node.node->dataType();
    const slot_t value               = frame.get<slot_t>(srcIndex);
    const slot_t result              = tgtType->castSlotFrom(value, srcType);
    // A conversion that answers its operand, or the element a rank-zero array holds, returns a
    // value the input already owns: the answer takes a reference of its own. A conversion that
    // makes a value answers the one reference it was made with.
    if (result == value) {
        camel::core::rtdata::retainReturnedValue(result);
    } else if (
        srcType->code() == camel::core::type::TypeCode::Array &&
        tgtType->code() != camel::core::type::TypeCode::Array) {
        const auto *array = camel::core::rtdata::fromSlot<const Array *>(value);
        if (array != nullptr && array->rank() == 0 && array->getSlot(0) == result) {
            camel::core::rtdata::retainReturnedValue(result);
        }
    }
    frame.set(node.node->dataIndex, result);
    return result;
}

/// COPY: a value of its own from the input -- a clone when the value is traced, the value itself
/// when it is not (values have no identity, design principles 3.5).
slot_t runClone(const GCGraph &graph, const camel::runtime::ExecNode &node, Frame &frame) {
    const auto inputs = node.normInputs();
    GUARD(!inputs.empty(), "a copy must have one ordinary input.");
    const gc_data_idx_t srcIndex = slotOf(graph, inputs.front());
    const camel::core::type::TypeCode srcCode = frame.codeAt(srcIndex);
    if (camel::core::type::isGCTraced(srcCode)) {
        Object *source   = frame.get<Object *>(srcIndex);
        auto *srcTypePtr = frame.typeAt<camel::core::type::Type>(srcIndex);
        Object *copy     = source->clone(camel::core::mm::autoSpace(), srcTypePtr, false);
        frame.set(node.node->dataIndex, copy);
        return camel::core::rtdata::toSlot(copy);
    }
    const slot_t value = frame.get<slot_t>(srcIndex);
    frame.set(node.node->dataIndex, value);
    return value;
}

/// A construction: an aggregate made from the template its first ordinary input carries and the
/// values it writes. A call of `:op/fill` takes its values from the ordinary inputs after the
/// template, and the components from its `with` constants (the values' own places when it has
/// none).
slot_t runConstruction(
    const GCGraph &graph, const camel::runtime::ExecNode &node, Frame &frame) {
    const auto inputs = node.normInputs();
    GUARD(!inputs.empty(), "a construction must have one ordinary input.");
    const gc_data_idx_t srcIndex = slotOf(graph, inputs.front());
    camel::core::type::Type *type = node.node->dataType();
    GUARD(
        camel::core::type::isGCTraced(type->code()),
        "a construction's target type is not GC-traced.");
    Object *templateValue = frame.get<Object *>(srcIndex);
    GUARD(templateValue != nullptr, "a construction's template value is null.");
    Object *made = templateValue->clone(camel::core::mm::autoSpace(), type, false);
    GUARD(made != nullptr, "a construction's target value is null.");
    const size_t fieldCount = inputs.size() - 1;
    if (!node.withInputs().empty()) {
        GUARD(node.withInputs().size() == fieldCount, "a construction names a slot per value.");
    }
    // Each value is read from the frame as it is written into the target, and each component is
    // asked of the construction at that same step: neither the values nor the slots are gathered
    // into an array first. An accepted plan's rows install the counted members of this
    // construction; a refused plan has no rows, so the operator writes every member itself (see
    // rowsRunFor).
    camel::core::rtdata::writeRuntimeFillSlots(
        made,
        type,
        fieldCount,
        [&graph, &node](size_t k) {
            const auto slot = camel::runtime::constructionSlotAt(graph, node.ref, k);
            GUARD(slot.has_value(), "a construction's slot is not a constant.");
            return *slot;
        },
        [&graph, &frame, &inputs](size_t k) {
            return frame.get<slot_t>(slotOf(graph, inputs[k + 1]));
        },
        rowsRunFor(graph));
    frame.set(node.node->dataIndex, made);
    return camel::core::rtdata::toSlot(made);
}

/// A member read: one member of a tuple (by place, `:op/access`) or of a struct (by key,
/// `:op/access_key`) read out of the value, the member being the call's `with` constant.
slot_t runAccess(const GCGraph &graph, const camel::runtime::ExecNode &node, Frame &frame) {
    const auto inputs  = node.normInputs();
    const auto members = node.withInputs();
    GUARD(inputs.size() == 1 && members.size() == 1, "an access must have a value and a member.");
    const gc_data_idx_t srcIndex = slotOf(graph, inputs.front());
    const slot_t member          = frame.get<slot_t>(slotOf(graph, members.front()));
    const auto *body             = node.bodyAs<camel::runtime::GCOperBody>();
    GUARD(body != nullptr, "an access must name its operator.");
    if (body->oper == camel::core::constructedOperators().access) {
        const int64_t place = camel::core::rtdata::fromSlot<int64_t>(member);
        auto *tuple         = frame.get<Tuple *>(srcIndex);
        GUARD(tuple != nullptr, "an access's tuple value is null.");
        GUARD(
            place >= 0 && static_cast<size_t>(place) < tuple->size(),
            "an access's tuple index is out of bounds.");
        const slot_t value = tuple->get<slot_t>(static_cast<size_t>(place));
        camel::core::rtdata::retainReturnedValue(value);
        frame.set(node.node->dataIndex, value);
        return value;
    }
    auto *text = camel::core::rtdata::fromSlot<::String *>(member);
    GUARD(text != nullptr, "an access by name must carry the name.");
    const std::string key = text->toString();
    auto *object          = frame.get<Struct *>(srcIndex);
    GUARD(object != nullptr, "an access's struct value is null.");
    auto *structType   = frame.typeAt<camel::core::type::Type>(srcIndex);
    const slot_t value = object->get<slot_t>(key, structType);
    camel::core::rtdata::retainReturnedValue(value);
    frame.set(node.node->dataIndex, value);
    return value;
}

} // namespace

slot_t runBind(
    const camel::runtime::Program &program, const GCGraph &graph,
    const camel::runtime::ExecNode &node, Frame &frame) {
    // A bind names its graph by value, or by the environment-table key of a top-level function or
    // generic instance: the key is resolved in the table the graph reads its names in, the same
    // lookup a direct call by name takes.
    GCGraph *target = program.calleeOf(program.enclosingTable(graph), graph, node.ref);
    GUARD(target != nullptr, "a bind names a graph that is not in the program.");
    const camel::runtime::EnvTable *table = camel::runtime::holderTableOf(program, target);
    auto *function = ::Function::create(
        target,
        target->closureTupleType(),
        camel::core::mm::autoSpace(),
        table);
    GUARD(function != nullptr, "a bind's function value is null.");
    const auto captures = node.withInputs();
    Tuple *closure                                = nullptr;
    const camel::core::type::TupleType *tupleType = nullptr;
    if (!captures.empty()) {
        closure = function->tuple();
        GUARD(closure != nullptr, "a bind's closure storage is null.");
        tupleType = function->tupleType();
        for (size_t k = 0; k < captures.size(); ++k) {
            const camel::core::type::Type *captureType = tupleType->typeAt(k);
            // An accepted plan's rows install a counted capture; a refused plan has none, so the
            // bind writes it here with the plain words (see rowsRunFor).
            if (rowsRunFor(graph) && camel::core::type::isGCTraced(captureType->code())) {
                continue;
            }
            const slot_t value = frame.get<slot_t>(slotOf(graph, captures[k]));
            CAMEL_ASSERT_NOT_VIEW(value, captureType, "a closure capture");
            closure->set<slot_t>(k, value, tupleType);
        }
    }
    frame.set(node.node->dataIndex, function);
    return camel::core::rtdata::toSlot(function);
}

slot_t runBind(
    const camel::runtime::Program &program, const GCGraph &graph, gc_node_ref_t ref, Frame &frame) {
    const GCNode *record = graph.node(ref);
    GUARD(record != nullptr, "a bind's node resolved to nothing.");
    const auto with = graph.withInputsOf(ref);
    camel::runtime::ExecNode node;
    node.ref       = ref;
    node.node      = record;
    node.with      = with.data();
    node.withCount = static_cast<uint32_t>(with.size());
    return runBind(program, graph, node, frame);
}

slot_t runShapedOperator(
    const GCGraph &graph, const camel::runtime::ExecNode &node, Frame &frame) {
    switch (node.shape) {
    case OperShape::Conversion:
        return runConversion(graph, node, frame);
    case OperShape::Clone:
        return runClone(graph, node, frame);
    case OperShape::Construction:
        return runConstruction(graph, node, frame);
    case OperShape::Access:
        return runAccess(graph, node, frame);
    // No kind stands for an entering, a refinement, a read of a last element, a read of a
    // length or a read of the emptiness: all are OPER nodes with their own kernel
    // (`operators/cast.cpp`), and this function runs a *kind's* frame. The labels name the shapes
    // the switch would otherwise leave out, and they reach the answer the kind's absence deserves.
    case OperShape::Entering:
    case OperShape::Refining:
    case OperShape::LastElement:
    case OperShape::LengthOnly:
    case OperShape::Emptiness:
    case OperShape::None:
        break;
    }
    GUARD(false, "a shaped operator was run on a node that is not one of the four.");
    return NullSlot;
}

slot_t runShapedOperator(const GCGraph &graph, gc_node_ref_t ref, Frame &frame) {
    const GCNode *record = graph.node(ref);
    GUARD(record != nullptr, "a shaped operator's node resolved to nothing.");
    const auto norm = graph.normInputsOf(ref);
    const auto with = graph.withInputsOf(ref);
    camel::runtime::ExecNode node;
    node.ref       = ref;
    node.node      = record;
    node.norm      = norm.data();
    node.normCount = static_cast<uint32_t>(norm.size());
    node.with      = with.data();
    node.withCount = static_cast<uint32_t>(with.size());
    node.body      = record->hasPayload() ? graph.nodePayloadBytes(ref).data() : nullptr;
    node.shape     = camel::runtime::inlineShapeOf(graph, ref);
    return runShapedOperator(graph, node, frame);
}

} // namespace camel::execute