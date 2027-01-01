// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "overload_candidates.h"

#include "builder.h"
#include "builder_helpers.h"
#include "name_table.h"

#include "camel/compile/gct/tree.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/ref.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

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

/// Whether two candidates name the same declaration: the declaration record, the native rule, or
/// the function node it was reached through.
bool sameCandidate(const Candidate &a, const Candidate &b) {
    if (a.declaration != nullptr || b.declaration != nullptr) {
        return a.declaration == b.declaration;
    }
    if (a.nativeRule != nullptr || b.nativeRule != nullptr) {
        return a.nativeRule == b.nativeRule && a.ruleUri == b.ruleUri;
    }
    return a.node != nullptr && a.node == b.node;
}

/// Whether two parameter types are one parameter of a rule and of the written declaration the
/// rule implements: a kernel's fixed signature spells an array the declaration accepts at any
/// rank (`T[...]`) as the one-unknown-extent array (`T[]`) of the same element type. A shape the
/// declaration states (`T[4]`, `T[?]`, `T[3, ...]`) is another shape and stays a candidate of its
/// own.
bool sameArraySpelling(Type *left, Type *right) {
    if (left == nullptr || right == nullptr || left->code() != TypeCode::Array ||
        right->code() != TypeCode::Array) {
        return false;
    }
    const auto *leftArray  = tt::as_ptr<ArrayType>(left);
    const auto *rightArray = tt::as_ptr<ArrayType>(right);
    const auto openRank    = [](const ArrayType *array) {
        return array->anyRank() && array->rank() == 0;
    };
    const auto unknownExtent = [](const ArrayType *array) {
        return !array->anyRank() && array->rank() == 1 && array->extents()[0].isUnknown();
    };
    if (!((openRank(leftArray) && unknownExtent(rightArray)) ||
          (unknownExtent(leftArray) && openRank(rightArray)))) {
        return false;
    }
    Type *leftElement  = leftArray->elemType();
    Type *rightElement = rightArray->elemType();
    if (leftElement == nullptr || rightElement == nullptr) {
        return false;
    }
    return leftElement->equals(rightElement) ||
           ((containsTypeVar(leftElement) || containsTypeVar(rightElement)) &&
            leftElement->toString() == rightElement->toString());
}

// Whether two function types stand for the same call shape: parameter counts, rest/constas
// flags and parameter types, ignoring parameter names and the written purity (a declaration and
// the group rule implementing it spell those differently). `arraySpelling` reads the one shape
// a rule and its declaration may spell differently; see `sameArraySpelling`.
bool sameSignatureShape(const FunctionType *a, const FunctionType *b, bool arraySpelling = false) {
    if (a == nullptr || b == nullptr) {
        return true;
    }
    if (a->withTypesCount() != b->withTypesCount() || a->normTypesCount() != b->normTypesCount() ||
        a->hasRest() != b->hasRest() || a->hasWithRest() != b->hasWithRest() ||
        a->hasConstas() != b->hasConstas()) {
        return false;
    }
    const auto sameParameter = [arraySpelling](Type *left, Type *right) {
        if (left->equals(right)) {
            return true;
        }
        // A rule's signature is built under its own type-variable objects; the declaration's
        // variables of the same names are another set. Equality of the written shape is what
        // this test is for, so two variable-bearing types that print the same are the same
        // shape.
        if ((containsTypeVar(left) || containsTypeVar(right)) &&
            left->toString() == right->toString()) {
            return true;
        }
        return arraySpelling && sameArraySpelling(left, right);
    };
    for (size_t i = 0; i < a->withTypesCount(); ++i) {
        // The pack position is compared by its element type below: the pack is the same
        // parameters on both sides, and a rule's closed signature states the element type the
        // declaration writes (`with <...slots: int>`); a pack that writes none keeps the `void`
        // slot on both sides.
        const bool pack = a->hasWithRest() && i + 1 == a->withTypesCount();
        if (!pack && (a->withIsVarAt(i) != b->withIsVarAt(i) ||
                      a->withIsConstasAt(i) != b->withIsConstasAt(i))) {
            return false;
        }
        Type *left  = a->withTypeAt(i);
        Type *right = b->withTypeAt(i);
        if ((left == nullptr) != (right == nullptr)) {
            return false;
        }
        if (left != nullptr && !sameParameter(left, right)) {
            return false;
        }
    }
    for (size_t i = 0; i < a->normTypesCount(); ++i) {
        const bool pack = a->hasRest() && i + 1 == a->normTypesCount();
        if (!pack && (a->normIsVarAt(i) != b->normIsVarAt(i) ||
                      a->normIsConstasAt(i) != b->normIsConstasAt(i))) {
            return false;
        }
        Type *left  = a->normTypeAt(i);
        Type *right = b->normTypeAt(i);
        if ((left == nullptr) != (right == nullptr)) {
            return false;
        }
        if (left != nullptr && !sameParameter(left, right)) {
            return false;
        }
    }
    return true;
}

/// The module that declares the operators of a numeric array (docs/design/values/arrays.cn.md
/// 6.1; design principles 7.7): a named type's operators live with its declaration, and a
/// numeric array is a type the language gives its arithmetic, unary negation and comparisons to
/// on the module that implements them, `tensor`.
constexpr const char *kArrayOperatorModule = "tensor";

/// Whether `type` is an array of numbers: one of the eight integer widths, f32/f64 or the reduced
/// floats (`isNumericScalar`). A `bool`, string, struct or enum array is not one, and an element
/// still a type variable is not answered here (its instance does). `mask` admits the bool array of
/// a mask too: `!` over the mask is `!==`'s negation.
bool arrayOperatorOperandType(Type *type, bool mask = false) {
    type = valueTypeOf(type);
    const auto *array =
        type != nullptr && type->code() == TypeCode::Array ? tt::as_ptr<ArrayType>(type) : nullptr;
    Type *element = array != nullptr ? array->elemType() : nullptr;
    return element != nullptr && !containsTypeVar(element) &&
           (camel::core::type::isNumericScalar(element->code()) ||
            (mask && element->code() == TypeCode::Bool));
}

bool arrayOperatorOperand(const type_vec_t &types, bool mask = false) {
    return std::any_of(types.begin(), types.end(), [&](Type *type) {
        return arrayOperatorOperandType(type, mask);
    });
}

} // namespace

OverloadCandidates::OverloadCandidates(Builder &builder, const camel::core::module::Module &user)
    : builder_(builder), user_(user) {}

void OverloadCandidates::appendArrayOperatorCandidates(
    const camel::core::module::Module &user, const std::string &group,
    const camel::core::type::type_vec_t &withTypes, const camel::core::type::type_vec_t &normTypes,
    std::vector<Candidate> &out) {
    const bool mask = group == "__not__"; // `!==` is `!` of `===` on the bool mask
    if ((!camel::core::isNumericArrayOperatorGroup(group) && !mask) ||
        builder_.context_ == nullptr) {
        return;
    }
    if (!arrayOperatorOperand(withTypes, mask) && !arrayOperatorOperand(normTypes, mask)) {
        return;
    }
    // A written `import tensor` already has these candidates below, with its names and namespace.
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
    // The candidates are the declaring module's operator group for this operator, read directly:
    // the unit is recorded as reading that module's interface (its closure and its cache key
    // count the read, and a recorded unit replays it), and no import site, name, namespace or
    // default reference is written into the unit.
    importer.noteInterfaceRead(module);
    for (const auto &operatorGroup : importer.readOperatorGroups(group)) {
        appendRuleGroup(out, operatorGroup, layerOf(module.get()));
    }
}

void OverloadCandidates::setTemplateProvider(TemplateCandidateProvider provider) {
    templateProvider_ = std::move(provider);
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
    // The name table pairs each top-level declaration with its DECL record (`Declaration::node`)
    // and its FUNC body (`Declaration::definition`); the node a candidate names is read from the
    // declaration side, not counted again here.
    for (const auto &declaration : names->declarations) {
        if (declaration == nullptr) {
            continue;
        }
        if ((node->type() == gct::NodeKind::DECL && declaration->node == node) ||
            (node->type() == gct::NodeKind::FUNC && declaration->definition == node)) {
            return declaration.get();
        }
    }
    return nullptr;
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

void OverloadCandidates::appendEntity(
    std::vector<Candidate> &out, const void *entityHandle, int layer) const {
    if (entityHandle == nullptr) {
        return;
    }
    const auto &entity = *static_cast<const camel::core::module::Entity *>(entityHandle);
    Builder::OperatorOverloads set;
    builder_.gatherOverloads(entity, set, false);
    for (const auto &graph : set.graphs) {
        appendGraph(out, graph.get(), layer);
    }
    if (templateProvider_) {
        templateProvider_(entity, layer, out);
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
    builder_.keepCheckedOperatorGroup(group);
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
    // The row this declaration is: a graph an overload entity reached it through (`appendGraph`)
    // names the same row, so the two paths are one candidate and not two applicable signatures.
    candidate.declaration     = declaration;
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
        if (fact.hasDefaults && fact.defaults == nullptr) {
            // A call that leaves a defaulted slot out (`error(kind)`) is planned and completed by
            // the declaration's defaults, read onto the rule the row names (the dedup below), as a
            // source declaration's are. The row's defaults are facts about its written parameter
            // lists, so the nodes are made in a tree of the row's own, the first time a candidate
            // needs them.
            if (fact.defaultsTree == nullptr) {
                fact.defaultsTree = std::make_shared<camel::compile::gct::Tree>();
            }
            Builder::DeclarationDefaults values;
            if (Builder::ProgramState::catalogueOperatorDefaults(
                    fact,
                    signature,
                    fact.defaultsTree.get(),
                    values)) {
                auto table = std::make_shared<camel::compile::gct::Tree::ParameterDefaults>();
                table->with.resize(values.with.size());
                table->norm.resize(values.norm.size());
                for (std::size_t i = 0; i < values.with.size(); ++i) {
                    if (values.with[i]) {
                        table->with[i].expr = values.with[i]->expr;
                    }
                }
                for (std::size_t i = 0; i < values.norm.size(); ++i) {
                    if (values.norm[i]) {
                        table->norm[i].expr = values.norm[i]->expr;
                    }
                }
                fact.defaults = std::move(table);
            }
        }
        if (fact.declaration == nullptr) {
            auto declaration           = std::make_shared<camel::compile::name::Declaration>();
            declaration->kind          = camel::compile::NameKind::Operator;
            declaration->name          = fact.name;
            declaration->module        = owner;
            declaration->signature     = signature;
            declaration->defaults      = fact.defaults.get();
            declaration->operatorGroup = true;
            fact.declaration           = std::move(declaration);
        } else if (fact.declaration->defaults == nullptr) {
            fact.declaration->defaults = fact.defaults.get();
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
        candidate.defaults        = fact.defaults.get();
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
            // The source module's name table holds a declaration under the name it declares,
            // namespaces included (`cxx::fold` of `std::cxx::fold`): the binding's remote reference
            // is that name, and its tail would find a namespaced declaration only by accident.
            appendModuleNativeFunctions(out, sourceName.toString(), source.get(), 2);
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
    // The name table pairs the declaration with its body's FUNC node when the module is declared
    // (`Declaration::definition`); a native, operator-group or body-less declaration has none.
    return declaration.definition;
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
        // Design principles 7.7: a numeric array's operators belong to the module that declares
        // them, `tensor`, whose operator group is read for the call without importing the module
        // (so nothing of it is among the imports above when no `import tensor` was written).
        appendArrayOperatorCandidates(user, group, withTypes, normTypes, out);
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
                    // The declaring module's generic templates are read through the declaration
                    // side, as every entity's are.
                    if (templateProvider_) {
                        templateProvider_(exported, layer, out);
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

std::vector<Candidate>
OverloadCandidates::mergeRuleDeclarations(std::vector<Candidate> candidates) const {
    if (candidates.empty()) {
        return candidates;
    }
    // A written declaration and its native function are the same declaration reached by two
    // paths: the row carries the written signature, the native candidate the URI the declaration
    // names. They are one candidate, with both facts; the written one keeps the form its call
    // resolves through. Two paths to one candidate also state its defaults, its `when` condition
    // and its module between them; the candidate that stays keeps all of them.
    std::vector<Candidate> out;
    out.reserve(candidates.size());
    for (Candidate &candidate : candidates) {
        if (candidate.declaration == nullptr && candidate.nativeRule == nullptr &&
            candidate.node == nullptr) {
            out.push_back(std::move(candidate));
            continue;
        }
        bool merged = false;
        for (Candidate &seen : out) {
            if (seen.node != nullptr && candidate.node != nullptr && seen.node == candidate.node) {
                if (seen.nativeUri.empty()) {
                    seen.nativeUri = candidate.nativeUri;
                }
                if (candidate.isGeneric() && !seen.isGeneric()) {
                    // The same declaration reached by a path that names its written type
                    // parameters: the one candidate binds them from the call's arguments.
                    seen.genericTemplate = true;
                }
                merged = true;
                break;
            }
            if (sameCandidate(seen, candidate)) {
                // The same candidate reached by two paths: the copy that stays keeps the
                // parameter defaults and the `when` condition the other states, so a call that
                // omits some `with` arguments is planned and completed like any other call, and
                // a candidate whose declaration carries a condition is not taken where the
                // condition fails.
                if (seen.defaults == nullptr) {
                    seen.defaults = candidate.defaults;
                }
                if (seen.when == nullptr) {
                    seen.when = candidate.when;
                }
                if (seen.module == nullptr && candidate.module != nullptr) {
                    // The copy that stays is the same declaration reached by a path that did not
                    // name its module; the condition it just took is read in the module that
                    // wrote it (`ConditionContext`), so it carries that module with the
                    // condition.
                    seen.module     = candidate.module;
                    seen.moduleName = candidate.moduleName;
                }
                merged = true;
                break;
            }
        }
        if (!merged) {
            out.push_back(std::move(candidate));
        }
    }
    // A body-less native declaration and the group rule that implements it are one candidate
    // reached two ways: the declaration carries the written signature and `when`, the rule the
    // operator identity and the rule layer that answers whether it applies. Keep the rule; the
    // graph builder resolves its URI, and a declaration without a rule under it stays. Two shapes
    // for one operator would read as two applicable candidates. Read what the rules say before
    // anything is moved out of the set: a candidate moved into `merged` no longer carries the URI
    // an earlier candidate is matched against.
    std::vector<const FunctionType *> ruleSignatures;
    std::vector<std::pair<std::string, const FunctionType *>> ruleShapes;
    for (const Candidate &kept : out) {
        if (kept.form != Candidate::Form::OperatorRule) {
            continue;
        }
        if (!kept.ruleUri.empty()) {
            ruleShapes.emplace_back(kept.ruleUri, kept.signature);
        }
        if (!kept.nativeUri.empty()) {
            ruleShapes.emplace_back(kept.nativeUri, kept.signature);
        }
        if (kept.signature != nullptr) {
            ruleSignatures.push_back(kept.signature);
        }
    }
    // The rule is the candidate that stays, but its omitted `with` arguments take their defaults
    // from the written declaration the rule implements (`rewrite<rules>` omits nine of them):
    // move that reading to the rule before any candidate is moved into the merge.
    for (const Candidate &declaration : out) {
        if (declaration.form == Candidate::Form::OperatorRule || !declaration.native ||
            declaration.node == nullptr || !declaration.node->nativeDeclaration() ||
            declaration.defaults == nullptr) {
            continue;
        }
        for (Candidate &rule : out) {
            if (rule.form != Candidate::Form::OperatorRule || rule.defaults != nullptr) {
                continue;
            }
            const bool same =
                !declaration.nativeUri.empty()
                    ? (rule.ruleUri == declaration.nativeUri ||
                       rule.nativeUri == declaration.nativeUri)
                    : (rule.signature != nullptr && declaration.signature != nullptr &&
                       rule.signature->toString() == declaration.signature->toString());
            if (same) {
                rule.defaults = declaration.defaults;
                break;
            }
        }
    }
    std::vector<Candidate> merged;
    merged.reserve(out.size());
    for (Candidate &candidate : out) {
        // A native declaration is one candidate with the group rule that implements its URI. A
        // declaration a record states (the catalogue's operator facts: a declaration the record
        // names with no declaration node of its own) is such a declaration as well. Only a
        // candidate that says it is native is asked for a declaration node: a local value or a
        // graph candidate carries the node its binding stands at, not a declaration.
        const bool nativeDeclaration =
            candidate.native && (candidate.node != nullptr ? candidate.node->nativeDeclaration()
                                                           : candidate.declaration != nullptr);
        if (candidate.form != Candidate::Form::OperatorRule && nativeDeclaration) {
            const std::string &uri = candidate.nativeUri;
            const bool ruleHeld    = [&] {
                if (!uri.empty()) {
                    // One native URI can publish several written overloads (`slice` has a four-
                    // and a five-argument form under `std:op/slice_sub`). A rule and a declaration
                    // are one candidate only when they also state the same signature; a
                    // differently shaped declaration is another overload and stays, even though
                    // the rule shares its URI. The same overload can differ in the array spelling
                    // the kernel's fixed signature uses (`T[]`) and the declaration writes
                    // (`T[...]`): that one parameter is the same, so the rule still holds the
                    // declaration and the omitted `with` arguments get the declaration's defaults.
                    return std::any_of(
                        ruleShapes.begin(),
                        ruleShapes.end(),
                        [&](const auto &shape) {
                            if (shape.first != uri) {
                                return false;
                            }
                            if (shape.second == nullptr || candidate.signature == nullptr) {
                                return true;
                            }
                            return sameSignatureShape(shape.second, candidate.signature, true);
                        });
                }
                // A declaration read from an imported module's fallback map can stand without
                // its written `from` URI; its written signature is then what names the group rule
                // that implements it.
                if (candidate.signature == nullptr) {
                    return false;
                }
                return std::any_of(
                    ruleSignatures.begin(),
                    ruleSignatures.end(),
                    [&](const FunctionType *sig) {
                        return sameSignatureShape(sig, candidate.signature, true);
                    });
            }();
            if (ruleHeld) {
                continue;
            }
        }
        merged.push_back(std::move(candidate));
    }
    return merged;
}

camel::core::type::Type *OverloadCandidates::rangeValueType() const {
    return builder_.rangeValueType();
}

camel::core::type::Type *OverloadCandidates::rangeArrayType() const {
    return builder_.rangeArrayType();
}

void Builder::keepCheckedOperatorGroup(const oper_group_ptr_t &group) {
    program_->checkedOperatorGroups_.push_back(group);
}

} // namespace camel::compile::gir
