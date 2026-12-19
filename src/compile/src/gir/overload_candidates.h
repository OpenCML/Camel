// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph builder's adapter for the overload resolver's candidate source: the one place that
 * reads what the program exports and the entities the prelude/built-ins carry, and hands the
 * checker declaration-level candidates.
 *
 * It reads graphs only to name the declaration a graph was made from. No graph is handed back, no
 * graph is built, and nothing the graph builder later reads is changed. The operator layer is not
 * wired here: the checker runs before the builder declares this module's operator tables, so the
 * operator entry reports `typecheck.candidates.operator_unwired` and returns no candidates.
 */

#pragma once

#include "src/compile/src/typecheck/candidate_source.h"

#include <vector>

namespace camel::core::module {
class Module;
}

namespace camel::compile::gir {

class Builder;

class OverloadCandidates final : public camel::compile::typecheck::OverloadCandidateSource {
  public:
    OverloadCandidates(Builder &builder, const camel::core::module::Module &user);

    std::vector<camel::compile::typecheck::Candidate> nameCandidates(
        const camel::core::module::Module &user, const std::string &name, bool imported,
        bool builtin) override;

    std::vector<camel::compile::typecheck::Candidate>
    operatorCandidates(const camel::core::module::Module &user, const std::string &group) override;

  private:
    Builder &builder_;
    const camel::core::module::Module &user_;

    const camel::compile::name::Declaration *
    declarationOf(const camel::core::module::Module *owner, const gct::Node *node) const;

    bool appendGraph(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *graph, int layer) const;

    bool appendTemplate(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *templateHandle,
        int layer) const;

    int layerOf(const camel::core::module::Module *owner) const;

    void appendEntity(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *entityHandle,
        int layer) const;
};

} // namespace camel::compile::gir