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
#include "camel/core/operator_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"
#include "camel/utils/str.h"

#include <algorithm>
#include <format>

namespace camel::compile::gir {

using camel::core::type::Type;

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
        text += constasTextOf(with[i]);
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
    const compile_graph_ptr_t &rhs, const compile_graph_ptr_t &when, GenericRuleInstance &instance) {
    camel::runtime::Program *program = context.reserveProgram();
    GUARD(program != nullptr, "The context reserves the program an instance is published in.");
    program->setContext(context.handle());
    encodeToRuntimeProgram(lhs, *program, &context.graphIds());
    instance.program = program;
    instance.lhs     = program->root();
    // A rule whose right side reads matched values has a matching shell whose right side is its
    // left side as a placeholder: the engine replaces it by the bound instance's right side before
    // it applies anything, so the placeholder is never applied and is not encoded a second time.
    if (rhs != nullptr && rhs == lhs) {
        instance.rhs        = instance.lhs;
        instance.rhsBuilder = rhs;
    } else {
        encodeToRuntimeProgram(rhs, *program, &context.graphIds());
        instance.rhs = program->root();
        // The builder of the graph just encoded, kept on the instance: a function value that names
        // the graph is made from the builder (`StaticFunction::create`, static_function.h#StaticFunction::create), and a
        // transform that runs after this point has only the instance. Nothing new is kept alive --
        // the graph is already in the pinned program above -- only the handle is handed on.
        instance.rhsBuilder = rhs;
    }
    if (when != nullptr) {
        encodeToRuntimeProgram(when, *program, &context.graphIds());
        instance.when      = program->root();
        instance.whenArity = static_cast<uint32_t>(when->funcType()->normTypesCount());
    }
    // The graphs an instance is made of are the context's from here on, like the definition
    // graphs of an operator: nothing of the pass that asked for them is left in them.
    context.pinRuntimeProgram(program);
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
    const std::shared_ptr<void> &when, bool lhsTemplate, bool rhsTemplate, bool whenTemplate) {
    Table &table             = rulesOf(context);
    auto entry               = std::make_shared<GenericRuleEntry>();
    entry->name              = std::move(name);
    entry->typeParams        = std::move(typeParams);
    entry->withParams        = std::move(withParams);
    entry->owner             = owner;
    entry->lhs               = lhs;
    entry->rhs               = rhs;
    entry->when              = when;
    entry->lhsTemplate       = lhsTemplate;
    entry->rhsTemplate       = rhsTemplate;
    entry->whenTemplate      = whenTemplate;
    entry->genericSides      = lhsTemplate && rhsTemplate && whenTemplate;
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
                if (std::find(
                        entry->withParams.begin(), entry->withParams.end(), boundName) !=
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
    const std::shared_ptr<void> &when) {
    Table &table           = rulesOf(context);
    auto entry             = std::make_shared<GenericRuleEntry>();
    entry->name            = std::move(name);
    entry->owner           = owner;
    entry->lhs             = lhs;
    entry->rhs             = rhs;
    entry->when            = when;
    entry->genericSides    = false;
    entry->lhsTemplate     = false;
    entry->rhsTemplate     = false;
    entry->whenTemplate    = false;
    // The one instance, made here and not on the first ask: the graphs are the declaration's own
    // functions, so there is no tuple to wait for, and an entry with `typeParams` empty and exactly
    // one instance is what `genericRuleInstance` answers without instantiating anything.
    GenericRuleInstance instance;
    instance.typeText = tupleText({});
    publish(
        context, std::static_pointer_cast<DraftGraphBuilder>(lhs),
        std::static_pointer_cast<DraftGraphBuilder>(rhs),
        std::static_pointer_cast<DraftGraphBuilder>(when), instance);
    instance.made = instance.lhs != nullptr && instance.rhs != nullptr;
    if (!instance.made) {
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
    const camel::core::type::FunctionType *left =
        signatureOf(found->lhs, found->lhsTemplate);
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
    condition = signatureOf(found->when, found->whenTemplate);
    return true;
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
                constasTextOf(bindingValueOf(bindings, name));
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
    const std::string withKey  = withArgumentsKey(with);
    const std::string withText = withArgumentsText(with, entry.withParams);
    const std::string boundKey = bound ? boundArgumentsKey(entry, bindings) : std::string();
    const std::string boundText = bound ? boundArgumentsText(entry, bindings) : std::string();
    for (size_t i = 0; i < entry.instances.size(); ++i) {
        const GenericRuleInstance &known = entry.instances[i];
        if (sameTuple(known.types, types) && known.withKey == withKey &&
            known.boundKey == boundKey && known.boundText == boundText) {
            // One instance per type tuple, set of `with` values and set of bound values: the second
            // ask for a combination is the first instance, and the combination is remembered even
            // when it did not come about, so it is tried once.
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
        publish(context, lhs, rhs, when, instance);
        instance.made = instance.lhs != nullptr && instance.rhs != nullptr;
        if (!instance.made) {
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

size_t genericRuleInstance(
    camel::core::context::Context &context, uint64_t ruleId,
    const std::vector<camel::core::type::Type *> &types, const RuleWithArguments &with) {
    Table &table = rulesOf(context);
    GUARD(
        ruleId >= 1 && ruleId <= table.size(),
        "The id of a generic rule names a rule the context has registered.");
    GenericRuleEntry &entry = *table[static_cast<size_t>(ruleId) - 1];
    if (entry.typeParams.empty() && entry.instances.size() == 1 && entry.boundParams.empty()) {
        // A rule whose head declares no type parameters is one law, and the instance made when it was
        // registered is that law: there is no tuple to instantiate and no `with` value to bind, so
        // every ask answers the same instance. (`registerMonomorphicRule`; the entry has exactly one
        // instance from the moment it exists.)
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

} // namespace camel::compile::gir
