// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "condition_oracle.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/data/base.h"
#include "camel/core/data/primary.h"
#include "camel/core/operator_names.h"

#include <string>
#include <string_view>

namespace camel::compile::typecheck {

namespace {

using camel::core::data::data_ptr_t;
using camel::core::data::PrimaryData;

/// The operator's plain name (`$builtin::not` and `not` are the same built-in operator).
std::string plainName(const std::string &written) {
    std::string_view name = written;
    if (name.starts_with(camel::core::kBuiltinPrefix)) {
        name.remove_prefix(camel::core::kBuiltinPrefix.size());
    }
    return std::string(name);
}

/// The condition's arms are `EXEC` blocks; a compile-time expression has exactly one value.
const gct::Node *soleValue(const gct::Node *node) {
    if (node != nullptr && node->type() == gct::NodeKind::EXEC) {
        return node->size() == 1 ? node->at(0) : nullptr;
    }
    return node;
}

bool boolOf(const gct::Node *node, bool &value) {
    if (node == nullptr || node->data() == nullptr) {
        return false;
    }
    const auto primary = std::dynamic_pointer_cast<PrimaryData<bool>>(node->data());
    if (primary == nullptr) {
        return false;
    }
    value = primary->data();
    return true;
}

OracleAnswer answerOf(bool holds) { return holds ? OracleAnswer::Holds : OracleAnswer::Fails; }

/// The literal reading of a condition: a bool data node, the logical connectives over literal
/// conditions, and a literal branch whose taken arm is one. Nothing else is decided here.
OracleAnswer literalAnswer(const gct::Node *node) {
    if (node == nullptr) {
        return OracleAnswer::Unknown;
    }
    switch (node->type()) {
    case gct::NodeKind::DATA: {
        bool value = false;
        return boolOf(node, value) ? answerOf(value) : OracleAnswer::Unknown;
    }
    case gct::NodeKind::EXEC:
        return node->size() == 1 ? literalAnswer(node->at(0)) : OracleAnswer::Unknown;
    case gct::NodeKind::NREF:
        // A name wrapping the one expression it stands for (`when x` with `x` a literal binding is
        // a folded value, not a literal condition; only the wrapper of one expression is read).
        return node->size() == 1 ? literalAnswer(node->at(0)) : OracleAnswer::Unknown;
    case gct::NodeKind::CAST:
        return node->size() == 1 ? literalAnswer(node->at(0)) : OracleAnswer::Unknown;
    case gct::NodeKind::PICK: {
        const gct::BranchKind kind = node->branchKind();
        const gct::Node *test      = node->size() > 0 ? node->at(0) : nullptr;
        if (kind == gct::BranchKind::LogicalAnd || kind == gct::BranchKind::LogicalOr) {
            const OracleAnswer left = literalAnswer(test);
            if (left == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            const bool decides = kind == gct::BranchKind::LogicalOr ? left == OracleAnswer::Holds
                                                                    : left == OracleAnswer::Fails;
            if (decides) {
                return left;
            }
            const gct::CaseType wanted =
                kind == gct::BranchKind::LogicalAnd ? gct::CaseType::True : gct::CaseType::Else;
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &arm = node->at(i);
                if (arm != nullptr && arm->type() == gct::NodeKind::CASE && arm->size() == 1 &&
                    arm->caseType() == wanted) {
                    return literalAnswer(soleValue(arm->at(0)));
                }
            }
            return OracleAnswer::Unknown;
        }
        if (kind == gct::BranchKind::Cond) {
            const OracleAnswer verdict = literalAnswer(test);
            if (verdict == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            const gct::CaseType wanted =
                verdict == OracleAnswer::Holds ? gct::CaseType::True : gct::CaseType::Else;
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &arm = node->at(i);
                if (arm != nullptr && arm->type() == gct::NodeKind::CASE && arm->size() == 1 &&
                    arm->caseType() == wanted) {
                    return literalAnswer(soleValue(arm->at(0)));
                }
            }
            return OracleAnswer::Unknown;
        }
        return OracleAnswer::Unknown;
    }
    case gct::NodeKind::LINK: {
        const gct::node_ptr_t &callee = node->size() > 0 ? node->at(0) : nullptr;
        if (callee == nullptr || callee->type() != gct::NodeKind::DREF) {
            return OracleAnswer::Unknown;
        }
        const std::string op = plainName(callee->name());
        if (op == "__not__" && node->size() == 2) {
            const OracleAnswer inner = literalAnswer(soleValue(node->at(1)));
            if (inner == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            return inner == OracleAnswer::Holds ? OracleAnswer::Fails : OracleAnswer::Holds;
        }
        if ((op == "__and__" || op == "__or__") && node->size() == 3) {
            const OracleAnswer left  = literalAnswer(soleValue(node->at(1)));
            const OracleAnswer right = literalAnswer(soleValue(node->at(2)));
            if (left == OracleAnswer::Unknown || right == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            const bool holds = op == "__and__"
                                   ? left == OracleAnswer::Holds && right == OracleAnswer::Holds
                                   : left == OracleAnswer::Holds || right == OracleAnswer::Holds;
            return answerOf(holds);
        }
        return OracleAnswer::Unknown;
    }
    default:
        return OracleAnswer::Unknown;
    }
}

} // namespace

OracleAnswer literalCondition(
    const gct::Node *condition, const Candidate *candidate, const ConstantBindings *known) {
    (void)candidate;
    (void)known;
    return literalAnswer(condition);
}

bool literalConstant(const gct::Node *node, ConstValue &value) {
    if (node == nullptr || node->type() != gct::NodeKind::DATA || node->data() == nullptr) {
        value = ConstValue{};
        return false;
    }
    value.known = true;
    value.data  = node;
    return true;
}

} // namespace camel::compile::typecheck