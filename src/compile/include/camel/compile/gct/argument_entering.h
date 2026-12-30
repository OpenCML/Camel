// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * How an argument enters the position a parameter states, and how a literal operand takes the
 * type of the other operand beside it. Both are pure type decisions of the graph builder: it
 * reads the type it will convert to, and the type-checking stage records the same decision before
 * any graph exists. Keeping the branch order and the type rules here makes the two readings one,
 * without either of them building a value or reporting a diagnostic.
 */

#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/compile/literal.h"
#include "camel/core/type/resolver.h"

namespace camel::core::type {
class Type;
} // namespace camel::core::type

namespace camel::compile::gct {

/// The places an argument can enter that need more than the written type: a literal's value, a
/// composite literal that fits the position, a range that enters the array its library declares,
/// and an array in a stream position. Each is asked at the point the builder asks it, so a
/// position's branch order is the same for the graph and the checking stage.
struct EnteringEvidence {
    /// The exact value a literal argument was written as or folded to. Asked only after the
    /// exact and implicit entrances have declined, as the builder asks it; nullopt for every
    /// other argument.
    std::function<std::optional<literal::Value>()> literalValue;
    /// Whether a composite literal argument enters the position's own type. The caller keeps the
    /// graph-node reading; this helper only places its answer in the branch order.
    std::function<bool(camel::core::type::Type *param, camel::core::type::Type *entered)>
        compositeEnters;
    /// Whether the value enters the array a range position asks for.
    std::function<bool(camel::core::type::Type *param, camel::core::type::Type *entered)>
        rangeEnters;
    /// The array type the range enters as; asked only when `rangeEnters` answered true.
    std::function<camel::core::type::Type *()> rangeArrayType;
    /// Whether a composite literal enters the element type a stream position asks for; asked only
    /// when the argument is an array literal whose element type the position does not yet take.
    std::function<bool(camel::core::type::Type *element)> streamElementEnters;
};

/// The type the argument at a position enters as: `actual` when it stays as written, the
/// parameter's type for the entrances that give it that type, or the type the position asks the
/// value to become. `isVar` is the parameter's variable form, `with` the argument's list, and
/// `streamsEnter` the stream pass that only a call's array argument takes.
camel::core::type::Type *enteringArgumentType(
    camel::core::type::Type *param, camel::core::type::Type *actual, bool isVar, bool with,
    bool streamsEnter, const EnteringEvidence &evidence);

/// The compile-time facts of an argument whose type entered its parameter, read in the type it
/// entered: `written` is the argument's static as its own type states it (`writtenType`), and the
/// result is the same argument at `enteredType`. A value that enters a `T?` / `T!` position is
/// tagged as the form's own word (`makeSome` / `makeOk`) around its payload; a value that enters
/// another numeric type keeps its value in that type's word; an argument that enters a type with
/// no word for the value it has stays without one. Written once so the checking stage and the
/// graph builder read one constant at an entered position.
camel::core::type::StaticArg enteredStaticArg(
    const camel::core::type::StaticArg &written, camel::core::type::Type *writtenType,
    camel::core::type::Type *enteredType);

/// The type a candidate reads a headed block argument against: the block's own value states the
/// type its position writes, so the argument is read as its parameter's type rather than entered.
camel::core::type::Type *declaredArgumentType(
    camel::core::type::Type *param, camel::core::type::Type *actual, const Node *argument);

/// One operand of an operator as the literal-adaptation step sees it: its type and, for a literal
/// (a written value or one folded from literals), its exact value.
struct LiteralOperand {
    camel::core::type::Type *type = nullptr;
    std::optional<literal::Value> value;
};

/// What literal adaptation does to the operands: the types after every literal that can take
/// another operand's type has done so, and the first operand the builder would refuse (if any).
struct LiteralOperandAdaptation {
    std::vector<camel::core::type::Type *> types;
    std::optional<std::size_t> rejected;
    /// The type the refused operand was to take; the builder's report names it.
    camel::core::type::Type *rejectedType = nullptr;
};

/// A literal operand takes the type of the other operand (`x * 2` with `x: f32`). An operand of
/// an array or tensor gives its element type, and a value that kind cannot hold is refused there
/// unless this is a named operator call retried after its first resolution failed. The caller
/// keeps applying the result to its arguments and reporting the refusal.
LiteralOperandAdaptation
adaptLiteralOperandTypes(const std::vector<LiteralOperand> &operands, bool anyOperatorCall);

} // namespace camel::compile::gct