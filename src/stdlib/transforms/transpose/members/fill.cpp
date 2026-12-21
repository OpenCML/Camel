// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A `Fill` writes an aggregate out of its components, so its cotangent is each component,
 * in the order and at the places the fill wrote them.
 *
 * The whole-cotangent projection is `projectFillCotangent`, which the member walk and a seeded arm
 * walk both call. What remains in `MemberWalk::nodeFill` is the other case: members that were read
 * one at a time and left their own cotangents on the construction.
 */

#include "transpose/walk_member.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

FillProjection projectFillCotangent(
    WalkContext &ctx, gc_node_ref_t ref, gc_node_ref_t whole,
    const std::function<void(gc_node_ref_t, gc_node_ref_t)> &place) {
    FillProjection projection;
    const auto fillPayload = fillPayloadOf(*ctx.function, ref);
    if (!fillPayload) {
        projection.failure = FillProjectionFailure::NoPayload;
        return projection;
    }
    const std::vector<gc_node_ref_t> &parts = fillPayload->values;
    projection.parts                        = parts.size();
    // A tuple that holds a number beside a differentiable value has no cotangent
    // space as a whole and a gradient type of its own all the same: its members are
    // read back at that type's places.
    Type *wholeType = cotangentTypeOfValue(ctx, ref);
    if (wholeType == nullptr && ctx.function->node(ref) != nullptr &&
        ctx.function->node(ref)->dataType() != nullptr &&
        camel::core::hasPartialTangent(ctx.function->node(ref)->dataType())) {
        wholeType = camel::core::gradientTypeOf(ctx.function->node(ref)->dataType());
    }
    projection.wholeType = wholeType;
    // **The arity rule lands here**: one name answers the count,
    // and a type the question does not apply to gets no answer rather than a number
    // read out of its bytes. "No member count" is not "zero members" -- the branch
    // below asks the type what extent it states instead, and a type that states
    // neither is refused by name below.
    const std::optional<size_t> memberCountByLayout = camel::core::type::tree::arity(wholeType);
    size_t memberCount                              = memberCountByLayout.value_or(0);
    bool membersByIndex                             = false;
    if (!memberCountByLayout && wholeType != nullptr) {
        const std::optional<std::vector<int64_t>> extents =
            camel::core::type::statedExtentsOf(wholeType);
        if (extents.has_value() && !extents->empty()) {
            // Every element of an array whose extents the type states, whatever
            // its rank: a fill lists the elements the source computed, each at its
            // flat position in the value (`slots`), and the others are the
            // template's constants.
            memberCount = 1;
            for (const int64_t extent : *extents) {
                memberCount *= static_cast<size_t>(extent);
            }
            membersByIndex = true;
        } else if (
            !extents.has_value() && wholeType->code() == camel::core::type::TypeCode::Array &&
            tt::as_ptr<camel::core::type::ArrayType>(wholeType)->elemType() != nullptr &&
            tt::as_ptr<camel::core::type::ArrayType>(wholeType)->rank() == 1) {
            // An array of one dimension whose length the type leaves open
            // (`float[]`): the construction's operands are its members -- an array
            // literal has exactly as many elements as it was written with -- so the
            // count is the operands', and each member is still read back by index.
            // A type that states a length has to agree with it (the branch above).
            memberCount    = parts.size();
            membersByIndex = true;
        }
    }
    // The count has to be **known** as well as matched: a type that states neither
    // a tuple's arity nor an array's extents is the refusal, even where it hands
    // out no operand at all (an empty construction of an unstated shape would
    // otherwise pass a `0 == 0` and place nothing, silently). A fill lists the
    // members it computes and takes the rest from its template (constants), each
    // value at the slot the payload names; so the operands are at most the members,
    // and a slot past the last member is no member.
    bool slotsFit = parts.size() <= memberCount && fillPayload->slots.size() >= parts.size();
    for (size_t i = 0; slotsFit && i < parts.size(); ++i) {
        slotsFit = static_cast<size_t>(fillPayload->slotOf(i)) < memberCount;
    }
    projection.memberCountByLayout = memberCountByLayout.has_value();
    projection.membersByIndex      = membersByIndex;
    projection.memberCount         = memberCount;
    if (whole == rt::kInvalidNodeRef || wholeType == nullptr ||
        !(memberCountByLayout.has_value() || membersByIndex) || !slotsFit) {
        projection.failure = FillProjectionFailure::NoWholeCotangent;
        return projection;
    }
    Type *const indexedElement =
        membersByIndex ? tt::as_ptr<camel::core::type::ArrayType>(wholeType)->elemType() : nullptr;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (isConstantNode(ctx, parts[i])) {
            continue;
        }
        gc_node_ref_t member = rt::kInvalidNodeRef;
        if (membersByIndex) {
            if (indexedElement == nullptr) {
                projection.failure = FillProjectionFailure::UnreadableMember;
                return projection;
            }
            // The element the position names, taken from the array by the index
            // the operand's own place states. Two operands: the array and the
            // position; the axis word stays the declaration's default, the first
            // dimension, which is the only one a rank-one value has.
            const gc_node_ref_t at = ctx.draft->materializeStaticValue(
                camel::core::rtdata::toSlot<camel::core::rtdata::Int64>(
                    static_cast<int64_t>(fillPayload->slotOf(i))),
                Type::Int64(),
                rt::kGCNodeFlagConstant);
            const std::array<gc_node_ref_t, 2> indexed{whole, at};
            member = ctx.draft->addOperNode(indexedElement, nullptr, camel::core::uri::IndexArr);
            ctx.draft->setNormInputs(
                member,
                std::span<const gc_node_ref_t>(indexed.data(), indexed.size()));
        } else {
            // The k-th value fills the slot the construction names for it, which is
            // its own place unless the construction lists some members only.
            const size_t place     = fillPayload->slotOf(i);
            Type *const memberType = camel::core::type::tree::childType(wholeType, place);
            if (memberType == nullptr) {
                projection.failure = FillProjectionFailure::UnreadableMember;
                return projection;
            }
            member = wholeType->code() == camel::core::type::TypeCode::Struct
                         ? ctx.draft->addMemberReadNode(
                               memberType,
                               std::string(
                                   tt::as_ptr<camel::core::type::StructType>(wholeType)->fieldName(
                                       place)))
                         : ctx.draft->addMemberReadNode(memberType, static_cast<uint32_t>(place));
            ctx.draft->setNormInputs(member, std::span<const gc_node_ref_t>(&whole, 1));
        }
        if (member == rt::kInvalidNodeRef) {
            projection.failure = FillProjectionFailure::UnreadableMember;
            return projection;
        }
        place(parts[i], member);
    }
    return projection;
}

bool MemberWalk::nodeFill(gc_node_ref_t ref, const camel::runtime::GCNode *) {
    // The value that holds a tuple hands each slot to the component it belongs to. The
    // slots nobody read are zeros, not holes: a component that is not asked for pulls
    // back nothing, and saying so with a zero is the same statement a parameter no
    // cotangent reached makes below.
    const auto found = memberCotangents.find(ref);
    if (found == memberCotangents.end()) {
        // The cotangent arrived at the construction itself: the member-wise projection is
        // `projectFillCotangent`, the same rule a seeded arm walk calls. A construction that
        // cannot place its members is refused by name, never dropped.
        const FillProjection projection = projectFillCotangent(
            walkCtx,
            ref,
            cotangent[ref],
            [this](gc_node_ref_t target, gc_node_ref_t member) { addCotangent(target, member); });
        if (projection.failure != FillProjectionFailure::None) {
            refuse(TransposeRefusalCause::Kind);
            switch (projection.failure) {
            case FillProjectionFailure::None:
                break;
            case FillProjectionFailure::NoPayload:
                os << " node=" << ref << " kind=fill no-payload\n";
                break;
            case FillProjectionFailure::NoWholeCotangent:
                // The two numbers the guard compared, so the line says *which* fact failed:
                // `members=-` is a type that states no member count at all (the repair is a
                // declaration), and a number that is not `parts=` is a construction whose
                // operands are not its members. A line without them says only that some
                // count disagreed, which is not a reading.
                os << " node=" << ref << " kind=fill whole-cotangent node=" << ref << " type="
                   << (projection.wholeType != nullptr ? projection.wholeType->toString()
                                                       : std::string("?"))
                   << " members=";
                if (projection.memberCountByLayout || projection.membersByIndex) {
                    os << projection.memberCount;
                } else {
                    os << '-';
                }
                os << " parts=" << projection.parts << '\n';
                break;
            case FillProjectionFailure::UnreadableMember:
                os << " node=" << ref << " kind=fill member-type node=" << ref << '\n';
                break;
            }
            return false;
        }
        return true;
    }
    const auto memberFill = fillPayloadOf(*function, ref);
    if (!memberFill) {
        refuse(TransposeRefusalCause::Kind);
        os << " node=" << ref << " kind=fill no-payload\n";
        return false;
    }
    const std::vector<gc_node_ref_t> &parts = memberFill->values;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (isConstant(parts[i])) {
            continue;
        }
        const gc_node_ref_t part =
            i < found->second.size() ? found->second[i] : rt::kInvalidNodeRef;
        if (part != rt::kInvalidNodeRef) {
            addCotangent(parts[i], part);
            continue;
        }
        // The zero of a slot nobody read is the zero of that component's own cotangent
        // space, read from the component's type (`Tangent<f32>` is `f32`) and built by
        // that space's own zero (`zeroOfSpaceOf`): a component with no cotangent space
        // has no zero to write, so the slot is refused rather than handed a `float`.
        Type *const componentType = cotangentTypeOf(parts[i]);
        const gc_node_ref_t zero  = zeroOfSpaceOf(
            draft,
            componentType,
            parts[i] < forwardOf.size() ? forwardOf[parts[i]] : rt::kInvalidNodeRef);
        if (componentType == nullptr || zero == rt::kInvalidNodeRef) {
            os << "TRANSPOSE function=" << function->name() << " component-zero node=" << parts[i]
               << " slot=" << i << " no-cotangent-zero\n";
            complete = false;
            break;
        }
        addCotangent(parts[i], zero);
    }
    return true;
}

} // namespace camel::transforms
