// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The program-level value facts of the core: `core.targets`, `core.calls` and `core.sequenceUse`.
 *
 * `core.targets` says which functions a value may be. A function constant, a closure or a gate over
 * one names its function without looking at any caller; a parameter is the join of the actuals of
 * the call sites that pass it, and a call's result is the join of the exits of the functions it may
 * run. Those joins are the value laws the kind states (`join`, `meet`, `top`), and the fixed point
 * that applies them across functions is the store's scope (`Store::beginProgramScope`); the
 * computation here is the local answer a node has on its own, which is what a node made after a
 * scope began -- or a read outside every scope -- gets.
 *
 * `core.calls` says how many call sites one function receives, whether every caller is among them,
 * and whether the function can reach itself. It has no local computation: a call site is a fact of
 * the program, so the scope's call structure is its only author.
 *
 * `core.sequenceUse` says which question a function's result asks of its first ordinary sequence
 * parameter (`last`, `last_or`, `count`, `first`, or none), derived from the function's graph with
 * callees' answers passed through. It is a fact of the program, so it too has no local computation:
 * the scope's graph analysis is its only author, and a function's own body is the only truth.
 *
 * None of these kinds states `merge`: what a union of parts is and what two writings of one value
 * agree on are the `join`/`meet` laws, which is what the value facts across calls use (a set fact
 * is built from those two and the unknown, not from the merge of parts).
 */

#include "camel/facts/core_kinds.h"
#include "camel/facts/registration.h"

#include "camel/core/oper_shape.h"
#include "camel/core/sequence_use.h"
#include "camel/core/type/base.h"
#include "camel/graph/graph_view.h"

#include <algorithm>
#include <format>
#include <optional>
#include <span>
#include <string>

namespace camel::facts {

namespace {

bool isFunctionValue(const graph::GraphView &view, graph::NodeRef ref) {
    const camel::core::type::Type *type = view.typeOf(ref);
    return type != nullptr && type->code() == camel::core::type::TypeCode::Function;
}

std::string printTargets(const Targets &targets) {
    if (targets.unknown) {
        return "unknown";
    }
    std::string text = "{";
    for (size_t i = 0; i < targets.functions.size(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += std::to_string(targets.functions[i]);
    }
    text += "}";
    return text;
}

std::string printCalls(const Calls &calls) {
    return std::format(
        "sites={} exact={} recursive={}",
        calls.sites,
        calls.exact ? "yes" : "no",
        calls.recursive ? "yes" : "no");
}

std::string printSequenceUse(const camel::core::SequenceUse &use) {
    return camel::core::sequenceUseName(use);
}

/// The targets of a node computed from the node alone: a function constant, a closure or a gate
/// over one names its function through the owner's resolver, and any other function value is
/// unknown. What the fixed point adds is the joins a local computation cannot see -- a parameter's
/// actuals and a call's exits.
std::optional<Targets>
localTargets(const graph::Graph &graph, NodeId node, const GraphAccess &graphs) {
    const graph::GraphView *view = graphs.view ? graphs.view(graph) : nullptr;
    if (view == nullptr) {
        return std::nullopt;
    }
    const auto ref = static_cast<graph::NodeRef>(node);
    if (!view->contains(ref)) {
        return std::nullopt;
    }
    if (!isFunctionValue(*view, ref)) {
        return std::nullopt;
    }
    if (graphs.functionTarget) {
        if (const graph::Graph *target = graphs.functionTarget(graph, node)) {
            if (graphs.identity) {
                if (const std::uint64_t identity = graphs.identity(*target); identity != 0) {
                    return Targets{{identity}, false};
                }
            }
        }
    }
    return Targets{{}, true};
}

} // namespace

CAMEL_FACT_KIND(
    camel::facts, targetsKind,
    ::camel::facts::registerKind<Targets>(::camel::facts::Kind<Targets>{
        .key     = "core.targets",
        .owner   = "core",
        .version = 1,
        .cls     = Class::Derived,
        .scope   = Scope::Node,
        // A value fact across calls: its stamp holds the call structure and the summaries it read,
        // and its value is the fixed point's answer, not a reading of the anchored node alone.
        .dependence = Dependence::CallStructure,
        .monotone   = false,
        .program    = true,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<Targets> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph) {
                return std::nullopt;
            }
            std::optional<Targets> value = localTargets(*anchors[0].graph, anchors[0].node, graphs);
            if (value) {
                log.node(anchors[0].node);
            }
            return value;
        },
        // The value laws of a set fact: a choice may be either alternative (union), two equivalent
        // writings must agree on what is in both (intersection), and an unknown may be any
        // function.
        .join = [](const Targets &left, const Targets &right) -> std::optional<Targets> {
            if (left.unknown || right.unknown) {
                return Targets{{}, true};
            }
            Targets out = left;
            out.functions.insert(
                out.functions.end(),
                right.functions.begin(),
                right.functions.end());
            std::sort(out.functions.begin(), out.functions.end());
            out.functions.erase(
                std::unique(out.functions.begin(), out.functions.end()),
                out.functions.end());
            return out;
        },
        .meet = [](const Targets &left, const Targets &right) -> std::optional<Targets> {
            if (left.unknown && right.unknown) {
                return Targets{{}, true};
            }
            if (left.unknown) {
                return right;
            }
            if (right.unknown) {
                return left;
            }
            Targets out;
            for (const std::uint64_t function : left.functions) {
                if (std::find(right.functions.begin(), right.functions.end(), function) !=
                    right.functions.end()) {
                    out.functions.push_back(function);
                }
            }
            return out;
        },
        .top   = []() -> std::optional<Targets> { return Targets{{}, true}; },
        .print = printTargets,
    }));

CAMEL_FACT_KIND(
    camel::facts, callsKind,
    ::camel::facts::registerKind<Calls>(::camel::facts::Kind<Calls>{
        .key        = "core.calls",
        .owner      = "core",
        .version    = 1,
        .cls        = Class::Derived,
        .scope      = Scope::Graph,
        .dependence = Dependence::CallStructure,
        .monotone   = false,
        .program    = true,
        // No local computation: a call site is a fact of the program, and only the scope's call
        // structure states it.
        .print = printCalls,
    }));

CAMEL_FACT_KIND(
    camel::facts, sequenceUseKind,
    ::camel::facts::registerKind<camel::core::SequenceUse>(
        ::camel::facts::Kind<camel::core::SequenceUse>{
            .key        = "core.sequenceUse",
            .owner      = "core",
            .version    = 1,
            .cls        = Class::Derived,
            .scope      = Scope::Graph,
            .dependence = Dependence::CallStructure,
            .monotone   = false,
            .program    = true,
            // No local computation: a function's graph is the only truth for the question its
            // body asks, and the program scope derives it for every function in reach.
            .print = printSequenceUse,
        }));

} // namespace camel::facts