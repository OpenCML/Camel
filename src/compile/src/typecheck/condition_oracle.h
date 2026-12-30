// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The condition oracle: what a `when` condition or a `match type` guard decides at compile time
 * without building a graph, and what it leaves undecided.
 *
 * S2 answers conditions over known constants -- a bool/int/string literal, a `constas` value a
 * call fixed, the logical connectives a resolved operator identity names, and a literal branch.
 * A predicate call, a generic instantiation, a comparison, an operator condition without a
 * resolved identity, a condition that needs a folded call or a `static` value is Unknown; this
 * stage does not run a second evaluator. The graph builder's own reading is the one that decides
 * diagnostics for everything else.
 *
 * An operator condition reads the identity overload resolution selected (`ResolvedOperator`), not
 * the operator's written name. The built-in logical operators are named by the rule URI the type
 * layer interns; a program operator or an operator with no recorded identity is Unknown.
 *
 * The interface was declared first with no caller; the ordinary call and predicate path now asks
 * it. The type-layer questions belong to the type oracle, whose caller is wired separately.
 */

#pragma once

#include "candidate_source.h"

namespace camel::compile::typecheck {

enum class OracleAnswer : std::uint8_t { Unknown, Holds, Fails };

/// The identity resolution recorded for a condition's operator node, or null when the condition
/// has no selected operator (the reading then leaves the condition Unknown).
using OperatorIdentityLookup = const gct::TypedTree::ResolvedOperator *(*)(void *context,
                                                                           const gct::Node *node);

class ConditionOracle {
  public:
    virtual ~ConditionOracle() = default;

    /// Whether `condition` is a compile-time `true` / `false`, or Unknown when this stage cannot
    /// decide it. The node is the condition a declaration wrote (not the FUNC's child).
    /// `candidate` is the declaration whose condition this is (it names the `constas` parameters
    /// and the type parameters the condition may read), and `known` carries the literal values and
    /// type bindings a call has already fixed. The literal reading reads the known values; type
    /// bindings are for the type-layer reading, which this interface leaves for a later stage.
    virtual OracleAnswer condition(
        const gct::Node *condition, const Candidate *candidate = nullptr,
        const ConstantBindings *known = nullptr) = 0;

    /// The declaration error the last `condition` call found in a `when` condition, when it is
    /// one the builder must report rather than decide (a non-bool value, an ordinary name, a
    /// runtime value, ...). False when the last call had no such problem.
    virtual bool takeConditionProblem(gct::TypedTree::ResolutionRecord::ConditionProblem &problem) {
        (void)problem;
        return false;
    }
};

/// The S2 reading: known scalar constants and the logical connectives a resolved built-in
/// operator identity names. Everything else is Unknown; no graph builder is asked.
OracleAnswer literalCondition(
    const gct::Node *condition, const Candidate *candidate = nullptr,
    const ConstantBindings *known = nullptr, OperatorIdentityLookup identityLookup = nullptr,
    void *identityContext = nullptr);

class LiteralConditionOracle final : public ConditionOracle {
  public:
    LiteralConditionOracle() = default;
    LiteralConditionOracle(OperatorIdentityLookup identityLookup, void *identityContext)
        : identityLookup_(identityLookup), identityContext_(identityContext) {}

    OracleAnswer condition(
        const gct::Node *condition, const Candidate *candidate = nullptr,
        const ConstantBindings *known = nullptr) override {
        return literalCondition(condition, candidate, known, identityLookup_, identityContext_);
    }

  private:
    OperatorIdentityLookup identityLookup_ = nullptr;
    void *identityContext_                 = nullptr;
};

/// Whether `node` is a DATA literal this stage can read as a constant. Only a DATA node is known.
bool literalConstant(const gct::Node *node, ConstValue &value);

} // namespace camel::compile::typecheck