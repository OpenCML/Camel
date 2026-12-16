// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Generic graph optimizations. Algebra recognizes core scalar arithmetic by OperId;
 * the other passes consult declared properties, never module-specific knowledge:
 *
 *   std::cxx::fold  evaluates pure operators whose inputs are all static and
 *                   replaces them by static values, and replaces an element
 *                   projected out of a tuple built in the same graph by the
 *                   value filled there;
 *   std::cxx::cse   merges pure operator nodes with identical operator and
 *                   inputs;
 *   std::cxx::algebra combines local scalar arithmetic, with optional safe_fp mode;
 *   std::cxx::dce   removes pure operator (and value-only) nodes whose results
 *                   are unused, and GATEs used only for control;
 *                   also bypasses non-anchor GATEs by transferring waits to mandatory users,
 *                   within an edge-growth budget;
 *                   their ordering is transferred to their control users.
 *   std::cxx::order removes ordering edges already implied by a path of ordering edges, within a
 *                   work budget (docs/design/effects/edges.cn.md 5.4). It still removes control
 *                   edges implied by mandatory data/control paths until the control-edge kind is
 *                   gone, without changing branch boundaries or arm anchors.
 *
 * std::opt runs call rewriting, fold, cse, algebra and dce to a fixpoint, then order once.
 *
 * Together with call rewriting (devirtualization, which also turns calls of closures
 * built in the caller into direct calls of a lambda-lifted graph, and
 * inlining), they collapse the pullback closures of autodiff into straight-line
 * code when the program is static.
 *
 * These passes keep side-effect ordering intact: when a node on a control chain
 * (every call in `sync` code is on one) is replaced, all of its users inherit
 * its control predecessors, and nodes that anchor the graph (exit, output,
 * return, branch-arm heads and tails) keep their identities. Algebra may rewrite an
 * anchor's arithmetic in place while retaining its dependencies.
 */

#pragma once

#include "camel/execute/pass/opt.h"
#include "camel/passes/opt/config.h"

class ConstantFoldPass : public RuntimeGraphRewritePass {
  public:
    explicit ConstantFoldPass(
        const camel::core::context::context_ptr_t &ctx, size_t constantBudgetBytes)
        : RuntimeGraphRewritePass(ctx), constantBudgetBytes_(constantBudgetBytes) {}
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    /// Bytes of constants this pass may materialize: the `constant_budget` parameter the pass
    /// declares, read by the pipeline (`constantBudgetOf`). The number is the declaration's and no
    /// default is stated here (config.h).
    size_t constantBudgetBytes_;
};

class CommonSubexpressionPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/// The integer neutral-element reference mode of `std::cxx::algebra neutral_only=true`. The
/// algebraic simplification itself is the rules library's pass (`rules::simplify`, registered
/// under the core name); this class keeps the documented reference the Camel-pass tests compare
/// against, and has no algebraic laws beyond `x + 0`, `0 + x`, `x - 0`, `x * 1`, `1 * x`.
class AlgebraPass : public RuntimeGraphRewritePass {
  public:
    explicit AlgebraPass(
        const camel::core::context::context_ptr_t &ctx, bool neutralOnly = false)
        : RuntimeGraphRewritePass(ctx), neutralOnly_(neutralOnly) {}
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    bool neutralOnly_;
};


class DeadCodePass : public RuntimeGraphRewritePass {
  public:
    explicit DeadCodePass(const camel::core::context::context_ptr_t &ctx, bool valuesOnly = false)
        : RuntimeGraphRewritePass(ctx), valuesOnly_(valuesOnly) {}
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    bool valuesOnly_;
};

/// std::cxx::order: the transitive reduction over a graph's ordering edges (docs/design/effects/
/// edges.cn.md 5.4). An order edge A -> C goes away when a path of order edges or of one `sync`
/// block's chain already orders the two ends; sync edges themselves are never dropped. The
/// control-edge kind is still in the graph, so until it is removed the pass also drops the CTRL
/// edges a data, sync or control path already orders; the commit that removes that kind drops that
/// half and the CTRL assertions of test/cases/opt/control_contract.py.
class OrderReductionPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/**
 * std::opt: call rewriting, fold, cse, algebra and dce until the program stops
 * changing. The passes feed each other (specializing a call makes a condition constant, folding
 * prunes the branch, which exposes the next call to specialize and inline), so a recursion of
 * static depth unrolls and a static program reduces to straight-line code. Rounds are bounded:
 * a recursion whose depth is not static would otherwise specialize one level deeper each round.
 * Growth is bounded as well (OptimizeRewriteConfig::growthBudget, one budget for all
 * rounds): a recursion with constant arguments that branches (`fib(15)`) would otherwise unroll
 * into its whole call tree; past the budget the remaining calls stay calls.
 */
struct OptimizeRewriteConfig;

/**
 * The type-folder half of `std::cxx::fold`, run once over `program` on its own: a pure operator
 * whose argument types fix its result is replaced by that constant, through the folder the
 * operator registered (`OperatorTable::typeFolder`; `tensor:shape` is
 * `modules/tensor/ops/layout_ops.cpp#shapeFold`, and `tensor:numel` / `tensor:dim` sit beside it
 * in `gradient_ops.cpp`). The fold itself is one function
 * (`src/stdlib/std/cxx/opt/generic/generic.cpp#foldFromTypes`), the one `std::cxx::fold` reaches
 * for a node its arguments do not all fix; this entry point runs it and nothing else, so a pass
 * that reads the shape of a graph before it rewrites it does not have to run the whole stage.
 *
 * That second caller exists because what the fold decides can be the difference between a graph a
 * consumer accepts and one it refuses: `tiles::compile` cuts a `#on(tiles::gpu(0))` scope into
 * segments, a `shape` operator left inside one is an operator no device program exists for
 * (`src/stdlib/tiles/src/graph_regions.cpp#gpuRefusal`), and the constant folded here is a value
 * the segment reads. It runs there before the cut, once per program: folding a segment for itself
 * would fold again for every segment, and each repetition is an operator call and an allocation,
 * which `fusion_group.profile.none` would read as a worse step.
 *
 * Returns the program to continue with (the same one when nothing folded).
 *
 * `constantBudgetBytes` is the caller's declared `constant_budget` (the pipeline's
 * `constantBudgetOf`, kernel/execute/registration.cpp): the fold is `std::cxx::fold`'s, and a pass
 * that runs it as a step of its own declares the same parameter in its own declaration
 * (`tiles::compile`, stdlib/tiles.cml) and hands the value here. No default is stated -- a number
 * written beside the declarations would be a second source of one fact, and the two drift with no
 * reading to show it (config.h).
 */
const camel::runtime::Program *foldTypedOperators(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    size_t constantBudgetBytes);

/**
 * The std::opt fixpoint on `program`, with `config` for its call-rewrite rounds. `program` may
 * be detached from the running program (a function being exported); then the program is left as
 * it is. Stops after `maxRounds` rounds (each unrolls about one more level of a recursion of
 * static depth). `maxRounds` is the caller's number: the entries that call this function state
 * their own bound, and no default is written here -- a caller that names no round is a compile
 * error rather than a bound it never chose. Returns the rewritten program.
 */
const camel::runtime::Program *simplifyGraph(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const OptimizeRewriteConfig &config, std::ostream &os, size_t maxRounds,
    GraphIRPass *caller = nullptr);
