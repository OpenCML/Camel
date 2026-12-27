// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace camel::core::rtdata {

/*
 * The one reading of an axis. An axis is a position among the dimensions of a value, counted from
 * 0 (design principles 5.4): a negative one is not a position, and a call that means the last
 * dimension writes its index. Every operator, kernel, pass and inference that reads an axis asks
 * here, so one written axis is answered the same way wherever it reaches.
 *
 * These four functions are the whole of the rule, and every reader asks here:
 *
 *   axisVerdict  what the axis is to the rank: a position, one below the first, one past the last
 *   axisRefusal  why the axis is not a position, or nothing when it is one
 *   axisIndex    the axis as an index, or nothing when it is not a position
 *   requireAxis  the axis as an index, handing the caller's fault the sentence to raise
 *
 * The sentence names the value it was given and the range it may write, so a program that wrote
 * `-1` is told what a position is rather than being given a dimension it did not name. The caller
 * supplies the fault itself: a native operator raises a runtime fault with the operator's name, a
 * shape kernel raises a ShapeError, and a type inference names it while the shape is stated --
 * each keeps its own kind of diagnostic while the decision stays one function.
 *
 * An index is a position on an axis, so the same file holds the sentence for refusing a constant
 * index that lies outside the extent its type states (`indexRefusal`): below 0 as much as at or
 * past the extent (types 5.3; expressions 7.1).
 */

/// What `axis` is to `rank` dimensions.
enum class AxisVerdict {
    Position, /// it is a position among them
    Negative, /// it is below the first one, which is not a position
    PastRank, /// it is past the last one
};

/// What `axis` is to `rank` dimensions, as the three answers the readers of an axis can act on
/// differently: a run-time kernel refuses either in one sentence, and an inference that can name
/// the fault while the shape is stated says it there instead of answering a shape for it.
inline AxisVerdict axisVerdict(int64_t axis, size_t rank) {
    if (axis < 0) {
        return AxisVerdict::Negative;
    }
    if (axis >= static_cast<int64_t>(rank)) {
        return AxisVerdict::PastRank;
    }
    return AxisVerdict::Position;
}

/// How a diagnostic writes a shape: `[2, 3]`.
inline std::string axisInputShape(std::span<const int64_t> shape) {
    std::string out = "[";
    for (size_t i = 0; i < shape.size(); ++i) {
        out += i ? ", " : "";
        out += std::to_string(shape[i]);
    }
    return out + "]";
}

/// Why `axis` is not a position among `rank` dimensions, or nothing when it is one. `input` is the
/// shape the axis was read against, written the way `axisInputShape` writes it, when the reader has
/// it: the sentence for an axis past the rank then says the rank and the shape together, because
/// the two halves of that fault are the position written and the shape it was written against. A
/// negative axis is not a position whatever the shape is, so that sentence names the rule alone.
inline std::optional<std::string>
axisRefusal(int64_t axis, size_t rank, std::string_view input = {}) {
    switch (axisVerdict(axis, rank)) {
    case AxisVerdict::Negative:
        return std::format("the axis {} is negative: an axis is a position counted from 0", axis);
    case AxisVerdict::PastRank:
        return input.empty() ? std::format("the axis {} is outside the rank {}", axis, rank)
                             : std::format(
                                   "the axis {} is outside the rank {} of the input {}",
                                   axis,
                                   rank,
                                   input);
    case AxisVerdict::Position:
        break;
    }
    return std::nullopt;
}

/// `axis` as an index into `rank` dimensions, or nothing when it is not a position.
inline std::optional<size_t> axisIndex(int64_t axis, size_t rank, std::string_view input = {}) {
    if (axisRefusal(axis, rank, input)) {
        return std::nullopt;
    }
    return static_cast<size_t>(axis);
}

/// `axis` as an index into `rank` dimensions. `refuse` is handed the sentence to fault with and is
/// expected to throw (or to answer in whatever way its layer refuses), so the value returned here
/// is the index of a position and never a fallback for one that was not.
template <class Refuse>
size_t requireAxis(int64_t axis, size_t rank, Refuse &&refuse, std::string_view input = {}) {
    if (std::optional<std::string> why = axisRefusal(axis, rank, input)) {
        refuse(std::move(*why));
    }
    return static_cast<size_t>(axis);
}

/// The sentence a refusal of a constant index gives: `index -1 is outside axis 0 of extent 3`. The
/// index names a position on `axis`, counted from 0 and lying inside the extent the type states for
/// that axis. A position outside the extent is outside it on either side: below 0 as much as at or
/// past the extent (types 5.3; expressions 7.1). One sentence, because one rule: the subscript on
/// an array, the tensor module's own index inference and take's constant index list all refuse
/// through this function, so a program reads the same words whichever of them enforced the rule.
inline std::string indexRefusal(int64_t index, int64_t axis, int64_t extent) {
    return std::format("index {} is outside axis {} of extent {}", index, axis, extent);
}
} // namespace camel::core::rtdata
