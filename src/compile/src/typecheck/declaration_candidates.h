// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The declaration side's candidate source: generic function candidates are read from the
 * declaration templates a module's generic entities carry, with the declaration the name table
 * pairs each template with. The ordinary functions, native declarations and operator rules are
 * still gathered by the graph builder's adapter, which this source composes with (`rest_`): the
 * template candidates are created here, in the entity position of that adapter's candidate order.
 *
 * Nothing here reads a graph or the graph builder's templates: a template is a declaration fact
 * (camel/compile/template.h), and a candidate names the declaration it came from.
 */

#pragma once

#include "candidate_source.h"

#include "camel/compile/template.h"

#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::module {
class Module;
class ProgramExports;
} // namespace camel::core::module

namespace camel::compile::name {
class NameTable;
struct Declaration;
} // namespace camel::compile::name

namespace camel::compile::typecheck {

class DeclarationCandidates final : public OverloadCandidateSource {
  public:
    DeclarationCandidates(const camel::compile::name::NameTable &names);

    /// The adapter that supplies the candidates this source does not make itself.
    void setRest(OverloadCandidateSource *rest) { rest_ = rest; }

    std::vector<Candidate> nameCandidates(
        const camel::core::module::Module &user, const std::string &name, bool imported,
        bool builtin) override;

    std::vector<Candidate> operatorCandidates(
        const camel::core::module::Module &user, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, bool declaringModules,
        std::optional<camel::core::OperId> operatorRef = std::nullopt) override;

    std::vector<Candidate> mergeRuleDeclarations(std::vector<Candidate> candidates) const override;

    /// A native group name (the prelude's `len`, a tensor module's `sum`) is not a row the
    /// declaration side spells; the graph builder's adapter knows the names it calls by group, so
    /// the checker asks that adapter rather than reading a row of its own.
    bool hasProgramOperatorOverloads(const std::string &group) override;

    bool
    isOperatorGroupName(const camel::core::module::Module &user, const std::string &name) override;

    camel::core::type::Type *rangeValueType() const override;
    camel::core::type::Type *rangeArrayType() const override;

  private:
    const camel::compile::name::NameTable &names_;
    OverloadCandidateSource *rest_ = nullptr;

    /// The adapter's candidates with this source's generic templates: the template provider is
    /// installed for the one gather, so an entity's generic templates are made here in the
    /// entity's candidate position and the adapter reads no templates of its own. Every call
    /// that gathers entities goes through this one place.
    std::vector<Candidate>
    withDeclarationTemplates(const std::function<std::vector<Candidate>()> &gather);

    /// One candidate per declaration template of the entity's generic payload, in payload order.
    void appendTemplates(
        std::vector<Candidate> &out, const camel::core::module::Entity &entity, int layer) const;

    /// The name table's declaration paired with `tmpl` in its declaring module, when the table
    /// has one (so a candidate gathered from the row and one gathered here deduplicate to one).
    const camel::compile::name::Declaration *declarationOf(
        const camel::compile::Template &tmpl, const camel::core::module::Module *owner) const;
};

} // namespace camel::compile::typecheck