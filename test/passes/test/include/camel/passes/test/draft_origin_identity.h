// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* `test::draft_origin_identity`: what the record of a draft node's origin answers when two drafts
 * hand out the same node number, and what is left in it when drafts die. The reading is in the
 * pass, the assertions are in `test/plans/feat/runtime/draft_origin_identity.plan.toml`. */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kDraftOriginIdentityTestPass = "test:draft_origin_identity";
class DraftOriginIdentityTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};