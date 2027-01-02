// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Reading a value member by member (`q.0` by place, `qq.a` by name): one cotangent per
 * member place, filed in `memberCotangents` and joined by whatever holds the aggregate.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "transpose/walk_member.h"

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

bool MemberWalk::nodeAccess(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    auto &draft = transaction.edit();
    // Reading one member of a tuple or of a struct. The cotangent of the aggregate is a
    // value of the same shape: this place is what arrived here, and the other places
    // are zero. Filling them is the whole point -- dropping the
    // cotangent, on the reading that a member of the residuals is a known value, would
    // leave a tuple with no cotangent at all and every function returning one refused.
    //
    // **Which place.** A tuple read by place names its member by number
    // (`MemberKind::TupleIndex`); a struct read by name names it by the field's symbol
    // (`MemberKind::StructKey`), and a symbol is not an index. The place is the field's
    // own index in the declaration, because that -- not the order the body happened to
    // read the fields in -- is the order the parameter's cotangent is assembled in
    // (design principles 12.1). Resolving the name here is the one place the mapping
    // lives: this is the only node that says which member was read, so it is the only
    // place that can turn a name into the place the answer has for it.
    const std::optional<MemberRead> read = memberReadOf(*function, ref);
    // The read is the walk's when the value it reads belongs to the region this walk reads (the
    // top of the graph, or an arm's own region): a holder of an enclosing region is answered by
    // the arm's own delivery (`buildTransposeMember`'s `Access` arm), so the member walk at the
    // top of the graph leaves it alone as it leaves a read inside an arm alone.
    if (!read.has_value() || executingRegionOf(*function, read->value) != walkCtx.region) {
        return true;
    }
    const gc_node_ref_t holder        = read->value;
    // A value the graph only reads -- a closure member the cut carried -- is a constant of this
    // differentiation: its cotangent is dropped when it lands, so no member cotangent is filed for
    // it. The aggregate may hold a function member and then has no cotangent space at all; the
    // join of its members could not be written, and does not need to be.
    if (!wantsCotangent(holder)) {
        return true;
    }
    const std::optional<size_t> place = memberPlaceOf(walkCtx, ref, *read);
    if (!place.has_value()) {
        return false;
    }
    const size_t member = *place;
    // A tuple inside a tuple: the read this node takes a component of is itself read a
    // component at a time, so its cotangent is a tuple, not a number, and it belongs to
    // the value the slot holds rather than to a slot of the holder's own cotangent. A
    // tuple put where a component cotangent belongs is not a cotangent at all, and the
    // walk cannot see it: it answered a silent zero. So the sub-tuple's slots are
    // handed over to the component the slot names -- `t.0.1` gives the second slot of
    // `t.0`'s cotangent to `t.0`'s own value, which is a tuple written out in the body.
    const auto nested = memberCotangents.find(ref);
    if (nested != memberCotangents.end() && !fillPayloadOf(*function, holder)) {
        // The holder is a value the body *received* and read a member of (`m.l` of a
        // struct parameter), not one it built: there is no member value to hand the
        // sub-slots to, so this member's cotangent is joined from them, here, and
        // placed in the holder's slot like any member read whole -- the join the
        // parameter's own port makes, one level down.
        // The value the cut carried for the holder is the witness of every shape inside
        // it: this member of it is the witness of this member's own shape, which is
        // what the join below makes the zero of an unread member from.
        if (forwardOf[ref] == rt::kInvalidNodeRef && forwardOf[holder] != rt::kInvalidNodeRef &&
            function->node(ref)->dataType() != nullptr) {
            const Type *const holderType = function->node(holder)->dataType();
            const gc_node_ref_t memberWitness =
                holderType != nullptr && holderType->code() == camel::core::type::TypeCode::Struct
                    ? draft.addMemberReadNode(
                          const_cast<Type *>(function->node(ref)->dataType()),
                          std::string(
                              tt::as_ptr<camel::core::type::StructType>(
                                  const_cast<Type *>(holderType))
                                  ->fieldName(member)))
                    : draft.addMemberReadNode(
                          const_cast<Type *>(function->node(ref)->dataType()),
                          static_cast<uint32_t>(member));
            const gc_node_ref_t holderWitness = forwardOf[holder];
            draft.setNormInputs(memberWitness, std::span<const gc_node_ref_t>(&holderWitness, 1));
            forwardOf[ref] = memberWitness;
        }
        if (!joinMemberRead(ref, nested->second)) {
            return false;
        }
    } else if (nested != memberCotangents.end()) {
        const auto *held      = function->node(holder);
        const auto holderFill = fillPayloadOf(*function, holder);
        if (held == nullptr || !holderFill || member >= holderFill->values.size()) {
            refuse(TransposeRefusalCause::Component);
            os << " node=" << ref << " holder=" << holder << '\n';
            return false;
        }
        const std::vector<gc_node_ref_t> &parts2 = holderFill->values;
        std::vector<gc_node_ref_t> &into         = memberCotangents[parts2[member]];
        for (size_t j = 0; j < nested->second.size(); ++j) {
            const gc_node_ref_t part = nested->second[j];
            if (part == rt::kInvalidNodeRef) {
                continue;
            }
            if (into.size() <= j) {
                into.resize(j + 1, rt::kInvalidNodeRef);
            }
            into[j] = accumulate(cotangentTypeOf(parts2[member]), into[j], part);
        }
        hasCotangent[parts2[member]] = true;
        return true;
    }
    std::vector<gc_node_ref_t> &slots = memberCotangents[holder];
    const size_t count                = aggregateSlots(holder);
    if (slots.size() < count) {
        slots.resize(count, rt::kInvalidNodeRef);
    }
    if (member >= slots.size()) {
        return true;
    }
    // The slot holds a **member's** cotangent, so the sum is the member's space and not
    // the aggregate's: an aggregate space has no addition, and asking the holder would
    // refuse a sum that is a `float`'s or an `f32`'s own. The member is the value the
    // holder was filled with at this place when the holder is a Fill, and the aggregate
    // type's member when it is a value of aggregate type the body received rather than
    // built -- a struct parameter is the second, which is why the member's type is read
    // by `tree::childType` and not from a tuple type alone.
    const camel::runtime::GCNode *holderNode = function->node(holder);
    const auto holderFill                    = fillPayloadOf(*function, holder);
    Type *slotSpace                          = nullptr;
    if (holderNode != nullptr && holderFill && member < holderFill->values.size()) {
        slotSpace = cotangentTypeOf(holderFill->values[member]);
    } else if (
        const Type *const holderType = holderNode != nullptr ? holderNode->dataType() : nullptr;
        holderType != nullptr &&
        (holderType->code() == camel::core::type::TypeCode::Tuple ||
         holderType->code() == camel::core::type::TypeCode::Struct) &&
        member < camel::core::type::tree::arity(holderType).value()) {
        slotSpace = cotangentSpaceOf(camel::core::type::tree::childType(holderType, member));
    }
    if (slotSpace == nullptr) {
        refuse(TransposeRefusalCause::Component);
        os << " node=" << ref << " holder=" << holder << " slot=" << member << '\n';
        return false;
    }
    gc_node_ref_t &slot  = slots[member];
    slot                 = accumulate(slotSpace, slot, cotangent[ref]);
    hasCotangent[holder] = true;
    return true;
}

} // namespace camel::transforms
