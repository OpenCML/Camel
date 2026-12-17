// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a reader asks of a sequence. A loop delivers its rounds as an array or a stream; a
 * consumer either reads the sequence whole, or asks one of the questions whose answer is the
 * repetition's own final state or round count. A native reader states that question in the
 * operator table, so a pass decides by what the reader is rather than by the letters of its
 * name.
 */

#pragma once

#include <cstdint>

namespace camel::core {

enum class SequenceUse : std::uint8_t {
    None = 0,
    Last,
    LastOr,
    Count,
    First,
};

inline const char *sequenceUseName(SequenceUse use) {
    switch (use) {
    case SequenceUse::Last:
        return "last";
    case SequenceUse::LastOr:
        return "last_or";
    case SequenceUse::Count:
        return "count";
    case SequenceUse::First:
        return "first";
    case SequenceUse::None:
        break;
    }
    return "none";
}

} // namespace camel::core