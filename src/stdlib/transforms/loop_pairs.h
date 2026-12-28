// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The mark `jvp` leaves on the loop it lifted, and the one arrangement that mark names.
 *
 * A loop the program wrote keeps its value as the states followed by the values it collects. The
 * lift gives every state that has a tangent space the pair of it, keeps each collected slot's array
 * as it was, and adds one more slot per collected slot after all of them -- the array of the
 * tangents (`jvp`'s `liftedLoopValueType` is where that type is written). A lifted loop's value is
 * therefore
 *
 *     (state_0 ..., state_{k-1}, value_0 ..., value_{s-1}, tangent_0 ..., tangent_{s-1})
 *
 * and its body's per-round result holds the same k + 2s components in the same places. That
 * arrangement is autodiff's own convention; it is not a shape of the kernel's loop, whose value
 * type says k + s and nothing about tangents.
 *
 * Whether a loop is the lift's product is not a question its type can answer: a loop that collects
 * two arrays of one type reads exactly like one value slot and its tangent slot. So the lift says
 * it on the node it built -- `tangent.pairs` = `value-then-tangent` -- and a reader that finds no
 * mark treats the loop as the program's own: it cuts nothing and halves nothing.
 */

#pragma once

#include "camel/core/derivative.h"
#include "camel/core/node_attrs.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/tree.h"

#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace camel::transforms {

/// The attribute `jvp` writes on the loop it lifted. Registered as a key of this module
/// (`module.cpp`, in the module's constructor, as `autodiff` registers its tag). A symbol value:
/// which arrangement, not how many pairs -- the count is the loop's own (`LoopLayout`).
inline constexpr std::string_view kTangentPairsKey = "tangent.pairs";

/// The one arrangement written today: the first s collection slots are the values and the last s
/// are their tangents, in the same order. A second arrangement would be a second word here.
inline constexpr std::string_view kValueThenTangent = "value-then-tangent";

/// The key as the registry knows it. The transforms module registers it in its constructor, so a
/// run that loaded the module has it; `kNoKey` says it was never registered, and a writer then
/// writes nothing rather than interning a name of its own (`registerKey` would).
inline camel::core::attr::AttrKey tangentPairsKey() {
    return camel::core::attr::findKey(kTangentPairsKey).value_or(camel::core::attr::kNoKey);
}

/// The places a lifted loop's value and tangent sit at, in its value and in its body's result.
/// Two counts and nothing else: a "was this lifted" flag would make this a second `LoopLayout`,
/// and whether the loop was lifted is the mark's answer (`loopPairsOf`).
struct LoopPairs {
    size_t stateCount = 0; ///< k
    size_t pairs      = 0; ///< s: value slots, each with a tangent slot after all of them

    /// The index of the c-th collected value's array in the value / in the body's result.
    size_t valueIndex(size_t c) const { return stateCount + c; }
    /// The index of the array of the c-th collected value's tangents.
    size_t tangentIndex(size_t c) const { return stateCount + pairs + c; }
    /// k + 2s: the components the body hands over each round.
    size_t resultSize() const { return stateCount + 2 * pairs; }
};

/// The places of a loop already read as lifted: `stateCount` states and `pairs` pairs (the count
/// `loopPairsOf` answered with, which the cut keeps in `LoopCut::collected`). A caller that has
/// already asked does not add the offsets itself.
inline LoopPairs loopPairsWith(size_t stateCount, size_t pairs) {
    return LoopPairs{.stateCount = stateCount, .pairs = pairs};
}

/// The k + 2s arrangement the loop at `attrs` says it has, or nothing and the reason it says no.
/// The mark is the answer to "was this loop lifted": without it the loop is the program's own and
/// a reader must leave it alone, whatever its slot count says.
///
/// After the mark, three things are checked because the mark and the loop must agree, and a
/// disagreement is a defect rather than a loop to guess about: the slot count is 2s with s > 0; the
/// value is a tuple of k + 2s members; and for every c the c-th slot and the (s + c)-th slot are
/// the same type whose element is its own tangent space (the lift writes the tangent array with the
/// value array's type, and collects no tangent for an element that has none).
inline std::optional<LoopPairs> loopPairsOf(
    camel::core::attr::AttrSetId attrs, size_t stateCount,
    const camel::core::type::Type *loopValueType, size_t collectionCount, std::string *why) {
    const auto refuse = [why](std::string reason) -> std::optional<LoopPairs> {
        if (why != nullptr) {
            *why = std::move(reason);
        }
        return std::nullopt;
    };
    const camel::core::attr::AttrKey key        = tangentPairsKey();
    const camel::core::attr::AttrValueId marked = key == camel::core::attr::kNoKey
                                                      ? camel::core::attr::kNoValue
                                                      : camel::core::attr::valueOf(attrs, key);
    if (marked == camel::core::attr::kNoValue) {
        return refuse(
            std::format(
                "this loop carries no '{}' mark, so nothing here says the loop was lifted",
                kTangentPairsKey));
    }
    const camel::core::attr::Value value = camel::core::attr::value(marked);
    if (value.kind != camel::core::attr::ValueKind::Symbol) {
        return refuse(
            std::format(
                "this loop's '{}' is not a symbol, so it does not name an arrangement",
                kTangentPairsKey));
    }
    if (value.text != kValueThenTangent) {
        return refuse(
            std::format(
                "this loop's '{}' says '{}', which is not an arrangement this reader knows ('{}' "
                "is)",
                kTangentPairsKey,
                value.text,
                kValueThenTangent));
    }
    if (collectionCount == 0 || collectionCount % 2 != 0) {
        return refuse(
            std::format(
                "this loop is marked '{}={}' but collects {} slot(s), which are not pairs",
                kTangentPairsKey,
                value.text,
                collectionCount));
    }
    const size_t pairs = collectionCount / 2;
    if (loopValueType == nullptr || loopValueType->code() != camel::core::type::TypeCode::Tuple) {
        return refuse(
            "this loop is marked as lifted but its value is not the tuple that holds "
            "the states, the values and their tangents");
    }
    if (camel::core::type::tree::arity(loopValueType).value_or(0) != stateCount + collectionCount) {
        return refuse(
            std::format(
                "this loop is marked as lifted but its value has {} member(s) where the mark needs "
                "{}",
                camel::core::type::tree::arity(loopValueType).value_or(0),
                stateCount + collectionCount));
    }
    for (size_t c = 0; c < pairs; ++c) {
        const camel::core::type::Type *values =
            camel::core::type::tree::childType(loopValueType, stateCount + c);
        const camel::core::type::Type *tangents =
            camel::core::type::tree::childType(loopValueType, stateCount + pairs + c);
        if (values == nullptr || tangents == nullptr ||
            !values->equals(const_cast<camel::core::type::Type *>(tangents))) {
            if (why != nullptr) {
                *why = std::format(
                    "collection slot {} is a '{}' where the lift writes the tangent of it as a "
                    "'{}', so the slots are not the values and their tangents in halves",
                    c,
                    values == nullptr ? std::string("void") : values->toString(),
                    tangents == nullptr ? std::string("void") : tangents->toString());
            }
            return std::nullopt;
        }
        // The two slots are the values and their tangents, and a tangent has the shape of the
        // value it differentiates: the slot the lift writes for the tangent is the value's own
        // gradient type (design principles 12.1). For a value that is its own tangent space that is
        // the value's type, and for a value whose gradient keeps every member in its own place it
        // is that type too -- so the question is the law's answer about the value, not a
        // comparison with a floating scalar.
        camel::core::type::Type *const gradient =
            camel::core::gradientTypeOf(const_cast<camel::core::type::Type *>(values));
        if (gradient == nullptr ||
            !gradient->equals(const_cast<camel::core::type::Type *>(values))) {
            if (why != nullptr) {
                *why = std::format(
                    "collection slot {} is a '{}', whose gradient is not a value of its own type, "
                    "so the lift collected no tangent beside it",
                    c,
                    values->toString());
            }
            return std::nullopt;
        }
    }
    return LoopPairs{.stateCount = stateCount, .pairs = pairs};
}

} // namespace camel::transforms