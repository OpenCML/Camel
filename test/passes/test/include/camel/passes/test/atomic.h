// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only checks of the two use-site rules of `do atomic` that a program cannot reach on its own,
 * and of the lock manager of the parallel scheduler.
 *
 * The `exclusive` rule: an EACH body drafted here holds one access to an `exclusive` resource.
 * Outside an `atomic` block the commit is refused (`RuntimeDiag::PassExclusiveOutsideAtomic`); the
 * same access inside an Atomic region of the body is accepted.
 *
 *   ATOMIC_RULE outside refused=<yes|no> code=<the code, eight hex digits> text=<the refusal>
 *   ATOMIC_RULE inside accepted=<yes|no>
 *
 * The place of an Atomic region (design concurrency, layer 4: `Atomic` 区域只出现在 `EACH` 的体里):
 * the reading is printed first for the graph the program already is -- the front end builds an
 * Atomic region only from `each ... do atomic`, so a program's own graph is where the rule is seen
 * saying nothing -- and then for the graphs two commits produce from drafts that put the same
 * region, with the same lock and the same access, in the graph's own body and in an EACH body. The
 * commit publishes both: the rule is read here, not asked of the commit (`atomicPlacementViolation`,
 * resources.h, says why), so a graph that names such a region is reported and nothing is refused.
 *
 *   ATOMIC_PLACEMENT program reports=<0|1> [text=<the refusal>]
 *   ATOMIC_PLACEMENT outside reports=<0|1> [check=<the check> diag=<the diagnostic's name> text=<the refusal>]
 *   ATOMIC_PLACEMENT inside reports=<0|1> [check=<the check> diag=<the diagnostic's name> text=<the refusal>]
 *
 * `check` and `diag` name the reading's identity (`commitCheckName`, and the name the catalogue gives
 * `commitViolationDiag`), so a plan pins which diagnostic a graph outside the body is reported as and
 * not only its wording. `diag` is the name and not the number: the number this print once carried was
 * the enum's section-relative value (`00000229`), which is a different thing from the code a report
 * carries (`0x04000229`).
 *
 * The lock manager: threads run blocks that lock the same resources in different written orders,
 * and the counters they keep are exact; the guard gives its resources back when the block faults;
 * the canonical order is the one the header states; a block entered under another is refused.
 *
 *   ATOMIC_LOCKS order=<targets> exact=<yes|no> released_on_fault=<yes|no> nested=<refused|taken>
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kAtomicTestPass = "test:atomic";

class AtomicTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/// The pass whose only work is a commit the checks refuse: it drafts the round the reading would lock
/// outside `atomic` and lets the refusal leave `apply` as the exception it is, so the runner records
/// the diagnostic a refused commit is -- a pass that catches it would read the refusal as a value and
/// nothing would be recorded.
inline constexpr const char *kAtomicRefusalPass = "test:atomic_refusal";

class AtomicRefusalPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/// The pass that asks a commit the declaration's question: it publishes the body the program already
/// has under a concrete type that names nothing, so the body reaches past the declaration and the
/// refusal is the `DeclaredEffectExceeded` reading rather than a value the program could handle.
inline constexpr const char *kDeclaredEffectPass = "test:declared_effect";

class DeclaredEffectPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
