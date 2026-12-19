// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY passes over the graph facts (camel/facts/facts.h). They can only be named when a
 * test pipeline names them (fault.h). Each prints one line per check, `FACTS <check> <result>`.
 *
 * `test::facts` exercises the one fact store on a compiled program: typed access, the class (i)
 * answer read from the graph, a class (iii) fact under its target hash, a cross-graph fact, the
 * validator, a commit that changes only `main` (facts on `main` and the root that reaches it read
 * stale, facts on `f` stay valid), a declaration that moves the epoch (facts that read
 * declarations go stale and the others stay), invalidation, and a store whose owner supplies no
 * function binding (a computation that needs the owner's binding answers nothing and never
 * dereferences a null binding). It needs a program whose `main` calls a function `f` that does
 * not call `main`.
 *
 * `test::facts_closure` is the minimal closure case: a fact of an Anchors kind on `main`, whose
 * graph is not touched, reads stale after a commit changes the callee `f` it reaches. The
 * caller's revision is kept, the callee's is new, and the caller's fact is still invalidated. It
 * returns the changed program.
 *
 * `test::facts_seed` and `test::facts_check` bracket other passes (rewrites interact with facts,
 * design 10.5): `camel p.cml test::facts_seed std::cxx::inline test::facts_check`. The first
 * computes every core fact of the program and prints how many of each kind (`FACTS seeded <kind>
 * <n>`), the declaration epoch it stamped them with (`FACTS epoch seed=<n>`) and each graph's
 * revision (`FACTS seed revision <graph> <n>`). The second prints the epoch and revisions it finds
 * (`FACTS epoch check=<n>`, `FACTS check revision <graph> <n>`), then reads every stored fact
 * against the program as it is now and prints, per graph, how many are valid, revalidated and
 * stale, per kind on a graph how many of that kind are (`FACTS graph kind <graph> <kind>
 * valid=.. revalidated=.. stale=..`), and how many are about graphs the program no longer has
 * (`FACTS graph <name> valid=.. revalidated=.. stale=..`, `FACTS gone <n>`). It then computes
 * again what was stale, reads every fact a consumer could still read (its graphs and nodes exist)
 * and prints `FACTS after recompute valid=.. stale=.. gone=<n>`: no readable fact may be stale
 * after the recompute. Finally it verifies every stored fact against a fresh computation
 * (`FACTS verify equal=<n> differ=<n>`): a pass's rewrite is never reused silently. Comparing the
 * two epochs and the two sets of revisions says *why* a fact went stale: a new revision means the
 * graph changed, a new epoch means a declaration did.
 *
 * `test::facts_load_rules` loads the `rules` library (and through it `math`) before the facts are
 * seeded, and prints the declaration epoch before and after (`FACTS rules_loaded epoch <before> ->
 * <after>`). It returns the program unchanged. It is the control for measuring the cost of
 * invalidation by the declaration epoch: the same pipeline without it lets `std::opt`'s
 * algebra stage load `rules` after the facts exist, so those facts go stale although their graphs
 * did not change.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kFactsTestPass = "test:facts";

inline constexpr const char *kFactClosureTestPass = "test:facts_closure";

inline constexpr const char *kFactLoadRulesTestPass = "test:facts_load_rules";

inline constexpr const char *kFactSeedTestPass  = "test:facts_seed";
inline constexpr const char *kFactCheckTestPass = "test:facts_check";

inline constexpr const char *kFactUpstreamSeedTestPass  = "test:facts_upstream_seed";
inline constexpr const char *kFactUpstreamCheckTestPass = "test:facts_upstream_check";

class FactsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class FactClosureTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class FactLoadRulesTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class FactSeedTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class FactCheckTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/// `test::facts_upstream_seed` reads the index instance of a node whose operator takes an integer
/// array constant, then changes that constant (the same integers in the other order, in the static
/// slot the node already names). `test::facts_upstream_check` collects the version it replaced and
/// says whether the instance fact was carried to the new one and whether it is computed again
/// differently: a fact that read a constant must not outlive the constant's value.
class FactUpstreamSeedTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class FactUpstreamCheckTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};