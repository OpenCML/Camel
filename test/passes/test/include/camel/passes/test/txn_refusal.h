// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::txn_refusal`: what the transaction's constructions leave when they refuse (`pick`, `loop`,
 * `each`), what `pick`'s close hook says about its type and its results, and the reasons `replace`
 * and `erase` hand back. The reading is in the pass, the assertions are in
 * `test/plans/feat/runtime/txn_refusal.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kTxnRefusalTestPass = "test:txn_refusal";
class TxnRefusalTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
