// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/template.h"

#include "camel/core/module/module.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/members.h"
#include "core/module/entity_internal.h"

#include <utility>

namespace camel::compile {

std::vector<std::shared_ptr<void>> makeTemplatePayload(const std::vector<TemplatePtr> &templates) {
    std::vector<std::shared_ptr<void>> payload;
    payload.reserve(templates.size());
    for (const TemplatePtr &tmpl : templates) {
        if (tmpl == nullptr) {
            continue;
        }
        payload.push_back(
            std::const_pointer_cast<void>(std::static_pointer_cast<const void>(tmpl)));
    }
    return payload;
}

std::vector<TemplatePtr> templatesOfEntity(const camel::core::module::Entity &entity) {
    using camel::core::module::detail::EntityAccess;
    if (!EntityAccess::isGenericTemplate(entity)) {
        return {};
    }
    const auto &payload = EntityAccess::genericTemplates(entity);
    std::vector<TemplatePtr> templates;
    templates.reserve(payload.size());
    for (const std::shared_ptr<void> &one : payload) {
        if (one != nullptr) {
            templates.push_back(std::static_pointer_cast<const Template>(one));
        }
    }
    return templates;
}

bool isResourceGenericTemplate(
    const gct::Node *func, camel::core::type::FunctionType *signature, bool headHasTypeParameters) {
    if (headHasTypeParameters || func == nullptr || signature == nullptr || func->name().empty()) {
        return false;
    }
    if (func->type() != gct::NodeKind::FUNC && func->type() != gct::NodeKind::DECL) {
        return false;
    }
    if (func->nativeDeclaration()) {
        return false;
    }
    if (func->type() == gct::NodeKind::FUNC &&
        (func->ruleBinding() || func->ruleSide() != gct::RuleSide::None)) {
        return false;
    }
    if (camel::core::type::containsTypeVar(signature) || signature->hasRest() ||
        signature->hasConstas() || signature->hasWithRest()) {
        return false;
    }
    return camel::core::type::hasOpenResourceParameter(signature);
}

bool isResourceGenericTemplate(const Template &tmpl) {
    if (!tmpl.headParams.empty() || tmpl.name.empty() || tmpl.func == nullptr ||
        tmpl.funcType == nullptr || tmpl.func->type() != gct::NodeKind::FUNC) {
        return false;
    }
    return isResourceGenericTemplate(tmpl.func, tmpl.funcType, false);
}

void TemplateStore::add(TemplatePtr tmpl) {
    if (tmpl == nullptr || tmpl->func == nullptr) {
        return;
    }
    byFunc_.emplace(tmpl->func, std::move(tmpl));
}

const Template *TemplateStore::find(const gct::Node *func) const { return findShared(func).get(); }

TemplatePtr TemplateStore::findShared(const gct::Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto found = byFunc_.find(func);
    return found == byFunc_.end() ? nullptr : found->second;
}

} // namespace camel::compile