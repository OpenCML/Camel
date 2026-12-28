// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The templates of a generic rule, the instances made from them, and the program each instance is
 * published in (rewrite design 2 (second version) 8.5; see camel/compile/gir/rule_templates.h).
 *
 * The table lives on the context, so a rule value can keep an id instead of a pointer and an
 * instance outlives the pass that made it. The instance itself is built by the Builder that holds
 * the templates -- the one of the module that declared the rule -- because a generic function is
 * instantiated where it was declared, never in the program that matches it.
 */

#include "camel/compile/gir/rule_templates.h"
#include "camel/compile/gir/static_expand.h"

#include "builder.h"

#include "camel/compile/gir/encode.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/native.h"
#include "camel/core/type/typevar.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"
#include "camel/utils/str.h"

#include <algorithm>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::compile::gir {

using camel::core::type::Type;

namespace data   = camel::core::data;
namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

namespace {

using Table = std::vector<std::shared_ptr<GenericRuleEntry>>;

/// The context's table, made on first use.
Table &rulesOf(camel::core::context::Context &context) {
    std::shared_ptr<void> &slot = context.genericRuleTemplates();
    if (slot == nullptr) {
        slot = std::make_shared<Table>();
    }
    return *static_cast<Table *>(slot.get());
}

/// The id of the first registered rule of `name`, or 0 when the table has none. This is the walk
/// `genericRuleInstanceById` does when an ask gives no id: registration order, first match. A
/// by-name instance ask and a by-name static-binding ask read the same table and must reach the
/// same rule, so both call this.
uint64_t ruleIdOfName(camel::core::context::Context &context, std::string_view name) {
    Table &table = rulesOf(context);
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i] != nullptr && table[i]->name == name) {
            return static_cast<uint64_t>(i) + 1;
        }
    }
    return 0;
}

/// One type tuple as a reader writes it (`int`, `i32`), which is also the name an instance is
/// reported under (`add_zero<i32>`).
std::string tupleText(const std::vector<Type *> &types) {
    return strutil::join(types, ", ", [](Type *type) { return type->toString(); });
}

/// Types are interned, so the same type is the same object; `equals` is the fallback for a type a
/// program built for itself.
bool sameTuple(const std::vector<Type *> &left, const std::vector<Type *> &right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (size_t i = 0; i < left.size(); ++i) {
        if (left[i] != right[i] && !left[i]->equals(right[i])) {
            return false;
        }
    }
    return true;
}

/// The `with` values an instance was asked for, as the key they stand for: what makes two asks the
/// same instance (design principles 5.4, 5.5).
std::string withArgumentsKey(const RuleWithArguments &with) {
    std::string key;
    for (const auto &value : with) {
        key += (key.empty() ? "" : "|") + constasKeyOf(value);
    }
    return key;
}

/// The same values as the library writes them, each under the parameter it is bound to
/// (`tile = 64`), for the reports: what a reader needs to tell two instances of one rule apart.
std::string withArgumentsText(
    const RuleWithArguments &with, const std::vector<std::string> &names) {
    std::string text;
    for (size_t i = 0; i < with.size(); ++i) {
        text += (text.empty() ? "" : ", ");
        if (i < names.size()) {
            text += names[i] + " = ";
        }
        text += constasDisplayTextOf(with[i]);
    }
    return text;
}

/// Publishes one instance: its two sides and its condition are encoded into a program of the
/// context that is never released, which is the route an operator's definition graphs take
/// (`reserveProgram` then `pinRuntimeProgram`, src/kernel/runtime/definitions.cpp). A pinned
/// program and the graphs in it stay where they are, so the engine can read them for as long as the
/// context lives.
void publish(
    camel::core::context::Context &context, const compile_graph_ptr_t &lhs,
    const compile_graph_ptr_t &rhs, const compile_graph_ptr_t &when, GenericRuleInstance &instance,
    const std::string &moduleKey, Builder *owner, const camel::runtime::EnvTable *homeTable) {
    camel::runtime::Program *program = context.reserveProgram();
    GUARD(program != nullptr, "The context reserves the program an instance is published in.");
    program->setContext(context.handle());
    const camel::runtime::EnvTable *table = homeTable;
    if (owner != nullptr) {
        // A side that reaches a declaration graph of a unit the cache served reaches a
        // placeholder the hit left without a body: the load of the hit units' bodies and the
        // encode are the one call a program of its own takes (`encodeOwnProgramRoots`), so
        // nothing is encoded from a placeholder. A unit body that cannot be loaded leaves the
        // instance unpublished and `why` names the unit and the reason.
        std::vector<compile_graph_ptr_t> roots;
        if (lhs != nullptr) {
            roots.push_back(lhs);
        }
        const bool rhsIsLhs = rhs != nullptr && rhs == lhs;
        if (rhs != nullptr && !rhsIsLhs) {
            roots.push_back(rhs);
        }
        if (when != nullptr) {
            roots.push_back(when);
        }
        std::vector<camel::runtime::GCGraph *> encoded;
        std::unique_ptr<DeferredFunctionValues> deferred;
        std::vector<camel::runtime::GraphBlockDeferredFunctionValue> loaderDeferred;
        std::string why;
        const bool encodedRoots =
            table != nullptr ? owner->encodeOwnProgramRoots(*program, roots, table, encoded, why)
                             : owner->encodeOwnProgramRoots(
                                   *program,
                                   roots,
                                   table,
                                   encoded,
                                   why,
                                   nullptr,
                                   &deferred,
                                   &loaderDeferred);
        if (!encodedRoots) {
            instance.why = why;
            return;
        }
        if (deferred != nullptr) {
            // The rule was published before its program had tables: the static function values
            // wait for the tables the program takes in, then take the table of their graphs.
            instance.deferredFunctionValues = std::shared_ptr<void>(std::move(deferred));
        }
        if (!loaderDeferred.empty()) {
            // The function values of the cache bodies this program loaded wait for the same
            // tables; they are made beside the deferred static values once the tables are
            // attached (`materializeDeferredRuleInstances`).
            instance.deferredGraphFunctionValues =
                std::make_shared<std::vector<camel::runtime::GraphBlockDeferredFunctionValue>>(
                    std::move(loaderDeferred));
        }
        instance.program = program;
        std::size_t at   = 0;
        if (lhs != nullptr) {
            instance.lhs = encoded[at++];
        }
        // A rule whose right side reads matched values has a matching shell whose right side is
        // its left side as a placeholder: the engine replaces it by the bound instance's right
        // side before it applies anything, so the placeholder is never applied and is not encoded
        // a second time.
        if (rhs != nullptr) {
            if (rhsIsLhs) {
                instance.rhs        = instance.lhs;
                instance.rhsBuilder = rhs;
            } else {
                instance.rhs = encoded[at++];
                // The builder of the graph just encoded, kept on the instance: a function value
                // that names the graph is made from the builder (`StaticFunction::create`,
                // static_function.h#StaticFunction::create), and a transform that runs after this
                // point has only the instance. Nothing new is kept alive -- the graph is already
                // in the pinned program above -- only the handle is handed on.
                instance.rhsBuilder = rhs;
            }
        }
        if (when != nullptr) {
            instance.when      = encoded[at++];
            instance.whenArity = static_cast<uint32_t>(when->funcType()->normTypesCount());
        }
        // The graphs an instance is made of are the context's from here on, like the definition
        // graphs of an operator: nothing of the pass that asked for them is left in them.
        context.pinRuntimeProgram(program);
        camel::runtime::attachModuleTable(context, instance.program, moduleKey, homeTable);
        return;
    }
    // Without the builder that declared the rule there is no hit body to load here: the encode
    // is the rule instance's own, and a placeholder reaching it is the compiler's own error.
    instance.program = program;
    encodeToRuntimeProgram(lhs, *program, &context.graphIds(), nullptr, {}, table, nullptr);
    instance.lhs = program->root();
    if (rhs != nullptr && rhs == lhs) {
        instance.rhs        = instance.lhs;
        instance.rhsBuilder = rhs;
    } else if (rhs != nullptr) {
        encodeToRuntimeProgram(rhs, *program, &context.graphIds(), nullptr, {}, table, nullptr);
        instance.rhs        = program->root();
        instance.rhsBuilder = rhs;
    }
    if (when != nullptr) {
        encodeToRuntimeProgram(when, *program, &context.graphIds(), nullptr, {}, table, nullptr);
        instance.when      = program->root();
        instance.whenArity = static_cast<uint32_t>(when->funcType()->normTypesCount());
    }
    context.pinRuntimeProgram(program);
    camel::runtime::attachModuleTable(context, instance.program, moduleKey, homeTable);
}

} // namespace

std::vector<std::shared_ptr<GenericRuleEntry>> &
genericRuleTable(camel::core::context::Context &context) {
    return rulesOf(context);
}

GenericRuleEntry *genericRuleEntry(camel::core::context::Context &context, uint64_t ruleId) {
    Table &table = rulesOf(context);
    if (ruleId < 1 || ruleId > table.size()) {
        return nullptr;
    }
    return table[static_cast<size_t>(ruleId) - 1].get();
}

uint64_t registerGenericRule(
    camel::core::context::Context &context, void *owner, std::string name,
    std::vector<std::string> typeParams, std::vector<std::string> withParams,
    const std::shared_ptr<void> &lhs, const std::shared_ptr<void> &rhs,
    const std::shared_ptr<void> &when, bool lhsTemplate, bool rhsTemplate, bool whenTemplate,
    std::string moduleKey, const GenericRuleHead *head) {
    Table &table        = rulesOf(context);
    auto entry          = std::make_shared<GenericRuleEntry>();
    entry->name         = std::move(name);
    entry->moduleKey    = std::move(moduleKey);
    entry->typeParams   = std::move(typeParams);
    entry->withParams   = std::move(withParams);
    entry->owner        = owner;
    entry->lhs          = lhs;
    entry->rhs          = rhs;
    entry->when         = when;
    entry->lhsTemplate  = lhsTemplate;
    entry->rhsTemplate  = rhsTemplate;
    entry->whenTemplate = whenTemplate;
    entry->genericSides = lhsTemplate && rhsTemplate && whenTemplate;
    if (head != nullptr) {
        entry->head      = *head;
        entry->headKnown = true;
    }
    // The right side's `constas` parameters beyond the rule's `with` parameters are the matched
    // `const` parameters the right side reads at build time: the names a rule application binds
    // (`ruleStaticBindings`, `genericRuleInstanceBound`).
    if (rhsTemplate && rhs != nullptr) {
        const auto tmpl = std::static_pointer_cast<GenericTemplate>(rhs);
        if (tmpl != nullptr && tmpl->funcType != nullptr) {
            const size_t withCount = tmpl->funcType->withTypesCount();
            for (size_t i = 0; i < tmpl->funcType->normTypesCount(); ++i) {
                if (!tmpl->funcType->normIsConstasAt(i)) {
                    continue;
                }
                std::string boundName(tmpl->funcType->argNameAt(withCount + i));
                if (std::find(entry->withParams.begin(), entry->withParams.end(), boundName) !=
                    entry->withParams.end()) {
                    continue;
                }
                entry->boundParams.push_back(std::move(boundName));
            }
        }
    }
    table.push_back(std::move(entry));
    // Ids start at 1: a rule value that keeps 0 is an ordinary rule, whose two sides are its own
    // functions, and every path that reads a rule value goes on reading it the way it did.
    return table.size();
}

uint64_t registerMonomorphicRule(
    camel::core::context::Context &context, void *owner, std::string name,
    const std::shared_ptr<void> &lhs, const std::shared_ptr<void> &rhs,
    const std::shared_ptr<void> &when, std::string moduleKey, const GenericRuleHead *head) {
    Table &table           = rulesOf(context);
    auto entry             = std::make_shared<GenericRuleEntry>();
    entry->name            = std::move(name);
    entry->moduleKey       = std::move(moduleKey);
    entry->owner           = owner;
    entry->lhs             = lhs;
    entry->rhs             = rhs;
    entry->when            = when;
    entry->genericSides    = false;
    entry->lhsTemplate     = false;
    entry->rhsTemplate     = false;
    entry->whenTemplate    = false;
    if (head != nullptr) {
        entry->head      = *head;
        entry->headKnown = true;
    }
    // The one instance, made here and not on the first ask: the graphs are the declaration's own
    // functions, so there is no tuple to wait for, and an entry with `typeParams` empty and exactly
    // one instance is what `genericRuleInstance` answers without instantiating anything.
    GenericRuleInstance instance;
    instance.typeText = tupleText({});
    publish(
        context,
        std::static_pointer_cast<DraftGraphBuilder>(lhs),
        std::static_pointer_cast<DraftGraphBuilder>(rhs),
        std::static_pointer_cast<DraftGraphBuilder>(when),
        instance,
        entry->moduleKey,
        static_cast<Builder *>(owner),
        entry->homeTable);
    instance.made = instance.lhs != nullptr && instance.rhs != nullptr;
    if (!instance.made && instance.why.empty()) {
        instance.why = "its graphs could not be published in the program it runs in";
    }
    entry->instances.push_back(std::move(instance));
    table.push_back(std::move(entry));
    return table.size();
}

RuleConditionAt ruleConditionAt(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, std::string &why) {
    GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    if (entry == nullptr) {
        why = "the rule is not registered in this context";
        return RuleConditionAt::Unknown;
    }
    auto *owner = static_cast<Builder *>(entry->owner);
    if (owner == nullptr) {
        why = "the builder that declared it is gone";
        return RuleConditionAt::Unknown;
    }
    // A pass may ask this from a worker of the scheduler, where no Builder guard is stack-active:
    // the registry the owner's handles name is the context's, and this thread reads it only here.
    DraftOwnersScope ownersScope(ensureDraftOwners(context));
    return owner->ruleConditionVerdict(*entry, types, why);
}

std::vector<Type *> ruleInstanceTypes(camel::core::context::Context &context) {
    // The types are the ones the rules of this context declare: another context's rules name its
    // own nominal types, which no instance of a rule of this one is made at.
    return camel::core::OperatorTable::instance().allRegisteredTypes(context);
}

namespace {

/// The compiled signature of one of a rule's sides, or null when the rule has no such side. A
/// generic rule's side is a template (its signature still holds the declaration's type variables);
/// an ordinary rule's side is the graph the declaration already is.
const camel::core::type::FunctionType *signatureOf(
    const std::shared_ptr<void> &side, bool genericSides) {
    if (side == nullptr) {
        return nullptr;
    }
    if (genericSides) {
        const auto tmpl = std::static_pointer_cast<GenericTemplate>(side);
        return tmpl != nullptr ? tmpl->funcType : nullptr;
    }
    const auto graph = std::static_pointer_cast<DraftGraphBuilder>(side);
    return graph != nullptr ? graph->funcType() : nullptr;
}

} // namespace

/// The parameter list and the condition of one registered rule, read off the signatures its sides
/// were built with.
static bool ruleTypesOf(
    const GenericRuleEntry &entry, std::vector<const camel::core::type::Type *> &parameterTypes,
    const camel::core::type::FunctionType *&condition) {
    const camel::core::type::FunctionType *left = signatureOf(entry.lhs, entry.lhsTemplate);
    if (left == nullptr) {
        // The left side is the one that has them: a rule whose left side is not a signature has no
        // parameter list, and "no list" is not "no parameters".
        return false;
    }
    parameterTypes.clear();
    parameterTypes.reserve(left->normTypesCount());
    for (size_t i = 0; i < left->normTypesCount(); ++i) {
        parameterTypes.push_back(left->normTypeAt(i));
    }
    condition = signatureOf(entry.when, entry.whenTemplate);
    return true;
}

bool compiledRuleTypes(
    camel::core::context::Context &context, std::string_view rule,
    std::vector<const camel::core::type::Type *> &parameterTypes,
    const camel::core::type::FunctionType *&condition) {
    Table &table             = rulesOf(context);
    GenericRuleEntry *found  = nullptr;
    for (const auto &entry : table) {
        if (entry != nullptr && entry->name == rule) {
            found = entry.get(); // the last one: the module under build registered last
        }
    }
    if (found == nullptr) {
        return false;
    }
    return ruleTypesOf(*found, parameterTypes, condition);
}

bool ruleParameterTypes(
    camel::core::context::Context &context, uint64_t ruleId,
    std::vector<const camel::core::type::Type *> &parameterTypes,
    const camel::core::type::FunctionType *&condition) {
    GenericRuleEntry *found = genericRuleEntry(context, ruleId);
    if (found == nullptr) {
        return false;
    }
    return ruleTypesOf(*found, parameterTypes, condition);
}

bool ruleLhsSignature(
    camel::core::context::Context &context, uint64_t ruleId,
    const camel::core::type::FunctionType *&lhs,
    const camel::core::type::FunctionType *&condition) {
    GenericRuleEntry *found = genericRuleEntry(context, ruleId);
    if (found == nullptr) {
        return false;
    }
    lhs = signatureOf(found->lhs, found->lhsTemplate);
    if (lhs == nullptr) {
        return false;
    }
    condition = signatureOf(found->when, found->whenTemplate);
    return true;
}

GenericRuleEntry *genericRuleEntryOfDeclared(
    camel::core::context::Context &context, std::string_view moduleKey, std::string_view name) {
    for (const auto &entry : rulesOf(context)) {
        if (entry != nullptr && entry->name == name && entry->moduleKey == moduleKey) {
            return entry.get();
        }
    }
    return nullptr;
}

uint64_t declaredRuleId(
    camel::core::context::Context &context, std::string_view moduleKey, std::string_view name) {
    const Table &table = rulesOf(context);
    for (size_t i = 0; i < table.size(); ++i) {
        const auto &entry = table[i];
        if (entry != nullptr && entry->name == name && entry->moduleKey == moduleKey) {
            return i + 1;
        }
    }
    return 0;
}

bool ruleHead(camel::core::context::Context &context, uint64_t ruleId, GenericRuleHead &head) {
    GenericRuleEntry *found = genericRuleEntry(context, ruleId);
    if (found == nullptr || !found->headKnown) {
        return false;
    }
    head = found->head;
    return true;
}

namespace {

using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

/// A type an instance can be made at: a node's type is built from concrete ones. A variable a node
/// still carries says nothing about a tuple, so it is not a candidate.
bool concreteType(const Type *type) {
    return type != nullptr && type->code() != TypeCode::TypeVar &&
           type->code() != TypeCode::TypeFunc && type->code() != TypeCode::EnumHole;
}

/// Adds `type` and the types its parts are built from to `out`: the element of an array, the
/// fields of a tuple or tagged form, and the parameters and result of a function. A type parameter
/// that names a rule's function-typed parameter is bound by that parameter's signature; one that
/// only names a part of a node's type is found by walking that type.
void collectNodeTypes(
    Type *type, std::vector<Type *> &out, std::unordered_set<const Type *> &seen, int depth) {
    if (!concreteType(type) || depth < 0 || !seen.insert(type).second) {
        return;
    }
    out.push_back(type);
    if (const auto *array = camel::core::type::asArrayType(type)) {
        collectNodeTypes(array->elemType(), out, seen, depth - 1);
    } else if (const auto *function = camel::core::type::asFunctionType(type)) {
        for (Type *part : function->withTypesSpan()) {
            collectNodeTypes(part, out, seen, depth - 1);
        }
        for (Type *part : function->normTypesSpan()) {
            collectNodeTypes(part, out, seen, depth - 1);
        }
        if (function->hasExitType()) {
            collectNodeTypes(function->exitType(), out, seen, depth - 1);
        }
    } else if (type->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(type);
        if (tuple->isTagged()) {
            collectNodeTypes(tuple->payloadType(), out, seen, depth - 1);
        } else {
            for (size_t i = 0; i < tuple->size(); ++i) {
                collectNodeTypes(tuple->typeAt(i), out, seen, depth - 1);
            }
        }
    }
}

/// The function type of the rule parameter the head calls, when the head is written as a call and
/// names a function-typed parameter (`op(...)` for a fold, `h(...)` for an unfold). A parameter
/// list without names cannot answer which parameter the head is, so it is not assumed.
const FunctionType *calledParameterOf(const FunctionType &lhs, const GenericRuleHead &head) {
    if (head.operatorHead || head.head.empty() || !lhs.hasArgNames() ||
        lhs.argNamesCount() < lhs.withTypesCount() + lhs.normTypesCount()) {
        return nullptr;
    }
    const size_t withCount = lhs.withTypesCount();
    for (size_t i = 0; i < lhs.normTypesCount(); ++i) {
        if (lhs.argNameAt(withCount + i) == head.head) {
            return camel::core::type::asFunctionType(lhs.normTypeAt(i));
        }
    }
    return nullptr;
}

bool sameType(Type *left, Type *right) {
    return left == right || (left != nullptr && right != nullptr && left->equals(right));
}

void addCandidate(std::vector<Type *> &out, Type *type) {
    for (Type *known : out) {
        if (sameType(known, type)) {
            return;
        }
    }
    out.push_back(type);
}

/// The node's type tuple candidates: the declared type parameters in their declaration order, with
/// bound ones fixed and the rest chosen from the types the node itself has. The condition is asked
/// at the compile-time level, so a tuple the law is not written for is not offered.
std::vector<std::vector<Type *>> nodeTypeTuples(
    camel::core::context::Context &context, uint64_t ruleId, const GenericRuleEntry &entry,
    const GenericRuleHead &head, const FunctionType &lhs, const RuleNodeTypes &node,
    std::string &unsupported) {
    static const char *const kNoParameterNames =
        "the left side records no parameter names; a head that calls a function parameter cannot "
        "be read";

    camel::core::type::type_bindings_t bindings;
    if (node.result != nullptr) {
        if (const Type *result = lhs.exitType(); result != nullptr) {
            camel::core::type::type_bindings_t trial = bindings;
            if (camel::core::type::unifyTypeVars(const_cast<Type *>(result), node.result, trial)) {
                bindings = std::move(trial);
            }
        }
    }

    if (!head.operatorHead && !head.head.empty() && lhs.normTypesCount() != 0 &&
        !lhs.hasArgNames()) {
        unsupported = "rule `" + entry.name + "` (head `" + head.head + "`, arity " +
                      std::to_string(head.arity) + "): " + kNoParameterNames;
        return {};
    }

    if (const FunctionType *called = calledParameterOf(lhs, head); called != nullptr) {
        if (node.operands.size() != called->normTypesCount()) {
            return {};
        }
        camel::core::type::type_bindings_t trial = bindings;
        for (size_t i = 0; i < node.operands.size(); ++i) {
            if (node.operands[i] == nullptr ||
                !camel::core::type::unifyTypeVars(called->normTypeAt(i), node.operands[i], trial)) {
                return {};
            }
        }
        if (called->hasExitType()) {
            if (node.result == nullptr ||
                !camel::core::type::unifyTypeVars(called->exitType(), node.result, trial)) {
                return {};
            }
        }
        bindings = std::move(trial);
    }

    std::vector<std::vector<Type *>> choices;
    choices.reserve(entry.typeParams.size());
    for (const std::string &param : entry.typeParams) {
        Type *bound = camel::core::type::findTypeBinding(bindings, param);
        if (concreteType(bound)) {
            choices.push_back({bound});
            continue;
        }
        std::vector<Type *> candidates;
        std::unordered_set<const Type *> seen;
        if (node.result != nullptr) {
            collectNodeTypes(node.result, candidates, seen, 4);
        }
        for (Type *operand : node.operands) {
            collectNodeTypes(operand, candidates, seen, 4);
        }
        collectNodeTypes(node.callee, candidates, seen, 4);
        if (candidates.empty()) {
            return {};
        }
        choices.push_back(std::move(candidates));
    }

    std::vector<std::vector<Type *>> tuples;
    std::vector<Type *> tuple(entry.typeParams.size(), nullptr);
    const auto visit = [&](auto &self, size_t index) -> void {
        if (index == entry.typeParams.size()) {
            std::string why;
            if (ruleConditionAt(context, ruleId, tuple, why) == RuleConditionAt::Fails) {
                return;
            }
            for (const auto &known : tuples) {
                if (sameTuple(known, tuple)) {
                    return;
                }
            }
            tuples.push_back(tuple);
            return;
        }
        for (Type *candidate : choices[index]) {
            tuple[index] = candidate;
            self(self, index + 1);
        }
    };
    visit(visit, 0);
    return tuples;
}

} // namespace

bool ruleNodeTypeTuples(
    camel::core::context::Context &context, uint64_t ruleId, const RuleNodeTypes &node,
    std::vector<std::vector<camel::core::type::Type *>> &tuples, std::string &unsupported) {
    GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    if (entry == nullptr) {
        unsupported = "the rule registered under its id is gone";
        return false;
    }
    if (!entry->headKnown) {
        unsupported = "rule `" + entry->name + "` has no recorded head";
        return false;
    }
    const FunctionType *lhs       = nullptr;
    const FunctionType *condition = nullptr;
    if (!ruleLhsSignature(context, ruleId, lhs, condition)) {
        unsupported = "left side of rule `" + entry->name + "` has no signature";
        return false;
    }
    GenericRuleHead head;
    if (!ruleHead(context, ruleId, head)) {
        unsupported = "rule `" + entry->name + "` has no recorded head";
        return false;
    }
    if (head.head.empty()) {
        unsupported = "rule `" + entry->name + "` has no root head";
        return false;
    }
    if (head.operatorHead && head.operatorUris.empty()) {
        unsupported =
            "operator head `" + head.head + "` of rule `" + entry->name + "` names no operator";
        return false;
    }
    tuples = nodeTypeTuples(context, ruleId, *entry, head, *lhs, node, unsupported);
    return unsupported.empty();
}

namespace {

/// The value a `const` binding gives `name`, or null when the application gave none.
data_ptr_t bindingValueOf(const StaticBindings &bindings, const std::string &name) {
    for (const StaticBinding &binding : bindings) {
        if (binding.name == name) {
            return binding.value;
        }
    }
    return nullptr;
}

/// The bound values in the order the declaration writes the rule's `const` parameters, as the key
/// they stand for: what makes two bound instances the same.
std::string boundArgumentsKey(const GenericRuleEntry &entry, const StaticBindings &bindings) {
    std::string key;
    for (const std::string &name : entry.boundParams) {
        key += (key.empty() ? "" : "|") + constasKeyOf(bindingValueOf(bindings, name));
    }
    return key;
}

/// The same values as the library writes them (`k = 3`), for the reports: what a reader needs to
/// tell two instances of one rule apart.
std::string boundArgumentsText(const GenericRuleEntry &entry, const StaticBindings &bindings) {
    std::string text;
    for (const std::string &name : entry.boundParams) {
        text += (text.empty() ? "" : ", ") + name + " = " +
                constasDisplayTextOf(bindingValueOf(bindings, name));
    }
    return text;
}

/// The instance of `entry` at the tuple, the `with` values and the bound values. `bound` says
/// whether the ask names the matched values: an ask that names none never answers an instance
/// made with some, and the other way round. An instance that a bound rule is asked for without
/// the values its right side reads is kept as a failed attempt whose `why` names the first missing
/// binding.
size_t instanceAt(
    camel::core::context::Context &context, uint64_t ruleId, GenericRuleEntry &entry,
    const std::vector<Type *> &types, const RuleWithArguments &with, const StaticBindings &bindings,
    bool bound) {
    // A transform running on a scheduler worker can demand a rule instance without a Builder guard
    // being stack-active on that thread: the owner builder's handles name the context's registry.
    DraftOwnersScope ownersScope(ensureDraftOwners(context));
    const std::string withKey   = withArgumentsKey(with);
    const std::string withText = withArgumentsText(with, entry.withParams);
    const std::string boundKey  = bound ? boundArgumentsKey(entry, bindings) : std::string();
    const std::string boundText = bound ? boundArgumentsText(entry, bindings) : std::string();
    for (size_t i = 0; i < entry.instances.size(); ++i) {
        const GenericRuleInstance &known = entry.instances[i];
        if (sameTuple(known.types, types) && known.withKey == withKey &&
            known.boundKey == boundKey && known.boundText == boundText) {
            // One instance per type tuple, set of `with` values and set of bound values: the second
            // ask for a combination is the first instance, and the combination is remembered even
            // when it did not come about, so it is tried once.
            camel::runtime::attachModuleTable(
                context,
                entry.instances[i].program,
                entry.moduleKey,
                entry.homeTable);
            return i;
        }
    }
    GenericRuleInstance instance;
    instance.types     = types;
    instance.typeText  = tupleText(types);
    instance.withKey   = withKey;
    instance.withText  = withText;
    instance.boundKey  = boundKey;
    instance.boundText = boundText;
    auto *owner        = static_cast<Builder *>(entry.owner);
    compile_graph_ptr_t lhs, rhs, when;
    // The condition is asked *before* the instance is made, and its answer is what decides whether
    // the tuple is an instance at all. A law that says `is_same::<T, int>()` is a law about `int`;
    // building it for `float` and calling the result an instance would make the condition a lie,
    // and a lie is worse than a refusal -- it answers with a rule nobody wrote for that type.
    //
    // Only `Fails` takes the tuple away: `ValueDependent` (its type-level part holds and the rest
    // reads values) and `Unknown` (the condition cannot be asked) keep it, because a condition the
    // compiler cannot answer must not cost an instance (the rule on
    // `generic-rule-instantiation-set-and-predicate`).
    //
    // A rule whose condition is an ordinary side (the mixed form) has no type-level condition to
    // ask here: the engine reads its condition per match, as it does for an ordinary rule's.
    std::string conditionWhy;
    const bool conditionFails =
        owner != nullptr && entry.when != nullptr && entry.whenTemplate &&
        ruleConditionAt(context, ruleId, types, conditionWhy) == RuleConditionAt::Fails;
    // A rule whose right side reads matched values is asked first without them (the shell the
    // engine matches with, `genericRuleInstance`): its right side is then the left side as a
    // placeholder. Every other rule -- an ordinary law and a generic law -- is the rule itself on
    // its first ask, and its right side is the real one.
    const bool baseOnly = !bound && !entry.boundParams.empty();
    if (owner == nullptr) {
        instance.why = "the builder that declared it is gone";
    } else if (!owner->instantiateRuleTemplates(
                   entry,
                   types,
                   with,
                   bindings,
                   baseOnly,
                   lhs,
                   rhs,
                   when,
                   instance.why)) {
        // The attempt is remembered as one that did not come about, and nothing of what the
        // compiler said about it is reported (the rule on
        // generic-rule-instantiation-set-and-predicate).
    } else if (conditionFails) {
        // The body compiles here, and the condition does not hold: the tuple is not an instance.
        // Nothing is published -- the condition was asked before the instance was made, which is
        // what keeps a law about `int` from answering for `float` -- and `why` says which. The
        // verdict is written here rather than before the body builds: a body that does not build
        // for these types has its own reason, and that reason is the one the attempt is kept by.
        instance.why = std::format("its condition does not hold at {}", tupleText(types));
    } else {
        publish(context, lhs, rhs, when, instance, entry.moduleKey, owner, entry.homeTable);
        instance.made = instance.lhs != nullptr && instance.rhs != nullptr;
        if (!instance.made && instance.why.empty()) {
            instance.why = "its graphs could not be published in the program it runs in";
        }
    }
    entry.instances.push_back(std::move(instance));
    return entry.instances.size() - 1;
}

const GenericRuleInstance *genericRuleInstanceById(
    camel::core::context::Context &context, std::string_view name, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings, bool bound, std::string &why) {
    if (ruleId == 0) {
        // Resolve the name when the caller did not give an id: the last rule of the name is the
        // one the module under build registered last.
        for (size_t i = 0; i < rulesOf(context).size(); ++i) {
            if (rulesOf(context)[i] != nullptr && rulesOf(context)[i]->name == name) {
                ruleId = static_cast<uint64_t>(i) + 1;
                break;
            }
        }
    }
    if (ruleId == 0) {
        why = "the context has no rule of that name";
        return nullptr;
    }
    const size_t at = bound ? genericRuleInstanceBound(context, ruleId, types, with, bindings)
                            : genericRuleInstance(context, ruleId, types, with);
    GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    if (entry == nullptr || at >= entry->instances.size()) {
        why = "the rule's instance could not be read back";
        return nullptr;
    }
    const GenericRuleInstance &instance = entry->instances[at];
    if (!instance.made || instance.rhs == nullptr) {
        why = instance.why.empty() ? "the rule has no instance at these types" : instance.why;
        return nullptr;
    }
    return &instance;
}

} // namespace

void materializeDeferredRuleInstances(
    camel::core::context::Context &context, GenericRuleEntry &entry) {
    for (GenericRuleInstance &instance : entry.instances) {
        if ((instance.deferredFunctionValues == nullptr &&
             instance.deferredGraphFunctionValues == nullptr) ||
            instance.program == nullptr) {
            continue;
        }
        // The instance was encoded before its program had tables and was not published. Give it
        // its own table set from the rule's module table, then make the deferred values with the
        // table of each graph; the attach publishes the program once its root is readable.
        camel::runtime::attachModuleTable(
            context,
            instance.program,
            entry.moduleKey,
            entry.homeTable);
        if (instance.deferredFunctionValues != nullptr) {
            auto *deferred =
                static_cast<DeferredFunctionValues *>(instance.deferredFunctionValues.get());
            materializeDeferredFunctionValues(*instance.program, *deferred);
            instance.deferredFunctionValues.reset();
        }
        if (instance.deferredGraphFunctionValues != nullptr) {
            auto *values =
                static_cast<std::vector<camel::runtime::GraphBlockDeferredFunctionValue> *>(
                    instance.deferredGraphFunctionValues.get());
            const std::string detail =
                camel::runtime::fillGraphBlockFunctionValues(*instance.program, *values);
            GUARD(
                detail.empty(),
                "the function values of the rule instance's loaded bodies cannot be made: " +
                    detail);
            instance.deferredGraphFunctionValues.reset();
        }
    }
}

size_t genericRuleInstance(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with) {
    Table &table = rulesOf(context);
    GUARD(
        ruleId >= 1 && ruleId <= table.size(),
        "The id of a generic rule names a rule the context has registered.");
    GenericRuleEntry &entry = *table[static_cast<size_t>(ruleId) - 1];
    if (entry.typeParams.empty() && entry.instances.size() == 1 && entry.boundParams.empty()) {
        // A rule whose head declares no type parameters is one law, and the instance made when it
        // was registered is that law: there is no tuple to instantiate and no `with` value to bind,
        // so every ask answers the same instance. (`registerMonomorphicRule`; the entry has exactly
        // one instance from the moment it exists.)
        if (!entry.instances.empty()) {
            camel::runtime::attachModuleTable(
                context,
                entry.instances[0].program,
                entry.moduleKey,
                entry.homeTable);
        }
        return 0;
    }
    return instanceAt(context, ruleId, entry, types, with, {}, false);
}

size_t genericRuleInstanceBound(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings) {
    Table &table = rulesOf(context);
    GUARD(
        ruleId >= 1 && ruleId <= table.size(),
        "The id of a generic rule names a rule the context has registered.");
    GenericRuleEntry &entry = *table[static_cast<size_t>(ruleId) - 1];
    if (entry.boundParams.empty()) {
        // A rule whose right side reads no matched value at build time: the bindings say nothing
        // about it, and the ordinary instance (the one instance of a monomorphic rule) is the ask.
        return genericRuleInstance(context, ruleId, types, with);
    }
    return instanceAt(context, ruleId, entry, types, with, bindings, true);
}

const GenericRuleInstance *genericRuleInstanceByName(
    camel::core::context::Context &context, std::string_view name,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    std::string &why) {
    return genericRuleInstanceById(context, name, 0, types, with, {}, false, why);
}

const GenericRuleInstance *genericRuleInstanceBoundByName(
    camel::core::context::Context &context, std::string_view name,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindings &bindings, std::string &why) {
    return genericRuleInstanceById(context, name, 0, types, with, bindings, true, why);
}

std::vector<std::string> ruleStaticBindings(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &) {
    const GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    return entry != nullptr ? entry->boundParams : std::vector<std::string>{};
}

std::vector<std::string>
ruleStaticBindings(camel::core::context::Context &context, std::string_view name) {
    const uint64_t ruleId = ruleIdOfName(context, name);
    if (ruleId == 0) {
        return {};
    }
    const GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    return entry != nullptr ? entry->boundParams : std::vector<std::string>{};
}

data::data_ptr_t dataOfConstantSlot(slot_t slot, type::Type *valueType) {
    if (valueType == nullptr) {
        return nullptr;
    }
    switch (valueType->code()) {
    case type::TypeCode::Int8:
        return std::make_shared<data::PrimaryData<int8_t>>(
            camel::core::rtdata::fromSlot<int8_t>(slot));
    case type::TypeCode::Int16:
        return std::make_shared<data::PrimaryData<int16_t>>(
            camel::core::rtdata::fromSlot<int16_t>(slot));
    case type::TypeCode::Int32:
        return std::make_shared<data::PrimaryData<int32_t>>(
            camel::core::rtdata::fromSlot<int32_t>(slot));
    case type::TypeCode::Int64:
        return std::make_shared<data::PrimaryData<int64_t>>(
            camel::core::rtdata::fromSlot<int64_t>(slot));
    case type::TypeCode::UInt8:
        return std::make_shared<data::PrimaryData<uint8_t>>(
            camel::core::rtdata::fromSlot<uint8_t>(slot));
    case type::TypeCode::UInt16:
        return std::make_shared<data::PrimaryData<uint16_t>>(
            camel::core::rtdata::fromSlot<uint16_t>(slot));
    case type::TypeCode::UInt32:
        return std::make_shared<data::PrimaryData<uint32_t>>(
            camel::core::rtdata::fromSlot<uint32_t>(slot));
    case type::TypeCode::UInt64:
        return std::make_shared<data::PrimaryData<uint64_t>>(
            camel::core::rtdata::fromSlot<uint64_t>(slot));
    case type::TypeCode::Float32:
        return std::make_shared<data::PrimaryData<float>>(
            camel::core::rtdata::fromSlot<float>(slot));
    case type::TypeCode::Float64:
        return std::make_shared<data::PrimaryData<double>>(
            camel::core::rtdata::fromSlot<double>(slot));
    case type::TypeCode::Bool:
        return std::make_shared<data::PrimaryData<bool>>(
            static_cast<bool>(camel::core::rtdata::fromSlot<rtdata::Bool>(slot)));
    case type::TypeCode::String: {
        auto *text = camel::core::rtdata::fromSlot<::String *>(slot);
        return text != nullptr ? std::make_shared<data::StringData>(std::string(text->view()))
                               : nullptr;
    }
    case type::TypeCode::Float16:
    case type::TypeCode::BFloat16:
        return std::make_shared<data::HalfData>(
            static_cast<uint16_t>(camel::core::rtdata::fromSlot<rtdata::Int64>(slot)),
            valueType);
    case type::TypeCode::Array: {
        auto *array     = camel::core::rtdata::fromSlot<::Array *>(slot);
        auto *arrayType = static_cast<type::ArrayType *>(valueType);
        if (array == nullptr || arrayType == nullptr || array->rank() == 0) {
            return nullptr;
        }
        Type *elemType = arrayType->elemType();
        if (elemType == nullptr) {
            return nullptr;
        }
        if (elemType->code() == type::TypeCode::Tuple ||
            elemType->code() == type::TypeCode::Struct) {
            return nullptr;
        }
        if (elemType->code() == type::TypeCode::Array) {
            const auto *nested = static_cast<const type::ArrayType *>(elemType);
            if (nested == nullptr || nested->anyRank()) {
                return nullptr;
            }
        }
        data::ArrayDataFactory factory;
        factory.setElemType(elemType);
        const std::span<const int64_t> shape = array->shapeSpan();
        if (!shape.empty()) {
            factory.setExtents(shape);
        }
        for (uint64_t i = 0; i < array->numel(); ++i) {
            data::data_ptr_t element = dataOfConstantSlot(array->getSlot(i), elemType);
            if (element == nullptr) {
                return nullptr;
            }
            factory.add(element);
        }
        return factory.build();
    }
    case type::TypeCode::Tuple: {
        auto *tuple     = camel::core::rtdata::fromSlot<::Tuple *>(slot);
        auto *tupleType = static_cast<type::TupleType *>(valueType);
        if (tuple == nullptr || tuple->size() != tupleType->size()) {
            return nullptr;
        }
        std::vector<data::data_ptr_t> elements;
        elements.reserve(tuple->size());
        for (size_t i = 0; i < tuple->size(); ++i) {
            data::data_ptr_t element = dataOfConstantSlot(tuple->slotAt(i), tupleType->typeAt(i));
            if (element == nullptr) {
                return nullptr;
            }
            elements.push_back(std::move(element));
        }
        return data::TupleData::create(valueType, std::move(elements));
    }
    case type::TypeCode::Struct: {
        // An operator kernel can answer a record (`range(a, b, step)` is the Range record): the
        // same fields the builder's own fold reads become a constant record, so a map over a
        // range inside a folded function body can see it.
        auto *record     = camel::core::rtdata::fromSlot<::Struct *>(slot);
        auto *structType = static_cast<type::StructType *>(valueType);
        if (record == nullptr || structType == nullptr) {
            return nullptr;
        }
        data::StructDataFactory factory;
        for (size_t i = 0; i < structType->size(); ++i) {
            data::data_ptr_t field =
                dataOfConstantSlot(record->get<slot_t>(i), structType->typeAt(i));
            if (field == nullptr) {
                return nullptr;
            }
            factory.add(std::string(structType->fieldName(i)), std::move(field));
        }
        return factory.buildAs(structType);
    }
    default:
        return nullptr;
    }
}

data::data_ptr_t dataOfMatchedConstant(const std::pair<slot_t, type::Type *> &constant) {
    return dataOfConstantSlot(constant.first, constant.second);
}

namespace {

/// What the shared bound-instance assembly found: the instance, why it was not made, and where it
/// stands in its entry. `lookup` keeps "the application has no constant" apart from "the build
/// could not read or make the value".
struct BoundInstanceAssembly {
    const GenericRuleInstance *instance = nullptr;
    StaticBindingLookup lookup          = StaticBindingLookup::Failed;
    std::string why;
    size_t index             = 0;
    bool instanceUnavailable = false;
};

/// Reads one `const` rule parameter per site, converts its slot to the datum a bound instance is
/// keyed by, and makes (or refuses) the instance. Every bound-instance ask goes through here: the
/// runtime rewrite engine and the static transform pass answer only the provider's sites.
BoundInstanceAssembly assembleBoundInstance(
    camel::core::context::Context &context, uint64_t ruleId, GenericRuleEntry &entry,
    const std::vector<Type *> &types, const RuleWithArguments &with,
    const StaticBindingProvider &provider) {
    BoundInstanceAssembly assembly;
    const auto *left = signatureOf(entry.lhs, entry.lhsTemplate);
    if (left == nullptr) {
        assembly.why = "the rule's left side has no parameter list";
        return assembly;
    }
    const size_t withCount = left->withTypesCount();
    const size_t normCount = left->normTypesCount();
    StaticBindings bindings;
    bindings.reserve(entry.boundParams.size());
    for (const std::string &name : entry.boundParams) {
        size_t at = normCount;
        for (size_t i = 0; i < normCount; ++i) {
            if (left->argNameAt(withCount + i) == std::string_view(name)) {
                at = i;
                break;
            }
        }
        if (at == normCount) {
            assembly.why = std::format(
                "the rule's right side reads the matched value '{}' at build time, and the rule "
                "has no parameter of that name",
                name);
            return assembly;
        }
        if (!provider) {
            assembly.why = "the build has no provider for the rule's matched constants";
            return assembly;
        }
        StaticBindingSite site;
        site.name                        = name;
        site.position                    = static_cast<uint32_t>(at);
        site.declared                    = left->normTypeAt(at);
        StaticBindingAnswer answer;
        try {
            answer = provider(site);
        } catch (const camel::core::error::Diagnostic &diagnostic) {
            assembly.why = std::format(
                "the build could not read the matched value '{}' as a compile-time constant: {}",
                name,
                diagnostic.message);
            return assembly;
        } catch (const std::exception &error) {
            assembly.why = std::format(
                "the build could not read the matched value '{}' as a compile-time constant: {}",
                name,
                error.what());
            return assembly;
        } catch (...) {
            assembly.why = std::format(
                "the build could not read the matched value '{}' as a compile-time constant",
                name);
            return assembly;
        }
        if (answer.lookup == StaticBindingLookup::NotConstant) {
            assembly.lookup = StaticBindingLookup::NotConstant;
            assembly.why    = std::format(
                "the matched value of '{}' is not a constant when the rule is applied; its right "
                "side needs it to unroll a static step",
                site.name);
            return assembly;
        }
        if (answer.lookup != StaticBindingLookup::Found) {
            assembly.lookup = StaticBindingLookup::Failed;
            assembly.why    = !answer.why.empty()
                                  ? answer.why
                                  : std::format(
                                        "the build could not read the matched value '{}' as a "
                                        "compile-time constant",
                                        site.name);
            return assembly;
        }
        data::data_ptr_t value;
        try {
            value = dataOfMatchedConstant({answer.slot, answer.type});
        } catch (const camel::core::error::Diagnostic &diagnostic) {
            assembly.lookup = StaticBindingLookup::Failed;
            assembly.why    = std::format(
                "the matched value of '{}' cannot be read as a compile-time constant for its right "
                "side: {}",
                site.name,
                diagnostic.message);
            return assembly;
        } catch (const std::exception &error) {
            assembly.lookup = StaticBindingLookup::Failed;
            assembly.why    = std::format(
                "the matched value of '{}' cannot be read as a compile-time constant for its right "
                "side: {}",
                site.name,
                error.what());
            return assembly;
        } catch (...) {
            assembly.lookup = StaticBindingLookup::Failed;
            assembly.why    = std::format(
                "the matched value of '{}' cannot be read as a compile-time constant for its right "
                "side",
                site.name);
            return assembly;
        }
        if (value == nullptr) {
            assembly.lookup = StaticBindingLookup::Failed;
            assembly.why    = std::format(
                "the matched value of '{}' cannot be used as a compile-time constant by its right "
                "side (type '{}')",
                site.name,
                answer.type != nullptr ? answer.type->toString() : std::string("unknown"));
            return assembly;
        }
        Type *declared = answer.declared != nullptr
                             ? answer.declared
                             : (site.declared != nullptr ? site.declared : answer.type);
        bindings.push_back({site.name, std::move(value), declared});
    }
    const size_t index        = genericRuleInstanceBound(context, ruleId, types, with, bindings);
    GenericRuleEntry *current = genericRuleEntry(context, ruleId);
    assembly.index            = index;
    if (current == nullptr || index >= current->instances.size()) {
        assembly.instanceUnavailable = true;
        return assembly;
    }
    const GenericRuleInstance &instance = current->instances[index];
    if (!instance.made) {
        assembly.why = instance.why;
        return assembly;
    }
    assembly.instance = &instance;
    assembly.lookup   = StaticBindingLookup::Found;
    return assembly;
}

} // namespace

const GenericRuleInstance *genericRuleInstanceBound(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindingProvider &provider, std::string &why, StaticBindingLookup *lookup,
    size_t *instanceIndex) {
    GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    if (entry == nullptr) {
        why = "the rule is not registered in this context";
        if (lookup != nullptr) {
            *lookup = StaticBindingLookup::Failed;
        }
        return nullptr;
    }
    const BoundInstanceAssembly assembly =
        assembleBoundInstance(context, ruleId, *entry, types, with, provider);
    why = assembly.instanceUnavailable ? "the rule's bound instance could not be built"
                                       : assembly.why;
    if (lookup != nullptr) {
        *lookup = assembly.lookup;
    }
    if (instanceIndex != nullptr) {
        *instanceIndex = assembly.index;
    }
    return assembly.instance;
}

const GenericRuleInstance *genericRuleInstanceBoundByName(
    camel::core::context::Context &context, std::string_view name,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with,
    const StaticBindingProvider &provider, std::string &why, StaticBindingLookup *lookup) {
    const uint64_t ruleId = ruleIdOfName(context, name);
    if (ruleId == 0) {
        why = "the context has no rule of that name";
        if (lookup != nullptr) {
            *lookup = StaticBindingLookup::Failed;
        }
        return nullptr;
    }
    GenericRuleEntry *entry = genericRuleEntry(context, ruleId);
    if (entry == nullptr) {
        why = "the rule is not registered in this context";
        if (lookup != nullptr) {
            *lookup = StaticBindingLookup::Failed;
        }
        return nullptr;
    }
    const BoundInstanceAssembly assembly =
        assembleBoundInstance(context, ruleId, *entry, types, with, provider);
    why =
        assembly.instanceUnavailable ? "the rule's instance could not be read back" : assembly.why;
    if (lookup != nullptr) {
        *lookup = assembly.lookup;
    }
    if (assembly.instance == nullptr) {
        if (assembly.lookup != StaticBindingLookup::NotConstant) {
            if (why.empty()) {
                why = "the rule has no instance at these types";
            }
            if (lookup != nullptr) {
                *lookup = StaticBindingLookup::Failed;
            }
        }
        return nullptr;
    }
    if (assembly.instance->rhs == nullptr) {
        why = assembly.instance->why.empty() ? "the rule has no instance at these types"
                                             : assembly.instance->why;
        if (lookup != nullptr) {
            *lookup = StaticBindingLookup::Failed;
        }
        return nullptr;
    }
    return assembly.instance;
}

} // namespace camel::compile::gir
