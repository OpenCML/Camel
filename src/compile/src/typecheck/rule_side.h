// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The checker's readings of a rule's sides at the declaration: the expression a side function
 * hands on and the block tail it ends in, the closure an action rule's block builds and the
 * payload under the one tag it answers with, the side functions a module's makers refer to and
 * the maker calls that carry them, the action marker and the rule name a maker is written with,
 * which maker implementations this stage checks at the declaration, and the resource clause a
 * side answers for itself. They hold no checker state; the tree, the records and the opened
 * module are passed in.
 */

#pragma once

#include "body_reader.h"
#include "checker_helpers.h"

#include "camel/compile/gct/node.h"
#include "camel/compile/gct/tree.h"
#include "camel/core/data/primary.h"
#include "camel/core/operator_names.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::FunctionType;
using camel::core::type::Type;

/// The expression a side function hands on: its body, or the tail value of a block, with the
/// single-child layers above it stepped through and a `let` name followed to what it bound. This
/// is the left side's own expression, as `leftHeadOf` (parse/ast/rule_head.cpp) reads it.
inline const gct::Node *sideResultExpression(const gct::Node *function) {
    if (function == nullptr || function->size() < 2 || function->at(1) == nullptr) {
        return nullptr;
    }
    const gct::Node *value = function->at(1);
    if (value->type() == gct::NodeKind::EXEC) {
        const gct::Node *tail = checker_helpers::blockTailStatement(value);
        if (tail != nullptr && tail->type() == gct::NodeKind::DREF) {
            const std::string &bound = tail->name();
            for (std::size_t i = value->size(); i > 0; --i) {
                const gct::Node *statement = value->at(i - 1);
                if (statement != nullptr && statement->type() == gct::NodeKind::NREF &&
                    statement->name() == bound && statement->size() > 0) {
                    tail = statement->at(0);
                    break;
                }
            }
        }
        value = tail;
    }
    while (value != nullptr && value->size() == 1) {
        value = value->at(0);
    }
    return value;
}

/// The closure an action rule's block builds: the right side's body is the block the rule's
/// `edit` holds (a side written as a block is a `sync` block, parse/ast/builder_rule.cpp#side), so
/// its tail value is the call of the closure the action block builds. Null when the right side
/// answers no such call.
inline const gct::Node *actionRuleClosure(const gct::Node *right) {
    const gct::Node *value = right != nullptr && right->size() > 1 ? right->at(1) : nullptr;
    if (value != nullptr && value->type() == gct::NodeKind::EXEC) {
        value = checker_helpers::blockTailStatement(value);
    }
    if (value != nullptr && value->type() == gct::NodeKind::LINK && value->size() > 0 &&
        value->at(0) != nullptr && value->at(0)->type() == gct::NodeKind::FUNC) {
        return value->at(0);
    }
    return nullptr;
}

/// The value under one tag an action rule's answer may carry: `Node?`, where a null answer is no
/// writing, and `Node!`, where an error answer fails. What is left under that one tag must be the
/// node handle itself; an answer with no tag is the handle already.
inline Type *actionAnswerPayload(Type *answer) {
    if (auto *nullable = camel::core::type::asNullable(answer); nullable != nullptr) {
        return nullable->payloadType();
    }
    if (auto *fallible = camel::core::type::asFallible(answer); fallible != nullptr) {
        return fallible->payloadType();
    }
    return answer;
}

/// The side functions a module's rule makers refer to, by the name a maker writes (their last
/// segment): the top-level FUNC nodes the parser marks as a rule side. A second side of one name
/// is not kept.
inline std::unordered_map<std::string, const gct::Node *> ruleSideFunctions(const gct::Node *root) {
    std::unordered_map<std::string, const gct::Node *> sides;
    if (root == nullptr) {
        return sides;
    }
    for (std::size_t i = 0; i < root->size(); ++i) {
        const gct::Node *child = root->at(i);
        if (child != nullptr && child->type() == gct::NodeKind::FUNC &&
            child->ruleSide() != gct::RuleSide::None) {
            sides.emplace(checker_helpers::lastSegmentOf(child->name()), child);
        }
    }
    return sides;
}

/// A maker call: the node, its left and right side functions, and the argument position of the
/// right side (the condition and the action marker are written after it).
struct RuleMaker {
    const gct::Node *node;
    const gct::Node *left;
    const gct::Node *right;
    std::size_t rightAt;
};

/// The maker calls a module writes: every node carrying both a left and a right side argument, in
/// tree order. A side argument is a name (DREF or NREF) whose last segment names one of `sides`.
inline std::vector<RuleMaker>
ruleMakers(const gct::Node *root, const std::unordered_map<std::string, const gct::Node *> &sides) {
    std::vector<RuleMaker> makers;
    if (root == nullptr) {
        return makers;
    }
    const auto sideOf = [&sides](const gct::Node *argument) -> const gct::Node * {
        if (argument == nullptr ||
            (argument->type() != gct::NodeKind::DREF && argument->type() != gct::NodeKind::NREF)) {
            return nullptr;
        }
        const auto found = sides.find(checker_helpers::lastSegmentOf(argument->name()));
        return found == sides.end() ? nullptr : found->second;
    };
    std::unordered_set<const gct::Node *> seen;
    const auto scan = [&](auto &&self, const gct::Node *node) -> void {
        if (node == nullptr) {
            return;
        }
        const gct::Node *leftSide  = nullptr;
        const gct::Node *rightSide = nullptr;
        std::size_t rightAt        = 0;
        for (std::size_t i = 1; i < node->size(); ++i) {
            const gct::Node *side = sideOf(node->at(i));
            if (side == nullptr) {
                continue;
            }
            if (side->ruleSide() == gct::RuleSide::Left) {
                leftSide = side;
            } else if (side->ruleSide() == gct::RuleSide::Right) {
                rightSide = side;
                rightAt   = i;
            }
        }
        if (leftSide != nullptr && rightSide != nullptr && seen.insert(node).second) {
            makers.push_back(RuleMaker{node, leftSide, rightSide, rightAt});
        }
        for (std::size_t i = 0; i < node->size(); ++i) {
            self(self, node->at(i));
        }
    };
    scan(scan, root);
    return makers;
}

/// The marker of an action rule: the true bool the maker carries after the sides (and the
/// condition). Its right side is a block over the draft, not a value of the left type.
inline bool ruleActionMarker(const gct::Node *node, std::size_t rightAt) {
    if (node == nullptr) {
        return false;
    }
    for (std::size_t i = rightAt + 1; i < node->size(); ++i) {
        const gct::Node *argument = node->at(i);
        if (argument == nullptr || argument->type() != gct::NodeKind::DATA) {
            continue;
        }
        if (const auto flag =
                std::dynamic_pointer_cast<camel::core::data::PrimaryData<bool>>(argument->data());
            flag != nullptr && flag->data()) {
            return true;
        }
    }
    return false;
}

/// The name a maker call writes the rule under: the string argument after the maker.
inline std::string ruleNameOf(const gct::Node *node) {
    if (node == nullptr || node->size() < 2) {
        return {};
    }
    const gct::node_ptr_t &nameArgument = node->at(1);
    if (nameArgument == nullptr || nameArgument->type() != gct::NodeKind::DATA) {
        return {};
    }
    const auto text =
        std::dynamic_pointer_cast<camel::core::data::StringData>(nameArgument->data());
    return text != nullptr ? text->data() : std::string();
}

/// Whether a maker implementation is one this stage checks at the declaration: the rule maker and
/// the guarded-rule maker. The generic maker's sides are templates judged at their instance, and
/// any other selection is another call. A native declaration's candidate can carry no
/// implementation URI; the two ordinary makers take their sides and a condition as typed
/// parameters, and the generic maker is the one whose declared tail is a rest parameter.
inline bool checkedRuleMaker(const std::string &uri, const FunctionType *signature) {
    if (uri == camel::core::kRuleGenericOperatorUri) {
        return false;
    }
    if (!uri.empty()) {
        return uri == camel::core::kRuleOperatorUri || uri == camel::core::kRuleWhenOperatorUri;
    }
    return signature != nullptr && !signature->hasRest();
}

/// What a side's own body says about its resource clause: whether the reader read it all, and the
/// result with the clause it reached.
struct RuleSideClause {
    Type *closed = nullptr;
    bool read    = false;
};

/// The resource clause a side of a rule answers for itself. When the side's result is a function
/// value that wrote a generic resource clause, the clause its own body reaches (`BodyReader`, the
/// reader the function-value fit asks as well) is the side's: a right side whose closure prints
/// reaches `console` (design principles 3.3), and the pure left side does not make that pure. A
/// body the reader cannot finish, or one that writes a cell, leaves its answer to the graph
/// builder's effect analysis (`read` false, `closed` the result as written).
inline RuleSideClause
closeRuleSideClause(const gct::Tree &tree, const gct::Node *sideFunction, Type *result) {
    RuleSideClause out{result, true};
    const auto *function = camel::core::type::asFunctionType(result);
    if (function == nullptr ||
        function->resources().mode != camel::core::sem::ResourceSignature::Mode::Generic) {
        return out;
    }
    const gct::Node *expression = sideResultExpression(sideFunction);
    BodyReader reader(&tree);
    if (expression == nullptr || expression->type() != gct::NodeKind::FUNC ||
        !reader.read(expression) || !reader.complete() || reader.writes()) {
        out.read = false; // the body's reach is the graph builder's effect analysis
        return out;
    }
    if (FunctionType *written =
            checker_helpers::functionTypeWithResources(function, reader.reached());
        written != nullptr) {
        out.closed = written;
    } else {
        out.read = false;
    }
    return out;
}

} // namespace camel::compile::typecheck
