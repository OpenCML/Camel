// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The counting loop a reverse pass runs over a forward loop's rounds.
 *
 * A reverse pass runs the rounds the forward pass ran, from the last to the first. The writers of
 * such a loop differ only in how they know the number of rounds: one reads the tape the forward
 * half recorded, the other recomputes it from the loop's own control (an interval's bounds, an
 * array's length, a condition re-run). This file states "how many rounds were there" and "when is
 * the count spent" once, so every writer of a reverse loop reads the same answer.
 */

#pragma once

#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/base.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace camel::transforms {

/// Where the number of rounds a reverse loop counts backwards from comes from.
struct ReverseRoundCount {
    enum class Source : uint8_t {
        /// The residuals the forward pass recorded, one per round: how many there are is the count.
        TapeLength,
        /// A value the caller computed by re-running the loop's control (no recording involved).
        Recomputed,
    };
    Source source = Source::TapeLength;
    /// The residual array, when the source is TapeLength.
    camel::runtime::gc_node_ref_t tape = camel::runtime::kInvalidNodeRef;
    /// The number itself, when the source is Recomputed.
    camel::runtime::gc_node_ref_t value = camel::runtime::kInvalidNodeRef;
};

namespace reverse_loop_detail {

inline camel::runtime::gc_node_ref_t addOperNode(
    camel::runtime::GraphTransaction &transaction, camel::core::type::Type *type,
    std::string_view uri, std::span<const camel::runtime::gc_node_ref_t> in) {
    auto &draft                              = transaction.edit();
    const camel::runtime::gc_node_ref_t node = draft.addOperNode(type, nullptr, uri);
    draft.setNormInputs(node, in);
    return node;
}

inline camel::runtime::gc_node_ref_t
addInt(camel::runtime::GraphTransaction &transaction, int64_t value) {
    auto &draft = transaction.edit();
    return draft.materializeStaticValue(
        camel::core::rtdata::toSlot<int64_t>(value),
        camel::core::type::Type::Int64());
}

} // namespace reverse_loop_detail

/// The round a reverse counting loop starts at: `rounds - 1`, with the number taken from the
/// caller's source. The value is an `int` the condition region compares against zero.
inline camel::runtime::gc_node_ref_t
reverseFirstRound(camel::runtime::GraphTransaction &transaction, const ReverseRoundCount &rounds) {
    using camel::core::type::Type;
    camel::runtime::gc_node_ref_t count = rounds.value;
    if (rounds.source == ReverseRoundCount::Source::TapeLength) {
        const std::array<camel::runtime::gc_node_ref_t, 1> tape{rounds.tape};
        count = reverse_loop_detail::addOperNode(
            transaction,
            Type::Int64(),
            camel::core::uri::StructLenArr,
            tape);
    }
    const std::array<camel::runtime::gc_node_ref_t, 2> begin{
        count,
        reverse_loop_detail::addInt(transaction, 1)};
    return reverse_loop_detail::addOperNode(
        transaction,
        Type::Int64(),
        camel::core::uri::SubInt64,
        begin);
}

/// The condition region of a reverse counting loop: one more round while the round index -- the
/// first of the loop's states -- is not negative. A reverse pass never asks the source loop's own
/// condition; it counts the rounds the forward pass took, backwards, and this is the test that says
/// when the count is spent.
inline void buildReverseCondRegion(
    camel::runtime::GraphTransaction &transaction, uint32_t region,
    std::span<camel::core::type::Type *const> stateTypes) {
    using camel::core::type::Type;
    auto &draft = transaction.edit();
    draft.setInsertRegion(region);
    std::vector<camel::runtime::gc_node_ref_t> ports;
    for (Type *type : stateTypes) {
        ports.push_back(draft.addPortNode(type, draft.allocateRuntimeSlot(type)));
    }
    draft.setRegionPorts(region, ports);
    const std::array<camel::runtime::gc_node_ref_t, 2> compare{
        ports.front(),
        reverse_loop_detail::addInt(transaction, 0)};
    draft.setRegionResult(
        region,
        reverse_loop_detail::addOperNode(
            transaction,
            Type::Bool(),
            camel::core::uri::GreaterThanOrEqualInt64,
            compare));
    draft.setInsertRegion(0);
}

} // namespace camel::transforms
