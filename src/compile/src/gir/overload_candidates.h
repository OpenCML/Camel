// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph builder's adapter for the overload resolver's candidate source: the one place that
 * reads what the program exports and the entities the prelude/built-ins carry, and hands the
 * checker declaration-level candidates.
 *
 * It reads graphs only to name the declaration a graph was made from. No graph is handed back, no
 * graph is built, and nothing the graph builder later reads is changed. The operator entry reads
 * the current module's operator declarations from the name table, the imported operator overload
 * entities from the program exports, and the prelude's operator overloads from the same tables.
 */

#pragma once

#include "src/compile/src/typecheck/candidate_source.h"

#include "camel/core/operator.h"

#include <unordered_map>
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

    /// The operator candidates of one group: the declaration/entity layer does not change while
    /// the checker runs, so the same group is gathered once.
    mutable std::unordered_map<std::string, std::vector<camel::compile::typecheck::Candidate>>
        operatorCache_;

    /// The operator groups the gathered candidates point into. The candidate cache outlives the
    /// graph builder's export caches it was gathered from (generic bodies are checked on demand
    /// after the module loading step), so it keeps the groups alive for its own lifetime.
    mutable std::vector<::oper_group_ptr_t> operatorGroups_;

    const camel::compile::name::Declaration *
    declarationOf(const camel::core::module::Module *owner, const gct::Node *node) const;

    bool appendGraph(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *graph, int layer) const;

    bool appendTemplate(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *templateHandle,
        int layer) const;

    /// A declaration of the current module's operator group and the FUNC node its body built, if
    /// the name table can pair them. The node is the declaration's function, not a graph.
    const gct::Node *functionNodeOf(const camel::compile::name::Declaration &declaration) const;

    bool appendDeclaration(
        std::vector<camel::compile::typecheck::Candidate> &out,
        const camel::compile::name::Declaration &declaration, int layer) const;

    int layerOf(const camel::core::module::Module *owner) const;

    void appendEntity(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *entityHandle,
        int layer) const;
};

} // namespace camel::compile::gir