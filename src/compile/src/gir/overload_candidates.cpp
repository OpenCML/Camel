// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_candidates.h"

#include "builder.h"
#include "name_table.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/module/module.h"
#include "camel/core/ref.h"
#include "camel/utils/phase_timer.h"

#include <string>
#include <utility>
#include <vector>

namespace camel::compile::gir {

namespace {

using camel::compile::name::Declaration;
using camel::compile::name::ModuleNames;
using camel::compile::typecheck::Candidate;

/// Whether the declaration `func` stands for is a generic template: its head writes type
/// parameters, its signature keeps a type variable, or it is a rest / constas / `with`-pack
/// function (the graph builder's `isGenericHere`, read at the declaration).
bool genericFunctionNode(const gct::Node *func, const gct::Tree *tree) {
    if (func == nullptr || func->type() != gct::NodeKind::FUNC || tree == nullptr) {
        return false;
    }
    if (tree->headTypeParamsOf(func) != nullptr) {
        return true;
    }
    Type *type = func->size() > 0 && func->at(0) != nullptr ? func->at(0)->dataType() : nullptr;
    auto *signature = camel::core::type::asFunctionType(type);
    if (signature == nullptr) {
        return false;
    }
    return signature->hasRest() || signature->hasConstas() || signature->hasWithRest() ||
           camel::core::type::containsTypeVar(type);
}

const gct::Tree::WhenClause *whenOfNode(const gct::Node *node, const Declaration *declaration) {
    if (declaration != nullptr && declaration->when != nullptr) {
        return declaration->when;
    }
    const gct::Tree *tree = node != nullptr ? gct::Tree::of(node) : nullptr;
    return tree != nullptr ? tree->whenOf(node) : nullptr;
}

const gct::Tree::ParameterDefaults *
defaultsOfNode(const gct::Node *node, const Declaration *declaration) {
    if (declaration != nullptr && declaration->defaults != nullptr) {
        return declaration->defaults;
    }
    const gct::Tree *tree = node != nullptr ? gct::Tree::of(node) : nullptr;
    return tree != nullptr ? tree->parameterDefaultsOf(node) : nullptr;
}

} // namespace

OverloadCandidates::OverloadCandidates(Builder &builder, const camel::core::module::Module &user)
    : builder_(builder), user_(user) {}

const Declaration *OverloadCandidates::declarationOf(
    const camel::core::module::Module *owner, const gct::Node *node) const {
    if (owner == nullptr || node == nullptr) {
        return nullptr;
    }
    const ModuleNames *names = builder_.nameTables().find(owner);
    if (names == nullptr) {
        return nullptr;
    }
    if (node->type() == gct::NodeKind::DECL) {
        for (const auto &declaration : names->declarations) {
            if (declaration != nullptr && declaration->node == node) {
                return declaration.get();
            }
        }
        return nullptr;
    }
    if (node->type() != gct::NodeKind::FUNC || node->name().empty() || names->tree == nullptr ||
        names->tree->root() == nullptr) {
        return nullptr;
    }
    const bool generic       = genericFunctionNode(node, names->tree);
    const auto &declarations = generic ? names->generics : names->functions;
    const auto found         = declarations.find(node->name());
    if (found == declarations.end()) {
        return nullptr;
    }
    // The graph's function node and the name table's declaration of a name are written in the
    // same order. Count the functions of this name and kind before this one, and take the
    // declaration at that position.
    size_t ordinal              = 0;
    const gct::node_ptr_t &root = names->tree->root();
    for (size_t i = 0; i < root->size(); ++i) {
        const gct::Node *child = root->at(i);
        if (child == nullptr || child->type() != gct::NodeKind::FUNC || child->name().empty() ||
            child->name() != node->name() || child->nativeDeclaration() || child->ruleBinding()) {
            continue;
        }
        if (genericFunctionNode(child, names->tree) != generic) {
            continue;
        }
        if (child == node) {
            break;
        }
        ++ordinal;
    }
    if (ordinal >= found->second.size()) {
        return nullptr;
    }
    return found->second[ordinal];
}

int OverloadCandidates::layerOf(const camel::core::module::Module *owner) const {
    if (owner == nullptr) {
        return 2;
    }
    if (owner == &user_) {
        return 0;
    }
    if (builder_.context_ != nullptr && builder_.context_->preludeModule().get() == owner) {
        return 3;
    }
    return 2;
}

bool OverloadCandidates::appendGraph(
    std::vector<Candidate> &out, const void *graphHandle, int layer) const {
    if (graphHandle == nullptr) {
        return false;
    }
    const auto *graph                        = static_cast<const DraftGraphBuilder *>(graphHandle);
    const gct::Node *node                    = nullptr;
    const camel::core::module::Module *owner = nullptr;
    if (builder_.program_ != nullptr) {
        const auto found =
            builder_.program_->topLevelFunctions_.find(const_cast<DraftGraphBuilder *>(graph));
        if (found != builder_.program_->topLevelFunctions_.end() && found->second != nullptr) {
            node  = found->second->gct;
            owner = found->second->unit != nullptr ? found->second->unit->module.get() : nullptr;
        }
    }
    if (node == nullptr || owner == nullptr) {
        camel::utils::phase::count("typecheck.candidates.unmapped", 1);
        return false;
    }
    FunctionType *signature = graph->funcType();
    Candidate candidate;
    candidate.form        = Candidate::Form::CamelFunction;
    candidate.node        = node;
    candidate.module      = owner;
    candidate.moduleName  = owner->name();
    candidate.declaration = declarationOf(owner, node);
    candidate.signature   = signature;
    candidate.when        = whenOfNode(node, candidate.declaration);
    candidate.defaults    = defaultsOfNode(node, candidate.declaration);
    candidate.layer       = layer >= 0 ? layer : layerOf(owner);
    if (signature != nullptr) {
        candidate.restParams    = signature->hasRest();
        candidate.constasParams = signature->hasConstas();
        candidate.withRest      = signature->hasWithRest();
    }
    out.push_back(std::move(candidate));
    return true;
}

bool OverloadCandidates::appendTemplate(
    std::vector<Candidate> &out, const void *templateHandle, int layer) const {
    if (templateHandle == nullptr) {
        return false;
    }
    const auto *tmpl                         = static_cast<const GenericTemplate *>(templateHandle);
    const gct::Node *node                    = tmpl->func;
    const camel::core::module::Module *owner = tmpl->module.get();
    if (node == nullptr || owner == nullptr) {
        camel::utils::phase::count("typecheck.candidates.unmapped", 1);
        return false;
    }
    Candidate candidate;
    candidate.form            = Candidate::Form::CamelGeneric;
    candidate.genericTemplate = true;
    candidate.node            = node;
    candidate.module          = owner;
    candidate.moduleName      = owner->name();
    candidate.declaration     = declarationOf(owner, node);
    candidate.signature       = tmpl->funcType;
    candidate.headParams      = tmpl->headParams;
    candidate.when            = whenOfNode(node, candidate.declaration);
    candidate.defaults        = defaultsOfNode(node, candidate.declaration);
    candidate.layer           = layer >= 0 ? layer : layerOf(owner);
    if (tmpl->funcType != nullptr) {
        candidate.restParams    = tmpl->funcType->hasRest();
        candidate.constasParams = tmpl->funcType->hasConstas();
        candidate.withRest      = tmpl->funcType->hasWithRest();
    }
    out.push_back(std::move(candidate));
    return true;
}

void OverloadCandidates::appendEntity(
    std::vector<Candidate> &out, const void *entityHandle, int layer) const {
    if (entityHandle == nullptr) {
        return;
    }
    const auto &entity = *static_cast<const camel::core::module::Entity *>(entityHandle);
    Builder::OperatorOverloads set;
    builder_.gatherOverloads(entity, set);
    for (const auto &graph : set.graphs) {
        appendGraph(out, graph.get(), layer);
    }
    for (const auto &tmpl : set.templates) {
        appendTemplate(out, tmpl.get(), layer);
    }
    if (set.ops != nullptr) {
        const auto &rules = set.ops->resolvers();
        for (size_t i = 0; i < rules.size(); ++i) {
            Candidate candidate;
            candidate.form         = Candidate::Form::OperatorRule;
            candidate.native       = true;
            candidate.nativeEntity = set.ops.get();
            candidate.nativeRule   = rules[i].second.get();
            candidate.operGroup    = set.ops.get();
            candidate.signature =
                rules[i].second != nullptr ? rules[i].second->fixedSignature() : nullptr;
            candidate.ruleIndex = i;
            candidate.ruleUri   = rules[i].first;
            candidate.layer     = layer;
            out.push_back(std::move(candidate));
        }
    }
}

std::vector<Candidate> OverloadCandidates::nameCandidates(
    const camel::core::module::Module &user, const std::string &name, bool imported, bool builtin) {
    std::vector<Candidate> out;
    if (name.empty() || user.name().empty()) {
        return out;
    }
    const Reference reference(name);
    if (imported) {
        if (const auto entity = builder_.exports().importedEntity(user, reference);
            entity.has_value()) {
            appendEntity(out, &*entity, 2);
        }
    }
    if (builtin) {
        if (const auto entity = builder_.preludeEntity(name); entity.has_value()) {
            appendEntity(out, &*entity, 3);
        }
        if (builder_.context_ != nullptr) {
            if (const auto builtins = builder_.context_->importModule(""); builtins != nullptr) {
                if (const auto entity = builtins->getNativeEntity(Reference(name));
                    entity.has_value()) {
                    appendEntity(out, &*entity, 3);
                }
            }
        }
    }
    return out;
}

std::vector<Candidate> OverloadCandidates::operatorCandidates(
    const camel::core::module::Module &user, const std::string &group) {
    std::vector<Candidate> out;
    if (group.empty()) {
        return out;
    }
    Builder::OperatorOverloads set = builder_.operatorOverloadsOf(group);
    for (const auto &graph : set.graphs) {
        appendGraph(out, graph.get(), -1);
    }
    for (const auto &tmpl : set.templates) {
        appendTemplate(out, tmpl.get(), -1);
    }
    if (set.ops != nullptr) {
        const auto &rules = set.ops->resolvers();
        for (size_t i = 0; i < rules.size(); ++i) {
            Candidate candidate;
            candidate.form         = Candidate::Form::OperatorRule;
            candidate.native       = true;
            candidate.nativeEntity = set.ops.get();
            candidate.nativeRule   = rules[i].second.get();
            candidate.operGroup    = set.ops.get();
            candidate.signature =
                rules[i].second != nullptr ? rules[i].second->fixedSignature() : nullptr;
            candidate.ruleIndex = i;
            candidate.ruleUri   = rules[i].first;
            candidate.layer     = 4;
            out.push_back(std::move(candidate));
        }
    }
    (void)user;
    return out;
}

} // namespace camel::compile::gir