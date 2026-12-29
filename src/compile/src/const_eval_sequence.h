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

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace camel::compile::const_eval {

using namespace camel::core::data;
using namespace camel::core::type;

/// A compile-time sequence the compiler can count out. Its rounds are values (an interval, a
/// `range`, an array literal or a constant array), or the elements of a compile-time tuple
/// (`for x in ts`, where `ts` is the tuple of values the expansion was given, a rest parameter
/// included): there each round binds the element `ts.[i]` itself, whose type is the type at that
/// position -- which is exactly what tells a `static loop` from an ordinary `loop` (the ordinary
/// one binds an element of one type every round).
struct StaticSequence {
    /// The type every round's value has, when the rounds are compile-time constants.
    Type *elementType = nullptr;
    /// Each round's value, a compile-time constant. Empty when the rounds are elements of a
    /// tuple value.
    std::vector<data_ptr_t> values;
    /// Each round's element, for a compile-time tuple: the value at that position (`ts.[i]`), a
    /// node of the enclosing graph whose type is that position's type. Empty when the rounds are
    /// compile-time constants.
    std::vector<gir::node_handle_t> elements;
    bool byElements() const { return !elements.empty(); }
    size_t rounds() const { return byElements() ? elements.size() : values.size(); }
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

/// The same sequence where every round is an `int` value: what the compile-time evaluator
/// reads, which has no room for a type or for another element type.
std::optional<std::vector<int64_t>>
staticLoopIntSequenceOf(const GCT::node_ptr_t &subject, StaticSequenceScope &scope);

/// The rounds a range names: `from, from + step, ...`, below `to` for a positive step and above
/// it for a negative one, `to` itself never a round. A step that would take the next value out
/// of the integer values ends the walk at the last value it holds. A step of zero names no
/// round; each reader refuses it before the walk, and no round is the answer.
std::vector<int64_t> rangeRoundValues(int64_t from, int64_t to, int64_t step);

} // namespace camel::compile::const_eval
