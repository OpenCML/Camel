// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The compile-time sequence reader: the rounds of a `static for` / `static loop` whose head
 * writes a sequence out (`a..b`, `range(a, b, step)`, an array literal or a constant array, and
 * the positions of a compile-time tuple). Both the graph builder's static expansion and the
 * compile-time evaluator read a sequence through this file, under the scope of the stage that
 * asks; the reader itself holds no graph, builder or evaluator.
 */

#pragma once

#include "camel/compile/gct.h"
#include "camel/compile/gir/types.h"
#include "camel/compile/literal.h"
#include "camel/core/type.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace camel::compile::const_eval {

using namespace camel::core::data;
using namespace camel::core::type;

/// The rounds a range names: `from, from + step, ...`, below `to` for a positive step and above
/// it for a negative one, `to` itself never a round. It is a lazy walk, not a materialized list:
/// a range with ten billion rounds costs a count, and each round is produced when a loop asks
/// for it. A step that would take the next value out of the integer values ends the walk at the
/// last value it holds; a step of zero names no round.
class RangeRounds {
  public:
    class Iterator {
      public:
        using iterator_category = std::input_iterator_tag;
        using value_type        = int64_t;
        using difference_type   = std::ptrdiff_t;
        using pointer           = const int64_t *;
        using reference         = int64_t;

        int64_t operator*() const { return value_; }
        Iterator &operator++();
        bool operator==(const Iterator &other) const { return remaining_ == other.remaining_; }
        bool operator!=(const Iterator &other) const { return !(*this == other); }

      private:
        friend class RangeRounds;
        Iterator(int64_t value, int64_t step, size_t remaining)
            : value_(value), step_(step), remaining_(remaining) {}
        int64_t value_    = 0;
        int64_t step_     = 0;
        size_t remaining_ = 0;
    };

    RangeRounds() = default;
    RangeRounds(int64_t from, int64_t to, int64_t step);

    Iterator begin() const;
    Iterator end() const;
    size_t size() const { return count_; }
    int64_t at(size_t index) const;

  private:
    int64_t from_ = 0;
    int64_t to_   = 0;
    int64_t step_ = 0;
    size_t count_ = 0;
};

/// A compile-time sequence the compiler can count out. Its rounds are values (an interval, a
/// `range`, an array literal or a constant array), or the elements of a compile-time tuple
/// (`for x in ts`, where `ts` is the tuple of values the expansion was given, a rest parameter
/// included): there each round binds the element `ts.[i]` itself, whose type is the type at that
/// position -- which is exactly what tells a `static loop` from an ordinary `loop` (the ordinary
/// one binds an element of one type every round). A range keeps no per-round value: its rounds
/// are produced by `valueAt` from `RangeRounds`.
struct StaticSequence {
    /// The type every round's value has, when the rounds are compile-time constants.
    Type *elementType = nullptr;
    /// Each round's value, a compile-time constant. Empty when the rounds are a range or the
    /// elements of a tuple value.
    std::vector<data_ptr_t> values;
    /// The rounds of a range, when this sequence is one; no per-round value is stored.
    std::optional<RangeRounds> range;
    /// Each round's element, for a compile-time tuple: the value at that position (`ts.[i]`), a
    /// node of the enclosing graph whose type is that position's type. Empty when the rounds are
    /// compile-time constants.
    std::vector<gir::node_handle_t> elements;
    bool byElements() const { return !elements.empty(); }
    bool byRange() const { return range.has_value(); }
    size_t rounds() const {
        if (byElements()) {
            return elements.size();
        }
        return range.has_value() ? range->size() : values.size();
    }
    /// The value of one round: boxed on the spot for a range, the stored value otherwise.
    data_ptr_t valueAt(size_t index) const;
};

/// The read-only view the sequence reader asks of the stage that reads a sequence. The graph
/// builder answers it with its bindings, static values and the graph's own nodes; the evaluator
/// answers it with the environment the body is being folded in. Nothing here builds a graph node.
class StaticSequenceScope {
  public:
    virtual ~StaticSequenceScope() = default;

    /// The exact value of an expression written of literals only, when the stage knows it.
    virtual std::optional<literal::Value> literalOf(const GCT::node_ptr_t &expr) = 0;
    /// The value a name is bound to at this point: a `let` or constas/member name the stage
    /// holds, not a `var` whose value can change before the loop runs.
    virtual std::optional<data_ptr_t> constantNamed(const std::string &name) = 0;
    /// The compile-time value of an arbitrary expression the stage can fold, else nothing.
    virtual std::optional<data_ptr_t> constantValueOf(const GCT::node_ptr_t &expr) = 0;
    /// The type with the stage's type variables and extents replaced.
    virtual Type *boundType(Type *type) = 0;
    /// The type the checker recorded for a node, with the stage's bindings applied.
    virtual Type *typeOfNode(const GCT::node_ptr_t &node) = 0;
    /// The compile-time tuple a rest name is bound to: its type and element nodes.
    virtual bool restTupleNamed(
        const std::string &name, Type *&tupleType, std::vector<gir::node_handle_t> &elements) = 0;
    /// A `range` written with step zero: the stage reports its diagnostic (the builder) or its
    /// refusal (the evaluator). The call does not return.
    virtual void onRangeStepZero(std::uint64_t where, const GCT::node_ptr_t &subject) = 0;
    /// A call in sequence position the reader did not settle: the builder hands it to the call
    /// path so an unknown spelling is answered there, once. The evaluator has no graph to build.
    virtual void onUnknownCall(const GCT::node_ptr_t &subject) = 0;
};

/// Whether `expr` is the `a..b` interval spelling in sequence position.
bool isIntervalExpr(const GCT::node_ptr_t &expr);

/// The sequence of `for i in <序列>`, or nothing when the compiler cannot work it out. The
/// operand is read, never built: a run-time expression leaves the number of rounds open, and
/// the caller reports that.
std::optional<StaticSequence>
staticLoopSequenceOf(const GCT::node_ptr_t &subject, StaticSequenceScope &scope);

/// The rounds a range names: `from, from + step, ...`, below `to` for a positive step and above
/// it for a negative one, `to` itself never a round. A step that would take the next value out
/// of the integer values ends the walk at the last value it holds. A step of zero names no
/// round; each reader refuses it before the walk, and no round is the answer. The walk is lazy:
/// no round is stored, and the caller asks for one round at a time.
RangeRounds rangeRoundValues(int64_t from, int64_t to, int64_t step);

} // namespace camel::compile::const_eval
