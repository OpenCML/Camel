// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The type-checking stage: the construction tree in, the same tree with its expressions typed in
 * the side table (compile/gct/typed_tree.h) out. The stage reads the tree's shapes and the types
 * written in it; it builds no graph and asks no graph builder for an answer.
 *
 * One checker runs for one module's construction tree, after the tree is built and after the
 * module's name phase (its declarations and export set are in the program's name table), before
 * the graph builder declares or builds the module. What a written name means is asked of that
 * table, in the one row order (compile/src/name_layers.h), and is not decided again here.
 */

#pragma once

#include <map>
#include <memory>

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/core/error/diagnostics.h"

namespace camel::core::module {
class Module;
}

namespace camel::compile::name {
class NameTable;
}

namespace camel::compile::typecheck {

class OverloadCandidateSource;
struct GenericsState;

class TypeChecker : public gct::TypedBodySource {
  public:
    TypeChecker(
        gct::Tree &tree, camel::core::error::diagnostics_ptr_t diagnostics,
        const camel::core::module::Module &module, const camel::compile::name::NameTable &names,
        OverloadCandidateSource *candidates = nullptr, GenericsState *generics = nullptr);
    ~TypeChecker();

    TypeChecker(const TypeChecker &)            = delete;
    TypeChecker &operator=(const TypeChecker &) = delete;

    /// Types the expressions of the tree into `tree.typed()`.
    void check();

    /// The checked copy of one generic function body in an instance context (see
    /// gct::TypedBodySource). The copy is made once per canonical `key` and kept in the program's
    /// instance table; `constas` are the values its compile-time parameters take, and
    /// `enclosingConstas` the values the body the declaration is written in holds.
    gct::node_ptr_t instanceFunction(
        const gct::Node *function, camel::core::type::Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas = nullptr,
        const std::map<std::string, camel::core::data::data_ptr_t> *enclosingConstas =
            nullptr) override;

    /// The checked copy of a rest/with-rest declaration body for one call expansion (see
    /// gct::TypedBodySource::restFunction). The copy is made once per canonical `key` and kept
    /// in the program's instance table with its records.
    gct::node_ptr_t restFunction(
        const gct::Node *function, camel::core::type::Type *instanceType,
        const camel::core::type::type_bindings_t &bindings, const std::string &key,
        const std::map<std::string, camel::core::data::data_ptr_t> *constas,
        const gct::Node *call) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace camel::compile::typecheck