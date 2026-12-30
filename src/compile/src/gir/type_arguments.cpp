// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Explicit types are consumed while building concrete graphs, never passed as values.

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/data/primary.h"
#include "camel/utils/str.h"
#include <algorithm>
#include <unordered_set>
#include <utility>

namespace camel::compile::gir {
using namespace core::type;
using namespace core::error;

FunctionType *Builder::signatureForArgumentContext(node_handle_t target, size_t withWritten) const {
    if (const auto generic = genericDrefs_.find(target); generic != genericDrefs_.end()) {
        // A name with several generic functions gives the arguments a type only when every
        // overload declares the same parameters; a set whose entries differ says nothing about
        // which one a call means, exactly as an operator set whose entries differ does.
        std::vector<generic_template_ptr_t> candidates = genericOverloadsOf(target);
        if (withWritten > 0) {
            std::erase_if(candidates, [&](const generic_template_ptr_t &candidate) {
                return candidate->funcType->withTypesCount() < withWritten;
            });
        }
        if (candidates.size() > 1) {
            const FunctionType *first = candidates.front()->funcType;
            for (const auto &candidate : candidates) {
                const FunctionType *other = candidate->funcType;
                if (other->withTypesCount() != first->withTypesCount() ||
                    other->normTypesCount() != first->normTypesCount()) {
                    return nullptr;
                }
                for (size_t i = 0; i < first->withTypesCount(); ++i) {
                    if (!other->withTypeAt(i)->equals(first->withTypeAt(i))) {
                        return nullptr;
                    }
                }
                for (size_t i = 0; i < first->normTypesCount(); ++i) {
                    if (!other->normTypeAt(i)->equals(first->normTypeAt(i))) {
                        return nullptr;
                    }
                }
            }
        }
        return candidates.empty() ? nullptr : candidates.front()->funcType;
    }
    if (nodeTypeOf(target)->code() == TypeCode::Function) {
        return static_cast<FunctionType *>(nodeTypeOf(target));
    }
    if (!isDrefNode(target))
        return nullptr;
    const auto &named = nodeGraphOf(target)->drefTarget(target);
    if (std::holds_alternative<graph_vec_ptr_t>(named)) {
        const auto graphs = std::get<graph_vec_ptr_t>(named);
        if (graphs && graphs->size() == 1 && !decoratedOf_.contains(graphs->front().get())) {
            return graphs->front()->funcType();
        }
    } else if (std::holds_alternative<oper_group_ptr_t>(named)) {
        const auto ops = std::get<oper_group_ptr_t>(named);
        // The parameters of a native operator, when its signature does not depend on the call: an
        // overload set whose fixed entries declare the same parameters still has one signature to
        // give the arguments expected types (`p->run<[]>`: the empty array is a `Rule[]` because
        // the operator's `rules` parameter says so). A name whose entries differ, or whose
        // signature is computed from its arguments, gives none and its arguments are typed as
        // they were. Two entries with equal parameters are one signature even when the
        // declarations made two `FunctionType`s.
        const auto sameParameters = [](FunctionType *a, FunctionType *b) {
            if (a == nullptr || b == nullptr || a->withTypesCount() != b->withTypesCount() ||
                a->normTypesCount() != b->normTypesCount()) {
                return false;
            }
            for (size_t i = 0; i < a->withTypesCount(); ++i) {
                if (!a->withTypeAt(i)->equals(b->withTypeAt(i))) {
                    return false;
                }
            }
            for (size_t i = 0; i < a->normTypesCount(); ++i) {
                if (!a->normTypeAt(i)->equals(b->normTypeAt(i))) {
                    return false;
                }
            }
            return true;
        };
        FunctionType *same = nullptr;
        bool mixed         = false;
        bool packSkipped   = false;
        for (const auto &[uri, resolver] : ops->resolvers()) {
            // A rule the module declares gives its parameters, a generic declaration too; a rule
            // whose signature is computed has none of its own (design principles 9.4: the
            // declaration is the one source of a signature).
            FunctionType *fixed = resolver ? resolver->fixedSignature() : nullptr;
            if (fixed == nullptr && resolver) {
                fixed = resolver->declaredSignature();
            }
            if (fixed == nullptr && resolver) {
                fixed = resolver->graftedSignature();
            }
            // A rest parameter takes arguments of any types and is expanded at the call: it is
            // not a position an argument is held to a type at.
            if (fixed != nullptr && (fixed->hasRest() || fixed->hasWithRest())) {
                // Its parameters are not a list of positions: the set has no one signature to
                // name them by, whichever other form it has.
                packSkipped = true;
                fixed       = nullptr;
            }
            if (fixed == nullptr || fixed->withTypesCount() < withWritten) {
                continue;
            }
            if (same == nullptr) {
                same = fixed;
            } else if (!sameParameters(same, fixed)) {
                mixed = true;
            }
        }
        if (same != nullptr && !mixed && !packSkipped) {
            return same;
        }
    }
    return nullptr;
}

bool Builder::writesExplicitTypeArguments(const GCT::node_ptr_t &callee) {
    GCT::node_ptr_t node = callee;
    while (node != nullptr) {
        if (node->type() == GCT::NodeKind::TAPP) {
            return true;
        }
        if (node->type() != GCT::NodeKind::WITH || node->size() == 0) {
            return false;
        }
        node = node->at(0);
    }
    return false;
}

type_bindings_t Builder::explicitTypeBindingsFor(
    const generic_template_ptr_t &tmpl, type_vec_t types, const std::vector<std::string> &given,
    const GCT::node_ptr_t &writtenAt) {
    std::vector<std::string> names = typeParameterNames(tmpl);
    if (!given.empty()) {
        // By name: each type variable of the signature once, in any order.
        std::vector<Type *> byPosition(names.size(), nullptr);
        for (size_t i = 0; i < given.size(); ++i) {
            const auto at = std::ranges::find(names, given[i]);
            std::string problem;
            if (at == names.end())
                problem = "'" + given[i] + "' is not a type parameter of " + tmpl->name;
            else if (byPosition[static_cast<size_t>(at - names.begin())] != nullptr)
                problem = "type parameter '" + given[i] + "' is given twice";
            if (!problem.empty()) {
                diags_->of(SemanticDiag::GenericArgumentsMismatch)
                    .atOrigin(writtenAt->origin())
                    .commit(
                        tmpl->name,
                        "explicit type arguments",
                        problem + " (its type parameters: " +
                            strutil::join(names, ", ", [](const std::string &n) { return n; }) +
                            ")",
                        tmpl->funcType->toString());
                throw BuildAbortException();
            }
            byPosition[static_cast<size_t>(at - names.begin())] = types[i];
        }
        for (size_t i = 0; i < names.size(); ++i) {
            if (byPosition[i] == nullptr) {
                diags_->of(SemanticDiag::GenericArgumentsMismatch)
                    .atOrigin(writtenAt->origin())
                    .commit(
                        tmpl->name,
                        "explicit type arguments",
                        "type parameter '" + names[i] + "' is not given",
                        tmpl->funcType->toString());
                throw BuildAbortException();
            }
        }
        types = std::move(byPosition);
    }
    if (names.size() != types.size()) {
        diags_->of(SemanticDiag::GenericArgumentsMismatch)
            .atOrigin(writtenAt->origin())
            .commit(
                tmpl->name,
                "explicit type arguments",
                "expected " + std::to_string(names.size()) + " type argument(s), got " +
                    std::to_string(types.size()),
                tmpl->funcType->toString());
        throw BuildAbortException();
    }
    type_bindings_t bindings;
    for (size_t i = 0; i < types.size(); ++i) {
        bindings.emplace_back(names[i], types[i]);
    }
    return bindings;
}

node_handle_t Builder::visitTypeApplication(const GCT::node_ptr_t &gct) {
    const bool outerAllowed = std::exchange(genericCalleeAllowed_, true);
    // The call or `with` binding whose callee or target this application is: its record named the
    // overload, and a call's record also makes the call the one that binds the instance.
    const GCT::TypedTree::TypedNode *callRecord = std::exchange(typeApplicationCall_, nullptr);
    const GCT::TypedTree::TypedNode *withRecord = std::exchange(typeApplicationWith_, nullptr);
    node_handle_t target{};
    try {
        target = valueNodeOf(visit(gct->at(0)));
    } catch (...) {
        genericCalleeAllowed_ = outerAllowed;
        throw;
    }
    genericCalleeAllowed_ = outerAllowed;
    // Positional, or all named `A = int` (design principles 7.9): in the tree a name is a
    // constant string right before its type.
    type_vec_t types;
    std::vector<std::string> given;
    for (size_t i = 1; i < gct->size(); ++i) {
        if (gct->at(i)->type() == GCT::NodeKind::DATA && i + 1 < gct->size()) {
            given.push_back(
                std::static_pointer_cast<core::data::StringData>(gct->at(i)->data())->data());
            ++i;
        }
        types.push_back(resolveTypeNode(gct->at(i)->dataType(), gct->at(i)));
    }
    if (const auto found = genericDrefs_.find(target); found != genericDrefs_.end()) {
        // The overload is the one the checker's record selected: the call's record when this
        // application is the callee of a call (`f::<T>(...)`, `f::<T><w>(...)`), the `with`
        // binding's record when it is the target of one (`f::<T><w>` as a value), and the
        // application's own record when it stands alone (`f::<T>`). A name with one generic
        // function is that function; the builder does not fit the candidates a second time.
        const GCT::TypedTree::TypedNode *typed = callRecord != nullptr ? callRecord : withRecord;
        if (typed == nullptr) {
            typed = typedRecordOf(gct);
        }
        const GCT::TypedTree::ResolutionRecord *resolution =
            typed != nullptr ? typed->resolution.get() : nullptr;
        const std::vector<generic_template_ptr_t> candidates = genericOverloadsOf(target);
        const generic_template_ptr_t tmpl = selectedGenericTemplate(target, typed, gct);
        // The types the application wrote against the declarations' own type parameters: by name
        // each type variable once in any order, or by position. A count or a name no declaration of
        // the name takes is the application's to report, where it is written.
        const auto takesWrittenTypes = [&](const generic_template_ptr_t &declaration) {
            const std::vector<std::string> names = typeParameterNames(declaration);
            if (names.size() != types.size()) {
                return false;
            }
            return std::ranges::all_of(given, [&](const std::string &name) {
                return std::ranges::find(names, name) != names.end();
            });
        };
        const bool callCallee = callRecord != nullptr;
        if (callCallee && tmpl == nullptr &&
            std::ranges::none_of(candidates.begin(), candidates.end(), takesWrittenTypes)) {
            std::string listed;
            for (const auto &candidate : candidates) {
                listed += (listed.empty() ? "" : ", ") + candidate->name +
                          candidate->funcType->toString();
            }
            const std::string named =
                candidates.empty() ? std::string("?") : candidates.front()->name;
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(gct->origin())
                .commit(
                    named,
                    "explicit type arguments",
                    std::format(
                        "no overload of the name takes these {} type argument(s); the candidates "
                        "are {}",
                        types.size(),
                        listed),
                    candidates.empty() ? std::string("?")
                                       : candidates.front()->funcType->toString());
            throw BuildAbortException();
        }
        // A call's application leaves the instance to the call: it hands the call the type
        // arguments it wrote, and the call -- its record, or the names written beside those types
        // where a named argument left the record undecided -- names the declaration and binds the
        // instance with these types fixed, exactly as an inferred call binds it (the `with`
        // arguments' resources and value bindings included). A rest declaration keeps the value
        // path it had: a rest call expands an inferred signature, and the instance is made here.
        const bool restDeclaration =
            tmpl != nullptr && (tmpl->funcType->hasRest() || tmpl->funcType->hasWithRest());
        if (callCallee && !restDeclaration) {
            explicitCallTypeArguments_[target] = {types, given, gct};
            return target;
        }
        if (tmpl == nullptr) {
            // A value whose name carries several declarations none of which the record selected:
            // the record says whether more than one takes the types or none does.
            const std::string named =
                candidates.empty() ? std::string("?") : candidates.front()->name;
            std::string listed;
            for (const auto &candidate : candidates) {
                listed += (listed.empty() ? "" : ", ") + candidate->name +
                          candidate->funcType->toString();
            }
            if (resolution != nullptr &&
                resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
                diags_->of(SemanticDiag::GenericArgumentsMismatch)
                    .atOrigin(gct->origin())
                    .commit(
                        named,
                        "explicit type arguments",
                        "more than one overload takes these type arguments: " + listed,
                        candidates.front()->funcType->toString());
                throw BuildAbortException();
            }
            if (resolution != nullptr &&
                resolution->status == GCT::TypedTree::ResolutionRecord::Status::UnmetCondition) {
                std::vector<std::string> conditions;
                conditions.reserve(resolution->unmetConditions.size());
                for (const auto &part : resolution->unmetConditions) {
                    conditions.push_back(unmetConditionText(part));
                }
                std::sort(conditions.begin(), conditions.end());
                conditions.erase(
                    std::unique(conditions.begin(), conditions.end()),
                    conditions.end());
                diags_->of(SemanticDiag::WhenConditionUnmet)
                    .atOrigin(gct->origin())
                    .commit(
                        named,
                        "explicit type arguments",
                        strutil::join(conditions, "; ", [](const std::string &s) { return s; }));
                throw BuildAbortException();
            }
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(gct->origin())
                .commit(
                    named,
                    "explicit type arguments",
                    std::format(
                        "no overload of the name takes these {} type argument(s); the candidates "
                        "are {}",
                        types.size(),
                        listed),
                    candidates.front()->funcType->toString());
            throw BuildAbortException();
        }
        const type_bindings_t bindings = explicitTypeBindingsFor(tmpl, types, given, gct);
        if (tmpl->funcType->hasConstas()) {
            diags_->of(SemanticDiag::ConstasFunctionNeedsCall)
                .atOrigin(gct->origin())
                .commit(tmpl->name);
            throw BuildAbortException();
        }
        if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
            const WhenResult verdict =
                evaluateWhenCondition(when->condition, tmpl->funcType, bindings, {}, tmpl);
            if (verdict.fails()) {
                diags_->of(SemanticDiag::WhenConditionUnmet)
                    .atOrigin(gct->origin())
                    .commit(
                        tmpl->name,
                        "explicit type arguments",
                        tmpl->name + " — when " + when->text);
                throw BuildAbortException();
            }
            if (!verdict.holds()) {
                reportWhenProblem(verdict, tmpl->name, when->condition);
            }
        }
        auto graph = instantiateGeneric(tmpl, bindings, {}, {}, gct);
        if (graph == nullptr) {
            // Only a scope that holds an attempt back answers "no instance" instead of aborting,
            // and what the body said about the types it refused is that scope's to keep
            // (`SpeculativeInstantiation`). This position has no function then either, so the
            // attempt fails the same way a call that fails inside it does: the caller above the
            // scope is the one that decides what it means -- a search that has a candidate left,
            // or a rule's `when` template, for which a type it cannot be written for is not a
            // reason to report anything where the type was tried (the rule on
            // `generic-rule-instantiation-set-and-predicate`, §3).
            throw BuildAbortException();
        }
        currGraph_->addDependencyGraph(graph);
        // An instance of an `#impl` function that has an executor, called directly, is a call of
        // its kernel (design principles 8.8); the type arguments the call wrote are the kernel's
        // own when its variable is stated by them alone. Anywhere but the callee position the
        // instance is the function value, which is the body.
        if (outerAllowed && !insideImplBody()) {
            if (std::optional<ImplKernel> kernel = implKernelOfGraph(graph); kernel.has_value()) {
                node_handle_t drefNode{currGraph_->addDrefNode(
                    std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{kernel->group})};
                registerNodeOrigin(context_, drefNode, gct, "gir.dref.impl");
                if (!kernel->types.empty()) {
                    explicitOperatorTypes_[drefNode] = kernel->types;
                }
                return drefNode;
            }
        }
        node_handle_t value = createFuncDataNode(graph, true, false);
        // The instance is made here for a value use and for a rest declaration's call, which
        // reaches the value, not the declaration: its parameter defaults travel with the value.
        if (const auto found = defaults_.find(graph.get()); found != defaults_.end()) {
            defaultsOfValue_[value] = found->second;
        }
        return value;
    }
    if (isDrefNode(target) &&
        std::holds_alternative<oper_group_ptr_t>(nodeGraphOf(target)->drefTarget(target))) {
        if (!given.empty()) {
            diags_->of(SemanticDiag::InvalidTypeArgument)
                .atOrigin(gct->origin())
                .commit("::<...>", "a built-in operator takes its type arguments by position");
            throw BuildAbortException();
        }
        explicitOperatorTypes_[target] = std::move(types);
        return target;
    }
    diags_->of(SemanticDiag::InvalidTypeArgument)
        .atOrigin(gct->origin())
        .commit("::<...>", "the callee does not declare type parameters");
    throw BuildAbortException();
}
} // namespace camel::compile::gir
