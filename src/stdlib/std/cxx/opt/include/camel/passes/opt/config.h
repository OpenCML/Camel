// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime rewrite pass configuration.
 *
 * `std::cxx::inline` is intentionally an inline-only surface. `std::opt` is the
 * integrated optimization driver, which combines call rewriting with folding, CSE
 * and DCE. This configuration selects the call-rewrite stages and their budgets.
 * Keeping the two configuration types distinct
 * prevents pass registration from accidentally collapsing back into the old
 * "inline means all optimizations" behavior.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/source/ids.h"

/// Nothing is inlined into a graph that would then hold more nodes than this: the cap keeps the
/// graphs the rewrite grows small enough to analyze.
inline constexpr size_t kMaxInlineOwnerNodes = 4096;

enum class InlineTargetStrategy {
    Small,
    Arm,
    Hybrid,
};

struct InlineRewriteConfig {
    InlineTargetStrategy inlineStrategy  = InlineTargetStrategy::Hybrid;
    /// How small a callee must be to be inlined as a small one, measured in the callee's own
    /// computation: its OPERs, the calls it makes and its structural nodes. A constant, a
    /// parameter, a GATE and the bookkeeping an inline splice adds are not counted, so the same
    /// function answers the same whatever the splice does (see engine.cpp,
    /// inlinedComputeNodeCount; "how small is a function" measures the
    /// compute nodes of the function being inlined).
    size_t smallSubgraphMaxComputeNodes = 8;
    /// An acyclic callee called from several places is inlined everywhere when the code this
    /// duplicates, (call sites - 1) x its size in non-data nodes, stays within this budget.
    size_t duplicationBudgetNodes = 256;
    /// Nothing is inlined into a graph that would then hold more nodes than this (see
    /// kMaxInlineOwnerNodes).
    size_t maxOwnerNodes             = kMaxInlineOwnerNodes;
    bool blockCallsToSccEntryCallees = true;
};

// The number a growth budget starts from is the declaration's, and only the declaration writes it
// down: `growth_budget`'s `with` list says `= 4096` (`stdlib/std.cml` for the C++ passes,
// `stdlib/opt.cml` for the pass written in Camel), and `PassArgs` answers a parameter the pipeline
// did not write with the declaration's default -- the args carry every parameter of the
// declaration, written or defaulted (params.h, `names`). A constant here would be a second source
// of one fact, and the two drift with no reading to show it: a declaration that raised its default
// would leave the C++ side spending the old number, and the pass would stop short of the budget the
// program declared while every test stayed green. `growthBudgetOf` (budget.cpp) is the one reader,
// and it reads the argument, never a number written here.

// How many bytes of constants folding may put into a graph is the declaration's number, and only a
// declaration writes it down: `constant_budget`'s `with` list says `= 8388608` for the passes that
// fold (`stdlib/std.cml`, `stdlib/opt.cml` for the pass written in Camel, `stdlib/tiles.cml` for
// `tiles::compile`, which runs the same fold as a step of its own). `constantBudgetOf`
// (kernel/execute/registration.cpp) reads it off the arguments, and the arguments carry the
// declaration's default for a parameter the pipeline wrote no word for (params.h, `names`) -- so
// the `constant_budget=` word and the declaration are one thing. A constant here would be a second
// source of that one fact, and the two drift with no reading to show it: a declaration raised to a
// larger budget would leave this side folding up to the old size, and a declaration lowered would
// leave it materializing constants the program said not to hold. Folding replaces a computation by
// the value it produces, which is compile-time memory bought for run time; past the declared size
// the value is not worth holding and the computation stays (generic.cpp, constantBytesOf).

/// The growth budget of one pass built on the rewrite engine. `nodes` is what the pass may copy;
/// `written` says the pipeline wrote the `growth_budget` parameter (as against the default), and
/// `passName` is the pass that owns it. A later pass that has to explain a call the engine left
/// (onnx::export_model) reads all three from InlineReport.
struct GrowthBudget {
    /// Nodes this run may spend: `growth_budget` as `growthBudgetOf` read it off the declaration
    /// (the default the declaration gives when the pipeline wrote no word). Zero is "no budget was
    /// read" -- a pass built with no pass arguments has no declaration behind it, and spending
    /// nothing is the answer that says so rather than a number stated a second time in C++.
    size_t nodes = 0;
    bool written = false;
    std::string passName;
};

/// Why the rewrite engine left a direct call as a call.
enum class InlineDecline : uint8_t {
    GrowthBudget,     // the copy does not fit what is left of the growth budget
    OwnerSize,        // the caller would exceed InlineRewriteConfig::maxOwnerNodes
    Recursive,        // the callee is recursive (it is not copied into its callers)
    ReachesRecursion, // the callee is not small and reaches a recursive function
    Duplication,      // the callee is not small and copying it to every call site costs too much
    InlinedCopy,      // the call lies in an inlined copy of the callee: the function would be
                      // copied into itself (the inline history; design 9.4)
    Strategy,         // the inline strategy does not select this call
    RuleTag,          // a declaration tag of the callee names a rule graph (`#vjp(rule)` and the
                      // like): the rule is read through the call, so the call is left as it is
                      // (GCGraph::declaresRule; the same fact `opt::inline` reads as
                      // `declaration_tags`)
    FaultBoundary,    // the callee's own exit is a fault boundary (GraphExitBehavior::
                      // FaultsBecomeErrors): that exit is what turns a fault into the failed form
                      // of the value, and a copy of the body carries no exit with it, so the
                      // value the copy would hand on is the body's own, unboxed. The call is the
                      // boundary and stays a call. A function that merely contains a `try` block
                      // and whose own exit is not a boundary is inlined as any other.
    ValueExit,        // the splice examined the call, copied the body and found no answer to hand
                      // back: the body executes nothing and the value it forwards is not a node the
                      // caller holds. The call is left as a call, and the report names
                      // it here rather than dropping it in silence.
};

/// One direct call the engine examined and did not inline, by the names of the two graphs.
struct InlineDeclined {
    std::string caller;
    std::string callee;
    InlineDecline why = InlineDecline::Strategy;
    /// The nodes inlining this callee would copy: what the growth budget and the owner cap pay
    /// for (see InlineRewriteConfig::maxOwnerNodes).
    size_t calleeNodes = 0;
    /// The callee's own computation (the measure of how small it is, see
    /// InlineRewriteConfig::smallSubgraphMaxComputeNodes): what a message about its size reports
    /// as "the inlined function has N compute nodes".
    size_t calleeComputeNodes = 0;
    size_t callerNodes        = 0;
    size_t callSites          = 0; // direct calls of the callee in the program
    /// Where the call is written: the position of the call node, or of the callee's definition
    /// when the compiler built the call (a graph's call of the function it was compiled from, such
    /// as the entry graph's call of `main`, carries no position of its own). `kInvalidOriginId`
    /// when neither has one -- a report about this call then names it without a position rather
    /// than at a position the program does not have.
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    /// The call node in the caller graph, when the reason is one the splice decided at the node
    /// (`InlineDecline::ValueExit`). The other reasons are decided before a call node is examined,
    /// so they leave it `0`: a report that names a node names a node that exists.
    uint32_t callNode = 0;
};

/// What the last run of the rewrite engine with inlining enabled decided about the calls it
/// examined, each with the reason it was left. The graph a pass hands on does not show why a call
/// in it is still a call, and the record is one object read twice: the engine hands it to the
/// caller through its return value, for the round that has to explain a graph it changed nothing
/// in, and publishes it on the context as the pass fact kInlineReportFactKey, for a pass that has
/// to refuse such a graph (onnx::export_model: a request it cannot see). The run's answer and the
/// later reader's record are the same object, so neither is a second copy of the other.
struct InlineReport {
    size_t growthBudget      = 0;
    size_t growthSpent       = 0;
    bool budgetFromParameter = false; // the pipeline wrote growth_budget
    std::string passName;             // the pass that ran the engine (e.g. "std::opt")
    size_t maxOwnerNodes     = 0;
    size_t smallNodes        = 0; // InlineRewriteConfig::smallSubgraphMaxComputeNodes
    std::vector<InlineDeclined> declined; // the calls examined in the engine's last round

    const InlineDeclined *find(std::string_view caller, std::string_view callee) const {
        for (const InlineDeclined &entry : declined) {
            if (entry.caller == caller && entry.callee == callee) {
                return &entry;
            }
        }
        return nullptr;
    }

    /// The first call the run left for `why`. `InlineDecline::GrowthBudget` is the one reason whose
    /// presence means the run did not finish its work -- the owner cap and the strategy are asked
    /// first, so a call left for them would have been left whatever the budget was -- and a round
    /// that changed nothing while one of these is here reached the budget and not a fixed point.
    const InlineDeclined *firstLeftFor(InlineDecline why) const {
        for (const InlineDeclined &entry : declined) {
            if (entry.why == why) {
                return &entry;
            }
        }
        return nullptr;
    }
};
inline constexpr const char *kInlineReportFactKey = "std::opt/inline-report";

/// How many runs in a row changed the same graph: the state the not-settling report counts, and
/// nothing more. It is a value a pass run owns (OptimizeRewritePass holds one), never a static, so
/// two programs in one process cannot share a count.
struct SettleStreak {
    std::string graph;
    size_t runs = 0;
};

struct OptimizeRewriteConfig {
    bool enableDevirtualization = true;
    bool enableSpecialization   = true;
    bool enableInlining         = true;
    /// Bind the function value a function-typed argument holds into the copy of the callee, and
    /// bind nothing else: no constant argument and no refined parameter type. The copy's call of
    /// that parameter is then a direct call of the one function the argument can be. Off, every
    /// GC-managed argument stays dynamic (an object's identity is observable); on, the copies are
    /// one per (callee, function) pair and no recursion is unrolled on a constant, which is what
    /// lets the pass that turns this on run without a growth budget. A function value has no
    /// identity (design principles 5.2), so binding it changes only which calls are known.
    bool specializeOnFunctionValues = false;
    /// Bound on growth. Specializing a call copies its callee and inlining copies it into the
    /// caller; with constant arguments the two unroll a recursion one level per round
    /// (`fib(15)` becomes its whole call tree). Once the pass has copied this many nodes,
    /// nothing further is specialized or inlined and the remaining calls stay calls: the
    /// program means the same, it is only less unrolled. Copies that folding removes again
    /// still count, so the bound is also a bound on the work of the pass. The pass declares it
    /// as the `growth_budget` parameter (see GrowthBudget).
    GrowthBudget growthBudget{};
    /// Bytes of constants the fold stage may materialize. A folded value above it is left as the
    /// computation that builds it: the program means the same, it is only not reduced to a
    /// constant (generic.cpp, constantBytesOf). The passes declare it as the `constant_budget`
    /// parameter, and `constantBudgetOf` reads that declaration's value; zero here is "no budget
    /// was read" -- a config built with no pass arguments has no declaration behind it, and
    /// materializing nothing is the answer that says so rather than a number stated a second time
    /// in C++ (see the comment above).
    size_t constantBudgetBytes = 0;
    /// The nodes already copied, for a driver that runs the engine several times against one
    /// budget (std::opt, whose rounds share one count). **Required** by
    /// `applyOptimizeRewritePass`: every pass that runs the rewrite keeps one — `std::opt` through
    /// `simplifyGraph`, `std::cxx::inline`, `::devirtualize` and `::specialize` on their own
    /// instances, cleared where their run starts — and a run given none is refused rather than
    /// counted in a local, which would spend the whole `growth_budget` again on the next run and
    /// say nothing about it (engine.cpp).
    size_t *growthSpentNodes = nullptr;
    InlineRewriteConfig inlineConfig{};
    /// Restrict algebra to strictly equivalent floating-point rewrites. By default local
    /// reassociation is allowed; precision changes and approximate functions are not implied.
    bool safeFloatingPoint = false;
    /// Hand the graphs the generic passes skip (a screen says the pass has nothing to do there,
    /// or the pass already left that content alone) to the pass anyway and fail when it rewrites
    /// one: a test of the screens (generic/rewrite.h), which must admit every graph a rewrite
    /// applies to.
    /// Runs of the rewrite in a row that may each change the same graph before it is reported as
    /// not settling (see settleRunsOf in execute/pass.cpp: an internal bound, exposed for a test).
    size_t settleRuns = 32;
    /// The runs already counted towards `settleRuns`, owned by the pass instance (see
    /// OptimizeRewritePass) and therefore cleared when a run starts. Not a static in the engine: a
    /// count that outlived the program it was counting would report a run of one program against
    /// the next, and nothing in a count of runs belongs to the process rather than to a pass.
    /// **Required** by `applyOptimizeRewritePass`: every pass that runs the rewrite keeps one
    /// (`std::opt`, `std::cxx::inline`, `std::cxx::devirtualize`, `std::cxx::specialize`), and a
    /// run given none is refused rather than counted from zero in a local, which would hide the
    /// rewrite that never settles (engine.cpp).
    SettleStreak *settleStreak = nullptr;
    bool checkScreens = false;
};
