// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Values with several writings (docs/design/graph-model/storage.cn.md 5): the equivalences asserted
 * between the nodes of one graph, and the classes they make.
 *
 * A node already is a value; several writings are several nodes declared equivalent. What is
 * stored of a graph is the log of the equivalences (WritingUnion), nothing else; the classes
 * are derived from it, by WritingStore, whenever a draft needs them.
 *
 * An equivalence holds under the permissions it names (`perms`, 3.4): a rule that reassociates a
 * sum needs the numeric permission of that, an exact one needs none. The classes are therefore
 * kept per context, a set of permissions: the layer of a context S joins the nodes of every
 * equivalence whose permissions are within S. A node is looked at in the context of its own
 * permissions. A graph has few contexts (the default one, a block that grants more), at most
 * kMaxLayers.
 *
 * Order is part of the result: the root of a class is its smallest node, the members are listed
 * ascending, and nothing here depends on the order of a hash table.
 */

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/core/source/ids.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::core::context {
class Context;
}

class Function;

namespace camel::runtime {

class GraphTransaction;

/// Told which nodes change class when two classes join (the nodes of the smaller class).
class WritingObserver {
  public:
    virtual ~WritingObserver() = default;
    virtual void
    joined(camel::core::sem::PermissionMask context, std::span<const gc_node_ref_t> moved) = 0;
};

class WritingStore {
  public:
    static constexpr size_t kMaxLayers = 4;

    WritingStore() = default;
    /// The classes of a log.
    explicit WritingStore(std::span<const WritingUnion> log);

    /// Asserts that `a` and `b` are the same value in every context that has `perms`. Returns
    /// true when that changed the classes of the context `perms`.
    bool merge(
        gc_node_ref_t a, gc_node_ref_t b, camel::core::sem::PermissionMask perms = 0,
        uint16_t rule = 0, uint8_t flags = 0, WritingObserver *observer = nullptr);

    /// The smallest node of the class of `node` in the context `context`.
    gc_node_ref_t find(camel::core::sem::PermissionMask context, gc_node_ref_t node);
    /// A node of the class that stays the same until the class joins another: for keys that
    /// name a class (find gives the smallest node, which changes less often but costs a lookup).
    gc_node_ref_t canon(camel::core::sem::PermissionMask context, gc_node_ref_t node);
    /// The nodes of the class ascending; empty for a node alone in its class.
    std::span<const gc_node_ref_t>
    members(camel::core::sem::PermissionMask context, gc_node_ref_t node);
    bool same(camel::core::sem::PermissionMask context, gc_node_ref_t a, gc_node_ref_t b) {
        return find(context, a) == find(context, b);
    }
    /// True when no equivalence was asserted.
    bool empty() const { return log_.empty(); }
    std::span<const WritingUnion> log() const { return log_; }
    /// Drops every equivalence asserted after the first `size`, and the classes it made: the log is
    /// the whole truth, so the layers are replayed from the log that is left. A saturation round
    /// that is taken back needs this -- its merges are not in the draft's journal, and a class that
    /// named a node the round is about to lose would be a class of nothing.
    void rollbackTo(size_t size);
    /// The contexts that have a layer, ascending.
    std::vector<camel::core::sem::PermissionMask> contexts() const;
    /// The roots of the classes of more than one node in the context, ascending.
    std::vector<gc_node_ref_t> classRoots(camel::core::sem::PermissionMask context);

  private:
    struct Layer {
        camel::core::sem::PermissionMask context = 0;
        // Union by size; `smallest` is read at the root of a class.
        std::vector<gc_node_ref_t> parent;
        std::vector<gc_node_ref_t> size;
        std::vector<gc_node_ref_t> smallest;
        // root -> members; a node alone in its class has no entry. The smaller list is appended
        // to the larger when classes join, so a list is sorted when it is asked for.
        struct Members {
            std::vector<gc_node_ref_t> nodes;
            bool sorted = true;
        };
        std::unordered_map<gc_node_ref_t, Members> members;
    };
    Layer &layer(camel::core::sem::PermissionMask context);
    static gc_node_ref_t findIn(Layer &layer, gc_node_ref_t node);
    static void ensure(Layer &layer, gc_node_ref_t node);
    static bool unionIn(Layer &layer, gc_node_ref_t a, gc_node_ref_t b, WritingObserver *observer);

    std::vector<WritingUnion> log_;
    // Ascending by context.
    std::vector<Layer> layers_;
};

/// What a cost model may look at: the draft, and the context for the facts about the program
/// (a back end's model reads the shapes there).
struct CostContext {
    const GraphTransaction &transaction;
    camel::core::context::Context *context = nullptr;
};

/// What one node of a writing costs (graph store design 3.6, design principles 11.2). `nodeCost`
/// is the price of that node alone, with no cost of the values it reads: a target library states
/// what one run of an operator costs, and the engine accounts for a choice by summing the price
/// of every selected, reachable node once. The kernel only defines this interface: the price
/// itself is the target library's, supplied as a function value (`rewrite::extract cost=...`),
/// and no model of the kernel's own is registered or consulted by name.
class CostModel {
  public:
    virtual ~CostModel() = default;
    /// The price of one run of `node`, positive, excluding what its inputs cost.
    virtual double nodeCost(const CostContext &context, gc_node_ref_t node) const = 0;
};

// There is no cost model in the kernel: no table of them by name, no built-in that judges a
// writing dear, and no name the pipeline extracts by. What a writing costs is the cost function
// the target library supplies (`CostModel` above, called with the cost a caller passed), and the
// kernel only asks it for the choice.

/// A term of a rule (rewrite design 2.2, 2.3). On the left it is matched against the writings
/// of the values; on the right it is built. A variable stands for a value (the same variable
/// twice: the same value); `constOnly` ones only match a value that has a constant writing, and
/// `type` is the type the parameter was declared with, so a `const c: T` reads only a constant
/// the type of the pattern accepts (rewrite design 2 (second version) 1: the matcher checks the
/// declared type, and no rule guards `isI32`-style).
/// One access a rule side's value or statement makes, as the side graph names it: the operand
/// index of the resource handle and the access mode (read 1, write 2, read-modify-write or atomic
/// 3). A side names a resource by an operand of the side's own graph, and two sides spell the same
/// resource as the same operand index, so the driver can order the statements a right side writes
/// against the statements both sides keep without the draft's effect facts.
struct PatternAccess {
    uint32_t resource = 0;
    uint8_t mode      = 0;

    bool operator==(const PatternAccess &) const = default;
};

struct Pattern {
    enum class Kind : uint8_t { Var, Constant, Op, Compute, Segment, Call, Bind };
    Kind kind                = Kind::Var;
    uint32_t var             = 0;
    bool constOnly           = false;
    /// Call (a right side, or a left side that matches a call): `args[0]` is the callee pattern,
    /// a function value; the rest are its arguments. `staticCall` says the call is expanded when
    /// the right side is built.
    bool staticCall          = false;
    /// Bind (a right side building a closure or a partial application): the function graph the
    /// value closes over, and as `args` the captures in the order that graph's captured ports take.
    GraphId bindTarget = kInvalidGraphId;
    /// The graph `bindTarget` names: an instance's graphs live in the program the rule was
    /// published in, which is not always the program the rewrite edits. The owner resolved it
    /// where the rule was compiled.
    const GCGraph *bindGraph = nullptr;
    camel::core::OperId oper = camel::core::kNoOper;
    // Constant: the bits and the type; Var, Op, Compute: the type of the value (null: any type).
    // `value` is mutable because the patterns of a rule are compiled once and a collection during
    // a rule condition (a safepoint) can move the constant it holds.
    mutable slot_t value          = 0;
    camel::core::type::Type *type = nullptr;
    std::vector<Pattern> args;
    // Compute (right side only): the constant it is, from the constants of its arguments.
    std::function<slot_t(std::span<const slot_t>)> compute;
    // Segment (statement block, principle 11.2): `args[0]` is the block's value, `statements` the
    // statements written before it in writing order. A statement pattern carries the accesses of
    // the side's statement, and `args[0]` the accesses of the value, so a right side's new
    // statements can be ordered against the kept ones.
    std::vector<Pattern> statements;
    /// Segment of a right side: one entry per statement, the index of the left-side statement the
    /// two sides keep as the same anchor, or -1 for a statement only the right side writes.
    std::vector<int32_t> anchorOf;
    std::vector<PatternAccess> accesses;
};
Pattern patVar(uint32_t var, camel::core::type::Type *type = nullptr);
Pattern patConst(uint32_t var, camel::core::type::Type *type = nullptr);
Pattern patLiteral(slot_t value, camel::core::type::Type *type);
Pattern
patOp(camel::core::OperId oper, std::vector<Pattern> args, camel::core::type::Type *type = nullptr);
Pattern patCompute(
    camel::core::type::Type *type, std::function<slot_t(std::span<const slot_t>)> compute,
    std::vector<Pattern> args);
Pattern patCall(std::vector<Pattern> args, camel::core::type::Type *type, bool staticCall = false);
Pattern patBind(
    GraphId target, const GCGraph *graph, std::vector<Pattern> captures,
    camel::core::type::Type *type);

class DraftWritings;

/// The classes of a graph in the state with several writings: what a dump draws. Everything here
/// is read, never written: the classes come from a decoded copy of the graph, which is dropped
/// again. Nothing here says what a writing costs or which one extraction would take: that
/// judgement is the target library's (`CostModel`), and a dump that named a cost would be naming
/// a model the kernel does not have.
struct GraphWritings {
    /// One entry per value that has more than one writing, by ascending smallest writing.
    struct Value {
        /// The smallest writing of the value (the class's root).
        gc_node_ref_t root = kInvalidNodeRef;
        /// Every writing of the value, ascending.
        std::vector<gc_node_ref_t> writings;
    };
    std::vector<Value> values;
    /// For a node that is a writing of one of `values`, its index in `values`.
    std::unordered_map<gc_node_ref_t, size_t> valueOf;
    /// Every node of the graph (the values with one writing too): the smallest writing of the
    /// value it is a writing of.
    std::unordered_map<gc_node_ref_t, gc_node_ref_t> nodes;
    bool empty() const { return values.empty(); }
};

/// The classes of `graph` (a graph of `program` in the state with several writings), read without
/// editing the program: an executable graph, or a graph whose draft cannot be decoded, has no
/// classes and gives an empty result.
GraphWritings graphWritings(
    const Program &program, const GCGraph *graph,
    camel::core::context::Context *context = nullptr);

/// What a cost model makes of the writings of a draft: which value every living node is a writing
/// of, and which writing the extraction would take for it (graph store design 3.6). The initial
/// choice is the bottom-up tree cost `extract` has always used; the shared-cost improvement then
/// visits the values with several writings in canonical order and keeps a change only when the
/// graph total decreases, so the chosen writings and the graph total are one answer read from one
/// place, never guessed a second time. A writing that reads its own value is never chosen: the
/// extraction design has a writing cost more than every value it reads, so the writing of a value
/// does not read that value, and neither the tree cost nor the graph total may take one.
struct WritingChoice {
    /// Per node slot, the root of the class the node is a writing of (kInvalidNodeRef: no such
    /// node alive).
    std::vector<gc_node_ref_t> classOf;
    /// Per node slot, 1 when the value of the node has more than one writing.
    std::vector<uint8_t> multi;
    /// Per node slot, the writing chosen for the class of the node (kInvalidNodeRef: no writing
    /// of that value is known to finish, e.g. every one of them reads the value itself).
    std::vector<gc_node_ref_t> chosen;
    /// Per node slot, the tree cost of the chosen writing, from the initial bottom-up pass
    /// (infinity when none is known). The extraction's own measure is the graph total; the
    /// selected writings are `chosen`.
    std::vector<double> cost;
    /// Per node slot, the price of the writing itself, apart from what it reads.
    std::vector<double> own;
};

/// Thrown when a step of a rule's right side cannot be done -- a computed constant whose operator
/// faults, or a `static` step that cannot be expanded or folded: the rule is not applied at that
/// match, and the message is the reason `why_not` reports.
class RuleSkipped : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

/// The terms an associative-commutative left side read but did not name, and the one variable of
/// the left side that stands for them (rewrite design 6): the matcher reads `a + b + c` as the
/// multiset of its terms, so a pattern that names fewer terms than the program wrote leaves the
/// rest to a variable instead of forcing the program into a shape it does not have.
struct MatchRemainder {
    /// The variable that takes the terms no pattern term matched; `set` is false when the left
    /// side named every term and `terms` is empty.
    bool set     = false;
    uint32_t var = 0;
    /// The operator the terms are terms of: the right side builds their chain with it.
    uint32_t oper = 0;
    /// The terms, ascending by identity.
    std::vector<gc_node_ref_t> terms;
};

/// What a match of a rule's left side found: the value each variable stands for.
struct Match {
    DraftWritings &writings;
    gc_node_ref_t root = kInvalidNodeRef;
    std::span<const gc_node_ref_t> vars;
    /// What the variable `remainder.var` stands for: the chain of the terms the left side did not
    /// name, built with `remainder.oper`. Reading it in the condition or the right side is what
    /// keeps a law from dropping a term (the engine refuses a match that would drop an effect,
    /// design principles 11.1).
    MatchRemainder remainder;
    /// The nodes the left side's statements matched, in left-side writing order (a statement
    /// block's segment, principle 11.2); empty for an expression rule. A right-side anchor names
    /// its node by its index in this list.
    std::span<const gc_node_ref_t> segment;
    /// The rule's parameter names, in the order of `vars`, when a right side is built or judged:
    /// a matched value the right side reads at application time is named by this for a `why_not`.
    std::span<const std::string> paramNames;
    /// The constant a variable's value has, if it has one.
    std::optional<std::pair<slot_t, camel::core::type::Type *>> constant(uint32_t var) const;
};

/// What an action rule's block answered (graph-editing README 16.1): whether the block ran to its
/// value, and the node that value is a new writing of the matched root; or that it did not, and
/// one short reason. A dropped application is undone to the savepoint the engine took before the
/// block ran, and the rule is treated as one that did not match there.
struct RuleActionOutcome {
    bool ok             = false;
    gc_node_ref_t value = kInvalidNodeRef;
    std::string reason;
};

/// The types a node has at the place a generic rule is matched: what it evaluates to, the operands
/// its operator or call takes (the callee is not one of them), and the callee's value type. The
/// engine hands these to the materializer of a generic rule descriptor; the materializer derives
/// the concrete instances that can match a node of these types, and the concrete matcher still
/// decides whether one does. A node whose operand or result type the materializer cannot read is
/// not matched by an instance of that shape.
struct RuleNodeSite {
    /// How the node is written: 0 = other/unknown, 1 = call or function (arguments), 2 = aggregate
    /// construction (tuple, members without the template), 3 = operator (operands).
    uint8_t kind = 0;
    /// The operator the node is, by its id rather than its written name; `kNoOper` when the node is
    /// a call or anything else that is no operator.
    camel::core::OperId oper = camel::core::kNoOper;
    std::vector<camel::core::type::Type *> operands;
    /// The sites of the operands this node is written with, in the order of `operands`: a pack
    /// spread deeper than one operand below the root is reached by walking these along the
    /// declaration's `RulePackSite::path`. Built only for a rule that writes a pack spread, and
    /// only as deep as that path reads; empty otherwise.
    std::vector<RuleNodeSite> sites;
};
struct RuleNodeTypes {
    camel::core::type::Type *result = nullptr;
    std::vector<camel::core::type::Type *> operands;
    camel::core::type::Type *callee = nullptr;
    /// The root node's own shape and operand sites, so a pack written in an argument list or
    /// tuple reads that list's actual members (`graph.cn.md` 3.1): `h(...xs) + 1` takes the run
    /// from the arguments of the `h` call at operand 0, `(a, ...xs)` from the tuple's members, and
    /// a spread deeper than that is reached down the same chain of sites. Empty for a rule that
    /// writes no pack spread.
    RuleNodeSite root;
};

struct RuleBatch;

/// `lhs => rhs`: whenever the left side matches, the right side is another writing of the value
/// of the node it matched. `needs` is the numeric permissions the value must have (the
/// policy's and the node's). A rule that holds both ways is two rules.
struct Rule {
    std::string name;
    uint16_t id                            = 0;
    camel::core::sem::PermissionMask needs = camel::core::sem::kNoPermissions;
    Pattern lhs;
    Pattern rhs;
    std::function<bool(const Match &)> when;
    /// The block of an action rule (`x => edit { … }`, graph-editing README 16): the engine runs
    /// it over the draft, in place of building `rhs`. It answers the node the matched value became,
    /// or that the application is dropped and why. Absent on every rule that is not an action rule.
    std::function<RuleActionOutcome(const Match &)> action;
    /// The rule comes from a `<=>`: it holds both ways, which only a saturation can use.
    bool twoWay = false;
    /// The rule's own parameters, for the value a metric reads: the type of each and whether it is
    /// `const`; the generic flag says whether a handle or the actual value stands for the parameter
    /// in `Match<rules>` (graph-editing design 2.11).
    std::vector<camel::core::type::Type *> paramTypes;
    /// The names of the rule's parameters, in the order of `paramTypes`; a rule whose side is
    /// instantiated from the values its left side matched finds each bound name here.
    std::vector<std::string> paramNames;
    std::vector<uint8_t> constParams;
    /// How many ports of the left side each parameter takes, in the rule's parameter order: one
    /// for an ordinary parameter and one per member for a pack parameter (`...xs: ...P`), whose run
    /// the instance expanded into that many ports. Empty when the rule writes no pack, one port
    /// each. `constParams` is indexed by port, and parameter `i` begins at the sum of the widths
    /// before it; a metric's field for a pack parameter holds the array of the handles its ports
    /// matched (`Node[]`).
    std::vector<uint32_t> paramPorts;
    bool generic = false;
    /// Makes the rule again for the values a match bound to its parameters, when its right side
    /// is a template over those values (a `static loop` whose rounds the left side matched). It
    /// answers the rule to apply in place of this one, or nothing and, in `why`, the reason the
    /// right side cannot be built at these values: the application is abandoned and `why_not`
    /// reports that reason. Absent on rules whose right side is already built.
    std::function<std::shared_ptr<const Rule>(const Match &, std::string &why)> specialize;
    /// A generic rule's descriptor: makes the concrete rules that can match a node of the given
    /// types, in the order the instances are tried. The engine calls it at the node, keeps every
    /// batch it receives for the lifetime of the run, and matches each concrete rule with the same
    /// matcher the rule set's own rules use. Empty on every concrete rule.
    std::function<std::shared_ptr<const RuleBatch>(const RuleNodeTypes &)> materialize;
    /// How deep the operand sites the rule's pack spread reads are: -1 when the left side writes
    /// no pack spread (the engine builds no sites and the materializer reads none), 0 when the
    /// spread is at the root, and the length of the spread's operand path otherwise. A spread the
    /// left side declares but spreads nowhere is the empty run and reads no site either.
    int16_t packSiteDepth = -1;
    /// The operators a descriptor's operator head names, in the order the declaration resolved
    /// them; a descriptor with a call head has `callRoot` and no operator bucket. A concrete rule
    /// leaves these empty.
    std::vector<camel::core::OperId> rootOpers;
    /// The operator group a token head names (`__add__` for `+`). The roots of such a head are
    /// the group's overloads as the running program has them: a module loaded after the rules can
    /// add an overload (`tensor:add` to `__add__`), so the operator table answers this again when
    /// the engine builds its buckets. Empty on a call head and on a concrete rule.
    std::string headGroup;
    bool callRoot = false;
    /// Whether the left side is a statement block: such a rule reaches a root that does not take
    /// part in a value law (principle 11.2). Concrete rules keep the left side's shape themselves.
    bool statementRoot = false;
};

/// The concrete rules a generic descriptor made at one node, owned by the run that asked for
/// them. The engine traces the constants of every batch while the run is alive.
struct RuleBatch {
    std::vector<Rule> rules;
};

/// One candidate of a selected rewrite, measured after its right side is instantiated: the rule,
/// the bindings it found, and the candidate value the right side built. `result` is a node of the
/// draft while the measurement runs and goes back with the preview; a metric reads it through the
/// handles `match.writings` makes, not by keeping it.
struct RewriteCandidate {
    const Rule &rule;
    const Match &match;
    gc_node_ref_t result = kInvalidNodeRef;
};

/// What a metric answers about one candidate: `score` orders candidates descending (equal by
/// default), `cost` is the budget it spends (1 by default), and `key` makes equal keys share one
/// charge (each candidate its own key when absent). A key is an opaque id the metric callback
/// assigns: equal keys from that callback have equal ids.
struct RewriteMeasure {
    double score = 0.0;
    int64_t cost = 1;
    bool hasKey  = false;
    uint64_t key = 0;
};

/// The selection a rewrite performs: the measure of each candidate, the total budget (-1 is
/// unlimited), and the local `by:` cost used when different rules collide at one root (2.12).
/// With no measure the rewrite keeps the one-way first-match behaviour; with no `byCost` a
/// collision of several additive writings is an error.
struct RewriteSelection {
    std::function<RewriteMeasure(const RewriteCandidate &)> measure;
    int64_t budget = -1;
    std::function<double(const RewriteCandidate &)> byCost;
    /// Whether a rule at a root is one this call asks about: `apply` names one root, and
    /// `rewrite<at: …>` names the roots and rules the matches chose. Absent in every ordinary
    /// rewrite.
    std::function<bool(const Rule &, gc_node_ref_t)> pickRoot;
    /// Stop after the first application (`apply<r>(n)` applies once and answers whether it did).
    bool singleApplication = false;
    /// Collect the matches each root found and report them through `onMatch` without applying
    /// anything (`matches<r>(d)`).
    bool collectOnly = false;
    std::function<void(const Rule &, gc_node_ref_t, const Match &)> onMatch;
};

/// Why a rule does or does not fire at one node, for `why_not` (rewrite design 8.7). `detail` is
/// one sentence: the first term of the left side that does not match and what the program has
/// there, the permission the value lacks, the condition that is false with the values it read, or
/// the rewrite that did fire.
struct RuleMiss {
    enum class Kind : uint8_t { Fired, NotPart, Needs, Match, Condition, Blocked };
    Kind kind = Kind::Fired;
    std::string detail;
};

/// Relocates the constant values the patterns of `rules` hold. The objects themselves are kept
/// alive by the rule's Program; a collection during a rule condition can move them, and the
/// patterns hold copies of their slots.
void traceRuleConstants(
    std::span<const Rule> rules, const camel::core::rtdata::Object::RefRelocator &relocate);

/// What a saturation may spend; the result does not depend on time. Rounds are passes over all
/// the rules. The run stops, without an error, when a budget is used up.
struct Budget {
    size_t rounds      = 8;
    size_t newWritings = 1u << 20;
    size_t unions      = 1u << 22;
};

/// Local deletion guards, independent of numeric permissions and structural validity. The
/// `order` guard keeps the computations whose place in the order is the program's to keep: one
/// that carries an ordering edge, one something waits on, one whose value is written in place.
/// The `faults` guard keeps a computation that may fault.
struct DeletionProtection {
    bool order  = true;
    bool faults = true;
};

/// What one action rule's applications came to in a run (graph-editing README 16.2): the ones that
/// landed, the ones that were dropped and why. `reasons` holds one entry per dropped application,
/// in the order they were dropped: the operation or fault that made the block void its application
/// (`erase`, `order`, a fault, a value the root cannot take, ...).
struct ActionRuleReport {
    std::string rule;
    size_t applied = 0;
    std::vector<std::string> reasons;
};

struct RewriteStats {
    size_t rounds = 0;
    /// The nodes the matcher looked at, over all rounds: the alive nodes that take part in a
    /// rewrite.
    size_t visited = 0;
    size_t applied = 0;
    size_t erased  = 0;
    bool fixpoint  = false; // a round applied nothing
    /// One entry per action rule that matched in this rewrite, in the order the rules were given:
    /// how many of its applications landed and why the dropped ones did not.
    std::vector<ActionRuleReport> actionRules;
};

/// One rewrite the engine made, attributed to the rule that made it (rewrite design 8.7:
/// `explain`). The nodes are named by their id in the draft and by the text they had when the
/// rewrite was made: a node the rewrite erased has no later text to read, and a node the draft
/// goes on to renumber would lose the id the step was about.
///
/// A log is kept only when the caller asks for it (`run`'s `explain` parameter). `rewrite`
/// records nothing when it is given no log, so the plain engines pay nothing for attribution
/// nobody reads.
struct RewriteStep {
    /// The source name of the rule that fired, and the id its compiled rules carry.
    std::string rule;
    uint16_t ruleId = 0;
    /// The round of the graph's rewrite the step belongs to, counting from 1.
    size_t round = 0;
    /// The graph the rewrite was made in; the application that drove the graph fills these in.
    std::string graph;
    GraphId graphId = kInvalidGraphId;
    /// The node the left side matched, then the nodes its variables were bound to, in variable
    /// order and without repeats.
    std::vector<gc_node_ref_t> matched;
    std::vector<std::string> matchedText;
    /// The node the right side was built as (an existing one or a new one).
    gc_node_ref_t produced = kInvalidNodeRef;
    std::string producedText;
    /// The nodes the rewrite left unread and the engine erased, the replaced one first.
    std::vector<gc_node_ref_t> erased;
    std::vector<std::string> erasedText;
};

/// The attributed rewrites of one application, in the order the engine made them.
using RewriteLog = std::vector<RewriteStep>;

struct SaturateStats {
    size_t rounds      = 0;
    size_t matches     = 0;
    size_t newWritings = 0;
    size_t unions      = 0;
    bool saturated     = false; // a round found nothing new
    /// One entry per action rule that matched in this saturation, in the order the rules were
    /// given: how many of its applications landed and why the dropped ones did not.
    std::vector<ActionRuleReport> actionRules;
    /// The applications the last round made, and whether the run stopped inside a round instead of
    /// at the end of one. A round the writing budget cuts is taken back whole -- nothing of it
    /// lands -- so `appliedThisRound` is what it applied before it was undone, which is what says
    /// where the budget ran out; `saturated` stays false for it.
    size_t appliedThisRound = 0;
    bool stoppedMidRound    = false;
    // Where the time went, for measuring (nothing in the engine reads them).
    double findSeconds  = 0;
    double applySeconds = 0;
};

struct ExtractStats {
    size_t classes = 0; // values with more than one writing
    size_t rewired = 0; // nodes whose inputs were changed to other writings
    size_t erased  = 0; // writings not chosen
    // The total price of the selected writings: every selected node reachable from the graph's
    // roots (ports, entry, exit, result, region results, writes and ordering nodes), each counted
    // once, not once per path. Computed from the choice before rewiring and erasure; infinity if a
    // value that is read has no writing to take.
    double totalCost = 0.0;
    // Values whose writings could not be folded: a node's rewrite closed a cycle the graph did not
    // have, the step undid it, and the writings it reads stayed. Named, not swallowed: this is the
    // answer a graph whose folds all close a cycle gets, and it is the only case where a class is
    // left with several writings.
    size_t classesLeftUnfolded = 0;
};

/// True when some graph of the program has values with several writings.
bool hasWritings(const Program &program);

/// The values with several writings that a reader of `root` would meet, over `root` and every
/// graph it reaches. `values` is how many such values there are; `first` names the first one (its
/// graph and, when the source is known, its file and line); `origin` is that value's source
/// origin, for a fault that points at it. Empty when the closure is single-writing.
struct SeveralWritings {
    size_t values = 0;
    std::string first;
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
};

/// What `severalWritingsOf` finds, or nullopt when `root` and what it reaches are single-writing.
/// This is a read of the classes, not an extraction: nothing is changed, and a multi-writing
/// input is reported rather than chosen among.
std::optional<SeveralWritings> severalWritingsOf(
    const Program &program, const GCGraph *root, camel::core::context::Context *context = nullptr);

/// The same read for a function value: the graphs its calls use, with each name resolved in the
/// table that owns the graph or in the table the value carried. A graph an environment table names
/// but no call of the value reaches is not read. The graphs are decoded in the program the context
/// names for the value's graph and table; a value no program names is not read.
std::optional<SeveralWritings>
severalWritingsOf(const Function &function, camel::core::context::Context *context = nullptr);

/// The entry check of a program transform: `reader` (the transform's name, for the sentence)
/// reads only a single-writing function. Does nothing when `root` is null or the closure is
/// single-writing; otherwise raises `RuntimeDiag::SeveralWritings` with the count, the first
/// value's place and the fault pointing at that value, keeping the call site as a related place.
/// An extraction is never done here, and the caller does not run once per writing.
[[noreturn]] void raiseSeveralWritings(const SeveralWritings &found, std::string_view reader);
void requireSingleWriting(
    const Program &program, const GCGraph *root, camel::core::context::Context &context,
    std::string_view reader);

/// The same check for a function value: the graphs its calls use are the ones `severalWritingsOf`
/// reads, so a graph the value does not reach does not decide whether the transform may read it.
void requireSingleWriting(
    const Function &function, camel::core::context::Context &context, std::string_view reader);

/// The program with one writing per value in every graph that has several, chosen by `model`
/// (the program itself when it has none). The commit returns the program to the caller; it does
/// not install it in the context (design principles 10.1): a pass hands it on, a function value
/// holds it.
/// `root`, when given, limits the extraction to the graphs the function runs (its run targets,
/// `graph_walk.h#runGraphs`), and the committed program is the one of that function.
const Program *extractWritings(
    const std::shared_ptr<camel::core::context::Context> &context, const Program *program,
    const CostModel &model, GCGraph *root = nullptr);

/// The result of one `static` step on a right side: the value the step gives, or the reason the
/// step could not be done. A `static` step that cannot be done makes the application that wrote
/// it void; the reason is what `why_not` reports for that application.
struct StaticExpansion {
    gc_node_ref_t node = kInvalidNodeRef;
    std::string reason;
};

/// The writings of the values of a draft: the classes (WritingStore) and the congruence closure
/// over them. Nodes that compute the same thing from the same classes are one value, so
/// merging two values merges whatever is built from them; nothing is rewritten, no input of a
/// node ever changes, and the graph stays acyclic node by node.
///
/// Only a node that is a pure function of its inputs takes part: a constant, a conversion, an
/// access, a pure operator, not written in place and not reading a variable. Every other node is
/// alone in its class. A wait does not keep a node out: it orders the computation, it does not
/// make the value different (design principles 3.3, 3.4), and extraction gives the writing that
/// stays the waits of every writing of its value. Two nodes are congruent
/// only in the same control region, the one `core.controlRegions` names (regions that only
/// annotate where a node came from do not separate values), and with the same numeric permissions
/// (design principles 8.5, op-semantics 6.4).
class DraftWritings : private WritingObserver {
  public:
    /// The writings of `draft`. A caller that has no transaction to offer hands the draft alone,
    /// and the writings open a transaction over it and keep it: the draft has an owner already
    /// (whoever made it), so the transaction owns nothing and is only the face the draft is read
    /// and written through. It lives as long as these writings do.
    explicit DraftWritings(
        GraphDraft &draft,
        camel::core::sem::NumericPolicy policy = camel::core::sem::NumericPolicy::relaxed(),
        DeletionProtection protection = {}, bool ordered = false);
    /// The writings of the draft a transaction owns. The transaction is recorded, so the draft
    /// has an owner that is not a handle: a handle in a draft names this transaction and nothing
    /// else.
    explicit DraftWritings(
        GraphTransaction &transaction,
        camel::core::sem::NumericPolicy policy = camel::core::sem::NumericPolicy::relaxed(),
        DeletionProtection protection = {}, bool ordered = false);
    ~DraftWritings();
    DraftWritings(const DraftWritings &)            = delete;
    DraftWritings &operator=(const DraftWritings &) = delete;

    /// Writes the equivalences back to the draft (`setWritings`), which keeps them
    /// until it is encoded.
    void save() {
        draft_.setWritings(std::vector<WritingUnion>(store_.log().begin(), store_.log().end()));
    }

    /// The transaction the draft belongs to. It is never null: a draft no transaction owns has
    /// no writings.
    GraphTransaction &transaction() { return *transaction_; }
    WritingStore &store() { return store_; }

    /// Indexes every node of the draft and merges the congruent ones.
    void build();
    /// Whether `node` takes part in congruence: it computes its value from its data inputs alone,
    /// is not written in place and reads no slot written in place (design principles 3.3, 3.4,
    /// 8.5). A saturation asks this before a node may be a rule's root or a match term; `equate`
    /// asks the same of a value it would join to a class, so a value written in place, reading a
    /// slot written in place, or an operator that may not be recomputed is refused there too.
    bool takesPart(gc_node_ref_t node);
    /// Asserts that `a` and `b` are the same value under `perms`, then closes over congruence.
    /// Returns true when that changed the classes.
    bool assertEqual(
        gc_node_ref_t a, gc_node_ref_t b, camel::core::sem::PermissionMask perms = 0,
        uint16_t rule = 0);
    /// The same without the closure over congruence, which the caller does with rebuild() once
    /// it has made all its merges (a saturation round).
    bool assertEqualDeferred(
        gc_node_ref_t a, gc_node_ref_t b, camel::core::sem::PermissionMask perms = 0,
        uint16_t rule = 0);
    /// The node that computes this, in the class it belongs to: an existing one, or a new one
    /// with the inputs `norm` and `with` (any members of their classes). A node that does not
    /// take part in congruence is always new.
    gc_node_ref_t lookupOrAdd(
        const DraftNodeInit &init, std::span<const gc_node_ref_t> norm,
        std::span<const gc_node_ref_t> with = {});
    /// The expansion a `static` call on a right side performs, when the caller can give one: the
    /// graph and session it needs are the caller's, not the writings'. It returns the expanded
    /// value, or `kInvalidNodeRef` with a reason when the step cannot be done (an operand is not
    /// known, the operator faults, or the callee cannot be determined). A caller with no expander
    /// leaves every `static` call as a call.
    ///
    /// A rewrite expands the calls one application deferred after that application has placed and
    /// cleaned up its replacement: an inline splice writes the callee's statements into the chain
    /// around the call, and that place is known only once the replacement is in place. A right side
    /// built outside a rewrite (a saturation) still expands as it is built.
    using StaticCallExpander = std::function<StaticExpansion(gc_node_ref_t)>;
    void setStaticCallExpander(StaticCallExpander expander) {
        staticCallExpander_ = std::move(expander);
    }
    /// Says a graph the right side builds a closure over is one the edit makes in the program it
    /// edits. A rule's function graph lives in the program the rule instance was published in; a
    /// right side that closes over it brings it into the edited program, and the commit must know
    /// that graph as the edit's own rather than as one it was given.
    using MadeGraphHook = std::function<void(GCGraph *)>;
    void setMadeGraphHook(MadeGraphHook hook) { madeGraphHook_ = std::move(hook); }
    /// Applies the rules to the writings, adding writings, until nothing new is found or the
    /// budget is used up. The same rules, graph and budget give the same writings.
    ///
    /// One round is one segment of the draft: what a round applies lands together or not at all, so
    /// a round the budget cuts is taken back whole and reports what it applied before it was undone
    /// (`SaturateStats::appliedThisRound`, `stoppedMidRound`) instead of leaving half of itself in
    /// the draft. A run may be resumed from the draft a cut leaves and reach the fixed point a run
    /// that was never cut reaches.
    // (a saturation matches the nodes whose permissions are the root's own)
    SaturateStats saturate(std::span<const Rule> rules, const Budget &budget = {});
    /// Applies the rules one way, in place, on a draft with one writing per value (rewrite
    /// design 3, `rewrite`): in a round, the nodes in order, at each the rules in the order of
    /// the list, the first that matches (and whose condition holds) replaces the node's value by
    /// its right side, the nodes nothing reads any more are erased. Rounds are repeated until a
    /// round applies nothing or `maxRounds` is reached. A rule that holds both ways is refused
    /// (std::invalid_argument).
    ///
    /// `log`, when given, collects one `RewriteStep` per rewrite, in the order they were made
    /// (rewrite design 8.7). It is also where the erased nodes are noted, before the draft
    /// forgets them. With no log the recording is skipped and nothing is allocated for it.
    ///
    /// The call is one edit: a failure partway (an exception out of a rule's condition or out of the
    /// engine) takes the draft back to what the call found, so a caller that runs the rewrite again
    /// over the same draft gets the result of a run that never failed. The draft's journal is what
    /// makes that possible; one application's all-or-nothing is the inner case of the same thing.
    RewriteStats rewrite(
        std::span<const Rule> rules, size_t maxRounds = 16, RewriteLog *log = nullptr,
        const RewriteSelection &selection = {});
    /// Why `rule` does or does not fire at `node`, as one sentence for `why_not` (rewrite design
    /// 8.7): it matches the left side the way the engine does — an operator's declared
    /// commutativity is tried when the written order fails — but does not rewrite, and reports the
    /// first term that does not match with the value the program has there, the permission the
    /// value lacks, or the condition's verdict on the values it matched.
    RuleMiss whyNot(const Rule &rule, gc_node_ref_t node);
    /// The types a generic rule's materializer is handed at `node`: the value's own type, its
    /// operands' types, and the callee's for a call or function node, as the engine reads them
    /// when it decides which instances of the rule the node makes. Read-only. `packSiteDepth` says
    /// how deep the operand sites a pack spread reads go (`Rule::packSiteDepth`): -1 builds no
    /// sites, 0 builds the root's own, and n builds n levels of operand sites below it.
    RuleNodeTypes nodeTypes(gc_node_ref_t node, int packSiteDepth = -1);
    /// The constant node `value` of `type` in this region with these permissions: the one there
    /// is, or a new one.
    gc_node_ref_t constantNode(
        slot_t value, camel::core::type::Type *type, camel::core::sem::PermissionMask perms,
        uint32_t region);
    /// The constant (bits and type) a writing of the value of `node` is, if any is. A constant held
    /// through the GC heap is read from its static slot like a scalar one: a pattern reads the
    /// value, not the node's class. A value a write may land in is no rule's constant.
    std::optional<std::pair<slot_t, camel::core::type::Type *>> constantOf(gc_node_ref_t node);
    /// Closes the classes over congruence: nodes whose inputs changed class are looked up again.
    void rebuild();
    /// Forgets the rows of the congruence index that name nodes the draft no longer has. The
    /// engine's own erasures drop their rows as they go; an action rule's block erases nodes
    /// through graph operations, so the index is cleaned after the block returns.
    void forgetErasedRows();

    /// Where one rule application started (docs/design/graph-editing/application.cn.md 7).
    ///
    /// The two halves of the state an application writes have one undo, not two: the draft's
    /// journal puts back the nodes, the bodies and the tables (`GraphDraft::Savepoint`), and the
    /// store's log puts back the equivalences (`WritingStore::rollbackTo`), and a mark names both.
    /// The draft keeps a copy of the log for the encoder to read, but it is a copy -- `save`
    /// refreshes it -- so a rollback does not restore it: the store is what a rollback answers for,
    /// and `save` after it is what makes the copy true again.
    ///
    /// A mark also names the work the application queued and the deferred `static` calls it made:
    /// a rollback puts both back, so a failed application leaves no call for a later application
    /// to expand and no congruence work for a node it made.
    struct ApplicationMark {
        GraphDraft::Savepoint draft;
        /// `WritingStore::log().size()` when the mark was taken.
        size_t log = 0;
        /// `pending_.size()` when the mark was taken.
        size_t pending = 0;
        /// `staticCalls_.size()` when the mark was taken.
        size_t staticCalls = 0;
    };
    ApplicationMark markApplication();
    /// Opens a segment (`GraphDraft::beginUndo`) and marks it: what a round applies lands together
    /// or not at all, and the mark names both halves of the state it would write.
    ApplicationMark beginApplication();
    /// Takes an abandoned application back, index first: the rows of the congruence index are keyed
    /// by node id (`keyOf`, `takes`, `written`, and the `byKey` map by what `keyOf` sweeps), and
    /// the draft hands the same ids out to no second node, so a row the rollback did not clear
    /// would be read as an answer about a node that is gone -- a constant node whose row still
    /// names it is the shape where the next constant of that value is not made at all.
    ///
    /// What it takes back is what the application did: the nodes it appended and the bodies, user
    /// lists, region tables and scalars it changed in place (the draft's journal), the merges it
    /// made (the store's log, rolled back to the mark), the queue entries it added, and the
    /// deferred `static` calls it built for its own right side.
    void abandonApplication(const ApplicationMark &mark);

    /// The smallest node of the value `node` is a writing of, in the context of its own
    /// permissions.
    gc_node_ref_t find(gc_node_ref_t node);
    /// The writings of the value `node` is one of, ascending (empty: the only one).
    std::span<const gc_node_ref_t> writingsOf(gc_node_ref_t node);
    /// The text of a node of the draft, as a proof prints it: `%id kind operator: type` (and the
    /// value of a static constant, bounded). The id it names is the draft's.
    std::string textOf(gc_node_ref_t node);
    /// Picks one writing for every value, by the cost model, and leaves the draft in the
    /// executable state: the inputs of the nodes that stay read the chosen writings, the other
    /// writings are erased, the equivalences are dropped. Throws when a value that is read has
    /// no writing that does not read itself.
    ExtractStats extract(const CostModel &model, camel::core::context::Context *context = nullptr);
    /// The classes of the draft and the writing the cost model would choose for every value: the
    /// same fixed point `extract` picks its writings by, read without changing anything (a dump
    /// marks the writing extraction would take). The classes are closed over congruence
    /// first, so this counts on the store being up to date.
    WritingChoice
    choiceByCost(const CostModel &model, camel::core::context::Context *context = nullptr);
    /// How many merges congruence closure made.
    size_t congruentMerges() const { return congruentMerges_; }

  private:
    struct Index;
    /// The nodes one writing choice keeps: the chosen writings reachable from the graph's roots,
    /// with the selected root values extraction reads. `totalCost` counts the price of every
    /// selected node once.
    struct ChoiceSelection;
    /// Builds the selection of `choice` without changing the draft; `requireWritings` throws the
    /// same errors extraction reports when a selected node reads a value with no writing, while
    /// the cost search reads a missing writing as an infinite total instead.
    ChoiceSelection selectChoice(const WritingChoice &choice, bool requireWritings);
    /// Fills `index_->roots` from every slot of the draft. It is the one candidate table both
    /// drivers read -- `rewrite` walks its `order`, `saturate` looks its rules up in its buckets --
    /// so the cross-round invariant (a draft only appends, at larger ids, and a slot's kind and
    /// operator never change in place) is held by one table and written down once
    /// (writings_internal.h, `Index::RootCandidates`), not restated in a comment per driver.
    void rebuildRootCandidates();
    /// Appends to `index_->roots` the nodes made since `from`: a round's new nodes join at the end
    /// of the order and of their operator's bucket, where a rebuild from every slot would have put
    /// them.
    void appendRootCandidates(size_t from);
    /// The rows of the congruence index a segment filled, dropped before the draft forgets the
    /// nodes they name: `keyOf` is what names the key and `byKey` maps it to the node, so a row
    /// that stayed would answer about a node that is gone.
    void clearIndexRows(const ApplicationMark &mark);
    /// Takes a saturation round back whole: the index rows and the queue the round filled, the
    /// classes it merged, and the bodies it changed. `mark` carries the store's log and queue
    /// before the round: the round did not finish, so nothing of it lands.
    void abandonRound(const ApplicationMark &mark);
    /// 1: the node takes part in congruence and in every match — it computes its value from its
    /// data inputs; 2: it does not. A wait takes no part in this question: it orders the
    /// node, it does not make the value different (design principles 3.3, 3.4).
    uint8_t shapeOf(gc_node_ref_t node);
    bool writtenInPlace(gc_node_ref_t node);
    /// Why the selected local deletion guards do not admit discarding a computation: the node the
    /// scan stopped at, and the law or guard that refused it. `why_not` names both (design
    /// principles 11.2, 11.1, 9.7): `Effect` is the delete law itself (only a computation that
    /// writes no resource can be deleted), `Order` and `Fault` are the caller's selected guards.
    struct DeletionRefusal {
        enum class Kind : uint8_t {
            Effect,
            Order,
            Fault,
        };
        enum class Fact : uint8_t {
            WritesResource,    // an external access or a write of state the program owns
            WriteOutlivesCall, // its value is written in place: a write that outlives the call
            NoSummary,         // a call, loop, branch or each, or an operator with no body
            CarriesOrdering,   // an ordering edge
            WaitedOn,          // something waits on it
            WrittenInPlace,    // its value is written in place
            MayFault,          // it may fault
        };
        Kind kind        = Kind::Effect;
        Fact fact        = Fact::WritesResource;
        gc_node_ref_t at = kInvalidNodeRef;
    };
    std::optional<DeletionRefusal> deletionRefusal(gc_node_ref_t node);
    /// The dropped binding the selected guards veto (the first one in binding order, and the node
    /// of its computation that refused), or nullopt when the guards admit the discard.
    /// `remainder` is the value of the associative pattern's unmatched terms.
    std::optional<DeletionRefusal> protectedDrop(
        const Rule &rule, std::span<const gc_node_ref_t> bind, const MatchRemainder &remainder);
    /// Whether the selected local deletion guards admit discarding this computation.
    bool deletionAllowed(gc_node_ref_t node);
    /// Whether a discarded binding is vetoed by the caller's selected deletion guards.
    /// `remainder` is the value of the associative pattern's unmatched terms.
    bool dropsProtected(
        const Rule &rule, std::span<const gc_node_ref_t> bind, const MatchRemainder &remainder);
    camel::core::sem::PermissionMask contextOf(gc_node_ref_t node) const;
    struct Item {
        const Pattern *pattern;
        gc_node_ref_t node;
    };
    /// Matches `work[at..]`; `waits`, when given, collects the waits of every operator
    /// term matched (the root included), so a rewrite can give them to the writing it builds.
    /// Returns whether any match was accepted (whether `emit` returned true).
    ///
    /// A binary term whose operator's semantics declare it commutative for the node's element
    /// type is read in the written order first. The other order is tried only when the written
    /// order produced no accepted match, so a law sees its operands where it wrote them, and the
    /// replacement (which is built from the law's right side) keeps the written order when one
    /// exists. The fact is read per operator and per element type from
    /// `sem::OperatorSemantics::binary` (docs/design/operators/properties.cn.md 3); a term whose
    /// operator does not declare it is never commuted, since a law is about values and the matcher
    /// may not guess (design principles 10.4).
    ///
    /// `commuted` says whether that fallback may run for this rule. A `<=>` rule already states
    /// both directions, and a saturation applies its reverse as a rule of its own; the fallback is
    /// what a law that wrote only one order needs, so a two-way rule passes false. (Trying it as
    /// well only doubled the matches of the rearranging laws: `rules::saturate_all` went from about
    /// half a second to past the 20 s timeout.) A one-way rule (`=>`) has no reverse and
    /// permits the fallback unless the invocation selects ordered matching.
    ///
    /// An operator whose own declaration says exchanging its operands and regrouping its chain
    /// give the same value (`BinaryLaw.commutative` and `exactAssociative`, per element type) is
    /// read one way further: the chain is flattened into the multiset of its terms and the
    /// pattern's terms are matched against it in any order, the terms no pattern term names going
    /// to the single variable `remainder` reports. Only the bit-exact association is read, so a
    /// float sum is never regrouped here (`reassociate` and its rules are that path), and the
    /// written order is still tried first.
    ///
    /// `termOut` collects the operator nodes the left side read below its root: the terms of the
    /// matched left side, root first. A rewrite replaces the whole left side and not only its root,
    /// so the places those terms held in a `sync` block's chain are the left side's to close over
    /// (`closeChainOver`) -- without them the chain keeps the terms as statements of a computation
    /// the right side no longer reads. Only the greedy rewrite passes one: saturation and
    /// extraction leave the alternatives standing and erase nothing.
    bool matchFrom(
        camel::core::sem::PermissionMask context, std::vector<Item> &work, size_t at,
        std::vector<gc_node_ref_t> &bind, std::vector<uint8_t> &bound,
        std::vector<gc_node_ref_t> *waits, std::vector<gc_node_ref_t> *termOut, bool commuted,
        const std::function<bool()> &emit, MatchRemainder *remainder = nullptr);
    gc_node_ref_t build(
        const Pattern &pattern, const Match &match, const DraftNodeInit &base,
        std::vector<gc_node_ref_t> *statementOut = nullptr);
    void enqueue(gc_node_ref_t node);
    void
    joined(camel::core::sem::PermissionMask context, std::span<const gc_node_ref_t> moved) override;
    void index(gc_node_ref_t node);

    GraphDraft &draft_;
    /// The transaction opened here when the writings were handed a draft and no transaction: it
    /// owns nothing (the draft has an owner already) and lives exactly as long as these writings,
    /// so a handle made from them names a transaction for as long as it can be reached.
    std::unique_ptr<GraphTransaction> ownedTransaction_;
    /// The transaction `draft_` belongs to: the caller's, or the one above.
    GraphTransaction *transaction_               = nullptr;
    camel::core::sem::PermissionMask matchPerms_ = 0;
    /// A statement-block rule names the accesses on its sides: a statement pattern is an operator
    /// that has an effect, and the value may be one too. Those nodes take part in a match for the
    /// length of such a rule's match, and only then (design principles 11.2).
    bool matchEffects_ = false;
    bool greedy_ = false; // rewrite(): nodes are replaced, so nothing is looked up by key
    camel::core::sem::NumericPolicy policy_;
    StaticCallExpander staticCallExpander_;
    MadeGraphHook madeGraphHook_;
    /// The `static` call nodes the current application's right side deferred; the application
    /// expands them once it has placed and cleaned up its replacement (a saturation expands as it
    /// builds). The list is empty between applications, and an application mark restores it.
    std::vector<gc_node_ref_t> staticCalls_;
    DeletionProtection protection_;
    bool ordered_; // operand positions are preserved at every pattern node
    WritingStore store_;
    std::unique_ptr<Index> index_;
    std::vector<gc_node_ref_t> pending_;
    std::vector<bool> queued_;
    size_t congruentMerges_ = 0;
};

/// A fact about a value with several writings: the join of what each writing gives (an
/// analysis of the rewrite design, 4.2: more writings only make the fact more exact or leave it
/// as it is). `on` gives the fact of one writing from the facts of the values it reads.
template <typename Fact, typename On, typename Join>
Fact classFact(DraftWritings &writings, gc_node_ref_t node, On &&on, Join &&join) {
    const auto members = writings.writingsOf(node);
    if (members.empty()) {
        return on(node);
    }
    Fact fact = on(members.front());
    for (size_t i = 1; i < members.size(); ++i) {
        fact = join(fact, on(members[i]));
    }
    return fact;
}

} // namespace camel::runtime
