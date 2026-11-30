// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which written form a repetition whose rounds have no order against each other came from
 * (design repetition, `each`, `find` and `race`). The parser's AST and the front end's tree (GCT)
 * share this enumeration, so that the form a program wrote is read in one vocabulary; the graph
 * builder is the one place that decides what each form lowers to.
 *
 *   Each           each for x in xs if c do e     the rounds' values, by position
 *   Find           find for x in xs if c do e     the first round by index whose body is not null
 *   Race           race for x in xs do e          the first round to finish without a fault
 *   Comprehension  [e for x in xs if c]           the sugar for `each`, without the declaration that
 *                                                 the rounds are unordered
 */

#pragma once

#include <cstdint>

namespace camel::core {

enum class RepetitionForm : uint8_t {
    Each          = 0,
    Find          = 1,
    Race          = 2,
    Comprehension = 3,
};

/// The word the program writes for the form: "each", "find", "race"; "comprehension" for the
/// bracket form, which has no word of its own.
constexpr const char *repetitionFormName(RepetitionForm form) {
    switch (form) {
    case RepetitionForm::Each:
        return "each";
    case RepetitionForm::Find:
        return "find";
    case RepetitionForm::Race:
        return "race";
    case RepetitionForm::Comprehension:
        return "comprehension";
    }
    return "";
}

} // namespace camel::core
