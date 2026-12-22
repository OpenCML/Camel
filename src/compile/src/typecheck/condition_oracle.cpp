// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "condition_oracle.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/data/base.h"
#include "camel/core/data/primary.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace camel::compile::typecheck {

namespace {

using camel::core::data::data_ptr_t;
using camel::core::data::PrimaryData;
using camel::core::data::StringData;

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

/// A compile-time value this reading understands. Only scalar literals and the values a call
/// fixed through `constas` are here; a folded or `static` value is never evaluated.
struct Literal {
    enum class Kind : std::uint8_t { None, Bool, Int, String };
    Kind kind            = Kind::None;
    bool boolean         = false;
    std::int64_t integer = 0;
    std::string text;
};

std::optional<Literal> literalOfData(const data_ptr_t &data) {
    if (data == nullptr) {
        return std::nullopt;
    }
    if (const auto boolean = std::dynamic_pointer_cast<PrimaryData<bool>>(data);
        boolean != nullptr) {
        Literal value;
        value.kind    = Literal::Kind::Bool;
        value.boolean = boolean->data();
        return value;
    }
    if (const auto integer = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data);
        integer != nullptr) {
        Literal value;
        value.kind    = Literal::Kind::Int;
        value.integer = integer->data();
        return value;
    }
    if (const auto integer = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data);
        integer != nullptr) {
        Literal value;
        value.kind    = Literal::Kind::Int;
        value.integer = integer->data();
        return value;
    }
    if (const auto string = std::dynamic_pointer_cast<StringData>(data); string != nullptr) {
        Literal value;
        value.kind = Literal::Kind::String;
        value.text = string->data();
        return value;
    }
    return std::nullopt;
}

std::optional<Literal> literalOfData(const gct::Node *node) {
    return node == nullptr ? std::nullopt : literalOfData(node->data());
}

const ConstValue *knownValue(const ConstantBindings &known, const std::string &written) {
    const std::string plain = plainName(written);
    for (const auto &entry : known.values) {
        if (entry.first == written || entry.first == plain) {
            return &entry.second;
        }
    }
    return nullptr;
}

/// A literal, a name a call fixed through `constas`, or a wrapper around one of those. A `NREF`
/// or `DREF` that is no known value falls through to nothing; no name is looked up otherwise.
std::optional<Literal> literalValue(const gct::Node *node, const ConstantBindings *known) {
    if (node == nullptr) {
        return std::nullopt;
    }
    switch (node->type()) {
    case gct::NodeKind::DATA:
        return literalOfData(node);
    case gct::NodeKind::EXEC:
        return node->size() == 1 ? literalValue(node->at(0), known) : std::nullopt;
    case gct::NodeKind::CAST:
        return node->size() == 1 ? literalValue(node->at(0), known) : std::nullopt;
    case gct::NodeKind::NREF:
    case gct::NodeKind::DREF: {
        if (known != nullptr && !node->name().empty()) {
            if (const ConstValue *value = knownValue(*known, node->name());
                value != nullptr && value->known) {
                if (value->value != nullptr) {
                    return literalOfData(value->value);
                }
                return literalValue(value->data, nullptr);
            }
        }
        if (node->type() == gct::NodeKind::NREF && node->size() == 1) {
            return literalValue(node->at(0), known);
        }
        return std::nullopt;
    }
    default:
        return std::nullopt;
    }
}

OracleAnswer answerOf(bool holds) { return holds ? OracleAnswer::Holds : OracleAnswer::Fails; }

OracleAnswer boolAnswer(
    const gct::Node *node, const ConstantBindings *known, OperatorIdentityLookup identityLookup,
    void *identityContext);

/// The logical connectives: a left side already deciding the branch wins even when the right side
/// is Unknown (`false && x` is false, `true || x` is true); otherwise both sides must be known.
OracleAnswer branchAnswer(
    const gct::Node *node, const ConstantBindings *known, bool conjunction,
    OperatorIdentityLookup identityLookup, void *identityContext) {
    const gct::Node *test   = node->size() > 0 ? node->at(0) : nullptr;
    const OracleAnswer left = boolAnswer(test, known, identityLookup, identityContext);
    if (left == OracleAnswer::Unknown) {
        return OracleAnswer::Unknown;
    }
    if (conjunction ? left == OracleAnswer::Fails : left == OracleAnswer::Holds) {
        return left;
    }
    const gct::CaseType wanted = conjunction ? gct::CaseType::True : gct::CaseType::Else;
    for (size_t i = 1; i < node->size(); ++i) {
        const gct::node_ptr_t &arm = node->at(i);
        if (arm != nullptr && arm->type() == gct::NodeKind::CASE && arm->size() == 1 &&
            arm->caseType() == wanted) {
            return boolAnswer(soleValue(arm->at(0)), known, identityLookup, identityContext);
        }
    }
    return OracleAnswer::Unknown;
}

/// The literal reading of a condition: scalar literals, `constas` values already fixed, and the
/// logical connectives a resolved built-in operator identity names. A predicate call, a type
/// assertion, a comparison, a folded call or a `static` value is Unknown.
OracleAnswer boolAnswer(
    const gct::Node *node, const ConstantBindings *known, OperatorIdentityLookup identityLookup,
    void *identityContext) {
    if (node == nullptr) {
        return OracleAnswer::Unknown;
    }
    switch (node->type()) {
    case gct::NodeKind::DATA: {
        const std::optional<Literal> value = literalValue(node, known);
        if (value.has_value() && value->kind == Literal::Kind::Bool) {
            return answerOf(value->boolean);
        }
        return OracleAnswer::Unknown;
    }
    case gct::NodeKind::EXEC:
        return node->size() == 1 ? boolAnswer(node->at(0), known, identityLookup, identityContext)
                                 : OracleAnswer::Unknown;
    case gct::NodeKind::NREF:
        // A name wrapping the one expression it stands for, or a `constas` value the condition
        // already fixed.
        if (const std::optional<Literal> value = literalValue(node, known);
            value.has_value() && value->kind == Literal::Kind::Bool) {
            return answerOf(value->boolean);
        }
        return node->size() == 1 ? boolAnswer(node->at(0), known, identityLookup, identityContext)
                                 : OracleAnswer::Unknown;
    case gct::NodeKind::DREF: {
        const std::optional<Literal> value = literalValue(node, known);
        if (value.has_value() && value->kind == Literal::Kind::Bool) {
            return answerOf(value->boolean);
        }
        return OracleAnswer::Unknown;
    }
    case gct::NodeKind::CAST:
        return node->size() == 1 ? boolAnswer(node->at(0), known, identityLookup, identityContext)
                                 : OracleAnswer::Unknown;
    case gct::NodeKind::PICK: {
        const gct::BranchKind kind = node->branchKind();
        if (kind == gct::BranchKind::LogicalAnd || kind == gct::BranchKind::LogicalOr) {
            return branchAnswer(
                node,
                known,
                kind == gct::BranchKind::LogicalAnd,
                identityLookup,
                identityContext);
        }
        if (kind == gct::BranchKind::Cond) {
            const OracleAnswer verdict =
                node->size() > 0 ? boolAnswer(node->at(0), known, identityLookup, identityContext)
                                 : OracleAnswer::Unknown;
            if (verdict == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            const gct::CaseType wanted =
                verdict == OracleAnswer::Holds ? gct::CaseType::True : gct::CaseType::Else;
            for (size_t i = 1; i < node->size(); ++i) {
                const gct::node_ptr_t &arm = node->at(i);
                if (arm != nullptr && arm->type() == gct::NodeKind::CASE && arm->size() == 1 &&
                    arm->caseType() == wanted) {
                    return boolAnswer(
                        soleValue(arm->at(0)),
                        known,
                        identityLookup,
                        identityContext);
                }
            }
            return OracleAnswer::Unknown;
        }
        return OracleAnswer::Unknown;
    }
    case gct::NodeKind::LINK: {
        // The condition's operator is answered by the identity overload resolution selected, never
        // by the name the node was written with. The built-in logical rules are the type layer's
        // interned URIs; a program overload or an unknown selection answers nothing.
        const auto *identity =
            identityLookup != nullptr ? identityLookup(identityContext, node) : nullptr;
        if (identity == nullptr || !identity->native || identity->negated) {
            return OracleAnswer::Unknown;
        }
        if (identity->uri == camel::core::uri::Not && node->size() == 2) {
            const OracleAnswer inner =
                boolAnswer(soleValue(node->at(1)), known, identityLookup, identityContext);
            if (inner == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            return inner == OracleAnswer::Holds ? OracleAnswer::Fails : OracleAnswer::Holds;
        }
        if ((identity->uri == camel::core::uri::And || identity->uri == camel::core::uri::Or) &&
            node->size() == 3) {
            const OracleAnswer left =
                boolAnswer(soleValue(node->at(1)), known, identityLookup, identityContext);
            const OracleAnswer right =
                boolAnswer(soleValue(node->at(2)), known, identityLookup, identityContext);
            if (left == OracleAnswer::Unknown || right == OracleAnswer::Unknown) {
                return OracleAnswer::Unknown;
            }
            const bool holds = identity->uri == camel::core::uri::And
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
    const gct::Node *condition, const Candidate *candidate, const ConstantBindings *known,
    OperatorIdentityLookup identityLookup, void *identityContext) {
    (void)candidate;
    return boolAnswer(condition, known, identityLookup, identityContext);
}

bool literalConstant(const gct::Node *node, ConstValue &value) {
    if (node == nullptr || node->type() != gct::NodeKind::DATA || node->data() == nullptr) {
        value = ConstValue{};
        return false;
    }
    value.known = true;
    value.data  = node;
    value.value = node->data();
    return true;
}

} // namespace camel::compile::typecheck