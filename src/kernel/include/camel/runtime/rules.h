// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A rule as the front end hands it over: two functions of the same parameters (rewrite design
 * 2.1: a rule is the shorthand of a pair of functions), the left one read as the pattern and the
 * right one as what the matched value becomes. compileRule turns them into the Rules the engine
 * of writings.h works with.
 *
 * The left function's result is the pattern; its parameters are the pattern variables, in
 * order. The nodes of a pattern are operators, constants and the parameters; anything else
 * (a branch, a loop, a call of a user function) is refused. On the right, a term made only of
 * constants and `const` parameters is a computed constant: it is evaluated when the rule is
 * applied, by the operator itself (so it faults like the program would, and a rule whose
 * constant would fault is not applied).
 */

#pragma once

#include "camel/runtime/resources.h"
#include "camel/runtime/writings.h"

#include <stdexcept>
#include <vector>

namespace camel::runtime {

/// The two functions of a rule, with what the declaration says about them.
struct RuleSource {
    std::string name;
    uint16_t id = 0;
    /// The numeric permissions the rule needs (`#requires(...)`).
    camel::core::sem::PermissionMask needs = camel::core::sem::kNoPermissions;
    /// `<=>`: the rule holds both ways.
    bool bidirectional = false;
    /// The right side is an action block (`=> edit { … }`, graph-editing README 16): the engine
    /// runs it over the draft instead of reading the right side as a pattern. The callback is
    /// `action`; the right side graph is not read as a pattern and the rule holds one way only.
    bool action = false;
    /// The owner that resolves the sides' calls and function values: the rule's graphs live in a
    /// program the context pins, and this owner is built where that program is known.
    ResourceOwner owner;
    /// True when `owner` came from a program: a rule compiled without one has no resource reading.
    bool hasOwner = false;
    /// The two sides as the graphs the rule value holds; a reader uses them directly instead of
    /// looking a number up in the program's table.
    const GCGraph *lhs = nullptr;
    const GCGraph *rhs = nullptr;
    /// Per parameter: `const x: T`, which only matches a constant.
    std::vector<uint8_t> constParams;
    /// How many ports of the left side each parameter takes, in the declaration's order: one for an
    /// ordinary parameter and one per member for a pack parameter (`...xs: ...P`), whose run the
    /// instance expanded into that many ports. Empty when the rule writes no pack: one port each.
    /// `constParams` is per *port* of the left side (a pack's ports are no constant); a parameter
    /// `i` starts at the sum of the widths before it.
    std::vector<uint32_t> paramPorts;
    /// One of the instances of a generic rule: its fields in `Match<rules>` are handles even where
    /// an ordinary rule's field is the actual value (design 2.11).
    bool generic = false;
    /// The condition, if the declaration has one.
    std::function<bool(const Match &)> when;
    /// The block of an action rule (`action`): it runs over the draft and answers the matched
    /// root's new writing, or that the application is dropped and why.
    std::function<RuleActionOutcome(const Match &)> actionCallback;
    /// The condition's parameter count, when it has one: the sides' parameters, each `const` one
    /// followed by the hidden node parameter `node_of` reaches it through. The rule's own parameters
    /// come first, in the order it writes them; the hidden node parameters follow, one per `const` parameter, in the same
    /// order.
    uint32_t whenArity = 0;
    /// Where the hidden node parameters of the condition begin: the number of parameters of the
    /// sides, which is also the first of the hidden ones. The condition's own parameters are the
    /// first `whenNodesStart` of its parameter list, and it must take `whenNodesStart` plus one
    /// more per `const` parameter of the sides (`RuleCompileError` otherwise).
    uint32_t whenNodesStart = 0;
};

/// The rule cannot be a rule: what is wrong with it.
class RuleCompileError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// The Rule of the source (two for a bidirectional one: the second reads the right side as the
/// pattern). `context` evaluates the computed constants.
std::vector<Rule> compileRule(camel::core::context::Context &context, const RuleSource &source);

} // namespace camel::runtime
