// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The rules a ruleset module files, as the kernel keeps them (docs/internals/passes-rewrite.cn.md).
 *
 * A ruleset is a compile-time value. The compiler reads a `rule` declaration once -- when the
 * module's declarations are read, where the rule's two sides are still syntax -- and what it learns
 * about it is filed here: the rule's name, the operator its left side is written with, how many
 * operands that operator takes, the function its right side calls, and the names its left side
 * binds. Those five are the whole of what a transform asks about a rule, and they are answered from
 * a member of `RuleObject` ever after: nothing downstream reads the syntax tree again, and nothing
 * downstream re-derives them from the rule's name.
 *
 * This is not the rewrite module's rule *value* (`modules/rewrite/rule.h`), which is the runtime
 * object a program's `rule` expression builds and an engine matches with; this is what the compiler
 * filed about the declaration, and a transform reads it before any value exists.
 *
 * The split this file exists for: the *reader* of a declaration is the parser (its rule-head
 * reader takes the head off the left side, the callee off the right side, and the names off both),
 * and the *store* is the kernel. The parser writes into this index and never asks it a question; a
 * transform asks it questions and never sees a syntax node. That is the direction the layering
 * needs: nothing under `include/camel/core/` or `modules/` includes a syntax-tree header.
 *
 * A family is a ruleset module (`rulesets.jvp`, `rulesets.transpose`, `rulesets.vmap`), and it is
 * keyed by the head of a rule's left side and that head's operand count: `-x` and `x - w` are two
 * primitives (`__neg__` and `__sub__`) written with one token, so a key without the count files two
 * rules as one. A key holds one **or more** rules, because one spelling can name several operators
 * (`float(x: float)` and `float(x: int)` are both `float` at one operand) and the *type* is what
 * tells their laws apart -- which is the engine's question, asked where the operand's type is known
 * (the engine instantiates a rule at the operand's own type and refuses by name when no instance is
 * made).
 *
 * One member is not read off the declaration at all: `parameterTypes` is
 * what the declaration *compiled to*, and they are filed when the module is built, from the
 * signatures the compiler made of the rule's own sides. That is deliberate -- a rule's parameter
 * types are types, and the text a declaration was written with is not a type: two spellings of one
 * type would be two laws here, and two types that spell the same would be one. The compiled form is
 * the only truth about them, so the text is not kept beside it.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace camel::core::type {
class Type;
class FunctionType;
} // namespace camel::core::type

namespace camel::core {

/// One place a rule's left side writes a pack parameter's spread (`...xs`): the head the call,
/// operator or tuple holding the spread answers by and the operand count it is written at. The
/// commutative refusal is asked of every place the left side writes the spread (`graph.cn.md` 3.1),
/// because a both-sided law may spread one pack twice (`g(...xs) + h(...xs)`): the run is matched
/// at the first place, and every place is asked whether its call is a commutative operator's.
struct RulePackSpread {
    std::string head;
    uint32_t arity = 0;
};

/// Where a rule's left side writes a pack parameter's spread (`...xs`) as syntax reads it
/// (`graph.cn.md` 3.1): the call, tuple or operator node that holds the spread, the head it names,
/// the operand count it is written at, whether it is a tuple or an operator token, the fixed items
/// written before and after the run, and the operand/argument path from the expression's root down
/// to it (empty for the root). One type for the three readers of that site: the parser that reads
/// the path off the syntax, the rule index that files it, and the instance solver that walks the
/// path to the node's own site. `head` is the first of `spreads`; an empty `spreads` means the left
/// side writes no spread at all -- the pack is then the empty run.
struct RulePackSite {
    std::string head;
    uint32_t arity = 0;
    bool tuple     = false;
    bool token     = false;
    /// How many fixed arguments/members the pack's list writes before and after the spread:
    /// `h(a, ...xs, b)` gives 1 and 1. The solver reads them to cut the run out of the node's
    /// argument list or tuple without counting the rule's other parameters (a function parameter
    /// that is the callee is no argument).
    uint32_t before = 0;
    uint32_t after  = 0;
    std::vector<uint32_t> path;
    /// Every place the left side writes the spread, in the order it writes them, this site
    /// (`head`, `arity`, `before`, `after`, `path`) first: a left side that writes the pack in two
    /// calls lists both, and the run is matched at this site alone. Empty when it writes none.
    std::vector<RulePackSpread> spreads;
    /// The operators every place in `spreads` names, resolved by the program that built the rule as
    /// `lhsOperatorUris` are: a place whose head is an operator group names its entries (a pack
    /// written inside `__add__(x, ...xs)`), an operator token names its group, a call-form operator
    /// declared `from 'std:op/...'` names that operator, and a call of a function names nothing.
    /// The commutative refusal is asked of these alone: a rule for `x + y` whose pack is written
    /// inside another call is not a pack on `+`.
    std::vector<std::string> operatorUris;
};

/// One rule as the compiler filed it. The first five members are the rule head's answer to every
/// question a transform asks about a rule; the rest is what the compiler needs to judge the
/// declaration itself (a duplicate, a left side that is not an operator, a diagnostic's position)
/// and what the readings of the index print.
struct RuleObject {
    /// The rule's name (`jvp_add`, `vmap_mul`): what the engine's rule value is called.
    std::string name;
    /// The operator the rule's left side is written with: the token of `a <op> b` and `<op> a`, or
    /// the callee of `f(a, b)`. Empty when the left side is none of those, which `shape` says.
    std::string head;
    /// What the head names once the module's names are in scope -- the fact the index is keyed by.
    /// It is read there because at declaration time the left side is syntax: the graph that would
    /// answer the same question is built only when a rule is instantiated, and a generic rule's
    /// graph is never built for the declaration itself.
    ///
    /// `lhsOperatorUris` holds every operator the head names: one for a single operator (`+` at two
    /// operands is `std:op/add_d`), and the group's entries for a spelling that names several
    /// (`*` is the group `__mul__`, which holds `mul_d`, `mul_f`, `mul_i32`, ...). The index files
    /// the rule under each of them, so a transform that has the node's URI in hand asks once and is
    /// answered. Empty for a head that names neither -- a call of the ruleset's own function, whose
    /// body is the operator: such a rule states no operator and the index cannot place it.
    std::vector<std::string> lhsOperatorUris;
    /// Where the left side writes a pack parameter's spread (`...xs`), as one site shared by the
    /// parser, this index and the instance solver (`RulePackSite`).
    RulePackSite packSite;
    /// How many operands that head takes: 2 for `a + b`, 1 for `-a`, the argument count for a call.
    uint32_t arity = 0;
    /// The function the rule's right side calls (`add_tangent`, `neg_tangent`, ...), empty when the
    /// right side calls nothing (it is a value). The name a replacement has to resolve.
    std::string rhsCallee;
    /// The names the left side binds, in the order it writes them (`a / b` gives `a,b`), joined by
    /// commas: the tuple both sides of the rule take.
    std::string variables;
    /// The key a declaration-time resolution produced: the operator's URI, the overload group's
    /// name, or the definition of the function the head names (`std:op/idx_arr` for a law whose
    /// head is the ruleset's `index_into(x, i) { return x[i] }`). This is a *result*, not a rule:
    /// it is decided once, where the declaration's compiled graph is in hand, and the index files
    /// by it -- nothing here re-decides a key. Empty means "not resolved": the rule is filed the
    /// older way, under the operators its head named (or under the head as written).
    std::string keyHead;
    /// How many operands `keyHead` was resolved at; read only when it is non-empty.
    uint32_t keyArity = 0;
    /// The declaration a function-headed law is about: the module the head's function belongs to
    /// and the function's own name (`rulesets.vmap::one_row_rule`), empty when the head names an
    /// operator. A law is filed under the written head as before (which the operator's tail lookup
    /// also asks for); `lookupDeclarationRule` asks by a declaration's identity and answers only
    /// with a law that names that declaration, so a program's `len` is never answered by a
    /// ruleset's `len`.
    std::string declaredHead;

    /// When the left side is not one operator: the shape's name, else empty. Read where the rule is
    /// written, reported there, and never asked again.
    std::string shape;
    /// Which of `variables` the right side *also* writes (`x` for `(bx, bw) => vmap_add(bx, x)`),
    /// joined by commas; empty when it reads none of them. A family whose transform calls only the
    /// right side's callee has nothing to bind those names with, so a rule that reads one is
    /// refused where it is written.
    std::string outerUses;
    /// There is no `condition` member here, though the compiler does compile one. A rule's
    /// applicability condition belongs to the rule value the transform carries, and the match is
    /// what reads it; this type had a field for it that nothing ever read, so the field is gone
    /// and the signature stays where the transform step will pick it up
    /// (`src/compile/src/gir/program.cpp`, `compiledRuleTypes`). Keeping a written-but-unread field
    /// would be a claim that something asks, which nothing does.
    /// The type of each of the rule's parameters, in order, as the compiler compiled it: the
    /// parameter types of the left side's signature (`<rule>__lhs`), which are the types the rule
    /// matches with. Empty for a rule that takes none, and nullopt when the left side was never
    /// compiled into a signature at all (a ruleset module's rule whose maker the program did not
    /// settle) -- the two are different answers, and `indexRule` gives a verdict only on the first.
    ///
    /// This is the other half of a duplicate: two laws of one key whose parameter types are the
    /// same list can answer for the same operands and cannot be told apart, while two whose lists
    /// differ are two laws of two shapes (design principles 7.4).
    std::optional<std::vector<const camel::core::type::Type *>> parameterTypes;
    /// The rule's tokens in its module's buffer, for a diagnostic about the rule itself.
    uint32_t tokenStart = 0;
    uint32_t tokenEnd   = 0;
};

/// Why a lookup of a rule answered the way it did.
enum class RuleLookup {
    Found,              // the family has a rule for that operator with that many operands
    NoSuchFamily,       // no ruleset module of that name was built into this program
    NoRuleForPrimitive, // the family is there and holds no rule for that operator and count
};

/// What a lookup answers: the rule when there is one, and why there is not otherwise. The rule is
/// the object the compiler filed -- not its name, which the caller would have to ask about again.
struct RuleMatch {
    RuleLookup status = RuleLookup::NoSuchFamily;
    RuleObject rule; // filled when `status` is Found; default-constructed otherwise
};

// --- the writer's side: the compiler files what it read off a declaration ---------------------

/// Records one rule of a ruleset while its declarations are read. The module is named by the
/// caller through its identity (`Context::moduleIdentity`): the pool is keyed by that identity,
/// never by an ambient "current module" and never by the short module name, which two modules of
/// one program can share. `rule` (the rule's name), `head`, `arity`, `rhsCallee` and `variables`
/// are the five facts a transform will read back; `shape` and `outerUses` are what the module
/// build judges the declaration by. The other one -- `parameterTypes` -- is not here: it is a
/// type, a declaration read as syntax has none, and it is filed from the compiled sides when the
/// module is built (`camel/runtime/rule_templates.h#compiledRuleTypes`).
void collectRuleHead(
    const std::string &moduleKey, std::string head, std::string rule, std::string rhsCallee,
    std::string shape, std::string variables, std::string outerUses, uint32_t arity,
    uint32_t tokenStart, uint32_t tokenEnd, RulePackSite packSite = {});

/// The rules collected for the module whose identity is `moduleKey`, read and not removed: the
/// same module answers the same batch every time it is asked, so a module built a second time in
/// one process files its rules again rather than nothing. Filing the same rule twice is not a
/// duplicate -- `indexRule` answers the empty string for a name the family already holds.
std::vector<RuleObject> ruleHeads(const std::string &moduleKey);

/// How many rule heads the pool holds for `moduleKey` now. A declaration that parses rows ahead of
/// standing records this before the parse and hands it to `dropRuleHeadsFrom` when the record is
/// declined, so the parse it threw away leaves no head behind for the source build to file beside.
std::size_t ruleHeadCount(const std::string &moduleKey);

/// Drops the heads `moduleKey` collected after `count` (`ruleHeadCount`): the rules of a read that
/// was declined and left the unit to its source.
void dropRuleHeadsFrom(const std::string &moduleKey, std::size_t count);

/// Files `rule` in `family`'s index under each operator its head resolved to
/// (`RuleObject::lhsOperatorUris`) and that operator's operand count. A head that names a function
/// is filed under its written name, which the operator whose name ends in it is also found by; the
/// declaration the law is about is kept in `RuleObject::declaredHead`, and a question about a call
/// asks `lookupDeclarationRule`.
/// The name of a *different* rule already filed under that key is returned -- the caller decides
/// what to make of it, and the two are never silently merged -- and an empty string means the rule
/// was filed, or was already there under the same name (a module built twice files its rules
/// twice).
///
/// Two rules under one key are a duplicate when they answer for the same operands: their parameter
/// types, as the compiler compiled them, are one list (`type::typeEquals`, the type system's own
/// answer -- not the text the two declarations were written with). Two whose lists differ are two
/// laws of two shapes, and the choice between them is made where the operand types are known (the
/// engine's, not this index's). A rule whose left side was never compiled has no list to compare,
/// and no verdict is a refusal: a duplicate is reported only where it can be seen to be one.
///
/// Being a duplicate is not by itself a refusal: only a **family** refuses the second law of one
/// head (`src/compile/include/camel/compile/gir/ruleset_tag.h#moduleDeclaresRuleSet`), because only
/// there an index is asked which of the two applies. A module that keeps its rules as values a
/// transform is handed is filed like any other -- the index is also what lists a program's rules
/// (`std::rulesets`) -- and the two laws of one head it may write are two writings the engine
/// chooses between.
std::string indexRule(const std::string &family, const RuleObject &rule);

// --- the reader's side: a transform asks the index, and is handed the objects ------------------

/// The rule of `family` whose left side is the operator `uri` with `arity` operands. A ruleset that
/// is only built and printed answers nothing, and reads as if it did: this is the question a
/// transform asks it, and the answer says which of the two ways there is no rule.
RuleMatch lookupRule(const std::string &family, const std::string &uri, uint32_t arity);

/// Every rule of `family` whose left side is the operator `uri` with `arity` operands, in the order
/// they were filed. A key holds **one or more** rules, and which of them answers is decided by the
/// engine, which instantiates a rule at the operand's own type and refuses by name when there is
/// none. The index files the name and the compiled types; the choice among them is the engine's.
std::vector<RuleObject>
lookupRules(const std::string &family, const std::string &uri, uint32_t arity);

/// How many operands the rule whose left side is the operator `uri` takes, when the family holds
/// exactly one such rule; nullopt when it holds none, or more than one (`-` at one operand and at
/// two are two rules, and a caller that has only the URI must not guess which).
std::optional<uint32_t> arityOfUri(const std::string &family, const std::string &uri);

/// The function `rule` of `family` calls on its right side, or empty when its right side calls
/// nothing: the same answer `lookupRule(family, ...).rule.rhsCallee` gives, asked by name.
std::string rhsCalleeOf(const std::string &family, const std::string &rule);

/// The families built so far, in name order: what a reader can ask `lookupRule` about.
std::vector<std::string> ruleFamilies();

/// Everything `family` holds, in key order (`head` then `arity`): what a printer of the index
/// reads, and the whole family for a reader that wants every rule of it (the operator table's
/// re-interpretation reading walks the forward family this way).
std::vector<RuleObject> rulesOf(const std::string &family);

/// The same list with the key each rule is filed under, in key order: the operator's URI and how
/// many operands its left side takes. `rulesOf` flattens the keys away, so a rule filed under
/// several operators comes back as several rows nothing can tell apart; a reader that has to name
/// the key -- a table of an index keyed by URI -- asks this one.
std::vector<std::pair<std::string, RuleObject>> keyedRulesOf(const std::string &family);

/// The rule of `family` whose head names the function declaration `declared` (`module::name`)
/// with `arity` operands: the question a call of that declaration asks. The law is filed under the
/// name the head is written with (the function's own name); only a law whose `declaredHead` is
/// `declared` is this call's rule -- one written for an operator whose name ends in the same word,
/// or for a function of another module, is not. A family not indexed answers `NoSuchFamily`; zero
/// or several laws for the declaration name no single answer and answer `NoRuleForPrimitive`, as
/// `lookupRule` does.
RuleMatch
lookupDeclarationRule(const std::string &family, const std::string &declared, uint32_t arity);

} // namespace camel::core
