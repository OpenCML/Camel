// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The transpose of an EACH (`MemberWalk::nodeEach`).
 *
 * Forward, an EACH runs its round body once per element of its space, at the element's position,
 * and collects one result per round into an array: the value is the array of the round results.
 * Backward the same rounds run again, over the cotangent array: a round is seeded with the
 * cotangent element at its position; its body walk answers the cotangent of what the round read --
 * the round's element, and the values of the region around the EACH that the round read without
 * being handed them -- and what all rounds answered for one value is summed over the rounds.
 *
 * The space is either one array (`each for x in xs`) or a counted interval (`each for x in
 * lo .. hi`, `each for x in r`, a counted tuple `each for (x, y) in (xs, ys)`): both rounds are
 * numbered by the round's own number, the first element at `i`, the second `lower + i` with the
 * element an integer. An array's element has a cotangent space and is answered as an array; an
 * interval's element is an integer, has no cotangent space, and is not answered -- the space
 * itself takes no cotangent either, since the rounds' cotangents are the array given to the
 * transposed EACH. The counted form states its space, a lower and an upper bound as its three
 * normal inputs and hands the round its number in its one body port; the array form hands the
 * element and, when the body reads a value that is a function of it, the round's number.
 *
 * The transpose is an EACH and not a loop: one round per element of the cotangent array, the
 * round's cotangent element is the round's port, and the value is the array of one answer per round
 * (a tuple of answers when a round answers several places, read apart by one small EACH per place,
 * as the reverse pass of a computed EACH reads its tape). A round that read the element and no
 * value outside answers nothing besides the element's cotangent, and the element's array is the
 * EACH's value as it stands. The sum over the rounds of a value read from outside is the pairwise
 * tree the round count fixes (design principles 4.2), `sumOverRounds` below: the same nodes as
 * `pullback.cpp#sumGradientArray`, built by its shape and not by calling a function named
 * `pairwise_fold`.
 *
 * An EACH whose rounds are filtered or arrived, whose space is neither one array nor one
 * counted interval (a stream, a tuple that pulls from one), or whose value is not one round result
 * per element has no transpose, and is refused by name before a node is built. What each of those
 * shapes is, and why it has no transpose, is said on the cases of `TransposeRefusalCause` and in
 * `refusal_text.cpp`.
 */

#include "transpose/walk_member.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;

namespace {

gc_node_ref_t
operOf(WalkContext &ctx, Type *type, std::string_view uri, std::vector<gc_node_ref_t> inputs) {
    const gc_node_ref_t made = ctx.transaction->edit().addOperNode(type, nullptr, uri);
    if (!inputs.empty()) {
        ctx.transaction->edit().setNormInputs(made, std::span<const gc_node_ref_t>(inputs));
    }
    return made;
}

Type *elementTypeOf(const Type *type) {
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
        return nullptr;
    }
    return static_cast<const ArrayType *>(type)->elemType();
}

bool sameType(Type *a, Type *b) {
    if (a == nullptr || b == nullptr) {
        return false;
    }
    return a == b || (a->assignableFrom(b) && b->assignableFrom(a));
}

/// One component of each tuple of `source` as an array of that component: an EACH of its own,
/// because the value of the transposed EACH is one array per answer and a reader names one answer,
/// not the tuple of them. `partTypes` is empty for a source whose element is the component itself
/// (the single-answer case, where no projection is built at all).
gc_node_ref_t projectionEach(
    WalkContext &ctx, gc_node_ref_t source, uint32_t parentRegion, Type *sourceElemType,
    Type *partType, const std::vector<Type *> &partTypes, uint32_t index) {
    auto &draft              = ctx.transaction->edit();
    const gc_node_ref_t node = draft.addEachNode(
        rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
        ArrayType::create(partType));
    const uint32_t region = draft.addRegion(rt::GCRegionKind::EachBody, parentRegion, node, 0);
    const uint32_t saved  = draft.insertRegion();
    draft.setInsertRegion(region);
    const gc_node_ref_t port =
        draft.addPortNode(sourceElemType, draft.allocateRuntimeSlot(sourceElemType));
    draft.setRegionPorts(region, std::span<const gc_node_ref_t>(&port, 1));
    draft.setRegionParams(
        region,
        FunctionType::create(
            camel::core::type::param_vec_t{},
            camel::core::type::param_vec_t{{sourceElemType, false}},
            Type::Void()));
    const gc_node_ref_t value =
        partTypes.empty() ? port : componentReadOf(ctx, partTypes, port, index);
    draft.setRegionResult(region, value);
    draft.setInsertRegion(saved);
    draft.setNormInputs(node, std::span<const gc_node_ref_t>(&source, 1));
    draft.setInsertRegion(parentRegion);
    const gc_node_ref_t countPort =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    {
        const std::array<gc_node_ref_t, 2> with{value, countPort};
        draft.setWithInputs(node, with);
    }
    draft.setInsertRegion(saved);
    return node;
}

/// The sum, over the rounds, of one contribution per round: the tree `pairwise_fold` fixes by the
/// round count (design principles 4.2). While the layer holds more than one part, adjacent pairs
/// are summed and an odd last part is carried to the next layer; the top is the sum, and an empty
/// array has no rounds and sums to `zero`. The shape is `pullback.cpp#sumGradientArray`; the
/// elements summed are cotangents, so `elemType` is the cotangent space and `zero` its zero.
/// Answers `kInvalidNodeRef` when there is no addition for `elemType`; the walk has recorded that
/// and the caller refuses with the cause it names.
gc_node_ref_t
sumOverRounds(WalkContext &ctx, gc_node_ref_t array, Type *elemType, gc_node_ref_t zero) {
    auto &draft                   = ctx.transaction->edit();
    Type *const arrayType         = draft.header(array)->dataType;
    const gc_node_ref_t zeroIndex = intConstantNode(ctx, 0);
    const gc_node_ref_t one       = intConstantNode(ctx, 1);
    const gc_node_ref_t two       = intConstantNode(ctx, 2);
    const gc_node_ref_t len = operOf(ctx, Type::Int64(), camel::core::uri::StructLenArr, {array});
    const gc_node_ref_t empty =
        operOf(ctx, Type::Bool(), camel::core::uri::EqualsInt64, {len, zeroIndex});
    const uint32_t outer = draft.insertRegion();
    return ctx.transaction->pick(
        rt::At{.region = outer},
        empty,
        2,
        [&](size_t arm, const rt::At &armAt) -> gc_node_ref_t {
            if (arm == 0) {
                return zero;
            }
            const uint32_t treeArm = armAt.region;
            draft.setInsertRegion(treeArm);
            const gc_node_ref_t round =
                draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
            const gc_node_ref_t loop = draft.addLoopNode(
                rt::GCLoopBody{.kind = camel::core::LoopKind::While, .collectionCount = 0},
                arrayType);
            draft.setNormInputs(loop, std::span<const gc_node_ref_t>(&array, 1));
            const uint32_t condRegion =
                draft.addRegion(rt::GCRegionKind::LoopCond, treeArm, loop, 0);
            const uint32_t bodyRegion =
                draft.addRegion(rt::GCRegionKind::LoopBody, treeArm, loop, 1);
            draft.setInsertRegion(condRegion);
            const gc_node_ref_t condLayer =
                draft.addPortNode(arrayType, draft.allocateRuntimeSlot(arrayType));
            draft.setRegionPorts(condRegion, std::span<const gc_node_ref_t>(&condLayer, 1));
            draft.setRegionParams(
                condRegion,
                FunctionType::create(
                    camel::core::type::param_vec_t{},
                    camel::core::type::param_vec_t{{arrayType, false}},
                    Type::Void()));
            const gc_node_ref_t condLen =
                operOf(ctx, Type::Int64(), camel::core::uri::StructLenArr, {condLayer});
            const gc_node_ref_t cond = operOf(
                ctx,
                Type::Bool(),
                camel::core::uri::GreaterThanOrEqualInt64,
                {condLen, two});
            draft.setRegionResult(condRegion, cond);
            draft.setInsertRegion(bodyRegion);
            const gc_node_ref_t bodyLayer =
                draft.addPortNode(arrayType, draft.allocateRuntimeSlot(arrayType));
            draft.setRegionPorts(bodyRegion, std::span<const gc_node_ref_t>(&bodyLayer, 1));
            draft.setRegionParams(
                bodyRegion,
                FunctionType::create(
                    camel::core::type::param_vec_t{},
                    camel::core::type::param_vec_t{{arrayType, false}},
                    Type::Void()));
            const gc_node_ref_t bodyLen =
                operOf(ctx, Type::Int64(), camel::core::uri::StructLenArr, {bodyLayer});
            const gc_node_ref_t half =
                operOf(ctx, Type::Int64(), camel::core::uri::DivideInt64, {bodyLen, two});
            const gc_node_ref_t indices = operOf(
                ctx,
                ArrayType::create(Type::Int64()),
                camel::core::uri::RangeInts,
                {zeroIndex, half, one});
            const gc_node_ref_t pairs = draft.addEachNode(
                rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
                ArrayType::create(elemType));
            draft.setNormInputs(pairs, std::span<const gc_node_ref_t>(&indices, 1));
            const uint32_t eachRegion =
                draft.addRegion(rt::GCRegionKind::EachBody, bodyRegion, pairs, 0);
            draft.setInsertRegion(eachRegion);
            const gc_node_ref_t pairRound =
                draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
            draft.setRegionPorts(eachRegion, std::span<const gc_node_ref_t>(&pairRound, 1));
            draft.setRegionParams(
                eachRegion,
                FunctionType::create(
                    camel::core::type::param_vec_t{},
                    camel::core::type::param_vec_t{{Type::Int64(), false}},
                    Type::Void()));
            const gc_node_ref_t twice =
                operOf(ctx, Type::Int64(), camel::core::uri::MultiplyInt64, {pairRound, two});
            const gc_node_ref_t lhs =
                operOf(ctx, elemType, camel::core::uri::IndexArr, {bodyLayer, twice});
            const gc_node_ref_t rhsIndex =
                operOf(ctx, Type::Int64(), camel::core::uri::AddInt64, {twice, one});
            const gc_node_ref_t rhs =
                operOf(ctx, elemType, camel::core::uri::IndexArr, {bodyLayer, rhsIndex});
            const gc_node_ref_t part = sumOfCotangents(ctx, elemType, lhs, rhs);
            if (part == rt::kInvalidNodeRef) {
                // No addition for this cotangent space: the walk has recorded it, and the member
                // refuses with the cause it names. The whole draft goes with the refusal.
                return rt::kInvalidNodeRef;
            }
            draft.setRegionResult(eachRegion, part);
            draft.setInsertRegion(bodyRegion);
            const gc_node_ref_t pairCount =
                draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
            {
                const std::array<gc_node_ref_t, 2> pairWith{part, pairCount};
                draft.setWithInputs(pairs, pairWith);
            }
            const gc_node_ref_t rem =
                operOf(ctx, Type::Int64(), camel::core::uri::ModuloInt64, {bodyLen, two});
            const gc_node_ref_t odd =
                operOf(ctx, Type::Bool(), camel::core::uri::EqualsInt64, {rem, one});
            const gc_node_ref_t lastIndex =
                operOf(ctx, Type::Int64(), camel::core::uri::SubInt64, {bodyLen, one});
            const gc_node_ref_t last =
                operOf(ctx, elemType, camel::core::uri::IndexArr, {bodyLayer, lastIndex});
            // `append` takes the array as its norm input and the value to add as its `with` input,
            // the way the builder writes a repeated append.
            const gc_node_ref_t appended =
                operOf(ctx, arrayType, camel::core::uri::StructAppendArr, {pairs});
            draft.setWithInputs(appended, std::span<const gc_node_ref_t>(&last, 1));
            const uint32_t oddOuter  = draft.insertRegion();
            const gc_node_ref_t next = ctx.transaction->pick(
                rt::At{.region = oddOuter},
                odd,
                2,
                [&](size_t arm, const rt::At &) -> gc_node_ref_t {
                    return arm == 0 ? appended : pairs;
                },
                arrayType);
            draft.setInsertRegion(bodyRegion);
            draft.setRegionResult(bodyRegion, next);
            {
                const std::array<gc_node_ref_t, 3> loopWith{
                    draft.region(bodyRegion).result,
                    draft.region(condRegion).result,
                    round};
                draft.setWithInputs(loop, loopWith);
            }
            draft.setInsertRegion(treeArm);
            const gc_node_ref_t top =
                operOf(ctx, elemType, camel::core::uri::IndexArr, {loop, zeroIndex});
            draft.setInsertRegion(outer);
            return top;
        },
        elemType);
}

/// The zero of a value the round read from outside: the value's own zero, shaped by the value the
/// walk forwards for it when the type leaves the shape open. `forward` is asked only when the type
/// states no zero of its own, so a walk that never needed the value does not go looking for it.
gc_node_ref_t zeroOfEscapedValue(
    WalkContext &ctx, const std::function<gc_node_ref_t(gc_node_ref_t)> &forward,
    gc_node_ref_t value) {
    gc_node_ref_t zero = zeroOfValue(ctx, value);
    if (zero == rt::kInvalidNodeRef) {
        (void)forward(value);
        zero = zeroOfValue(ctx, value);
    }
    return zero;
}

} // namespace

bool MemberWalk::nodeEach(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    auto &draft = transaction.edit();
    const uint32_t regionOrigin =
        static_cast<uint32_t>(function->region(function->nodeRegion(ref))->origin);
    const rt::GCEachBody each = function->eachBodyOf(ref);

    // ---- the shape of the node, refused by name before a node is built ----
    uint32_t bodyRegionOld = 0;
    bool filtered          = false;
    for (uint32_t r = 1; r < function->regionCount(); ++r) {
        const rt::GCRegion *const part = function->region(r);
        if (part == nullptr || part->owner != ref) {
            continue;
        }
        if (part->kind == rt::GCRegionKind::EachBody) {
            bodyRegionOld = r;
        } else if (part->kind == rt::GCRegionKind::EachCond) {
            filtered = true;
        }
    }
    if (filtered || each.join == rt::EachJoin::Keep) {
        refuse(TransposeRefusalCause::EachFiltered);
        os << " node=" << ref << " origin=" << regionOrigin
           << (filtered ? " why=the-rounds-have-a-condition\n" : " why=the-rounds-are-kept\n");
        return false;
    }
    if (each.join == rt::EachJoin::Arrived) {
        refuse(TransposeRefusalCause::EachArrived);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-results-arrive-in-completion-order\n";
        return false;
    }
    const auto oldNorm = function->normInputsOf(ref);
    // Two forms of an EACH space, and both are one reverse EACH over the cotangent array:
    //
    // - the array form (`each for x in xs`), its one normal input the space, the round's element
    //   the element at its position;
    // - the counted form (`each for x in a .. b`, `each for x in r` with a range value, a counted
    //   tuple `each for (x, y) in (xs, ys)`): the space is never materialised, the node's three
    //   normal inputs are the interval value and the two bounds, and the round's element is
    //   `lower + round` (design principles 4.2). The element of an interval is an integer, so it
    //   has no cotangent space and nothing is answered for the space itself: what a round read
    //   from outside the body is, and only that, is summed over the rounds below.
    //
    // Both iterate the cotangent array by position, so neither needs a cotangent per element that
    // the form cannot name; what differs is only how a rule that reads the round's element value
    // gets that value back (`roundValue` below).
    const bool countedForm       = each.spaceForm != 0;
    const gc_node_ref_t spaceRef = oldNorm.empty() ? rt::kInvalidNodeRef : oldNorm[0];
    const camel::runtime::GCNode *const spaceNode =
        spaceRef != rt::kInvalidNodeRef ? function->node(spaceRef) : nullptr;
    Type *const spaceType = spaceNode != nullptr ? spaceNode->dataType() : nullptr;
    if (!countedForm) {
        if (oldNorm.size() != 1 || spaceType == nullptr ||
            spaceType->code() != camel::core::type::TypeCode::Array) {
            refuse(TransposeRefusalCause::EachSpace);
            os << " node=" << ref << " origin=" << regionOrigin << " spaces=" << oldNorm.size()
               << " type=" << (spaceType != nullptr ? spaceType->toString() : std::string("-"))
               << " why=the-space-is-not-one-array\n";
            return false;
        }
    } else if (
        each.spaceForm != 1 || oldNorm.size() != 3 || spaceType == nullptr ||
        spaceType->code() != camel::core::type::TypeCode::Struct) {
        // The counted form states its space, a lower bound and an upper bound; a `Range` is the
        // three-field record the interval value is (`{start: int?, stop: int?, step: int}`). A node
        // whose space form is neither is a shape this file does not know.
        refuse(TransposeRefusalCause::EachSpace);
        os << " node=" << ref << " origin=" << regionOrigin
           << " form=" << static_cast<int>(each.spaceForm) << " spaces=" << oldNorm.size()
           << " type=" << (spaceType != nullptr ? spaceType->toString() : std::string("-"))
           << " why=the-counted-space-is-not-one-interval\n";
        return false;
    }
    Type *const elementType =
        countedForm ? static_cast<Type *>(Type::Int64()) : elementTypeOf(spaceType);

    const rt::GCRegion *const bodyPart =
        bodyRegionOld != 0 ? function->region(bodyRegionOld) : nullptr;
    const gc_node_ref_t oldBodyResult =
        bodyPart != nullptr ? bodyPart->result : rt::kInvalidNodeRef;
    const auto bodyPorts = bodyRegionOld != 0 ? function->regionPorts(bodyRegionOld)
                                              : std::span<const gc_node_ref_t>{};
    if (bodyPart == nullptr || oldBodyResult == rt::kInvalidNodeRef || bodyPorts.empty() ||
        bodyPorts.size() > 2 || (countedForm && bodyPorts.size() != 1)) {
        refuse(TransposeRefusalCause::EachShape);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-body-is-not-one-region-over-one-element\n";
        return false;
    }
    const camel::runtime::GCNode *const elementPortNode = function->node(bodyPorts[0]);
    if (elementPortNode == nullptr || !sameType(elementPortNode->dataType(), elementType)) {
        refuse(TransposeRefusalCause::EachShape);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-body-does-not-take-an-element-of-the-space\n";
        return false;
    }
    if (bodyPorts.size() == 2) {
        const camel::runtime::GCNode *const indexPortNode = function->node(bodyPorts[1]);
        if (indexPortNode == nullptr || indexPortNode->dataType() == nullptr ||
            indexPortNode->dataType()->code() != camel::core::type::TypeCode::Int64) {
            refuse(TransposeRefusalCause::EachShape);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=the-second-port-of-the-body-is-not-the-round\n";
            return false;
        }
    }
    const auto oldWith = function->withInputsOf(ref);
    if (oldWith.size() != 2 || oldWith[0] != oldBodyResult) {
        refuse(TransposeRefusalCause::EachResults);
        os << " node=" << ref << " origin=" << regionOrigin << " with=" << oldWith.size()
           << " why=the-rounds-do-not-hand-back-one-result-and-their-count\n";
        return false;
    }
    Type *const valueType      = node->dataType();
    Type *const bodyResultType = function->node(oldBodyResult) != nullptr
                                     ? function->node(oldBodyResult)->dataType()
                                     : nullptr;
    if (valueType == nullptr || valueType->code() != camel::core::type::TypeCode::Array ||
        bodyResultType == nullptr || bodyPart->exit != rt::GCRegionExit::Value ||
        !sameType(elementTypeOf(valueType), bodyResultType)) {
        refuse(TransposeRefusalCause::EachResults);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-value-is-not-the-array-of-one-round-result-each\n";
        return false;
    }
    Type *const roundType         = cotangentTypeOf(oldBodyResult);
    Type *const eachCotangentType = cotangentTypeOf(ref);
    Type *const eachCtElementType = elementTypeOf(eachCotangentType);
    if (roundType == nullptr || eachCtElementType == nullptr ||
        !sameType(eachCtElementType, roundType)) {
        refuse(TransposeRefusalCause::EachShape);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-rounds-result-has-no-cotangent-array\n";
        return false;
    }
    const gc_node_ref_t ctEach = cotangent[ref];
    if (ctEach == rt::kInvalidNodeRef) {
        // No cotangent arrived for the EACH's value: nothing is answered and nothing stands for it.
        return true;
    }

    // The cotangent of the element, when the element has one: the answer the space's array is
    // expected to receive. Read from the port, whose type is the element's.
    Type *const elementSpace = cotangentTypeOf(bodyPorts[0]);

    // The round's result is a value of the region around the EACH: the round body feeds nothing it
    // hands out, so the only cotangent a round adds is its own seed, to that value, and the body's
    // nodes are not on any path the walk would follow.
    if (executingRegionOf(*function, oldBodyResult) != bodyRegionOld) {
        const bool answersBodyValue = !isConstant(oldBodyResult) && wantsCotangent(oldBodyResult);
        if (elementSpace != nullptr) {
            const gc_node_ref_t zero = zeroOfEscapedValue(walkCtx, forward, spaceRef);
            if (zero == rt::kInvalidNodeRef) {
                refuse(TransposeRefusalCause::EachShape);
                os << " node=" << ref << " origin=" << regionOrigin
                   << " why=the-space-has-no-zero-to-answer-with\n";
                return false;
            }
            addAnswer(spaceRef, zero);
        }
        if (!answersBodyValue) {
            return true;
        }
        const uint32_t parentRegion = draft.insertRegion();
        const uint32_t revRegion    = draft.addRegion(rt::GCRegionKind::EachBody, parentRegion);
        const uint32_t saved        = draft.insertRegion();
        draft.setInsertRegion(revRegion);
        const gc_node_ref_t seedPort =
            draft.addPortNode(roundType, draft.allocateRuntimeSlot(roundType));
        draft.setRegionPorts(revRegion, std::span<const gc_node_ref_t>(&seedPort, 1));
        draft.setRegionParams(
            revRegion,
            FunctionType::create(
                camel::core::type::param_vec_t{},
                camel::core::type::param_vec_t{{roundType, false}},
                Type::Void()));
        draft.setRegionResult(revRegion, seedPort);
        draft.setInsertRegion(parentRegion);
        const gc_node_ref_t rev = draft.addEachNode(
            rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
            ArrayType::create(roundType));
        draft.setNodeOrigin(rev, regionOrigin);
        draft.setNormInputs(rev, std::span<const gc_node_ref_t>(&ctEach, 1));
        const gc_node_ref_t countPort =
            draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
        {
            const std::array<gc_node_ref_t, 2> with{seedPort, countPort};
            draft.setWithInputs(rev, with);
        }
        draft.setRegionOwner(revRegion, rev, 0);
        const gc_node_ref_t zero = zeroOfEscapedValue(walkCtx, forward, oldBodyResult);
        if (zero == rt::kInvalidNodeRef) {
            draft.setInsertRegion(saved);
            refuse(TransposeRefusalCause::EachShape);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=the-zero-of-the-rounds-result-has-no-shape\n";
            return false;
        }
        const gc_node_ref_t summed = sumOverRounds(walkCtx, rev, roundType, zero);
        if (summed == rt::kInvalidNodeRef) {
            draft.setInsertRegion(saved);
            refuse(TransposeRefusalCause::NoCotangentArithmetic);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=no-addition-for-the-rounds-result\n";
            return false;
        }
        addAnswer(oldBodyResult, summed);
        draft.setInsertRegion(saved);
        return true;
    }

    // ---- the reverse EACH: one round per cotangent element, seeded at the round's result ----
    const uint32_t parentRegion = draft.insertRegion();
    const uint32_t revRegion    = draft.addRegion(rt::GCRegionKind::EachBody, parentRegion);
    draft.setInsertRegion(revRegion);
    const gc_node_ref_t seedPort =
        draft.addPortNode(roundType, draft.allocateRuntimeSlot(roundType));
    // The round's number, a second port of the reverse body: the runtime hands a body with more
    // than one port the round's index beside the element, and a rule that reads the round's own
    // element value (`x * w` reads `x`, `x * x` reads `x` twice) gets that value back from it.
    const gc_node_ref_t roundIndexPort =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    {
        const std::array<gc_node_ref_t, 2> ports{seedPort, roundIndexPort};
        draft.setRegionPorts(revRegion, ports);
        draft.setRegionParams(
            revRegion,
            FunctionType::create(
                camel::core::type::param_vec_t{},
                camel::core::type::param_vec_t{{roundType, false}, {Type::Int64(), false}},
                Type::Void()));
    }
    // The body's stops are the ports the round was handed: the element, and the round's number
    // when the body was given one. A cotangent landing on either comes back as the round's answer
    // for that port; only the element's can be a cotangent (the number has no tangent space).
    const std::vector<gc_node_ref_t> stops(bodyPorts.begin(), bodyPorts.end());
    escapes.clear();
    allowEscapes = true;
    std::vector<gc_node_ref_t> answers;
    {
        // What the round was handed, when a law of the body asks for its value: the element is
        // `forward(space)[round]` for an array space and `forward(lower) + round` for a counted
        // one (`lower` is the node's second bound; a counted tuple's is the zero the builder
        // wrote, so the element of a tuple round is the round's number). The value the walk
        // forwards for a node outside the body is its own, copied forward as always.
        const gc_node_ref_t firstOldPort = bodyPorts[0];
        const gc_node_ref_t secondOldPort =
            bodyPorts.size() > 1 ? bodyPorts[1] : rt::kInvalidNodeRef;
        const gc_node_ref_t baseSource = countedForm ? oldNorm[1] : spaceRef;
        const std::function<gc_node_ref_t(gc_node_ref_t)> outerRoundValue = walkCtx.roundValue;
        std::function<gc_node_ref_t(gc_node_ref_t)> roundValue =
            [&](gc_node_ref_t at) -> gc_node_ref_t {
            if (at == secondOldPort) {
                return roundIndexPort;
            }
            if (at != firstOldPort) {
                return outerRoundValue ? outerRoundValue(at) : rt::kInvalidNodeRef;
            }
            // The space's own value (for an array) or the lower bound: a parameter's value the
            // body reads, which the caller hands in as a value port when the walk asks for one.
            const uint32_t here = draft.insertRegion();
            draft.setInsertRegion(parentRegion);
            const gc_node_ref_t base = forward(baseSource);
            draft.setInsertRegion(here);
            if (base == rt::kInvalidNodeRef) {
                // Ask for the value port; the probe that records asks retries with it. A value
                // that is not a parameter's own has nothing to ask, and the body walk then says
                // which law read what it could not get.
                (void)askForParameterValue(baseSource);
                return rt::kInvalidNodeRef;
            }
            return countedForm ? operOf(
                                     walkCtx,
                                     elementType,
                                     camel::core::uri::AddInt64,
                                     {base, roundIndexPort})
                               : operOf(
                                     walkCtx,
                                     elementType,
                                     camel::core::uri::IndexArr,
                                     {base, roundIndexPort});
        };
        walkCtx.roundValue = roundValue;
        const std::vector<ArmSeed> seeds{ArmSeed{oldBodyResult, seedPort}};
        // The body is walked as one region on its own level: its stops are the ports the round was
        // handed, and it answers no tuple of stops (answered empty, join type null), the way any
        // region that is not a branch arm's is walked.
        ArmLevel bodyLevel;
        bodyLevel.stops    = stops;
        bodyLevel.joinType = nullptr;
        answers            = runSeeded(bodyRegionOld, seeds, bodyLevel);
        walkCtx.roundValue = outerRoundValue;
    }
    allowEscapes = false;
    if (!armsOk) {
        draft.setInsertRegion(parentRegion);
        if (state.refusal.cause != TransposeRefusalCause::None) {
            // The round's own walk stopped and said why; that is this EACH's reason too.
            os << "TRANSPOSE function=" << function->name() << " node=" << ref
               << " origin=" << regionOrigin << " why=the-body-of-the-each-stopped\n";
            return false;
        }
        refuse(TransposeRefusalCause::EachShape);
        os << " node=" << ref << " origin=" << regionOrigin
           << " why=the-body-walk-stopped-without-an-answer\n";
        return false;
    }

    // The round's answer: the element's cotangent when the element has a cotangent space (zero when
    // the body read none -- the round's contribution is still one answer per round), then one per
    // value outside the body the round read, in target order.
    std::vector<gc_node_ref_t> partNodes;
    std::vector<Type *> partTypes;
    bool elementAnswered = false;
    if (elementSpace != nullptr) {
        gc_node_ref_t elementCt = answers.empty() ? rt::kInvalidNodeRef : answers[0];
        if (elementCt == rt::kInvalidNodeRef) {
            // The body never used the element it was handed. Every round still answers it, with
            // zero: an element with an open extent has no per-round zero to write, and then the
            // space is answered after the EACH by its own zero array instead.
            elementCt = zeroOfCotangentType(walkCtx, elementType, elementSpace);
        }
        if (elementCt != rt::kInvalidNodeRef) {
            partNodes.push_back(elementCt);
            partTypes.push_back(elementSpace);
            elementAnswered = true;
        }
    }
    // The escapes in target order: the parts, the reading and the answers follow the graph rather
    // than the map's iteration order.
    std::vector<std::pair<gc_node_ref_t, gc_node_ref_t>> escaped;
    {
        std::vector<std::pair<gc_node_ref_t, Escape>> caught(escapes.begin(), escapes.end());
        std::sort(caught.begin(), caught.end(), [](const auto &a, const auto &b) {
            return a.first < b.first;
        });
        for (const auto &entry : caught) {
            if (entry.second.cotangent == rt::kInvalidNodeRef || isConstant(entry.first) ||
                !wantsCotangent(entry.first)) {
                // A constant or a value the answer says nothing about (a `with` value, a closure
                // member) holds no answer: the cotangent is read, not answered.
                continue;
            }
            Type *const space = cotangentTypeOf(entry.first);
            if (space == nullptr) {
                draft.setInsertRegion(parentRegion);
                refuse(TransposeRefusalCause::EachShape);
                os << " node=" << ref << " origin=" << regionOrigin << " escape=" << entry.first
                   << " why=the-escaped-value-has-no-cotangent-space\n";
                return false;
            }
            escaped.emplace_back(entry.first, entry.second.cotangent);
            partNodes.push_back(entry.second.cotangent);
            partTypes.push_back(space);
        }
    }
    gc_node_ref_t revBodyResult = rt::kInvalidNodeRef;
    if (partNodes.empty()) {
        // Nothing this round answers: the region still has to yield a node its port carries, so it
        // yields the seed and the EACH's value is never read (`accounts` below).
        revBodyResult = seedPort;
    } else if (partNodes.size() == 1) {
        revBodyResult = partNodes[0];
    } else {
        revBodyResult = tupleOf(partNodes, partTypes).first;
    }
    draft.setRegionResult(revRegion, revBodyResult);
    const size_t answerCount = partNodes.size();
    // A round that answers nothing -- the element has no cotangent space and no value outside the
    // body was read -- still leaves a well-formed EACH behind: the region's owner is the EACH, and
    // the EACH reads the cotangent array and yields the seed per round. Its value is read by
    // nothing, which is the forward pass's own waste and not a wrong answer; a region left without
    // its owner is a graph the runtime refuses.
    Type *const revElementType =
        answerCount == 0
            ? roundType
            : (answerCount == 1
                   ? partTypes[0]
                   : static_cast<Type *>(camel::core::type::TupleType::create(partTypes)));
    draft.setInsertRegion(parentRegion);
    const gc_node_ref_t rev = draft.addEachNode(
        rt::GCEachBody{.join = rt::EachJoin::Collect, .spaceForm = 0},
        ArrayType::create(revElementType));
    draft.setNodeOrigin(rev, regionOrigin);
    draft.setNormInputs(rev, std::span<const gc_node_ref_t>(&ctEach, 1));
    const gc_node_ref_t countPort =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    {
        const std::array<gc_node_ref_t, 2> with{revBodyResult, countPort};
        draft.setWithInputs(rev, with);
    }
    draft.setRegionOwner(revRegion, rev, 0);
    // One per-round array per answer: the EACH's own value when a round answers one place, and one
    // projection EACH per place when it answers a tuple.
    std::vector<gc_node_ref_t> arrays;
    if (answerCount == 1) {
        arrays.push_back(rev);
    } else {
        for (size_t k = 0; k < answerCount; ++k) {
            arrays.push_back(projectionEach(
                walkCtx,
                rev,
                parentRegion,
                revElementType,
                partTypes[k],
                partTypes,
                static_cast<uint32_t>(k)));
        }
    }
    size_t next = 0;
    if (elementAnswered) {
        addAnswer(spaceRef, arrays[next++]);
    } else if (elementSpace != nullptr) {
        // The element has a cotangent space but no per-round zero could be written for it (an open
        // extent in the element's type): the space's own zero is shaped by the array it names.
        const gc_node_ref_t zero = zeroOfEscapedValue(walkCtx, forward, spaceRef);
        if (zero == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::EachShape);
            os << " node=" << ref << " origin=" << regionOrigin
               << " why=the-space-has-no-zero-to-answer-with\n";
            return false;
        }
        addAnswer(spaceRef, zero);
    }
    for (const auto &entry : escaped) {
        const gc_node_ref_t target = entry.first;
        const gc_node_ref_t array  = arrays[next];
        Type *const space          = partTypes[next];
        ++next;
        const gc_node_ref_t zero = zeroOfEscapedValue(walkCtx, forward, target);
        if (zero == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::EachShape);
            os << " node=" << ref << " origin=" << regionOrigin << " escape=" << target
               << " why=the-zero-of-the-escaped-value-has-no-shape\n";
            return false;
        }
        const gc_node_ref_t summed = sumOverRounds(walkCtx, array, space, zero);
        if (summed == rt::kInvalidNodeRef) {
            refuse(TransposeRefusalCause::NoCotangentArithmetic);
            os << " node=" << ref << " origin=" << regionOrigin << " escape=" << target
               << " why=no-addition-for-the-escaped-cotangent\n";
            return false;
        }
        addAnswer(target, summed);
    }
    return true;
}

} // namespace camel::transforms
