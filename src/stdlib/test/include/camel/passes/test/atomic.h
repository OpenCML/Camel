// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only checks of the `atomic` block's two halves that a program cannot reach on its own: the
 * use-site rule of `exclusive` as the commit asks it, and the lock manager of the parallel
 * scheduler.
 *
 * The rule: an EACH body drafted here holds one access to an `exclusive` resource. Outside an
 * `atomic` block the commit is refused (`RuntimeDiag::PassExclusiveOutsideAtomic`); the same access
 * inside an Atomic region of the body is accepted.
 *
 *   ATOMIC_RULE outside refused=<yes|no> code=<diagnostic code> text=<the refusal>
 *   ATOMIC_RULE inside accepted=<yes|no>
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
