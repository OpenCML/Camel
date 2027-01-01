// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The templates of a generic rule, and the instances made from them.
 *
 * A rule whose head declares type parameters (`rule add_zero::<T>(x: T) { x + 0 => x }`) has no
 * function values to put into a rule: its sides are generic functions, and a generic function is
 * instantiated where it is called, not given a value (design principles 7.5). Such a rule carries
 * its templates instead, and the engine instantiates them where the rule matches: one instance per
 * type tuple, kept for the life of the context, so a second application at the same types reuses
 * the first.
 *
 * This header is the compile side's record of that. The rewrite module reads it through the
 * context, which holds the table opaquely; what a template is stays private to
 * `src/compile/src/gir/builder.h`.
 */

#pragma once

#include "types.h"

#include "camel/core/data/base.h"
#include "camel/core/rule_index.h"
#include "camel/core/slot.h"
#include "camel/core/source/ids.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::module {
class Module;
}

namespace camel::core::type {
class Type;
class FunctionType;
} // namespace camel::core::type

namespace camel::runtime {
class EnvTable;
class Program;
}

namespace camel::compile::gir {

/// The values a rule value was bound to, one per `with` parameter of the declaration, in the order
/// the declaration writes them: what a rule that declares `with` parameters is specialised by. They
/// are compile-time values, so they are part of the instance key, and the instance reads each from
/// a static slot (design principles 7.4, 7.5).
using RuleWithArguments = std::vector<camel::core::data::data_ptr_t>;

/// What came of instantiating one generic rule at one type tuple.
struct GenericRuleInstance {
    /// The tuple, in the order of the rule's type parameters.
    std::vector<camel::core::type::Type *> types;
    /// The tuple as the library writes it (`int`, `i32`, `f32[3]`), for the reports.
    std::string typeText;
    /// The `with` values this instance was made for, as the key they stand for, and as the library
    /// writes them for the reports. Empty when the rule declares no `with` parameter.
    std::string withKey;
    std::string withText;
    /// The values of the rule's `const` parameters the right side reads at build time, as the key
    /// they stand for, and as the library writes them (`k = 3`): part of the instance key beside
    /// the `with` values, so a right side whose `static loop` is unrolled at `k = 3` is one
    /// instance and the one at `k = 4` is another. Empty when the right side reads none.
    std::string boundKey;
    std::string boundText;
    /// False when no instance could be made, with `why` saying why. A failed instantiation is
    /// silent: nothing of what the compiler said about the types it was tried with is reported
    /// 
    bool made = false;
    std::string why;
    /// The instance itself, when it was made: its two sides and its condition, in one program of
    /// the context that is never released. The graphs are the instance's own, so two instances of
    /// one rule never share a writing.
    // program-holder-exempt: long-lived-cache -- the instance table lives for the context's
    // lifetime, and the context pins the instance's program (rule_templates.cpp).
    const camel::runtime::Program *program = nullptr;
    const camel::runtime::GCGraph *lhs   = nullptr;
    const camel::runtime::GCGraph *rhs   = nullptr;
    /// The function values of the instance's static areas, when the instance was published
    /// before its program had tables: the program's tables are attached when it takes them in,
    /// and `materializeDeferredRuleInstances` then makes the values with the table of each graph.
    std::shared_ptr<void> deferredFunctionValues;
    /// The function values of the cache bodies the instance's program loaded, which wait for the
    /// program's tables the same way (a `std::vector<GraphBlockDeferredFunctionValue>`); made in
    /// `materializeDeferredRuleInstances` after the tables are attached.
    std::shared_ptr<void> deferredGraphFunctionValues;
    /// The condition graph, null when the rule has none.
    const camel::runtime::GCGraph *when  = nullptr;
    /// The number of parameters of the condition, which is the arity of its node list.
    uint32_t whenArity = 0;
    /// For each capture port of the condition graph, in the order the captures were taken, the
    /// declaration identity (module key, name of the top-level value) of the value it stands for:
    /// the pair the rule value's captures answer, and the rule value the instance is made from must
    /// carry each of them. Empty when the condition captures no top-level value.
    std::vector<std::pair<std::string, std::string>> whenCaptureIdentities;
    /// How many ports each of the rule's own parameters takes on the instance's left side, in the
    /// order the declaration writes them: one for an ordinary parameter, and one per member for a
    /// pack parameter (`...xs: ...P`), whose run was expanded into that many ports when the
    /// instance was made. Empty for a rule that writes no pack (every parameter is one port); the
    /// readers of the instance's Match record and of a `when` call fall back to one port each.
    std::vector<uint32_t> paramPorts;

    /// The compile-time builder the right side was built with (`compile_graph_ptr_t`, a
    /// `shared_ptr<DraftGraphBuilder>`). Kept because a function value naming a graph is made from
    /// the callee's *builder*, not from its `GraphId`:
    /// `StaticFunction::create(const std::shared_ptr<DraftGraphBuilder> &graph, ...)`
    /// (include/camel/compile/gir/static_function.h#StaticFunction::create). The graphs are already the context's --
    /// `publish` encodes them into a pinned program -- so keeping this handle keeps nothing alive
    /// that would otherwise be released; it keeps the *name* a rewritten graph has to write down.
    std::shared_ptr<camel::compile::gir::DraftGraphBuilder> rhsBuilder;

    /// The engine's compiled rules for this instance, when an engine has asked for them: an opaque
    /// `std::shared_ptr<std::vector<camel::runtime::Rule>>` the rewrite module fills through
    /// `genericRuleInstanceCompiled` and reads in `instanceRules`. It is kept on the instance -- a
    /// deque element for the context's lifetime -- and filled once under the registry lock, so a
    /// second ask reads the first answer at the same address.
    std::shared_ptr<void> compiledRules;
};

/// One name the application site knows as a constant: a rule parameter the left side matched as a
/// constant (`const k: int`), or a value the caller already knows. The name is the one the right
/// side writes (`k`).
struct StaticBinding {
    std::string name;
    camel::core::data::data_ptr_t value;
    camel::core::type::Type *type = nullptr;
};

using StaticBindings = std::vector<StaticBinding>;

/// What a build can say about one `const` rule parameter whose value the right side reads at build
/// time: it found the value (`Found`), the application has no constant for it (`NotConstant`), or
/// the build could not read it (`Failed`). The two refusals are different facts: no constant is a
/// match that does not apply, and a failure is a build that could not make the instance.
enum class StaticBindingLookup {
    Found,
    NotConstant,
    Failed,
};

/// One `const` rule parameter the right side reads at build time: the name the right side writes,
/// the position of the parameter that writes it in the left side's ordinary list (`with` parameters
/// are not counted, matching the rule's parameter list and the match's constant slots), and the
/// type the left side declares for it.
struct StaticBindingSite {
    std::string name;
    uint32_t position                 = 0;
    camel::core::type::Type *declared = nullptr;
};

/// What a build answers for one site: the slot and type of the value it read, the type the binding
/// is declared with (`null` stands for the site's declared type), and, for a refusal, why.
struct StaticBindingAnswer {
    StaticBindingLookup lookup        = StaticBindingLookup::Failed;
    slot_t slot                       = 0;
    camel::core::type::Type *type     = nullptr;
    camel::core::type::Type *declared = nullptr;
    std::string why;
};

/// The build's answer for the sites where an application has its values. The application supplies
/// only this: the shared assembly in `rule_templates.cpp` looks the parameter up, converts the slot
/// to a compile-time datum, makes the instance, and reports a refusal. A caller reads its values
/// (`match.constant`, a graph node's constant) and answers one site; it does not build the bindings
/// or the instance itself.
using StaticBindingProvider = std::function<StaticBindingAnswer(const StaticBindingSite &site)>;

/// The instance of `ruleId` at `types`, with the `with` values and the matched `const` bindings
/// `bindings`: the right side is built with the bindings as known constants, through the same
/// evaluator and the same `static` expansion an ordinary marked step takes. The bindings are part
/// of the instance key: two asks with the same values answer one instance. `bindings` names the
/// rule's `const` parameters (the names `ruleStaticBindings` answers), each with the value the
/// left side matched.
size_t genericRuleInstanceBound(
    camel::core::context::Context &context, const camel::runtime::Program *program, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings);

const camel::compile::gir::GenericRuleInstance *genericRuleInstanceBoundByName(
    camel::core::context::Context &context, const camel::runtime::Program *program,
    std::string_view name, const std::vector<camel::core::type::Type *> &types,
    const RuleWithArguments &with, const StaticBindings &bindings, std::string &why);

/// The bound instance of `ruleId` at `types` and `with`, with each `const` value the rule's right
/// side reads answered by `provider`. This is the same instance the bindings overload makes and
/// the same assembly: the shared code finds the left side's parameter, asks the site, converts the
/// slot to a compile-time datum, and makes or refuses the instance. `program` is the program that
/// will run the instance, whose own table its function values take; null asks for the unexecuted
/// instance a check reads. `lookup` says which of those came about (`Found`, no constant at the
/// application, or a build failure); `why` says why an instance was not made; `instanceIndex`, when
/// asked for, is the place of the instance in this program's instances of the rule. An application
/// that knows its matched values supplies only the provider's answer.
const camel::compile::gir::GenericRuleInstance *genericRuleInstanceBound(
    camel::core::context::Context &context, const camel::runtime::Program *program, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindingProvider &provider, std::string &why, StaticBindingLookup *lookup = nullptr,
    size_t *instanceIndex = nullptr);

/// The same, for the rule `name` reaches: the first registered rule of that name, the rule a
/// by-name instance ask reaches. A rule the context does not hold, a provider that has no constant,
/// a value the build cannot convert, and an instance that was not made are answered by `lookup`
/// and `why`; a made instance without a right side is not an instance here.
const camel::compile::gir::GenericRuleInstance *genericRuleInstanceBoundByName(
    camel::core::context::Context &context, const camel::runtime::Program *program,
    std::string_view name, const std::vector<camel::core::type::Type *> &types,
    const RuleWithArguments &with, const StaticBindingProvider &provider, std::string &why,
    StaticBindingLookup *lookup = nullptr);

/// The names of a rule's `const` parameters whose values its right side reads at build time: what
/// the rule engine must bind (and hand to `genericRuleInstanceBound`) for a match. In the order
/// the declaration writes them; empty when the right side has no step that needs one, and the
/// ordinary `genericRuleInstance` is the ask.
std::vector<std::string> ruleStaticBindings(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types);

/// The same, for the rule `name` reaches: the first registered rule of that name, the rule the
/// by-name instance asks reach. Empty when no rule has that name.
std::vector<std::string>
ruleStaticBindings(camel::core::context::Context &context, std::string_view name);

/// The datum a constant slot holds, read by its type. A scalar slot is its value; a tuple slot is
/// the object, copied into the compile-time shape so a right side that walks `indices ts` reads the
/// same elements the match found. Null when the type holds no datum this build can key by.
camel::core::data::data_ptr_t dataOfConstantSlot(slot_t slot, camel::core::type::Type *type);

/// The value a match's constant slot stands for, as the compile-time datum a bound instance is
/// keyed by and reads from a static slot. The kinds are the ones a rule's `const` parameter can
/// hold; anything else has no datum, and the application that would bind it is abandoned.
camel::core::data::data_ptr_t
dataOfMatchedConstant(const std::pair<slot_t, camel::core::type::Type *> &constant);

/// The head a rule declaration wrote, as the program that files the rule resolved it: the spelling,
/// the operand count it was written at, and whether that spelling is an operator token. For a token
/// `operatorUris` names the operators the spelling can mean; for a call it is the name and the
/// operator groups the name resolved to, the word a call root is filed under. A law over a
/// parameter that is a function writes that parameter's name here, so the match site can read a
/// node's operands through the parameter's signature.
struct GenericRuleHead {
    std::string head;
    uint32_t arity    = 0;
    bool operatorHead = false;
    std::vector<std::string> operatorUris;
    /// Where the left side writes a pack's spread (`graph.cn.md` 3.1), as the parser read it and
    /// the rule index filed it: the same `RulePackSite` the index stores, with the operators its
    /// head names resolved (empty for a call of a function). A pack the left side never spreads is
    /// the empty run: everything is empty.
    camel::core::RulePackSite packSite;
};

/// The templates of one rule: the declaration a program instantiates. The instances a program
/// makes from them, and their compiled rules, belong to that program and are kept beside the rule
/// table, not on this entry.
struct GenericRuleEntry {
    /// The rule's name, as the declaration writes it.
    std::string name;
    /// The module that declares the rule, as the program's table set keys it: the module whose
    /// table each program takes for an instance of the rule.
    std::string moduleKey;
    /// The head the declaration wrote and the program resolved, or the empty head when the program
    /// that builds the module did not record one. A generic rule's engine instance is filed at the
    /// match site by this head, so a reader that needs a root bucket or a call root needs it known.
    GenericRuleHead head;
    bool headKnown = false;
    /// The type parameters of the rule's head, in the order the head writes them (`<T>`,
    /// `<T, U>`): the arity of a tuple an instance is made at, and the names a condition's type
    /// arguments are bound to. Empty when the entry is not a generic rule's.
    std::vector<std::string> typeParams;
    /// The `with` parameters of the rule's head, in the order they are written: the names of the
    /// values a rule value carries, and the `constas` parameters every function of the declaration
    /// takes. Empty when the rule declares none.
    std::vector<std::string> withParams;
    /// The templates: `GenericTemplate`s of `name__lhs`, `name__rhs`, and `name__when` when the
    /// rule has a condition (null otherwise). Opaque here; the compile side owns their type.
    std::shared_ptr<void> lhs;
    std::shared_ptr<void> rhs;
    std::shared_ptr<void> when;
    /// Whether `lhs`/`rhs`/`when` are templates (`GenericTemplate`, instantiated per type tuple and
    /// per binding) or the graphs the declaration already is (a `DraftGraphBuilder`, one side). The
    /// two are both held as `void` here, and a reader that wants a side's compiled signature has to
    /// know which it is looking at.
    ///
    /// A rule normally has all three the same: a generic rule's sides are templates, an ordinary
    /// rule's sides are graphs. One mixed form exists: a rule whose head declares no type parameter
    /// and no `with` parameter, whose right side reads a matched `const` parameter under a `static`
    /// step. Its left side and its condition stay the graphs the declaration built (the left side
    /// matches the parameter as a node, and a node is what the condition reads), and its right side
    /// is a template, instantiated at each application with the matched value bound as a
    /// compile-time constant (`genericRuleInstanceBound`).
    bool lhsTemplate  = true;
    bool rhsTemplate  = true;
    bool whenTemplate = true;
    /// Whether every side is a template: the generic rule and the ordinary rule of the shapes
    /// above. Kept for the readers of a side's compiled signature.
    bool genericSides = false;
    /// The names of the rule's `const` parameters the right side reads at build time: the `constas`
    /// parameters of the right side's `with` parameters are not among them, and the left side
    /// writes the same rule parameters as ordinary parameters. In the order the declaration writes
    /// them. `ruleStaticBindings` answers these, and `genericRuleInstanceBound` takes one value per
    /// name.
    std::vector<std::string> boundParams;
    /// The builder that holds the templates: an instance is built where the rule was declared,
    /// never in the program that matches it.
    void *owner = nullptr;
    /// Where the rule is written, in the source of the module that declared it: the maker call of
    /// the declaration, which a report about the rule can point at from anywhere (`EffectInRule
    /// Condition` names it beside the effect, whose own position the instance has).
    camel::source::origin_id_t where = camel::source::kInvalidOriginId;
    /// Whether the module that declares the rule marks one of its types with the standard
    /// `#ruleset` tag: a rule set's sides answer the transform's value and its derivative, two
    /// types by design, so the result-type check does not apply. Read from the module's
    /// construction tree before its body is built and kept on the entry from registration.
    bool ruleSet = false;
    /// Whether a result-type refusal was already reported for this rule at an instance
    /// (`RuleSidesResultTypeMismatch`); one report for the rule, not one per tuple tried.
    mutable bool resultTypeReported = false;
};

/// What a rule's condition says about one type tuple at compile time.
enum class RuleConditionAt {
    /// The condition holds for the tuple, whatever the values are: the tuple is an instance of
    /// the law. A condition that reads only types (`is_float::<T>()`) answers this.
    Holds,
    /// The condition is false for the tuple: the law is not written for it, and the tuple is not
    /// an instance. A conjunction whose type-level part is false answers this without looking at
    /// the value-level part (`is_float::<T>() && combineSameSign(c1, c2)` at `T = int`).
    Fails,
    /// The condition's type-level part holds, but the rest of it reads values: the tuple is an
    /// instance whose condition depends on what it matches (`combineSameSign(c1, c2)`), and
    /// whether it fires is measured sample by sample, as it is for an ordinary conditional rule.
    ValueDependent,
    /// The condition could not be asked at all (`why` says why: the builder that declared the
    /// rule is gone, or the condition is written in a way the compiler cannot evaluate). The
    /// tuple is kept: a condition the check cannot answer must not take an instance away.
    Unknown,
};

/// What the condition of the generic rule `ruleId` says about `types`, asked at compile time,
/// where the rule was declared. A rule without a condition holds for every tuple. A generic
/// predicate the condition calls is instantiated in the module that declared the rule, which is
/// the module-level build state an instance's ask also enters, so the verdict takes the registry
/// lock (`RuleRegistry::mutex`) and runs on the asking thread, never beside an instance's ask.
RuleConditionAt ruleConditionAt(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, std::string &why);

/// The types the operator groups registered (OperatorTable::allRegisteredTypes): the candidate set
/// `check` enumerates the instances of a generic rule over when it is given no program. Built when
/// it is asked for, from the declarations the loaded modules made.
std::vector<camel::core::type::Type *> ruleInstanceTypes(camel::core::context::Context &context);

/// The rules the context has registered, in the order they were registered: `ruleId - 1` indexes
/// it. Rules are registered while a library is compiled and live as long as the context, which is
/// what lets a rule value keep only an id.
std::vector<std::shared_ptr<GenericRuleEntry>> &
genericRuleTable(camel::core::context::Context &context);

/// The rule registered under `ruleId`, or null when nothing is registered under it. An ordinary
/// rule's value keeps 0, so no rule is ever registered under it.
GenericRuleEntry *genericRuleEntry(camel::core::context::Context &context, uint64_t ruleId);

/// Gives the rule instances `program` published before it had tables their program's tables, then
/// makes their function values: each value takes the table of the graph that holds its graph, and
/// the instance's deferred set is released. `program` must have attached its tables.
void materializeDeferredRuleInstances(
    camel::core::context::Context &context, const camel::runtime::Program &program);

/// The instance of `ruleId` that `program` made at the place `index`, or null when that program has
/// no such instance. An instance is the using program's own: a second program that asks the same
/// rule gets an instance with its own table, never the first program's.
const GenericRuleInstance *genericRuleInstanceAt(
    camel::core::context::Context &context, const camel::runtime::Program *program, uint64_t ruleId,
    size_t index);

/// The engine's compiled rules for the instance `program` made of `ruleId` at `index`, made by
/// `build` on the first ask and kept on the instance (`GenericRuleInstance::compiledRules`).
/// Answers null when the program has no instance at `index`.
///
/// Two workers of the scheduler run two chains of one program at once, and both can reach this
/// ask for the same rule at the same types: `rewrite`, `run`, `saturate`, `extract`, `matches`,
/// `apply` and `why_not` are native operators, so two rounds of an `each` or two independent calls
/// of a function can apply one rule set to one program on two workers at once. The instance and
/// its compiled rules belong to the program, not to the ask, so the ask takes the registry lock
/// (`RuleRegistry::mutex`), `build` runs inside it once, and the second worker reads the first
/// answer. `build` may ask the registry again on the same thread -- a nested ask runs inside the
/// recursive lock -- but must not wait on another worker.
///
/// What runs under the lock is static: instantiating the rule's templates, encoding the instance's
/// graphs into its program, evaluating a rule's condition at the types it was instantiated for,
/// and the engine's compile of the instance's rules. Each runs on the asking thread; none hands
/// work to another worker. A predicate a condition calls is folded by `ConstantEvaluator`, whose
/// operator calls are `invokeOperatorKernel` on the same thread, and the engine's compile reads
/// the instance's graphs. So a worker holding the lock never waits for a worker that needs it.
/// A condition verdict asked on its own (`ruleConditionAt`) takes the same lock, so it never
/// enters the module's build state beside this ask.
std::shared_ptr<void> genericRuleInstanceCompiled(
    camel::core::context::Context &context, const camel::runtime::Program *program, uint64_t ruleId,
    size_t index, const std::function<std::shared_ptr<void>()> &build);

/// The types a rule declaration compiled to, read off the sides the compiler registered for it:
/// `parameterTypes` is the type of each of the rule's parameters, in the order the declaration
/// writes them, and `condition` is its condition's compiled signature -- null when the rule has no
/// condition.
///
/// This is the answer the rule index files (`camel/core/rule_index.h`): a rule's parameter types are
/// *types*, and the declaration's text is not one -- two spellings of one type would read as two
/// laws, and two types spelled alike would read as one. The compiled signatures are the only truth
/// about them, and they exist here, on the sides the maker registered.
///
/// `rule` is the name the declaration gives itself. The table is walked for it, and the **last**
/// entry of that name answers: the index files a module's rules right after the module's body is
/// built (`program.cpp`), so the rule being filed is the one registered last, and a rule name two
/// modules share (a ruleset a case shadows) is answered by the module under build rather than by
/// the one it shadows.
///
/// Answers false when this context holds no such rule -- neither out parameter is written then,
/// because an empty list would read as "a rule with no parameters", and the caller must not be
/// handed one answer for two facts.
bool compiledRuleTypes(
    camel::core::context::Context &context, std::string_view rule,
    std::vector<const camel::core::type::Type *> &parameterTypes,
    const camel::core::type::FunctionType *&condition);

/// The same answer for the rule registered under `ruleId`, not for a name: a rule name two modules
/// of the context share (a ruleset a case shadows) is still answered for the rule the value holds.
/// The parameter types stand in the order the declaration writes them, and `condition` is the
/// condition's compiled signature, null when the rule has none. Answers false when the context
/// holds no such rule or its left side has no signature; neither out parameter is written then.
bool ruleParameterTypes(
    camel::core::context::Context &context, uint64_t ruleId,
    std::vector<const camel::core::type::Type *> &parameterTypes,
    const camel::core::type::FunctionType *&condition);

/// The left side's compiled signature and the condition's, for the rule registered under `ruleId`.
/// The left side is the function the declaration's parameters and the pattern's result build; its
/// parameter types are the rule's parameter types and its exit type is the type the matched node
/// has. Answers false when the context holds no such rule or the left side has no signature;
/// neither out parameter is written then.
bool ruleLhsSignature(
    camel::core::context::Context &context, uint64_t ruleId,
    const camel::core::type::FunctionType *&lhs, const camel::core::type::FunctionType *&condition);

/// The rule a module declares under `name`: the entry whose module key is `moduleKey` and whose
/// name is `name`, or null when this context holds no such rule. A rule's value names its
/// declaration this way -- the module key and the name the declaration writes -- so a rule value
/// built in any program reaches the entry of the table of the program it runs in, and no rule
/// table number has to be written into a graph.
GenericRuleEntry *genericRuleEntryOfDeclared(
    camel::core::context::Context &context, std::string_view moduleKey, std::string_view name);

/// The id of that rule, or 0 when this context holds no such rule: what the rule value a maker
/// builds keeps (`genericRuleKernel`), resolved in the program that runs it.
uint64_t declaredRuleId(
    camel::core::context::Context &context, std::string_view moduleKey, std::string_view name);

/// The head attached to the rule registered under `ruleId`, whether the declaration wrote an
/// operator token or a call, and the operator URIs its root is filed under. Answers false when the
/// context holds no such rule or the program that built it recorded no head.
bool ruleHead(camel::core::context::Context &context, uint64_t ruleId, GenericRuleHead &head);

/// The types of the node a generic rule is matched at: what it evaluates to, the operands the
/// operator or call takes (its callee excluded), and its callee's value type for a call or function
/// node. A node's operands and result are the types its matched subexpressions have; a call to a
/// rule parameter has the parameter's function type at the operand positions, so the parameter's
/// signature is how a law over `fold` or `unfold` reads a node.
struct RuleNodeSite {
    /// How the node is written: 0 = other/unknown, 1 = call or function (arguments), 2 = aggregate
    /// construction (tuple, members without the template), 3 = operator (operands).
    uint8_t kind = 0;
    std::vector<camel::core::type::Type *> operands;
    /// The sites of the operands this node is written with, in the order of `operands`; each
    /// carries its own operand sites down the pack's path. Built only for a rule that writes a
    /// pack spread, and only as deep as that rule's `RulePackSite::path` reads.
    std::vector<RuleNodeSite> sites;
};
struct RuleNodeTypes {
    camel::core::type::Type *result = nullptr;
    std::vector<camel::core::type::Type *> operands;
    camel::core::type::Type *callee = nullptr;
    /// The root node's own shape and operand sites, so a pack written in an argument list or
    /// tuple reads that list's actual members (`graph.cn.md` 3.1): `h(...xs) + 1` takes the run
    /// from the arguments of the `h` call at operand 0, `(a, ...xs)` from the tuple's members,
    /// and a spread deeper than that is reached by walking `RuleNodeSite::sites` along the
    /// declaration's `RulePackSite::path`. Empty for a rule that writes no pack spread.
    RuleNodeSite root;
};

/// The type tuples at which the generic rule `ruleId` can be instantiated at a node with `node`'s
/// types, in the order the rule's type parameters are declared. The solver reads the left side's
/// signature: it unifies the pattern's result type with the node's result and, when the head names
/// a function-typed parameter, the parameter's operand and result types with the node's own. The
/// parameters still unbound are drawn from the node's types and their components (array elements,
/// tuple fields, function parts), then the declaration's type-level condition is asked; a tuple
/// whose condition fails is not an instance. The concrete matcher still decides whether an instance
/// matches the node -- this solver never reads a value.
///
/// Answers false, with `unsupported` naming the rule and its shape, when the rule's head or left
/// signature is not known or a type parameter cannot be solved from the node's signature. An empty
/// tuple list with true is a sound answer: no type tuple this node supplies is an instance, not a
/// shape the solver cannot read.
bool ruleNodeTypeTuples(
    camel::core::context::Context &context, uint64_t ruleId, const RuleNodeTypes &node,
    std::vector<std::vector<camel::core::type::Type *>> &tuples, std::string &unsupported);

/// Registers the templates of one generic rule and answers the id its value keeps: ids start at 1,
/// and 0 means "not a generic rule" everywhere. `owner` is the builder the templates belong to,
/// `typeParams` the type parameters of the rule's head, and `withParams` the names of its `with`
/// parameters.
///
/// `lhsTemplate`/`rhsTemplate`/`whenTemplate` say which sides are templates (`GenericTemplate`) and
/// which are the graphs the declaration already built (`DraftGraphBuilder`): a generic rule has all
/// three, an ordinary rule has none (`registerMonomorphicRule`), and a rule whose right side reads
/// a matched `const` parameter under a `static` step has a template right side and ordinary left
/// and condition sides (`false, true, false`). The `constas` parameters of the right side's
/// template beyond the rule's `with` parameters are its bound names
/// (`GenericRuleEntry::boundParams`).
///
/// `head`, when given, is the head the declaration wrote as the program resolved it
/// (`fileRuleHeads` resolves it, `resolvedRuleHeads`): the entry is registered with its head known
/// from the moment it exists, the same in every program that loads the module. A rule the
/// declaration names has its head given; a rule no declaration names has none.
uint64_t registerGenericRule(
    camel::core::context::Context &context, void *owner, std::string name,
    std::vector<std::string> typeParams, std::vector<std::string> withParams,
    const std::shared_ptr<void> &lhs, const std::shared_ptr<void> &rhs,
    const std::shared_ptr<void> &when, bool lhsTemplate = true, bool rhsTemplate = true,
    bool whenTemplate = true, std::string moduleKey = {}, const GenericRuleHead *head = nullptr);

/// Register a rule whose head declares **no** type parameters: one law, one instance, made from the
/// two graphs the declaration already built. `lhs`/`rhs`/`when` are the sides' builders
/// (`compile_graph_ptr_t`, `DraftGraphBuilder`), not templates -- there is nothing to instantiate, so
/// `genericRuleInstance` answers this rule's only instance for every tuple it is asked about.
///
/// Kept beside `registerGenericRule` rather than inside it because the two differ in what a side is:
/// a template is instantiated per type tuple, a graph is already the instance. The rule value the
/// declaration makes is untouched -- it keeps id 0 and the function values it held -- so an ordinary
/// rule stays an ordinary rule for the rewrite engines; only the table of templates grows.
uint64_t registerMonomorphicRule(
    camel::core::context::Context &context, void *owner, std::string name,
    const std::shared_ptr<void> &lhs, const std::shared_ptr<void> &rhs,
    const std::shared_ptr<void> &when, std::string moduleKey = {},
    const GenericRuleHead *head = nullptr);

/// The place, in `program`'s `instances` of the rule, of the instance of `ruleId` at `types` with
/// the `with` values `with`: the pair is instantiated once per program and kept, and asking twice
/// for the same program answers the same place. Another program gets its own instance with its
/// own table. `program` may be null for a check, whose instance is not executed; such an instance
/// must not be handed to an engine. The attempt never reports a diagnostic — read the instance
/// with `genericRuleInstanceAt` for whether it was made and why not — so a type the rule cannot be
/// written for costs nothing but the attempt. The program's instances may grow during the call:
/// read the place from `genericRuleInstanceAt` again.
size_t genericRuleInstance(
    camel::core::context::Context &context, const camel::runtime::Program *program, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with);

/// The instance of the rule *named* `name`, at `types` and with the `with` values `with`, for
/// `program`.
///
/// A transform that reaches a rule through the index has the rule's name, never the id the context
/// files it under: a family answers a name (`camel/core/forward.h#RuleFamily`), because a name is
/// what a ruleset module writes, and the id is the compiler's own bookkeeping. This is that walk,
/// in one place, so a transform that runs no rule itself -- `transpose` -- can still read the
/// rule's instantiated right side instead of writing the law again in C++.
///
/// Nothing is instantiated twice: the walk only finds the id, and `genericRuleInstance` is what
/// decides whether the pair is new. That is why this asks it rather than reaching into the entry
/// itself -- the cache and the one place an instance is made both stay where they were.
///
/// Answers null when the name names no rule of this context (the index can name a rule the loaded
/// modules never declared) or when the instance did not come about (the rule is not written for the
/// tuple); `why` says which, and the instance says why it could not be made.
const GenericRuleInstance *genericRuleInstanceByName(
    camel::core::context::Context &context, const camel::runtime::Program *program,
    std::string_view name, const std::vector<camel::core::type::Type *> &types,
    const RuleWithArguments &with, std::string &why);

} // namespace camel::compile::gir
