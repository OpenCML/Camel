// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::indirect_entry`: what a function-value call site does when the version entry it cached
 * for its callee is retired, the entry's bytecode range is given back, and another graph takes
 * that range before the site is called again. The site must reach the callee's new entry, not
 * the pc the range held before. The reading is in the pass, the assertions are in
 * `test/plans/feat/runtime/indirect_entry.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kIndirectEntryTestPass = "test:indirect_entry";
class IndirectEntryTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    /// Whether the reading has been made and printed. A rewrite pass is applied once per graph of
    /// the program; the reading is about one call site and not about any graph, so it is made
    /// once.
    bool reported_ = false;
};
