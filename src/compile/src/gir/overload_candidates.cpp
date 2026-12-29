// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_candidates.h"

#include "builder.h"
#include "builder_helpers.h"
#include "name_table.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_table.h"
#include "camel/core/ref.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::gct {
/// The namespace an import of the module at `path` binds when it writes no `as` (the GCT
/// builder derives it from the path; the read that replays that import uses the same rule).
Reference defaultImportNamespace(const std::string &path);
} // namespace camel::compile::gct

namespace camel::compile::gir {

namespace {

using camel::compile::name::Declaration;
using camel::compile::name::ModuleNames;
using camel::compile::typecheck::Candidate;

/// Whether the declaration `func` stands for is a generic template: its head writes type
/// parameters, its signature keeps a type variable, it is a rest / constas / `with`-pack
/// function, or it is a resource-generic function with an open callback parameter (the graph
/// builder's `isGenericHere`, read at the declaration).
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
    if (signature->hasRest() || signature->hasConstas() || signature->hasWithRest() ||
        camel::core::type::containsTypeVar(type)) {
        return true;
    }
    return camel::compile::isResourceGenericTemplate(func, signature, false);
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

/// Whether two written signatures are one signature: the parameter list a call writes and the
/// result, with the resource clauses left out (a `pure` declaration and the rule it names are
/// one signature, design principles 5.2). A declaration states its parameters in the two call
/// forms at once -- `slice<axis, a, b, s>(xs)` puts the declared `with <...>` parameters in the
/// angle brackets and `slice(xs, axis, a, b, s)` passes them after the value parameters -- so
/// the list a call writes is the value parameters first and the `with` parameters after them,
/// which is the order the graph builder folds a call's words into (`resolveUnrecordedGroupedCall`
/// and the positional hint of the builder). A declaration of another written overload (one kernel
/// URI can publish several: `graph:name` has a `Graph` form and a generic function form) states
/// another list or another type there, and is not this rule's written form: its condition and
/// defaults are not this rule's.
bool sameWrittenSignature(const FunctionType *left, const FunctionType *right) {
    if (left == nullptr || right == nullptr) {
        return true;
    }
    const auto written = [](const FunctionType *type) {
        camel::core::type::type_vec_t out;
        out.reserve(type->normTypesCount() + type->withTypesCount());
        for (size_t i = 0; i < type->normTypesCount(); ++i) {
            out.push_back(type->normTypeAt(i));
        }
        for (size_t i = 0; i < type->withTypesCount(); ++i) {
            out.push_back(type->withTypeAt(i));
        }
        return out;
    };
    const camel::core::type::type_vec_t lhs = written(left);
    const camel::core::type::type_vec_t rhs = written(right);
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t i = 0; i < lhs.size(); ++i) {
        if (!camel::core::type::typeEqualsIgnoringResources(lhs[i], rhs[i])) {
            return false;
        }
    }
    if (left->hasExitType() != right->hasExitType()) {
        return false;
    }
    return !left->hasExitType() ||
           camel::core::type::typeEqualsIgnoringResources(left->exitType(), right->exitType());
}

/// The module that declares the operators of a numeric array (docs/design/values/arrays.cn.md
/// 6.1; design principles 7.7): a named type's operators live with its declaration, and a
/// numeric array is a type the language gives its arithmetic, unary negation and comparisons to
/// on the module that implements them, `tensor`.
constexpr const char *kArrayOperatorModule = "tensor";

/// The groups whose members the language gives a numeric array (design principles 7.7): `+ - *
/// / % ^`, unary `-`, the order comparisons and the element-wise `===` / `!==`. The tensor
/// library's own functions (`@`, `sum`, `softmax`, ...) stay behind its import, and the core's
/// groups a numeric array also takes part in (`==`, `!=`, `[]`, `for ... in`) belong to the core.
bool numericArrayOperatorGroup(const std::string &group) {
    static const std::unordered_set<std::string> kGroups = {
        "__add__",
        "__sub__",
        "__mul__",
        "__div__",
        "__mod__",
        "__pow__",
        "__neg__",
        "__lt__",
        "__le__",
        "__gt__",
        "__ge__",
        "__strict_eq__",
        "__strict_neq__",
    };
    return kGroups.contains(group);
}

/// Whether `type` is an array of numbers: one of the eight integer widths, f32/f64 or the
/// reduced floats. A `bool`, string, struct or enum array is not a numeric array. An element
/// that is still a type variable is not answered here: the instance gives the element type and
/// the operator lookup happens there.
bool numericArrayType(Type *type) {
    type = valueTypeOf(type);
    if (type == nullptr || type->code() != TypeCode::Array) {
        return false;
    }
    const auto *array = tt::as_ptr<ArrayType>(type);
    Type *element     = array != nullptr ? array->elemType() : nullptr;
    if (element == nullptr || containsTypeVar(element)) {
        return false;
    }
    switch (element->code()) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        return true;
    default:
        return false;
    }
}

bool numericArrayOperand(const type_vec_t &types) {
    return std::any_of(types.begin(), types.end(), [](Type *type) {
        return numericArrayType(type);
    });
}

} // namespace

OverloadCandidates::OverloadCandidates(Builder &builder, const camel::core::module::Module &user)
    : builder_(builder), user_(user) {}

void OverloadCandidates::bringInArrayOperatorModule(
    const camel::core::module::Module &user, const std::string &group,
    const camel::core::type::type_vec_t &withTypes,
    const camel::core::type::type_vec_t &normTypes) {
    if (!numericArrayOperatorGroup(group) || builder_.context_ == nullptr) {
        return;
    }
    if (!numericArrayOperand(withTypes) && !numericArrayOperand(normTypes)) {
        return;
    }
    // A written `import tensor`, or one an earlier call of this unit brought in: the unit
    // already reads the module.
    for (const auto &site : user.importSites()) {
        if (site.mod != nullptr && site.mod->name() == kArrayOperatorModule) {
            return;
        }
    }
    auto &importer = const_cast<camel::core::module::Module &>(user);
    const camel::core::module::module_ptr_t module =
        builder_.context_->importModule(kArrayOperatorModule, &importer);
    if (module == nullptr || module.get() == &importer) {
        return;
    }
    // The same records a written whole-module import makes (`gct::Builder::visitImport`): the
    // import site, the fact its record replays, the default references the ambient operator group
    // is merged from, and the namespace. They are what the unit's cache key and closure are read
    // from, so the interface of the module is read by the unit as it is when it is imported.
    const camel::source::origin_id_t nowhere = camel::source::kInvalidOriginId;
    importer.noteImport(module, nowhere, 0, 0);
    importer.noteImportFact(kArrayOperatorModule, "", {});
    importer.importDefaultRefsFromMod(module);
    importer.markImportedNamespaceFromMod(
        camel::compile::gct::defaultImportNamespace(kArrayOperatorModule),
        module,
        nowhere,
        0,
        0);
}

void OverloadCandidates::setTemplateProvider(TemplateCandidateProvider provider) {
    templateProvider_ = std::move(provider);
}

void OverloadCandidates::setTemplatesFromDeclarations(bool fromDeclarations) {
    templatesFromDeclarations_ = fromDeclarations;
}

std::string OverloadCandidates::nativeUriOf(const gct::Node *node) const {
    if (node == nullptr) {
        return {};
    }
    if (const auto uri = builder_.nativeOperatorUri(const_cast<gct::Node *>(node));
        uri.has_value()) {
        return *uri;
    }
    return {};
}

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
    // A native function reachable as an operator overload keeps the implementation URI its
    // declaration writes, so a use selected as this declaration can be matched to the rule.
    candidate.nativeUri   = nativeUriOf(node);
    candidate.when        = whenOfNode(node, candidate.declaration);
    candidate.defaults    = defaultsOfNode(node, candidate.declaration);
    candidate.layer       = layer >= 0 ? layer : layerOf(owner);
    if (signature != nullptr) {
        candidate.restParams    = signature->hasRest();
        candidate.withRest      = signature->hasWithRest();
    }
    out.push_back(std::move(candidate));
    return true;
}

bool OverloadCandidates::appendTemplate(
    std::vector<Candidate> &out, const void *templateHandle, int layer, bool operatorPath) const {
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
    candidate.templateDecl    = tmpl->decl.get();
    camel::utils::phase::count("typecheck.candidates.generic.from_gir", 1);
    if (operatorPath) {
        camel::utils::phase::count("typecheck.candidates.generic.from_gir_operator", 1);
    }
    candidate.node            = node;
    candidate.module          = owner;
    candidate.moduleName      = owner->name();
    candidate.declaration     = declarationOf(owner, node);
    candidate.signature       = tmpl->funcType;
    candidate.nativeUri       = nativeUriOf(node);
    candidate.headParams      = tmpl->headParams;
    candidate.when            = whenOfNode(node, candidate.declaration);
    candidate.defaults        = defaultsOfNode(node, candidate.declaration);
    candidate.layer           = layer >= 0 ? layer : layerOf(owner);
    if (tmpl->funcType != nullptr) {
        candidate.restParams    = tmpl->funcType->hasRest();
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
    builder_.gatherOverloads(entity, set, !templatesFromDeclarations_);
    for (const auto &graph : set.graphs) {
        appendGraph(out, graph.get(), layer);
    }
    if (templatesFromDeclarations_) {
        if (templateProvider_) {
            templateProvider_(entity, layer, out);
        }
    } else {
        for (const auto &tmpl : set.templates) {
            appendTemplate(out, tmpl.get(), layer, true);
        }
    }
    if (set.ops != nullptr) {
        appendRuleGroup(out, set.ops, layer);
    }
}

void OverloadCandidates::appendRuleGroup(
    std::vector<Candidate> &out, const ::oper_group_ptr_t &group, int layer) const {
    if (group == nullptr) {
        return;
    }
    operatorGroups_.push_back(group);
    const auto &rules = group->resolvers();
    for (size_t i = 0; i < rules.size(); ++i) {
        Candidate candidate;
        candidate.form         = Candidate::Form::OperatorRule;
        candidate.native       = true;
        candidate.nativeRule   = rules[i].second.get();
        candidate.operGroup    = group.get();
        // The written declaration is the rule's signature where the rule itself has no fixed
        // one (`DeclaredFuncTypeResolver`): without it a generic rule is never asked with its
        // type variables bound from the arguments.
        FunctionType *ruleSignature = rules[i].second != nullptr
                                          ? (rules[i].second->fixedSignature() != nullptr
                                                 ? rules[i].second->fixedSignature()
                                                 : rules[i].second->declaredSignature())
                                          : nullptr;
        candidate.signature         = ruleSignature;
        // A native rule whose written signature is generic is a generic candidate like a
        // program template: its type variables are bound from the call's arguments. A rule
        // whose signature the layer computes has no type variables to bind here.
        candidate.genericTemplate =
            ruleSignature != nullptr && camel::core::type::containsTypeVar(ruleSignature);
        candidate.ruleIndex = i;
        candidate.ruleUri   = rules[i].first;
        candidate.nativeUri = rules[i].first;
        candidate.layer     = layer;
        // A body-less declaration's own `when` condition: the rule takes the arguments only
        // where the condition holds, exactly as the graph builder's rule verdict asks. The
        // condition lives in the program's rule table, beside the unit that declared it.
        if (rules[i].second != nullptr && builder_.program_ != nullptr) {
            const auto condition =
                builder_.program_->nativeRuleConditions_.find(rules[i].second.get());
            if (condition != builder_.program_->nativeRuleConditions_.end()) {
                candidate.when = &condition->second.clause;
                // The condition is written in the module that declares the rule; the type layer
                // re-walks its predicate names there, not in the module whose call selected the
                // rule. The rule candidate is the written declaration reached through its rule,
                // so it carries that module too.
                if (condition->second.unit != nullptr &&
                    condition->second.unit->module != nullptr) {
                    candidate.module = condition->second.unit->module.get();
                }
            }
        }
        out.push_back(std::move(candidate));
    }
}

bool OverloadCandidates::appendNativeDeclaration(
    std::vector<Candidate> &out, const camel::core::module::Module *owner,
    const camel::compile::name::Declaration *declaration,
    camel::core::type::FunctionType *signature, int layer, const std::string &nativeUri) const {
    if (owner == nullptr || declaration == nullptr || declaration->node == nullptr ||
        signature == nullptr) {
        return false;
    }
    const gct::Node *node = declaration->node;
    // A declaration whose written signature names type parameters is a generic candidate on the
    // same binding path as a program generic: its variables are bound from the call's arguments,
    // and its `when` condition is read from the declaration itself. The candidate form and the
    // template flag say only what the declaration is; nothing here recognises a particular
    // function.
    const bool generic = camel::core::type::containsTypeVar(signature);
    for (Candidate &seen : out) {
        if (seen.node == node) {
            if (seen.nativeUri.empty()) {
                seen.nativeUri = nativeUri;
            }
            if (generic && !seen.isGeneric()) {
                seen.genericTemplate = true;
            }
            if (seen.when == nullptr && declaration->when != nullptr) {
                seen.when = declaration->when;
            }
            return false;
        }
    }
    Candidate candidate;
    candidate.form = generic ? Candidate::Form::NativeGeneric : Candidate::Form::NativeFunction;
    candidate.genericTemplate = generic;
    candidate.node            = node;
    candidate.signature       = signature;
    candidate.module          = owner;
    candidate.moduleName      = owner->name();
    candidate.nativeUri       = nativeUri;
    candidate.layer           = layer;
    candidate.native          = true;
    candidate.when            = whenOfNode(node, declaration);
    candidate.defaults        = defaultsOfNode(node, declaration);
    if (const gct::Tree *tree = gct::Tree::of(node); tree != nullptr) {
        if (const auto *head = tree->headTypeParamsOf(node); head != nullptr) {
            candidate.headParams = *head;
        }
    }
    candidate.restParams    = signature->hasRest();
    candidate.withRest      = signature->hasWithRest();
    out.push_back(std::move(candidate));
    return true;
}

void OverloadCandidates::appendModuleNativeFunctions(
    std::vector<Candidate> &out, const std::string &name, const camel::core::module::Module *owner,
    int layer) const {
    if (owner == nullptr || name.empty() || builder_.program_ == nullptr) {
        return;
    }
    const auto unit          = builder_.program_->units_.find(owner);
    const ModuleNames *names = builder_.nameTables().find(owner);
    if ((unit == builder_.program_->units_.end() || unit->second == nullptr) && names == nullptr) {
        return;
    }
    bool added = false;
    // A name can write several body-less declarations (overloads of different signatures, some
    // generic and some not); every one of them is a candidate, on the same path as any other
    // function of the name. Reading them from the module's name table keeps each declaration's
    // own `when` and signature with its candidate.
    if (names != nullptr) {
        for (const auto &declared : names->declarations) {
            if (declared == nullptr || declared->name != name || declared->node == nullptr) {
                continue;
            }
            // The name table also holds top-level values, native values among them; only a
            // function declaration has a native declaration flag.
            if (declared->node->type() != gct::NodeKind::FUNC &&
                declared->node->type() != gct::NodeKind::DECL) {
                continue;
            }
            if (!declared->node->nativeDeclaration()) {
                continue;
            }
            auto *signature = const_cast<camel::core::type::FunctionType *>(declared->signature);
            if (signature == nullptr && declared->node->size() > 0 &&
                declared->node->at(0) != nullptr) {
                signature = camel::core::type::asFunctionType(declared->node->at(0)->dataType());
            }
            if (signature == nullptr) {
                continue;
            }
            std::string nativeUri;
            if (const auto uri = builder_.nativeOperatorUri(declared->node); uri.has_value()) {
                nativeUri = *uri;
            }
            if (appendNativeDeclaration(out, owner, declared.get(), signature, layer, nativeUri)) {
                added = true;
            }
        }
    }
    if (names != nullptr) {
        // Operators of a module that is not yet a program unit (the prelude's own operator
        // overloads, for one) live in the name table's operator rows. A call inside a module
        // being checked reaches them through the same candidate source as ordinary native
        // functions; without this row a `^` over `c128` or a range `stream` sees only the
        // built-in group's integer rules.
        if (const auto found = names->operators.find(name); found != names->operators.end()) {
            for (const Declaration *declared : found->second) {
                if (declared == nullptr || declared->node == nullptr ||
                    !declared->node->nativeDeclaration()) {
                    continue;
                }
                auto *signature =
                    const_cast<camel::core::type::FunctionType *>(declared->signature);
                if (signature == nullptr && declared->node->size() > 0 &&
                    declared->node->at(0) != nullptr) {
                    signature =
                        camel::core::type::asFunctionType(declared->node->at(0)->dataType());
                }
                if (signature == nullptr) {
                    continue;
                }
                std::string nativeUri;
                if (const auto uri = builder_.nativeOperatorUri(declared->node); uri.has_value()) {
                    nativeUri = *uri;
                }
                if (appendNativeDeclaration(out, owner, declared, signature, layer, nativeUri)) {
                    added = true;
                }
            }
        }
    }
    // The module's own operator declarations a record states as facts: a unit declared from its
    // record (the ambient prelude) has no declaration nodes for them, and its operator rows in
    // the name table hold only the rows read as declarations. A source-declared unit has no such
    // rows and nothing is added.
    appendCatalogueOperatorFacts(out, name, owner, layer);
    if (added) {
        return;
    }
    if (unit == builder_.program_->units_.end() || unit->second == nullptr) {
        return;
    }
    // A native entity built without a source declaration (a C++ module's own function) is still
    // read from the unit's declaration map.
    const auto declaration = unit->second->nativeOperatorDeclarations.find(name);
    if (declaration == unit->second->nativeOperatorDeclarations.end() ||
        declaration->second == nullptr) {
        return;
    }
    const auto signature = unit->second->nativeOperatorSignatures.find(name);
    if (signature == unit->second->nativeOperatorSignatures.end() || signature->second == nullptr) {
        return;
    }
    camel::compile::name::Declaration fallback;
    fallback.kind      = camel::compile::NameKind::Function;
    fallback.name      = name;
    fallback.module    = owner;
    fallback.node      = declaration->second;
    fallback.signature = signature->second;
    fallback.when      = whenOfNode(declaration->second, nullptr);
    fallback.defaults  = defaultsOfNode(declaration->second, nullptr);
    std::string nativeUri;
    if (const auto uri = builder_.nativeOperatorUri(declaration->second); uri.has_value()) {
        nativeUri = *uri;
    }
    (void)appendNativeDeclaration(out, owner, &fallback, signature->second, layer, nativeUri);
}

/// The operator declarations a module's record states as facts: the rows state the name, the URI
/// of the built-in operator the declaration names, its signature and its operand counts, and they
/// are neither parsed nor lowered into declarations. They are the module's own declarations of the
/// group all the same: the ambient prelude declared from its record gives the checker these
/// candidates where a source-declared module gives it the parsed operator rows. The signature the
/// row states is the cell its rule also reads, so it is decoded once.
void OverloadCandidates::appendCatalogueOperatorFacts(
    std::vector<Candidate> &out, const std::string &group, const camel::core::module::Module *owner,
    int layer) const {
    if (owner == nullptr || group.empty() || builder_.program_ == nullptr) {
        return;
    }
    const auto facts = builder_.program_->catalogueNativeOperators_.find(owner);
    if (facts == builder_.program_->catalogueNativeOperators_.end()) {
        return;
    }
    for (Builder::ProgramState::CatalogueOperatorFact &fact : facts->second) {
        if (fact.name != group) {
            continue;
        }
        camel::core::type::FunctionType *signature =
            Builder::ProgramState::decodeCatalogueOperatorSignature(fact.signatureCell);
        if (signature == nullptr) {
            continue;
        }
        if (fact.declaration == nullptr) {
            auto declaration           = std::make_shared<camel::compile::name::Declaration>();
            declaration->kind          = camel::compile::NameKind::Operator;
            declaration->name          = fact.name;
            declaration->module        = owner;
            declaration->signature     = signature;
            declaration->operatorGroup = true;
            fact.declaration           = std::move(declaration);
        }
        const bool generic = camel::core::type::containsTypeVar(signature);
        Candidate candidate;
        candidate.form = generic ? Candidate::Form::NativeGeneric : Candidate::Form::NativeFunction;
        candidate.declaration     = fact.declaration.get();
        candidate.genericTemplate = generic;
        candidate.signature       = signature;
        candidate.module          = owner;
        candidate.moduleName      = owner->name();
        candidate.nativeUri       = fact.uri;
        candidate.layer           = layer;
        candidate.native          = true;
        candidate.restParams      = signature->hasRest();
        candidate.withRest        = signature->hasWithRest();
        out.push_back(std::move(candidate));
    }
}

/// The program functions and generics of an exported name, read from the module's own name table.
/// A name that is also a native operator group can export with a form that leaves those program
/// declarations out of the exported entity; a call that reaches the name through the group still
/// needs them as candidates.
void OverloadCandidates::appendModuleProgramFunctions(
    std::vector<Candidate> &out, const std::string &name, const camel::core::module::Module *owner,
    int layer) const {
    if (owner == nullptr || name.empty() || builder_.program_ == nullptr) {
        return;
    }
    const ModuleNames *names = builder_.nameTables().find(owner);
    if (names == nullptr || !names->isExported(name)) {
        return;
    }
    const camel::compile::name::ExportEntry *entry = names->exportOf(name);
    if (entry == nullptr) {
        return;
    }
    using camel::compile::name::ExportForm;
    switch (entry->form) {
    case ExportForm::Functions:
    case ExportForm::Generic:
    case ExportForm::Decorated:
    case ExportForm::OperatorOverloads:
    case ExportForm::NativeOnly:
    case ExportForm::Skip:
        break;
    default:
        return;
    }
    const auto programCandidateHeld = [&](const Declaration &declaration) {
        const gct::Node *node = functionNodeOf(declaration);
        return node != nullptr &&
               std::any_of(out.begin(), out.end(), [&](const Candidate &candidate) {
                   return candidate.node == node &&
                          (candidate.form == Candidate::Form::CamelFunction ||
                           candidate.form == Candidate::Form::CamelGeneric);
               });
    };
    for (const auto &declared : names->declarations) {
        if (declared == nullptr || declared->name != name || declared->node == nullptr) {
            continue;
        }
        if (declared->node->nativeDeclaration() || declared->operatorGroup) {
            continue;
        }
        if (declared->kind != camel::compile::NameKind::Function &&
            declared->kind != camel::compile::NameKind::Generic) {
            continue;
        }
        // The exported entity already holds the program declarations of the names whose export
        // form includes them; only the ones it left out are appended here, once.
        if (programCandidateHeld(*declared)) {
            continue;
        }
        appendDeclaration(out, *declared, layer);
    }
}

std::vector<Candidate> OverloadCandidates::nameCandidates(
    const camel::core::module::Module &user, const std::string &name, bool imported, bool builtin) {
    std::vector<Candidate> out;
    if (name.empty() || user.name().empty()) {
        return out;
    }
    const Reference reference(name);
    if (!imported && !builtin) {
        // The current module's own native entity (a C++ module, or a body-less native function):
        // the name table's value row does not spell these as declarations.
        if (const auto entity = user.getNativeEntity(reference); entity.has_value()) {
            appendEntity(out, &*entity, 0);
        }
        appendModuleNativeFunctions(out, name, &user, 0);
    }
    if (imported) {
        if (const auto entity = builder_.exports().importedEntity(user, reference);
            entity.has_value()) {
            appendEntity(out, &*entity, 2);
        }
        for (const auto &[source, sourceName] :
             user.importedSourcesOf(reference, camel::core::module::ImportLayer::All)) {
            appendModuleNativeFunctions(out, sourceName.ident(), source.get(), 2);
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
        if (builder_.context_ != nullptr) {
            if (const auto prelude = builder_.context_->preludeModule(); prelude != nullptr) {
                appendModuleProgramFunctions(out, name, prelude.get(), 3);
                appendModuleNativeFunctions(out, name, prelude.get(), 3);
            }
            if (const auto builtins = builder_.context_->importModule(""); builtins != nullptr) {
                appendModuleNativeFunctions(out, name, builtins.get(), 3);
            }
        }
    }
    return out;
}

const gct::Node *OverloadCandidates::functionNodeOf(const Declaration &declaration) const {
    if (declaration.node == nullptr || declaration.module == nullptr) {
        return nullptr;
    }
    if (declaration.node->nativeDeclaration() || declaration.operatorGroup) {
        return nullptr;
    }
    if (declaration.kind != camel::compile::NameKind::Function &&
        declaration.kind != camel::compile::NameKind::Generic) {
        return nullptr;
    }
    const ModuleNames *names = builder_.nameTables().find(declaration.module);
    if (names == nullptr || names->tree == nullptr || names->tree->root() == nullptr) {
        return nullptr;
    }
    const bool generic = declaration.kind == camel::compile::NameKind::Generic;
    const auto &list   = generic ? names->generics : names->functions;
    const auto found   = list.find(declaration.name);
    if (found == list.end()) {
        return nullptr;
    }
    size_t ordinal = found->second.size();
    for (size_t i = 0; i < found->second.size(); ++i) {
        if (found->second[i] == &declaration) {
            ordinal = i;
            break;
        }
    }
    if (ordinal >= found->second.size()) {
        return nullptr;
    }
    size_t seen                 = 0;
    const gct::node_ptr_t &root = names->tree->root();
    for (size_t i = 0; i < root->size(); ++i) {
        const gct::Node *child = root->at(i);
        if (child == nullptr || child->type() != gct::NodeKind::FUNC || child->name().empty() ||
            child->name() != declaration.name || child->nativeDeclaration() ||
            child->ruleBinding()) {
            continue;
        }
        if (genericFunctionNode(child, names->tree) != generic) {
            continue;
        }
        if (seen == ordinal) {
            return child;
        }
        ++seen;
    }
    return nullptr;
}

bool OverloadCandidates::appendDeclaration(
    std::vector<Candidate> &out, const Declaration &declaration, int layer) const {
    const gct::Node *node = functionNodeOf(declaration);
    if (node == nullptr) {
        camel::utils::phase::count("typecheck.candidates.unmapped", 1);
        return false;
    }
    const gct::Tree *tree = gct::Tree::of(node);
    FunctionType *signature =
        declaration.signature != nullptr
            ? const_cast<FunctionType *>(declaration.signature)
            : (node->size() > 0 && node->at(0) != nullptr
                   ? camel::core::type::asFunctionType(node->at(0)->dataType())
                   : nullptr);
    const bool generic =
        declaration.kind == camel::compile::NameKind::Generic || genericFunctionNode(node, tree);
    Candidate candidate;
    candidate.form = generic ? Candidate::Form::CamelGeneric : Candidate::Form::CamelFunction;
    if (generic) {
        camel::utils::phase::count("typecheck.candidates.generic.from_declaration", 1);
    }
    candidate.declaration = &declaration;
    candidate.node        = node;
    candidate.module      = declaration.module;
    candidate.moduleName =
        declaration.module != nullptr ? declaration.module->name() : std::string();
    candidate.templateDecl    = declaration.templateDecl;
    candidate.signature       = signature;
    candidate.when            = whenOfNode(node, &declaration);
    candidate.defaults        = defaultsOfNode(node, &declaration);
    candidate.layer           = layer;
    candidate.genericTemplate = generic;
    if (generic && tree != nullptr) {
        if (const auto *head = tree->headTypeParamsOf(node); head != nullptr) {
            candidate.headParams = *head;
        }
    }
    if (signature != nullptr) {
        candidate.restParams    = signature->hasRest();
        candidate.withRest      = signature->hasWithRest();
    }
    out.push_back(std::move(candidate));
    return true;
}

bool OverloadCandidates::hasProgramOperatorOverloads(const std::string &group) {
    // The candidate source is the module being checked (`user_`), which may not be the module
    // whose graph the builder last built: read the overloads visible from this module.
    return builder_.hasProgramOperatorOverloadsFor(user_, group);
}

bool OverloadCandidates::isOperatorGroupName(
    const camel::core::module::Module &user, const std::string &name) {
    if (name.empty()) {
        return false;
    }
    // A name is an operator group when the candidate source finds an operator group under it,
    // whatever row the name was read from: inside a view block or an instantiated generic the row
    // does not carry the module-level import or built-in flags, and the graph builder still
    // resolves the call through the group.
    const auto candidates = operatorCandidates(user, name, {}, {}, false);
    return std::any_of(candidates.begin(), candidates.end(), [](const Candidate &candidate) {
        return candidate.form == Candidate::Form::OperatorRule;
    });
}

std::vector<Candidate> OverloadCandidates::operatorCandidates(
    const camel::core::module::Module &user, const std::string &group,
    const camel::core::type::type_vec_t &withTypes, const camel::core::type::type_vec_t &normTypes,
    bool declaringModules, std::optional<camel::core::OperId> operatorRef) {
    std::vector<Candidate> out;
    if (user.name().empty() || group.empty()) {
        return out;
    }
    // Design principles 7.7: a numeric array's operators belong to the module that declares
    // them, `tensor`, so a unit that uses one of them reads that module as an import does.
    bringInArrayOperatorModule(user, group, withTypes, normTypes);
    // An operator DREF the compiler made (`view` lowers to `graph_of::<F>`) names a rule group
    // by its operator identity, not by a name any row of this module holds: read the group's
    // rules from the identity, as the graph builder's `operRef` branch reads the group itself.
    if (operatorRef.has_value()) {
        appendRuleGroup(out, builder_.internalOperatorGroup(*operatorRef), 2);
    }
    // The built-in module's group is the layer whose rules the graph builder resolves by URI.
    // The prelude's declarations of those same operators can reach this set again as rules
    // rebuilt from the written declarations (their signatures accept types the kernel rule
    // refuses); a rule of the built-in group under the same URI is that rule, so an imported
    // copy of it is not a second candidate.
    std::vector<std::pair<std::string, const void *>> builtinRules;
    if (builder_.context_ != nullptr) {
        if (const auto builtins = builder_.context_->importModule(""); builtins != nullptr) {
            if (const auto entity = builtins->getNativeEntity(Reference(group));
                entity.has_value()) {
                Builder::OperatorOverloads set;
                builder_.gatherOverloads(*entity, set, false);
                if (set.ops != nullptr) {
                    for (const auto &[uri, resolver] : set.ops->resolvers()) {
                        builtinRules.emplace_back(uri, resolver.get());
                    }
                }
            }
        }
    }
    {
        const Reference reference(group);
        // This module's own operator declarations (functions and generic templates). Local operator
        // declarations come to the checker as local candidates and are added by the resolver.
        if (const ModuleNames *names = builder_.nameTables().find(&user); names != nullptr) {
            if (const auto found = names->functions.find(group); found != names->functions.end()) {
                for (const Declaration *declaration : found->second) {
                    if (declaration != nullptr) {
                        appendDeclaration(out, *declaration, 0);
                    }
                }
            }
            if (const auto found = names->generics.find(group); found != names->generics.end()) {
                for (const Declaration *declaration : found->second) {
                    if (declaration != nullptr) {
                        appendDeclaration(out, *declaration, 0);
                    }
                }
            }
            // The module's own body-less native declarations: the operator group's members are
            // not in `functions` or `generics`, and while the module itself is being checked its
            // unit is not yet in the program's unit map, so the import/prelude layers cannot
            // supply them either.
            if (const auto found = names->operators.find(group); found != names->operators.end()) {
                for (const Declaration *declaration : found->second) {
                    if (declaration == nullptr || declaration->node == nullptr) {
                        continue;
                    }
                    auto *signature = const_cast<FunctionType *>(declaration->signature);
                    if (signature == nullptr && declaration->node->size() > 0 &&
                        declaration->node->at(0) != nullptr) {
                        signature =
                            camel::core::type::asFunctionType(declaration->node->at(0)->dataType());
                    }
                    if (signature == nullptr) {
                        continue;
                    }
                    std::string nativeUri;
                    if (const auto uri = builder_.nativeOperatorUri(declaration->node);
                        uri.has_value()) {
                        nativeUri = *uri;
                    }
                    appendNativeDeclaration(out, &user, declaration, signature, 0, nativeUri);
                }
            }
            // The module's own operator declarations a record states as facts: the ambient
            // prelude declared from its record has no declaration nodes for them, and the name
            // table's operator rows hold only the rows that were read as declarations. They are
            // this module's own declarations of the group, on the same layer as the read rows.
            appendCatalogueOperatorFacts(out, group, &user, 0);
        }
        // This module's own native rules (a C++ module's operator group, or a body-less declaration
        // the module itself carries).
        if (const auto entity = user.getNativeEntity(reference); entity.has_value()) {
            appendEntity(out, &*entity, 0);
        }
        // An imported or built-in name is a call like any other as well as a group: a module's
        // body-less `ones`, `sum` or `println` also has the generic or native declaration the
        // ordinary call path gathers through this same source, and the group's rules alone are
        // not its whole candidate set. Imported entities and the prelude's own entity come here;
        // the own layer's functions and generics were added above.
        for (const Candidate &candidate : nameCandidates(user, group, true, true)) {
            out.push_back(candidate);
        }
        // Operator overloads every import brings, the built-in module's group among them.
        for (const auto &overload : builder_.exports().importedOperatorOverloads(user, group)) {
            const int layer = overload.mod != nullptr ? layerOf(overload.mod.get()) : 2;
            appendEntity(out, &overload.overloads, layer);
        }
        // An imported name written through an alias (`whole_sum`) reaches its source name's
        // overloads; the graph builder resolves the alias to that group, so the checker does too.
        for (const auto &[sourceModule, remoteName] :
             user.importedSourcesOf(reference, camel::core::module::ImportLayer::All)) {
            if (sourceModule == nullptr || remoteName.toString() == group) {
                continue;
            }
            for (const auto &overload : builder_.exports().exportedOperatorOverloads(
                     *sourceModule,
                     remoteName.toString())) {
                appendEntity(out, &overload.overloads, layerOf(sourceModule.get()));
            }
        }
        // The prelude's own operator functions, which no import names.
        if (builder_.context_ != nullptr) {
            if (const auto prelude = builder_.context_->preludeModule();
                prelude != nullptr && prelude.get() != &user) {
                for (const auto &overload :
                     builder_.exports().exportedOperatorOverloads(*prelude, group)) {
                    appendEntity(out, &overload.overloads, 3);
                }
            }
        }
        std::vector<Candidate> unique;
        unique.reserve(out.size());
        for (Candidate &candidate : out) {
            if (candidate.form == Candidate::Form::OperatorRule) {
                // A rule read from an imported/prelude declaration under a URI the built-in group
                // holds is a second candidate for that operator unless it is the built-in rule's
                // own resolver; the built-in group's rule is the one the builder resolves.
                if (candidate.layer >= 2 &&
                    std::ranges::any_of(builtinRules, [&](const auto &rule) {
                        const bool sameUri = rule.first == candidate.ruleUri;
                        const bool sameRule =
                            rule.second != nullptr && rule.second == candidate.nativeRule;
                        return sameUri && !sameRule;
                    })) {
                    continue;
                }
                const bool seen =
                    std::any_of(unique.begin(), unique.end(), [&](const Candidate &kept) {
                        if (candidate.form != kept.form && !candidate.nativeUri.empty() &&
                            candidate.nativeUri == kept.nativeUri &&
                            (candidate.form == Candidate::Form::OperatorRule ||
                             kept.form == Candidate::Form::OperatorRule)) {
                            // A prelude native operator is read twice: as its declaration's
                            // generic function and as the built-in group's rule of the same
                            // native URI (`fill`). They are one candidate, the rule. Two rules
                            // of one URI are distinct overloads (`pyplot:plot`'s eight), not a
                            // duplicate of each other.
                            return true;
                        }
                        if (kept.form != Candidate::Form::OperatorRule) {
                            return false;
                        }
                        if (candidate.nativeRule != nullptr || kept.nativeRule != nullptr) {
                            if (kept.nativeRule == candidate.nativeRule) {
                                return true;
                            }
                            // The same rule read from two entities (a prelude declaration and the
                            // built-in group it joins, an export and its target's own set) is one
                            // candidate; matching by the resolver pointer alone made `fill`
                            // ambiguous with itself.
                            return kept.ruleUri == candidate.ruleUri && kept.signature != nullptr &&
                                   candidate.signature != nullptr &&
                                   kept.signature->toString() == candidate.signature->toString() &&
                                   ((kept.when == nullptr) == (candidate.when == nullptr)) &&
                                   (kept.when == nullptr ||
                                    kept.when->text == candidate.when->text);
                        }
                        return kept.ruleUri == candidate.ruleUri &&
                               kept.ruleIndex == candidate.ruleIndex;
                    });
                if (seen) {
                    if (candidate.form == Candidate::Form::OperatorRule &&
                        !candidate.nativeUri.empty()) {
                        for (Candidate &kept : unique) {
                            if (kept.form != Candidate::Form::OperatorRule &&
                                kept.nativeUri == candidate.nativeUri) {
                                // One kernel URI can publish several written overloads (`name`
                                // has a `Graph` form and a generic function form under
                                // `graph:name`), each with its own signature and its own `when`.
                                // A declaration is this rule's written form only when they state
                                // the same signature; another overload's condition is not this
                                // rule's, and taking it asks a non-generic rule about type
                                // variables it never bound (`is_function::<F>` on `(g: Graph)`)
                                // so the rule can never apply. The signatures are compared as
                                // written, resource clauses left out (`sameWrittenSignature`): a
                                // declaration written in the other call form
                                // (`slice<axis, a, b, s>(xs)`) states the same written parameters
                                // as the kernel rule it names `(t, axis, a, b, s)` and is that
                                // rule, so it keeps the declaration's condition, as it always has.
                                if (!sameWrittenSignature(kept.signature, candidate.signature)) {
                                    continue;
                                }
                                // The written declaration states the parameter list, its
                                // defaults and its `when` condition; the rule is the candidate
                                // that answers the call. Read the declaration's written
                                // signature, defaults and condition onto the rule so a call that
                                // leaves a defaulted parameter out (`error(kind)`) is planned and
                                // completed here as the declaration states it, not left to the
                                // graph builder, and a call whose arguments the condition refuses
                                // is not taken where the declaration says the rule does not apply.
                                if (candidate.signature == nullptr) {
                                    candidate.signature = kept.signature;
                                    candidate.genericTemplate =
                                        candidate.signature != nullptr &&
                                        camel::core::type::containsTypeVar(
                                            const_cast<camel::core::type::FunctionType *>(
                                                candidate.signature));
                                }
                                if (candidate.defaults == nullptr) {
                                    candidate.defaults = kept.defaults;
                                }
                                if (candidate.when == nullptr) {
                                    candidate.when = kept.when;
                                }
                                if (candidate.module == nullptr && kept.module != nullptr) {
                                    // The condition the rule took from the declaration is read
                                    // where the declaration is written (`ConditionContext`): the
                                    // rule candidate carries that module, so the type layer
                                    // re-walks its predicate names there and not in the module
                                    // whose call happened to select the rule.
                                    candidate.module     = kept.module;
                                    candidate.moduleName = kept.moduleName;
                                }
                                kept = candidate;
                            }
                        }
                    } else if (
                        candidate.form != Candidate::Form::OperatorRule &&
                        !candidate.nativeUri.empty()) {
                        // The rule was read first and the declaration of the same URI comes
                        // after it: keep what the declaration states on the rule that stays.
                        for (Candidate &kept : unique) {
                            if (kept.form == Candidate::Form::OperatorRule &&
                                kept.nativeUri == candidate.nativeUri) {
                                // The declaration belongs to this rule only when both state the
                                // same signature: another written overload under one kernel URI
                                // keeps its own condition and defaults. The comparison is the one
                                // `sameWrittenSignature` makes: the parameters a call writes,
                                // resources left out, so a declaration in the other call form
                                // (`with <...>`) and the rule it writes are one overload.
                                if (!sameWrittenSignature(kept.signature, candidate.signature)) {
                                    continue;
                                }
                                if (kept.signature == nullptr) {
                                    kept.signature = candidate.signature;
                                    kept.genericTemplate =
                                        kept.signature != nullptr &&
                                        camel::core::type::containsTypeVar(
                                            const_cast<camel::core::type::FunctionType *>(
                                                kept.signature));
                                }
                                if (kept.defaults == nullptr) {
                                    kept.defaults = candidate.defaults;
                                }
                                if (kept.when == nullptr) {
                                    kept.when = candidate.when;
                                }
                                if (kept.module == nullptr && candidate.module != nullptr) {
                                    // The condition the rule takes from the declaration is read in
                                    // the module that wrote it; the rule carries that module with
                                    // the condition.
                                    kept.module     = candidate.module;
                                    kept.moduleName = candidate.moduleName;
                                }
                            }
                        }
                    }
                    continue;
                }
            }
            unique.push_back(std::move(candidate));
        }
        out = std::move(unique);
    }
    if (declaringModules) {
        // A use inside a generic instance's body asks the modules that declare its argument
        // types for their operator overloads too: the body is built in the caller's module, and
        // what the type's own module declares for the operator is not in the caller's import
        // rows. The graph builder's operator lookup performs the same overlay at those bodies
        // (Builder::addDeclaringModuleOverloads), adding overloads only, not the group's rules.
        const std::string wanted = camel::core::isInequalityOperatorGroup(group)
                                       ? std::string(camel::core::equalityOperatorGroup())
                                       : group;
        for (const auto &[module, ignored] : builder_.declaringModulesOf(withTypes, normTypes)) {
            (void)ignored;
            if (module == nullptr) {
                continue;
            }
            const int layer = layerOf(module);
            for (const auto &overload :
                 builder_.exports().exportedOperatorOverloads(*module, wanted)) {
                const camel::core::module::Entity &exported = overload.overloads;
                if (camel::core::module::detail::EntityAccess::isGraphSet(exported)) {
                    for (const auto &graphHandle :
                         *camel::core::module::detail::EntityAccess::graphSet(exported)) {
                        const compile_graph_ptr_t graph = asCompileGraph(graphHandle);
                        appendGraph(out, graph.get(), layer);
                    }
                } else if (camel::core::module::detail::EntityAccess::isGenericTemplate(exported)) {
                    for (const generic_template_ptr_t &tmpl :
                         builder_.girTemplatesOfEntity(exported)) {
                        appendTemplate(out, tmpl.get(), layer, true);
                    }
                }
            }
            // A module's body-less native function is also a rule of the group under its name
            // (`graph::name`, `graph::exit`): the module's name layer, not its operator overload
            // table, holds it. Ask the declaring module itself for the name, as the builder's
            // group lookup does when it reads that module's rules.
            for (const Candidate &nativeCandidate : nameCandidates(*module, group, false, false)) {
                const bool known = std::any_of(out.begin(), out.end(), [&](const Candidate &kept) {
                    if (kept.form != nativeCandidate.form) {
                        return false;
                    }
                    if (nativeCandidate.nativeRule != nullptr || kept.nativeRule != nullptr) {
                        return kept.nativeRule == nativeCandidate.nativeRule;
                    }
                    return kept.node == nativeCandidate.node &&
                           kept.ruleUri == nativeCandidate.ruleUri;
                });
                if (!known) {
                    out.push_back(nativeCandidate);
                }
            }
        }
    }
    // A rule the prelude declaration claims carries that declaration's written signature only as
    // the grafted reading (`graftedSignature`): the rule's own resolver states no signature, so a
    // call that leaves a defaulted parameter out (`error(kind)`) is not planned from the
    // declaration and the record says NoMatch, handing the call to the graph builder's group
    // path. Read the declaration the rule's `from` URI names and keep its written signature and
    // defaults on the rule when the call can be completed from them: every parameter the call
    // leaves out has a default in the declaration. A call the declaration cannot complete
    // (`x[rows]` against `operator [](arr, indices, axis)`, whose axis states no default) is the
    // rule's own resolver's to answer, as the graph builder's group path reads it, and a rule
    // whose resolver states its own signature (`tiles:inspect`, `autodiff:grad`) keeps that
    // reading.
    if (!out.empty() && builder_.context_ != nullptr) {
        // The declaration a rule names by URI is looked up in one index built once for this
        // group call: the module's declarations first, the prelude's after them, so a name the
        // module claims is not answered by the prelude's declaration of the same URI. Walking
        // the whole declaration table for each candidate made the group call quadratic.
        std::unordered_map<std::string, const Declaration *> declarationsByUri;
        bool declarationsIndexed    = false;
        const auto declarationOfUri = [&](const std::string &uri) -> const Declaration * {
            if (uri.empty()) {
                return nullptr;
            }
            if (!declarationsIndexed) {
                declarationsIndexed    = true;
                const auto indexModule = [&](const camel::core::module::Module *module) {
                    if (module == nullptr) {
                        return;
                    }
                    const ModuleNames *names = builder_.nameTables().find(module);
                    if (names == nullptr) {
                        return;
                    }
                    for (const auto &declaration : names->declarations) {
                        if (declaration == nullptr || declaration->node == nullptr) {
                            continue;
                        }
                        const auto tagged = builder_.nativeOperatorUri(declaration->node);
                        if (tagged.has_value()) {
                            declarationsByUri.emplace(*tagged, declaration.get());
                        }
                    }
                };
                indexModule(&user);
                if (const auto prelude = builder_.context_->preludeModule(); prelude != nullptr) {
                    indexModule(prelude.get());
                }
            }
            const auto found = declarationsByUri.find(uri);
            return found == declarationsByUri.end() ? nullptr : found->second;
        };
        for (Candidate &candidate : out) {
            if (candidate.form != Candidate::Form::OperatorRule || candidate.signature != nullptr ||
                candidate.defaults != nullptr) {
                continue;
            }
            const auto *resolver =
                static_cast<const camel::core::type::FuncTypeResolver *>(candidate.nativeRule);
            if (resolver == nullptr || resolver->graftedSignature() == nullptr) {
                continue;
            }
            const std::string &uri =
                !candidate.ruleUri.empty() ? candidate.ruleUri : candidate.nativeUri;
            const Declaration *declaration = declarationOfUri(uri);
            if (declaration == nullptr || declaration->signature == nullptr ||
                declaration->defaults == nullptr) {
                continue;
            }
            const FunctionType *signature = declaration->signature;
            const size_t withCount        = signature->withTypesCount();
            const size_t normCount        = signature->normTypesCount();
            const size_t fixedWith =
                signature->hasWithRest() && withCount > 0 ? withCount - 1 : withCount;
            const size_t fixedNorm =
                signature->hasRest() && normCount > 0 ? normCount - 1 : normCount;
            const bool completes = [&] {
                if ((withTypes.size() > fixedWith && !signature->hasWithRest()) ||
                    (normTypes.size() > fixedNorm && !signature->hasRest())) {
                    return false;
                }
                for (size_t i = withTypes.size(); i < fixedWith; ++i) {
                    if (i >= declaration->defaults->with.size() ||
                        declaration->defaults->with[i].expr == nullptr) {
                        return false;
                    }
                }
                for (size_t i = normTypes.size(); i < fixedNorm; ++i) {
                    if (i >= declaration->defaults->norm.size() ||
                        declaration->defaults->norm[i].expr == nullptr) {
                        return false;
                    }
                }
                return true;
            }();
            if (!completes) {
                continue;
            }
            candidate.signature       = declaration->signature;
            candidate.genericTemplate = camel::core::type::containsTypeVar(
                const_cast<camel::core::type::FunctionType *>(candidate.signature));
            candidate.defaults = declaration->defaults;
        }
    }
    // The rule is the operator: the Camel function the operator's semantics names as its
    // definition (`tensor_definitions.sigmoid` for `tensor:sigmoid`) states what the operator
    // computes and is not a second overload of the group name. When a group call gathers both,
    // the definition function is dropped so the rule is the one that applies; the builder's group
    // path resolves the rule alone.
    {
        // Every rule the check asks about is read from `out` before any candidate is moved out of
        // it: a candidate moved-from while the loop still looks at the rules of the group answers
        // with an empty URI, and the definition function would be kept beside the rule.
        std::vector<bool> keep(out.size(), true);
        for (std::size_t index = 0; index < out.size(); ++index) {
            const Candidate &candidate = out[index];
            bool definition            = false;
            if (candidate.form != Candidate::Form::OperatorRule) {
                const camel::core::module::Module *module =
                    candidate.module != nullptr ? candidate.module : nullptr;
                if (module != nullptr) {
                    const std::string moduleName =
                        !candidate.moduleName.empty() ? candidate.moduleName : module->name();
                    const std::string written =
                        candidate.declaration != nullptr
                            ? candidate.declaration->name
                            : (candidate.node != nullptr ? candidate.node->name() : std::string());
                    const auto tail = written.rfind("::");
                    const std::string name =
                        tail == std::string::npos ? written : written.substr(tail + 2);
                    for (const Candidate &rule : out) {
                        if (definition || rule.form != Candidate::Form::OperatorRule) {
                            continue;
                        }
                        const std::string &uri =
                            !rule.ruleUri.empty() ? rule.ruleUri : rule.nativeUri;
                        const auto found = camel::core::OperatorTable::instance().lookup(uri);
                        if (!found.has_value()) {
                            continue;
                        }
                        const auto *semantics =
                            camel::core::OperatorTable::instance().semantics(*found);
                        if (semantics == nullptr || !semantics->definition.has_value()) {
                            continue;
                        }
                        definition = semantics->definition->module == moduleName &&
                                     semantics->definition->function == name;
                    }
                }
            }
            keep[index] = !definition;
        }
        std::vector<Candidate> resolved;
        resolved.reserve(out.size());
        for (std::size_t index = 0; index < out.size(); ++index) {
            if (keep[index]) {
                resolved.push_back(std::move(out[index]));
            }
        }
        out = std::move(resolved);
    }
    return out;
}

std::vector<Candidate> OverloadCandidates::declaringModuleNameCandidates(
    const std::string &name, const camel::core::type::type_vec_t &withTypes,
    const camel::core::type::type_vec_t &normTypes) {
    std::vector<Candidate> out;
    (void)withTypes;
    (void)normTypes;
    if (name.empty()) {
        return out;
    }
    if (builder_.program_ == nullptr) {
        return out;
    }
    for (const auto &[owner, unit] : builder_.program_->units_) {
        (void)unit;
        if (owner == nullptr) {
            continue;
        }
        const int layer = layerOf(owner);
        for (const Candidate &candidate : nameCandidates(*owner, name, false, false)) {
            const bool known = std::any_of(out.begin(), out.end(), [&](const Candidate &kept) {
                if (kept.form != candidate.form) {
                    return false;
                }
                if (candidate.nativeRule != nullptr || kept.nativeRule != nullptr) {
                    return kept.nativeRule == candidate.nativeRule;
                }
                return kept.node == candidate.node && kept.ruleUri == candidate.ruleUri;
            });
            if (!known) {
                Candidate added = candidate;
                added.layer     = layer;
                out.push_back(std::move(added));
            }
        }
    }
    return out;
}

camel::core::type::Type *OverloadCandidates::rangeValueType() const {
    return builder_.rangeValueType();
}

camel::core::type::Type *OverloadCandidates::rangeArrayType() const {
    return builder_.rangeArrayType();
}

} // namespace camel::compile::gir
