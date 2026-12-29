// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "declaration_candidates.h"

#include "name_table.h"

#include "camel/core/context/context.h"
#include "camel/core/module/module.h"
#include "camel/utils/phase_timer.h"

#include <string>
#include <utility>

namespace camel::compile::typecheck {

DeclarationCandidates::DeclarationCandidates(const camel::compile::name::NameTable &names)
    : names_(names) {}

const camel::compile::name::Declaration *DeclarationCandidates::declarationOf(
    const camel::compile::Template &tmpl, const camel::core::module::Module *owner) const {
    if (owner == nullptr || tmpl.name.empty()) {
        return nullptr;
    }
    const camel::compile::name::ModuleNames *names = names_.find(owner);
    if (names == nullptr) {
        return nullptr;
    }
    const auto found = names->generics.find(tmpl.name);
    if (found == names->generics.end()) {
        return nullptr;
    }
    for (const camel::compile::name::Declaration *declaration : found->second) {
        if (declaration != nullptr && declaration->templateDecl == &tmpl) {
            return declaration;
        }
    }
    return nullptr;
}

void DeclarationCandidates::appendTemplates(
    std::vector<Candidate> &out, const camel::core::module::Entity &entity, int layer) const {
    for (const camel::compile::TemplatePtr &tmpl : camel::compile::templatesOfEntity(entity)) {
        if (tmpl == nullptr || tmpl->func == nullptr || tmpl->module == nullptr) {
            camel::utils::phase::count("typecheck.candidates.unmapped", 1);
            continue;
        }
        Candidate candidate;
        candidate.form            = Candidate::Form::CamelGeneric;
        candidate.genericTemplate = true;
        candidate.templateDecl    = tmpl.get();
        candidate.node            = tmpl->func;
        candidate.module          = tmpl->module;
        candidate.moduleName      = tmpl->module->name();
        candidate.declaration     = declarationOf(*tmpl, tmpl->module);
        candidate.signature       = tmpl->funcType;
        // A prelude/imported native generic declaration names its implementation (`from
        // 'module:function'`); a use selected as this template has to be able to find the rule.
        candidate.nativeUri = rest_ != nullptr ? rest_->nativeUriOf(tmpl->func) : std::string{};
        candidate.headParams      = tmpl->headParams;
        candidate.when            = tmpl->when;
        candidate.defaults        = tmpl->defaults;
        candidate.layer           = layer;
        if (tmpl->funcType != nullptr) {
            candidate.restParams    = tmpl->funcType->hasRest();
            candidate.withRest      = tmpl->funcType->hasWithRest();
        }
        camel::utils::phase::count("typecheck.candidates.generic.from_declaration", 1);
        out.push_back(std::move(candidate));
    }
}

std::vector<Candidate> DeclarationCandidates::withDeclarationTemplates(
    const std::function<std::vector<Candidate>()> &gather) {
    if (rest_ == nullptr) {
        return {};
    }
    rest_->setTemplateProvider(
        [this](const camel::core::module::Entity &entity, int layer, std::vector<Candidate> &out) {
            appendTemplates(out, entity, layer);
        });
    return gather();
}

std::vector<Candidate> DeclarationCandidates::nameCandidates(
    const camel::core::module::Module &user, const std::string &name, bool imported, bool builtin) {
    return withDeclarationTemplates(
        [&] { return rest_->nameCandidates(user, name, imported, builtin); });
}

std::vector<Candidate> DeclarationCandidates::operatorCandidates(
    const camel::core::module::Module &user, const std::string &group,
    const camel::core::type::type_vec_t &withTypes, const camel::core::type::type_vec_t &normTypes,
    bool declaringModules, std::optional<camel::core::OperId> operatorRef) {
    return withDeclarationTemplates([&] {
        return rest_
            ->operatorCandidates(user, group, withTypes, normTypes, declaringModules, operatorRef);
    });
}

std::vector<Candidate>
DeclarationCandidates::mergeRuleDeclarations(std::vector<Candidate> candidates) const {
    return rest_ != nullptr ? rest_->mergeRuleDeclarations(std::move(candidates))
                            : std::move(candidates);
}

bool DeclarationCandidates::hasProgramOperatorOverloads(const std::string &group) {
    return rest_ != nullptr && rest_->hasProgramOperatorOverloads(group);
}

bool DeclarationCandidates::isOperatorGroupName(
    const camel::core::module::Module &user, const std::string &name) {
    return rest_ != nullptr && rest_->isOperatorGroupName(user, name);
}

camel::core::type::Type *DeclarationCandidates::rangeValueType() const {
    return rest_ != nullptr ? rest_->rangeValueType() : nullptr;
}

camel::core::type::Type *DeclarationCandidates::rangeArrayType() const {
    return rest_ != nullptr ? rest_->rangeArrayType() : nullptr;
}

} // namespace camel::compile::typecheck