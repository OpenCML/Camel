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

    std::vector<camel::compile::typecheck::Candidate> operatorCandidates(
        const camel::core::module::Module &user, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes, bool declaringModules,
        std::optional<camel::core::OperId> operatorRef = std::nullopt) override;

    std::vector<camel::compile::typecheck::Candidate> mergeRuleDeclarations(
        std::vector<camel::compile::typecheck::Candidate> candidates) const override;

    bool
    isOperatorGroupName(const camel::core::module::Module &user, const std::string &name) override;

    bool hasProgramOperatorOverloads(const std::string &group) override;

    camel::core::type::Type *rangeValueType() const override;
    camel::core::type::Type *rangeArrayType() const override;

    /// The declaration side's template candidates: an entity's generic templates are gathered by
    /// the provider in the entity's candidate position instead of from the graph builder's
    /// templates; every entity path of this source asks it.
    void setTemplateProvider(TemplateCandidateProvider provider) override;
    std::string nativeUriOf(const gct::Node *node) const override;

  private:
    Builder &builder_;
    const camel::core::module::Module &user_;

    TemplateCandidateProvider templateProvider_;

    /// The operator groups the gathered candidates point into: they outlive the graph builder's
    /// export caches they were gathered from. A typed call records its group, and that body is
    /// built after the check that typed it has been replaced, so the program keeps the group as
    /// well (`Builder::keepCheckedOperatorGroup`) for as long as its units hold the typed tree.
    mutable std::vector<::oper_group_ptr_t> operatorGroups_;

    const camel::compile::name::Declaration *
    declarationOf(const camel::core::module::Module *owner, const gct::Node *node) const;

    bool appendGraph(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *graph, int layer) const;

    /// A declaration of the current module's operator group and the FUNC node its body built, if
    /// the name table can pair them. The node is the declaration's function, not a graph.
    const gct::Node *functionNodeOf(const camel::compile::name::Declaration &declaration) const;

    bool appendDeclaration(
        std::vector<camel::compile::typecheck::Candidate> &out,
        const camel::compile::name::Declaration &declaration, int layer) const;

    int layerOf(const camel::core::module::Module *owner) const;

    /// Design principles 7.7: the operators of a numeric array belong to the module that declares
    /// them, which is `tensor`. A call of one of the operators the language gives a numeric array,
    /// with a numeric array among its operands, reads that module's operator group for the
    /// operator as candidates when this unit has not imported the module: the unit is recorded as
    /// reading that module's interface (its closure and cache key count the read), and none of the
    /// module's names is imported. A use of another operator, a module that imported `tensor` and
    /// an operand whose element type is still a type variable (its instance asks again) add none.
    void appendArrayOperatorCandidates(
        const camel::core::module::Module &user, const std::string &group,
        const camel::core::type::type_vec_t &withTypes,
        const camel::core::type::type_vec_t &normTypes,
        std::vector<camel::compile::typecheck::Candidate> &out);

    void appendEntity(
        std::vector<camel::compile::typecheck::Candidate> &out, const void *entityHandle,
        int layer) const;

    /// The rules of one operator group, each as an `OperatorRule` candidate. The group is the
    /// identity a compiler-emitted operator DREF carries (`graph:graph_of`), which no source row
    /// spells as a declaration.
    void appendRuleGroup(
        std::vector<camel::compile::typecheck::Candidate> &out, const ::oper_group_ptr_t &group,
        int layer) const;

    /// A body-less native declaration as an ordinary function candidate: it has a written
    /// signature like any other function, and a call of its name resolves through the ordinary
    /// call path. A native name that is also an operator keeps its rule candidates; this adds the
    /// function form a call of the name uses.
    bool appendNativeDeclaration(
        std::vector<camel::compile::typecheck::Candidate> &out,
        const camel::core::module::Module *owner,
        const camel::compile::name::Declaration *declaration,
        camel::core::type::FunctionType *signature, int layer, const std::string &nativeUri) const;

    /// The body-less declarations of one module, by the name a call writes.
    void appendModuleNativeFunctions(
        std::vector<camel::compile::typecheck::Candidate> &out, const std::string &name,
        const camel::core::module::Module *owner, int layer) const;

    /// The operator declarations a module's record states as facts (the ambient prelude declared
    /// from its record), which no declaration node of the module's tree carries: the module's own
    /// candidates of an operator group, on the same layer as its read declarations.
    void appendCatalogueOperatorFacts(
        std::vector<camel::compile::typecheck::Candidate> &out, const std::string &group,
        const camel::core::module::Module *owner, int layer) const;

    /// The functions and generic templates of one module written with a body, by the name a call
    /// writes. A name that is also a native operator group can export in a form (`Skip`,
    /// `NativeOnly`) that leaves those program declarations out of the exported entity, so they
    /// are read from the name table directly.
    void appendModuleProgramFunctions(
        std::vector<camel::compile::typecheck::Candidate> &out, const std::string &name,
        const camel::core::module::Module *owner, int layer) const;
};

} // namespace camel::compile::gir
