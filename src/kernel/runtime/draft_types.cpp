// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Type re-inference on a graph draft (see draft_types.h).
 */

#include "camel/runtime/draft_types.h"
#include "camel/runtime/draft.h"

#include "camel/core/context/context.h"
#include "camel/core/mm/alloc/growable.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/node_operator.h"

#include "camel/graph/graph_view.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

namespace camel::runtime {

namespace type = camel::core::type;

namespace {

/// Alive nodes in dependency order (every node after its inputs).
std::vector<gc_node_ref_t> dependencyOrder(const GraphDraft &draft) {
    std::vector<uint8_t> state(draft.nodeSlotCount(), 0);
    std::vector<gc_node_ref_t> order;
    order.reserve(draft.nodeCount());
    std::function<void(gc_node_ref_t)> visit = [&](gc_node_ref_t id) {
        if (id >= state.size() || state[id] != 0 || !draft.alive(id)) {
            return;
        }
        state[id] = 1;
        for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
            for (gc_node_ref_t in : inputs) {
                visit(in);
            }
        }
        state[id] = 2;
        order.push_back(id);
    };
    for (gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        visit(id);
    }
    return order;
}

type::Type *typeOf(const GraphDraft &draft, gc_node_ref_t id) {
    const auto *h = draft.header(id);
    return h ? h->dataType : nullptr;
}

/// The value of a node that is a constant, for resolvers that take constant arguments.
std::optional<slot_t> staticSlotOf(const GraphDraft &draft, gc_node_ref_t id) {
    const auto *h = draft.header(id);
    if (!h || h->kind != GCNodeKind::Data || h->dataIndex >= 0) {
        return std::nullopt;
    }
    const auto index = static_cast<size_t>(-h->dataIndex);
    if (index >= draft.staticSlots().size()) {
        return std::nullopt;
    }
    return draft.staticSlots()[index];
}

std::optional<type::Type *> operResultType(const GraphDraft &draft, gc_node_ref_t id) {
    const auto *body = reinterpret_cast<const GCOperBody *>(draft.payloadOf(id).data());
    // The rule a call is typed through is the one the context the program is of holds: its
    // signature names the nominal types that context's declarations wrote. A program made outside
    // a context has no rules, and a node of it keeps the type it was given.
    const std::shared_ptr<camel::core::context::Context> context =
        draft.program() != nullptr ? draft.program()->context() : nullptr;
    if (context == nullptr) {
        return std::nullopt;
    }
    const auto resolver = context->resolverOf(std::string(body->uri()));
    if (!resolver) {
        return std::nullopt;
    }
    type::type_vec_t with, norm;
    std::vector<type::StaticArg> statics;
    for (gc_node_ref_t in : draft.withInputsOf(id)) {
        with.push_back(typeOf(draft, in));
    }
    for (gc_node_ref_t in : draft.normInputsOf(id)) {
        norm.push_back(typeOf(draft, in));
        statics.push_back(staticSlotOf(draft, in));
    }
    // The with-arguments' constants follow the ordinary ones (kernel order).
    for (gc_node_ref_t in : draft.withInputsOf(id)) {
        statics.push_back(staticSlotOf(draft, in));
    }
    // The arguments in kernel order, the statics aligned with them.
    camel::core::joinKernelArguments(body->uri(), norm, with);
    for (type::Type *t : with) {
        if (!t) {
            return std::nullopt;
        }
    }
    for (type::Type *t : norm) {
        if (!t) {
            return std::nullopt;
        }
    }
    // Without a constant argument the answer depends on the argument types alone and is kept
    // (operatorOverloadType): a rewrite re-infers every node it touches, at every commit.
    const bool anyStatic = std::any_of(statics.begin(), statics.end(), [](const auto &arg) {
        return arg.value.has_value() || arg.elements.has_value();
    });
    if (!anyStatic) {
        const type::FunctionType *overload = operatorOverloadType(context, body->uri(), with, norm);
        return overload ? std::optional<type::Type *>(overload->exitType()) : std::nullopt;
    }
    try {
        const auto resolved = resolver->resolveWith(with, norm, statics);
        if (!resolved || !*resolved) {
            return std::nullopt;
        }
        return (*resolved)->exitType();
    } catch (const camel::core::mm::MemoryExhausted &) {
        throw; // the permanent space is full: not a reason to keep the node's type
    } catch (const std::exception &) {
        return std::nullopt; // the node keeps the type compilation gave it
    }
}

/// The type a member read has when the value it reads has the type it has now.
std::optional<type::Type *>
memberReadResultType(const GraphDraft &draft, const camel::runtime::MemberRead &read) {
    type::Type *source = typeOf(draft, read.value);
    if (!source) {
        return std::nullopt;
    }
    if (read.kind == MemberKind::TupleIndex && source->code() == type::TypeCode::Tuple) {
        auto *tuple = static_cast<type::TupleType *>(source);
        if (read.place < tuple->size()) {
            return tuple->typeAt(read.place);
        }
    }
    if (read.kind == MemberKind::StructKey && source->code() == type::TypeCode::Struct) {
        auto *strct = static_cast<type::StructType *>(source);
        if (const auto field = strct->findField(read.key)) {
            return strct->typeAt(*field);
        }
    }
    return std::nullopt;
}

std::optional<type::Type *> nodeResultType(const GraphDraft &draft, gc_node_ref_t id) {
    // `viewKindOf(Dead)` answers `Data`, so the place a removed node leaves behind is asked about
    // first: it is not a node of the view and no arm below may answer a type for it.
    if (!draft.view().contains(id)) {
        return std::nullopt;
    }
    const auto *h = draft.header(id);
    switch (draft.view().kindOf(id)) {
    case camel::graph::NodeKind::Data: {
        const auto value = staticSlotOf(draft, id);
        if (!value || !h->dataType) {
            return std::nullopt;
        }
        return camel::core::ValueTypeRefinerRegistry::instance().refine(*value, h->dataType);
    }
    case camel::graph::NodeKind::Oper:
        // A member read's type is the member's, which the operator's signature cannot say (its
        // result is a type variable the `with` argument settles).
        if (const auto read = camel::runtime::memberReadOf(draft, id)) {
            return memberReadResultType(draft, *read);
        }
        return operResultType(draft, id);
    case camel::graph::NodeKind::Gate: {
        // The **first** input is the value a gate forwards (design principles 3.1).
        // The inputs after it are the reads the gate takes, whose types are not its own --
        // exactly what a copy (asked above by its shape) does, and what the schedulers and the
        // C++ backend already read.
        const auto inputs = draft.normInputsOf(id);
        return inputs.empty() ? std::nullopt : std::optional(typeOf(draft, inputs.front()));
    }
    case camel::graph::NodeKind::Pick: {
        // The arms' values follow the selector in the branch's norm inputs.
        const auto inputs = draft.normInputsOf(id);
        if (inputs.size() < 2) {
            return std::nullopt;
        }
        const auto arms   = inputs.subspan(1);
        type::Type *first = typeOf(draft, arms.front());
        for (gc_node_ref_t arm : arms) {
            if (typeOf(draft, arm) != first) {
                return std::nullopt;
            }
        }
        return first;
    }
    case camel::graph::NodeKind::Func: {
        const auto *calleeGraph = draft.calleeGraphOf(id);
        const auto *callee      = calleeGraph ? calleeGraph->funcType() : nullptr;
        if (!callee || !callee->hasExitType()) {
            return std::nullopt;
        }
        return callee->loweredExitType();
    }
    default:
        return std::nullopt;
    }
}

} // namespace

std::optional<type::Type *> inferOperNodeType(const GraphDraft &draft, gc_node_ref_t id) {
    return operResultType(draft, id);
}

size_t reinferDraftTypes(GraphDraft &draft) {
    size_t changed = 0;
    for (gc_node_ref_t id : dependencyOrder(draft)) {
        const auto *h = draft.header(id);
        if (!h || h->dataIndex == 0) {
            continue; // no value (control-only nodes)
        }
        const auto result = nodeResultType(draft, id);
        // Only ever sharpen a type: a resolver may know less than compilation did.
        if (result && *result && *result != h->dataType &&
            (!h->dataType || h->dataType->assignableFrom(*result))) {
            draft.setNodeDataType(id, *result);
            ++changed;
        }
    }

    // The function type follows the ports and the value the graph RETURNS: the node the return
    // names, not the one the exit names. A graph that declares `void` hands on the value it
    // computes and records no return (the `void` exemption in `graph_edges.cpp`), so its exit
    // node's type is not a result type -- typing the signature from that node left the graph
    // declaring a value nothing returns, which a back end that writes the declared slot refuses to
    // compile. A graph with no return node has no result to re-infer; one that has a return is
    // typed by it.
    type::FunctionType *funcType = draft.funcType();
    if (!funcType) {
        return changed;
    }
    type::param_vec_t withTypes, normTypes;
    bool differs = false;
    // The port of a `var` parameter holds the variable; the parameter is typed by its value.
    const auto portType = [&](gc_node_ref_t port, type::Type *declared) {
        type::Type *t = type::valueTypeOf(typeOf(draft, port));
        differs |= t && t != declared;
        return t ? t : declared;
    };
    if (draft.withPorts().size() != funcType->withTypesCount() ||
        draft.normPorts().size() != funcType->normTypesCount()) {
        return changed;
    }
    for (size_t i = 0; i < draft.withPorts().size(); ++i) {
        withTypes.emplace_back(
            portType(draft.withPorts()[i], funcType->withTypeAt(i)),
            funcType->withIsVarAt(i));
    }
    for (size_t i = 0; i < draft.normPorts().size(); ++i) {
        normTypes.emplace_back(
            portType(draft.normPorts()[i], funcType->normTypeAt(i)),
            funcType->normIsVarAt(i));
    }
    type::Type *exitType = funcType->hasExitType() ? funcType->exitType() : nullptr;
    const gc_node_ref_t result = draft.returnNode();
    if (result != kInvalidNodeRef) {
        const gc_node_ref_t value = draft.resolveForwardedValueRef(result);
        // What the body returns is the lowered exit; the signature keeps the declared result.
        type::Type *returned = typeOf(draft, value != kInvalidNodeRef ? value : result);
        type::Type *t        = returned != nullptr ? funcType->declaredResultOf(returned) : nullptr;
        if (t && t != exitType && exitType) {
            exitType = t;
            differs  = true;
        }
    }
    if (differs) {
        // The parameters keep their names: they are how diagnostics, graph dumps and
        // translations refer to them. The new signature is interned, so re-inferring a graph
        // at every commit of a rewrite asks the type table for the same object again.
        type::FunctionTypeFactory factory;
        factory.setHasCompileInfo(funcType->hasArgNames());
        factory.setExitType(exitType);
        factory.setResources(funcType->resources());
        size_t arg      = 0;
        const auto name = [&]() {
            return funcType->hasArgNames() ? std::string(funcType->argNameAt(arg++))
                                           : std::string();
        };
        size_t withAt = 0;
        for (const auto &[t, isVar] : withTypes) {
            factory.addWithArg(name(), t, isVar, funcType->withNeedsCompileTimeAt(withAt++));
        }
        for (const auto &[t, isVar] : normTypes) {
            factory.addNormArg(name(), t, isVar);
        }
        draft.setFuncType(factory.build());
    }
    return changed;
}

} // namespace camel::runtime
