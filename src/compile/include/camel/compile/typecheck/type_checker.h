// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking stage: the construction tree in, the same tree with its expressions typed in
 * the side table (compile/gct/typed_tree.h) out. The stage reads the tree's shapes and the types
 * written in it; it builds no graph and asks no graph builder for an answer.
 *
 * One checker runs for one module's construction tree, after the tree is built and before the
 * graph builder declares or builds the module.
 */

#pragma once

#include <memory>

#include "camel/compile/gct/tree.h"
#include "camel/core/error/diagnostics.h"

namespace camel::compile::typecheck {

class TypeChecker {
  public:
    TypeChecker(gct::Tree &tree, camel::core::error::diagnostics_ptr_t diagnostics);
    ~TypeChecker();

    TypeChecker(const TypeChecker &)            = delete;
    TypeChecker &operator=(const TypeChecker &) = delete;

    /// Types the expressions of the tree into `tree.typed()`.
    void check();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace camel::compile::typecheck