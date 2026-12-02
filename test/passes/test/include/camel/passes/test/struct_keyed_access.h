// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only: the commit-time check that a struct's member is read by key, never by place.
 *
 * No Camel program writes that graph. The front end keeps the two reads apart -- a member read by
 * place is `addMemberReadNode(target, at)` and one by name is `addMemberReadNode(target, key)`, both reached
 * from `memberReadNodeOf` (src/compile/src/gir/builder_control.cpp) -- and a by-place read is only
 * given a type when its source is a tuple (`nodeResultType`, src/kernel/runtime/draft_types.cpp). A
 * rewritten graph is what can carry a by-place read of a struct: the by-place node of a generic
 * access, kept while the value it reads becomes a struct. So the test of the check is a pass that
 * gives a graph exactly that node through the draft API, the way a rewrite could.
 *
 * Before the check existed the node VM ran such a node (it dispatches on the node's own kind,
 * `runAccess` in src/stdlib/std/exec/shaped_operators.cpp) while the bytecode compiler refused it
 * ("ACCS struct access must be keyed.", src/stdlib/std/fvm/compile.cpp). The refused commit leaves
 * the program as it was, so the case still prints what it printed.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kStructKeyedAccessTestPass = "test:struct_keyed_access";
class StructKeyedAccessTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};