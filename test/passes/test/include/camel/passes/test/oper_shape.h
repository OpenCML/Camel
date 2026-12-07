// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::oper_shape` prints the shape every operator of the program answers, once per
 * form -- `[OPER_SHAPE] oper=<uri> shape=<shape>` -- where the form is the operator a node names.
 * The question is the operator's (`camel/execute/shaped_operators.h`, `shapeOfOperation`), not the
 * representation's, so the two writings of one operation make one line.
 *
 * After those lines it prints one count per form, `[OPER_SHAPE_COUNT] oper=<uri> nodes=<n>`: how
 * many nodes named the operator. The set of forms cannot say how many writings a program used --
 * one line per form, however many nodes made it -- so a reader that has to hold both writings of
 * one operator in place reads the count.
 *
 * The program is returned unchanged.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kOperShapeTestPass = "test:oper_shape";

class OperShapeTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
