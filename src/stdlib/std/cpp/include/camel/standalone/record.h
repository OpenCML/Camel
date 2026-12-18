// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The records of a program written by std::cpp: a struct or a tuple, held as a plain C++
 * aggregate with one member per field (docs/design/cpp-standalone/README.cn.md, section 4).
 * A record is a value, so every change of one field makes another record (design principles 5.2).
 */

#pragma once

#include "camel/rt/core.h"
#include "camel/standalone/opt.h"

#include <string>
#include <utility>

namespace camel::standalone {

using namespace camel::rt;

/// The range as the value of its own type (`:range/to_range` and `:struct/range` -- `a..b` and
/// `range(a, b, s)`, one value; design principles 4.2, 5.4): the record of the standard library's
/// `Range`, whose two ends are `int?` and whose step is an `int`. An end is null when the program
/// leaves it out -- `a..`, `..b` and `..` -- so both are taken as the optional they are and put in
/// the field unchanged. The array of the same integers is `to_array`'s, which is a walk of the
/// range and not a form of it, so this is the only place the record's shape is written in C++.
template <typename Record> Record makeRange(Opt<int64_t> start, Opt<int64_t> stop, int64_t step) {
    return Record{start, stop, step};
}

/// The step a walk needs: a step of 0 names no sequence at all, whatever its two ends are, so the
/// record of a range, the array of the integers a step names (`rt::range`, array.h) and the walk
/// through them refuse it with one judgement and one sentence. The fault is named `range`: that is
/// the value the three numbers are, and `to_array` only walks it. An end the program left out has
/// no number, and the sentence names it `?`.
inline void
requireMovingStep(Opt<int64_t> start, Opt<int64_t> stop, int64_t step, const Site &site) {
    if (step == 0) [[unlikely]] {
        const auto bound = [](const Opt<int64_t> &end) {
            return end.hasValue() ? std::to_string(end.value()) : std::string("?");
        };
        fault(
            site,
            {"range",
             "the step is 0 (from " + bound(start) + " to " + bound(stop) +
                 "); a range needs a step that moves"});
    }
}

/// The same record, where the step is written out and may be 0: a step of 0 names no walk, so it
/// is InvalidArgument at `site`, with the words the array form (`rt::range`, array.h) faults with
/// (values: "range", what is wrong). A range whose step is written has to say this even where the
/// program only holds the value and never walks it.
template <typename Record>
Record makeRange(Opt<int64_t> start, Opt<int64_t> stop, int64_t step, const Site &site) {
    requireMovingStep(start, stop, step, site);
    return makeRange<Record>(start, stop, step);
}

/// `s.field = value` (:op/set_field, src/kernel/builtin/operators/set_value.cpp): the record with
/// that field changed. The record the caller had is untouched -- it is a value, and the store is a
/// copy of it, as the runtime's plain form of the store is.
template <typename Record, typename Field, typename Value>
Record setField(Record record, Field Record::*field, Value &&value) {
    record.*field = std::forward<Value>(value);
    return record;
}

} // namespace camel::standalone