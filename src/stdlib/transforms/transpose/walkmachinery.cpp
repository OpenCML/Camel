// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The pieces of the walk that are reached from more than one place and are not the walk itself: the
 * one line a refusal is written on, the one place a parameter's shape is recorded, the four
 * questions about a **type and its zero** (the cotangent space of a type, the cotangent space of a
 * value, the zero a type states, and the zero of a value), **the sum of two cotangents in a space**
 * with the aggregate it is assembled into, and **the cotangent bookkeeping** -- which place the
 * answer is about, which node is a constant, which value can hold a cotangent, where a zero goes,
 * one position's cotangent, the join of a value read member by member, and one branch arm's answer.
 *
 * They moved out of `buildTransposeMember` so the node families can reach them without a second
 * copy each. What stays behind is the walk (`transpose/walk.cpp`); what these are handed is
 * `WalkContext`
 * (`transpose/walk.h`), which is why it carries the draft, the forward table, the fact that some
 * cotangent could not be summed and the tables the bookkeeping reads.
 */

#include "camel/core/derivative.h"
#include "camel/core/forward.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/region_roots.h"
#include "transpose/walk.h"

#include "camel/runtime/node_operator_view.h"
#include "law_readings.h"
#include "lift.h"
#include "rule_expand.h"
#include "transpose/cotangent.h"
#include "transpose/rules.h"
#include "transpose/signature.h"

#include "camel/core/derivative.h"
#include "camel/core/mm.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rule_index.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/graph.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::transforms {

uint32_t executingRegionOf(const rt::GCGraph &graph, gc_node_ref_t ref) {
    return camel::runtime::decidingRegionOf(graph.view(), ref);
}

using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;

void refuseMember(WalkContext &ctx, TransposeRefusalCause cause, std::optional<size_t> param) {
    // A site that stops the walk on a value whose type has no cotangent space has already named the
    // step that stopped it. A later site reached on the way out describes what it could not do once
    // the answer was refused, and letting it replace the cause hands the reader the wrong step --
    // `a parameter is never read` after a value that *was* read lost its cotangent.
    if (ctx.state.refusal.lookup == "no-tangent-space") {
        // The line is still written, so the site's own continuation reads as a reading and not as
        // a fragment: what changed is only that the sentence stays the one the first stop recorded.
        ctx.os << "TRANSPOSE function=" << ctx.function->name()
               << " skip=" << transposeRefusalWord(cause);
        return;
    }
    ctx.state.refusal       = TransposeRefusal{cause, param};
    ctx.state.refusal.graph = ctx.function->name();
    ctx.os << "TRANSPOSE function=" << ctx.function->name()
           << " skip=" << transposeRefusalWord(cause);
}

void noteUnstatedParameterOf(WalkContext &ctx, size_t param) {
    Type *const paramType  = ctx.function->funcType()->normTypeAt(param);
    const std::string type = paramType != nullptr ? paramType->toString() : std::string();
    std::string name;
    const FunctionType *const signatureType = ctx.function->funcType();
    if (signatureType->hasArgNames()) {
        // One-based place in the written signature, past the `with` types: the same arithmetic
        // the refusal record uses, so the name is the parameter's and not its neighbour's.
        const size_t named = signatureType->withTypesCount() + param;
        if (named < signatureType->argNamesCount()) {
            name = std::string(signatureType->argNameAt(named));
        }
    }
    if (!ctx.state.shapeWanted) {
        ctx.state.shapeWanted = true;
        ctx.state.shapeParam  = param;
        ctx.state.shapeType   = type;
        ctx.state.shapeName   = name;
    }
    ctx.state.refusal.paramName = name;
    ctx.state.refusal.paramType = type;
}

bool askForParametersBehind(
    const WalkContext &ctx, gc_node_ref_t value,
    const std::function<bool(gc_node_ref_t)> &askForParameterValue,
    const std::vector<size_t> &portParameter) {
    if (ctx.function == nullptr || value >= ctx.function->nodeCount()) {
        return false;
    }
    const auto ports        = ctx.function->normPorts();
    const size_t paramCount = ctx.function->funcType()->normTypesCount();
    bool learned            = false;
    std::vector<gc_node_ref_t> pending{value};
    std::unordered_set<gc_node_ref_t> seen;
    while (!pending.empty()) {
        const gc_node_ref_t at = pending.back();
        pending.pop_back();
        if (at >= ctx.function->nodeCount() || !seen.insert(at).second) {
            continue;
        }
        for (size_t port = 0; port < ports.size(); ++port) {
            if (ports[port] != at) {
                continue;
            }
            const size_t param = port < portParameter.size() ? portParameter[port] : paramCount;
            // A parameter whose place the answer is about has no value port -- the walk asks for
            // its value as a capture. So does a discrete parameter (`int`, `bool`): the answer
            // holds its zero, and with no place outside the answer asked (`participates` empty)
            // the graph carries no port for it -- its value rides in the residuals of a cut's
            // backward half, and a member with no residuals has to be handed it when a rule
            // reads it.
            const Type *const paramType =
                param < paramCount ? ctx.function->funcType()->normTypeAt(param) : nullptr;
            const bool carriesNoPort =
                participatesInTheAnswer(ctx, param) ||
                ((ctx.participates == nullptr || ctx.participates->empty()) &&
                 camel::core::isTypedZeroSlot(paramType));
            if (param < paramCount && carriesNoPort && askForParameterValue(at)) {
                learned = true;
            }
            break;
        }
        for (const gc_node_ref_t input : ctx.function->normInputsOf(at)) {
            pending.push_back(input);
        }
        for (const gc_node_ref_t input : ctx.function->withInputsOf(at)) {
            pending.push_back(input);
        }
    }
    return learned;
}

// The arm walk and the member walk report the same operand failure with two differences: the
// extents question only the arm asks, and the `node=` only the member prints.
void refuseOperandCotangent(
    WalkContext &ctx, gc_node_ref_t ref, std::string_view uri,
    std::span<const gc_node_ref_t> inputs, size_t position, std::string_view rule,
    std::string_view why, bool noInstance, std::optional<size_t> unboundSlot, bool refusedAtTheLaw,
    bool offersExtentsLaw, bool ranksNameNode,
    const std::function<bool(gc_node_ref_t)> &askForParameterValue,
    const std::vector<size_t> &portParameter) {
    if (refusedAtTheLaw) {
        return;
    }
    std::optional<size_t> unstated;
    if (!noInstance && unboundSlot.has_value() && *unboundSlot < inputs.size()) {
        const camel::graph::FrozenGraphAdapter face(*ctx.function);
        unstated = unstatedParameterBehind(
            &face,
            inputs[*unboundSlot],
            portParameter,
            ctx.function->funcType()->normTypesCount(),
            ctx.function->nodeCount());
    }
    if (!unstated.has_value() && offersExtentsLaw && noInstance) {
        unstated = unstatedParameterForExtentsLaw(ctx, uri, inputs, portParameter);
    }
    if (unstated.has_value()) {
        refuseMember(ctx, TransposeRefusalCause::ParameterShape, *unstated);
        noteUnstatedParameterOf(ctx, *unstated);
        ctx.os << " uri=" << uri << " node=" << ref << " position=" << position
               << " param=" << *unstated << " param-type=" << ctx.state.refusal.paramType << '\n';
        return;
    }
    if (!noInstance) {
        if (unboundSlot.has_value() && *unboundSlot < inputs.size() &&
            askForParametersBehind(
                ctx,
                inputs[*unboundSlot],
                askForParameterValue,
                portParameter)) {
            return;
        }
        refuseMember(ctx, TransposeRefusalCause::LawReadsAValue);
        ctx.os << " uri=" << uri << " position=" << position << " unbound-operand="
               << (unboundSlot.has_value() ? std::to_string(*unboundSlot) : "-")
               << " operand-types=";
        for (size_t operand = 0; operand < inputs.size(); ++operand) {
            const camel::runtime::GCNode *const inputNode = ctx.function->node(inputs[operand]);
            ctx.os << (operand == 0 ? "" : ",")
                   << (inputNode != nullptr ? camel::core::type::typeToString(inputNode->dataType())
                                            : std::string("?"));
        }
        ctx.os << " reason=" << why << '\n';
        return;
    }
    refuseMember(ctx, TransposeRefusalCause::RuleRanks);
    ctx.state.refusal.node = ref;
    ctx.state.refusal.uri  = std::string(uri);
    ctx.state.refusal.rule = std::string(rule);
    {
        const camel::graph::FrozenGraphAdapter face(*ctx.function);
        ctx.state.refusal.ranks = operandRanksText(&face, inputs);
    }
    ctx.state.refusal.expansion = std::string(why);
    ctx.os << " uri=" << uri << " rule=" << rule;
    if (ranksNameNode) {
        ctx.os << " node=" << ref;
    }
    ctx.os << " position=" << position << " ranks=" << ctx.state.refusal.ranks
           << " operands=" << inputs.size() << " reason=" << why << '\n';
}

LengthlessReadAnswer transposeLengthlessElementRead(
    WalkContext &ctx, gc_node_ref_t ref, gc_node_ref_t cotangent,
    const std::function<gc_node_ref_t(gc_node_ref_t)> &forward,
    const std::function<void(gc_node_ref_t, gc_node_ref_t)> &deliver,
    const std::function<bool(gc_node_ref_t)> &askForParameterValue,
    const std::vector<size_t> &portParameter, bool ranksNameNode) {
    const auto *const body = ctx.function != nullptr
                                 ? ctx.function->nodeBodyAs<camel::runtime::GCOperBody>(ref)
                                 : nullptr;
    // The two-operand `:op/idx_arr` is the read of one element; at three operands the same URI is
    // `index_into_axis`, which is not this read.
    if (body == nullptr || body->uri() != camel::core::uri::IndexArr) {
        return LengthlessReadAnswer::NotThisRead;
    }
    const auto inputs = ctx.function->normInputsOf(ref);
    if (inputs.size() != 2) {
        return LengthlessReadAnswer::NotThisRead;
    }
    const camel::runtime::GCNode *const sourceNode = ctx.function->node(inputs[0]);
    const camel::runtime::GCNode *const indexNode  = ctx.function->node(inputs[1]);
    const Type *const sourceType = sourceNode != nullptr ? sourceNode->dataType() : nullptr;
    const Type *const indexType  = indexNode != nullptr ? indexNode->dataType() : nullptr;
    const auto *const sourceArray =
        sourceType != nullptr && sourceType->code() == camel::core::type::TypeCode::Array
            ? static_cast<const ArrayType *>(sourceType)
            : nullptr;
    // The array is rank one and states no length, and the index is an integer: the one shape the
    // law below answers and the one shape whose type does not state the length the law needs.
    if (sourceArray == nullptr || sourceArray->rank() != 1 || sourceArray->anyRank() ||
        camel::core::type::statedExtentsOf(sourceType).has_value() || indexType == nullptr ||
        !camel::core::type::isIntegerScalar(indexType->code())) {
        return LengthlessReadAnswer::NotThisRead;
    }
    const gc_node_ref_t forwardSource = forward(inputs[0]);
    if (forwardSource == rt::kInvalidNodeRef) {
        // The value the read needs is the forward array's, and the ask is the probe's: the build
        // that is handed the port forwards it and never reaches this.
        return askForParameterValue(inputs[0]) ? LengthlessReadAnswer::Asked
                                               : LengthlessReadAnswer::NotThisRead;
    }
    // The position is a value the law's right side writes into the new graph (the scatter's
    // index), so it is the forward copy of the operand -- asked for, like the source, when the
    // operand is a parameter the member does not otherwise carry. A source node left unforwarded
    // here is read at whatever node of the new graph stands at that index: the cotangent port is
    // one such node, and its number lands in the index as the seed's bits.
    const gc_node_ref_t forwardPosition = forward(inputs[1]);
    if (forwardPosition == rt::kInvalidNodeRef &&
        askForParametersBehind(ctx, inputs[1], askForParameterValue, portParameter)) {
        return LengthlessReadAnswer::Asked;
    }
    Type *const readType = cotangentTypeOfValue(ctx, ref);
    if (readType == nullptr || ctx.transaction == nullptr) {
        return LengthlessReadAnswer::NotThisRead;
    }
    // The length is the forward array's: `len(xs)`, one number.
    const std::vector<gc_node_ref_t> copied{forwardSource};
    const gc_node_ref_t length =
        ctx.transaction->edit().addOperNode(Type::Int64(), nullptr, camel::core::uri::StructLenArr);
    ctx.transaction->edit().setNormInputs(
        length,
        std::span<const gc_node_ref_t>(copied.data(), copied.size()));
    const std::vector<gc_node_ref_t> positional{forwardSource, forwardPosition, length};
    const std::vector<Type *> offered{const_cast<Type *>(sourceType), Type::Int64(), Type::Int64()};
    const std::vector<bool> answered{true, false, false};
    bool lawFits            = false;
    const RuleChoice chosen = chooseTransposedRule(
        *ctx.state.context,
        ctx.state.program,
        ctx.state.family,
        "tensor:pick_at",
        positional,
        3,
        [&](gc_node_ref_t node) -> const Type * {
            const camel::runtime::GCNode *const at = ctx.function->node(node);
            return at != nullptr ? at->dataType() : nullptr;
        },
        readType,
        &answered,
        &offered,
        &lawFits);
    if (!lawFits || chosen.rule.name.empty()) {
        return LengthlessReadAnswer::NotThisRead;
    }
    // The law's `T` is the cotangent of the element the read answers with: the read's result type
    // is the element, so its cotangent is the whole of `readType`. The shared read law is logged
    // as applied by the expansion (`LAW_APPLIED`), as it is for `last(xs)`.
    const std::vector<Type *> lawTypes{
        readType,
        const_cast<Type *>(sourceType),
        Type::Int64(),
        Type::Int64()};
    const auto valueOf = [&](size_t slot) -> gc_node_ref_t {
        return slot < positional.size() ? positional[slot] : rt::kInvalidNodeRef;
    };
    std::string why;
    bool noInstance            = false;
    bool refusedAtTheLaw       = false;
    size_t unbound             = std::numeric_limits<size_t>::max();
    const gc_node_ref_t answer = expandRuleByName(
        *ctx.state.context,
        *ctx.state.ruleGroup,
        *ctx.transaction,
        chosen.rule.name,
        valueOf,
        {cotangent},
        0,
        lawTypes,
        why,
        &noInstance,
        &unbound,
        &ctx.state.helperVariants);
    if (answer == rt::kInvalidNodeRef) {
        std::optional<size_t> unboundSlot;
        if (unbound != std::numeric_limits<size_t>::max()) {
            unboundSlot = unbound;
        }
        // The law's value operands are the source and the position: slot 1 is the position, so the
        // unbound slot names the operand whose value was asked for.
        const std::vector<gc_node_ref_t> lawInputs{inputs[0], inputs[1]};
        refuseOperandCotangent(
            ctx,
            ref,
            body->uri(),
            lawInputs,
            0,
            chosen.rule.name,
            why,
            noInstance,
            unboundSlot,
            refusedAtTheLaw,
            false,
            ranksNameNode,
            askForParameterValue,
            portParameter);
        return LengthlessReadAnswer::Refused;
    }
    deliver(inputs[0], answer);
    // The position is not a place the answer holds a cotangent for: it is recorded the way every
    // operand whose type has no cotangent space is, since the read has one place its answer lands
    // on, the array.
    for (size_t at = 1; at < inputs.size(); ++at) {
        if (!isConstantNode(ctx, inputs[at]) && !holdsACotangent(ctx, inputs[at])) {
            noteZeroContribution(ctx, inputs[at], ref);
        }
    }
    return LengthlessReadAnswer::Answered;
}

// The cotangent space of a type and of a value, and the two zeros. All four are asked by name from
// more than one place in the walk, and all four answer a question about a type rather than about a
// node, which is why they are here and not a family's.

Type *cotangentSpaceOfType(WalkContext &, const Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(type);
    return space.hasSpace() ? space.space : nullptr;
}

Type *cotangentTypeOfValue(WalkContext &ctx, gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = ctx.function->node(ref);
    return cotangentSpaceOfType(ctx, node != nullptr ? node->dataType() : nullptr);
}

gc_node_ref_t zeroOfCotangentType(WalkContext &ctx, const Type *primal, Type *tangentType) {
    // An aggregate's zero is its members' zeros in the aggregate's own shape, the same way its sum
    // is its members' sums (`sumOfCotangents`): a struct weight a loop accumulates the cotangent
    // of starts from the struct of zeros.
    if (primal != nullptr && tangentType == primal &&
        (primal->code() == camel::core::type::TypeCode::Tuple ||
         primal->code() == camel::core::type::TypeCode::Struct)) {
        const std::optional<size_t> count = camel::core::type::tree::arity(primal);
        if (!count.has_value()) {
            return rt::kInvalidNodeRef;
        }
        std::vector<gc_node_ref_t> parts;
        parts.reserve(*count);
        for (size_t i = 0; i < *count; ++i) {
            Type *const memberType = camel::core::type::tree::childType(primal, i);
            const camel::core::TangentSpaceAnswer memberSpace =
                memberType != nullptr ? camel::core::tangentSpaceOf(memberType)
                                      : camel::core::TangentSpaceAnswer{};
            if (!memberSpace.hasSpace() || memberSpace.space == nullptr) {
                return rt::kInvalidNodeRef;
            }
            gc_node_ref_t part =
                zeroOfSpaceOf(*ctx.transaction, memberSpace.space, rt::kInvalidNodeRef);
            if (part == rt::kInvalidNodeRef) {
                part = zeroOfCotangentType(ctx, memberType, memberSpace.space);
            }
            if (part == rt::kInvalidNodeRef) {
                // A member that is an array of open rank has no shape to build its zero from, and
                // the sum a loop carries across its rounds starts at the rank-zero zero for it:
                // what the rounds contribute is the shape (`zeroOfOpenRankSum`), the same start a
                // bare open-rank state or escape gets.
                part = zeroOfOpenRankSum(*ctx.transaction, memberSpace.space);
            }
            if (part == rt::kInvalidNodeRef) {
                return rt::kInvalidNodeRef;
            }
            parts.push_back(part);
        }
        return aggregateOfMembers(ctx, tangentType, parts);
    }
    if (primal == nullptr || primal->code() != camel::core::type::TypeCode::Array ||
        tangentType == nullptr || tangentType != primal) {
        return rt::kInvalidNodeRef;
    }
    const auto *const arrayType = tt::as_ptr<ArrayType>(const_cast<Type *>(primal));
    if (arrayType->elemType() == nullptr ||
        !camel::core::type::isFloatingScalar(arrayType->elemType()->code())) {
        return rt::kInvalidNodeRef;
    }
    const std::span<const camel::core::type::ExtentForm> stated = arrayType->extents();
    if (stated.empty()) {
        return rt::kInvalidNodeRef;
    }
    std::vector<int64_t> extents;
    extents.reserve(stated.size());
    for (const camel::core::type::ExtentForm &form : stated) {
        const std::optional<int64_t> size = form.evaluate({});
        if (!size.has_value()) {
            // An extent the type does not state: the zero is the forward argument's, and the
            // witness arrives as one of the cut's residuals. This must not answer an empty array
            // instead -- an unwitnessed zero is wrong at every length but 0 -- so a missing
            // witness is a loud refusal, never a quiet wrong width.
            return rt::kInvalidNodeRef;
        }
        extents.push_back(*size);
    }
    ::Array *const zeros = ::Array::create(
        camel::core::mm::autoSpace(),
        arrayType,
        std::span<const int64_t>(extents),
        /*zeroInit=*/true);
    if (zeros == nullptr) {
        return rt::kInvalidNodeRef;
    }
    return ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<::Array *>(zeros),
        const_cast<Type *>(primal),
        0);
}

gc_node_ref_t zeroOfValue(WalkContext &ctx, gc_node_ref_t valueRef) {
    const camel::runtime::GCNode *node = ctx.function->node(valueRef);
    const Type *type                   = node != nullptr ? node->dataType() : nullptr;
    const camel::core::TangentSpaceAnswer space =
        type == nullptr ? camel::core::TangentSpaceAnswer{} : camel::core::tangentSpaceOf(type);
    const gc_node_ref_t forwarded = ctx.forwardOf != nullptr && valueRef < ctx.forwardOf->size()
                                        ? (*ctx.forwardOf)[valueRef]
                                        : rt::kInvalidNodeRef;
    const gc_node_ref_t built =
        zeroOfSpaceOf(*ctx.transaction, space.hasSpace() ? space.space : nullptr, forwarded);
    if (built != rt::kInvalidNodeRef) {
        return built;
    }
    // A shape the walk has no value for, on a type that states none: the zero the type itself
    // states (see `zeroOfCotangentType`).
    return space.hasSpace() ? zeroOfCotangentType(ctx, type, space.space) : rt::kInvalidNodeRef;
}

// The sum of two cotangents, and the two node builders it is written with. Everything the sum needs
// that is not a type is in the context, so it reads the same whether the walk or a family asks.
namespace {

/// One operator node of the new graph, with its operands.
gc_node_ref_t
primitiveOf(WalkContext &ctx, Type *type, const char *uri, std::vector<gc_node_ref_t> inputs) {
    const gc_node_ref_t made = ctx.transaction->edit().addOperNode(type, nullptr, uri);
    ctx.transaction->edit().setNormInputs(made, std::span<const gc_node_ref_t>(inputs));
    return made;
}

/// One member of an aggregate cotangent, as a node of the new graph: the place `place` of a value
/// whose type is `aggregateType`. A struct's place is named (an `Accs` of `MemberKind::StructKey`),
/// a tuple's is numbered (`TupleIndex`) -- the two forms the builder writes for `q.0` and `qq.a`,
/// so a member read here is read exactly as a program reads it.
gc_node_ref_t
memberOf(WalkContext &ctx, gc_node_ref_t value, const Type *aggregateType, size_t place) {
    Type *const memberType = camel::core::type::tree::childType(aggregateType, place);
    if (value == rt::kInvalidNodeRef || memberType == nullptr) {
        return rt::kInvalidNodeRef;
    }
    gc_node_ref_t member = rt::kInvalidNodeRef;
    if (aggregateType->code() == camel::core::type::TypeCode::Struct) {
        const auto *structure = tt::as_ptr<const camel::core::type::StructType>(aggregateType);
        if (structure == nullptr || place >= structure->size()) {
            return rt::kInvalidNodeRef;
        }
        member = ctx.transaction->edit().addMemberReadNode(memberType, structure->fieldName(place));
    } else {
        member =
            ctx.transaction->edit().addMemberReadNode(memberType, static_cast<uint32_t>(place));
    }
    ctx.transaction->edit().setNormInputs(member, std::span<const gc_node_ref_t>(&value, 1));
    return member;
}

} // namespace

gc_node_ref_t
aggregateOfMembers(WalkContext &ctx, Type *aggregateType, const std::vector<gc_node_ref_t> &parts) {
    if (aggregateType == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const bool structure = aggregateType->code() == camel::core::type::TypeCode::Struct;
    camel::core::rtdata::Object *empty =
        structure ? static_cast<camel::core::rtdata::Object *>(
                        ::Struct::create(parts.size(), camel::core::mm::autoSpace()))
                  : static_cast<camel::core::rtdata::Object *>(
                        ::Tuple::create(parts.size(), camel::core::mm::autoSpace()));
    if (empty == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t source = ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(empty),
        aggregateType);
    return ctx.transaction->edit().addConstruction(
        aggregateType,
        source,
        std::span<const gc_node_ref_t>(parts));
}

/// The extents list `[] as int[]`: no dimension, which is the shape a rank-zero answer states. It
/// is what `sum_stated` reads to know that the value it is handed is one number.
gc_node_ref_t emptyExtentsNode(WalkContext &ctx) {
    ArrayType *const extentsType = ArrayType::create(Type::Int64());
    const int64_t noExtent[1]    = {0};
    ::Array *const empty         = ::Array::create(
        camel::core::mm::autoSpace(),
        extentsType,
        std::span<const int64_t>(noExtent, 1),
        /*zeroInit=*/true);
    if (empty == nullptr) {
        return rt::kInvalidNodeRef;
    }
    return ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<::Array *>(empty),
        extentsType,
        0);
}

/// A cotangent whose own type is an array where the place it fills is one element. A law answers
/// `T[...]` -- `sum_to` reduces a broadcast to the operand's shape, and a rank-zero operand's
/// shape is one number -- while the place reads the element itself: rank zero **is** the element
/// (design principles 7.4), so the number is asked for by the operator that states it,
/// `sum_stated(answer, [])`, whose extents check refuses an array of any other rank instead of
/// reading its slot at the wrong width. Handing the array on is how a loop's scalar accumulator
/// added the slot's pointer as an f64: a subnormal that moved between runs, with no diagnostic.
///
/// Which element type the place holds is not part of the rule: the walk is answered an array for an
/// `f16`, a `bf16`, a `c64` or a `c128` place exactly as for an `f64` one, and reading the array
/// where the place reads a value is the same defect at any of them. So the two types are read, not
/// their codes: the place states a type that is not an array, and the answer is an array whose
/// element type is that same type.
gc_node_ref_t elementOfArrayAnswer(WalkContext &ctx, Type *space, gc_node_ref_t node) {
    if (node == rt::kInvalidNodeRef || space == nullptr) {
        return node;
    }
    if (space->code() == camel::core::type::TypeCode::Array) {
        return node; // the place reads an array, and an array is what it was answered
    }
    const auto *const answer     = ctx.transaction->edit().node(node);
    const Type *const answerType = answer != nullptr ? answer->header.dataType : nullptr;
    if (answerType == nullptr || answerType->code() != camel::core::type::TypeCode::Array) {
        return node;
    }
    const auto *const array   = static_cast<const ArrayType *>(answerType);
    const Type *const element = array != nullptr ? array->elemType() : nullptr;
    if (element == nullptr || element->code() != space->code()) {
        return node;
    }
    // A code does not settle a type on its own (a struct's identity, an array's element type), so
    // the two types have to assign to each other: that is the same type, whatever the code counts.
    Type *const elementType = const_cast<Type *>(element);
    if (!elementType->assignableFrom(space) || !space->assignableFrom(elementType)) {
        return node;
    }
    const gc_node_ref_t extents = emptyExtentsNode(ctx);
    if (extents == rt::kInvalidNodeRef) {
        return node;
    }
    return primitiveOf(ctx, space, "tensor:sum_stated", {node, extents});
}

gc_node_ref_t
sumOfCotangents(WalkContext &ctx, Type *space, gc_node_ref_t into, gc_node_ref_t node) {
    // Every cotangent this sum is handed is first made the element the place reads, when the law
    // answered an array for that place: the one reduction sits here, where every channel of the
    // walk's accumulation meets, rather than in each of them.
    node = elementOfArrayAnswer(ctx, space, node);
    if (into == rt::kInvalidNodeRef) {
        return node;
    }
    into                     = elementOfArrayAnswer(ctx, space, into);
    const std::string addUri = addUriOfSpace(space);
    if (space != nullptr && !addUri.empty() &&
        space->code() != camel::core::type::TypeCode::Tuple &&
        space->code() != camel::core::type::TypeCode::Struct) {
        return into == node ? primitiveOf(ctx, space, addUri.c_str(), {node, node})
                            : primitiveOf(ctx, space, addUri.c_str(), {into, node});
    }
    if (space != nullptr && (space->code() == camel::core::type::TypeCode::Tuple ||
                             space->code() == camel::core::type::TypeCode::Struct)) {
        const auto count = camel::core::type::tree::arity(space);
        if (!count) {
            // Not a type with members: the aggregate branch of this sum cannot run, and a count
            // read out of another type's bytes would have made it run on nothing.
            return rt::kInvalidNodeRef;
        }
        std::vector<gc_node_ref_t> parts;
        parts.reserve(*count);
        for (size_t i = 0; i < *count; ++i) {
            Type *const memberType = camel::core::type::tree::childType(space, i);
            const camel::core::TangentSpaceAnswer memberSpace =
                memberType != nullptr ? camel::core::tangentSpaceOf(memberType)
                                      : camel::core::TangentSpaceAnswer{};
            if (!memberSpace.hasSpace() || memberSpace.space == nullptr) {
                // No tangent space of its own: the place is the unit, and the unit's sum is the one
                // value there is. Handing either side on says exactly that.
                const gc_node_ref_t kept = memberOf(ctx, into, space, i);
                parts.push_back(kept != rt::kInvalidNodeRef ? kept : memberOf(ctx, node, space, i));
                continue;
            }
            const gc_node_ref_t left  = memberOf(ctx, into, space, i);
            const gc_node_ref_t right = into == node ? left : memberOf(ctx, node, space, i);
            if (left == rt::kInvalidNodeRef || right == rt::kInvalidNodeRef) {
                parts.clear();
                break;
            }
            const gc_node_ref_t summed = sumOfCotangents(ctx, memberSpace.space, left, right);
            if (summed == rt::kInvalidNodeRef) {
                // The member's own refusal has already been recorded with the member's name.
                parts.clear();
                break;
            }
            parts.push_back(summed);
        }
        if (!parts.empty() && parts.size() == count) {
            const gc_node_ref_t assembled = aggregateOfMembers(ctx, space, parts);
            if (assembled != rt::kInvalidNodeRef) {
                return assembled;
            }
        }
        if (ctx.cotangentArithmeticMissing) {
            return rt::kInvalidNodeRef;
        }
    }
    if (addUri.empty() || space == nullptr) {
        ctx.cotangentArithmeticMissing = true;
        ctx.os << "TRANSPOSE function=" << ctx.function->name() << " cotangent-no-arithmetic"
               << '\n';
        return rt::kInvalidNodeRef;
    }
    return into == node ? primitiveOf(ctx, space, addUri.c_str(), {node, node})
                        : primitiveOf(ctx, space, addUri.c_str(), {into, node});
}

// The cotangent bookkeeping: what the walk keeps about the member it is building, asked one
// question at a time. Each of these was a lambda in `buildTransposeMember` read from more than one
// node family -- the operand family, the aggregate family, the call family -- so they left the walk
// together with the tables they read. What each one decides is on its declaration in
// `transpose/walk.h`; what is here is the reading itself.

bool participatesInTheAnswer(const WalkContext &ctx, size_t at) {
    if (ctx.participates != nullptr && !ctx.participates->empty()) {
        return at < ctx.participates->size() && (*ctx.participates)[at];
    }
    return ctx.places != nullptr && ctx.places->answers(at);
}

ParticipatingPlaces participatingPlacesOf(
    const WalkContext &ctx, const rt::GCGraph *function, std::span<const gc_node_ref_t> inputs,
    size_t argumentAt, const camel::core::type::FunctionType *calleeType, size_t calleeParams,
    const std::vector<size_t> &portParameter, size_t paramCount) {
    ParticipatingPlaces out;
    const bool liftedCallee = isLiftedCalleeType(calleeType);
    const std::optional<LiftedCallLayout> callLayout =
        liftedCallee ? liftedCallLayoutOf(calleeType, calleeParams) : std::nullopt;
    if (liftedCallee && !callLayout.has_value()) {
        out.layoutMissing = true;
        return out;
    }
    out.hasTangents = callLayout.has_value() && callLayout->hasTangents();
    if (out.hasTangents) {
        out.places.assign(calleeParams, false);
        for (size_t i = callLayout->valueCount; i < calleeParams; ++i) {
            out.places[i] = true;
        }
    } else if (
        (ctx.participates != nullptr && !ctx.participates->empty()) ||
        (function != nullptr && function->funcType() != nullptr &&
         function->funcType()->isInstanceOfTypeFunction("JvpTangent"))) {
        // A member whose own linear places are known -- the call site's set, or the places the
        // signature itself reads as tangents (a helper variant's `JvpTangent<F, T>` label) -- hands
        // that reading to the calls it makes: a plain call whose argument is the value of one of
        // those places is the callee being asked to be linear in that argument. Naming those places
        // here is what the callee's own transpose reads to answer a cotangent for each linear
        // parameter and still receive the values it reads, without a per-call record on the node.
        const std::span<const gc_node_ref_t> ports =
            function != nullptr ? function->normPorts() : std::span<const gc_node_ref_t>();
        out.places.assign(calleeParams, false);
        bool anyLinear = false;
        for (size_t i = 0; i < calleeParams && argumentAt + i < inputs.size(); ++i) {
            const gc_node_ref_t argument = inputs[argumentAt + i];
            for (size_t q = 0; q < ports.size(); ++q) {
                if (ports[q] != argument) {
                    continue;
                }
                const size_t at = q < portParameter.size() ? portParameter[q] : paramCount;
                if (at < paramCount && participatesInTheAnswer(ctx, at)) {
                    out.places[i] = true;
                    anyLinear     = true;
                }
                break;
            }
        }
        if (!anyLinear) {
            out.places.clear();
        }
    }
    return out;
}

bool isConstantNode(const WalkContext &ctx, gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = ctx.function->node(ref);
    return node != nullptr && node->kind == rt::GCNodeKind::Data;
}

gc_node_ref_t constantValueOf(WalkContext &ctx, gc_node_ref_t ref) {
    std::vector<gc_node_ref_t> &constantOf = *ctx.book.constantOf;
    if (constantOf[ref] != rt::kInvalidNodeRef) {
        return constantOf[ref];
    }
    const std::optional<slot_t> value = ctx.function->view().constantOf(ref);
    if (value.has_value()) {
        // The value is the source graph's: the copy takes a count of its own.
        constantOf[ref] = ctx.transaction->edit().materializeBorrowedStaticValue(
            *value,
            const_cast<Type *>(ctx.function->view().typeOf(ref)),
            0);
    }
    return constantOf[ref];
}

std::pair<gc_node_ref_t, Type *> tupleOfValues(
    WalkContext &ctx, const std::vector<gc_node_ref_t> &parts,
    const std::vector<Type *> &partTypes) {
    Type *const tupleType      = camel::core::type::TupleType::create(partTypes);
    ::Tuple *emptyTuple        = ::Tuple::create(parts.size(), camel::core::mm::autoSpace());
    const gc_node_ref_t source = ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(emptyTuple),
        tupleType);
    const gc_node_ref_t tuple = ctx.transaction->edit().addConstruction(
        tupleType,
        source,
        std::span<const gc_node_ref_t>(parts));
    return std::pair<gc_node_ref_t, Type *>{tuple, tupleType};
}

size_t aggregateSlotCount(const WalkContext &ctx, gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = ctx.function->node(ref);
    if (node == nullptr) {
        return 0;
    }
    // The aggregate's type states how many members it has. A construction may list only the
    // members it writes and leave the rest to its template, so the values it names are not the
    // count: a slot the construction leaves out is still a member of the aggregate, and its
    // cotangent has a place the member read has to reach.
    const Type *type = node->dataType();
    if (type != nullptr && (type->code() == camel::core::type::TypeCode::Tuple ||
                            type->code() == camel::core::type::TypeCode::Struct)) {
        if (const std::optional<size_t> count = camel::core::type::tree::arity(type);
            count.has_value()) {
            return *count;
        }
    }
    if (nodeOperatorOf(*ctx.function, ref) == NodeOperator::Fill) {
        // A construction of a type that does not state its members: count what it writes.
        const auto fill = fillPayloadOf(*ctx.function, ref);
        return fill ? fill->values.size() : 0;
    }
    return 0;
}

bool holdsACotangent(const WalkContext &ctx, gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = ctx.function->node(ref);
    if (node == nullptr) {
        return true;
    }
    const Type *type = node->dataType();
    if (type == nullptr) {
        return true;
    }
    // A discrete array (an integer list such as the extents a stated operator carries) has a typed
    // zero for its place in an answer, and no cotangent flows into a value computed of one: a law
    // is never asked to answer it.
    if (!camel::core::discreteZeroOperatorOf(type).empty()) {
        return false;
    }
    // A model with an integer member holds a cotangent too: it is the model with each member's
    // cotangent in its place (`hasPartialTangent`), so a value of that type is a place a cotangent
    // can land, not a value with none.
    return camel::core::tangentSpaceOf(type).hasSpace() || camel::core::hasPartialTangent(type);
}

namespace {

/// Whether a value of this type is one a module defined (a value that stays on the backend, a
/// graph handle, a transaction). Such a value holds data under a meaning the language does not
/// number: a zero of it is not the zero of a discrete type, and a cotangent at it is a derivative
/// the program asked for. Discrete scalars, and the aggregates built of them, are not this.
bool isModuleTypeValue(const Type *type) {
    return dynamic_cast<const camel::core::type::OtherType *>(type) != nullptr;
}

/// The operator of the step that answered `ref`, when a step answered it: the uri the transpose
/// family files its rules under. Empty for a value a port or a literal answered.
std::string_view stepUriOf(const camel::runtime::GCGraph *function, gc_node_ref_t ref) {
    if (const auto *body = function->nodeBodyAs<camel::runtime::GCOperBody>(ref)) {
        return body->uri();
    }
    return {};
}

} // namespace

void noteZeroContribution(WalkContext &ctx, gc_node_ref_t target, gc_node_ref_t from) {
    std::vector<gc_node_ref_t> &zeroedValues = ctx.book.zeroedValues;
    if (std::find(zeroedValues.begin(), zeroedValues.end(), target) != zeroedValues.end()) {
        return;
    }
    const camel::runtime::GCNode *node = ctx.function->node(target);
    const Type *type                   = node != nullptr ? node->dataType() : nullptr;
    // A module type is not a discrete value: a value that stays on the backend holds the same
    // numbers as the host value it was made from, so the cotangent at it is a derivative the
    // program asked for. The step that answered it is named here, with the port and the node it
    // produced, and the walk refuses -- recording the zero instead would hand back a number where
    // a derivative was asked for (design principles 12.1), and the reason would not even be true:
    // `download(upload(x))` reads `x`. Discrete values are untouched: an `int` or a `bool` has no
    // derivative to lose, and its zero stays the zero of its own type (the reading
    // `transpose_no_tangent.bool_condition` pins).
    if (isModuleTypeValue(type)) {
        gc_node_ref_t step      = target;
        std::string_view uri    = stepUriOf(ctx.function, step);
        size_t operandCount     = ctx.function->normInputsOf(step).size();
        if (uri.empty()) {
            step         = from;
            uri          = stepUriOf(ctx.function, step);
            operandCount = ctx.function->normInputsOf(step).size();
        }
        if (uri.empty() || ctx.state.family.rulesOf(std::string(uri), operandCount).empty()) {
            refuseMember(ctx, TransposeRefusalCause::Rule);
            ctx.state.refusal.node   = target;
            ctx.state.refusal.uri    = std::string(uri);
            ctx.state.refusal.lookup = "no-tangent-space";
            ctx.os << " uri=" << uri << " node=" << target << " port=" << target
                   << " reason=no-tangent-space\n";
            return;
        }
    }
    zeroedValues.push_back(target);
    ctx.os << "TRANSPOSE function=" << ctx.function->name() << " contribution=0 node=" << target
           << " type=" << (type != nullptr ? type->toString() : std::string("?"))
           << " space=none from=" << from << '\n';
}

bool wantsCotangentAt(WalkContext &ctx, gc_node_ref_t target) {
    if (target >= ctx.book.nodeCount) {
        return true;
    }
    // A closure member is a **known value** -- a capture a caller closed over, a residual the cut
    // carried -- and not a linear input of the transposition: it is a constant of this
    // differentiation, like a `with` port, and no cotangent has a slot to land in. Asked before the
    // sets below, because a member is neither a parameter nor an answer for one.
    if (ctx.book.closurePortOf->find(target) != ctx.book.closurePortOf->end()) {
        return false;
    }
    // A `with` port is a value the call supplies and the answer says nothing about: the
    // transposition answers one cotangent per ordinary parameter (`Transpose<F>`), and a weight is
    // not one. True of a plain transposition as much as of a partial one: a rule's answer for a
    // `with` operand has no slot to land in, and computing it would read the value of an operand
    // the answer does not carry (a body's `x * k` would ask for `x`'s value only to drop `k`'s
    // cotangent). Same reading as the constant and closure-member rules above, asked before the
    // answer's set: no answer holds it, so no cotangent is collected at it.
    if (ctx.book.withPortOf->find(target) != ctx.book.withPortOf->end()) {
        return false;
    }
    if (!ctx.partial) {
        return true;
    }
    const camel::runtime::GCNode *node = ctx.function->node(target);
    if (node == nullptr || node->kind != rt::GCNodeKind::Port) {
        return true;
    }
    const auto ports = ctx.function->normPorts();
    for (size_t i = 0; i < ports.size(); ++i) {
        if (ports[i] == target) {
            return participatesInTheAnswer(ctx, i);
        }
    }
    return true;
}

void addCotangentTo(WalkContext &ctx, gc_node_ref_t ref, gc_node_ref_t node) {
    std::vector<gc_node_ref_t> &cotangent = *ctx.book.cotangent;
    std::vector<bool> &hasCotangent       = *ctx.book.hasCotangent;
    // A cotangent no parameter asks for is not collected: with a participating set, the parameters
    // outside it are values the transposed graph reads, not answers it gives, and the answer tuple
    // has no slot for them. Dropped before the arithmetic is looked at -- the coefficient of such a
    // delivery would be the value of a participating parameter, which is exactly what does not
    // exist here.
    if (!wantsCotangentAt(ctx, ref)) {
        return;
    }
    // A value with no tangent space holds no cotangent: the type says so, and the reading names the
    // value rather than leaving the zero unexplained. This is the same question `jvp` asks of a
    // parameter, asked of a value in the middle of a graph.
    if (!holdsACotangent(ctx, ref)) {
        noteZeroContribution(ctx, ref, ref);
        return;
    }
    if (!hasCotangent[ref]) {
        // The first contribution is kept as it arrives, so an answer that came as an array for a
        // place that reads one element is made that element here, before it is kept -- the sums
        // below go through `sumOfCotangents`, which asks the same question of both sides.
        cotangent[ref]    = elementOfArrayAnswer(ctx, cotangentTypeOfValue(ctx, ref), node);
        hasCotangent[ref] = true;
        return;
    }
    // The value's cotangent space is read off its type, which the view answers (`typeOf`); the walk
    // holds the frozen function, so the face is made here rather than threaded through
    // `WalkContext`.
    const camel::graph::FrozenGraphAdapter face(*ctx.function);
    Type *addType            = nullptr;
    const std::string addUri = addUriFor(&face, ref, addType);
    // A space with one operator sums with it; an aggregate sums member by member
    // (`sumOfCotangents`, design principles 12.1), so `addUri` being empty is not the answer for a
    // tuple or a struct -- only for a space that has neither an operator nor members.
    const bool aggregate =
        addType != nullptr && (addType->code() == camel::core::type::TypeCode::Tuple ||
                               addType->code() == camel::core::type::TypeCode::Struct);
    if (addType == nullptr || (addUri.empty() && !aggregate)) {
        // Two cotangents land on one value and the value's space registers no addition: there is no
        // sum to write, so this member answers no cotangent. Recorded here and refused by name at
        // the end of the walk (`NoCotangentArithmetic`); a `float` sum here would be an addition
        // the space never declared.
        ctx.cotangentArithmeticMissing = true;
        ctx.os << "TRANSPOSE function=" << ctx.function->name()
               << " cotangent-no-arithmetic node=" << ref << '\n';
        return;
    }
    const gc_node_ref_t summed = sumOfCotangents(ctx, addType, cotangent[ref], node);
    if (summed == rt::kInvalidNodeRef) {
        return;
    }
    cotangent[ref] = summed;
}

void noteRuleUsed(WalkContext &ctx, const std::string &name, std::string_view uri) {
    std::vector<std::string> &usedRules = *ctx.book.usedRules;
    if (std::find(usedRules.begin(), usedRules.end(), name) == usedRules.end()) {
        usedRules.push_back(name);
        // What the list above says, said once as a value: the law this step was answered by. The
        // list is the member's (`rhs=` on the line that closes it); this line is what a caller can
        // keep across members, written at the application and not split out of the sentence after
        // it.
        noteLawApplied(LawReading{"transpose", ctx.function->name(), name, uri});
    }
}

gc_node_ref_t ruleCotangentOf(
    WalkContext &ctx, const std::function<gc_node_ref_t(gc_node_ref_t)> &knownValue,
    const std::string &ruleName, std::span<const gc_node_ref_t> inputs, size_t position,
    gc_node_ref_t ct, Type *ctType, std::string &why, bool &noInstance, bool &refusedAtTheLaw,
    std::optional<size_t> &unboundSlot) {
    const auto valueOf = [&](size_t slot) -> gc_node_ref_t {
        if (slot == inputs.size()) {
            // The slot past the operands is the extents: the law asked for them
            // (`sum_from_type_t` names one port more than its operator has) and the walk is the one
            // that can read them, because it has the types.
            return *ctx.book.extentsValue;
        }
        return slot < inputs.size() ? knownValue(inputs[slot]) : rt::kInvalidNodeRef;
    };
    // The operands' own types: the cotangent of a parameter is the parameter's tangent space, so
    // the law is built at the types the operator really has. A node that is not in the graph
    // answers no type, and the expansion falls back to the single-type instance.
    std::vector<Type *> operandTypes;
    // The cotangent's own type first: a law that covers two shapes of one operator writes
    // `(ct: T[..])`, and `T` has to be the type the cotangent really has -- a number here, an array
    // there -- or the right side's operator is resolved for the wrong one. `T` is the law's
    // *element* type: an array cotangent contributes its element type, whether its rank is open or
    // fixed. The law writes `T[..]` around that element, so handing it the whole array type would
    // incorrectly add another array nesting.
    Type *ctElement = ctType;
    if (ctType != nullptr && ctType->code() == camel::core::type::TypeCode::Array) {
        if (auto *array = tt::as_ptr<camel::core::type::ArrayType>(ctType)) {
            if (Type *elementType = array->elemType()) {
                ctElement = elementType;
            }
        }
    }
    operandTypes.reserve(inputs.size() + 2);
    operandTypes.push_back(ctElement);
    for (const gc_node_ref_t input : inputs) {
        const camel::runtime::GCNode *inputNode = ctx.function->node(input);
        operandTypes.push_back(
            inputNode != nullptr ? const_cast<Type *>(inputNode->dataType()) : nullptr);
    }
    if (*ctx.book.extentsValue != rt::kInvalidNodeRef) {
        // The law names one port more than its operator has: the extents, which the walk read off
        // the types (`extent_of`'s rule) and no operand of this node carries.
        operandTypes.push_back(intArrayTypeOf());
    }
    // The tuple the right side is expanded at: the one the law has an instance at, decided by the
    // same question the shape test and the choice ask (`lawInstanceTypes`), so the three cannot
    // disagree about which instance is under discussion.
    //
    // The expansion falls back to a single `float` instance on its own when the tuple it is handed
    // has none, and at an `f32` step that `float` instance is a lie:
    // `transpose_of_autodiff::mul_tangent<f32>` would pass `a f32 as ordinary argument 0 of
    // autodiff::add_cotangent<float>, which takes a float`, and the scheduler would stop on the
    // edge invariants. Handing it the step's own element type is what keeps the right side in the
    // width the cotangent is in. A law with no instance at either tuple is expanded at the ports'
    // own types, and the expansion says what it could not build in its own words.
    const std::vector<Type *> at =
        lawInstanceTypes(*ctx.state.context, ctx.state.program, ruleName, operandTypes);
    // A cotangent with no shape is a value an open-rank port takes (design principles 7.4: `T[..]`
    // includes rank 0, a rank-zero array being the element itself), and that is not a statement
    // about the type alone: the slot of a `T[..]` position holds the rank-zero array that *is* the
    // element. Without it the body has no rank to read, and where the body asks `numel(ct)` a
    // number is read as a pointer -- a SIGSEGV inside the numel kernel. The step is made wherever a
    // value's type goes from `T` to `T[..]` (`Builder::coerceTo`, whose reason is stated in
    // `ArrayType::castSlotFrom`: the run gets a value with a rank to read), and a call argument is
    // the one entrance that is not such a position (it asks the same question before it enters,
    // `builder_operators.cpp`). A law's right side is entered by this walk and not by a call, so
    // the step is made here -- the value is handed over through an entering to the port's own type,
    // which is what the language would have inserted had the law been written as a call.
    //
    // **The operator is `:op/enter`, not `:op/cast`** (design principles 7.1: entering is not a
    // conversion -- it always succeeds, it is written as its own operator, it goes through no
    // conversion safety table; what the notation already decides is that `T`
    // read as `T[..]` is an entering, its rank coming from the value). `:op/cast` is the operator a
    // *program* writes when it converts, and it is `mayFault = true`, which this step cannot be:
    // the branch below already asked `port->assignableFrom(ctType)`, so the entering's own guard
    // (`__enter_value__` asks `castEntersFrom`) passes. The two kernels both call `castSlotFrom`,
    // so the numbers are the same either way -- what changes is which operation the graph says it
    // made.
    gc_node_ref_t handed = ct;
    Type *port           = ctType != nullptr ? cotangentPortOf(
                                                   *ctx.state.context,
                                                   ctx.state.program,
                                                   ruleName,
                                                   operandTypes,
                                                   position)
                                             : nullptr;
    if (ctType != nullptr && ctType->code() != camel::core::type::TypeCode::Array) {
        const auto *arrayPort =
            port != nullptr && port->code() == camel::core::type::TypeCode::Array
                ? tt::as_ptr<camel::core::type::ArrayType>(port)
                : nullptr;
        if (arrayPort != nullptr && arrayPort->rankZeroType() != nullptr &&
            port->assignableFrom(ctType)) {
            const std::vector<gc_node_ref_t> source{ct};
            // **The one thing about this step that no other reading covers.** Both kernels call
            // `castSlotFrom`, so the numbers are the same whichever operator is written, and the
            // graph is out of reach: the member this walk builds lives in a `TransposeMember` fact
            // and is made after the passes have run, so no `std::jgir` document ever holds the node
            // (measured: zero `:op/enter` nodes in this case's document, with and without
            // `std::macro` in the pipeline). The node is made from the operator's id, resolved once
            // (`camel/core/operator_table.h`): the compiler writes this step itself, so it knows
            // the operator by id and never characterises it by text. The URI's text is named below
            // only to report what was written -- a walk that wrote a different operator could not
            // report this one, which is what the positive control in
            // `test/plans/feat/transforms/cotangent_enter.plan.toml` asks.
            const camel::core::OperId entrance = camel::core::constructedOperators().enter;

            handed = ctx.transaction->edit().addOperNode(port, nullptr, entrance);
            ctx.transaction->edit().setNormInputs(handed, std::span<const gc_node_ref_t>(source));
            ctx.os << "TRANSPOSE function=" << ctx.function->name()
                   << " entrance=" << camel::core::kEnterOperatorUri << " law=" << ruleName
                   << " port=" << port->toString() << " ct=" << ctType->toString() << '\n';
        }
    }
    // **The port's declared type against the type of the value really handed.** A law is filed
    // under its operator's head and its operand count and the index reads no operand types, so
    // nothing ties the port the law writes for its cotangent to the shape this step has:
    // `mul_tangent`'s law says `(ct: T[..])` and a `float` step hands it the number it was
    // transposed at. The two agree here when the entering above made them one type -- the rank-zero
    // cotangent read as the open-rank array it is.
    //
    // **A disagreement is a compiler defect, not a language rule.** No program reaches the refusal
    // below. The cotangent a program can hand a transposed function is `Tangent<ResultOf<F>>`,
    // which is the type the declaration states, so a port that disagrees with it is a law whose
    // writing and whose own instancing came apart inside the compiler -- the walk has no reading of
    // a program that produces one. So the check is a **guard**, kept because a guard at the one
    // place that hands a value through a port is worth its three lines, and the sentence it feeds
    // says `internal error: ... a compiler defect and not the program's fault`. What it must never
    // be is a sentence about what the language allows: the language allows no such program.
    //
    // What the comparison covers is a difference of the **same kind**: two arrays whose element
    // types differ (`float[3]` and `f32[3]`), or two numbers of different codes (an `f32` step
    // handed to a `float` law). A difference across kinds is not a disagreement at all: a number
    // handed to an array port is the rank-zero case the entering above answers (design
    // principles 7.4), an array handed to a number port is what the law's own instancing answers
    // from the operands' types, and a `Ref` is a type that is not decided yet, which
    // `Type::assignableFrom` cannot compare at all. A comparison that also covered the cross-kind
    // cases finds `mean_axis`'s law on shapes that answer correct numbers, and under correctness >
    // an explicit refusal > a wrong number > a crash, turning a right number into a refusal is a
    // step *down*, so the comparison stays inside one kind.
    const bool portIsArray = port != nullptr && port->code() == camel::core::type::TypeCode::Array;
    const bool handedIsArray =
        ctType != nullptr && ctType->code() == camel::core::type::TypeCode::Array;
    const bool undecided =
        (port != nullptr && port->code() == camel::core::type::TypeCode::Ref) ||
        (ctType != nullptr && ctType->code() == camel::core::type::TypeCode::Ref);
    if (port != nullptr && ctType != nullptr && handed == ct && !undecided &&
        portIsArray == handedIsArray && !port->assignableFrom(ctType)) {
        refusedAtTheLaw = true;
        // `refuseMember` writes the record whole (`TransposeRefusal{cause, param}`), so the two
        // spellings go in after it and not before: a field written first is a field the record
        // drops, and the sentence below read two empty strings.
        refuseMember(ctx, TransposeRefusalCause::CotangentPortMismatch, position);
        ctx.state.refusal.uri        = ruleName;
        ctx.state.refusal.portType   = port->toString();
        ctx.state.refusal.handedType = ctType->toString();
        ctx.os << " rule=" << ruleName << " position=" << position
               << " port=" << ctx.state.refusal.portType
               << " handed=" << ctx.state.refusal.handedType << '\n';
        return rt::kInvalidNodeRef;
    }
    // Which operand the answer read and this walk could not bind. `why` says the same sentence for
    // every such operand, so this is the fact that tells the two repairs apart: a declaration whose
    // extents are missing (write them) and a value nothing hands over (a port, not a declaration).
    // Recorded on the way out so the refusal sites below can name the class instead of reading
    // `why` back.
    size_t unbound               = std::numeric_limits<size_t>::max();
    const gc_node_ref_t expanded = camel::transforms::expandRuleByName(
        *ctx.state.context,
        *ctx.state.ruleGroup,
        *ctx.transaction,
        ruleName,
        valueOf,
        {handed},
        position,
        at,
        why,
        &noInstance,
        &unbound,
        &ctx.state.helperVariants);
    if (expanded == rt::kInvalidNodeRef && unbound != std::numeric_limits<size_t>::max()) {
        unboundSlot = unbound;
    }
    // **The law's right side, against the operand it answers for.** The question is asked here, on
    // the node the expansion built, because this is the one place that holds both: the type the
    // law's body really answered with (the draft's own record of that node, not a guess from the
    // law's text) and the type of the operand at `position`, which is the type the answer must have
    // -- a cotangent of a value has that value's type. A disagreement is refused with the **law's
    // name**, because the law is the thing to edit, and the two spellings follow it: see
    // `statedShapeDisagreement` for what is compared and why nothing else is.
    //
    // This runs after the body was expanded and not instead of it: a law that answers the wrong
    // shape is exactly the law that expanded without complaint, so there is no earlier moment at
    // which it could be caught. The node it built stays in the draft and is discarded with it
    // (`buildTransposeMember` throws the whole member away on a refusal), so nothing half-built
    // survives.
    if (expanded != rt::kInvalidNodeRef) {
        const auto *const answered   = ctx.transaction->edit().header(expanded);
        const Type *const answerType = answered != nullptr ? answered->dataType : nullptr;
        const Type *const answeredOperand =
            position + 1 < operandTypes.size() ? operandTypes[position + 1] : nullptr;
        if (std::optional<std::string> disagreement =
                statedShapeDisagreement(answerType, answeredOperand);
            disagreement.has_value()) {
            refusedAtTheLaw = true;
            refuseMember(ctx, TransposeRefusalCause::LawAnswerShape, position);
            // The record carries the law and the two spellings; `refuseMember` wrote the cause
            // whole, so the fields go in after it.
            ctx.state.refusal.rule       = ruleName;
            ctx.state.refusal.answerType = camel::core::type::typeToString(answerType);
            ctx.state.refusal.answeredOperandType =
                camel::core::type::typeToString(answeredOperand);
            ctx.os << " rule=" << ruleName << " position=" << position
                   << " answer=" << ctx.state.refusal.answerType
                   << " operand=" << ctx.state.refusal.answeredOperandType
                   << " reason=" << *disagreement << '\n';
            return rt::kInvalidNodeRef;
        }
    }
    return expanded;
}

std::optional<size_t> memberPlaceOf(WalkContext &ctx, gc_node_ref_t ref, const MemberRead &read) {
    if (read.kind != rt::MemberKind::StructKey) {
        return read.place;
    }
    const camel::runtime::GCNode *const namedHolder = ctx.function->node(read.value);
    const Type *const holderType = namedHolder != nullptr ? namedHolder->dataType() : nullptr;
    if (holderType == nullptr || holderType->code() != camel::core::type::TypeCode::Struct) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " holder=" << read.value
               << " type=" << (holderType != nullptr ? holderType->toString() : "?")
               << " why=a-field-read-of-a-value-that-is-not-a-struct\n";
        return std::nullopt;
    }
    const auto field = tt::as_ptr<camel::core::type::StructType>(const_cast<Type *>(holderType))
                           ->findField(read.key);
    if (!field.has_value()) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " holder=" << read.value << " key=" << read.key
               << " why=no-such-field\n";
        return std::nullopt;
    }
    return *field;
}

/// The type a cotangent of an aggregate lives in: its tangent space when it has one, and the
/// aggregate's own gradient type when it has none as a whole but a member with one (a model with an
/// integer field, `hasPartialTangent`) -- `Tangent<Model>` is `Model`, each member in its own
/// place, an integer member's the zero of its own type (design principles 12.1). The walk's join of
/// a member read and the loop's cotangent layout both ask this one function.
Type *aggregateCotangentTypeOf(const Type *primal) {
    const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(primal);
    if (space.hasSpace()) {
        return space.space;
    }
    if (camel::core::hasPartialTangent(primal)) {
        return camel::core::gradientTypeOf(const_cast<Type *>(primal));
    }
    return nullptr;
}

gc_node_ref_t
addMemberCotangentToSlot(WalkContext &ctx, Type *space, gc_node_ref_t member, gc_node_ref_t slot) {
    if (member == rt::kInvalidNodeRef) {
        return slot;
    }
    if (slot == rt::kInvalidNodeRef) {
        return member;
    }
    return sumOfCotangents(ctx, space, member, slot);
}

gc_node_ref_t splitWholeMemberIntoSlot(
    WalkContext &ctx, gc_node_ref_t whole, const Type *wholeType, size_t place, Type *memberSpace,
    gc_node_ref_t slot, uint32_t readRegion) {
    if (whole == rt::kInvalidNodeRef) {
        return slot;
    }
    const uint32_t sumRegion = ctx.transaction->edit().insertRegion();
    if (readRegion != sumRegion) {
        ctx.transaction->edit().setInsertRegion(readRegion);
    }
    const gc_node_ref_t held = memberOf(ctx, whole, wholeType, place);
    if (readRegion != sumRegion) {
        ctx.transaction->edit().setInsertRegion(sumRegion);
    }
    return addMemberCotangentToSlot(ctx, memberSpace, held, slot);
}

gc_node_ref_t memberJoinOf(
    WalkContext &ctx, gc_node_ref_t ref, const std::vector<gc_node_ref_t> &slots,
    gc_node_ref_t whole) {
    const camel::runtime::GCNode *const joinNode = ctx.function->node(ref);
    const Type *const joinPrimal = joinNode != nullptr ? joinNode->dataType() : nullptr;
    if (joinPrimal == nullptr || (joinPrimal->code() != camel::core::type::TypeCode::Tuple &&
                                  joinPrimal->code() != camel::core::type::TypeCode::Struct)) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref
               << " type=" << (joinPrimal != nullptr ? joinPrimal->toString() : "?")
               << " why=a-member-read-of-a-value-that-is-not-an-aggregate\n";
        return rt::kInvalidNodeRef;
    }
    // The value the fill is written at: the value's own tangent space, which for a tuple of numbers
    // and for a struct of them is the value's type itself (`tangentSpaceOf`: `self`), and for a
    // struct whose members are `f32` is a struct of `f32` -- not one of `float` (design principles
    // 12.1).
    Type *const joinSpaceType = aggregateCotangentTypeOf(joinPrimal);
    if (joinSpaceType == nullptr) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " type=" << joinPrimal->toString()
               << " why=no-tangent-space-for-the-parameter\n";
        return rt::kInvalidNodeRef;
    }
    const auto memberCount = camel::core::type::tree::arity(joinPrimal);
    if (!memberCount) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " type=" << joinPrimal->toString()
               << " why=not-a-type-with-members\n";
        return rt::kInvalidNodeRef;
    }
    if (slots.size() > *memberCount) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " slots=" << slots.size() << " arity=" << *memberCount << '\n';
        return rt::kInvalidNodeRef;
    }
    // One member of the model's own forward value, the witness of that member's shape. A struct
    // names its member and a tuple numbers it; the back ends read the two forms.
    const auto memberOfWitness = [&](size_t i, Type *memberType, gc_node_ref_t witness) {
        const gc_node_ref_t memberValue =
            joinPrimal->code() == camel::core::type::TypeCode::Struct
                ? ctx.transaction->edit().addMemberReadNode(
                      memberType,
                      std::string(
                          tt::as_ptr<camel::core::type::StructType>(const_cast<Type *>(joinPrimal))
                              ->fieldName(i)))
                : ctx.transaction->edit().addMemberReadNode(memberType, static_cast<uint32_t>(i));
        ctx.transaction->edit().setNormInputs(
            memberValue,
            std::span<const gc_node_ref_t>(&witness, 1));
        return memberValue;
    };
    std::vector<gc_node_ref_t> parts;
    for (size_t i = 0; i < *memberCount; ++i) {
        Type *const memberType = camel::core::type::tree::childType(joinPrimal, i);
        const camel::core::TangentSpaceAnswer memberSpace =
            memberType != nullptr ? camel::core::tangentSpaceOf(memberType)
                                  : camel::core::TangentSpaceAnswer{};
        if ((!memberSpace.hasSpace() || memberSpace.space == nullptr) &&
            camel::core::isTypedZeroSlot(memberType)) {
            // A discrete member of a model: its gradient is the zero of its own type, a constant
            // for a scalar and the space's `zeros_like` of the member of the value the cut carried
            // for the parameter for an array.
            if (const std::optional<slot_t> discrete = camel::core::discreteZeroSlot(memberType)) {
                parts.push_back(
                    ctx.transaction->edit().materializeStaticValue(*discrete, memberType, 0));
                continue;
            }
            const gc_node_ref_t witness = ctx.forwardOf != nullptr && ref < ctx.forwardOf->size()
                                              ? (*ctx.forwardOf)[ref]
                                              : rt::kInvalidNodeRef;
            if (witness == rt::kInvalidNodeRef) {
                refuseMember(ctx, TransposeRefusalCause::Component);
                ctx.os << " node=" << ref << " member=" << i
                       << " memberType=" << memberType->toString()
                       << " why=no-value-of-the-model-for-the-shape-of-a-discrete-member\n";
                return rt::kInvalidNodeRef;
            }
            const gc_node_ref_t memberValue = memberOfWitness(i, memberType, witness);
            const gc_node_ref_t zeros       = ctx.transaction->edit().addOperNode(
                memberType,
                nullptr,
                camel::core::discreteZeroOperatorOf(memberType).c_str());
            ctx.transaction->edit().setNormInputs(
                zeros,
                std::span<const gc_node_ref_t>(&memberValue, 1));
            parts.push_back(zeros);
            continue;
        }
        if (!memberSpace.hasSpace() || memberSpace.space == nullptr) {
            refuseMember(ctx, TransposeRefusalCause::Component);
            ctx.os << " node=" << ref << " member=" << i
                   << " type=" << (memberType != nullptr ? memberType->toString() : "?")
                   << " why=no-tangent-space\n";
            return rt::kInvalidNodeRef;
        }
        gc_node_ref_t part = i < slots.size() ? slots[i] : rt::kInvalidNodeRef;
        if (whole != rt::kInvalidNodeRef) {
            // The value was also read as a whole, and that cotangent already holds every member:
            // the member is its projection, plus what reading it by place sent back. A zero built
            // here would need the member's shape, which an array of open rank does not state, and
            // the whole has it.
            part = splitWholeMemberIntoSlot(
                ctx,
                whole,
                joinSpaceType,
                i,
                memberSpace.space,
                part,
                ctx.transaction->edit().insertRegion());
            if (part == rt::kInvalidNodeRef) {
                refuseMember(ctx, TransposeRefusalCause::Component);
                ctx.os << " node=" << ref << " member=" << i
                       << " why=no-addition-for-a-member-of-the-parameter\n";
                return rt::kInvalidNodeRef;
            }
        }
        if (part == rt::kInvalidNodeRef) {
            // The member nobody read: the zero of its own space, asked the same way the answer
            // assembly asks for an unread parameter's (`zeroOfSpaceOf`, then the zero the type
            // itself states). A space with neither is a zero this walk cannot write, and saying so
            // is the refusal rather than a `float` where the member's own shape belongs.
            // The shape of an unread member is the shape of that member of the model's forward
            // value (the same witness a discrete member's zero is made from), not of the model as a
            // whole.
            gc_node_ref_t modelValue = ctx.forwardOf != nullptr && ref < ctx.forwardOf->size()
                                           ? (*ctx.forwardOf)[ref]
                                           : rt::kInvalidNodeRef;
            if (modelValue == rt::kInvalidNodeRef && ctx.forwardValue) {
                modelValue = ctx.forwardValue(ref);
            }
            part = zeroOfSpaceOf(
                *ctx.transaction,
                memberSpace.space,
                modelValue != rt::kInvalidNodeRef ? memberOfWitness(i, memberType, modelValue)
                                                  : rt::kInvalidNodeRef);
            if (part == rt::kInvalidNodeRef) {
                part = zeroOfCotangentType(ctx, memberType, memberSpace.space);
            }
            if (part == rt::kInvalidNodeRef) {
                refuseMember(ctx, TransposeRefusalCause::Component);
                ctx.os << " node=" << ref << " kind="
                       << (ctx.function->node(ref) != nullptr
                               ? static_cast<int>(ctx.function->node(ref)->kind)
                               : -1)
                       << " member=" << i
                       << " memberType=" << (memberType != nullptr ? memberType->toString() : "?")
                       << " space=" << memberSpace.space->toString()
                       << " why=no-zero-for-an-unread-member\n";
                return rt::kInvalidNodeRef;
            }
        }
        parts.push_back(part);
    }
    const gc_node_ref_t joined = aggregateOfMembers(ctx, joinSpaceType, parts);
    if (joined == rt::kInvalidNodeRef) {
        refuseMember(ctx, TransposeRefusalCause::Component);
        ctx.os << " node=" << ref << " type=" << joinPrimal->toString()
               << " why=the-member-join-built-nothing\n";
        return rt::kInvalidNodeRef;
    }
    return joined;
}

bool joinMemberReadOf(
    WalkContext &ctx, gc_node_ref_t ref, const std::vector<gc_node_ref_t> &slots) {
    std::vector<gc_node_ref_t> &cotangent = *ctx.book.cotangent;
    std::vector<bool> &hasCotangent       = *ctx.book.hasCotangent;
    const gc_node_ref_t whole             = cotangent[ref];
    // The value read **both whole and by member** has the adjoint of the two uses summed (`f(q) =
    // q.0 * 2.0 + g(q)`). That sum is the aggregate's addition, which is its members' addition one
    // place at a time -- derived from the type, not registered (design principles 12.1) -- and the
    // join writes it member by member, from the whole's own members.
    const gc_node_ref_t joined = memberJoinOf(ctx, ref, slots, whole);
    if (joined == rt::kInvalidNodeRef) {
        return false;
    }
    cotangent[ref]    = joined;
    hasCotangent[ref] = true;
    return true;
}

gc_node_ref_t armCotangentOf(
    WalkContext &ctx,
    const std::function<std::vector<gc_node_ref_t>(
        uint32_t, const std::vector<ArmSeed> &, const ArmLevel &)> &runSeeded,
    uint32_t oldRegion, gc_node_ref_t armResult, gc_node_ref_t armCotangent,
    const ArmLevel &level) {
    const std::vector<gc_node_ref_t> back =
        runSeeded(oldRegion, {ArmSeed{armResult, armCotangent}}, level);
    gc_node_ref_t answered = back.empty() ? rt::kInvalidNodeRef : back.front();
    const std::vector<gc_node_ref_t> &stops = level.stops;
    // An arm that does not move (it yields a constant) hands nothing back to its stop, and what it
    // hands back is the zero of the stop's own space: only one arm of a branch runs, and the join
    // takes whichever arm's answer there is.
    if (answered == rt::kInvalidNodeRef && !stops.empty() &&
        ctx.function->node(stops.front()) != nullptr) {
        const camel::core::TangentSpaceAnswer space =
            camel::core::tangentSpaceOf(ctx.function->node(stops.front())->dataType());
        if (space.hasSpace()) {
            // The shape of the zero is the shape of the value the stop is the tangent of, which the
            // cut carried when the type states none.
            const gc_node_ref_t shapeFrom =
                ctx.forwardOf != nullptr && stops.front() < ctx.forwardOf->size()
                    ? (*ctx.forwardOf)[stops.front()]
                    : rt::kInvalidNodeRef;
            answered = zeroOfSpaceOf(*ctx.transaction, space.space, shapeFrom);
        }
    }
    return answered;
}

// What one arm does with the cotangents it meets (see `transpose/walk.h` for the four places a
// cotangent can land). These were the innermost lambdas of the arm's walk, which is why they are
// the last of the walk's bookkeeping to leave it: what they read is the arm's own state
// (`ArmWalk`).

void addLocalCotangent(WalkContext &ctx, ArmWalk &arm, gc_node_ref_t ref, gc_node_ref_t node) {
    std::vector<gc_node_ref_t> &local = *arm.local;
    std::vector<bool> &hasLocal       = *arm.hasLocal;
    // The first contribution is stored as it arrives, so it is made the element the place reads
    // here, before either branch keeps it: `sumOfCotangents` does the same for the sums.
    node = elementOfArrayAnswer(ctx, cotangentTypeOfValue(ctx, ref), node);
    if (!hasLocal[ref]) {
        local[ref]    = node;
        hasLocal[ref] = true;
        return;
    }
    local[ref] = sumOfCotangents(ctx, cotangentTypeOfValue(ctx, ref), local[ref], node);
}

void deliverCotangent(
    WalkContext &ctx, ArmWalk &arm, gc_node_ref_t target, gc_node_ref_t node, gc_node_ref_t from) {
    // A constant is a known value and never a place a cotangent lands: the main walk's `Data`
    // member passes it over, and a call whose argument is a constant has no cotangent to hand
    // (`mul_t` does the same for a constant operand). Dropped before the region is asked, so a
    // constant the round reads from outside is neither an escape the round is said to have made nor
    // a sum this arm would build for it.
    if (isConstantNode(ctx, target)) {
        return;
    }
    // A value the round read that cannot hold a cotangent contributes zero: the round's answer does
    // not depend on it in a differentiable way, so there is nothing to carry out of the loop and no
    // accumulator to grow. Dropped here rather than at the escape collection, which would otherwise
    // build a float sum for an integer.
    if (!holdsACotangent(ctx, target)) {
        noteZeroContribution(ctx, target, from);
        return;
    }
    if (executingRegionOf(*ctx.function, target) == arm.oldRegion) {
        addLocalCotangent(ctx, arm, target, node);
        return;
    }
    // The space every accumulation below fills: a state's cotangent for a stop, the member's for a
    // component read, the escaped value's for an escape. One answer, asked once -- the place being
    // filled is a node this build made, so it cannot be asked.
    Type *const ctSpace                        = cotangentTypeOfValue(ctx, target);
    // The first contribution of a place is kept as it arrives (the escape channel stores it whole),
    // so the array an answer came as is made the element here, once, for every channel below.
    node                                       = elementOfArrayAnswer(ctx, ctSpace, node);
    const std::vector<gc_node_ref_t> &stops    = *arm.stops;
    std::vector<gc_node_ref_t> &portCotangents = *arm.portCotangents;
    for (size_t i = 0; i < stops.size(); ++i) {
        if (stops[i] != target) {
            continue;
        }
        portCotangents[i] = sumOfCotangents(ctx, ctSpace, portCotangents[i], node);
        return;
    }
    // A residual the arm read: the cotangent goes back into the slot it came from, named by the
    // slot's number. Nothing inside the arm stands for it, so dropping it here would be a claim
    // about the value rather than a rule about the cotangent.
    if (const camel::runtime::GCNode *targetNode = ctx.function->node(target);
        targetNode != nullptr && nodeOperatorOf(*ctx.function, target) == NodeOperator::Access) {
        const std::optional<MemberRead> read = memberReadOf(*ctx.function, target);
        const bool onAResidualPort =
            read.has_value() && std::any_of(stops.begin(), stops.end(), [&](gc_node_ref_t stopRef) {
                return stopRef == read->value;
            });
        if (read.has_value() && onAResidualPort) {
            auto &slot = (*arm.residualBack)[read->place];
            slot       = sumOfCotangents(ctx, ctSpace, slot, node);
            ctx.os << "TRANSPOSE function=" << ctx.function->name()
                   << " residual-return slot=" << read->place << " region=" << arm.oldRegion
                   << '\n';
            return;
        }
    }
    if (arm.allowEscapes) {
        // The round read this value from outside: its cotangent leaves the loop through the capture
        // channel, accumulated over the rounds.
        auto &slot = (*arm.escapes)[target];
        if (slot.cotangent == rt::kInvalidNodeRef) {
            slot = Escape{node, from};
        } else {
            slot.cotangent = sumOfCotangents(ctx, ctSpace, slot.cotangent, node);
        }
        return;
    }
    // Named, not silent: a cotangent the arm cannot place -- a value from outside the region that
    // is neither a stop nor a residual the arm read -- is the one failure this walk has no rule
    // for, and the next reader needs to know which value it landed on.
    ctx.os << "TRANSPOSE function=" << ctx.function->name()
           << " arm-unplaced region=" << arm.oldRegion << " target=" << target << " from=" << from
           << '\n';
    *arm.armsOk = false;
}

gc_node_ref_t intConstantNode(WalkContext &ctx, int64_t value) {
    return ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(value),
        Type::Int64(),
        0);
}

bool isStateInitialValue(const std::vector<gc_node_ref_t> &stateInitials, gc_node_ref_t what) {
    return std::find(stateInitials.begin(), stateInitials.end(), what) != stateInitials.end();
}

gc_node_ref_t componentReadOf(
    WalkContext &ctx, const std::vector<Type *> &componentTypes, gc_node_ref_t loopNode,
    uint32_t index) {
    Type *const componentType = index < componentTypes.size() ? componentTypes[index] : nullptr;
    if (componentType == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t part = ctx.transaction->edit().addMemberReadNode(componentType, index);
    ctx.transaction->edit().setNormInputs(part, std::span<const gc_node_ref_t>(&loopNode, 1));
    return part;
}

// Three questions a call site asks about the values it stands on, and the one empty member an
// answer is allowed to hold. They were lambdas in `buildTransposeMember`; each is a reading of one
// value and not of the family that reads it.

std::string describeNodeValue(const WalkContext &ctx, gc_node_ref_t value) {
    const camel::runtime::GCNode *node = ctx.function->node(value);
    return std::to_string(value) + ':' +
           (node != nullptr ? std::string(camel::runtime::storedKindName(node->kind))
                            : std::string("-"));
}

void noteUnforwardedCause(
    WalkContext &ctx, bool &stoppedAtARegion,
    const std::function<gc_node_ref_t(gc_node_ref_t)> &forward, gc_node_ref_t ref, size_t param) {
    stoppedAtARegion          = false;
    const gc_node_ref_t probe = forward(ref);
    if (probe == rt::kInvalidNodeRef && stoppedAtARegion) {
        refuseMember(ctx, TransposeRefusalCause::CallValueComputedByTheBody, param);
        return;
    }
    refuseMember(ctx, TransposeRefusalCause::CallValueMissing, param);
}

gc_node_ref_t unitMemberOf(WalkContext &ctx, Type *unitType) {
    ::Tuple *emptyTuple = ::Tuple::create(0, camel::core::mm::autoSpace());
    return ctx.transaction->edit().materializeStaticValue(
        camel::core::rtdata::toSlot<camel::core::rtdata::Object *>(emptyTuple),
        unitType);
}

std::optional<size_t> unstatedParameterOfAnyInput(
    const WalkContext &ctx, std::span<const gc_node_ref_t> inputs,
    const std::vector<size_t> &portParameter) {
    const camel::graph::FrozenGraphAdapter face(*ctx.function);
    const size_t paramCount = face.funcType() != nullptr ? face.funcType()->normTypesCount() : 0;
    for (const gc_node_ref_t input : inputs) {
        if (const auto unstated = camel::transforms::unstatedParameterBehind(
                &face,
                input,
                portParameter,
                paramCount,
                ctx.book.nodeCount);
            unstated.has_value()) {
            return unstated;
        }
    }
    return std::nullopt;
}

bool lawsTakeStatedExtents(
    const camel::core::RuleFamily &family, std::string_view uri, size_t operandCount) {
    const auto laws = family.rulesOf(std::string(uri), operandCount);
    if (laws.empty()) {
        return false;
    }
    for (const auto &match : laws) {
        if (match.status != camel::core::RuleLookup::Found ||
            !match.rule.parameterTypes.has_value()) {
            return false;
        }
        // The names the left side binds: its head first (`index_into,xs,i`), then the operands and
        // any
        // `<>` value (`append,value,xs`). A law's parameter the left side does not bind is a port
        // the walk fills, and the walk fills one kind -- the extents.
        const std::string &written = match.rule.variables;
        const size_t listed =
            written.empty()
                ? 0
                : static_cast<size_t>(std::count(written.begin(), written.end(), ',')) + 1;
        const size_t boundCount = match.rule.head.empty() || listed == 0 ? listed : listed - 1;
        if (match.rule.parameterTypes->size() != boundCount + 1) {
            return false;
        }
    }
    return true;
}

std::optional<size_t> unstatedParameterForExtentsLaw(
    const WalkContext &ctx, std::string_view uri, std::span<const gc_node_ref_t> operands,
    const std::vector<size_t> &portParameter) {
    if (!lawsTakeStatedExtents(ctx.state.family, uri, operands.size())) {
        return std::nullopt;
    }
    bool open = false;
    for (const gc_node_ref_t operand : operands) {
        const camel::runtime::GCNode *const node = ctx.function->node(operand);
        const Type *const type                   = node != nullptr ? node->dataType() : nullptr;
        if (camel::core::type::statedExtentsOf(type).has_value()) {
            return std::nullopt;
        }
        open = open || (type != nullptr && type->code() == camel::core::type::TypeCode::Array);
    }
    if (!open) {
        return std::nullopt;
    }
    // The walk-back is asked of the function's own node count: the step may be one of a loop
    // body's, met before the walk's bookkeeping holds the count.
    const camel::graph::FrozenGraphAdapter face(*ctx.function);
    const size_t paramCount = face.funcType() != nullptr ? face.funcType()->normTypesCount() : 0;
    for (const gc_node_ref_t operand : operands) {
        if (const auto unstated = camel::transforms::unstatedParameterBehind(
                &face,
                operand,
                portParameter,
                paramCount,
                ctx.function->nodeCount());
            unstated.has_value()) {
            return unstated;
        }
    }
    return std::nullopt;
}

} // namespace camel::transforms
