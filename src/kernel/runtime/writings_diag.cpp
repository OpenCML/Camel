// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Why a rule made no step: the message `explain` and a failed plan read.

#include "camel/runtime/writings.h"
#include "writings_internal.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/reachable.h"

#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/graph_txn.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace camel::runtime {

using namespace detail;

std::string DraftWritings::textOf(gc_node_ref_t node) { return nodeText(transaction(), node); }

namespace {
std::string_view operatorText(camel::core::OperId oper) {
    return camel::core::OperatorTable::instance().uri(oper);
}
} // namespace

RuleMiss DraftWritings::whyNot(const Rule &rule, gc_node_ref_t node) {
    RuleMiss miss;
    const DraftNodeHeader *rootHeader = draft_.header(node);
    if (rootHeader == nullptr || !draft_.alive(node)) {
        miss.kind   = RuleMiss::Kind::Match;
        miss.detail = "the value is no longer in the program";
        return miss;
    }
    const bool statementRule = rule.lhs.kind == Pattern::Kind::Segment;
    if (!takesPart(node) && !statementRule) {
        miss.kind   = RuleMiss::Kind::NotPart;
        miss.detail = std::format(
            "{} is not a value a rewrite may read: control, branch, region and anchor nodes order "
            "the computation, they do not compute a value",
            nodeText(transaction(), node));
        return miss;
    }
    const camel::core::sem::PermissionMask context = contextOf(node);
    if ((rule.needs & ~context) != 0) {
        miss.kind   = RuleMiss::Kind::Needs;
        miss.detail = std::format(
            "the rule needs the permission {}, which the value's context does not grant (it grants "
            "{}), so the law is not allowed here",
            camel::core::sem::permissionsText(rule.needs & ~context),
            camel::core::sem::permissionsText(context));
        return miss;
    }
    const Pattern &rootPattern =
        rule.lhs.kind == Pattern::Kind::Segment ? rule.lhs.args[0] : rule.lhs;
    if (rootPattern.kind != Pattern::Kind::Op && rootPattern.kind != Pattern::Kind::Call) {
        miss.kind   = RuleMiss::Kind::Match;
        miss.detail = "the rule's left side is not an operator pattern, so it matches no node";
        return miss;
    }
    // The engine matches the operands of a node in the root's permission class (rewrite design
    // 3): a rewrite may not cross a permission boundary, so neither may this answer.
    matchPerms_ = rootHeader->permissions;

    size_t varCount                                = 0;
    std::function<void(const Pattern &)> countVars = [&](const Pattern &p) {
        if (p.kind == Pattern::Kind::Var) {
            varCount = std::max(varCount, static_cast<size_t>(p.var) + 1);
        }
        for (const Pattern &arg : p.args) {
            countVars(arg);
        }
        for (const Pattern &statement : p.statements) {
            countVars(statement);
        }
    };
    countVars(rule.lhs);
    // What the match found so far, kept together so a failed operand order can be undone without
    // disturbing the order that succeeded.
    struct Binds {
        std::vector<gc_node_ref_t> node;
        std::vector<uint8_t> bound;
    };
    Binds binds{
        std::vector<gc_node_ref_t>(varCount, kInvalidNodeRef),
        std::vector<uint8_t>(varCount, 0)};

    std::function<
        std::optional<std::string>(const Pattern &, gc_node_ref_t, const std::string &, Binds &)>
        walk;
    walk = [&](const Pattern &p,
               gc_node_ref_t at,
               const std::string &where,
               Binds &state) -> std::optional<std::string> {
        switch (p.kind) {
        case Pattern::Kind::Call: {
            const DraftNodeHeader *header = draft_.header(at);
            if (header == nullptr || !draft_.alive(at) || !acceptsType(p.type, header->dataType) ||
                p.args.empty()) {
                return std::format(
                    "{} is {} where the pattern expects a call of a value of type {}",
                    where,
                    nodeText(transaction(), at),
                    p.type != nullptr ? p.type->toString() : std::string("any"));
            }
            gc_node_ref_t callee = kInvalidNodeRef;
            std::span<const gc_node_ref_t> inputs;
            if (header->kind == GCNodeKind::Func) {
                if (!draft_.withInputsOf(at).empty()) {
                    return std::format(
                        "{} is {} where the pattern writes a call without with-inputs",
                        where,
                        nodeText(transaction(), at));
                }
                callee = at;
                inputs = draft_.normInputsOf(at);
            } else if (header->kind == GCNodeKind::Call) {
                const auto with = draft_.withInputsOf(at);
                if (with.size() != 1) {
                    return std::format(
                        "{} is {} where the pattern writes a call of one callee",
                        where,
                        nodeText(transaction(), at));
                }
                callee = with[0];
                inputs = draft_.normInputsOf(at);
            } else if (header->kind == GCNodeKind::Oper) {
                if (!draft_.withInputsOf(at).empty()) {
                    return std::format(
                        "{} is {} where the pattern writes a call without with-inputs",
                        where,
                        nodeText(transaction(), at));
                }
                callee = at;
                inputs = draft_.normInputsOf(at);
            } else {
                return std::format(
                    "{} is {} where the pattern writes a call",
                    where,
                    nodeText(transaction(), at));
            }
            if (inputs.size() + 1 != p.args.size()) {
                return std::format(
                    "{} is {}: it has {} value input(s) where the pattern writes {} argument(s) "
                    "and a callee",
                    where,
                    nodeText(transaction(), at),
                    inputs.size(),
                    p.args.size() - 1);
            }
            Binds trial                = state;
            const std::string calleeAt = std::format(
                "{}callee of {}",
                where.empty() ? "" : where + ", ",
                nodeText(transaction(), at));
            if (auto failure = walk(p.args[0], callee, calleeAt, trial)) {
                return failure;
            }
            for (size_t i = 0; i < inputs.size(); ++i) {
                const std::string sub = std::format(
                    "{}argument {} of {}",
                    where.empty() ? "" : where + ", ",
                    i + 1,
                    nodeText(transaction(), at));
                if (auto failure = walk(p.args[i + 1], inputs[i], sub, trial)) {
                    return failure;
                }
            }
            state = std::move(trial);
            return std::nullopt;
        }
        case Pattern::Kind::Compute:
            return std::format(
                "{} is a computed constant, which only a right side may write",
                where);
        case Pattern::Kind::Bind:
            return std::format("{} is a closure, which only a right side may write", where);
        case Pattern::Kind::Segment:
            return std::format("{} is a statement block, not a value", where);
        case Pattern::Kind::Var: {
            if (p.constOnly && !constantOf(at)) {
                return std::format(
                    "{} is {} where the pattern writes a constant",
                    where,
                    nodeText(transaction(), at));
            }
            const DraftNodeHeader *header = draft_.header(at);
            if (header == nullptr || !acceptsType(p.type, header->dataType)) {
                return std::format(
                    "{} is {} where the pattern expects a value of type {}",
                    where,
                    nodeText(transaction(), at),
                    p.type != nullptr ? p.type->toString() : std::string("any"));
            }
            if (state.bound[p.var]) {
                if (state.node[p.var] != at) {
                    return std::format(
                        "{} is {}, but the pattern's parameter is already {} (one parameter is one "
                        "value)",
                        where,
                        nodeText(transaction(), at),
                        nodeText(transaction(), state.node[p.var]));
                }
                return std::nullopt;
            }
            state.bound[p.var] = 1;
            state.node[p.var]  = at;
            return std::nullopt;
        }
        case Pattern::Kind::Constant: {
            const auto found = constantOf(at);
            if (!found || !sameConstantValue(found->first, found->second, p.value, p.type)) {
                return std::format(
                    "{} is {} where the pattern writes a constant",
                    where,
                    nodeText(transaction(), at));
            }
            return std::nullopt;
        }
        case Pattern::Kind::Op: {
            const DraftNodeHeader *header = draft_.header(at);
            if (header == nullptr || header->kind != GCNodeKind::Oper) {
                return std::format(
                    "{} is {} where the pattern writes the operator {}",
                    where,
                    nodeText(transaction(), at),
                    operatorText(p.oper));
            }
            if (!statementRule && header->permissions != matchPerms_) {
                return std::format(
                    "{} is {}, in a different permission class than the value the rule matched; a "
                    "rewrite may not cross one",
                    where,
                    nodeText(transaction(), at));
            }
            if (!acceptsType(p.type, header->dataType)) {
                return std::format(
                    "{} is {} where the pattern expects a value of type {}",
                    where,
                    nodeText(transaction(), at),
                    p.type != nullptr ? p.type->toString() : std::string("any"));
            }
            // The operator is the pattern's own: a different one accepts no operand (the engine
            // compares the operator indexes, not their shapes).
            if (reinterpret_cast<const GCOperBody *>(draft_.payloadOf(at).data())->oper != p.oper) {
                return std::format(
                    "{} is {} where the pattern writes the operator {}",
                    where,
                    nodeText(transaction(), at),
                    operatorText(p.oper));
            }
            if (!statementRule && !takesPart(at)) {
                return std::format(
                    "{} is {}, which no rewrite may read",
                    where,
                    nodeText(transaction(), at));
            }
            const KernelArguments arguments = kernelArgumentsOf(draft_, at);
            const auto &inputs              = arguments.norm;
            if (inputs.size() != p.args.size() || !arguments.with.empty()) {
                return std::format(
                    "{} is {}: it has {} value input(s){} where the pattern writes {} operand(s)",
                    where,
                    nodeText(transaction(), at),
                    inputs.size(),
                    arguments.with.empty() ? "" : " and with-inputs",
                    p.args.size());
            }
            const auto attempt = [&](bool swapped, Binds &trial) -> std::optional<std::string> {
                for (size_t i = 0; i < p.args.size(); ++i) {
                    const size_t input    = swapped ? (i == 0 ? 1 : 0) : i;
                    const std::string sub = std::format(
                        "{}{}{} of {}",
                        where.empty() ? "" : where + ", ",
                        "operand ",
                        i + 1,
                        operatorText(p.oper));
                    if (auto failure = walk(p.args[i], inputs[input], sub, trial)) {
                        return failure;
                    }
                }
                return std::nullopt;
            };
            Binds natural = state;
            auto failure  = attempt(false, natural);
            if (!failure) {
                state = std::move(natural);
                return std::nullopt;
            }
            // The engine reads the written order first and the exchanged order only when that
            // failed and the operator's semantics say the exchange keeps the value (rewrite
            // design 2.2). The answer tries the same two orders, so a rule that does fire
            // commuted is not reported as a mismatch.
            if (!ordered_ && inputs.size() == 2 && declaredCommutative(p.oper, header->dataType)) {
                Binds exchanged = state;
                if (!attempt(true, exchanged)) {
                    state = std::move(exchanged);
                    return std::nullopt;
                }
            }
            return failure;
        }
        }
        return std::nullopt;
    };

    if (auto failure = walk(rootPattern, node, "the value", binds)) {
        miss.kind   = RuleMiss::Kind::Match;
        miss.detail = *failure;
        return miss;
    }
    if (rule.lhs.kind == Pattern::Kind::Segment && !rule.lhs.statements.empty()) {
        miss.kind           = RuleMiss::Kind::Match;
        const size_t needed = rule.lhs.statements.size();
        if (draft_.hasWaits(node)) {
            // The value's place on a sync chain: the segment has to be the run of statements
            // immediately before it. How many are there names the failure when the chain is too
            // short; otherwise a statement in the run is not the block's statement in that place.
            gc_node_ref_t at = node;
            size_t before    = 0;
            while (before < needed) {
                // A statement before a statement is its chain link; a sync edge beside it is a
                // read's wait on a write, not part of the chain (resources.cn.md 7).
                const auto preds = draft_.chainPredecessorsOf(at);
                if (preds.size() != 1) {
                    break;
                }
                at = preds.front();
                ++before;
            }
            if (before < needed) {
                miss.detail = std::format(
                    "the left side's value expression matches, but its statement block is not a "
                    "contiguous segment here: only {} statement(s) precede the value where the "
                    "block needs {}",
                    before,
                    needed);
                return miss;
            }
        }
        miss.detail = "the left side's value expression matches, but its statement block is not a "
                      "contiguous segment here";
        return miss;
    }
    if (rule.when) {
        try {
            const Match match{*this, node, binds.node};
            if (!rule.when(match)) {
                std::string values;
                for (gc_node_ref_t var : binds.node) {
                    if (var == kInvalidNodeRef) {
                        continue;
                    }
                    if (!values.empty()) {
                        values += ", ";
                    }
                    values += nodeText(transaction(), var);
                }
                miss.kind   = RuleMiss::Kind::Condition;
                miss.detail = std::format(
                    "the left side matches ({}), but the condition is false",
                    values.empty() ? std::string("no parameter") : values);
                return miss;
            }
        } catch (const std::exception &e) {
            miss.kind   = RuleMiss::Kind::Condition;
            miss.detail = std::format(
                "the left side matches, but the condition could not be evaluated: {}",
                e.what());
            return miss;
        }
    }
    // A right side that is a template over the values the left side matched is made again for
    // this match before it is tried: the engine applies the rule made for these values, and an
    // application that cannot be made from them is the reason reported here.
    const Rule *effective = &rule;
    std::shared_ptr<const Rule> specialized;
    if (rule.specialize) {
        std::string why;
        try {
            specialized =
                rule.specialize(Match{*this, node, binds.node, MatchRemainder{}, {}}, why);
        } catch (const std::exception &e) {
            why = e.what();
        }
        if (!specialized) {
            miss.kind   = RuleMiss::Kind::Blocked;
            miss.detail = std::format(
                "the left side matches and the condition holds, but the application is "
                "abandoned: {}",
                why);
            return miss;
        }
        effective = specialized.get();
    }
    // The right side is tried on a savepoint when the rule would otherwise be reported as having
    // made no step: a right side that cannot be built at these bindings abandons the application,
    // and this answer is where the reason is kept. The trial's own nodes and static calls go back
    // with it; the values the match bound stay in the draft. A right side written as a block is
    // tried too when the left side is not a block: none of its statements is an anchor of the
    // match, so the block is built whole and the step that threw is what the answer reports. A
    // block over a block keeps its anchors' place from the match, which this trial does not hold.
    if (!effective->action && effective->lhs.kind != Pattern::Kind::Segment) {
        const DraftNodeHeader *header = draft_.header(node);
        if (header != nullptr) {
            DraftNodeInit base;
            base.dataType              = header->dataType;
            base.permissions           = header->permissions;
            base.region                = draft_.nodeRegion(node);
            base.origin                = draft_.nodeOrigin(node);
            base.attrs                 = draft_.nodeAttrs(node);
            const ApplicationMark mark = markApplication();
            bool abandoned             = false;
            std::string reason;
            try {
                Match buildMatch{*this, node, binds.node};
                buildMatch.paramNames = effective->paramNames;
                std::vector<gc_node_ref_t> statements;
                (void)build(effective->rhs, buildMatch, base, &statements);
            } catch (const RuleSkipped &e) {
                abandoned = true;
                reason    = e.what();
            } catch (const std::exception &e) {
                abandoned = true;
                reason    = e.what();
            }
            abandonApplication(mark);
            if (abandoned) {
                miss.kind   = RuleMiss::Kind::Blocked;
                miss.detail = std::format(
                    "the left side matches and the condition holds, but the right side was "
                    "abandoned: {}",
                    reason);
                return miss;
            }
        }
    }
    miss.kind = RuleMiss::Kind::Blocked;
    // The delete law is the question here (design principles 11.2, 11.1): a rule may drop a matched
    // computation only when it writes no resource, and the caller's selected guards keep an
    // effect-free computation whose place in the order is not the program's to drop or which may
    // fault. The answer names the law, the access the scan stopped at, and the condition that
    // refused it -- the same thing the definition-site effect error names (11.2, the right side's
    // effects within the left side's); the laws are checked per match because that is where the
    // code the body variables stand for is known.
    if (auto refusal = protectedDrop(*effective, binds.node, MatchRemainder{})) {
        const std::string access = nodeText(transaction(), refusal->at);
        using Kind               = DeletionRefusal::Kind;
        using Fact               = DeletionRefusal::Fact;
        if (refusal->kind == Kind::Effect) {
            std::string_view fact;
            switch (refusal->fact) {
            case Fact::WritesResource:
                fact = "it is an external access or a write of state the program owns, which the "
                       "graph holds (principle 11.1)";
                break;
            case Fact::WriteOutlivesCall:
                fact = "it is a write that outlives the call, which the graph holds (principle "
                       "11.1)";
                break;
            case Fact::NoSummary:
                fact = "no local summary proves it writes no resource (it is a call, loop, branch "
                       "or each, or an operator with no body)";
                break;
            case Fact::CarriesOrdering:
            case Fact::WaitedOn:
            case Fact::WrittenInPlace:
            case Fact::MayFault:
                fact = "the effect scan refused it";
                break;
            }
            miss.detail = std::format(
                "the delete law does not allow dropping {}: only a computation that writes no "
                "resource can be deleted (principle 11.2); {}, so no selected guard deletes it "
                "(protect_order={}, protect_faults={})",
                access,
                fact,
                protection_.order,
                protection_.faults);
            return miss;
        }
        std::string_view what;
        switch (refusal->fact) {
        case Fact::CarriesOrdering:
            what = "it carries an ordering edge";
            break;
        case Fact::WaitedOn:
            what = "something waits on it";
            break;
        case Fact::WrittenInPlace:
            what = "its value is written in place";
            break;
        case Fact::MayFault:
            what = "it may fault";
            break;
        case Fact::WritesResource:
        case Fact::WriteOutlivesCall:
        case Fact::NoSummary:
            what = "the deletion guard refused it";
            break;
        }
        if (refusal->kind == Kind::Order) {
            miss.detail = std::format(
                "the delete law allows deleting only a computation that writes no resource "
                "(principle 11.2), and the selected guard protect_order keeps the place of {} in "
                "the order: {} (protect_order={}, protect_faults={})",
                access,
                what,
                protection_.order,
                protection_.faults);
            return miss;
        }
        miss.detail = std::format(
            "the delete law allows deleting only a computation that writes no resource "
            "(principle 11.2), and the selected guard protect_faults keeps {}: {} "
            "(protect_order={}, protect_faults={})",
            access,
            what,
            protection_.order,
            protection_.faults);
        return miss;
    }
    miss.detail =
        "the left side matches and the condition holds, but the engine made no step here: it "
        "built the same node, or the rewrite would have moved the computation across a control "
        "edge";
    return miss;
}

} // namespace camel::runtime
