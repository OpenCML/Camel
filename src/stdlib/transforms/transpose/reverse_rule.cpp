// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The transposed member of a function that declares `#vjp(rule)`.
 *
 * `jvp` lifts a call of such a function to a call of a linear stub of it (`jvp.cpp`,
 * `liftDeclaredReverse`), and the stub declares the same rule. The stub's body states that a
 * reverse-only function has no forward, so the transposed member does not read the body at all: it
 * is the rule, called with the values the stub was given and the cotangent of its result, and each
 * direction's cotangent is the rule's gradient for that parameter, taken by position.
 */

#include "split_internal.h"
#include "transpose/cotangent.h"
#include "transpose/signature.h"
#include "transpose/walk.h"

#include "camel/core/derivative.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/draft_session.h"

namespace camel::transforms {

namespace rt = camel::runtime;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

bool planReverseRuleMember(
    TransposeState &state, camel::runtime::GCGraph *stub, std::ostream &os,
    const std::vector<bool> &participates, FunctionType *&signature) {
    const auto refuse = [&](std::string_view why) {
        os << "TRANSPOSE function=" << stub->name() << " skip=call-no-transpose why=" << why
           << '\n';
        return false;
    };
    const FunctionType *stubType = stub->funcType();
    // A rule argument the environment tables name is a by-name entry: the program the graph runs
    // in answers the key (`Program::ruleGraphs`).
    const std::vector<rt::GCGraph *> rules =
        state.program != nullptr ? state.program->ruleGraphs(*stub) : stub->ruleGraphs();
    const rt::GCGraph *ruleGraph = rules.empty() ? nullptr : rules.front();
    if (stubType == nullptr || ruleGraph == nullptr || !state.program->holds(*ruleGraph)) {
        return refuse("the declaration's rule is not a graph of the program");
    }
    const FunctionType *ruleType = ruleGraph->funcType();
    // The stub takes the values and then their directions, and the call marks the directions.
    const size_t values = stubType->normTypesCount() / 2;
    if (participates.size() != stubType->normTypesCount() || values == 0 || ruleType == nullptr ||
        ruleType->normTypesCount() != values + 1) {
        return refuse("the rule does not take the stub's values and one cotangent");
    }
    for (size_t i = 0; i < participates.size(); ++i) {
        if (participates[i] != (i >= values)) {
            return refuse("the call does not mark exactly the directions as tangents");
        }
    }
    // Which parameters the rule answers a gradient for: the ones whose type has a tangent space,
    // in the order they stand -- the rule answers the one gradient itself, or a tuple of them.
    std::vector<size_t> differentiable;
    for (size_t i = 0; i < values; ++i) {
        if (camel::core::tangentSpaceOf(stubType->normTypeAt(i)).hasSpace()) {
            differentiable.push_back(i);
        }
    }
    const auto *ruleTuple =
        ruleType->exitType() != nullptr &&
                ruleType->exitType()->code() == camel::core::type::TypeCode::Tuple
            ? static_cast<const TupleType *>(ruleType->exitType())
            : nullptr;
    if (differentiable.empty() ||
        (differentiable.size() > 1 &&
         (ruleTuple == nullptr || ruleTuple->size() != differentiable.size()))) {
        return refuse("the rule's answer is not one gradient per differentiable parameter");
    }
    needsOf(state, state.program, stub, participates).clear();
    signature = transposeSignature(stub->funcType(), participates, nullptr, nullptr, false);
    if (signature == nullptr || signature->normTypesCount() != values + 1) {
        return refuse("the stub has no transposed signature");
    }
    return true;
}

bool buildReverseRuleMember(
    TransposeState &state, camel::runtime::GCGraph *stub,
    camel::runtime::GraphTransaction &transaction, std::ostream &os,
    const std::vector<bool> &participates, FunctionType *signature) {
    const auto refuse = [&](std::string_view why) {
        os << "TRANSPOSE function=" << stub->name() << " skip=call-no-transpose why=" << why
           << '\n';
        return false;
    };
    const FunctionType *stubType = stub->funcType();
    const std::vector<rt::GCGraph *> rules =
        state.program != nullptr ? state.program->ruleGraphs(*stub) : stub->ruleGraphs();
    const rt::GCGraph *ruleGraph = rules.empty() ? nullptr : rules.front();
    if (stubType == nullptr || ruleGraph == nullptr) {
        return refuse("the declaration's rule is not a graph of the program");
    }
    const GraphId ruleId         = ruleGraph->id();
    const FunctionType *ruleType = ruleGraph->funcType();
    const size_t values          = stubType->normTypesCount() / 2;
    std::vector<size_t> differentiable;
    for (size_t i = 0; i < values; ++i) {
        if (camel::core::tangentSpaceOf(stubType->normTypeAt(i)).hasSpace()) {
            differentiable.push_back(i);
        }
    }
    const auto *ruleTuple =
        ruleType->exitType() != nullptr &&
                ruleType->exitType()->code() == camel::core::type::TypeCode::Tuple
            ? static_cast<const TupleType *>(ruleType->exitType())
            : nullptr;
    const GraphId member = transaction.id();
    auto &draft          = transaction.edit();
    draft.setFuncType(signature);
    std::vector<gc_node_ref_t> ports;
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        Type *const type         = signature->normTypeAt(i);
        const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
        draft.appendNormPort(port);
        ports.push_back(port);
    }
    // rule(x.., ct): the stub's values in the order they stand, then the cotangent of its result.
    Type *const gradientsType = ruleType->exitType();
    const gc_node_ref_t gradients =
        draft.addFuncNode(ruleId, gradientsType, 0, draft.allocateRuntimeSlot(gradientsType));
    draft.setNormInputs(gradients, ports);
    draft.addDependency(ruleId);
    std::vector<gc_node_ref_t> answers;
    size_t next = 0;
    for (size_t i = 0; i < values; ++i) {
        Type *const gradientType = camel::core::gradientTypeOf(stubType->normTypeAt(i));
        if (next < differentiable.size() && differentiable[next] == i) {
            if (differentiable.size() == 1) {
                answers.push_back(gradients);
            } else {
                const gc_node_ref_t part =
                    draft.addMemberReadNode(ruleTuple->typeAt(next), static_cast<uint32_t>(next));
                draft.setNormInputs(part, std::span<const gc_node_ref_t>(&gradients, 1));
                answers.push_back(part);
            }
            ++next;
        } else if (const auto zero = camel::core::discreteZeroSlot(stubType->normTypeAt(i))) {
            answers.push_back(draft.materializeStaticValue(*zero, gradientType, 0));
        } else {
            return refuse("a parameter without a tangent space has no zero to answer");
        }
    }
    const gc_node_ref_t answer = fillTuple(draft, signature->exitType(), answers);
    draft.setExitNode(answer);
    draft.setOutputNode(answer);
    draft.setReturnNode(answer, rt::GCReturnKind::Self);
    os << "TRANSPOSE function=" << stub->name() << " graph=" << rt::toValue(member)
       << " type=" << signature->toString() << " source=reverse-rule\n";
    return true;
}

} // namespace camel::transforms
