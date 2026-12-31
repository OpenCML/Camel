// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "const_eval_sequence.h"

#include "camel/core/data/base.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/primary.h"
#include "camel/core/operator_names.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/tree.h"
#include "typecheck/loop_types.h"

#include <limits>

namespace camel::compile::const_eval {

RangeRounds::RangeRounds(int64_t from, int64_t to, int64_t step)
    : from_(from), to_(to), step_(step) {
    if (step > 0 && from < to) {
        const uint64_t distance  = static_cast<uint64_t>(to) - static_cast<uint64_t>(from);
        const uint64_t magnitude = static_cast<uint64_t>(step);
        count_                   = static_cast<size_t>((distance - 1) / magnitude + 1);
    } else if (step < 0 && from > to) {
        const uint64_t distance  = static_cast<uint64_t>(from) - static_cast<uint64_t>(to);
        const uint64_t magnitude = static_cast<uint64_t>(-(step + 1)) + 1;
        count_                   = static_cast<size_t>((distance - 1) / magnitude + 1);
    }
}

RangeRounds::Iterator RangeRounds::begin() const { return Iterator(from_, step_, count_); }

RangeRounds::Iterator RangeRounds::end() const { return Iterator(0, 0, 0); }

int64_t RangeRounds::at(size_t index) const {
    if (index >= count_) {
        return to_;
    }
    const uint64_t offset = static_cast<uint64_t>(index);
    if (step_ > 0) {
        return static_cast<int64_t>(
            static_cast<uint64_t>(from_) + offset * static_cast<uint64_t>(step_));
    }
    const uint64_t magnitude = static_cast<uint64_t>(-(step_ + 1)) + 1;
    return static_cast<int64_t>(static_cast<uint64_t>(from_) - offset * magnitude);
}

RangeRounds::Iterator &RangeRounds::Iterator::operator++() {
    if (remaining_ == 0) {
        return *this;
    }
    if (remaining_ == 1) {
        remaining_ = 0;
        return *this;
    }
    if (step_ > 0) {
        if (value_ > std::numeric_limits<int64_t>::max() - step_) {
            remaining_ = 0;
            return *this;
        }
        value_ += step_;
    } else if (step_ < 0) {
        if (value_ < std::numeric_limits<int64_t>::min() - step_) {
            remaining_ = 0;
            return *this;
        }
        value_ += step_;
    }
    --remaining_;
    return *this;
}

RangeRounds rangeRoundValues(int64_t from, int64_t to, int64_t step) {
    return RangeRounds(from, to, step);
}

data_ptr_t StaticSequence::valueAt(size_t index) const {
    if (range.has_value()) {
        return tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(range->at(index)));
    }
    return index < values.size() ? values[index] : nullptr;
}

bool isIntervalExpr(const GCT::node_ptr_t &expr) {
    return expr != nullptr && expr->size() == 3 && expr->at(0)->type() == GCT::NodeKind::DREF &&
           expr->at(0)->name() == camel::core::kCompositionCall;
}

std::optional<StaticSequence>
staticLoopSequenceOf(const GCT::node_ptr_t &subject, StaticSequenceScope &scope) {
    // `for i in <序列>` (and the rule on which `in` forms count):
    // one rule, not a list of accepted spellings. The expression after `in` is a sequence the
    // compiler works out when it is built only from compile-time constants joined by operations
    // that are pure and cannot fail (design principles 3.4); then it is evaluated and unrolled.
    // Nothing here builds a node of the operand: a run-time value leaves the rounds open, and
    // the caller refuses it (`StaticLoopSequenceNotKnown`).
    if (subject == nullptr) {
        return std::nullopt;
    }
    // A sequence the compiler holds as one value: an array literal (`[1, 2, 3]`), or a name
    // bound to one (`let xs = [1, 2, 3]`; a `var` does not count, it can be assigned another
    // array before the loop). The rounds are its elements, so walking it costs no node.
    const auto ofArrayData = [](const data_ptr_t &data) -> std::optional<StaticSequence> {
        if (data == nullptr || data->type() == nullptr || data->type()->code() != TypeCode::Array) {
            return std::nullopt;
        }
        auto array = std::dynamic_pointer_cast<ArrayData>(data);
        if (array == nullptr || !array->resolved()) {
            return std::nullopt;
        }
        StaticSequence sequence;
        sequence.elementType = tt::as_ptr<ArrayType>(data->type())->elemType();
        // Each round is an ordinary value of the array's element type, exactly as the array
        // would give it: an element written with another of the types that enter it (an `int`
        // literal in an `f32[]`) takes the element type here, as it would in the array itself.
        for (const data_ptr_t &element : array->raw()) {
            data_ptr_t value = element;
            if (value != nullptr && sequence.elementType != nullptr &&
                !sequence.elementType->equals(value->type())) {
                if (data_ptr_t converted = value->convertTo(sequence.elementType)) {
                    value = converted;
                }
            }
            sequence.values.push_back(value);
        }
        return sequence;
    };
    const auto ofConstantArray =
        [&](const GCT::node_ptr_t &value) -> std::optional<StaticSequence> {
        if (value == nullptr) {
            return std::nullopt;
        }
        if (value->type() == GCT::NodeKind::DATA) {
            return ofArrayData(value->data());
        }
        if (value->type() == GCT::NodeKind::DREF) {
            return ofArrayData(scope.constantNamed(value->name()).value_or(nullptr));
        }
        return std::nullopt;
    };
    if (std::optional<StaticSequence> sequence = ofConstantArray(subject)) {
        return sequence;
    }
    // The integers of a sequence the compiler can count out: `int` ends and a step. Reading one
    // end reuses what the compiler already knows, without building anything of a run-time
    // expression: a literal (or an expression of literals only, `0..(2 + 3)`) is read from the
    // tree, a name is read from what it is bound to -- and only a binding that is not a `var`,
    // which may be assigned before the loop, counts -- and anything else is put to the
    // build-time evaluation the rest of the compiler folds with.
    const auto intOf = [](const data_ptr_t &data) -> std::optional<int64_t> {
        if (data == nullptr) {
            return std::nullopt;
        }
        if (auto number = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)) {
            return number->data();
        }
        if (auto number = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)) {
            return static_cast<int64_t>(number->data());
        }
        return std::nullopt;
    };
    const auto intBoundOf = [&](const GCT::node_ptr_t &expr) -> std::optional<int64_t> {
        if (expr == nullptr) {
            return std::nullopt;
        }
        const std::optional<literal::Value> written = scope.literalOf(expr);
        if (written.has_value()) {
            return written->asInt64();
        }
        if (expr->type() != GCT::NodeKind::DREF) {
            return intOf(scope.constantValueOf(expr).value_or(nullptr));
        }
        return intOf(scope.constantNamed(expr->name()).value_or(nullptr));
    };
    // The rounds `from, from + step, ...` up to but not including `to`: below `to` for a positive
    // step, above it for a negative one. `rangeRoundValues` is the one walk a range's rounds have
    // (the repetition an evaluated body writes reads it too); the sequence holds that walk, not
    // the rounds, so a range with ten billion rounds costs a count and each round is boxed when a
    // loop asks for it.
    const auto walkIntegers = [](int64_t from, int64_t to, int64_t step) {
        StaticSequence sequence;
        sequence.elementType = Type::Int();
        sequence.range       = rangeRoundValues(from, to, step);
        return sequence;
    };
    // The constant interval `a..b`: read exactly as the `..` operator reads it everywhere else
    // (the half-open `[a, b)`, so `0..5` gives 0, 1, 2, 3, 4), and the pair of two bounds only
    // in the sequence position of a loop (`isIntervalExpr`); in any other position `a..b` is the
    // `int[]` of `intervalValue`. An interval is two `int` ends and nothing else: `..` builds an
    // `int[]`, so there is no float or character interval to walk.
    if (isIntervalExpr(subject)) {
        const std::optional<int64_t> from = intBoundOf(subject->at(1));
        const std::optional<int64_t> to   = intBoundOf(subject->at(2));
        if (!from.has_value() || !to.has_value()) {
            return std::nullopt;
        }
        return walkIntegers(*from, *to, 1);
    }
    // A compile-time tuple: `for x in ts` walks its positions and binds the element at each one
    //  -- `ts.[i]`, a value whose type is the type of that position (the
    // round's name is the element's value, "`x` 的类型随位置变"; the type at a position is read
    // off it with `typeof x`, and `fields T` is the spelling that gives a name and a type). `ts`
    // is the tuple of values the expansion was given, a rest parameter (`..ts`) included. `indices
    // ts` walks the same positions and binds them as integers, which is what 6.8.4/6.8.5 of the
    // language reference describe.
    if (subject->type() == GCT::NodeKind::DREF) {
        Type *tupleType = nullptr;
        std::vector<gir::node_handle_t> elements;
        if (scope.restTupleNamed(subject->name(), tupleType, elements)) {
            tupleType = scope.boundType(tupleType);
            // A compile-time tuple is one that has positions to walk; asking the no-answer form is
            // that question, and the empty value means "not a sequence" rather than a sequence of
            // no rounds.
            const auto members = tupleType != nullptr && tupleType->code() == TypeCode::Tuple &&
                                         camel::core::type::tree::isInternal(tupleType)
                                     ? camel::core::type::tree::arity(tupleType)
                                     : std::nullopt;
            if (members) {
                StaticSequence sequence;
                for (size_t i = 0; i < *members && i < elements.size(); ++i) {
                    sequence.elements.push_back(elements[i]);
                }
                return sequence;
            }
        }
    }
    // A call that returns a `Range` with constant arguments: the same integers the interval
    // gives, on the step the program wrote -- the same path as `a..b`, read by the same reader
    // and counted by the same walk, because a `Range` is what the interval lowers to
    // (`intervalValue`) and the array it builds elsewhere is what these rounds are the elements
    // of. The call is recognized by the type it returns, not by the spelling of its callee: a
    // renamed import of the prelude's `range` still returns a `Range`, and a program's own
    // `range` returning an array is a sequence of its elements. The step has to be written -- a
    // step of one is `a..b`, one thing one spelling -- so a two-argument call is not read here at
    // all: it is left to the call path, which reports the ordinary no-match against the group's
    // one signature (three parameters), as it does for any other call the set has no overload
    // for. A step of zero, which names no sequence at all, is `RangeStepZero` here as it is
    // there (design principles 6.2).
    if (subject->type() == GCT::NodeKind::LINK && subject->size() == 4) {
        Type *operandType = scope.typeOfNode(subject);
        if (operandType != nullptr && typecheck::loop_types::isRangeType(operandType)) {
            const GCT::node_ptr_t &stepNode   = subject->at(subject->size() - 1);
            const std::optional<int64_t> step = intBoundOf(stepNode);
            if (step.has_value() && *step == 0) {
                const auto where = stepNode->origin() != 0 ? stepNode->origin() : subject->origin();
                scope.onRangeStepZero(where, subject);
                return std::nullopt;
            }
            const std::optional<int64_t> start = intBoundOf(subject->at(1));
            const std::optional<int64_t> end   = intBoundOf(subject->at(2));
            if (start.has_value() && end.has_value() && step.has_value()) {
                return walkIntegers(*start, *end, *step);
            }
        }
    }
    // The one rule's general case: an expression the build-time evaluation already holds as an
    // array of constants (`compileTimeExpression`, the folding every other constant expression of
    // the program goes through). A name is not offered to it here: what a `let` or a `var` is
    // bound to was read above, and a `var` may hold another array by the time the loop runs. A
    // refusal is a sequence the compiler does not know, and the caller says so by name.
    if (subject->type() != GCT::NodeKind::DREF) {
        if (std::optional<StaticSequence> sequence =
                ofArrayData(scope.constantValueOf(subject).value_or(nullptr))) {
            return sequence;
        }
    }
    // The read found no sequence, so the caller is about to report one it cannot work out. A call
    // in sequence position is handed to the call path before that: a spelling the overload set
    // refuses is answered there the way it is answered anywhere else, one fault one answer. The
    // read above built nothing, so the call path builds this subject once, here; every other
    // unknown sequence still leaves the caller its own diagnostic.
    if (subject->type() == GCT::NodeKind::LINK) {
        scope.onUnknownCall(subject);
    }
    return std::nullopt;
}


} // namespace camel::compile::const_eval