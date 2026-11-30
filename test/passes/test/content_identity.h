// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::content_identity` reads what the definition store answers about identity by
 * content, and prints it as numbers (`DefinitionGraph::contentHash`, camel/runtime/definitions.h:
 * the portable hash of the graph a definition computes, the same in every process).
 *
 * The reading it takes is the pair the criterion asks for: two definitions that compute the same
 * thing, written at two places in one library and reached through two different operators, answer
 * one hash; a definition that differs by one constant answers another. This pass adds no meaning
 * to a definition and changes none -- it declares three definitions from the library
 * `identity_definitions` next to the program, asks the store for each, prints the hash it answers,
 * puts the operators' declarations back the way it found them, and returns the program unchanged.
 *
 * It prints:
 *
 *   * `CONTENT_IDENTITY <function> uri=<uri> graph=<name> hash=<16 hex>` -- one per definition;
 *   * `CONTENT_IDENTITY same_content <1|0>` -- the two written alike answered one hash;
 *   * `CONTENT_IDENTITY one_constant_differs <1|0>` -- the third answered another.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kContentIdentityTestPass = "test:content_identity";

class ContentIdentityTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};