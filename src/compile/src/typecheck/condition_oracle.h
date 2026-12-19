// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The condition oracle: what a `when` condition or a `match type` guard decides at compile time
 * without building a graph, and what it leaves undecided.
 *
 * S2 answers literal constant conditions only -- a bool literal, the logical connectives of such
 * conditions and a literal branch. A predicate call, a generic instantiation, a condition that
 * needs a folded call or a `static` value is Unknown; this stage does not run a second evaluator.
 * The graph builder's own reading is the one that decides diagnostics for everything else.
 */

#pragma once

#include "candidate_source.h"

namespace camel::compile::typecheck {

enum class OracleAnswer : std::uint8_t { Unknown, Holds, Fails };

class ConditionOracle {
  public:
    virtual ~ConditionOracle() = default;

    /// Whether `condition` is a compile-time `true` / `false`, or Unknown when this stage cannot
    /// decide it. The node is the condition a declaration wrote (not the FUNC's child).
    /// `candidate` is the declaration whose condition this is (it names the `constas` parameters
    /// and the type parameters the condition may read), and `known` carries the literal values and
    /// type bindings a call has already fixed. S2's literal-only reading ignores both; the binding
    /// stages fill them without changing this interface.
    virtual OracleAnswer condition(
        const gct::Node *condition, const Candidate *candidate = nullptr,
        const ConstantBindings *known = nullptr) = 0;
};

/// The S2 reading: literal constants and the logical connectives over them. Everything else is
/// Unknown; no graph builder is asked.
OracleAnswer literalCondition(
    const gct::Node *condition, const Candidate *candidate = nullptr,
    const ConstantBindings *known = nullptr);

class LiteralConditionOracle final : public ConditionOracle {
  public:
    OracleAnswer condition(
        const gct::Node *condition, const Candidate *candidate = nullptr,
        const ConstantBindings *known = nullptr) override {
        return literalCondition(condition, candidate, known);
    }
};

/// Whether `node` is a DATA literal this stage can read as a constant. Only a DATA node is known.
bool literalConstant(const gct::Node *node, ConstValue &value);

} // namespace camel::compile::typecheck