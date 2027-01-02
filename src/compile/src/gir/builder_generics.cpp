// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The types and the generic instantiation of the GIR builder: the generic templates a
 * module declares, the instance a call makes of one (resolveGenericCall, instantiateGeneric)
 * and the node a type is written as.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/resource_semantics.h"

#include "src/compile/src/typecheck/instantiation.h"
#include "typecheck/body_reader.h"
#include "typecheck/generic_function_value.h"
#include "typecheck/overload.h"
#include "typecheck/report.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"

#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/other.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typecall.h"
#include "camel/utils/phase_timer.h"
#include "gct/const_value.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

using camel::runtime::GenericRuleEntry;
using camel::runtime::genericRuleEntry;
using camel::runtime::genericRuleEntryOfDeclared;
using camel::runtime::GenericRuleHead;
using camel::runtime::registerGenericRule;
using camel::runtime::registerMonomorphicRule;
using camel::runtime::RuleConditionAt;
using camel::runtime::ruleConditionAt;
using camel::runtime::RuleWithArguments;
using camel::runtime::StaticBinding;
using camel::runtime::StaticBindings;

/// One top-level value a rule declaration's templates read, as the rule value carries it: the
/// declaration identity (the module it is declared in, the name it is declared with) and the
/// value's node in the graph that read it.
struct RuleCaptureRef {
    std::string module;
    std::string name;
    node_handle_t value = nullptr;
};

/// A generic call the chosen declaration does not take: the call, the name, the arguments as
/// a report writes them, why the declaration refused them, and the signature it refused them
/// by. The chosen declaration is the checker's record or the one declaration a name carries;
/// the builder does not ask another body before it reports this.
struct GenericCallRejected {
    GCT::node_ptr_t call;
    std::string name;
    std::string arguments;
    std::string why;
    std::string signature;
};

/// A generic function value a call gives to a parameter whose type is a generic function type
/// (`id` to `both`, `opt::inline<growth_budget: 0>` to `to_fixpoint`): the template the value
/// names and the `with` parameters its value binds, by the template's declared names and the
/// concrete types they take, in declaration order. Its applications in the receiver's body
/// instantiate the template; the `with` values travel through the receiver call in a tuple.
struct PassedTemplateArgument {
    generic_template_ptr_t tmpl;
    std::vector<std::string> withNames;
    std::vector<camel::core::type::Type *> withTypes;
    std::vector<node_handle_t> withValues;
};

/// The instance the checker selected for a call, when it made the instance's copy: the key
/// the copy is checked and kept under, the concrete type the copy was checked at and the copy
/// itself. A call the checker left to the builder, or an instance it checked without a copy,
/// has no entry here: its instance is the builder's, from the bindings the call's record
/// states or from the binding plan when the record states none.
struct RecordedInstance {
    std::string key;                 ///< the checker's key for the copy
    FunctionType *type    = nullptr; ///< the concrete type the copy was checked at
    const GCT::Node *body = nullptr; ///< the checked copy of the body
    /// The receiver parameters' generic function values the copy was checked at: each
    /// parameter's name and the tuple of the passed template's bound `with` argument types
    /// its type takes in this instance. The builder overrides the same positions with these
    /// tuples; it does not derive them a second time.
    std::vector<std::pair<std::string, camel::core::type::Type *>> genericOverrides;
};

/// The type and `constas` argument texts of one instance, in the program manifest's order.
/// The instance key and the manifest row's argument lists are built from this one helper.
struct InstanceArguments {
    std::vector<std::string> typeArgs;
    std::vector<std::string> constArgs;
};

/// Whether an argument's own type is an unnamed struct. Such an argument is the entering form of
/// a named type (design principles 7.2: an unnamed struct value may be used directly as the
/// structurally identical named type), so where a type variable occurs at this position and at a
/// named one, the binding takes the named type: the exact form first, the entering one after
/// (design principles 7.1). `update(opt, qd, g, t)` with `params: P` and `state: AdamState<P>`,
/// where `qd` is a `tree_map` result whose type is the unnamed `{ w: Tensor, b: Tensor }` and `t`
/// is an `AdamState<Tensors>` for the `Tensors` that structure is named, binds `P = Tensors`;
/// binding the unnamed occurrence first would make `P` the written-out form and refuse `t` as
/// another named type, which is the one thing the position cannot be.
bool isUnnamedStructArgument(Type *type) {
    return type != nullptr && type->code() == TypeCode::Struct &&
           !static_cast<const StructType *>(type)->named();
}

/// The value of a `constas` constant as the key it stands for when it names a field or a
/// position: `w`, `0`, `true`. This is what `t.[n]` reads.
std::string constasKeyOf(const data_ptr_t &data) {
    if (auto text = std::dynamic_pointer_cast<StringData>(data)) {
        return text->data();
    }
    if (auto flag = std::dynamic_pointer_cast<PrimaryData<bool>>(data)) {
        return flag->data() ? "true" : "false";
    }
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)) {
        return std::to_string(integer->data());
    }
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)) {
        return std::to_string(integer->data());
    }
    return data != nullptr ? data->toString() : std::string("?");
}

/// The namespace path of a generic template: the name carries it when the declaration is written
/// at the top level of a namespace, and the current path carries it when the body is inside one.
std::vector<std::string> templateNamespaceOf(const GenericTemplate &tmpl) {
    const Reference reference(tmpl.name);
    return reference.plain() ? tmpl.namespacePath : reference.paths();
}

/// The base name of a generic template, without the namespace its declaration is in.
std::string templateBaseNameOf(const GenericTemplate &tmpl) { return Reference(tmpl.name).ident(); }

/// The template's qualified name inside its module: namespace path and base name, without the
/// module. The module is the other half of the instance key.
std::string templateQualifiedNameOf(const GenericTemplate &tmpl) {
    const std::vector<std::string> path = templateNamespaceOf(tmpl);
    std::string qualified;
    for (const std::string &part : path) {
        qualified += part + "::";
    }
    qualified += templateBaseNameOf(tmpl);
    return qualified;
}

/// The value as an instance key carries it: strings quoted, floats in hex bits, a value built
/// from values the text of its members by the same rule.
std::string constasTextOf(const data_ptr_t &data) {
    return camel::compile::typecheck::constasTextOf(data);
}

/// The value as an instance name and a report show it: strings quoted, floats as the shortest
/// decimal that reads back as the same value, a value built from values the text of its members
/// by the same rule.
std::string constasDisplayTextOf(const data_ptr_t &data) {
    return camel::compile::typecheck::constasDisplayTextOf(data);
}

namespace {

/// The name a rule maker writes as its first argument.
std::string ruleMakerName(node_handle_t node) {
    const std::optional<slot_t> value = staticValueOf(node);
    if (!value.has_value()) {
        return {};
    }
    const auto *text = camel::core::rtdata::fromSlot<const ::String *>(*value);
    return text != nullptr ? std::string(text->view()) : std::string();
}

/// The integer a `constas` constant stands for when it can be an extent of a type.
std::optional<int64_t> constasExtentOf(const data_ptr_t &data) {
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)) {
        return integer->data();
    }
    if (auto integer = std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)) {
        return static_cast<int64_t>(integer->data());
    }
    return std::nullopt;
}

/// The constant a static value of `type` holds, for a value whose node no longer carries the
/// `Data` it was made from (a primitive slot rebuilt here). A string or a composite has no such
/// form; those are read back from the constant the builder remembered for the node, if it made
/// the node itself.
data_ptr_t dataOfStaticValue(Type *type, slot_t value) {
    if (type == nullptr) {
        return nullptr;
    }
    using namespace camel::core::rtdata;
    switch (type->code()) {
    case TypeCode::Int8:
        return tt::as_shared<Data>(std::make_shared<PrimaryData<int8_t>>(fromSlot<int8_t>(value)));
    case TypeCode::Int16:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<int16_t>>(fromSlot<int16_t>(value)));
    case TypeCode::Int32:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<int32_t>>(fromSlot<int32_t>(value)));
    case TypeCode::Int64:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<int64_t>>(fromSlot<int64_t>(value)));
    case TypeCode::UInt8:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<uint8_t>>(fromSlot<uint8_t>(value)));
    case TypeCode::UInt16:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<uint16_t>>(fromSlot<uint16_t>(value)));
    case TypeCode::UInt32:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<uint32_t>>(fromSlot<uint32_t>(value)));
    case TypeCode::UInt64:
        return tt::as_shared<Data>(
            std::make_shared<PrimaryData<uint64_t>>(fromSlot<uint64_t>(value)));
    case TypeCode::Float32:
        return tt::as_shared<Data>(std::make_shared<PrimaryData<float>>(fromSlot<float>(value)));
    case TypeCode::Float64:
        return tt::as_shared<Data>(std::make_shared<PrimaryData<double>>(fromSlot<double>(value)));
    case TypeCode::Bool:
        return tt::as_shared<Data>(std::make_shared<PrimaryData<bool>>(fromSlot<bool>(value)));
    default:
        return nullptr;
    }
}

/// True for a type whose compile-time values an instance can be keyed by: the kinds a value in a
/// static slot has (an integer, a real, a bool or a string). A rule's `with` value is half of the
/// key its instance is made under and is read from that slot, so a value of any other type has no
/// instance to name (design principles 7.4, 7.5).
bool ruleValueKind(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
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
    case TypeCode::Float16:
    case TypeCode::BFloat16:
    case TypeCode::Bool:
    case TypeCode::String:
        return true;
    default:
        return false;
    }
}

/// True when `part` is a proper part of `whole`: the type is built out of it -- an array's element
/// type, a member of a tuple or of a struct, the type argument of a named type, a function's
/// parameter or result -- and is not that same type. A recursive call that hands a generic
/// function a type built out of the type its caller already instantiated asks for one instance per
/// level (`T`, then `T[]`, then `T[][]`), and no level's key ever repeats.
bool typeHasProperPart(Type *whole, Type *part) {
    if (whole == nullptr || part == nullptr) {
        return false;
    }
    const auto holds = [&](Type *member) {
        return member != nullptr && (member->equals(part) || typeHasProperPart(member, part));
    };
    switch (whole->code()) {
    case TypeCode::Array:
        return holds(static_cast<ArrayType *>(whole)->elemType());
    case TypeCode::Tuple: {
        auto *tuple = static_cast<TupleType *>(whole);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (holds(tuple->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Stream:
        return holds(static_cast<StreamType *>(whole)->elemType());
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(whole);
        if (record->named()) {
            // A named type is its declaration and its type arguments: the fields are the
            // declaration's, so only the arguments can be built out of another type.
            for (size_t i = 0; i < record->typeArgCount(); ++i) {
                if (holds(record->typeArgAt(i))) {
                    return true;
                }
            }
            return false;
        }
        for (size_t i = 0; i < record->size(); ++i) {
            if (holds(record->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Function: {
        auto *function = static_cast<FunctionType *>(whole);
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            if (holds(function->withTypeAt(i))) {
                return true;
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            if (holds(function->normTypeAt(i))) {
                return true;
            }
        }
        return function->hasExitType() && holds(function->exitType());
    }
    default:
        break;
    }
    if (const CollectionType *collection = asCollectionTypeOrPrototype(whole)) {
        for (size_t i = 0; i < collection->paramCount(); ++i) {
            if (holds(collection->params()[i])) {
                return true;
            }
        }
        return false;
    }
    if (const EnumType *enumType = asEnumTypeOrPrototype(whole)) {
        for (size_t i = 0; i < enumType->paramCount(); ++i) {
            if (holds(enumType->params()[i])) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

/// The constant a static data node (or a COPY of one) was made from, or null. A CAST that only
/// retypes a constant -- `null` into a `T?` -- is the constant of the type it retypes it to, and
/// carries it too.
data_ptr_t Builder::constantOfNode(node_handle_t node) const {
    if (node == nullptr) {
        return nullptr;
    }
    const auto found = constantNodes_.find(node);
    if (found != constantNodes_.end()) {
        return found->second;
    }
    node_handle_t base = throughCopy(node);
    if (base == node) {
        return nullptr;
    }
    const auto behind = constantNodes_.find(base);
    return behind != constantNodes_.end() ? behind->second : nullptr;
}

bool Builder::compileTimeNameOf(const GCT::node_ptr_t &expression) {
    if (expression == nullptr || expression->type() != GCT::NodeKind::DREF) {
        return false;
    }
    const std::string &name = expression->name();
    // A name this body declares locally -- a value, a function or a template below the module's
    // top level -- is what the name means here, as the checker reads it (`localShadowed`): a
    // `constas` value or the `n` of a `static for` is not the argument the name stands for.
    return staticValueNamed(name).has_value() && !nodeAt(name).has_value() &&
           !declaredLocally(name);
}

void Builder::registerGenericTemplates(const GCT::node_ptr_t &exec, std::size_t from) {
    std::unordered_set<std::string> plainNames;
    for (size_t i = from; i < exec->size(); ++i) {
        const auto &child = exec->at(i);
        if (child->type() != GCT::NodeKind::FUNC) {
            continue;
        }
        const std::string name = child->name();
        Type *type             = child->at(0)->dataType();
        if (!name.empty() && !isGenericHere(type, child)) {
            plainNames.insert(name);
        }
    }
    // The ordinary functions of the block are registered by name before the templates are, so
    // that the defaults read below see them: a default is read where the declaration is written,
    // and the names the block declares are visible there as they are in a body of the block.
    registerOrdinaryFunctionGraphs(exec, from);
    // The templates this block declares, in the order they are written: registered first, so
    // that two of them may call one another, then resolved by name (the second loop below).
    std::vector<generic_template_ptr_t> declared;
    for (size_t i = from; i < exec->size(); ++i) {
        const auto &child = exec->at(i);
        if (child->type() != GCT::NodeKind::FUNC) {
            continue;
        }
        const std::string name = child->name();
        if (child->nativeDeclaration()) {
            // A body-less declaration is a rule of an operator, generic or not; a generic one is
            // instantiated by its resolver when it is called, not from a template (design
            // principles 8.8).
            continue;
        }
        Type *type = child->at(0)->dataType();
        if (name.empty() || !isGenericHere(type, child)) {
            continue;
        }
        // The generic functions of one name declared in one block are overloads, told apart by
        // their parameter types exactly as ordinary ones are (design principles 6.4): a call
        // takes the one its arguments fit. Two that their parameters cannot tell apart are one
        // signature, and the second is a redeclaration, which rejectRedeclaredFunction reports.
        // An operator takes its overloads from every layer instead (builder_operators.cpp).
        const bool isOperator = camel::core::isOverloadableOperatorGroup(name);
        if (!isOperator) {
            rejectRedeclaredFunction(name, asFunctionType(boundType(type)), child);
        }
        if (!appliedDecoratorsOf(child).empty()) {
            diags_->of(SemanticDiag::GenericFunctionUnsupported)
                .atOrigin(child->origin())
                .commit(name, "decorated: a decorator takes a function value");
        }
        auto tmpl = std::make_shared<GenericTemplate>();
        // An operator's template is named as the program writes it (`operator +`), in its
        // diagnostics and in the names of its instances.
        tmpl->name     = isOperator ? displayNameOf(name) : name;
        tmpl->func     = child;
        tmpl->funcType = asFunctionType(boundType(type));
        if (const auto *head = GCT::Tree::of(child)->headTypeParamsOf(child)) {
            tmpl->headParams = *head;
        }
        tmpl->outerBindings = typeBindings_;
        tmpl->ownerGraph    = currGraph_;
        tmpl->module        = module_;
        // A generic function written in a body: its instances are told apart by where it is
        // written, and its body reads the compile-time values of the bodies written around it.
        if (const GCT::Tree *declTree = GCT::Tree::of(child);
            declTree != nullptr && declTree->enclosingFunctionOf(child) != nullptr) {
            tmpl->localDeclaration = std::to_string(declTree->idOf(child));
            if (const camel::compile::typecheck::InstanceEntry *entry =
                    camel::compile::typecheck::currentInstance();
                entry != nullptr && entry->record != nullptr) {
                tmpl->localEnclosing = entry->record->key.text;
            }
            for (const auto &[constasName, constasValue] : constasBindings_) {
                if (constasValue.data != nullptr) {
                    tmpl->localConstas[constasName] = constasValue.data;
                }
            }
        }
        // The tags written before the declaration belong to it, as they do for a function that is
        // not generic (a generic pass names the tags it reads).
        if (!isOperator) {
            const TagFacts tags = tagFactsOf(child, camel::core::tag::Func);
            if (tags.declaration != camel::core::attr::kNoAttrs) {
                camel::core::tag::attachToDeclaration(*module_, Reference(name), tags.declaration);
            }
        }
        tmpl->nodeScope      = nodeScope_;
        tmpl->graphScope     = graphScope_;
        tmpl->decoratedScope = decoratedScope_;
        tmpl->templateScope  = templateScope_;
        tmpl->attrs          = currentAttrs_;
        // A generic function of a namespace (registered at the top level) is in that
        // namespace; one written in a body is where the body is.
        tmpl->namespacePath = atTopLevel() ? Reference(name).paths() : namespacePath_;
        tmpl->usingFrames   = usingFrames_;
        if (const auto *usings = GCT::Tree::of(child)->usingsOf(child)) {
            tmpl->usingFrames.push_back(usings);
        }
        // The defaults of the declaration's parameters are evaluated where the
        // declaration is written, once, and every instance takes the same values: a default is
        // a compile-time constant (design principles 6.4).
        evaluateDefaults(child, tmpl->funcType, tmpl.get(), false);
        const std::string declaredSignature =
            tmpl->funcType != nullptr ? tmpl->funcType->toString() : std::string();
        if (isOperator) {
            // Operators take overloads from every layer; the ordinal is among this module's
            // templates of the same name and declared signature, so it does not depend on which
            // other modules were loaded before this one.
            std::size_t ordinal = 0;
            for (const auto &[scope, existing] : operatorTemplates_[name]) {
                (void)scope;
                if (existing != nullptr && existing->module == tmpl->module &&
                    existing->funcType != nullptr &&
                    existing->funcType->toString() == declaredSignature) {
                    ++ordinal;
                }
            }
            tmpl->overload = std::to_string(ordinal);
            operatorTemplates_[name].push_back({templateScope_, tmpl});
        } else {
            // Several generic functions of one name stay one entity: the scope holds the
            // group, whose first template is the name's own until a second one is declared.
            auto group          = templateScope_->get(name, false);
            std::size_t ordinal = 0;
            if (group.has_value()) {
                for (const generic_template_ptr_t &existing : *genericGroupOf(group.value())) {
                    if (existing != nullptr && existing->module == tmpl->module &&
                        existing->funcType != nullptr &&
                        existing->funcType->toString() == declaredSignature) {
                        ++ordinal;
                    }
                }
                genericGroupOf(group.value())->push_back(tmpl);
            } else {
                auto fresh = std::make_shared<GenericGroup>();
                fresh->push_back(tmpl);
                templateScope_->insert(name, generic_ref_t(fresh));
            }
            tmpl->overload = std::to_string(ordinal);
        }
        declared.push_back(tmpl);
        // The declaration template of this function: the name phase made it for a module's top
        // level; a template written inside a body is made here. The builder template keeps its
        // graph-side fields and names the declaration template; every later read of a generic
        // entity goes through the bridge this registers.
        TemplatePtr templatePtr = program_->templateStore_.findShared(child);
        if (templatePtr != nullptr) {
            camel::utils::phase::count("typecheck.templates.gir_checked", 1);
            const auto mismatch = [&](const char *field, bool differs) {
                if (differs) {
                    camel::utils::phase::count("typecheck.templates.gir_mismatch", 1);
                    camel::utils::phase::count(
                        std::string("typecheck.templates.gir_mismatch.") + field,
                        1);
                }
            };
            mismatch("name", templatePtr->name != tmpl->name);
            mismatch("module", templatePtr->module != tmpl->module.get());
            mismatch("func", templatePtr->func != tmpl->func);
            mismatch(
                "qualified_name",
                templatePtr->qualifiedName != templateQualifiedNameOf(*tmpl));
            mismatch(
                "signature",
                templatePtr->funcType == nullptr || tmpl->funcType == nullptr
                    ? templatePtr->funcType != tmpl->funcType
                    : templatePtr->funcType->toString() != tmpl->funcType->toString());
            mismatch("overload", templatePtr->overload != tmpl->overload);
            mismatch("head_params", templatePtr->headParams != tmpl->headParams);
            mismatch("when", templatePtr->when != GCT::Tree::of(child)->whenOf(child));
            mismatch(
                "defaults",
                templatePtr->defaults != GCT::Tree::of(child)->parameterDefaultsOf(child));
            bool sameOuter = templatePtr->outerBindings.size() == tmpl->outerBindings.size();
            if (sameOuter) {
                for (size_t i = 0; i < tmpl->outerBindings.size(); ++i) {
                    const auto &[declaredName, declaredType] = templatePtr->outerBindings[i];
                    const auto &[builtName, builtType]       = tmpl->outerBindings[i];
                    if (declaredName != builtName || declaredType == nullptr ||
                        builtType == nullptr || declaredType->toString() != builtType->toString()) {
                        sameOuter = false;
                        break;
                    }
                }
            }
            mismatch("outer_bindings", !sameOuter);
        } else {
            camel::utils::phase::count("typecheck.templates.nested", 1);
            auto fresh           = std::make_shared<Template>();
            fresh->module        = tmpl->module.get();
            fresh->name          = tmpl->name;
            fresh->qualifiedName = templateQualifiedNameOf(*tmpl);
            fresh->overload      = tmpl->overload;
            fresh->func          = tmpl->func;
            fresh->funcType      = tmpl->funcType;
            fresh->headParams    = tmpl->headParams;
            fresh->when          = GCT::Tree::of(child)->whenOf(child);
            fresh->defaults      = GCT::Tree::of(child)->parameterDefaultsOf(child);
            fresh->outerBindings = tmpl->outerBindings;
            templatePtr          = fresh;
            program_->templateStore_.add(templatePtr);
        }
        tmpl->decl = templatePtr;
        program_->girTemplates_.emplace(templatePtr.get(), tmpl);
    }
    // Every declaration of this block is known now, so the names that do not depend on a type
    // parameter are resolved here, on the declaration's line, rather than waiting for an
    // instantiation that may never come (the rule on
    // `generic-rule-condition-unresolved-name`: a misspelled predicate is an unresolved name like
    // any other, and the module does not load). No type is read: what only the instantiation can
    // answer -- an operator overload, a field, the argument a call fits -- is not asked here.
    for (const generic_template_ptr_t &tmpl : declared) {
        resolveGenericTemplateNames(tmpl);
    }
    for (const generic_template_ptr_t &tmpl : declared) {
        if (tmpl == nullptr || tmpl->decl == nullptr ||
            !camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
            continue;
        }
        if (declaringTopLevelTemplates_) {
            // A module's top-level templates are checked together after its body, when every
            // declaration of the module has a template.
            continue;
        }
        if (declarationCheckDepth_ > 0) {
            pendingDeclarationChecks_.push_back(tmpl);
            continue;
        }
        try {
            buildDeclarationCheck(tmpl);
        } catch (const BuildAbortException &) {
            if (currentUnit() != nullptr) {
                currentUnit()->failed = true;
            }
        } catch (Diagnostic &diagnostic) {
            diags_->add(std::move(diagnostic));
            if (currentUnit() != nullptr) {
                currentUnit()->failed = true;
            }
        }
        drainPendingDeclarationChecks();
    }
}

void Builder::buildDeclarationCheck(const generic_template_ptr_t &tmpl) {
    if (tmpl == nullptr || tmpl->decl == nullptr || tmpl->func == nullptr ||
        !camel::compile::isResourceGenericTemplate(*tmpl->decl) ||
        declarationCheckAttempted_.contains(tmpl.get())) {
        return;
    }
    declarationCheckAttempted_.insert(tmpl.get());
    // The check graph is built in the declaration's module and name scope, but detached from the
    // program's graph tree: no owner, no subgraph link, no manifest row. Its graph and helper
    // instances are remembered only by the check tables and are never the template's instances.
    const GenericTemplate *savedRootTemplate = declarationCheckRootTemplate_;
    compile_graph_ptr_t savedRootGraph       = declarationCheckRootGraph_;
    bool savedRootFailed                     = declarationCheckRootFailed_;
    struct Restore {
        Builder &builder;
        const GenericTemplate *rootTemplate;
        compile_graph_ptr_t rootGraph;
        bool rootFailed;
        ~Restore() {
            --builder.declarationCheckDepth_;
            builder.declarationCheckRootTemplate_ = rootTemplate;
            builder.declarationCheckRootGraph_    = std::move(rootGraph);
            builder.declarationCheckRootFailed_   = rootFailed;
        }
    } restore{*this, savedRootTemplate, std::move(savedRootGraph), savedRootFailed};
    ++declarationCheckDepth_;
    declarationCheckRootTemplate_ = tmpl.get();
    declarationCheckRootGraph_    = nullptr;
    declarationCheckRootFailed_   = false;
    instantiateGeneric(tmpl, {}, {}, {}, tmpl->func);
}

void Builder::drainPendingDeclarationChecks() {
    if (declarationCheckDepth_ > 0) {
        return;
    }
    while (!pendingDeclarationChecks_.empty()) {
        generic_template_ptr_t tmpl = pendingDeclarationChecks_.front();
        pendingDeclarationChecks_.erase(pendingDeclarationChecks_.begin());
        try {
            buildDeclarationCheck(tmpl);
        } catch (const BuildAbortException &) {
            if (currentUnit() != nullptr) {
                currentUnit()->failed = true;
            }
        } catch (Diagnostic &diagnostic) {
            diags_->add(std::move(diagnostic));
            if (currentUnit() != nullptr) {
                currentUnit()->failed = true;
            }
        }
    }
}

void Builder::buildModuleDeclarationChecks(ModuleUnit &unit) {
    if (declarationCheckDepth_ > 0 || unit.module == nullptr) {
        return;
    }
    std::vector<generic_template_ptr_t> roots;
    for (const auto &[declarationTemplate, tmpl] : program_->girTemplates_) {
        if (tmpl == nullptr || tmpl->decl == nullptr || declarationTemplate == nullptr ||
            tmpl->module.get() != unit.module.get() || !tmpl->localDeclaration.empty() ||
            !camel::compile::isResourceGenericTemplate(*tmpl->decl) ||
            declarationCheckAttempted_.contains(tmpl.get())) {
            continue;
        }
        roots.push_back(tmpl);
    }
    for (const generic_template_ptr_t &tmpl : roots) {
        try {
            buildDeclarationCheck(tmpl);
        } catch (const BuildAbortException &) {
            unit.failed = true;
        } catch (Diagnostic &diagnostic) {
            diags_->add(std::move(diagnostic));
            unit.failed = true;
        }
    }
    drainPendingDeclarationChecks();
}

compile_graph_ptr_t
Builder::ensureGlobalResourceTemplateInstance(const generic_template_ptr_t &tmpl) {
    if (tmpl == nullptr || tmpl->decl == nullptr || tmpl->funcType == nullptr ||
        !camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
        return nullptr;
    }
    if (const auto found = hostGlobalInstanceOfTemplate_.find(tmpl.get());
        found != hostGlobalInstanceOfTemplate_.end()) {
        return found->second;
    }
    // The host holds a callback it cannot inspect: the function value reaches every class of
    // resource the host can hand over. The direct accesses of the function are still its own and
    // are reported by the declaration check, not widened by this instance.
    camel::core::sem::ResourceSignature global;
    global.mode  = camel::core::sem::ResourceSignature::Mode::Concrete;
    global.anyOf = {
        {camel::core::sem::ResourceClass::Object, camel::core::sem::AccessMode::ReadModifyWrite},
        {camel::core::sem::ResourceClass::Foreign, camel::core::sem::AccessMode::ReadModifyWrite},
        {camel::core::sem::ResourceClass::Ambient, camel::core::sem::AccessMode::ReadModifyWrite},
        {camel::core::sem::ResourceClass::Handle, camel::core::sem::AccessMode::ReadModifyWrite}};
    global.external = true;
    type_bindings_t bindings;
    const size_t withCount = tmpl->funcType->withTypesCount();
    for (size_t i = 0; i < withCount + tmpl->funcType->normTypesCount(); ++i) {
        Type *parameter = i < withCount ? tmpl->funcType->withTypeAt(i)
                                        : tmpl->funcType->normTypeAt(i - withCount);
        if (!camel::core::type::isOpenResource(parameter)) {
            continue;
        }
        const std::string name(tmpl->funcType->argNameAt(i));
        if (name.empty()) {
            continue;
        }
        Type *filled = camel::core::type::fillOpenResourcesWith(parameter, global);
        if (filled == parameter) {
            continue;
        }
        bindings.emplace_back(std::string("$resources:") + name, filled);
    }
    compile_graph_ptr_t graph = instantiateGeneric(tmpl, bindings, {}, {}, tmpl->func);
    if (graph != nullptr) {
        hostGlobalInstanceOfTemplate_[tmpl.get()] = graph;
        hostGlobalInstanceGraphs_.insert(graph.get());
        program_->genericInstanceTemplates_[graph.get()] = tmpl.get();
    }
    return graph;
}

std::vector<std::string> Builder::typeParameterNames(const generic_template_ptr_t &tmpl) const {
    return tmpl != nullptr ? camel::compile::typecheck::declarationTypeParametersOf(
                                 tmpl->headParams,
                                 tmpl->funcType)
                           : std::vector<std::string>{};
}

/// The names of the `constas` parameters a template's functions declare, in the order the
/// declaration writes them: a rule's `with` parameters are those, and every function the rule
/// becomes takes one per parameter. Empty when the declaration does not declare `expected` of
/// them, which is how the maker learns that the values it was given are not the ones the rule
/// takes (design principles 7.4, 7.5).
std::vector<std::string>
Builder::constasParameterNames(const generic_template_ptr_t &tmpl, size_t expected) const {
    std::vector<std::string> names;
    if (tmpl == nullptr || tmpl->funcType == nullptr) {
        return names;
    }
    const size_t withCount = tmpl->funcType->withTypesCount();
    for (size_t i = 0; i < tmpl->funcType->normTypesCount(); ++i) {
        if (tmpl->funcType->normIsConstasAt(i)) {
            names.emplace_back(tmpl->funcType->argNameAt(withCount + i));
        }
    }
    if (names.size() != expected) {
        names.clear();
    }
    return names;
}

node_handle_t Builder::anonymousTemplateOf(const GCT::node_ptr_t &func) {
    Type *type             = func->at(0)->dataType();
    auto tmpl              = std::make_shared<GenericTemplate>();
    tmpl->func             = func;
    tmpl->funcType         = asFunctionType(boundType(type));
    tmpl->outerBindings    = typeBindings_;
    if (const GCT::Tree *declTree = GCT::Tree::of(func);
        declTree != nullptr && declTree->enclosingFunctionOf(func) != nullptr) {
        tmpl->localDeclaration = std::to_string(declTree->idOf(func));
        if (const camel::compile::typecheck::InstanceEntry *entry =
                camel::compile::typecheck::currentInstance();
            entry != nullptr && entry->record != nullptr) {
            tmpl->localEnclosing = entry->record->key.text;
        }
        for (const auto &[constasName, constasValue] : constasBindings_) {
            if (constasValue.data != nullptr) {
                tmpl->localConstas[constasName] = constasValue.data;
            }
        }
    }
    tmpl->ownerGraph       = currGraph_;
    tmpl->module           = module_;
    tmpl->nodeScope        = nodeScope_;
    tmpl->graphScope       = graphScope_;
    tmpl->decoratedScope   = decoratedScope_;
    tmpl->templateScope    = templateScope_;
    tmpl->attrs            = currentAttrs_;
    tmpl->namespacePath    = namespacePath_;
    tmpl->usingFrames      = usingFrames_;
    node_handle_t drefNode = currGraph_->addDrefNode(
        std::variant<graph_vec_ptr_t, oper_group_ptr_t, graph_ptr_t>{
            std::make_shared<graph_set_t>()});
    genericDrefs_[drefNode] = tmpl;
    anonymousTemplates_.push_back(tmpl);
    registerNodeOrigin(context_, drefNode, func, "gir.dref.generic");
    return drefNode;
}

void Builder::rejectGenericValue(
    const generic_template_ptr_t &tmpl, const GCT::node_ptr_t &origin, const std::string &why) {
    diags_->of(SemanticDiag::GenericFunctionAsValue)
        .atOrigin(origin->origin())
        .commit(tmpl->name, why, tmpl->name + ": " + tmpl->funcType->toString());
    throw BuildAbortException();
}

bool Builder::bindGenericAs(
    const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
    std::string &why, type_bindings_t &bindings) {
    FunctionType *signature = tmpl->funcType;
    if (signature->hasRest()) {
        why = "a rest function is expanded at each call and has no function value";
        return false;
    }
    if (signature->hasConstas()) {
        why = "a declaration with a 'constas' parameter needs the constant at its call, so it "
              "has no function value";
        return false;
    }
    const size_t withCount = signature->withTypesCount();
    const size_t normCount = signature->normTypesCount();
    if (withCount != expected->withTypesCount() || normCount != expected->normTypesCount()) {
        why = std::format(
            "it takes {} parameter(s) and {} context parameter(s), and a function of type '{}' "
            "is expected",
            normCount,
            withCount,
            expected->toString());
        return false;
    }
    const auto patternAt = [&](size_t i) {
        return i < withCount ? signature->withTypeAt(i) : signature->normTypeAt(i - withCount);
    };
    const auto expectedAt = [&](size_t i) {
        return i < withCount ? expected->withTypeAt(i) : expected->normTypeAt(i - withCount);
    };
    for (size_t i = 0; i < withCount + normCount; ++i) {
        if (!unifyTypeVars(patternAt(i), expectedAt(i), bindings)) {
            why = std::format(
                "its parameter {}, '{}', does not have the form of '{}' in the function "
                "expected here, '{}'",
                i + 1,
                patternAt(i)->toString(),
                expectedAt(i)->toString(),
                expected->toString());
            return false;
        }
    }
    if (signature->hasExitType() && expected->hasExitType()) {
        unifyTypeVars(signature->exitType(), expected->exitType(), bindings);
    }
    if (tmpl->decl != nullptr && camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
        // A resource-generic function value enters the position with the callback resources that
        // position names. The filled slot is also the hidden clause binding a direct call uses, so
        // a stored or passed value and a direct call reach the same instance.
        FunctionType *filled = fillOpenResourceParameters(signature, expected);
        if (filled != signature) {
            for (size_t i = 0; i < withCount + normCount; ++i) {
                Type *before = patternAt(i);
                Type *after =
                    i < withCount ? filled->withTypeAt(i) : filled->normTypeAt(i - withCount);
                if (before == after) {
                    continue;
                }
                const std::string name(signature->argNameAt(i));
                if (name.empty()) {
                    why = std::format(
                        "its parameter {} is an open callback and the function expected here, "
                        "'{}', fixes its resources, but the parameter has no name to bind them",
                        i + 1,
                        expected->toString());
                    return false;
                }
                bindings.emplace_back(std::string("$resources:") + name, after);
            }
            signature = filled;
        }
    }
    std::vector<std::string> names, open;
    GCT::collectTypeVarsWithoutPlaceholders(signature, names);
    for (const std::string &name : names) {
        if (findTypeBinding(bindings, name) == nullptr) {
            open.push_back(name);
        }
    }
    if (!open.empty()) {
        why = std::format(
            "its type variable(s) {} cannot be determined from the function expected here, '{}'",
            strutil::join(open, ", ", [](const std::string &n) { return n; }),
            expected->toString());
        return false;
    }
    for (size_t i = 0; i < withCount + normCount; ++i) {
        Type *param = substituteTypeVars(patternAt(i), bindings);
        if (containsTypeVar(expectedAt(i))) {
            why = std::format(
                "the function expected here, '{}', does not have all its types yet",
                expected->toString());
            return false;
        }
        if (!param->equals(expectedAt(i))) {
            why = std::format(
                "with {} its parameter {} is '{}', and the function expected here is '{}'",
                typeBindingsToString(bindings),
                i + 1,
                param->toString(),
                expected->toString());
            return false;
        }
    }
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        // A function value has no `with` arguments of its own, so a condition that reads one
        // cannot be answered here; a false one makes this candidate inapplicable.
        const WhenResult verdict =
            evaluateWhenCondition(when->condition, signature, bindings, {}, tmpl);
        if (verdict.fails()) {
            why = std::format("its 'when' condition is false: when {}", when->text);
            return false;
        }
        if (verdict.outcome == WhenOutcome::NeedsWithValue) {
            why = std::format(
                "its 'when' condition reads the 'with' parameter '{}', and a function value "
                "gives no 'with' arguments",
                verdict.subject);
            return false;
        }
        if (!verdict.holds()) {
            reportWhenProblem(verdict, tmpl->name, when->condition);
        }
    }
    return true;
}

compile_graph_ptr_t Builder::instantiateSelectedGeneric(
    const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
    const type_bindings_t &bindings, std::string &why) {
    compile_graph_ptr_t graph = instantiateGeneric(tmpl, bindings, {}, {}, origin);
    if (graph == nullptr) {
        // A body that does not compile is the error of this call: candidates are chosen by
        // signature and `when` only (design principles 7.6; generics 6). The returned nullptr is
        // reached only under a speculative scope, where the attempt is abandoned as a whole.
        why = "its body does not compile for these types";
        return nullptr;
    }
    if (!graph->funcType()->hasExitType()) {
        diags_->of(SemanticDiag::CallingIncompleteFunction)
            .atOrigin(origin->origin())
            .commit(graph->name(), graph->funcType()->toString());
        throw BuildAbortException();
    }
    if (expected->hasExitType() && !containsTypeVar(expected->exitType()) &&
        !expected->exitType()->equals(graph->funcType()->exitType())) {
        why = std::format(
            "with {} it returns '{}', and the function expected here is '{}'",
            typeBindingsToString(bindings),
            graph->funcType()->exitType()->toString(),
            expected->toString());
        return nullptr;
    }
    return graph;
}

compile_graph_ptr_t Builder::instantiateGenericAs(
    const generic_template_ptr_t &tmpl, FunctionType *expected, const GCT::node_ptr_t &origin,
    std::string &why) {
    type_bindings_t bindings;
    if (!bindGenericAs(tmpl, expected, origin, why, bindings)) {
        return nullptr;
    }
    return instantiateSelectedGeneric(tmpl, expected, origin, bindings, why);
}

node_handle_t Builder::filledGenericValueFor(
    const generic_template_ptr_t &tmpl, FunctionType *position, const GCT::node_ptr_t &origin,
    std::string &why) {
    if (tmpl == nullptr || tmpl->funcType == nullptr || position == nullptr ||
        tmpl->funcType->hasRest() || tmpl->funcType->hasWithRest()) {
        return node_handle_t{};
    }
    FunctionType *declared              = tmpl->funcType;
    const DeclarationDefaults *defaults = defaultsOfDeclaration(tmpl.get(), declared);
    // The instance is the declaration at the leading parameters the position states; the
    // variables it takes from them have to fix every variable it has, as the ordinary
    // instantiation asks. The trailing parameters it leaves out are then the resolved
    // declaration's, and the defaults the declaration's own.
    type_bindings_t bindings;
    if (!typecheck::bindTypeVarsForFilledPosition(declared, 0, position, bindings)) {
        return node_handle_t{};
    }
    FunctionType *resolved = tt::as_ptr<FunctionType>(substituteTypeVars(declared, bindings));
    if (resolved == nullptr || containsTypeVar(resolved)) {
        return node_handle_t{};
    }
    typecheck::DefaultPresence presence;
    if (defaults != nullptr) {
        for (const auto &slot : defaults->with) {
            presence.with.push_back(slot.has_value());
        }
        for (const auto &slot : defaults->norm) {
            presence.norm.push_back(slot.has_value());
        }
    }
    std::vector<GCT::TypedTree::ResolutionRecord::FilledDefault> fills;
    if (!typecheck::functionTypeFillsDefaults(resolved, 0, position, presence, fills) ||
        fills.empty()) {
        return node_handle_t{};
    }
    compile_graph_ptr_t graph = instantiateGeneric(tmpl, bindings, {}, {}, origin);
    if (graph == nullptr || graph->funcType() == nullptr || !graph->funcType()->hasExitType()) {
        why = "its body does not compile for these types";
        return node_handle_t{};
    }
    node_handle_t instance = createFuncDataNode(graph, true, false);
    if (instance == 0) {
        return node_handle_t{};
    }
    return filledValue(
        0,
        instance,
        graph->funcType(),
        defaultsOfDeclaration(graph.get(), graph->funcType()),
        fills,
        origin);
}

// ---- The instance a host's call asks for (design principles 13.3) ----

Builder::HostCallResolution
Builder::resolveHostEntry(const std::string &entryName, const std::vector<Type *> &argumentTypes) {
    HostCallResolution out;
    std::vector<generic_template_ptr_t> candidates;
    if (const auto group = genericAt(entryName); group.has_value()) {
        if (const GenericGroup *templates = genericGroupOf(group.value()); templates != nullptr) {
            candidates = *templates;
        }
    }
    // A template without type parameters is a resource-generic function (an exported callback
    // written in Camel, `callback_sum(f: (x: int) => int, x: int) => int`): the host calls it as an
    // ordinary function, through libraryFunction, so it is no candidate here.
    candidates.erase(
        std::remove_if(
            candidates.begin(),
            candidates.end(),
            [&](const generic_template_ptr_t &tmpl) {
                return tmpl == nullptr || typeParameterNames(tmpl).empty();
            }),
        candidates.end());
    if (candidates.empty()) {
        return out;
    }
    // An argument that is a value of no Camel type (`None`, a tuple) has no type to show: `?` is
    // the name the request gives it, and the candidate loop below refuses the call saying which
    // argument has no type.
    const std::string argTypesText = strutil::join(argumentTypes, ", ", [](Type *type) {
        return type != nullptr ? type->toString() : "?";
    });
    const std::string shownArgs    = "(" + argTypesText + ")";
    const auto declaration         = candidates.front()->func;

    // Whether a host argument of the type `actual` enters a parameter whose type, after the
    // substitution, is `wanted`: the conversion the binding makes takes the values the declared
    // type takes (a Python int enters a float, an integer of one width enters a wider one -- the
    // conversions `assignableFrom` states), and an array enters an array type whose element it
    // fits and whose stated extents its concrete shape matches; nothing else is converted.
    const auto enters = [](Type *wanted, Type *actual) {
        if (wanted == nullptr || actual == nullptr) {
            return false;
        }
        if (wanted->code() != TypeCode::Array || actual->code() != TypeCode::Array) {
            return wanted->equals(actual) || wanted->assignableFrom(actual);
        }
        const auto *wantArray = static_cast<const ArrayType *>(wanted);
        const auto *haveArray = static_cast<const ArrayType *>(actual);
        if (wantArray->elemType() == nullptr || haveArray->elemType() == nullptr ||
            !(wantArray->elemType()->equals(haveArray->elemType()) ||
              wantArray->elemType()->assignableFrom(haveArray->elemType()))) {
            return false;
        }
        const auto wantExtents = wantArray->extents();
        const auto haveExtents = haveArray->extents();
        if (wantArray->anyRank()) {
            if (haveArray->anyRank() || haveExtents.size() < wantExtents.size()) {
                return false;
            }
        } else if (haveArray->anyRank() || haveExtents.size() != wantExtents.size()) {
            return false;
        }
        for (size_t i = 0; i < wantExtents.size(); ++i) {
            const std::optional<int64_t> stated = wantExtents[i].evaluate({});
            const std::optional<int64_t> have =
                i < haveExtents.size() ? haveExtents[i].evaluate({}) : std::nullopt;
            if (stated.has_value() && (!have.has_value() || *stated != *have)) {
                return false;
            }
        }
        return true;
    };

    struct Fit {
        generic_template_ptr_t tmpl;
        type_bindings_t bindings;
    };
    std::vector<Fit> fits;
    // Each candidate's refusal, in the order the candidates are read, and the candidates whose
    // parameters took the arguments and whose own `when` is false: the two reports a call that
    // reaches no candidate gets, as the compile-time call makes them (design principles 6.4).
    std::vector<std::string> reasons;
    std::vector<std::string> unmet;
    // A `with` parameter the host gives no value for, when the candidate has no default for it:
    // the compile-time report for a call that leaves it out, kept as (parameter, function).
    std::vector<std::pair<std::string, std::string>> withMissing;
    for (const generic_template_ptr_t &tmpl : candidates) {
        FunctionType *signature = tmpl->funcType;
        const size_t withCount  = signature->withTypesCount();
        const size_t normCount  = signature->normTypesCount();
        std::string reason;
        if (signature->hasRest()) {
            reason = "it takes a 'rest' parameter, and a host call gives a fixed argument list";
        } else if (signature->hasConstas()) {
            reason = "it declares a 'constas' parameter, which only a Camel call gives";
        } else if (withCount != 0) {
            // A host call gives no `with` values: a parameter left out without a default is the
            // compile-time WithArgumentMissing, and one whose default the call would have supplied
            // is named as a value this door cannot give.
            const auto found = defaults_.find(tmpl.get());
            bool noDefault   = false;
            for (size_t i = 0; i < withCount; ++i) {
                const bool hasDefault = found != defaults_.end() && i < found->second.with.size() &&
                                        found->second.with[i].has_value();
                if (!hasDefault) {
                    withMissing.emplace_back(std::string(signature->argNameAt(i)), tmpl->name);
                    noDefault = true;
                }
            }
            reason = noDefault
                         ? std::string("it takes a 'with' parameter the call gives no value for")
                         : std::format(
                               "it takes {} 'with' parameter(s), and a host call gives no 'with' "
                               "values",
                               withCount);
        } else if (normCount != argumentTypes.size()) {
            reason = std::format(
                "it takes {} parameter(s) and {} given",
                normCount,
                argumentTypes.size());
        } else {
            type_bindings_t bindings;
            bool bound = true;
            for (size_t i = 0; i < normCount; ++i) {
                if (argumentTypes[i] == nullptr) {
                    bound  = false;
                    reason = std::format("argument {} has no type", i + 1);
                    break;
                }
                if (!bindTypeVars(signature->normTypeAt(i), argumentTypes[i], bindings)) {
                    reason = std::format(
                        "its parameter {}, '{}', does not take '{}'",
                        i + 1,
                        signature->normTypeAt(i)->toString(),
                        argumentTypes[i]->toString());
                    bound = false;
                    break;
                }
            }
            if (bound) {
                std::vector<std::string> names, open;
                GCT::collectTypeVarsWithoutPlaceholders(signature, names);
                for (const std::string &name : names) {
                    if (findTypeBinding(bindings, name) == nullptr) {
                        open.push_back(name);
                    }
                }
                if (!open.empty()) {
                    reason = std::format(
                        "the type variable(s) {} cannot be determined from the argument types",
                        strutil::join(open, ", ", [](const std::string &n) { return n; }));
                } else {
                    for (size_t i = 0; i < normCount; ++i) {
                        Type *param = substituteTypeVars(signature->normTypeAt(i), bindings);
                        if (containsTypeVar(param)) {
                            reason = std::format(
                                "its parameter {} ('{}') leaves a type variable without a type",
                                i + 1,
                                signature->normTypeAt(i)->toString());
                            break;
                        }
                        if (!enters(param, argumentTypes[i])) {
                            reason = std::format(
                                "with {} its parameter {} is '{}', and the call gives '{}'",
                                typeBindingsToString(bindings),
                                i + 1,
                                param->toString(),
                                argumentTypes[i]->toString());
                            break;
                        }
                    }
                }
            }
            if (reason.empty()) {
                if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
                    // A host call gives no `with` values, as a function value has none: a
                    // condition that reads one cannot be answered here, and a false one makes the
                    // candidate inapplicable.
                    const WhenResult verdict =
                        evaluateWhenCondition(when->condition, signature, bindings, {}, tmpl);
                    if (verdict.fails()) {
                        // The compile-time record keeps the candidate's name and the condition it
                        // wrote, which the report joins; the host call's report lists the same.
                        unmet.push_back(unmetConditionText(std::pair{tmpl->name, when->text}));
                        reason = std::format("when {} does not hold", when->text);
                    } else if (verdict.outcome == WhenOutcome::NeedsWithValue) {
                        reason = std::format(
                            "its 'when' condition reads the 'with' parameter '{}', and a host call "
                            "gives no 'with' values",
                            verdict.subject);
                    } else if (!verdict.holds()) {
                        reportWhenProblem(verdict, tmpl->name, when->condition);
                    }
                }
            }
            if (reason.empty()) {
                fits.push_back(Fit{tmpl, std::move(bindings)});
                reasons.emplace_back();
                continue;
            }
        }
        reasons.push_back(std::move(reason));
    }
    if (fits.empty()) {
        if (!withMissing.empty()) {
            // The compile-time report for a call that gives no value for a `with` parameter.
            std::sort(withMissing.begin(), withMissing.end());
            withMissing.erase(
                std::unique(withMissing.begin(), withMissing.end()),
                withMissing.end());
            diags_->of(SemanticDiag::WithArgumentMissing)
                .atOrigin(declaration->origin())
                .commit(withMissing.front().first, withMissing.front().second);
            throw BuildAbortException();
        }
        if (!unmet.empty()) {
            std::sort(unmet.begin(), unmet.end());
            unmet.erase(std::unique(unmet.begin(), unmet.end()), unmet.end());
            diags_->of(SemanticDiag::WhenConditionUnmet)
                .atOrigin(declaration->origin())
                .commit(
                    entryName,
                    argTypesText,
                    strutil::join(unmet, "; ", [](const std::string &s) { return s; }));
            throw BuildAbortException();
        }
        diags_->of(SemanticDiag::GenericArgumentsMismatch)
            .atOrigin(declaration->origin())
            .commit(
                entryName,
                shownArgs,
                reasons.front(),
                entryName + ": " + candidates.front()->funcType->toString());
        throw BuildAbortException();
    }
    if (fits.size() > 1) {
        std::vector<std::string> also;
        also.reserve(fits.size());
        for (const Fit &fit : fits) {
            also.push_back(describeGenericCandidate(fit.tmpl));
        }
        std::sort(also.begin(), also.end());
        also.erase(std::unique(also.begin(), also.end()), also.end());
        rejectAmbiguousCall(entryName, argTypesText, also, declaration);
        throw BuildAbortException();
    }
    const Fit &fit = fits.front();
    // The instance's own type: the template's with its type parameters substituted, which is what
    // the instance the build makes will have (instantiateGeneric substitutes the same bindings
    // and evaluates the extents the same way; a host call passes no value argument, so no extent
    // value is fixed here).
    out.instanceType = substituteFunctionType(fit.tmpl->funcType, fit.bindings);
    if (out.instanceType == nullptr) {
        out.instanceType = fit.tmpl->funcType;
    } else {
        out.instanceType =
            static_cast<FunctionType *>(substituteExtentValues(out.instanceType, {}));
    }
    out.instanceKey = instanceKeyOf(fit.tmpl, fit.bindings, nullptr);
    out.resolved    = true;
    return out;
}

// ---- A generic rule where a rule is expected (rewrite design 2 (second version) 8.5) ----

std::vector<RuleCaptureRef> Builder::ruleCapturesOf(
    const std::vector<generic_template_ptr_t> &templates,
    const std::vector<compile_graph_ptr_t> &graphs) {
    std::vector<RuleCaptureRef> captures;
    std::unordered_set<node_handle_t> seenValues;
    std::unordered_set<const void *> seenTemplates;
    std::unordered_set<const void *> seenGraphs;

    // A value the templates read: a module top-level value, recorded once under the declaration
    // identity (module key, name) the rule value's captures answer.
    const auto addValue = [&](node_handle_t node) {
        if (node == nullptr || !seenValues.insert(node).second) {
            return;
        }
        const auto found = program_->topLevelValues_.find(node);
        if (found == program_->topLevelValues_.end()) {
            return;
        }
        const TopLevelValue &value = found->second;
        captures.push_back(
            RuleCaptureRef{context_->moduleIdentity(*value.module), value.name, node});
    };

    // A body that names a rule in a rule set literal (`rewrite<[other]>`) reads the rule value of
    // that name: it is a top-level value of the declaration's module, and the graph the condition
    // is built as reads and captures it. The walk takes the name to the rule's graphs above; the
    // value those graphs are gathered under is one the walk records too. Only a value of the rule
    // kind is taken, so a function name the walk reaches the same way (its graph) stays a call by
    // name and no capture.
    const auto addRuleValue = [&](const GenericTemplate &scope, const std::string &name) {
        if (scope.module == nullptr) {
            return;
        }
        if (module_.get() == scope.module.get()) {
            (void)buildTopLevelValueNamed(name);
        }
        for (const auto &[node, value] : program_->topLevelValues_) {
            if (value.module == scope.module.get() && value.name == name &&
                ruleValueKind(nodeTypeOf(node))) {
                addValue(node);
                return;
            }
        }
    };

    std::function<
        void(const GCT::Node *, const GenericTemplate &, std::unordered_set<std::string> &)>
        walkBody;
    std::function<void(const compile_graph_ptr_t &, const GenericTemplate &)> walkGraph;
    std::function<void(const generic_template_ptr_t &)> walkTemplate;

    // A function the body names: what it reads is a read of the declaration. A body already
    // built has its captures (and what it read through other functions is among them); one still
    // to be built is built here, as a call of it would, so that its own reads are its capture
    // list. A graph the builder cannot build that way is walked from its construction node.
    walkGraph = [&](const compile_graph_ptr_t &graph, const GenericTemplate &scope) {
        if (graph == nullptr || !seenGraphs.insert(graph.get()).second) {
            return;
        }
        const auto collectCaptured = [&]() {
            const auto captured = capturedValues_.find(graph.get());
            if (captured != capturedValues_.end()) {
                for (const CapturedValue &value : captured->second) {
                    addValue(value.origin);
                }
            }
        };
        if (capturedValues_.contains(graph.get())) {
            collectCaptured();
            return;
        }
        if (program_->topLevelFunctions_.contains(graph.get())) {
            ensureFunctionBuilt(graph);
            collectCaptured();
            return;
        }
        const auto gct = graphGctOf_.find(graph.get());
        if (gct == graphGctOf_.end() || gct->second == nullptr) {
            return;
        }
        // The body is still not built: walk its construction node in the scopes its declaration
        // named (the declaration's own module scopes, the caller's being the same module).
        std::unordered_set<std::string> bound;
        walkBody(gct->second, scope, bound);
    };

    walkTemplate = [&](const generic_template_ptr_t &template_) {
        if (template_ == nullptr || !seenTemplates.insert(template_.get()).second) {
            return;
        }
        std::unordered_set<std::string> bound;
        walkBody(template_->func, *template_, bound);
    };

    // The name a body reads as a value of the declaration: a top-level value (the capture) or a
    // function or generic (walked in turn). A name the declaration's scopes do not hold is no
    // capture: an operator, a built-in or a name the walk has already taken off as local.
    const auto resolveName = [&](const std::string &name, const GenericTemplate &scope) {
        if (name.empty()) {
            return;
        }
        if (scope.nodeScope != nullptr) {
            const auto node = scope.nodeScope->get(name);
            if (node.has_value() && *node != nullptr) {
                addValue(*node);
                return;
            }
        }
        // A top-level value the declaration reads before the value's own declaration is built:
        // build it here, as a later read of it would, so the rule's capture names it and the
        // call's input keeps the rule after the value it reads.
        if (scope.module != nullptr && currentModuleUnit() != nullptr &&
            currentModuleUnit()->module == scope.module && buildTopLevelValueNamed(name)) {
            if (scope.nodeScope != nullptr) {
                if (const auto node = scope.nodeScope->get(name);
                    node.has_value() && *node != nullptr) {
                    addValue(*node);
                    return;
                }
            }
        }
        if (scope.graphScope != nullptr) {
            const auto set = scope.graphScope->get(name);
            if (set.has_value() && *set != nullptr) {
                for (const compile_graph_ptr_t &graph : **set) {
                    walkGraph(graph, scope);
                }
                addRuleValue(scope, name);
                return;
            }
        }
        if (scope.decoratedScope != nullptr) {
            const auto graph = scope.decoratedScope->get(name);
            if (graph.has_value() && *graph != nullptr) {
                walkGraph(*graph, scope);
                return;
            }
        }
        if (scope.templateScope != nullptr) {
            const auto ref = scope.templateScope->get(name);
            if (ref.has_value() && *ref) {
                for (const generic_template_ptr_t &generic : *(*ref).group()) {
                    walkTemplate(generic);
                }
                return;
            }
        }
        // A name the declaration's module imports rather than declares: the entity the import
        // names in this program. A top-level value is the declaring module's node, so the
        // capture is the declaration identity the condition's capture port answers; a function
        // or generic is walked as a same-module one is.
        if (scope.module != nullptr) {
            using camel::core::module::detail::EntityAccess;
            const auto imported = exports().importedEntity(
                *scope.module,
                Reference(name),
                camel::core::module::ImportLayer::Named);
            if (imported.has_value()) {
                if (EntityAccess::isNode(*imported)) {
                    ExportedValue &value =
                        *static_cast<ExportedValue *>(EntityAccess::node(*imported));
                    const node_handle_t node = exportedValueNode(value);
                    if (node != nullptr && program_->topLevelValues_.contains(node)) {
                        addValue(node);
                        return;
                    }
                } else if (EntityAccess::isGenericTemplate(*imported)) {
                    for (const generic_template_ptr_t &generic : girTemplatesOfEntity(*imported)) {
                        walkTemplate(generic);
                    }
                    return;
                } else if (EntityAccess::isGraphSet(*imported)) {
                    const auto graphs = asCompileGraphSet(EntityAccess::graphSet(*imported));
                    for (const compile_graph_ptr_t &graph : *graphs) {
                        walkGraph(graph, scope);
                    }
                    return;
                } else if (EntityAccess::isDecoratedGraph(*imported)) {
                    walkGraph(asCompileGraph(EntityAccess::decoratedGraph(*imported)), scope);
                    return;
                }
            }
        }
    };

    walkBody = [&](const GCT::Node *node,
                   const GenericTemplate &scope,
                   std::unordered_set<std::string> &bound) {
        if (node == nullptr) {
            return;
        }
        switch (node->type()) {
        case GCT::NodeKind::DREF: {
            // A name the compiler made for an operator it knows by id is no read of the
            // declaration; a built-in operator's name is no value either.
            if (const GCT::Tree *tree = GCT::Tree::of(node);
                tree != nullptr && tree->operRefOf(node).has_value()) {
                return;
            }
            const std::string &name = node->name();
            if (name.empty() || name == "_" || name.starts_with("__") || bound.contains(name)) {
                return;
            }
            resolveName(name, scope);
            return;
        }
        case GCT::NodeKind::FUNC: {
            // A function of the body: its parameters and its own name are names it binds, and
            // what it reads of the declaration is read by the declaration too.
            std::unordered_set<std::string> inner = bound;
            if (node->size() > 0 && node->at(0) != nullptr) {
                if (const auto *funcType = asFunctionType(node->at(0)->dataType())) {
                    for (size_t i = 0; i < funcType->argNamesCount(); ++i) {
                        inner.insert(std::string(funcType->argNameAt(i)));
                    }
                }
            }
            if (!node->name().empty()) {
                inner.insert(node->name());
            }
            for (size_t i = 1; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::NREF:
        case GCT::NodeKind::VARI: {
            std::unordered_set<std::string> inner = bound;
            // NREF names the binding it makes; VARI is a variable read and has no name payload.
            if (node->type() == GCT::NodeKind::NREF && !node->name().empty()) {
                inner.insert(node->name());
            }
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::CASE: {
            std::unordered_set<std::string> inner = bound;
            // An enum case keeps its label and fields in its own payload, not the bound name.
            if (node->caseType() == GCT::CaseType::Enum) {
                const auto &variant = node->enumCase();
                for (size_t i = 0; i < variant.count; ++i) {
                    if (variant.bindings != nullptr && variant.bindings[i] != nullptr &&
                        !variant.bindings[i]->empty()) {
                        inner.insert(*variant.bindings[i]);
                    }
                }
            } else if (!node->binding().empty()) {
                inner.insert(node->binding());
            }
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::EACH:
        case GCT::NodeKind::COMPREHENSION: {
            // The iteration space is read outside the round's names; the condition, the body and
            // the key read them.
            const GCT::Node *space = node->eachSpace();
            if (space != nullptr) {
                walkBody(space, scope, bound);
            }
            std::unordered_set<std::string> inner = bound;
            for (size_t i = 0; i < node->eachNameCount(); ++i) {
                inner.insert(node->eachElementName(i));
            }
            for (size_t i = 0; i < node->size(); ++i) {
                if (node->at(i) != space) {
                    walkBody(node->at(i), scope, inner);
                }
            }
            return;
        }
        case GCT::NodeKind::LOOP: {
            std::unordered_set<std::string> inner = bound;
            for (size_t j = 0; j < node->loopStateCount(); ++j) {
                inner.insert(node->loopStateName(j));
            }
            for (size_t i = 0; i < node->loopElementCount(); ++i) {
                inner.insert(node->loopElementName(i));
            }
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::SFOR: {
            std::unordered_set<std::string> inner = bound;
            inner.insert(node->staticForValueName());
            inner.insert(node->staticForTypeName());
            inner.insert(node->staticForTagsName());
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::SLOOP: {
            std::unordered_set<std::string> inner = bound;
            for (size_t j = 0; j < node->staticLoopStateCount(); ++j) {
                inner.insert(node->staticLoopStateName(j));
            }
            inner.insert(node->staticLoopValueName());
            inner.insert(node->staticLoopTypeName());
            inner.insert(node->staticLoopTagsName());
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, inner);
            }
            return;
        }
        case GCT::NodeKind::DATA: {
            // A rule set a body hands a call as a value (`p->rewrite<[other]>`): the front end
            // writes the set as data whose elements are the names of the rules. The graph the
            // condition is built as reads the rule value of each name -- a top-level value of the
            // declaration's module -- so the walk resolves each name as it resolves a name the
            // body reads. A name a local binds, or one the compiler made, is no read of the
            // declaration.
            std::function<void(const data_ptr_t &)> walkData;
            walkData = [&](const data_ptr_t &data) {
                if (data == nullptr) {
                    return;
                }
                if (const auto ref = std::dynamic_pointer_cast<RefData>(data)) {
                    const std::string &name = ref->ref();
                    if (!name.empty() && name != "_" && !name.starts_with("__") &&
                        !std::isdigit(static_cast<unsigned char>(name.front())) &&
                        name.front() != '$' && !bound.contains(name)) {
                        resolveName(name, scope);
                    }
                    return;
                }
                if (const auto array = std::dynamic_pointer_cast<ArrayData>(data)) {
                    for (const data_ptr_t &item : array->raw()) {
                        walkData(item);
                    }
                    return;
                }
                if (const auto tuple = std::dynamic_pointer_cast<TupleData>(data)) {
                    for (const data_ptr_t &item : tuple->raw()) {
                        walkData(item);
                    }
                    return;
                }
                if (const auto object = std::dynamic_pointer_cast<StructData>(data)) {
                    for (const auto &[field, value] : object->raw()) {
                        (void)field;
                        walkData(value);
                    }
                    return;
                }
            };
            walkData(node->data());
            return;
        }
        default: {
            for (size_t i = 0; i < node->size(); ++i) {
                walkBody(node->at(i), scope, bound);
            }
            return;
        }
        }
    };

    for (const generic_template_ptr_t &template_ : templates) {
        walkTemplate(template_);
    }
    // A side that is a graph rather than a template was built when the rule's value was made,
    // so what it reads is its own capture list.
    for (const compile_graph_ptr_t &graph : graphs) {
        if (graph == nullptr) {
            continue;
        }
        const auto captured = capturedValues_.find(graph.get());
        if (captured == capturedValues_.end()) {
            continue;
        }
        for (const CapturedValue &value : captured->second) {
            addValue(value.origin);
        }
    }
    return captures;
}

void Builder::settleGenericRuleMaker(
    std::vector<Argument> &normInputs, type_vec_t &normTypes, const GCT::node_ptr_t &call) {
    // `__rule_generic(name, two_way, needs, consts, <the sides>[, <the with values>])`, what the
    // front end writes for a rule that is instantiated: one whose head declares type parameters,
    // and one that declares `with` parameters. The sides are the rule's own generic functions
    // (`name__lhs`, `name__rhs`, and `name__when` when it has a condition); each `with` parameter
    // follows them as the value it is bound to, in the order the declaration writes them, so the
    // rule value is a `Rule` of the values it was bound to and the instance is the one for the
    // type arguments and those values together (design principles 7.4, 7.5).
    constexpr size_t kFixed = 4;
    if (normInputs.size() <= kFixed) {
        return;
    }
    // The sides are the rule's functions. A generic rule's are all templates (`genericDrefs_`); a
    // rule whose head declares no type parameter and whose right side reads a matched `const`
    // parameter under a `static` step has its left side and condition as graphs and its right side
    // as a template. A template argument is a side; a graph argument is a side only while the sides
    // are being read (no `with` value is a graph side).
    std::vector<generic_template_ptr_t> sides;
    std::vector<compile_graph_ptr_t> graphs;
    size_t firstValue = kFixed;
    bool mixedForm    = false;
    for (; firstValue < normInputs.size() && sides.size() < 3; ++firstValue) {
        const auto found = genericDrefs_.find(normInputs[firstValue].node);
        if (found != genericDrefs_.end()) {
            sides.push_back(found->second.one());
            graphs.push_back(nullptr);
            continue;
        }
        if (sides.empty()) {
            mixedForm = true;
        }
        if (!mixedForm) {
            // All sides are templates: a non-template argument is the first `with` value.
            break;
        }
        compile_graph_ptr_t graph = functionValueGraphOf(normInputs[firstValue].node);
        if (graph == nullptr) {
            break;
        }
        sides.push_back(nullptr);
        graphs.push_back(std::move(graph));
    }
    if (sides.size() < 2 || sides.size() > 3) {
        return;
    }
    bool allTemplates = true;
    bool mixed        = true;
    for (size_t i = 0; i < sides.size(); ++i) {
        allTemplates = allTemplates && sides[i] != nullptr;
        mixed        = mixed && (i == 1 ? sides[i] != nullptr : sides[i] == nullptr);
    }
    if (!allTemplates && !mixed) {
        return;
    }
    const size_t withCount = normInputs.size() - firstValue;
    std::vector<std::string> withParams;
    std::vector<std::string> typeParams;
    if (allTemplates) {
        withParams = constasParameterNames(sides.front(), withCount);
        if (withParams.size() != withCount) {
            // The values the maker was given are not the ones the rule's functions declare: the
            // resolution of the call reports the argument list, as it does for any other argument.
            return;
        }
        typeParams = typeParameterNames(sides[0]);
    } else {
        // A mixed rule declares neither type parameters nor `with` parameters: with either, its
        // left side and condition would be templates too.
        if (withCount != 0 || !typeParameterNames(sides[1]).empty()) {
            return;
        }
    }
    // The rule's name as the declaration wrote it: the maker's first argument.
    std::string name = ruleMakerName(normInputs[0].node);
    if (name.empty()) {
        return;
    }
    const std::string ruleName = name;
    // The module the rule is declared in: the home table of the values its instances make.
    std::string moduleKey;
    if (module_ != nullptr) {
        moduleKey = context_->moduleIdentity(*module_);
    } else if (currentUnit() != nullptr && currentUnit()->module != nullptr) {
        moduleKey = context_->moduleIdentity(*currentUnit()->module);
    }
    // The declaration registered the rule's entry when the module was declared
    // (`registerDeclaredRules`): the entry, with the head, the sides and the family fact of the
    // declaration, is there for a cold build and a cache hit alike. The maker names the rule by
    // the module key and the name the declaration writes, and the rule value resolves them in the
    // program that runs it (`genericRuleKernel`), so nothing of the rule table enters the graph. A
    // rule no declaration names is registered here, as it always was; a program writes every rule
    // it makes as a top-level declaration, so no cached body takes this path.
    if (genericRuleEntryOfDeclared(*context_, moduleKey, ruleName) == nullptr) {
        const uint64_t ruleId = allTemplates ? registerGenericRule(
                                                   *context_,
                                                   static_cast<void *>(this),
                                                   name,
                                                   std::move(typeParams),
                                                   std::move(withParams),
                                                   sides[0],
                                                   sides[1],
                                                   sides.size() == 3 ? sides[2] : nullptr,
                                                   true,
                                                   true,
                                                   true,
                                                   moduleKey)
                                             : registerGenericRule(
                                                   *context_,
                                                   static_cast<void *>(this),
                                                   name,
                                                   std::move(typeParams),
                                                   {},
                                                   graphs[0],
                                                   sides[1],
                                                   sides.size() == 3 ? graphs[2] : nullptr,
                                                   false,
                                                   true,
                                                   false,
                                                   moduleKey);
        if (GenericRuleEntry *entry = genericRuleEntry(*context_, ruleId); entry != nullptr) {
            // Where the rule is written: a report about its condition points here from wherever the
            // instance that revealed the effect is made.
            entry->where = call->origin();
            // The family fact was read from the module's construction tree before its body was
            // built, so the entry already knows its rule set when a use in the same body
            // instantiates it.
            entry->ruleSet = currentUnit()->declaresRuleSet;
        }
    }
    // The module key, a fact of the declaration and not of the program: the maker keeps the rule
    // value's name (its first argument) and the key of the module that declares it, and the rule
    // value resolves the pair against the table of the program it runs in.
    const data_ptr_t moduleValue   = tt::as_shared<Data>(std::make_shared<StringData>(moduleKey));
    const node_handle_t moduleNode = currGraph_->addStaticDataNode(moduleValue);
    rememberConstant(moduleNode, moduleValue);
    registerNodeOrigin(context_, moduleNode, call, "gir.rule.generic");
    // The rule value keeps the name of its module and the values it was bound to, and the maker is
    // called with them: what a rule that is instantiated holds is not a function of the program
    // being built, so nothing of the declaration enters this graph but those (design principles
    // 7.5; the rule on generic-rule-instantiation).
    std::vector<Argument> values(
        normInputs.begin() + static_cast<ptrdiff_t>(firstValue),
        normInputs.end());
    std::vector<Type *> valueTypes(
        normTypes.begin() + static_cast<ptrdiff_t>(firstValue),
        normTypes.end());
    normInputs.resize(kFixed + 1 + values.size());
    normInputs[kFixed] = Argument{moduleNode, call, std::nullopt};
    for (size_t i = 0; i < values.size(); ++i) {
        normInputs[kFixed + 1 + i] = values[i];
    }
    normTypes.resize(kFixed + 1 + valueTypes.size());
    normTypes[kFixed] = Type::String();
    for (size_t i = 0; i < valueTypes.size(); ++i) {
        normTypes[kFixed + 1 + i] = valueTypes[i];
    }
    // The top-level values the rule's templates read in their bodies: the rule value carries them
    // so that a condition made for an instance is closed over them. The maker takes each as
    // (module key, name, value); the value is an input of the call, so a rule is built after what
    // it reads.
    for (const RuleCaptureRef &capture : ruleCapturesOf(sides, graphs)) {
        const node_handle_t captureValueNode = captureInto(currGraph_, capture.value, capture.name);
        const data_ptr_t captureModuleValue =
            tt::as_shared<Data>(std::make_shared<StringData>(capture.module));
        const node_handle_t captureModuleNode = currGraph_->addStaticDataNode(captureModuleValue);
        rememberConstant(captureModuleNode, captureModuleValue);
        registerNodeOrigin(context_, captureModuleNode, call, "gir.rule.generic");
        const data_ptr_t captureNameValue =
            tt::as_shared<Data>(std::make_shared<StringData>(capture.name));
        const node_handle_t captureNameNode = currGraph_->addStaticDataNode(captureNameValue);
        rememberConstant(captureNameNode, captureNameValue);
        registerNodeOrigin(context_, captureNameNode, call, "gir.rule.generic");
        normInputs.push_back(Argument{captureModuleNode, call, std::nullopt});
        normTypes.push_back(Type::String());
        normInputs.push_back(Argument{captureNameNode, call, std::nullopt});
        normTypes.push_back(Type::String());
        normInputs.push_back(Argument{captureValueNode, call, std::nullopt});
        normTypes.push_back(nodeTypeOf(captureValueNode));
    }
}

// ---- A rule whose head declares no type parameters, where a rule is expected ----

void Builder::settleRuleMaker(
    std::vector<Argument> &normInputs, type_vec_t &normTypes, const GCT::node_ptr_t &call) {
    // `__rule('name', two_way, needs, consts, <the sides>)`: the sides are ordinary functions, so
    // they have values and the maker keeps them -- the rule value is an ordinary rule, id 0, and
    // the rewrite engines go on reading it as they did. What is added here is a fact for the
    // *transforms*: the rule's two graphs are registered in the table of rule templates, with no
    // type parameters and the one instance the declaration already is, so a transform that picks
    // between the laws of a key can find a law whose parameter types name a type
    // (`jvp_float_from_int(x: int)`) instead of only the generic ones.
    constexpr size_t kFixed = 4; // name, two_way, needs, consts
    if (normInputs.size() < kFixed + 2 || normInputs.size() > kFixed + 3) {
        return;
    }
    // An action rule's maker hands one more argument after its sides: a Bool saying the right side
    // is a block over the draft (`graph-editing README 16`). The block is not a pattern a
    // transform reads, and the rule is no template: its maker registers nothing here.
    if (normInputs.size() == kFixed + 3 && normTypes.size() == normInputs.size() &&
        normTypes.back() != nullptr && normTypes.back()->code() == TypeCode::Bool) {
        return;
    }
    std::vector<compile_graph_ptr_t> sides;
    for (size_t i = kFixed; i < normInputs.size(); ++i) {
        compile_graph_ptr_t graph = functionValueGraphOf(normInputs[i].node);
        if (graph == nullptr) {
            // A side that is not a function value of this program: a generic rule's side is a
            // template and has none, and its own maker registered it.
            return;
        }
        sides.push_back(std::move(graph));
    }
    if (sides.size() < 2) {
        return;
    }
    // The rule's name as the declaration wrote it: the maker's first argument.
    std::string name = ruleMakerName(normInputs[0].node);
    if (name.empty()) {
        return;
    }
    const std::string ruleName = name;
    std::string moduleKey;
    if (module_ != nullptr) {
        moduleKey = context_->moduleIdentity(*module_);
    } else if (currentUnit() != nullptr && currentUnit()->module != nullptr) {
        moduleKey = context_->moduleIdentity(*currentUnit()->module);
    }
    // The head of the declaration, resolved as the index and the record read it: the entry is
    // registered with its head known, the same in every program that loads the module. A rule the
    // body makes is in no declaration and has no head to know.
    const camel::core::RuleObject *declaredRule =
        currentUnit() != nullptr ? resolvedRuleHeadOf(*currentUnit(), ruleName) : nullptr;
    GenericRuleHead head;
    const GenericRuleHead *headFacts = nullptr;
    if (declaredRule != nullptr) {
        head.head  = declaredRule->head;
        head.arity = declaredRule->arity;
        head.operatorHead =
            camel::core::overloadableOperatorGroup(declaredRule->head, declaredRule->arity)
                .has_value();
        head.operatorUris = declaredRule->lhsOperatorUris;
        head.packSite     = declaredRule->packSite;
        headFacts         = &head;
    }
    const uint64_t ruleId = registerMonomorphicRule(
        *context_,
        static_cast<void *>(this),
        std::move(name),
        sides[0],
        sides[1],
        sides.size() == 3 ? sides[2] : nullptr,
        moduleKey,
        headFacts);
    if (ModuleUnit *unit = currentUnit(); unit != nullptr) {
        if (GenericRuleEntry *entry = genericRuleEntry(*context_, ruleId); entry != nullptr) {
            entry->where   = call->origin();
            entry->ruleSet = unit->declaresRuleSet;
        }
    }
}

// ---- A generic fact, asked for by its own query (rewrite design 7.5) ----

void Builder::settleGenericFactMaker(
    std::vector<Argument> &normInputs, type_vec_t &normTypes, const GCT::node_ptr_t &call) {
    // `__fact(name, <the fact's type parameters>, <its functions>, withCount, <with arguments>,
    // <queried nodes>, <case triples>)`, what the front end writes for a `fact` declaration. A
    // fact whose head declares type parameters is one fact per type argument (design principles
    // 7.5): the functions it is made of are templates and have no value of their own, so the
    // instances of the fact this call stands for are built here, from the instance of the fact's
    // query -- the type arguments are the ones that instance was resolved with, the ones written
    // at the query (`range::<int>(n)`), which is the channel rules and facts share (design
    // principles 7.9) and the only channel a caller that holds a node has. A query whose arguments
    // fix none of them is reported here and asks for them. They are part of what the fact is: two
    // instances at two types are two facts, and the written arguments name it (`range<int>`).
    constexpr size_t kTypes   = 1;
    constexpr size_t kInitial = 2;
    if (normInputs.size() <= kInitial) {
        return;
    }
    // The fact's functions, as the front end named them: every argument of the call that is one is
    // generic, and each is instantiated at the types the query was resolved with. They are not all
    // of them leading -- the `with` count, the `with` values and the queried nodes sit between the
    // fact's clauses and its cases (`__fact('range', 'int', initial, join, ..., 0, n, case0,
    // case0_fact, ...)`, modules/rewrite/fact.h), and a generic function left uninstantiated in an
    // argument position is a function value the operator cannot take.
    std::vector<size_t> at;
    std::vector<generic_template_ptr_t> made;
    for (size_t i = kInitial; i < normInputs.size(); ++i) {
        const auto found = genericDrefs_.find(normInputs[i].node);
        if (found == genericDrefs_.end()) {
            continue;
        }
        at.push_back(i);
        made.push_back(found->second.one());
    }
    if (made.empty()) {
        // A fact whose head declares no type parameters is the value its functions already are.
        return;
    }
    const std::vector<std::string> names = typeParameterNames(made.front());
    if (names.empty()) {
        return;
    }
    // The fact's name, as a reader writes it: the functions the declaration becomes are its name
    // with a suffix (`range__initial`, `range__case0_fact`).
    std::string factName = made.front()->name;
    if (const size_t scope = factName.rfind("::"); scope != std::string::npos) {
        factName = factName.substr(scope + 2);
    }
    if (const size_t side = factName.rfind("__"); side != std::string::npos) {
        factName.resize(side);
    }
    type_bindings_t bindings;
    std::string arguments;
    std::string declared;
    for (const std::string &one : names) {
        declared += (declared.empty() ? "" : ", ") + one;
        Type *bound = findTypeBinding(typeBindings_, one);
        if (bound == nullptr || containsTypeVar(bound)) {
            // A type the query does not fix is no instance of the fact: the type arguments of a
            // fact whose head declares type parameters are the ones its query was resolved with,
            // and a query whose arguments fix none of them has to write them
            // (`range::<int>(n)`) -- the same answer any generic call gives, and this is where
            // the instance the query asked for is built.
            diags_->of(SemanticDiag::GenericArgumentsMismatch)
                .atOrigin(call->origin())
                .commit(
                    factName,
                    declared,
                    "the type variable(s) " + one +
                        " cannot be determined from the arguments or expected result; give an "
                        "expected type or explicit " +
                        factName + "::<...> type arguments",
                    factName + "::<" + declared + ">");
            throw BuildAbortException();
        }
        bindings.emplace_back(one, bound);
        arguments += (arguments.empty() ? "" : ", ") + bound->toString();
    }
    for (size_t i = 0; i < made.size(); ++i) {
        const compile_graph_ptr_t instance = instantiateGeneric(made[i], bindings, {}, {}, call);
        if (instance == nullptr) {
            return; // the instance reported its own reason, at the declaration
        }
        normInputs[at[i]] = Argument{createFuncDataNode(instance, true, false), call, std::nullopt};
        normTypes[at[i]]  = valueTypeOf(nodeTypeOf(normInputs[at[i]].node));
    }
    // What the type arguments are: the fact's key reads them, and the engine makes one fact per
    // key (`buildDefinition`), so the instances of two types never share a value or a kind.
    const data_ptr_t written      = tt::as_shared<Data>(std::make_shared<StringData>(arguments));
    const node_handle_t typesNode = currGraph_->addStaticDataNode(written);
    rememberConstant(typesNode, written);
    registerNodeOrigin(context_, typesNode, call, "gir.fact.types");
    normInputs[kTypes] = Argument{typesNode, call, std::nullopt};
    normTypes[kTypes]  = Type::String();
}

bool Builder::instantiateRuleTemplates(
    const GenericRuleEntry &entry, const std::vector<Type *> &types, const RuleWithArguments &with,
    const StaticBindings &boundValues, bool baseOnly, compile_graph_ptr_t &lhs,
    compile_graph_ptr_t &rhs, compile_graph_ptr_t &when, std::string &why) {
    // A side is a template (`GenericTemplate`) or the graph the declaration already built
    // (`DraftGraphBuilder`). A generic rule's sides are all templates; an ordinary rule's sides are
    // all graphs; a rule whose right side reads a matched `const` parameter under a `static` step
    // has its left side and condition as graphs and its right side as a template.
    const auto lhsTemplate =
        entry.lhsTemplate ? std::static_pointer_cast<GenericTemplate>(entry.lhs) : nullptr;
    const auto rhsTemplate =
        entry.rhsTemplate ? std::static_pointer_cast<GenericTemplate>(entry.rhs) : nullptr;
    const auto whenTemplate =
        entry.whenTemplate ? std::static_pointer_cast<GenericTemplate>(entry.when) : nullptr;
    const compile_graph_ptr_t lhsGraph =
        entry.lhsTemplate ? nullptr : std::static_pointer_cast<DraftGraphBuilder>(entry.lhs);
    const compile_graph_ptr_t rhsGraph =
        entry.rhsTemplate ? nullptr : std::static_pointer_cast<DraftGraphBuilder>(entry.rhs);
    const compile_graph_ptr_t whenGraph =
        entry.whenTemplate ? nullptr : std::static_pointer_cast<DraftGraphBuilder>(entry.when);
    GUARD(
        (lhsTemplate != nullptr || lhsGraph != nullptr) &&
            (rhsTemplate != nullptr || rhsGraph != nullptr),
        "A rule has two sides.");
    if (entry.typeParams.size() != types.size()) {
        why = std::format(
            "it takes {} type parameter(s), and it was asked for {}",
            entry.typeParams.size(),
            types.size());
        return false;
    }
    type_bindings_t bindings;
    for (size_t i = 0; i < entry.typeParams.size(); ++i) {
        bindings.push_back({entry.typeParams[i], types[i]});
    }
    // The values the rule value carries are the `constas` parameters of every function of the
    // declaration -- one per `with` parameter, in the order the declaration writes them -- and the
    // instance reads each from a static slot (design principles 7.4, 7.5). They are part of the
    // instance key, and an integer one is an extent the declaration's types may use.
    FunctionType *templateSignature =
        lhsTemplate != nullptr ? lhsTemplate->funcType
                               : (rhsTemplate != nullptr ? rhsTemplate->funcType : nullptr);
    ConstasValues constas;
    ExtentValues extents;
    if (!entry.withParams.empty()) {
        if (with.size() != entry.withParams.size()) {
            why = std::format(
                "it takes {} `with` parameter(s), and it was asked for {}",
                entry.withParams.size(),
                with.size());
            return false;
        }
        if (templateSignature == nullptr) {
            why = "its `with` parameters are read by a side this build has no template for";
            return false;
        }
        size_t at = 0;
        for (size_t i = 0; i < templateSignature->normTypesCount() && at < with.size(); ++i) {
            if (!templateSignature->normIsConstasAt(i)) {
                continue;
            }
            const data_ptr_t bound = with[at];
            ConstasValue value;
            value.type      = templateSignature->normTypeAt(i);
            value.valueType = bound != nullptr ? bound->type() : nullptr;
            // The declaration's own value stays as the rule value holds it: what the instance does
            // with the constant -- putting it in its parameter's type -- is the instance's own.
            value.data                    = bound != nullptr ? bound->clone() : nullptr;
            constas[entry.withParams[at]] = std::move(value);
            if (bound != nullptr) {
                if (const auto extent = constasExtentOf(bound); extent.has_value()) {
                    extents[entry.withParams[at]] = *extent;
                }
            }
            ++at;
        }
    }
    // The values the left side matched for the `const` parameters the right side reads at build
    // time: each is a `constas` value of the right side's template, in the order the declaration
    // writes them. A `static loop`/`static for` whose bound is one of these is unrolled here, and a
    // `static` call over it is computed, through the same evaluator an ordinary marked step takes.
    if (!entry.boundParams.empty() && !baseOnly) {
        if (rhsTemplate == nullptr || rhsTemplate->funcType == nullptr) {
            why = "its right side is not a template this build can instantiate with the matched "
                  "values";
            return false;
        }
        for (const std::string &boundName : entry.boundParams) {
            const data_ptr_t bound = [&]() -> data_ptr_t {
                for (const StaticBinding &binding : boundValues) {
                    if (binding.name == boundName) {
                        return binding.value;
                    }
                }
                return nullptr;
            }();
            if (bound == nullptr) {
                why = std::format(
                    "its right side reads the matched constant '{}' at build time, and no value "
                    "was given for it",
                    boundName);
                return false;
            }
            Type *declared                = nullptr;
            const FunctionType *signature = rhsTemplate->funcType;
            const size_t withCount        = signature->withTypesCount();
            for (size_t i = 0; i < signature->normTypesCount(); ++i) {
                if (signature->normIsConstasAt(i) &&
                    std::string(signature->argNameAt(withCount + i)) == boundName) {
                    declared = signature->normTypeAt(i);
                    break;
                }
            }
            ConstasValue value;
            value.type         = declared;
            value.valueType    = bound->type();
            value.data         = bound->clone();
            constas[boundName] = std::move(value);
            if (const auto extent = constasExtentOf(bound); extent.has_value()) {
                extents[boundName] = *extent;
            }
        }
    }
    // The instance is built where the rule was declared: the templates are the ones the declaring
    // builder holds, and its own scopes and module answer for the body. That builder's build
    // finished long ago -- the rule is instantiated where the rule is applied, which is a pass
    // running later -- so the state a body build needs is entered again for the module the rule
    // belongs to (the same state a top-level declaration of it is built in). What a body says when
    // it does not compile for these types stays out of the program (the rule on
    // generic-rule-instantiation-set-and-predicate), and `why` is all that is kept of the attempt.
    std::string said;
    const GCT::node_ptr_t origin =
        lhsTemplate != nullptr ? lhsTemplate->func
                               : (rhsTemplate != nullptr ? rhsTemplate->func : GCT::node_ptr_t{});
    const camel::core::module::module_ptr_t declModule =
        lhsTemplate != nullptr ? lhsTemplate->module : rhsTemplate->module;
    const bool inModule = this->inModule(declModule, [&](Builder &in) {
        SpeculativeInstantiation quiet(in);
        lhs  = lhsTemplate != nullptr
                   ? in.instantiateGeneric(lhsTemplate, bindings, extents, constas, origin)
                   : lhsGraph;
        rhs  = lhs != nullptr ? (baseOnly ? lhs
                                          : (rhsTemplate != nullptr ? in.instantiateGeneric(
                                                                          rhsTemplate,
                                                                          bindings,
                                                                          extents,
                                                                          constas,
                                                                          origin)
                                                                    : rhsGraph))
                              : nullptr;
        when = lhs != nullptr && rhs != nullptr
                   ? (whenTemplate != nullptr
                          ? in.instantiateGeneric(whenTemplate, bindings, extents, constas, origin)
                          : whenGraph)
                   : nullptr;
        // What the bodies said, read while the scope still holds it: it is the reason the attempt
        // is remembered by, and nobody hears it where it was said.
        said = quiet.reason();
        quiet.close();
    });
    if (!inModule) {
        lhs = rhs = when = nullptr;
        why              = "the module that declared it is not in this builder any more";
        return false;
    }
    if (lhs == nullptr || rhs == nullptr) {
        lhs = rhs = when = nullptr;
        // Why the instance cannot be made is what the body said, and the maker's own phrase only
        // stands when it said nothing: `i32` has `+` and `-`, and a rule whose literal does not
        // fit the type is not one whose pattern has no operator there (
        // on `literal-inside-a-generic-body`, and on
        // `generic-rule-instantiation-set-and-predicate`, §3).
        why = said.empty() ? "the pattern has no operator for this type" : said;
        return false;
    }
    if (whenTemplate != nullptr && when == nullptr) {
        lhs = rhs = when = nullptr;
        why              = said.empty() ? "the condition has no operator for this type" : said;
        return false;
    }
    // A rule's two sides are two writings of one value, so an ordinary rule's sides answer one
    // result type. A generic rule's sides are templates with no written result and their bodies
    // are read only at an instance, so the first tuple that gives both results a type is where the
    // declaration's requirement can be read. A rule set's sides answer the transform's value and
    // its derivative, two types by design (`#ruleset`): the mark is the only exemption.
    if (!baseOnly && !entry.ruleSet && lhs != nullptr && rhs != nullptr &&
        lhs->funcType() != nullptr && rhs->funcType() != nullptr &&
        lhs->funcType()->hasExitType() && rhs->funcType()->hasExitType()) {
        Type *leftResult  = lhs->funcType()->exitType();
        Type *rightResult = rhs->funcType()->exitType();
        if (!containsTypeVar(leftResult) && !containsTypeVar(rightResult) &&
            !leftResult->equals(rightResult)) {
            if (!entry.resultTypeReported) {
                entry.resultTypeReported = true;
                if (Diagnostics *sink = userSink(); sink != nullptr) {
                    auto diagnostic = sink->of(SemanticDiag::RuleSidesResultTypeMismatch);
                    if (entry.where != camel::source::kInvalidOriginId) {
                        diagnostic.atOrigin(entry.where);
                    }
                    Diagnostic reported = diagnostic.commit(
                        entry.name,
                        leftResult->toString(),
                        rightResult->toString());
                    if (declModule != nullptr) {
                        reported.moduleName = declModule->name();
                        reported.modulePath = declModule->path();
                    }
                }
            }
            lhs = rhs = when = nullptr;
            why              = std::format(
                "its two sides give different result types ({} and {})",
                leftResult->toString(),
                rightResult->toString());
            return false;
        }
    }
    // The instance is made and nobody asked whether making it was allowed: a condition that writes
    // an effect is a mistake of the rule wherever it stands, and the type arguments are what
    // revealed this one (the effect of a call whose candidate the types decide).
    reportEffectInRuleInstance(entry, declModule, when);
    return true;
}

RuleConditionAt Builder::ruleConditionVerdict(
    const GenericRuleEntry &entry, const std::vector<Type *> &types, std::string &why) {
    const auto whenTemplate =
        entry.whenTemplate ? std::static_pointer_cast<GenericTemplate>(entry.when) : nullptr;
    if (whenTemplate == nullptr) {
        // No condition, or an ordinary side that the engine reads per match: there is no type-level
        // predicate to ask here, and the law stands for every type the pattern can be built for.
        return RuleConditionAt::Holds;
    }
    // The type parameters of the head, as the rule declares them: the names the condition's type
    // arguments are bound to. They are read from the entry, so the verdict is asked for exactly the
    // tuples the enumeration produces (`<T, U>` binds both).
    if (entry.typeParams.size() != types.size()) {
        why = std::format(
            "it takes {} type parameter(s), and it was asked about {}",
            entry.typeParams.size(),
            types.size());
        return RuleConditionAt::Unknown;
    }
    type_bindings_t bindings;
    bindings.reserve(types.size());
    for (size_t i = 0; i < types.size(); ++i) {
        bindings.push_back({entry.typeParams[i], types[i]});
    }
    if (whenTemplate->func == nullptr || whenTemplate->func->size() < 2) {
        why = "the condition template has no body to read";
        return RuleConditionAt::Unknown;
    }
    // The condition is asked where the rule was declared, as its instance would be: its predicate
    // calls resolve in that module's names, and instantiating one builds a body there. That is the
    // same state `instantiateRuleTemplates` enters, and for the same reason -- this runs while a
    // pass is applying the rule, long after the module was built. A predicate body that does not
    // compile for these types is held in a speculative scope, so the attempt is quiet and its
    // reason is what the caller keeps (the rule on
    // `generic-rule-instantiation-set-and-predicate`).
    WhenResult verdict;
    std::string said;
    const bool inModule = this->inModule(whenTemplate->module, [&](Builder &in) {
        SpeculativeInstantiation quiet(in);
        try {
            verdict = in.evaluateWhenCondition(
                whenTemplate->func->at(1),
                whenTemplate->funcType,
                bindings,
                {},
                whenTemplate);
        } catch (const BuildAbortException &) {
            // The compiler made a verdict this question cannot carry (a call the condition's
            // predicate makes that is not a compile-time one, an incomplete return type): the
            // condition is not one the check can ask, and `said` carries what was said.
            verdict         = WhenResult{};
            verdict.outcome = WhenOutcome::NotEvaluable;
        }
        said = quiet.reason();
        quiet.close();
    });
    if (!inModule) {
        why = "the module that declared it is not in this builder any more";
        return RuleConditionAt::Unknown;
    }
    if (verdict.fails()) {
        return RuleConditionAt::Fails;
    }
    if (verdict.holds()) {
        return RuleConditionAt::Holds;
    }
    // Everything else -- a condition whose rest reads the values it matches, and a condition the
    // compiler cannot answer at all -- keeps the tuple: a condition the check cannot ask must not
    // take an instance away (`why` carries what the compiler said), and a value-dependent one is an
    // instance whose firing is measured sample by sample, as it is for an ordinary conditional
    // rule.
    why = !verdict.detail.empty()
              ? verdict.detail
              : (!said.empty() ? said : "the condition is not a compile-time one");
    return RuleConditionAt::ValueDependent;
}

TypeFunctionType *
Builder::genericFunctionTypeOf(const generic_template_ptr_t &tmpl, size_t boundWithCount) const {
    if (tmpl == nullptr || tmpl->funcType == nullptr) {
        return nullptr;
    }
    std::vector<std::string> names = tmpl->headParams;
    if (names.empty()) {
        names = typeParameterNames(tmpl);
    }
    const GCT::Tree *tree = GCT::Tree::of(tmpl->func);
    const auto *when      = tree != nullptr ? tree->whenOf(tmpl->func) : nullptr;
    FunctionType *body    = functionTypeAfterBoundWith(tmpl->funcType, boundWithCount);
    return TypeFunctionType::create(
        "",
        names,
        body,
        {},
        false,
        true,
        when != nullptr ? when->text : std::string());
}

node_handle_t Builder::genericFunctionFromContainer(const GCT::node_ptr_t &call) {
    if (call->size() != 3 || call->at(0)->type() != GCT::NodeKind::DREF ||
        call->at(0)->name() != camel::core::subscriptOperatorGroup()) {
        return nullptr;
    }
    const GCT::node_ptr_t &baseExpr = call->at(1);
    // Only a name bound to a list, or an array literal that makes one, can be a container:
    // anything else is an ordinary subscript and is left to it (the base is not visited here, so
    // its value is made once).
    if (baseExpr->type() == GCT::NodeKind::DREF) {
        const auto bound = nodeAt(moduleLevelName(baseExpr->name()));
        if (!bound.has_value() || *bound == nullptr || !isGenericFunctionList(*bound)) {
            return nullptr;
        }
    } else if (baseExpr->type() != GCT::NodeKind::DATA) {
        return nullptr;
    }
    // The base is the list itself, not a value: a read of the name as a value is refused
    // (`resolveDRefNode`), and this is the read the language gives a meaning to.
    node_handle_t base = nullptr;
    {
        const bool outer                 = readingGenericFunctionContainer_;
        readingGenericFunctionContainer_ = true;
        try {
            base = valueNodeOf(visit(baseExpr));
        } catch (...) {
            readingGenericFunctionContainer_ = outer;
            throw;
        }
        readingGenericFunctionContainer_ = outer;
    }
    if (base == nullptr || !isGenericFunctionList(base)) {
        return nullptr;
    }
    const std::vector<node_handle_t> &elements = genericFunctionLists_.at(base);
    // Which element: the index must be a value the program fixed when it was compiled -- a
    // constant, a name of one, or the round of a static expansion. Any other index chooses the
    // template while the program runs, and the site that applies the value could not say which
    // template it applies (design principles 7.5; generics 5.4).
    const GCT::node_ptr_t &indexExpr = call->at(2);
    node_handle_t indexNode          = valueNodeOf(visit(indexExpr));
    std::optional<int64_t> index;
    if (indexNode != nullptr) {
        if (const data_ptr_t data = constantOfNode(indexNode); data != nullptr) {
            if (const auto longValue = std::dynamic_pointer_cast<LongData>(data)) {
                index = longValue->data();
            } else if (const auto intValue = std::dynamic_pointer_cast<IntData>(data)) {
                index = static_cast<int64_t>(intValue->data());
            }
        }
    }
    const auto containerName = [&]() {
        return baseExpr->type() == GCT::NodeKind::DREF
                   ? moduleLevelName(baseExpr->name())
                   : std::string("a container of generic function values");
    };
    if (!index.has_value()) {
        diags_->of(SemanticDiag::GenericFunctionContainerAccess)
            .atOrigin(call->origin())
            .commit(
                containerName(),
                "the index is known only when the program runs, so which template the value is "
                "cannot be told here; write the choice as branches, one per template, or take "
                "the element at a constant index");
        throw BuildAbortException();
    }
    if (*index < 0 || static_cast<size_t>(*index) >= elements.size()) {
        diags_->of(SemanticDiag::GenericFunctionContainerAccess)
            .atOrigin(call->origin())
            .commit(
                containerName(),
                "the index " + std::to_string(*index) +
                    " is not an element of the container (it "
                    "holds " +
                    std::to_string(elements.size()) + " template" +
                    (elements.size() == 1 ? "" : "s") + ")");
        throw BuildAbortException();
    }
    return elements[static_cast<size_t>(*index)];
}

Type *Builder::genericFunctionListTypeOf(node_handle_t node) {
    const auto it = genericFunctionLists_.find(node);
    if (it == genericFunctionLists_.end()) {
        return nullptr;
    }
    Type *elementType = nullptr;
    for (node_handle_t element : it->second) {
        Type *have = valueTypeOf(nodeTypeOf(element));
        if (have == nullptr) {
            continue;
        }
        if (elementType == nullptr) {
            elementType = have;
        } else if (Type *joined = joinTypes(elementType, have); joined != nullptr) {
            elementType = joined;
        }
    }
    if (elementType == nullptr) {
        return nullptr;
    }
    const std::int64_t extent = static_cast<std::int64_t>(it->second.size());
    return ArrayType::create(elementType, std::span<const std::int64_t>(&extent, 1));
}

node_handle_t Builder::genericPartialValueFor(
    node_handle_t node, FunctionType *expected, const GCT::node_ptr_t &origin, std::string &why) {
    if (expected == nullptr || expected->code() != TypeCode::Function ||
        containsTypeVar(expected)) {
        return node_handle_t{};
    }
    const auto boundIt = boundWithArgs_.find(node);
    if (boundIt == boundWithArgs_.end()) {
        return node_handle_t{};
    }
    if (!genericDrefs_.contains(node)) {
        return node_handle_t{};
    }
    const GCT::TypedTree::TypedNode *const typed = typedRecordOf(origin);
    const GCT::TypedTree::ResolutionRecord *const record =
        typed != nullptr ? typed->resolution.get() : nullptr;
    if (record == nullptr || record->status != GCT::TypedTree::ResolutionRecord::Status::Selected ||
        typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Template) {
        return node_handle_t{};
    }
    generic_template_ptr_t chosen;
    for (const auto &candidate : genericOverloadsOf(node)) {
        if (candidate == nullptr) {
            continue;
        }
        if (candidate->decl.get() != record->selectedTemplate &&
            candidate->func != record->selectedNode &&
            candidate->funcType != record->selectedSourceSignature) {
            continue;
        }
        chosen = candidate;
        break;
    }
    if (chosen == nullptr) {
        why = "the record selected a declaration that is not among the generic declarations "
              "this name carries";
        return node_handle_t{};
    }
    // Only a value whose every `with` parameter is bound is an ordinary function: the template's
    // remaining signature is then the type the position states, with no context parameter left.
    // A value the position fills from the template's defaults binds the `with` parameters it
    // writes as the leading ones and fills the trailing ones the position's type leaves out
    // (expressions 6.1).
    const bool filling = !record->filledDefaults.empty();
    if (expected->hasRest() || expected->hasWithRest()) {
        return node_handle_t{};
    }
    if (boundIt->second.size() > chosen->funcType->withTypesCount() ||
        (!filling && (boundIt->second.size() != chosen->funcType->withTypesCount() ||
                      expected->withTypesCount() != 0))) {
        return node_handle_t{};
    }
    // A generic template value may name its `with` arguments (generics 5.2). Put them in
    // parameter order and drop the names before the instance becomes an ordinary function: the
    // partial application below binds positions, as any function value does.
    std::vector<Argument> bound = boundIt->second;
    const bool namedBound       = std::any_of(bound.begin(), bound.end(), [](const Argument &arg) {
        return arg.name.has_value();
    });
    if (namedBound) {
        const size_t withCount = chosen->funcType->withTypesCount();
        std::vector<Argument> ordered(withCount);
        std::vector<bool> seen(withCount, false);
        for (size_t i = 0; i < bound.size(); ++i) {
            Argument arg = bound[i];
            size_t slot  = i;
            if (arg.name) {
                bool found = false;
                for (size_t p = 0; p < withCount; ++p) {
                    if (std::string(chosen->funcType->argNameAt(p)) == *arg.name) {
                        slot  = p;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    return node_handle_t{};
                }
            }
            if (slot >= withCount || seen[slot]) {
                return node_handle_t{};
            }
            seen[slot] = true;
            arg.name.reset();
            ordered[slot] = std::move(arg);
        }
        if (std::find(seen.begin(), seen.end(), false) != seen.end()) {
            return node_handle_t{};
        }
        bound = std::move(ordered);
    }
    compile_graph_ptr_t graph = instantiateGeneric(chosen, record->bindings, {}, {}, origin);
    if (graph == nullptr || graph->funcType() == nullptr || !graph->funcType()->hasExitType()) {
        why = "its body does not compile for these types";
        return node_handle_t{};
    }
    node_handle_t instance = createFuncDataNode(graph, true, false);
    if (instance == 0) {
        return node_handle_t{};
    }
    if (filling) {
        return filledValue(
            node,
            instance,
            graph->funcType(),
            defaultsOfDeclaration(chosen.get(), nullptr),
            record->filledDefaults,
            origin,
            bound);
    }
    return partialApplicationValue(node, graph->funcType(), bound, origin, instance);
}

node_handle_t Builder::genericValueFor(
    node_handle_t node, Type *expected, const GCT::node_ptr_t &origin, bool allowBareBinding) {
    const auto generic = genericDrefs_.find(node);
    GUARD(generic != genericDrefs_.end(), "Not the name of a generic function.");
    // A name with several generic functions stands for the one the type expected here fixes
    // (design principles 7.5), as a name with several ordinary ones does (overloadValueFor).
    const std::vector<generic_template_ptr_t> candidates = genericOverloadsOf(node);
    const bool expectedIsFunctionValue = expected != nullptr &&
                                         expected->code() == TypeCode::TypeFunc &&
                                         static_cast<TypeFunctionType *>(expected)->functionValue();
    const auto acceptFunctionValue     = [&](const generic_template_ptr_t &tmpl,
                                             Type *valueType) -> node_handle_t {
        // An unbound `with` parameter stays open in a generic function value only while its
        // declaration gives it a default: every call then supplies the default at the call.
        const size_t withCount = tmpl->funcType->withTypesCount();
        const auto bound       = boundWithArgs_.find(node);
        const size_t given     = bound != boundWithArgs_.end() ? bound->second.size() : 0;
        if (given < withCount) {
            const auto *defaults = defaultsOfCallee(node, true);
            for (size_t i = given; i < withCount; ++i) {
                const bool hasDefault =
                    defaults != nullptr && i < defaults->size() && (*defaults)[i].has_value();
                if (!hasDefault) {
                    diags_->of(SemanticDiag::WithArgumentMissing)
                        .atOrigin(origin != nullptr ? origin->origin() : 0)
                        .commit(std::string(tmpl->funcType->argNameAt(i)), tmpl->name);
                    throw BuildAbortException();
                }
            }
        }
        TypeFunctionType *genericType = genericFunctionTypeOf(tmpl, given);
        setNodeType(node, valueType != nullptr ? valueType : genericType);
        return node;
    };
    // The declaration this position means and the types its variables take are the checker's
    // answer for the use: its Value record (`typecheck/type_checker.cpp#recordResolution`) names
    // the template and carries the instance bindings. A selected declaration is instantiated
    // from those bindings, and the candidates are not fitted against the expected type a second
    // time (design principles 6.4; 7.5).
    const GCT::TypedTree::TypedNode *const typed = typedRecordOf(origin);
    const GCT::TypedTree::ResolutionRecord *const record =
        typed != nullptr ? typed->resolution.get() : nullptr;
    const auto valueFromRecord = [&]() -> node_handle_t {
        if (record == nullptr ||
            record->status != GCT::TypedTree::ResolutionRecord::Status::Selected ||
            typed->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Template) {
            return node_handle_t{};
        }
        if (boundWithArgs_.contains(node)) {
            Type *stated = typedExpectedOf(origin);
            FunctionType *partialExpected =
                stated != nullptr && stated->code() == TypeCode::Function
                    ? tt::as_ptr<FunctionType>(stated)
                    : (expected != nullptr && expected->code() == TypeCode::Function
                           ? tt::as_ptr<FunctionType>(expected)
                           : nullptr);
            std::string why;
            if (node_handle_t value = genericPartialValueFor(node, partialExpected, origin, why)) {
                return value;
            }
        }
        if (record->instanceKey.empty() && record->filledDefaults.empty()) {
            // No instance of the selected declaration was completed for this use: the record
            // carries no bindings to instantiate from, and the declarations are read as before.
            // A position that fills the declaration's defaults is still its value: the instance
            // is the declaration at the record's bindings, with no type variables open for the
            // declaration the checker left to the builder (a template of `with` parameters only).
            return node_handle_t{};
        }
        generic_template_ptr_t chosen;
        for (const auto &candidate : candidates) {
            if (candidate->decl.get() != record->selectedTemplate &&
                candidate->func != record->selectedNode &&
                candidate->funcType != record->selectedSourceSignature) {
                continue;
            }
            chosen = candidate;
            break;
        }
        if (chosen == nullptr) {
            reportInternalError(
                origin,
                "the record selected a declaration that is not among the generic declarations "
                "this name carries");
        }
        FunctionType *expect = tt::as_ptr<FunctionType>(typedExpectedOf(origin));
        if (expect == nullptr) {
            expect = tt::as_ptr<FunctionType>(expected);
        }
        if (expect == nullptr && record->filledDefaults.empty()) {
            return node_handle_t{};
        }
        std::string why;
        compile_graph_ptr_t graph;
        if (!record->instanceKey.empty()) {
            graph = instantiateSelectedGeneric(chosen, expect, origin, record->bindings, why);
            if (graph == nullptr) {
                rejectGenericValue(chosen, origin, why);
            }
        } else {
            graph = instantiateGeneric(chosen, record->bindings, {}, {}, origin);
            if (graph == nullptr || graph->funcType() == nullptr ||
                !graph->funcType()->hasExitType()) {
                why = "its body does not compile for these types";
                rejectGenericValue(chosen, origin, why);
            }
        }
        node_handle_t value = createFuncDataNode(graph, true, false);
        if (chosen->decl != nullptr && camel::compile::isResourceGenericTemplate(*chosen->decl) &&
            graph->funcType() != nullptr &&
            camel::core::type::hasOpenResourceParameter(graph->funcType())) {
            genericTemplateValueOrigins_[value] = node;
        }
        if (!record->filledDefaults.empty()) {
            // The position states a type shorter than the template's: the trailing parameters it
            // leaves out are filled from the template's written defaults, and the value passes
            // them (expressions 6.1). The instance is the declaration's function value, and its
            // `with` parameters the position keeps are the value's own.
            const DeclarationDefaults *defaults = defaultsOfDeclaration(chosen.get(), nullptr);
            if (defaults == nullptr) {
                return node_handle_t{};
            }
            return filledValue(
                node,
                value,
                graph->funcType(),
                defaults,
                record->filledDefaults,
                origin);
        }
        return value;
    };
    if (candidates.size() > 1) {
        // The checks below are the single-template ones, made for the candidates together: the
        // position is what says which function is wanted, so nothing else can be answered.
        for (const auto &candidate : candidates) {
            if (candidate->funcType->hasConstas()) {
                diags_->of(SemanticDiag::ConstasFunctionNeedsCall)
                    .atOrigin(origin != nullptr ? origin->origin() : 0)
                    .commit(candidate->name);
                throw BuildAbortException();
            }
            if (candidate->funcType->hasRest()) {
                diags_->of(SemanticDiag::RestFunctionNeedsExpansion)
                    .atOrigin(origin != nullptr ? origin->origin() : 0)
                    .commit(
                        candidate->name,
                        "a rest function has no runtime arity, so it cannot be passed as a "
                        "value; call it directly");
                throw BuildAbortException();
            }
        }
        if (record != nullptr &&
            record->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
            // The position means several of the declarations: the record carries each one as the
            // report names it, its written signature and the condition it wrote.
            std::vector<std::string> also = record->ambiguity;
            std::sort(also.begin(), also.end());
            also.erase(std::unique(also.begin(), also.end()), also.end());
            rejectGenericValue(
                candidates.front(),
                origin,
                "more than one overload fits the function type here: " +
                    strutil::join(also, "; ", [](const std::string &s) { return s; }));
        }
        if (node_handle_t value = valueFromRecord(); static_cast<bool>(value)) {
            return value;
        }
        // The type leaves out a trailing parameter the declaration does not default: the
        // mismatch names that parameter.
        rejectFillWithoutDefault(origin);
        if (expected == nullptr ||
            (expected->code() != TypeCode::Function && !expectedIsFunctionValue)) {
            rejectGenericValue(
                candidates.front(),
                origin,
                "nothing here says which of the overloads is wanted; write the type, e.g. "
                "'let f: (x: int) => int = " +
                    candidates.front()->name + "'");
        }
        if (expectedIsFunctionValue) {
            const auto bound   = boundWithArgs_.find(node);
            const size_t given = bound != boundWithArgs_.end() ? bound->second.size() : 0;
            std::vector<generic_template_ptr_t> fits;
            for (const auto &candidate : candidates) {
                TypeFunctionType *genericType = genericFunctionTypeOf(candidate, given);
                if (genericType != nullptr && expected->assignableFrom(genericType)) {
                    fits.push_back(candidate);
                }
            }
            if (fits.empty()) {
                rejectGenericValue(
                    candidates.front(),
                    origin,
                    "none of the overloads has the generic function type '" + expected->toString() +
                        "'; write which overload is wanted, or a "
                        "function type that fixes its type variables");
            }
            if (fits.size() > 1) {
                std::vector<std::string> also;
                for (const auto &candidate : fits) {
                    also.push_back(describeGenericCandidate(candidate));
                }
                std::sort(also.begin(), also.end());
                also.erase(std::unique(also.begin(), also.end()), also.end());
                rejectGenericValue(
                    candidates.front(),
                    origin,
                    "more than one overload has the generic function type here: " +
                        strutil::join(also, "; ", [](const std::string &s) { return s; }));
            }
            return acceptFunctionValue(fits.front(), expected);
        }
        std::string why;
        // The position fixes the type variables; the candidate is chosen by its signature and by
        // its `when` condition, and only then is its body compiled. A body that does not compile
        // is the error of this call, not a reason to try the next candidate (generics 6).
        std::vector<generic_template_ptr_t> fits;
        std::vector<type_bindings_t> fitBindings;
        for (const auto &candidate : candidates) {
            type_bindings_t bindings;
            std::string reason;
            if (bindGenericAs(
                    candidate,
                    tt::as_ptr<FunctionType>(expected),
                    origin,
                    reason,
                    bindings)) {
                fits.push_back(candidate);
                fitBindings.push_back(std::move(bindings));
            } else {
                why = reason;
            }
        }
        if (fits.empty()) {
            rejectGenericValue(candidates.front(), origin, why);
        }
        if (fits.size() > 1) {
            std::vector<std::string> also;
            also.reserve(fits.size());
            for (const auto &candidate : fits) {
                also.push_back(describeGenericCandidate(candidate));
            }
            std::sort(also.begin(), also.end());
            also.erase(std::unique(also.begin(), also.end()), also.end());
            rejectGenericValue(
                candidates.front(),
                origin,
                "more than one overload fits the function type here: " +
                    strutil::join(also, "; ", [](const std::string &s) { return s; }));
        }
        if (compile_graph_ptr_t graph = instantiateSelectedGeneric(
                fits.front(),
                tt::as_ptr<FunctionType>(expected),
                origin,
                fitBindings.front(),
                why);
            graph != nullptr) {
            node_handle_t value = createFuncDataNode(graph, true, false);
            if (fits.front()->decl != nullptr &&
                camel::compile::isResourceGenericTemplate(*fits.front()->decl) &&
                graph->funcType() != nullptr &&
                camel::core::type::hasOpenResourceParameter(graph->funcType())) {
                genericTemplateValueOrigins_[value] = node;
            }
            return value;
        }
        rejectGenericValue(fits.front(), origin, why);
    }
    const generic_template_ptr_t tmpl = candidates.empty() ? nullptr : candidates.front();
    if (tmpl->funcType->hasConstas()) {
        diags_->of(SemanticDiag::ConstasFunctionNeedsCall)
            .atOrigin(origin != nullptr ? origin->origin() : 0)
            .commit(tmpl->name);
        throw BuildAbortException();
    }
    if (tmpl->funcType->hasRest()) {
        diags_->of(SemanticDiag::RestFunctionNeedsExpansion)
            .atOrigin(origin != nullptr ? origin->origin() : 0)
            .commit(
                tmpl->name,
                "a rest function has no runtime arity, so it cannot be passed as a value; "
                "call it directly");
        throw BuildAbortException();
    }
    if (node_handle_t value = valueFromRecord(); static_cast<bool>(value)) {
        return value;
    }
    // The type leaves out a trailing parameter the declaration does not default: the mismatch
    // names that parameter.
    rejectFillWithoutDefault(origin);
    if (expectedIsFunctionValue) {
        const auto bound              = boundWithArgs_.find(node);
        const size_t given            = bound != boundWithArgs_.end() ? bound->second.size() : 0;
        TypeFunctionType *genericType = genericFunctionTypeOf(tmpl, given);
        if (genericType == nullptr || !expected->assignableFrom(genericType)) {
            rejectGenericValue(
                tmpl,
                origin,
                "this name has the generic function type '" +
                    (genericType != nullptr ? genericType->toString() : std::string("<unknown>")) +
                    "', which does not match the generic function type '" + expected->toString() +
                    "' expected here");
        }
        return acceptFunctionValue(tmpl, expected);
    }
    if (expected == nullptr) {
        if (allowBareBinding) {
            if (tmpl->decl != nullptr && camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
                // A declaration generic only over the resources its parameter positions leave open
                // has no type parameter for a bare binding to keep open: its instance is the one
                // with no resource clause to name, the function itself, and the value is that open
                // instance. A position a later use stands in still fills its resources.
                std::string why;
                compile_graph_ptr_t graph = instantiateGenericAs(tmpl, tmpl->funcType, origin, why);
                if (graph == nullptr) {
                    rejectGenericValue(tmpl, origin, why);
                }
                node_handle_t value = createFuncDataNode(graph, true, false);
                if (graph->funcType() != nullptr &&
                    camel::core::type::hasOpenResourceParameter(graph->funcType())) {
                    genericTemplateValueOrigins_[value] = node;
                }
                return value;
            }
            return acceptFunctionValue(tmpl, nullptr);
        }
        std::vector<std::string> names = typeParameterNames(tmpl);
        rejectGenericValue(
            tmpl,
            origin,
            std::format(
                "nothing here says which function is wanted, so its type variable(s) {} cannot "
                "be determined; write the type, e.g. 'let f: (x: int) => int = {}'",
                strutil::join(names, ", ", [](const std::string &n) { return n; }),
                tmpl->name));
    }
    if (expected->code() != TypeCode::Function) {
        rejectGenericValue(
            tmpl,
            origin,
            "a value of type '" + expected->toString() + "' is expected here, not a function");
    }
    std::string why;
    compile_graph_ptr_t graph =
        instantiateGenericAs(tmpl, tt::as_ptr<FunctionType>(expected), origin, why);
    if (graph == nullptr) {
        rejectGenericValue(tmpl, origin, why);
    }
    node_handle_t value = createFuncDataNode(graph, true, false);
    if (tmpl->decl != nullptr && camel::compile::isResourceGenericTemplate(*tmpl->decl) &&
        graph->funcType() != nullptr &&
        camel::core::type::hasOpenResourceParameter(graph->funcType())) {
        genericTemplateValueOrigins_[value] = node;
    }
    return value;
}

void Builder::takeConstasValues(
    FunctionType *signature, std::vector<Argument> &withInputs, type_vec_t *withTypes,
    std::vector<Argument> &normInputs, type_vec_t *normTypes, const GCT::node_ptr_t &call,
    ConstasValues &constas, ExtentValues &extents) {
    const size_t withCount     = signature->withTypesCount();
    const size_t declaredCount = signature->normTypesCount();
    // The value of one argument written at the position of a `constas` parameter: a literal, a
    // compile-time value handed on from another node (the `n` of a `static for`, a `constas`
    // forwarded to another `constas`, the `j` of `indices`), or a call of a pure function that
    // reduces to one. A local `let` is a variable even when the builder folded its value into a
    // constant node; the compiler must not guess it. Anything else is refused where the argument
    // is written.
    const auto take = [&](Argument &argument, const std::string &name, Type *declared) {
        const GCT::node_ptr_t &expr = argument.expr;
        Type *valueType =
            argument.node != nullptr ? valueTypeOf(nodeTypeOf(argument.node)) : nullptr;
        const bool directNameIsCompileTime =
            expr == nullptr || expr->type() != GCT::NodeKind::DREF || compileTimeNameOf(expr);
        data_ptr_t data =
            expr != nullptr && expr->type() == GCT::NodeKind::DATA ? expr->data() : nullptr;
        if (data == nullptr && directNameIsCompileTime && argument.node != nullptr) {
            data = constantOfNode(argument.node);
        }
        if (data == nullptr && directNameIsCompileTime && valueType != nullptr &&
            argument.node != nullptr) {
            if (const StaticArg constant = staticArgOf(argument.node); constant.value) {
                data = dataOfStaticValue(valueType, *constant.value);
            }
        }
        if (data == nullptr && expr != nullptr && expr->type() == GCT::NodeKind::LINK) {
            // A call of a pure function with constant arguments is a constant, and this place
            // needs one: a call that does not reduce to one is refused by its own name
            // (design principles 7.1, 9.7), not as a value without a constant.
            const FoldedCall folded = foldConstantCall(expr);
            if (folded.data != nullptr) {
                data = folded.data;
            } else if (folded.refusal != FoldRefusal::NotAProgramCall) {
                reportFoldRefusal(folded, expr);
            }
        }
        // The set of compile-time values is closed (design principles 7.6): a type that has none is
        // refused whichever argument reached here, and the report names it -- a stream and a map
        // are fixed in different ways, and "not a constant" would leave the writer guessing. Asked
        // before the constant is, because an argument of such a type has no constant to find.
        if (valueType != nullptr && !GCT::isConstValue(valueType)) {
            diags_->of(SemanticDiag::ConstasValueNotConstant)
                .atOrigin(expr != nullptr && expr->origin() != 0 ? expr->origin() : call->origin())
                .note(GCT::notConstValueReason(valueType))
                .commit(name, declared->toString());
            throw BuildAbortException();
        }
        if (data == nullptr || valueType == nullptr) {
            diags_->of(SemanticDiag::ConstasValueNotConstant)
                .atOrigin(expr != nullptr && expr->origin() != 0 ? expr->origin() : call->origin())
                .commit(name, declared->toString());
            throw BuildAbortException();
        }
        ConstasValue value;
        value.type      = declared;
        value.valueType = valueType;
        value.data      = data;
        value.node      = argument.node;
        constas[name]   = std::move(value);
        if (auto extent = constasExtentOf(data); extent.has_value()) {
            extents[name] = *extent;
        }
    };
    // The `with` arguments are complete when they get here (a default fills the ones a call
    // leaves out), written one per parameter; the ordinary arguments are one per parameter too,
    // `constas` values included -- written by the call, or the declaration's default where the
    // call leaves it out (completeConstasDefaults) -- so the parameter of argument `i` is
    // parameter `i` of its list. A rest call has more ordinary arguments than that: the ones
    // after the fixed parameters are the rest parameter's and are kept.
    if (withTypes != nullptr || withCount > 0) {
        std::vector<Argument> runtimeWith;
        type_vec_t runtimeWithTypes;
        for (size_t i = 0; i < withInputs.size(); ++i) {
            if (i < withCount && signature->withIsConstasAt(i)) {
                take(withInputs[i], std::string(signature->argNameAt(i)), signature->withTypeAt(i));
                continue;
            }
            runtimeWith.push_back(std::move(withInputs[i]));
            if (withTypes != nullptr && i < withTypes->size()) {
                runtimeWithTypes.push_back((*withTypes)[i]);
            }
        }
        withInputs = std::move(runtimeWith);
        if (withTypes != nullptr) {
            *withTypes = std::move(runtimeWithTypes);
        }
    }
    std::vector<Argument> runtimeInputs;
    type_vec_t runtimeTypes;
    runtimeInputs.reserve(normInputs.size());
    runtimeTypes.reserve(normInputs.size());
    const auto keep = [&](size_t i) {
        runtimeInputs.push_back(std::move(normInputs[i]));
        if (normTypes != nullptr && i < normTypes->size()) {
            runtimeTypes.push_back((*normTypes)[i]);
        }
    };
    for (size_t i = 0; i < declaredCount; ++i) {
        if (!signature->normIsConstasAt(i)) {
            if (i < normInputs.size()) {
                keep(i);
            }
            continue;
        }
        const std::string name(signature->argNameAt(withCount + i));
        if (i >= normInputs.size()) {
            diags_->of(SemanticDiag::ConstasArgumentMissing).atOrigin(call->origin()).commit(name);
            throw BuildAbortException();
        }
        take(normInputs[i], name, signature->normTypeAt(i));
    }
    for (size_t i = declaredCount; i < normInputs.size(); ++i) {
        keep(i);
    }
    normInputs = std::move(runtimeInputs);
    if (normTypes != nullptr) {
        *normTypes = std::move(runtimeTypes);
    }
}

/// The compile-time value one `with` argument of a rule binds is, held to the type of its
/// parameter. The value is one the compiler knows while the program is compiled -- a literal, a
/// constant, a `static for` counter, a `constas` forwarded, a pure call that reduces to one -- and
/// it is of a kind an instance can be keyed by: what a rule is bound to is part of the key its
/// instance is made under (design principles 7.4, 7.5). Anything else is refused where it is
/// written, and the attempt throws.
data_ptr_t Builder::ruleWithArgumentValue(
    const Argument &argument, Type *declared, const std::string &ruleName,
    const std::string &paramName, const GCT::node_ptr_t &at) {
    const GCT::node_ptr_t &expr = argument.expr;
    Type *valueType = argument.node != nullptr ? valueTypeOf(nodeTypeOf(argument.node)) : nullptr;
    data_ptr_t data =
        expr != nullptr && expr->type() == GCT::NodeKind::DATA ? expr->data() : nullptr;
    const bool directNameIsCompileTime =
        expr == nullptr || expr->type() != GCT::NodeKind::DREF || compileTimeNameOf(expr);
    if (data == nullptr && directNameIsCompileTime && argument.node != nullptr) {
        // A compile-time value handed on from another node: a name bound to a constant, the `n` of
        // a `static for`, a `constas` value forwarded. A local `let` is a variable even when the
        // builder folded its initializer into a constant node; the compiler must not guess it.
        data = constantOfNode(argument.node);
    }
    if (data == nullptr && directNameIsCompileTime && valueType != nullptr &&
        argument.node != nullptr) {
        if (const StaticArg constant = staticArgOf(argument.node); constant.value) {
            data = dataOfStaticValue(valueType, *constant.value);
        }
    }
    if (data == nullptr && expr != nullptr && expr->type() == GCT::NodeKind::LINK) {
        // A call of a pure function with constant arguments is a constant (design principles 7.1,
        // 9.7): one that does not reduce to a constant is refused here by name, not as a value
        // without one.
        const FoldedCall folded = foldConstantCall(expr);
        if (folded.data != nullptr) {
            data = folded.data;
        } else if (folded.refusal != FoldRefusal::NotAProgramCall) {
            reportFoldRefusal(folded, expr);
        }
    }
    if (data != nullptr && declared != nullptr && !declared->equals(data->type())) {
        // The value is what the instance is keyed by and what its static slot holds, so it is put
        // in the type the parameter declares here, once, where the binding is written.
        if (data_ptr_t converted = data->clone()->convertTo(declared); converted != nullptr) {
            data = std::move(converted);
        }
    }
    if (data == nullptr || !ruleValueKind(data->type())) {
        diags_->of(SemanticDiag::RuleWithArgumentNotConstant)
            .atOrigin(expr != nullptr && expr->origin() != 0 ? expr->origin() : at->origin())
            .commit(paramName, ruleName, declared != nullptr ? declared->toString() : "?");
        throw BuildAbortException();
    }
    return data;
}

std::vector<generic_template_ptr_t> Builder::genericOverloadsOf(node_handle_t node) const {
    const auto found = genericDrefs_.find(node);
    if (found == genericDrefs_.end()) {
        return {};
    }
    const generic_group_ptr_t &group = found->second.group();
    return group != nullptr ? *group : std::vector<generic_template_ptr_t>{};
}

generic_template_ptr_t Builder::selectedGenericTemplate(
    node_handle_t callee, const GCT::TypedTree::TypedNode *typed, const GCT::node_ptr_t &where) {
    const std::vector<generic_template_ptr_t> candidates = genericOverloadsOf(callee);
    if (candidates.size() == 1) {
        return candidates.front();
    }
    const GCT::TypedTree::ResolutionRecord *resolution =
        typed != nullptr ? typed->resolution.get() : nullptr;
    if (typed != nullptr && resolution != nullptr &&
        resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
        typed->selected.kind == GCT::TypedTree::SelectedDecl::Kind::Template) {
        for (const generic_template_ptr_t &candidate : candidates) {
            if (candidate->decl.get() != resolution->selectedTemplate &&
                candidate->func != resolution->selectedNode &&
                candidate->funcType != resolution->selectedSourceSignature) {
                continue;
            }
            return candidate;
        }
        reportInternalError(
            where,
            std::format(
                "the overload record selected a template for '{}' but it is not among the "
                "declarations the name carries",
                candidates.empty() ? std::string("?") : candidates.front()->name));
    }
    // A named argument the checker's set binding could not place across the overloads -- a name a
    // position carries in one declaration and another in another -- leaves the site undecided:
    // placing names is the call's binding stage, and a name that means two things is the call's
    // `OverloadParameterNames`. With explicit type arguments written at the callee, a name written
    // beside them reaches the declaration that has it: the call reads the one declaration that
    // names every argument the call wrote by name, and its binding places them by those names.
    if (where == nullptr || where->size() == 0 ||
        (where->type() != GCT::NodeKind::LINK && where->type() != GCT::NodeKind::WITH) ||
        !writesExplicitTypeArguments(where->at(0))) {
        return nullptr;
    }
    if (resolution != nullptr &&
        resolution->status != GCT::TypedTree::ResolutionRecord::Status::Undecided) {
        return nullptr;
    }
    const GCT::node_ptr_t written = where->at(0);
    const GCT::node_ptr_t withNode =
        where->type() == GCT::NodeKind::WITH
            ? where
            : (written->type() == GCT::NodeKind::WITH ? written : nullptr);
    const auto *withNames =
        withNode != nullptr ? GCT::Tree::of(withNode)->argumentNamesOf(withNode) : nullptr;
    const auto *normNames = where->type() == GCT::NodeKind::LINK
                                ? GCT::Tree::of(where)->argumentNamesOf(where)
                                : nullptr;
    const auto namesCover = [](const FunctionType *signature,
                               bool isWith,
                               const std::vector<std::optional<std::string>> *names) {
        if (names == nullptr) {
            return true;
        }
        const std::size_t base = isWith ? 0 : signature->withTypesCount();
        const std::size_t count =
            isWith ? signature->withTypesCount() : signature->normTypesCount();
        for (const auto &name : *names) {
            if (!name.has_value()) {
                continue;
            }
            bool found = false;
            for (std::size_t p = 0; signature->hasArgNames() && p < count; ++p) {
                found = found || signature->argNameAt(base + p) == *name;
            }
            if (!found) {
                return false;
            }
        }
        return true;
    };
    generic_template_ptr_t chosen = nullptr;
    for (const generic_template_ptr_t &candidate : candidates) {
        const FunctionType *signature = candidate->funcType;
        if (!namesCover(signature, true, withNames) || !namesCover(signature, false, normNames)) {
            continue;
        }
        if (chosen != nullptr) {
            return nullptr;
        }
        chosen = candidate;
    }
    return chosen;
}

std::string Builder::describeGenericCandidate(const generic_template_ptr_t &tmpl) {
    std::string text = tmpl->name + ": " + tmpl->funcType->toString();
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        text += " — when " + when->text;
    }
    return text;
}

bool Builder::genericCandidateBinds(
    const generic_template_ptr_t &tmpl, const std::vector<Argument> &withInputs,
    const std::vector<Argument> &normInputs, const type_vec_t &withTypes,
    const type_vec_t &normTypes, std::vector<std::string> *unmetConditions, type_bindings_t *bound,
    std::string *rejectReason, bool rangesEnter) {
    // The literal rule set a call writes binds the declaration's dependent types for this
    // candidate too, so a metric argument is matched against the record or enum it is.
    FunctionType *signature = resolveDependentSignature(tmpl->funcType, withInputs);
    const auto fail         = [&](std::string reason) {
        if (rejectReason != nullptr) {
            *rejectReason = std::move(reason);
        }
        return false;
    };
    if (rejectReason != nullptr) {
        rejectReason->clear();
    }
    if (signature->hasRest()) {
        return fail("it takes a variable number of arguments");
    }
    if (withTypes.size() > signature->withTypesCount()) {
        return fail(
            std::format(
                "it takes {} with-argument(s) and {} were given",
                signature->withTypesCount(),
                withTypes.size()));
    }
    // A `with` parameter the call leaves out needs a default of this declaration.
    const auto registered = defaults_.find(tmpl.get());
    for (size_t i = 0; i < signature->withTypesCount(); ++i) {
        const bool written = i < withInputs.size() && !withInputs[i].left;
        if (written) {
            continue;
        }
        if (registered == defaults_.end() || i >= registered->second.with.size() ||
            !registered->second.with[i].has_value()) {
            const std::string name = i < signature->argNamesCount()
                                         ? std::string(signature->argNameAt(i))
                                         : std::string("?");
            return fail(
                std::format(
                    "its with-parameter '{}' has no default and the call leaves it out",
                    name));
        }
    }
    const size_t params = signature->normTypesCount() - signature->normConstasCount();
    if (params != normTypes.size()) {
        return fail(
            std::format("it takes {} argument(s) and {} were given", params, normTypes.size()));
    }
    // The arguments are matched to the parameters the way the call wrote them: a `constas`
    // parameter is written at its own position and is not a runtime argument. A variable
    // that occurs at an unnamed-struct position and at a named one takes the named type
    // (isUnnamedStructArgument).
    type_bindings_t bindings;
    // The sentence the same refusal has when the instance binds the call
    // (`instantiateForCallBinding`): which argument (or with-argument) has which type and what
    // its parameter is, with the bindings this candidate reached. A caller with several
    // candidates reports it beside each one that did not fit.
    const auto describeArgument =
        [&](bool with, size_t runtimeIndex, size_t signatureIndex, Type *pattern, Type *actual) {
            const std::string name  = signatureIndex < signature->argNamesCount()
                                          ? std::string(signature->argNameAt(signatureIndex))
                                          : std::string("?");
            const std::string shown = describeTypeForReport(pattern, nullptr, {});
            const std::string actualText =
                actual != nullptr ? actual->toString() : std::string("?");
            return std::format(
                "{} {} has type '{}', but its parameter '{}: {}' is '{}' here ({})",
                with ? "with-argument" : "argument",
                runtimeIndex + 1,
                actualText,
                name,
                shown,
                shown,
                typeBindingsToString(bindings));
        };
    // A `with` parameter's type binds the variables it writes, as it does in a call
    // (the call's binding binds the `with` positions first): `with <f: (acc: U, item: int) => U>`
    // and `fold::<U>(r: Range, initial: U)` take `U` from the `f` the call wrote, which is what
    // makes `initial: U` a concrete parameter here.
    //
    // A parameter whose type holds a type function of one of its variables states a type only once
    // that variable is bound (`f: (acc: U, item: FoldItem<T>) => U`): the `with` positions stand
    // before the ordinary ones, so such a position waits for the ordinary arguments and is tried
    // again below, as `instantiateForCallBinding` tries its computed-type positions again. A
    // position that still does not bind is rejected as before.
    std::vector<size_t> waitsForComputedType;
    for (size_t i = 0; i < signature->withTypesCount() && i < withTypes.size(); ++i) {
        // A with-argument the call has not built yet (a callback waiting for its types) has no
        // type.
        if (withTypes[i] == nullptr) {
            continue;
        }
        // A generic function written as the argument has no function type yet: the instance made
        // for the parameter it is passed to gives it one (`waiting` in the instantiation), so it
        // binds nothing here and is not held to the parameter either.
        if (i < withInputs.size() && genericDrefs_.contains(withInputs[i].node)) {
            continue;
        }
        Type *withActual = valueTypeOf(withTypes[i]);
        if (rangesEnter && rangeEntersArray(signature->withTypeAt(i), withActual)) {
            withActual = rangeArrayType();
        }
        if (!bindTypeVars(signature->withTypeAt(i), withActual, bindings)) {
            if (containsTypeCall(signature->withTypeAt(i))) {
                waitsForComputedType.push_back(i);
                continue;
            }
            return fail(describeArgument(
                true,
                i,
                i,
                substituteTypeVars(signature->withTypeAt(i), bindings),
                withActual));
        }
    }
    for (int pass = 0; pass < 2; ++pass) {
        size_t written = 0;
        for (size_t i = 0; i < signature->normTypesCount(); ++i) {
            if (signature->normIsConstasAt(i)) {
                continue;
            }
            Type *actual = valueTypeOf(normTypes[written]);
            if (rangesEnter && rangeEntersArray(signature->normTypeAt(i), actual)) {
                actual = rangeArrayType();
            }
            ++written;
            if (isUnnamedStructArgument(actual) != (pass == 1)) {
                continue;
            }
            if (!bindTypeVars(signature->normTypeAt(i), actual, bindings)) {
                return fail(describeArgument(
                    false,
                    written - 1,
                    signature->withTypesCount() + i,
                    substituteTypeVars(signature->normTypeAt(i), bindings),
                    actual));
            }
        }
    }
    for (const size_t i : waitsForComputedType) {
        if (withTypes[i] == nullptr ||
            (i < withInputs.size() && genericDrefs_.contains(withInputs[i].node))) {
            continue;
        }
        Type *withActual = valueTypeOf(withTypes[i]);
        if (rangesEnter && rangeEntersArray(signature->withTypeAt(i), withActual)) {
            withActual = rangeArrayType();
        }
        if (!bindTypeVars(signature->withTypeAt(i), withActual, bindings)) {
            return fail(describeArgument(
                true,
                i,
                i,
                substituteTypeVars(signature->withTypeAt(i), bindings),
                withActual));
        }
    }
    size_t written = 0;
    for (size_t i = 0; i < signature->normTypesCount(); ++i) {
        if (signature->normIsConstasAt(i)) {
            continue;
        }
        const size_t at = written++;
        Type *pattern   = signature->normTypeAt(i);
        Type *actual    = valueTypeOf(normTypes[at]);
        if (rangesEnter && rangeEntersArray(pattern, actual)) {
            actual = rangeArrayType();
        }
        unifyTypeVars(pattern, actual, bindings);
        Type *wanted = substituteTypeVars(pattern, bindings);
        if (entersImplicitly(wanted, actual)) {
            continue;
        }
        if (at < normInputs.size() &&
            compositeLiteralEntersIn(normInputs[at].node, wanted, normInputs[at].expr)) {
            continue;
        }
        return fail(describeArgument(false, at, signature->withTypesCount() + i, wanted, actual));
    }
    // A `with` argument is held to its parameter as every argument is held to its parameter when
    // the instance is bound (`instantiateForCallBinding`, the loop over every argument with the
    // `with` ones first). Binding alone does not answer it: `bindTypeVars` returns true for a
    // pattern whose variables are all bound already -- "Nothing to bind below: whether the argument
    // fits is the ordinary check's question" -- so `initial: U` with `U` bound to `int[]` binds a
    // `Range` without refusing it, and the answer has to be given here as well. The ordinary check
    // stays with the binder, as the norm parameters above do; a `with` argument makes it here for
    // the same reason.
    // The positions end before a `with` pack's `void` slot (`with <..ws>`): what a call writes
    // beyond the fixed parameters is the pack's, and no parameter of it is one argument.
    const size_t withParams = signature->withTypesCount() - (signature->hasWithRest() ? 1 : 0);
    for (size_t i = 0; i < withParams && i < withTypes.size(); ++i) {
        if (i < withInputs.size() && withInputs[i].left) {
            // The call leaves this `with` argument out, and a default of the declaration fills it
            // (the loop above has already refused the candidate when it has none). The argument the
            // binder holds to the parameter is the default's, which the declaration wrote for that
            // parameter; the call's stand-in for the position is `void`, a type no parameter takes.
            // Holding the stand-in would refuse a call that names a later argument and skips a
            // defaulted one in the middle (`x->gg<2, scale: 5>` beside `keepdims = false`).
            continue;
        }
        if (withTypes[i] == nullptr) {
            continue;
        }
        if (i < withInputs.size() && genericDrefs_.contains(withInputs[i].node)) {
            continue;
        }
        Type *actual = valueTypeOf(withTypes[i]);
        if (rangesEnter && rangeEntersArray(signature->withTypeAt(i), actual)) {
            actual = rangeArrayType();
        }
        Type *wanted = substituteTypeVars(signature->withTypeAt(i), bindings);
        // A parameter or an argument that still names a type variable says nothing here: what is
        // open is the call's to report ("cannot be determined from the arguments or expected
        // result", "leaves a type variable without a type"), and an argument that is not settled
        // yet is one the binder settles. Answering "does not fit" for either would report the
        // wrong thing.
        if (containsTypeVar(wanted) || containsTypeVar(actual)) {
            continue;
        }
        if (entersImplicitly(wanted, actual)) {
            continue;
        }
        // A literal enters the parameter's type as it does at the call (design principles 7.1):
        // `fold<f, 0>` with `U` bound to `float` has `initial: float`.
        if (i < withInputs.size()) {
            const std::optional<literal::Value> written = literalValueOfExpr(withInputs[i].expr);
            if (written.has_value() && wanted->isPrimitive() &&
                literal::kindEnters(*written, wanted)) {
                continue;
            }
            if (compositeLiteralEntersIn(withInputs[i].node, wanted, withInputs[i].expr)) {
                continue;
            }
        }
        return fail(describeArgument(true, i, i, wanted, actual));
    }
    // The declaration's `when`, now that the arguments have bound its type variables: a
    // false condition makes this declaration inapplicable, not erroneous, so it is not a
    // fit and the call goes on to the other candidates (design principles 6.4).
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        std::unordered_map<std::string, data_ptr_t> withValues;
        for (size_t i = 0; i < signature->withTypesCount() && i < withInputs.size(); ++i) {
            data_ptr_t value = constantOfNode(withInputs[i].node);
            if (value != nullptr) {
                withValues.emplace(std::string(signature->argNameAt(i)), value);
            }
        }
        const WhenResult verdict =
            evaluateWhenCondition(when->condition, signature, bindings, withValues, tmpl);
        if (verdict.fails()) {
            if (rejectReason != nullptr) {
                *rejectReason = std::format("when {} does not hold", when->text);
            }
            if (unmetConditions != nullptr) {
                unmetConditions->push_back(describeGenericCandidate(tmpl));
            }
            return false;
        }
        if (!verdict.holds()) {
            reportWhenProblem(verdict, tmpl->name, when->condition);
        }
    }
    if (bound != nullptr) {
        *bound = bindings;
    }
    return true;
}
namespace {

/// The prefix of the extra binding of an instance that carries the function type a parameter takes
/// in it: the parameter's declared type with the resources of the function the call gives it. The
/// rest of the name only says which parameter; what makes two calls one instance is the typed
/// component, and function types with equal resources are equal.
constexpr std::string_view kClauseBindingPrefix = "$resources:";
/// The bindings a call's literal compile-time with values enter an instance with: the concrete
/// type a dependent application resolves to, and the canonical value key that keeps two rule sets
/// with the same shape two instances. They are part of the instance key and not part of its name.
constexpr std::string_view kValueBindingPrefix    = "$value:";
constexpr std::string_view kValueKeyBindingPrefix = "$valuekey:";

/// `funcType` with each such parameter taking the type the call's actual value fixed, `with`
/// parameters and ordinary ones alike (principles 3.3: a parameter's open resources are
/// read at the call, whichever kind of parameter and whichever member of its type carries them;
/// the rebuild deletes the difference the `$resources:` binding once stood for). `adopted`, when
/// the caller asks for it, collects the sets those parameters' own function type takes: what the
/// instance's body reaches through them, which its own declared type has to carry (see
/// `instantiateGeneric`). A set that is open says nothing and adds nothing -- uniting it would
/// open a declaration that closed itself.
FunctionType *adoptCallbackClauses(
    FunctionType *funcType, const type_bindings_t &bindings,
    camel::core::sem::ResourceSignature *adopted = nullptr) {
    for (const auto &[name, bound] : bindings) {
        if (name.rfind(kClauseBindingPrefix, 0) != 0 || bound == nullptr) {
            continue;
        }
        const std::string_view param = std::string_view(name).substr(kClauseBindingPrefix.size());
        if (bound->code() != TypeCode::Function && bound->code() != TypeCode::Stream) {
            // An open function inside a parameter of any other kind (a struct field, an array's
            // element, a map value, an enum payload): the binding's type says what the call fixed,
            // and the parameter keeps the types its instantiation already substituted while the
            // binding fills its open members. The bound type still carries the template's type
            // variables, so replacing the parameter with it would undo the instantiation.
            for (size_t i = 0; i < funcType->withTypesCount(); ++i) {
                Type *own = funcType->withTypeAt(i);
                if (funcType->argNameAt(i) != param || own == nullptr) {
                    continue;
                }
                Type *filled = fillOpenResources(own, bound);
                if (filled != own) {
                    funcType = funcType->withWithTypeAt(i, filled);
                }
            }
            for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
                Type *own = funcType->normTypeAt(i);
                if (funcType->argNameAt(funcType->withTypesCount() + i) != param ||
                    own == nullptr) {
                    continue;
                }
                Type *filled = fillOpenResources(own, bound);
                if (filled != own) {
                    funcType = funcType->withNormTypeAt(i, filled);
                }
            }
            continue;
        }
        if (bound->code() == TypeCode::Stream) {
            // A stream parameter is read in the position it stands in, exactly as a function
            // parameter with a clause is: the instance carries the stream the call gives it, its
            // own resources and the resources of its element alike, so the consumer in the body
            // pulls with them (`map`, `filter`, `take`, `scan`, `collect`). Whether the body
            // reaches those resources is measured from its nodes, which now read the concrete
            // stream type.
            for (size_t i = 0; i < funcType->withTypesCount(); ++i) {
                Type *own = funcType->withTypeAt(i);
                if (funcType->argNameAt(i) != param || own == nullptr ||
                    own->code() != TypeCode::Stream) {
                    continue;
                }
                Type *filled = fillOpenResources(own, bound);
                if (filled != own) {
                    funcType = funcType->withWithTypeAt(i, filled);
                }
            }
            for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
                Type *own = funcType->normTypeAt(i);
                if (funcType->argNameAt(funcType->withTypesCount() + i) != param ||
                    own == nullptr || own->code() != TypeCode::Stream) {
                    continue;
                }
                Type *filled = fillOpenResources(own, bound);
                if (filled != own) {
                    funcType = funcType->withNormTypeAt(i, filled);
                }
            }
            continue;
        }
        if (adopted != nullptr) {
            const auto &brought = tt::as_ptr<FunctionType>(bound)->resources();
            if (brought.mode == camel::core::sem::ResourceSignature::Mode::Concrete) {
                *adopted = adopted->mode == camel::core::sem::ResourceSignature::Mode::Concrete
                               ? camel::core::sem::both(*adopted, brought)
                               : brought;
            }
        }
        for (size_t i = 0; i < funcType->withTypesCount(); ++i) {
            Type *own = funcType->withTypeAt(i);
            if (funcType->argNameAt(i) != param || own == nullptr ||
                own->code() != TypeCode::Function) {
                continue;
            }
            Type *filled = fillOpenResources(own, bound);
            if (filled != own) {
                funcType = funcType->withWithTypeAt(i, filled);
            }
        }
        for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
            Type *own = funcType->normTypeAt(i);
            if (funcType->argNameAt(funcType->withTypesCount() + i) != param || own == nullptr ||
                own->code() != TypeCode::Function) {
                continue;
            }
            Type *filled = fillOpenResources(own, bound);
            if (filled != own) {
                funcType = funcType->withNormTypeAt(i, filled);
            }
        }
    }
    return funcType;
}

} // namespace

// A function with a `var` parameter given where the candidates call their function argument with
// values: the writeback a call of it makes has no variable in the position the declaration calls
// it with, so the refusal belongs to that argument and is written at it -- the same report for a
// name that carries one declaration and one that carries several. The candidates are the generic
// declarations of the name the arguments were put to.
bool Builder::rejectVarFunctionArgument(
    const std::vector<generic_template_ptr_t> &candidates, const std::vector<Argument> &withInputs,
    const type_vec_t &withTypes) {
    for (size_t i = 0; i < withInputs.size() && i < withTypes.size(); ++i) {
        Type *type = valueTypeOf(withTypes[i]);
        if (type == nullptr || type->code() != TypeCode::Function ||
            withInputs[i].expr == nullptr) {
            continue;
        }
        const auto *func   = tt::as_ptr<FunctionType>(type);
        bool takesVariable = false;
        for (size_t p = 0; p < func->normTypesCount(); ++p) {
            takesVariable = takesVariable || func->normIsVarAt(p);
        }
        if (!takesVariable) {
            continue;
        }
        const bool called =
            std::ranges::any_of(candidates, [&](const generic_template_ptr_t &candidate) {
                return candidate != nullptr && candidate->funcType != nullptr &&
                       i < candidate->funcType->withTypesCount() &&
                       candidate->funcType->withTypeAt(i) != nullptr &&
                       candidate->funcType->withTypeAt(i)->code() == TypeCode::Function;
            });
        if (!called) {
            continue;
        }
        diags_->of(SemanticDiag::ArgumentsRejected)
            .atOrigin(withInputs[i].expr->origin())
            .commit(
                candidates.empty() || candidates.front() == nullptr ? std::string("?")
                                                                    : candidates.front()->name,
                type->toString(),
                "a generic function calls a function argument with values, and a function with a "
                "var parameter must be given a variable");
        return true;
    }
    return false;
}

Type *Builder::recordedType(Type *recorded, const Type *publishedValue) {
    // The record is the checker's type: its clauses are the ones the program wrote, and a
    // function type it states with no clause is one the checker wrote no clause for. The value
    // the type is read for states what the builder published at that position (the actual
    // argument's type, the settled instance's signature); the open positions take those
    // clauses, as the binding path that reads the actual type has always done. A position the
    // published value leaves open stays open. The record's own type is never changed.
    if (recorded == nullptr || publishedValue == nullptr) {
        return recorded;
    }
    return fillOpenResources(recorded, publishedValue);
}

compile_graph_ptr_t Builder::resolveGenericCall(
    const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
    std::vector<Argument> &normInputs, type_vec_t &withTypes, type_vec_t &normTypes,
    const GCT::node_ptr_t &call, Type *expectedResult, const type_bindings_t &explicitTypes) {
    try {
        return instantiateForCallBinding(
            tmpl,
            withInputs,
            normInputs,
            withTypes,
            normTypes,
            call,
            expectedResult,
            explicitTypes);
    } catch (const GenericCallRejected &rejected) {
        // The template was chosen before this point: by the checker's record, or as the one
        // declaration a name carries. A binding refusal is reported against that choice; no
        // other candidate is gathered here, so the builder cannot select a body the record did
        // not name.
        const GCT::TypedTree::TypedNode *typed = typedRecordOf(call);
        const GCT::TypedTree::ResolutionRecord *resolution =
            typed != nullptr ? typed->resolution.get() : nullptr;
        const std::string display = camel::core::displayNameOf(rejected.name);
        if (resolution != nullptr &&
            resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
            rejectAmbiguousCall(
                display,
                strutil::join(normTypes, ", ", [](Type *t) { return t->toString(); }),
                resolution->ambiguity,
                call);
        }
        if (resolution != nullptr &&
            resolution->status == GCT::TypedTree::ResolutionRecord::Status::UnmetCondition) {
            yieldToPipe(call);
            std::vector<std::string> conditions;
            conditions.reserve(resolution->unmetConditions.size());
            for (const auto &part : resolution->unmetConditions) {
                conditions.push_back(unmetConditionText(part));
            }
            std::sort(conditions.begin(), conditions.end());
            conditions.erase(std::unique(conditions.begin(), conditions.end()), conditions.end());
            diags_->of(SemanticDiag::WhenConditionUnmet)
                .atOrigin(call->origin())
                .commit(
                    display,
                    strutil::join(normTypes, ", ", [](Type *t) { return t->toString(); }),
                    strutil::join(conditions, "; ", [](const std::string &s) { return s; }));
            throw BuildAbortException();
        }
        // A function with a `var` parameter given where the declaration calls its function
        // argument with values: the report is made at the argument, as it is for an operator
        // that calls a function argument (`foreach<bump>`), and it is the same report whether the
        // name carries one declaration or several. The declaration's refusal is that one
        // argument's, not the call's written shape.
        if (rejectVarFunctionArgument({tmpl}, withInputs, withTypes)) {
            throw BuildAbortException();
        }
        diags_->of(SemanticDiag::GenericArgumentsMismatch)
            .atOrigin(rejected.call->origin())
            .commit(rejected.name, rejected.arguments, rejected.why, rejected.signature);
        throw BuildAbortException();
    }
}

bool Builder::passedTemplateArgumentOf(
    node_handle_t node, const generic_template_ptr_t &tmpl, PassedTemplateArgument &out,
    std::string &why) {
    if (!genericDrefs_.contains(node)) {
        why = "the argument is not a generic function value; a parameter of a generic function "
              "type takes a generic function (a template, or a template with its 'with' arguments "
              "bound)";
        return false;
    }
    const auto boundIter = boundWithArgs_.find(node);
    const std::vector<Argument> *bound =
        boundIter != boundWithArgs_.end() ? &boundIter->second : nullptr;
    const size_t given            = bound != nullptr ? bound->size() : 0;
    generic_template_ptr_t chosen = tmpl;
    if (chosen == nullptr) {
        // A name with several generic functions: the position's type chose the candidate when the
        // value was accepted there; take it.
        Type *expected = nodeTypeOf(node);
        std::vector<generic_template_ptr_t> fits;
        for (const auto &candidate : genericOverloadsOf(node)) {
            TypeFunctionType *genericType = genericFunctionTypeOf(candidate, given);
            if (genericType != nullptr && expected != nullptr &&
                expected->assignableFrom(genericType)) {
                fits.push_back(candidate);
            }
        }
        if (fits.size() != 1) {
            why = "the name has several generic functions and none of them has the generic "
                  "function type this position expects";
            return false;
        }
        chosen = fits.front();
    }
    const FunctionType *signature = chosen->funcType;
    if (signature == nullptr) {
        why = "the generic function '" + chosen->name + "' has no signature";
        return false;
    }
    const size_t declaredWithCount = signature->withTypesCount();
    if (given > declaredWithCount) {
        why = "the generic function '" + chosen->name + "' has only " +
              std::to_string(declaredWithCount) + " 'with' parameter(s)";
        return false;
    }
    std::vector<size_t> position(given, declaredWithCount);
    std::vector<bool> filled(declaredWithCount, false);
    for (size_t i = 0; i < given; ++i) {
        const Argument &arg = (*bound)[i];
        size_t at           = declaredWithCount;
        if (arg.name.has_value()) {
            for (size_t j = 0; j < declaredWithCount; ++j) {
                if (signature->argNameAt(j) == *arg.name) {
                    at = j;
                    break;
                }
            }
            if (at == declaredWithCount) {
                why = "the generic function '" + chosen->name +
                      "' has no 'with' parameter named '" + *arg.name + "'";
                return false;
            }
        } else {
            for (size_t j = 0; j < declaredWithCount; ++j) {
                if (!filled[j]) {
                    at = j;
                    break;
                }
            }
            if (at == declaredWithCount) {
                why = "the generic function '" + chosen->name + "' takes no more 'with' arguments";
                return false;
            }
        }
        if (filled[at]) {
            why = "the 'with' parameter '" + std::string(signature->argNameAt(at)) + "' of '" +
                  chosen->name + "' is bound twice";
            return false;
        }
        filled[at]  = true;
        position[i] = at;
    }
    out.tmpl = chosen;
    out.withNames.clear();
    out.withTypes.clear();
    out.withValues.clear();
    for (size_t j = 0; j < declaredWithCount; ++j) {
        if (!filled[j]) {
            continue;
        }
        size_t which = 0;
        for (; which < given; ++which) {
            if (position[which] == j) {
                break;
            }
        }
        if (signature->withIsConstasAt(j)) {
            why = "the 'with' parameter '" + std::string(signature->argNameAt(j)) +
                  "' of generic function '" + chosen->name +
                  "' is a compile-time constant, which a generic function value cannot carry";
            return false;
        }
        Type *type = substituteTypeVars(signature->withTypeAt(j), chosen->outerBindings);
        if (type == nullptr || containsTypeVar(type) || containsTypeCall(type) ||
            GCT::hasTypeOfPlaceholder(type)) {
            why = "the type of the 'with' parameter '" + std::string(signature->argNameAt(j)) +
                  "' of generic function '" + chosen->name +
                  "' is not a concrete type, so the value cannot carry it";
            return false;
        }
        out.withNames.emplace_back(signature->argNameAt(j));
        out.withTypes.push_back(type);
        out.withValues.push_back((*bound)[which].node);
    }
    return true;
}

compile_graph_ptr_t Builder::instantiateForCallBinding(
    const generic_template_ptr_t &tmpl, std::vector<Argument> &withInputs,
    std::vector<Argument> &normInputs, type_vec_t &withTypes, type_vec_t &normTypes,
    const GCT::node_ptr_t &call, Type *expectedResult, const type_bindings_t &explicitTypes) {
    // A literal rule set a call writes as a `with` value decides the dependent types of the
    // declaration at this call: the instance is bound and checked against that signature, and the
    // value bindings at the end make the instance's own concrete type and key carry the choice.
    camel::core::type::type_bindings_t valueBindings;
    FunctionType *signature = resolveDependentCallSignature(
        tmpl->funcType,
        withInputs,
        withTypes,
        tmpl->name,
        call,
        &valueBindings);
    // The declaration's own parameter types, before the explicit types are put into it: the
    // resource binding an instance key carries is read from the declared position, exactly as an
    // inferred call reads it, so the two spellings join one instance and one key.
    FunctionType *const declaredSignature = signature;
    // The type arguments a call wrote with `::<...>` are its types for the instance: they are put
    // into the signature before anything is bound, so no argument and no expected result can solve
    // one of them again or widen it (`f::<int>(x)` is an instance of `int`, whatever `x` is).
    // From here on the binding is the one an inferred call with the same types makes, and every
    // binding the call derives -- the with arguments' resources and value bindings included --
    // is that one set.
    if (!explicitTypes.empty()) {
        signature = substituteFunctionType(signature, explicitTypes);
    }
    // A `constas n: T` parameter is bound by an argument written at its position, in the angle
    // brackets or the parentheses: a compile-time constant, not a runtime one. It selects the
    // instance and is then dropped from the call's inputs (design principles 7.4). A declaration
    // may have any number of them, in any position.
    const size_t declaredWithCount = signature->withTypesCount();
    const size_t withCount         = declaredWithCount - signature->withConstasCount();
    const size_t declaredNormCount = signature->normTypesCount();
    const size_t normCount         = declaredNormCount - signature->normConstasCount();
    // The ordinary parameter of each runtime argument: the `constas` parameters are not ones.
    std::vector<size_t> runtimeIndices;
    runtimeIndices.reserve(normCount);
    for (size_t i = 0; i < declaredNormCount; ++i) {
        if (!signature->normIsConstasAt(i)) {
            runtimeIndices.push_back(i);
        }
    }
    std::vector<size_t> runtimeWithIndices;
    for (size_t i = 0; i < declaredWithCount; ++i) {
        if (!signature->withIsConstasAt(i)) {
            runtimeWithIndices.push_back(i);
        }
    }
    // The parameter of the runtime argument `i`, over all the declared parameters (`with` ones
    // first): the `constas` parameters are not runtime arguments and have none.
    const auto signatureIndexAt = [&](size_t i) {
        return i < withCount ? runtimeWithIndices[i]
                             : declaredWithCount + runtimeIndices[i - withCount];
    };
    // The arguments that name a generic function themselves: they have no type yet.
    std::vector<generic_template_ptr_t> waiting(withCount + normCount);
    const auto typesText = [&](const type_vec_t &types, size_t offset) {
        std::string text;
        for (size_t i = 0; i < types.size(); ++i) {
            const generic_template_ptr_t &generic =
                offset + i < waiting.size() ? waiting[offset + i] : nullptr;
            text += (i == 0 ? "" : ", ") +
                    (generic ? "<generic " + generic->name + ">" : types[i]->toString());
        }
        return text;
    };
    const auto argTypesStr = [&] {
        return withTypes.empty() ? std::format("({})", typesText(normTypes, withCount))
                                 : std::format(
                                       "<{}> ({})",
                                       typesText(withTypes, 0),
                                       typesText(normTypes, withCount));
    };
    const auto reject = [&](const std::string &why) {
        throw GenericCallRejected{
            call,
            tmpl->name,
            argTypesStr(),
            why,
            tmpl->name + ": " + signature->toString()};
    };
    if (declaredWithCount != withTypes.size()) {
        // Every argument written in the parentheses (`take(xs, 2)`): say which parameters
        // are with-parameters and how the call is written.
        if (withTypes.empty() && normCount > 0 &&
            declaredWithCount + declaredNormCount == normTypes.size() &&
            signature->argNamesCount() >= declaredWithCount + declaredNormCount) {
            const auto names = [&](size_t from, size_t count) {
                std::string out;
                for (size_t i = 0; i < count; ++i) {
                    out += (i == 0 ? "" : ", ") + std::string(signature->argNameAt(from + i));
                }
                return out;
            };
            const std::string withs = names(0, declaredWithCount), norms = [&] {
                std::string out;
                for (size_t i = 0; i < normCount; ++i) {
                    out += (i == 0 ? "" : ", ") +
                           std::string(signature->argNameAt(signatureIndexAt(withCount + i)));
                }
                return out;
            }();
            reject(
                std::format(
                    "it takes '{}' in angle brackets, not in the parentheses: write {}<{}>({}){}",
                    withs,
                    tmpl->name,
                    withs,
                    norms,
                    normCount == 1 ? std::format(" or {}->{}<{}>", norms, tmpl->name, withs)
                                   : std::string()));
        }
        reject(
            std::format(
                "it takes {} with-argument(s) and {} were given",
                declaredWithCount,
                withTypes.size()));
    }
    // A call may leave a `constas` parameter out that the declaration writes a default for: the
    // value is the declaration's constant, as it is for any parameter a call leaves out (design
    // principles 6.4), and it is completed here so that the arity below is the one the
    // declaration has.
    const std::vector<std::optional<ParameterDefaultValue>> *normDefaults = nullptr;
    if (const auto registered = defaults_.find(tmpl.get()); registered != defaults_.end()) {
        normDefaults = &registered->second.norm;
    }
    completeConstasDefaults(signature, normDefaults, normInputs, &normTypes);
    if (declaredNormCount != normTypes.size()) {
        // A call that stops before a `constas` parameter is missing its value, not only an
        // argument: say so, since the value is not a runtime one.
        if (normTypes.size() < declaredNormCount && signature->normIsConstasAt(normTypes.size())) {
            diags_->of(SemanticDiag::ConstasArgumentMissing)
                .atOrigin(call->origin())
                .commit(std::string(signature->argNameAt(declaredWithCount + normTypes.size())));
            throw BuildAbortException();
        }
        reject(
            std::format(
                "it takes {} argument(s) and {} were given",
                declaredNormCount,
                normTypes.size()));
    }
    ConstasValues constas;
    ExtentValues extents;
    takeConstasValues(
        signature,
        withInputs,
        &withTypes,
        normInputs,
        &normTypes,
        call,
        constas,
        extents);
    const auto inputAt = [&](size_t i) -> Argument & {
        return i < withCount ? withInputs[i] : normInputs[i - withCount];
    };
    const auto typeAt = [&](size_t i) -> Type *& {
        return i < withCount ? withTypes[i] : normTypes[i - withCount];
    };
    for (size_t i = 0; i < withCount + normCount; ++i) {
        if (auto generic = genericDrefs_.find(inputAt(i).node); generic != genericDrefs_.end()) {
            waiting[i] = generic->second.one();
        }
    }
    // A parameter by its position among all parameters (`with` ones first), with the `constas`
    // values of the call applied to the extents it writes.
    const auto patternAt = [&](size_t i) {
        const size_t at = signatureIndexAt(i);
        Type *pattern   = at < declaredWithCount ? signature->withTypeAt(at)
                                                 : signature->normTypeAt(at - declaredWithCount);
        return substituteExtentValues(pattern, extents);
    };
    const auto actualAt = [&](size_t i) { return valueTypeOf(typeAt(i)); };
    // The parameter this call binds is the position each argument stands in, and whether a stream
    // may stand there is the type layer's question (`streamInValuePosition`). The refusal is made
    // before the substitution, because afterwards `T` bound to the stream's own type looks exactly
    // like the argument and the rule would have nothing left to compare. The program that wants a
    // value writes `->collect` or a `loop`, which the diagnostic's help says.
    for (size_t i = 0; i < withCount + normCount; ++i) {
        if (waiting[i]) {
            continue;
        }
        Type *actual  = actualAt(i);
        Type *pattern = patternAt(i);
        if (streamInValuePosition(actual, pattern) == nullptr) {
            continue;
        }
        const GCT::node_ptr_t &at = inputAt(i).expr != nullptr ? inputAt(i).expr : call;
        diags_->of(SemanticDiag::StreamInValuePosition)
            .atOrigin(at->origin())
            .commit(actual->toString());
        throw BuildAbortException();
    }
    // The type a variable is bound to here: a range in a parameter that states an array (`xs: T[]`)
    // binds the variable to the element the range's array has, so the position states an array and
    // the range answers with its own (design principles 7.4), as the conversion does once the
    // callee is known (`coerceTo`). Every other actual type is what the argument writes.
    const auto bindingActualAt = [&](size_t i) -> Type * {
        Type *actual  = actualAt(i);
        Type *pattern = patternAt(i);
        if (rangeEntersArray(pattern, actual)) {
            return rangeArrayType();
        }
        // An array argument in a stream position (`collect([1, 2])` with `s: T..`) is the pure
        // stream of the array's element type while the position's variables are bound, as an
        // ordinary call reads it: `T` binds the element the array has, and a concrete element is
        // checked when the argument is held to it. The insertion itself is made by the graph
        // builder once the instance is known (`coerceTo`).
        if (i >= withCount && pattern != nullptr && actual != nullptr &&
            pattern->code() == TypeCode::Stream && actual->code() == TypeCode::Array) {
            const auto *stream = tt::as_ptr<StreamType>(pattern);
            const auto *array  = tt::as_ptr<ArrayType>(actual);
            if (stream != nullptr && array != nullptr) {
                if (isUntypedArrayType(actual)) {
                    return pattern;
                }
                camel::core::sem::ResourceSignature pure;
                pure.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
                return StreamType::create(array->elemType(), pure);
            }
        }
        return actual;
    };
    // The variables the arguments bound so far: a parameter is described as this call made it, and
    // a report is made after the binding pass that found it, so the table is read where it stands.
    const type_bindings_t *boundSoFar = nullptr;
    // `note`, when given, receives the sentence that says which instance the value came from
    // (` (k = true in this instance)`), or stays empty when the parameter names no value the call
    // settled. The sentence is the report's own ending, so the caller that writes it adds the note
    // after everything else it says.
    const auto describe = [&](size_t i, std::string *note = nullptr) {
        const size_t signatureIndex = signatureIndexAt(i);
        const std::string paramName = signatureIndex < signature->argNamesCount()
                                          ? std::string(signature->argNameAt(signatureIndex))
                                          : "?";
        // The parameter as this call made it: a value it settles is the instance's, so the type is
        // the one the reader is looking at, and what the value is says which instance that is.
        Type *pattern = patternAt(i);
        if (boundSoFar != nullptr) {
            pattern = substituteTypeVars(pattern, *boundSoFar);
        }
        std::string bindingNote;
        const std::string shown =
            describeTypeForReport(pattern, nullptr, constasValueBindings(constas), &bindingNote);
        if (note != nullptr) {
            *note = bindingNote.empty() ? std::string() : " (" + bindingNote + " in this instance)";
        }
        return std::format(
            "{} {} {}, but its parameter '{}: {}'",
            i < withCount ? "with-argument" : "argument",
            (i < withCount ? i : i - withCount) + 1,
            waiting[i] ? "is the generic function '" + waiting[i]->name + "'"
                       : "has type '" + actualAt(i)->toString() + "'",
            paramName,
            shown);
    };
    // The call's checker record. Where the record selected this declaration and kept the checked
    // copy of the instance, the identity it states is what the instance is built from: the whole
    // bindings the copy walk bound (the resolver's, the enclosing instance's and the hidden
    // callable-template bindings), the tuples its receiver parameters' generic function values
    // take, and the key and concrete type the copy is kept under. The binding plan below is kept
    // for a call whose record states no copy (a resource-generic template, a form the checker
    // leaves the builder to check), and a round the record has no answer for.
    const GCT::TypedTree::TypedNode *const callTyped =
        call != nullptr ? typedRecordOf(call) : nullptr;
    const GCT::TypedTree::ResolutionRecord *const recorded =
        callTyped != nullptr ? callTyped->resolution.get() : nullptr;
    // The declaration the record names: the template when the candidate carried one, else its
    // node (a native generic keeps the node, and a written signature alone does not name one
    // declaration among two that write the same types).
    const bool recordedTemplate =
        recorded != nullptr &&
        recorded->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
        (recorded->selectedTemplate != nullptr
             ? recorded->selectedTemplate == tmpl->decl.get()
             : recorded->selectedNode != nullptr && recorded->selectedNode == tmpl->func);
    // A node of a static expansion is walked once per round and the record keeps each round's
    // answer by its round path; the record's own bindings, key, type and copy are the last round
    // walked. A round's answer carries the bindings that round checked with and the copy it made.
    const GCT::TypedTree::TypeOfRoundPath &roundPath                   = sharedRoundPath();
    const GCT::TypedTree::ResolutionRecord::RoundAnswer *recordedRound = nullptr;
    if (recorded != nullptr && !roundPath.empty()) {
        if (const auto found = recorded->rounds.find(roundPath); found != recorded->rounds.end()) {
            recordedRound = &found->second;
        }
    }
    // The record answers this walk: the walk is outside every round and the record is not a
    // round's, or the round the walk is in is on the record.
    const bool recordedHere = recordedTemplate && (roundPath.empty() ? recorded->rounds.empty()
                                                                     : recordedRound != nullptr);
    // The checker's copy of the instance. A resource-generic template's record names the
    // declaration's body (the checker checks that body once; the builder makes the per-resource
    // instance), and a call without a key has no copy; only a key with a body, or a round's copy
    // of an ordinary template, is the instance the checker checked.
    const bool resourceTemplate =
        tmpl->decl != nullptr && camel::compile::isResourceGenericTemplate(*tmpl->decl);
    const GCT::Node *recordedBody = nullptr;
    if (recordedHere && !resourceTemplate) {
        recordedBody = recordedRound != nullptr
                           ? recordedRound->checkedBody
                           : (recorded->instanceKey.empty() ? nullptr : recorded->checkedBody);
    }
    // A record that names a copy for this walk names the instance the builder builds: the key
    // and concrete type it is kept under. A copy of a template with no type variable (only
    // `constas` or `with` parameters) has no bindings: its key alone names it. A record that
    // carries the copy but not its identity does not say which instance the checker checked, and
    // the builder does not bind the declaration again and choose another instance: that is the
    // compiler's own error.
    const bool hasCopyIdentity =
        recordedHere && recordedBody != nullptr &&
        (recordedRound != nullptr
             ? !recordedRound->copyKey.empty() && recordedRound->copyType != nullptr
             : !recorded->instanceKey.empty() && recorded->instanceType != nullptr);
    if (recordedHere && recordedBody != nullptr && !hasCopyIdentity) {
        reportInternalError(
            call,
            std::format(
                "the checker's record of the generic call to '{}' names a checked copy of the "
                "instance without the identity it was checked at",
                tmpl->name));
    }
    // The bindings the walk that made the copy bound, whole; an instance with no type variable
    // has none, and the builder takes them as the record states them.
    const type_bindings_t *recordedBindings =
        hasCopyIdentity
            ? (recordedRound != nullptr ? &recordedRound->copyBindings : &recorded->copyBindings)
            : nullptr;
    // A resource-generic template has no checked copy: the checker records the instance identity
    // itself, the effect arguments the call's values give each open parameter among them. The
    // builder builds that identity's instance; it does not derive the effect arguments again.
    const type_bindings_t *recordedResourceBindings = nullptr;
    if (resourceTemplate && recordedHere && recorded != nullptr) {
        const type_bindings_t &stated =
            recordedRound != nullptr ? recordedRound->bindings : recorded->bindings;
        if (!stated.empty()) {
            recordedResourceBindings = &stated;
        }
    }
    const type_bindings_t *const bindingsFromRecord =
        recordedBindings != nullptr ? recordedBindings : recordedResourceBindings;
    const bool recordedBindingsUsed                        = bindingsFromRecord != nullptr;
    type_bindings_t bindings                               = explicitTypes;
    boundSoFar                                             = &bindings;
    const std::function<bool(Type *, Type *)> bindEntering = [&](Type *pattern, Type *actual) {
        type_bindings_t attempt = bindings;
        if (bindTypeVars(pattern, actual, attempt)) {
            bindings = std::move(attempt);
            return true;
        }
        TupleType *tagged = asTagged(pattern);
        if (tagged == nullptr) {
            return false;
        }
        if (tagged->isNullable() && actual->code() == TypeCode::Void) {
            return true;
        }
        return bindEntering(tagged->payloadType(), actual);
    };
    // Whether the argument at `i` is a literal written there — a number, a composite literal, or an
    // expression of literals only that folds to one. A literal's own type is the default its kind
    // has (design principles 7.1): the type of the position it is passed to is what it takes, so
    // the position has its say before the literal is bound. A name is a value of its type, even
    // when a `let` bound it to a constant, and keeps it: a value is not converted.
    const auto literalArgument = [&](size_t i) {
        const GCT::node_ptr_t &expr = inputAt(i).expr;
        if (expr == nullptr) {
            return false;
        }
        if (literalValueOfExpr(expr).has_value()) {
            return true;
        }
        if (expr->type() != GCT::NodeKind::DATA || expr->data() == nullptr ||
            expr->data()->type() == nullptr) {
            return false;
        }
        // A composite literal takes the type of its position, and so does a text or a boolean
        // literal: their type is the type the position asks for as much as a number's default is
        // (a text literal enters a text position, and nowhere else). The two data a literal
        // argument is not written as are the hole (`ref`), which stands for a value, and `null`
        // (`void`), which states nothing about a variable.
        const TypeCode code = expr->data()->type()->code();
        return code != TypeCode::Ref && code != TypeCode::Void;
    };
    if (recordedBindingsUsed) {
        bindings = *bindingsFromRecord;
        // The arguments are still unified against the positions so two values that write different
        // resources are recorded and reported by this build: the record names the selected
        // declaration and its instance, and the conflict between the two values is this build's
        // report. The unification starts as the binding plan does and writes only a scratch copy:
        // the bindings the instance is built from stay the record's, and a conflict it records is
        // kept for the report.
        type_bindings_t probe = explicitTypes;
        for (size_t i = 0; i < withCount + normCount; ++i) {
            if (!waiting[i] && !literalArgument(i)) {
                unifyTypeVars(patternAt(i), bindingActualAt(i), probe);
            }
        }
        if (expectedResult != nullptr && expectedResult->code() != TypeCode::Void &&
            signature->hasExitType()) {
            unifyTypeVars(
                substituteExtentValues(signature->exitType(), extents),
                expectedResult,
                probe);
        }
    }
    if (!recordedBindingsUsed) {
        // 1. Each variable takes the type found at its first binding position. An argument that is
        // not of the form of a `T?` / `T!` parameter enters it (design principles 3.7), so it
        // binds the variables of the payload: `or_zero(5, 0)` with `x: T?` gives
        // `T = int`. `null` binds nothing.
        //
        // The positions whose argument has a named type come first, and the ones whose argument is
        // an unnamed struct second (isUnnamedStructArgument), as a call binds the signature's
        // variables: a `T?` payload and a variable that a later named argument determines are bound
        // the same way whichever of the two comes first in the signature.
        // The explicit type arguments of the call are the first bindings: the signature was
        // substituted with them above, so the positions that mention them no longer hold a variable
        // and nothing below can give a different type to the same name.
        // 1. The arguments that have a type of their own bind the variables they mention first, as
        // they always have: what a value says about a variable stands, and the position a call
        // stands in never converts it (design principles 7.1). A literal argument is left to the
        // position.
        //
        // A parameter whose type holds a type function of one of its own variables states a type
        // only once that variable is bound: `f: (acc: U, item: FoldItem<T>) => U` cannot be
        // compared with a function value until `T` is, since the position the value has to fit is
        // the type the function computes (design principles 7.6). The call's `with` arguments stand
        // before the ordinary ones, so that position is met before the argument that says what its
        // `T` is, and binding in the order the parameters are written would read it as an argument
        // that does not fit. It is therefore tried again after the arguments have bound what they
        // say (step 4): a position that binds nothing there is the rejection it was -- the order
        // says which argument a variable comes from, never whether a position binds.
        const auto rejectPosition = [&](size_t i) {
            std::string note;
            reject(
                describe(i, &note) + " needs a type of that form to bind its type variables" +
                note);
        };
        // The positions whose parameter holds a type function of one of its variables, met before
        // the argument that binds it: the variables their other positions state bind when they are
        // met, and the position is tried again, below, once the arguments have said what the
        // variables of the type function are (the array or range the call reduces, and then the
        // literals).
        std::vector<size_t> waitsForComputedType;
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < withCount + normCount; ++i) {
                if (waiting[i] || literalArgument(i) ||
                    isUnnamedStructArgument(actualAt(i)) != (pass == 1)) {
                    continue;
                }
                if (bindEntering(patternAt(i), bindingActualAt(i))) {
                    continue;
                }
                if (containsTypeCall(patternAt(i))) {
                    // A parameter that states a type function of a variable (`FoldItem<T>`) is
                    // compared only once that variable is bound, but the positions beside the type
                    // function state variables of their own (`f`'s `acc: U`), and this position is
                    // the first one that says what they are: the call binds its `with` positions in
                    // the declaration's order. Bind what the pattern states with the argument now,
                    // and leave the type function to the retry below.
                    Type *actual = bindingActualAt(i);
                    if (actual != nullptr && !containsTypeVar(actual) &&
                        !containsTypeCall(actual) && !GCT::hasTypeOfPlaceholder(actual)) {
                        bindTypeVars(patternAt(i), actual, bindings);
                    }
                    waitsForComputedType.push_back(i);
                    continue;
                }
                rejectPosition(i);
            }
        }
        // 2. A variable that its first binding position left open (the argument there is `null`, or
        // a generic function that is still waiting) takes the type found at any other value
        // occurrence: the constraints of all arguments are collected before any is held to its
        // parameter.
        for (size_t i = 0; i < withCount + normCount; ++i) {
            if (!waiting[i] && !literalArgument(i)) {
                unifyTypeVars(patternAt(i), bindingActualAt(i), bindings);
            }
        }
        // 3. The callee's result type aligned with the type of the position the call stands in
        // solves every variable it mentions (design principles 7.1, 7.5; the rule on
        // `expected-type-through-literals-and-calls`): not only a variable that appears in the
        // result alone, and not only one no value argument mentions. It stands before the literals,
        // which take the type it gives them: `keep([1.0, 2.0], 2)` in an `f32[]` position is `T =
        // f32` and the array is an `f32[]`, each element converted once from the value written, and
        // a value that already has a type is the type error it was (an `f64` value in an `f32`
        // position).
        //
        // A `void` position is the absence of a requirement, not one: a value written where nothing
        // is wanted is discarded (`let x = <call>`), and it solves no variable — otherwise a
        // result-only variable would be solved to `void` and the call would be an instance of
        // `void`.
        //
        // The position is a requirement, not an argument: a variable an argument already solved
        // stands as the argument gave it. An expected open function type is a position the result
        // enters, so it must not erase the clause the argument let the instance promise (a pass
        // over a function that is `pure` stays `pure` when the pass is itself an argument of
        // another call).
        if (expectedResult != nullptr && expectedResult->code() != TypeCode::Void &&
            signature->hasExitType()) {
            unifyTypeVarsWithPosition(
                substituteExtentValues(signature->exitType(), extents),
                expectedResult,
                bindings);
        }
        // 4. The literals: what they are written as fills a variable nothing else fixed and does
        // not override the type the position gave it. The ordinary arguments' literals stand first:
        // the array or range a call reduces is one of them, and what it says about the container is
        // what the computed-type parameters are waiting for. The `with` arguments' literals come
        // after the positions that read a value's own type, so a literal written for an accumulator
        // takes the type the function value states for it (`0` in `fold<f, 0>` is the `float` `f`
        // adds in).
        const auto retryComputedType = [&](bool rejectIfStillWaiting) {
            for (const size_t i : waitsForComputedType) {
                if (!bindEntering(patternAt(i), bindingActualAt(i)) && rejectIfStillWaiting) {
                    rejectPosition(i);
                }
            }
        };
        const auto bindLiterals = [&](bool withPositions) {
            for (size_t i = 0; i < withCount + normCount; ++i) {
                if (waiting[i] || !literalArgument(i) || (i < withCount) != withPositions) {
                    continue;
                }
                if (!bindEntering(patternAt(i), bindingActualAt(i))) {
                    rejectPosition(i);
                }
            }
        };
        bindLiterals(false);
        retryComputedType(false);
        bindLiterals(true);
        retryComputedType(true);
    }
    // A receiver parameter whose type is itself a generic function type (`p: Pass`): the
    // receiver's overall type arguments give that type a concrete function type (`Pass` at `F`
    // is `(f: F) => F!`), but the parameter does not carry that function type. It carries the
    // template the caller passed, as the tuple of the template's bound `with` argument values, and
    // its type in the instance is that tuple. The template's identity (its qualified name and the
    // `with` parameters its value binds) joins the hidden binding and so the instance key: two
    // receivers that pass different templates are two instances, and one template is one
    // instance however the body applies it. The checker computes the same tuple and the same
    // identity from the same value and the same declaration.
    std::vector<GenericValueParameter> genericValueParameters;
    for (size_t i = 0; i < withCount + normCount; ++i) {
        Type *pattern = substituteTypeVars(patternAt(i), bindings);
        if (pattern == nullptr || pattern->code() != TypeCode::TypeFunc ||
            !static_cast<TypeFunctionType *>(pattern)->functionValue()) {
            continue;
        }
        const size_t at = signatureIndexAt(i);
        const std::string name(signature->argNameAt(at));
        if (name.empty()) {
            continue;
        }
        const node_handle_t valueNode = inputAt(i).node;
        std::string why;
        PassedTemplateArgument passed;
        if (!passedTemplateArgumentOf(valueNode, waiting[i], passed, why)) {
            reject(why);
        }
        std::vector<std::string> boundNames;
        std::vector<Type *> boundTypes;
        boundNames.reserve(passed.withNames.size());
        boundTypes.reserve(passed.withTypes.size());
        for (size_t j = 0; j < passed.withNames.size(); ++j) {
            boundNames.push_back(passed.withNames[j]);
            boundTypes.push_back(passed.withTypes[j]);
        }
        const camel::core::module::Module *declaring = passed.tmpl->module.get();
        const std::string moduleIdentity =
            context_ != nullptr && declaring != nullptr
                ? context_->moduleIdentity(*declaring)
                : (declaring != nullptr ? declaring->name() : std::string());
        const std::string identityText = passedTemplateIdentityText(
            moduleIdentity,
            passed.tmpl->decl != nullptr ? passed.tmpl->decl->qualifiedName
                                         : templateQualifiedNameOf(*passed.tmpl),
            boundNames);
        const std::string hiddenName = passedTemplateBindingName(name);
        if (findTypeBinding(bindings, hiddenName) == nullptr) {
            bindings.emplace_back(hiddenName, passedTemplateIdentityType(identityText));
        }
        Type *tupleType = passedTemplateParameterType(boundTypes);
        genericValueParameters.push_back(
            GenericValueParameter{name, passed.tmpl, std::move(boundNames), tupleType});
        signature = at < declaredWithCount
                        ? signature->withWithTypeAt(at, tupleType)
                        : signature->withNormTypeAt(at - declaredWithCount, tupleType);
        // The value the call passes is the tuple of the template's bound `with` argument values;
        // the template itself is not a runtime value and no function value is made of it.
        node_handle_t packed =
            fillStaticValues(tupleType, passed.withValues, call, "gir.generic.value");
        if (packed == nullptr) {
            reject(
                "the bound 'with' arguments of the generic function '" + passed.tmpl->name +
                "' cannot be passed to parameter '" + name + "' as a value");
        }
        inputAt(i).node = packed;
        typeAt(i)       = tupleType;
        waiting[i]      = nullptr;
    }
    // 5. The waiting arguments, as long as one of them can be given its types: the parameter
    // it is passed to, with what is known so far, is the function it has to be; its instance
    // then says what is still open in that parameter (its return type).
    std::vector<std::string> reasons(waiting.size());
    {
        // A candidate here is tried for the parameter it is passed to, and one whose body does not
        // compile for the types so far is not one that can be given them: those bodies are quiet
        // (`SpeculativeInstantiation`) and the search goes on. Every other diagnostic this function
        // makes -- the argument form, a `constas` value that is not constant, a condition that
        // cannot be answered -- is the call's verdict and is reported the moment it is made.
        SpeculativeInstantiation attempts(*this);
        for (bool progress = true; progress;) {
            progress = false;
            for (size_t i = 0; i < waiting.size(); ++i) {
                if (!waiting[i]) {
                    continue;
                }
                Type *wanted = substituteTypeVars(patternAt(i), bindings);
                if (wanted->code() == TypeCode::TypeVar && waiting[i]->decl != nullptr &&
                    camel::compile::isResourceGenericTemplate(*waiting[i]->decl)) {
                    // A resource-generic function value handed to a position whose type is still
                    // open (a type variable): the open callback resources stay open, and the
                    // position takes the declared function type as the value's type. This is the
                    // ordinary function-value reading (a transform such as `jvp(use)` receives
                    // the function itself); a concrete function type specializes it instead.
                    Type *openType = waiting[i]->funcType;
                    if (bindEntering(patternAt(i), openType)) {
                        wanted = openType;
                    }
                }
                if (wanted->code() != TypeCode::Function) {
                    reasons[i] = wanted->code() == TypeCode::TypeVar
                                     ? "its parameter has no type of its own for it to take"
                                     : "its parameter is not a function";
                    continue;
                }
                if (inputAt(i).expr != nullptr && boundWithArgs_.contains(inputAt(i).node)) {
                    std::string partialWhy;
                    if (node_handle_t partial = genericPartialValueFor(
                            inputAt(i).node,
                            tt::as_ptr<FunctionType>(wanted),
                            inputAt(i).expr,
                            partialWhy)) {
                        inputAt(i).node = partial;
                        typeAt(i)       = valueTypeOf(nodeTypeOf(partial));
                        waiting[i]      = nullptr;
                        unifyTypeVars(patternAt(i), actualAt(i), bindings);
                        progress = true;
                        continue;
                    }
                }
                compile_graph_ptr_t instance = instantiateGenericAs(
                    waiting[i],
                    tt::as_ptr<FunctionType>(wanted),
                    inputAt(i).expr,
                    reasons[i]);
                if (instance == nullptr) {
                    // A resource-generic function's declaration states the type of its value as
                    // much as a value of its own does: where the instance the position so far
                    // states cannot be given to it (the clause the arguments bound is tighter than
                    // the open parameters its declaration takes and returns), the variables that
                    // position mentions take the join with the declared function type, and the
                    // instance is tried again. A value that writes no clause fits the open type;
                    // the position stays the requirement it was. A record's bindings are the
                    // checker's and are not widened here.
                    if (!recordedBindingsUsed && waiting[i]->decl != nullptr &&
                        camel::compile::isResourceGenericTemplate(*waiting[i]->decl)) {
                        type_bindings_t widened = bindings;
                        if (unifyTypeVars(patternAt(i), waiting[i]->funcType, widened)) {
                            bool moved = widened.size() != bindings.size();
                            for (size_t k = 0; !moved && k < bindings.size(); ++k) {
                                moved = widened[k].first != bindings[k].first ||
                                        widened[k].second != bindings[k].second;
                            }
                            if (moved) {
                                bindings = std::move(widened);
                                progress = true;
                                continue;
                            }
                        }
                    }
                    // The generic function is the value the position's type fills from the
                    // declaration's written defaults (expressions 6.1): an instance at the
                    // leading parameters the position states, the trailing ones it leaves out
                    // passed from their defaults.
                    if (node_handle_t filled = filledGenericValueFor(
                            waiting[i],
                            tt::as_ptr<FunctionType>(wanted),
                            inputAt(i).expr,
                            reasons[i]);
                        filled != 0) {
                        inputAt(i).node = filled;
                        typeAt(i)       = valueTypeOf(nodeTypeOf(inputAt(i).node));
                        waiting[i]      = nullptr;
                        unifyTypeVars(patternAt(i), actualAt(i), bindings);
                        progress = true;
                    }
                    continue;
                }
                inputAt(i).node = createFuncDataNode(instance, true, false);
                typeAt(i)       = valueTypeOf(nodeTypeOf(inputAt(i).node));
                waiting[i]      = nullptr;
                unifyTypeVars(patternAt(i), actualAt(i), bindings);
                progress = true;
            }
        }
        // The function this call takes is decided: past here the builder reports where it always
        // did, so the instance the call takes is built with its own errors being the program's.
        attempts.close();
    }
    std::vector<std::string> names, open;
    GCT::collectTypeVarsWithoutPlaceholders(signature, names);
    for (const std::string &name : names) {
        Type *bound = findTypeBinding(bindings, name);
        if (bound == nullptr) {
            open.push_back(name);
            continue;
        }
        // A variable the arguments bound to a type that states no element type is not inferred:
        // the only argument that mentions it was an empty literal, which says no element type and
        // leaves the position to say one, and a generic parameter states none (design principles
        // 7.1, 7.2). `void` is the "no value" marker, not an element type, so the binding is not
        // a type the call can be made at.
        if (isElementTypeUnstated(bound)) {
            diags_->of(SemanticDiag::FunctionTypeArgumentNotInferred)
                .atOrigin(call->origin())
                .commit(name, tmpl->name);
            throw BuildAbortException();
        }
    }
    const std::string openText = strutil::join(open, ", ", [](const std::string &n) { return n; });
    for (size_t i = 0; i < waiting.size(); ++i) {
        if (waiting[i]) {
            std::string note;
            reject(
                std::format(
                    "{} cannot be given its types{}: {}",
                    describe(i, &note),
                    open.empty() ? std::string()
                                 : " while the type variable(s) " + openText + " of '" +
                                       tmpl->name + "' are not determined by the other arguments",
                    reasons[i]) +
                note);
        }
    }
    if (!open.empty()) {
        reject(
            "the type variable(s) " + openText +
            " cannot be determined from the arguments or expected result; give an expected type "
            "or explicit " +
            tmpl->name + "::<...> type arguments");
    }
    // ...and then every argument is held to its parameter exactly as for an ordinary function.
    for (size_t i = 0; i < withCount + normCount; ++i) {
        Type *wanted = substituteTypeVars(patternAt(i), bindings);
        if (containsTypeVar(wanted)) {
            std::string note;
            reject(describe(i, &note) + " leaves a type variable without a type" + note);
        }
        // A parameter that leaves a resource open anywhere in its type takes it from the
        // argument here as it does after the instance is made: the position is the member
        // recursion, so a stream element, an array element, a field or a payload is checked
        // with the resources the argument carries. The binding the instance gets is added
        // below with the same fill; this only lets the argument reach that point.
        if (actualAt(i) != nullptr && isOpenResource(wanted)) {
            wanted = fillOpenResources(wanted, actualAt(i));
        }
        if (entersImplicitly(wanted, actualAt(i))) {
            continue;
        }
        // A range where the parameter states the array of its integers (`xs: T[]` with the
        // variable bound, or a written `int[]`): the position expects an array, and the range
        // answers with the one the library declares for it, as it does for an ordinary call.
        if (rangeEntersArray(wanted, actualAt(i))) {
            if (node_handle_t entered = checkValue(inputAt(i).node, wanted, inputAt(i).expr)) {
                inputAt(i).node = entered;
                typeAt(i)       = wanted;
                continue;
            }
        }
        // An array in a stream position of a generic instance enters as the pure stream it is
        // read as (`collect([1, 2])` with `T` bound to the element): the position's variable was
        // bound from the array's element above, and the concrete element the instance fixed is
        // held to that element here. The insertion is the one every argument enters through
        // (`coerceTo`).
        if (i >= withCount && wanted->code() == TypeCode::Stream && actualAt(i) != nullptr &&
            actualAt(i)->code() == TypeCode::Array) {
            const auto *stream = tt::as_ptr<StreamType>(wanted);
            Type *element      = stream != nullptr ? stream->elemType() : nullptr;
            bool fits          = false;
            if (element != nullptr && !containsTypeVar(element)) {
                if (isUntypedArrayType(actualAt(i))) {
                    fits = true;
                } else if (
                    const auto *array = tt::as_ptr<ArrayType>(actualAt(i)); array != nullptr) {
                    fits = element->assignableFrom(array->elemType()) ||
                           compositeLiteralEntersIn(
                               inputAt(i).node,
                               ArrayType::create(element),
                               inputAt(i).expr);
                }
            }
            if (fits) {
                if (node_handle_t entered = checkValue(inputAt(i).node, wanted, inputAt(i).expr)) {
                    inputAt(i).node = entered;
                    typeAt(i)       = wanted;
                    continue;
                }
            }
        }
        // A literal enters the parameter's type as every literal does (design principles
        // 7.1): with `T` fixed to `f32` by the position or by another argument, `[1.0]` in the
        // `T[]` parameter is an `f32[]` and `1.0` in the `T` parameter is an `f32`, converted
        // once from the value written. The conversion is the one an ordinary call makes
        // (enterParameters); a literal that does not fit is refused at its element or at the
        // value itself, and one that does not fit at all is described below. A value that
        // already has a type is not converted: `coerceTo` refuses it, as `enterParameters`
        // does, so it is the type error it was (`let v: float = 1.0; keep(v, 1)` with an `f32`
        // position).
        const std::optional<literal::Value> written = literalValueOfExpr(inputAt(i).expr);
        const bool literalEnters =
            (written.has_value() && wanted->isPrimitive() &&
             literal::kindEnters(*written, wanted)) ||
            compositeLiteralEntersIn(inputAt(i).node, wanted, inputAt(i).expr);
        if (literalEnters) {
            if (node_handle_t entered = checkValue(inputAt(i).node, wanted, inputAt(i).expr)) {
                inputAt(i).node = entered;
                typeAt(i)       = wanted;
                continue;
            }
        }
        // The record's binding states the resources the checker measured for the variable; an
        // argument whose type is the same in every part but its resources is the pair the resource
        // conflict report judges, not the argument's fit. The unification above recorded that
        // conflict with the two values, so the argument stands as its own type here.
        if (recordedBindingsUsed && actualAt(i) != nullptr &&
            typeEqualsIgnoringResources(wanted, actualAt(i))) {
            continue;
        }
        std::string note;
        // The record fit against the checker's bindings may ask for the receiver with its tag
        // taken apart, which is the pipe's other reading (design principles 3.6). Let the pipe
        // try that reading before this refusal is reported; outside an asked pipe this is a
        // no-op and the refusal stays the call's.
        if (recordedBindingsUsed) {
            yieldToPipe(call);
        }
        reject(
            std::format(
                "{} is '{}' here ({})",
                describe(i, &note),
                describeTypeForReport(wanted, nullptr, constasValueBindings(constas)),
                typeBindingsToString(bindings)) +
            note);
    }
    // A `constas` value is held to the type of its parameter like any other argument; its type
    // may still name a variable another argument bound (design principles 7.4).
    for (size_t p = 0; p < declaredWithCount + declaredNormCount; ++p) {
        const bool inWith = p < declaredWithCount;
        if (inWith ? !signature->withIsConstasAt(p)
                   : !signature->normIsConstasAt(p - declaredWithCount)) {
            continue;
        }
        const std::string name(signature->argNameAt(p));
        ConstasValue &value = constas.at(name);
        Type *declaredType =
            inWith ? signature->withTypeAt(p) : signature->normTypeAt(p - declaredWithCount);
        Type *wanted = substituteTypeVars(substituteExtentValues(declaredType, extents), bindings);
        if (containsTypeVar(wanted)) {
            reject(
                std::format(
                    "the 'constas' parameter '{}' leaves a type variable without a type",
                    name));
        }
        if (!wanted->assignableFrom(value.valueType) &&
            !entersImplicitly(wanted, value.valueType)) {
            reject(
                std::format(
                    "the value given for the 'constas' parameter '{}' is '{}', but its parameter "
                    "is '{}'",
                    name,
                    value.valueType->toString(),
                    wanted->toString()));
        }
        if (!wanted->equals(value.valueType)) {
            if (data_ptr_t converted = value.data->convertTo(wanted); converted != nullptr) {
                value.data      = std::move(converted);
                value.valueType = wanted;
            }
        }
        value.type = wanted;
    }
    // The declaration's `when`, now that every type variable has a type: a false condition
    // makes this candidate inapplicable (design principles 6.4), so the call is reported with
    // the condition it could not meet rather than with a mismatch of types.
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        std::unordered_map<std::string, data_ptr_t> withValues;
        for (size_t i = 0; i < withCount && i < withInputs.size(); ++i) {
            data_ptr_t value = constantOfNode(withInputs[i].node);
            if (value != nullptr) {
                withValues.emplace(std::string(signature->argNameAt(runtimeWithIndices[i])), value);
            }
        }
        for (size_t i = 0; i < declaredWithCount; ++i) {
            if (signature->withIsConstasAt(i)) {
                const std::string name(signature->argNameAt(i));
                withValues.emplace(name, constas.at(name).data);
            }
        }
        const WhenResult verdict =
            evaluateWhenCondition(when->condition, signature, bindings, withValues, tmpl);
        if (verdict.fails()) {
            yieldToPipe(call);
            std::vector<Type *> all(withTypes);
            all.insert(all.end(), normTypes.begin(), normTypes.end());
            diags_->of(SemanticDiag::WhenConditionUnmet)
                .atOrigin(call->origin())
                .commit(
                    tmpl->name,
                    strutil::join(all, ", ", [](Type *t) { return t->toString(); }),
                    tmpl->name + " — when " + when->text);
            throw BuildAbortException();
        }
        if (!verdict.holds()) {
            reportWhenProblem(verdict, tmpl->name, when->condition);
        }
    }
    // Every parameter position, whichever kind carries it: a resource left open inside its type
    // is read at the call's actual value, exactly as the position's own clause is. For a
    // resource-generic template the checker records the effect argument the call's values give
    // each open parameter; the builder reads that argument from the record (`$resources:` in
    // the bindings above) and does not derive it again. What remains here is the invariant that
    // the record states one: an open position the body reads without a recorded clause is a
    // missing callee effect summary, which the compiler reports as its own error and never reads
    // as an unknown resource. A template with a checked copy takes the argument as before, from
    // the same values its copy was checked at.
    const auto checkOpenResourceBinding = [&](Type *declared, Type *actual, size_t nameIndex) {
        if (declared == nullptr || actual == nullptr) {
            return;
        }
        Type *filled = fillOpenResources(declared, actual);
        if (filled == declared) {
            return;
        }
        const std::string argName(signature->argNameAt(nameIndex));
        if (argName.empty() ||
            !camel::compile::typecheck::bodyReadsParameter(tmpl->func, argName)) {
            return;
        }
        if (!resourceTemplate) {
            const std::string key(std::string(kClauseBindingPrefix) + argName);
            if (findTypeBinding(bindings, key) == nullptr) {
                bindings.emplace_back(key, filled);
            }
            return;
        }
        const std::string key(std::string(kClauseBindingPrefix) + argName);
        const Type *recorded = findTypeBinding(bindings, key);
        if (recorded == nullptr) {
            // A call inside a resource-generic template's body: the checker resolved the body
            // with the template's open parameter, so its record for this nested call carries no
            // effect. The enclosing instance's record binds that parameter's effect, and the
            // nested call's argument is the same value; take the effect argument from that
            // record, the one the checker recorded for this parameter.
            const Type *enclosing      = findTypeBinding(typeBindings_, key);
            const auto *filledFunction = camel::core::type::asFunctionType(filled);
            const bool filledOpen = filledFunction == nullptr ||
                                    filledFunction->resources().mode !=
                                        camel::core::sem::ResourceSignature::Mode::Concrete ||
                                    camel::core::type::hasOpenResourceParameter(filledFunction);
            if (enclosing != nullptr && enclosing->equals(filled) && !filledOpen) {
                bindings.emplace_back(key, filled);
                return;
            }
            if (filledOpen && (declarationCheckDepth_ > 0 || conditionGuardDepth_ > 0)) {
                // A declaration or guard check has no call instance fixing the enclosing
                // parameter yet; its graph is detached and never named as a program instance.
                return;
            }
            bindings.emplace_back(key, filled);
            return;
        }
        // A record that states this instance keeps the effect argument it names.
    };
    for (size_t i = 0; i < withCount && i < withTypes.size(); ++i) {
        const size_t at = runtimeWithIndices[i];
        checkOpenResourceBinding(declaredSignature->withTypeAt(at), valueTypeOf(withTypes[i]), at);
    }
    for (size_t i = 0; i < normCount && i < normTypes.size(); ++i) {
        const size_t at = runtimeIndices[i];
        checkOpenResourceBinding(
            declaredSignature->normTypeAt(at),
            valueTypeOf(normTypes[i]),
            declaredWithCount + at);
    }
    for (auto &entry : valueBindings) {
        // The checker's copy record states these value bindings too; the walk keeps one entry per
        // name, the record's when it has one.
        if (camel::core::type::findTypeBinding(bindings, entry.first) != nullptr) {
            continue;
        }
        bindings.push_back(std::move(entry));
    }
    // The instance the record names. Its key, its concrete type, the bindings it was checked at
    // and the tuples of its receiver parameters are the checker's: the builder builds that copy
    // instead of computing its own key and asking the checker for another, and it does not fit
    // the declaration again to decide which instance the copy answers. A round's answer states
    // its own copy and identity (the record's own are the last round's).
    const bool hasRecordedInstance = recordedBindingsUsed && recordedBody != nullptr;
    RecordedInstance recordedInstance;
    if (hasRecordedInstance) {
        recordedInstance.body = recordedBody;
        if (recordedRound == nullptr) {
            recordedInstance.key  = recorded->instanceKey;
            recordedInstance.type = recorded->instanceType != nullptr
                                        ? tt::as_ptr<FunctionType>(recorded->instanceType)
                                        : nullptr;
            recordedInstance.genericOverrides = recorded->copyGenericOverrides;
        } else {
            recordedInstance.key  = recordedRound->copyKey;
            recordedInstance.type = recordedRound->copyType != nullptr
                                        ? tt::as_ptr<FunctionType>(recordedRound->copyType)
                                        : nullptr;
            recordedInstance.genericOverrides = recordedRound->copyGenericOverrides;
        }
    }
    return instantiateGeneric(
        tmpl,
        bindings,
        extents,
        constas,
        call,
        genericValueParameters.empty() ? nullptr : &genericValueParameters,
        hasRecordedInstance ? &recordedInstance : nullptr);
}

void Builder::settleGenericOperatorArguments(
    const oper_group_ptr_t &ops, const OperatorOverloads *overloads,
    std::vector<Argument> &withInputs, std::vector<Argument> &normInputs, type_vec_t &withTypes,
    type_vec_t &normTypes, const GCT::node_ptr_t &call) {
    // A name that still has no function value: a generic function, or a name with several
    // functions (overloads of the program, an operator with several signatures).
    const auto isOverloaded = [&](const Argument &arg) {
        if (arg.node == nullptr || !isDrefNode(arg.node) || genericDrefs_.contains(arg.node) ||
            boundWithArgs_.contains(arg.node)) {
            return false;
        }
        const auto &target = nodeGraphOf(arg.node)->drefTarget(arg.node);
        return std::holds_alternative<graph_vec_ptr_t>(target) ||
               std::holds_alternative<oper_group_ptr_t>(target);
    };
    const auto isWaiting = [&](const Argument &arg) {
        return genericDrefs_.contains(arg.node) || isOverloaded(arg);
    };
    // The types to try for a parameter of the function: what the other arguments are made
    // of (the element type of an array, of a set, the key and value types of a map and their
    // pair), then those arguments' own types.
    type_vec_t candidates;
    const auto add = [&](Type *type) {
        if (type == nullptr || type->code() == TypeCode::Void || containsTypeVar(type)) {
            return;
        }
        for (Type *known : candidates) {
            if (known->equals(type)) {
                return;
            }
        }
        candidates.push_back(type);
    };
    const auto addParts = [&](Type *type) {
        if (type == nullptr) {
            return;
        }
        if (type->code() == TypeCode::Array) {
            add(tt::as_ptr<ArrayType>(type)->elemType());
        } else if (type->isOtherType()) {
            const auto params = static_cast<OtherType *>(type)->paramsSpan();
            for (Type *param : params) {
                add(param);
            }
            if (params.size() == 2) {
                add(TupleType::create(std::vector<Type *>{params[0], params[1]}));
            }
        } else if (Type *walked = walkedElementTypeOf(type)) {
            // The element type of a value a `for` walks (a range's integers, a type's own
            // `operator for`): a function applied to the elements -- a comprehension's element
            // function, the function in `xs->map<f>` -- takes that type as its parameter, and
            // the type comes from the one place the walk's element type is taken from, not from
            // this probe.
            add(walked);
        }
    };
    for (const auto *list : {&withInputs, &normInputs}) {
        const type_vec_t &types = list == &withInputs ? withTypes : normTypes;
        for (size_t i = 0; i < list->size(); ++i) {
            if (!isWaiting((*list)[i])) {
                addParts(valueTypeOf(types[i]));
            }
        }
    }
    for (const auto *list : {&withInputs, &normInputs}) {
        const type_vec_t &types = list == &withInputs ? withTypes : normTypes;
        for (size_t i = 0; i < list->size(); ++i) {
            if (!isWaiting((*list)[i])) {
                add(valueTypeOf(types[i]));
            }
        }
    }
    // Whether the operator takes this call. The rules of its group and the declarations of the
    // name that have a body answer together: a call site has no "rule" and "body" to tell apart,
    // only whether the name takes the call, so this is one question with one answer -- not a set
    // tried after another.
    const auto accepted = [&] {
        std::vector<StaticArg> statics;
        statics.reserve(normInputs.size());
        for (const Argument &input : normInputs) {
            statics.push_back(isWaiting(input) ? StaticArg{} : staticArgOf(input.node));
        }
        // The name may stand for a set of declarations without a built-in group (`map` over a
        // range reaches the operator group's own path; a set gathered for a name applies the
        // same question below).
        if (ops != nullptr && ops->resolve(withTypes, normTypes, statics).has_value()) {
            return true;
        }
        if (overloads == nullptr) {
            return false;
        }
        // Whether a declaration of the name takes these arguments, asked of the resolver a call
        // resolves a declaration with: `DeclaredFuncTypeResolver::resolveForCall` solves the
        // declaration's variables from the arguments, requires the ones the declaration binds to
        // be bound, and compares each written parameter with the argument's own type. One matcher,
        // so that a position and the resolution cannot disagree about what a signature takes.
        const auto takes = [&](FunctionType *signature) {
            if (signature == nullptr) {
                return false;
            }
            const auto declaration = DeclaredFuncTypeResolver::create(signature);
            return declaration->resolveForCall({}, nullptr, withTypes, normTypes, {}).has_value();
        };
        for (const auto &graph : overloads->graphs) {
            if (takes(graph->funcType())) {
                return true;
            }
        }
        for (const auto &tmpl : overloads->templates) {
            if (takes(tmpl->funcType)) {
                return true;
            }
        }
        return false;
    };
    // A name with several functions: the one the operator accepts, when it is exactly one
    // (`xs->map<abs>`, `xs->fold<max, 0>`). The operator is asked about each candidate's
    // type; none or several accepted leave the name without a value, and the diagnostic of
    // that lists the candidates.
    const auto settleOverloaded = [&](Argument &arg, Type *&type) {
        Type *saved        = type;
        const auto &target = nodeGraphOf(arg.node)->drefTarget(arg.node);
        // The checker chose the function this name stands for in the position it is written
        // (`apply(to_upper, s)`, `map<trim>`, `on_int(twice, 21)`): the record names the
        // declaration or the rule with the signature the graph reads, and the operator is not
        // asked which candidates it takes. The trial below answers only where the record names
        // no function of this name.
        if (const GCT::TypedTree::TypedNode *typed = typedRecordOf(arg.expr);
            typed != nullptr && typed->resolution != nullptr &&
            typed->resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected) {
            const GCT::TypedTree::ResolutionRecord &record = *typed->resolution;
            if (std::holds_alternative<graph_vec_ptr_t>(target)) {
                if (auto all = asCompileGraphVec(target)) {
                    for (const auto &g : *all) {
                        if (decoratedOf_.contains(g.get()) ||
                            g->funcType() != record.selectedSourceSignature) {
                            continue;
                        }
                        node_handle_t value = createFuncDataNode(g, true, false);
                        if (value == nullptr) {
                            continue;
                        }
                        if (!record.filledDefaults.empty()) {
                            // The position states a type shorter than the declaration's: the
                            // trailing parameters it leaves out are filled from the written
                            // defaults, and the value passes them (expressions 6.1).
                            value = filledValue(
                                arg.node,
                                value,
                                g->funcType(),
                                defaultsOfDeclaration(g.get(), g->funcType()),
                                record.filledDefaults,
                                arg.expr);
                            if (value == nullptr) {
                                continue;
                            }
                        }
                        arg.node = value;
                        type     = valueTypeOf(nodeTypeOf(arg.node));
                        return;
                    }
                }
                return;
            }
            const auto &group                                = std::get<oper_group_ptr_t>(target);
            const GCT::TypedTree::ResolvedOperator &selected = typed->selected.resolvedOperator;
            if (selected.graphSignature != nullptr && !selected.uri.empty()) {
                if (const auto rule = resolveSelectedOperatorRule(group, arg.expr, selected)) {
                    if (compile_graph_ptr_t chosen = operatorValueGraphOf(*rule, arg.expr)) {
                        arg.node = createFuncDataNode(chosen, true, false);
                        type     = valueTypeOf(nodeTypeOf(arg.node));
                        return;
                    }
                }
                return;
            }
        }
        std::vector<compile_graph_ptr_t> graphs;
        std::vector<oper_idx_ptr_t> operators;
        const auto accepts = [&](FunctionType *candidate) {
            if (candidate == nullptr || !candidate->hasExitType()) {
                return false;
            }
            type          = candidate;
            const bool ok = accepted();
            type          = saved;
            return ok;
        };
        if (std::holds_alternative<graph_vec_ptr_t>(target)) {
            if (auto all = asCompileGraphVec(target)) {
                for (const auto &g : *all) {
                    if (!decoratedOf_.contains(g.get()) && accepts(g->funcType())) {
                        graphs.push_back(g);
                    }
                }
            }
        } else {
            const auto &group = std::get<oper_group_ptr_t>(target);
            const auto add =
                [&](const std::string &uri, camel::core::OperId oper, FunctionType *candidate) {
                    for (const auto &known : operators) {
                        if (known->oper() == oper && known->funcType()->equals(candidate)) {
                            return;
                        }
                    }
                    if (accepts(candidate)) {
                        operators.push_back(
                            std::make_shared<OperatorIndex>(group->name(), candidate, uri, oper));
                    }
                };
            for (size_t i = 0; i < group->resolvers().size(); ++i) {
                const std::string &uri               = group->resolvers()[i].first;
                const type::resolver_ptr_t &resolver = group->resolvers()[i].second;
                if (FunctionType *fixed = resolver->fixedSignature()) {
                    add(uri, group->operAt(i), fixed);
                    continue;
                }
                // A signature computed from the argument types: asked for the candidate
                // types, one and two parameters.
                for (Type *first : candidates) {
                    if (auto one = resolver->resolve({}, {first})) {
                        add(uri, group->operAt(i), *one);
                    }
                    for (Type *second : candidates) {
                        if (auto two = resolver->resolve({}, {first, second})) {
                            add(uri, group->operAt(i), *two);
                        }
                    }
                }
            }
        }
        if (graphs.size() + operators.size() != 1) {
            return; // stays a name: rejectNameWithoutValue lists what it stands for
        }
        compile_graph_ptr_t chosen =
            !graphs.empty() ? graphs.front() : operatorValueGraphOf(operators.front(), arg.expr);
        if (chosen != nullptr) {
            arg.node = createFuncDataNode(chosen, true, false);
            type     = valueTypeOf(nodeTypeOf(arg.node));
        }
    };
    const auto settleOne = [&](Argument &arg, Type *&type) {
        if (isOverloaded(arg)) {
            settleOverloaded(arg, type);
            return;
        }
        const generic_template_ptr_t tmpl = genericDrefs_.find(arg.node)->second.one();
        // The checker chose the instance this generic name stands for in the position it is
        // written (`on_int(abs, -3)`, `map<abs>`): the record's bindings instantiate the
        // declaration, and the types of the other arguments do not suggest candidates again.
        // A record that names the declaration without an instance leaves the trial below with
        // its own answer, as `genericValueFor` reads it.
        if (const GCT::TypedTree::TypedNode *typed = typedRecordOf(arg.expr);
            typed != nullptr && typed->resolution != nullptr &&
            typed->resolution->status == GCT::TypedTree::ResolutionRecord::Status::Selected &&
            typed->selected.kind == GCT::TypedTree::SelectedDecl::Kind::Template) {
            if (node_handle_t value = genericValueFor(arg.node, nullptr, arg.expr)) {
                // The operator's answer is the last word on whether the instance is a value
                // here: the instance stays the name's value when the operator refuses it, as
                // the trial keeps the first instance the operator refused, so the operator
                // reports the type it does not take.
                arg.node = value;
                type     = valueTypeOf(nodeTypeOf(arg.node));
                return;
            }
        }
        FunctionType *signature = tmpl->funcType;
        const size_t params     = signature->normTypesCount();
        std::vector<std::string> names;
        GCT::collectTypeVarsWithoutPlaceholders(signature, names);
        std::string tried;
        // The instances the types of the other arguments suggest are candidates, not the answer:
        // one whose body does not compile for the types it was tried with is simply not one this
        // operator accepts, so the bodies tried are quiet and what they said is reported only when
        // the name cannot stand for any of them (SpeculativeInstantiation).
        SpeculativeInstantiation quiet(*this);
        // An instance that was built and that the operator then refused (its result type
        // is not what the operator needs): the first one stands for the name, so that the
        // operator's own diagnostic says what does not fit.
        node_handle_t refused{};
        Type *refusedType = nullptr;
        // A resource-generic function value whose open callback is a `with` parameter has no type
        // variable for the candidates below to settle. The position leaves that callback open, as
        // a generic call does at an open type-variable position, so the declared function type is
        // what the rule is asked about; a rule that refuses it then says why in its own words.
        if (signature->withTypesCount() > 0 && names.empty() && tmpl->decl != nullptr &&
            camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
            std::string why;
            compile_graph_ptr_t instance = instantiateGenericAs(tmpl, signature, arg.expr, why);
            if (instance != nullptr) {
                node_handle_t value = createFuncDataNode(instance, true, false);
                Type *openType      = valueTypeOf(nodeTypeOf(value));
                Type *saved         = type;
                type                = openType;
                if (accepted()) {
                    arg.node = value;
                    return;
                }
                if (refused == nullptr) {
                    refused     = value;
                    refusedType = openType;
                }
                type = saved;
            }
        }
        if (signature->withTypesCount() == 0 && params > 0 && !candidates.empty()) {
            // Every choice of candidate types for the parameters, the first candidates first.
            const size_t limit = 256;
            std::vector<size_t> pick(params, 0);
            for (size_t round = 0; round < limit; ++round) {
                type_bindings_t bindings;
                bool fits = true;
                for (size_t p = 0; fits && p < params; ++p) {
                    fits = unifyTypeVars(signature->normTypeAt(p), candidates[pick[p]], bindings);
                }
                for (size_t n = 0; fits && n < names.size(); ++n) {
                    fits = findTypeBinding(bindings, names[n]) != nullptr;
                }
                for (size_t p = 0; fits && p < params; ++p) {
                    fits = substituteTypeVars(signature->normTypeAt(p), bindings)
                               ->equals(candidates[pick[p]]);
                }
                if (fits) {
                    FunctionType *asType = instantiateFunctionType(signature, bindings);
                    Type *saved          = type;
                    // The operator is asked before the instance is built, so that the body
                    // of an instance it would refuse is never built (its errors would be
                    // reported for types the program does not mean). With a declared return
                    // type the question is exact; without one it is asked for the return
                    // types an element function usually has.
                    bool wanted = false;
                    if (asType->hasExitType()) {
                        type   = asType;
                        wanted = accepted();
                    } else {
                        type_vec_t results = candidates;
                        for (Type *usual :
                             {Type::Bool(), Type::Int64(), Type::Float64(), Type::String()}) {
                            results.push_back(usual);
                        }
                        for (size_t r = 0; !wanted && r < results.size(); ++r) {
                            OpenFunctionType *probe = instantiateFunctionType(signature, bindings);
                            probe->setExitType(results[r]);
                            type   = probe;
                            wanted = accepted();
                        }
                    }
                    type = saved;
                    if (wanted) {
                        std::string why;
                        compile_graph_ptr_t instance =
                            instantiateGenericAs(tmpl, asType, arg.expr, why);
                        if (instance != nullptr) {
                            node_handle_t value = createFuncDataNode(instance, true, false);
                            type                = valueTypeOf(nodeTypeOf(value));
                            if (accepted()) {
                                arg.node = value;
                                return;
                            }
                            if (refused == nullptr) {
                                refused     = value;
                                refusedType = type;
                            }
                            type = saved;
                        }
                    }
                    if (!tried.empty()) {
                        tried += "; ";
                    }
                    tried += typeBindingsToString(bindings);
                }
                // The next choice.
                size_t p = 0;
                while (p < params && ++pick[p] == candidates.size()) {
                    pick[p++] = 0;
                }
                if (p == params) {
                    break;
                }
            }
        }
        if (refused != nullptr) {
            arg.node = refused;
            type     = refusedType;
            return;
        }
        quiet.attach();
        rejectGenericValue(
            tmpl,
            arg.expr,
            std::format(
                "the operator '{}' does not say which function it expects, and no instance "
                "suggested by its other arguments is one it accepts{}; its type variable(s) {} "
                "stay undetermined. Write the call in a function whose parameter types are "
                "written out, e.g. '(x: int) => {}(x)'",
                ops != nullptr ? ops->name() : std::string("the operator"),
                tried.empty() ? std::string() : " (tried: " + tried + ")",
                strutil::join(names, ", ", [](const std::string &n) { return n; }),
                tmpl->name));
    };
    // A name that has no type until a position of function type resolves it is not bound to a free
    // type variable: the position `T` of `println(x: T, ..rest)` says nothing about which function
    // the name stands for, so the name stays unsettled and is refused. A rule whose signature is
    // not declared (a computed one) says nothing here, and the name is tried as before.
    const auto positionTakesFunction = [&](bool with, size_t index) {
        // A name gathered as a set of declarations and no built-in group beside it: no rule says
        // what the position takes, which is the same answer as a rule whose signature is not
        // declared -- the name is tried.
        if (ops == nullptr) {
            return true;
        }
        for (const auto &[uri, resolver] : ops->resolvers()) {
            FunctionType *sig = resolver->fixedSignature();
            if (sig == nullptr) {
                sig = resolver->declaredSignature();
            }
            if (sig == nullptr) {
                return true;
            }
            const size_t count = with ? sig->withTypesCount() : sig->normTypesCount();
            const bool pack    = with ? sig->hasWithRest() : sig->hasRest();
            if (index >= count - (pack ? 1 : 0)) {
                continue; // a pack position, or no position of this rule: any type, free
            }
            Type *param = with ? sig->withTypeAt(index) : sig->normTypeAt(index);
            if (param->code() != TypeCode::TypeVar) {
                return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < withInputs.size(); ++i) {
        if (isWaiting(withInputs[i]) && positionTakesFunction(true, i)) {
            settleOne(withInputs[i], withTypes[i]);
        }
    }
    for (size_t i = 0; i < normInputs.size(); ++i) {
        if (isWaiting(normInputs[i]) && positionTakesFunction(false, i)) {
            settleOne(normInputs[i], normTypes[i]);
        }
    }
}

void Builder::rejectInvalidCollectionKey(Type *type, const GCT::node_ptr_t &at) {
    OtherType *invalid = findInvalidCollectionKey(type);
    if (invalid == nullptr) {
        return;
    }
    Type *keyType                          = invalid->params()[0];
    camel::source::origin_id_t fieldOrigin = camel::source::kInvalidOriginId;
    std::string fieldLabel;
    std::string problem = collectionKeyProblem(keyType, &fieldOrigin, &fieldLabel);
    auto diag           = diags_->of(SemanticDiag::CollectionKeyNotAllowed).atOrigin(at->origin());
    if (fieldOrigin != camel::source::kInvalidOriginId) {
        // A field of an enum is what keeps the enum from being a key: point at its declaration.
        diag.relatedOrigin(fieldOrigin, fieldLabel + " is declared here");
    }
    diag.commit(keyType->toString(), invalid->toString(), problem);
    throw BuildAbortException();
}

Type *Builder::resolveConstasValueApplications(
    Type *type, const ConstasValues &constas, const GCT::node_ptr_t &at) {
    (void)at;
    if (type == nullptr || constas.empty()) {
        return type;
    }
    // What the call binds, as the value layer reads it: a number is the extent its name stands
    // for and a bool is what a case's guard asks about. The same data are what the guard sees,
    // because the predicate is read by this build while the application is computed
    // (`GuardValueScope`): the value layer cannot run a Camel function, and this is the build that
    // can (design principles 7.5).
    std::map<std::string, TypeValue> bound;
    std::unordered_map<std::string, data_ptr_t> forGuards;
    bound = constasValueBindings(constas, &forGuards);
    if (bound.empty()) {
        return type;
    }
    GuardValueScope scope(*this, std::move(forGuards));
    return substituteTypeValues(type, bound, true, nullptr, context_.get());
}

std::map<std::string, camel::core::type::TypeValue> Builder::constasValueBindings(
    const ConstasValues &constas, std::unordered_map<std::string, data_ptr_t> *forGuards) const {
    std::map<std::string, TypeValue> bound;
    for (const auto &[name, held] : constas) {
        if (held.data == nullptr) {
            continue;
        }
        if (auto flag = std::dynamic_pointer_cast<PrimaryData<bool>>(held.data)) {
            bound[name] = TypeValue::ofBool(flag->data());
            if (forGuards != nullptr) {
                (*forGuards)[name] = held.data;
            }
            continue;
        }
        if (const auto extent = constasExtentOf(held.data); extent.has_value()) {
            bound[name] = TypeValue::ofInt(*extent);
        }
    }
    return bound;
}

camel::compile::typecheck::GenericsState *Builder::generics() {
    if (program_ == nullptr) {
        return nullptr;
    }
    if (!program_->generics_) {
        program_->generics_ = std::make_unique<camel::compile::typecheck::GenericsState>();
        program_->generics_->templates = &program_->templateStore_;
    }
    return program_->generics_.get();
}

Builder::InstanceReadScope::InstanceReadScope(Builder &builder, const std::string &key) {
    // The entry point's instance: the table's record for the key the copy was made under. A key
    // with no record (a body that needed no copy, or a checker without the program's state) reads
    // the declaration tree as it did; the entry is still one, so nested entries restore it.
    if (!key.empty()) {
        if (camel::compile::typecheck::GenericsState *state = builder.generics();
            state != nullptr) {
            scope.enter(&state->table, state->table.find(key));
            return;
        }
    }
    scope.enter(nullptr, nullptr);
}

namespace {

std::map<std::string, camel::core::data::data_ptr_t> constasDataOf(const ConstasValues *constas) {
    std::map<std::string, camel::core::data::data_ptr_t> values;
    if (constas != nullptr) {
        for (const auto &[name, value] : *constas) {
            values.emplace(name, value.data);
        }
    }
    return values;
}

} // namespace

InstanceArguments Builder::instanceArgumentsOf(
    const generic_template_ptr_t &tmpl, const type_bindings_t &bindings,
    const ConstasValues *constas) const {
    // The program manifest's argument texts: the instance's own bindings in the order the
    // declaration writes them (the outer bindings of an enclosing instance are not its arguments,
    // and a dependent value binding is not a type argument), and its `constas` values in the
    // order the declaration writes them. The shared helper builds the list; the instance key and
    // the manifest row both read it, so they agree.
    InstanceArguments arguments;
    if (tmpl == nullptr) {
        return arguments;
    }
    const auto values = constasDataOf(constas);
    camel::compile::typecheck::instanceArgumentsOf(
        tmpl->funcType,
        camel::compile::typecheck::declarationTypeParametersOf(tmpl->headParams, tmpl->funcType),
        tmpl->outerBindings,
        bindings,
        constas != nullptr ? &values : nullptr,
        arguments.typeArgs,
        arguments.constArgs);
    return arguments;
}

std::string Builder::instanceKeyOf(
    const generic_template_ptr_t &tmpl, const type_bindings_t &bindings,
    const ConstasValues *constas, const std::vector<std::string> *expandedArgs) const {
    if (tmpl == nullptr || tmpl->funcType == nullptr) {
        return {};
    }
    const auto values                            = constasDataOf(constas);
    const camel::core::module::Module *declaring = tmpl->module.get();
    const std::string moduleIdentity =
        context_ != nullptr && declaring != nullptr
            ? context_->moduleIdentity(*declaring)
            : (declaring != nullptr ? declaring->name() : std::string());
    const std::string qualifiedName =
        tmpl->decl != nullptr ? tmpl->decl->qualifiedName : templateQualifiedNameOf(*tmpl);
    // A template written in a body: the key adds the declaration node's identity and the key of
    // the instance whose body that is (empty when the body is not an instance). They are read
    // where the template was registered, in the build of the body it is written in.
    return camel::compile::typecheck::instanceKeyOf(
               moduleIdentity,
               qualifiedName,
               tmpl->funcType,
               tmpl->overload,
               tmpl->outerBindings,
               bindings,
               constas != nullptr ? &values : nullptr,
               camel::compile::typecheck::declarationTypeParametersOf(
                   tmpl->headParams,
                   tmpl->funcType),
               tmpl->localDeclaration,
               tmpl->localEnclosing,
               expandedArgs)
        .text;
}

GCT::node_ptr_t Builder::typedInstanceFunction(
    const generic_template_ptr_t &tmpl, FunctionType *instanceType, const type_bindings_t &bindings,
    const std::string &key, const ConstasValues *constas) const {
    if (tmpl == nullptr || tmpl->func == nullptr) {
        return tmpl == nullptr ? nullptr : tmpl->func;
    }
    gct::Tree *owner = GCT::Tree::of(tmpl->func);
    if (owner == nullptr) {
        return tmpl->func;
    }
    gct::TypedBodySource *source = owner->typedBodySource();
    if (source == nullptr) {
        return tmpl->func;
    }
    const std::map<std::string, camel::core::data::data_ptr_t> values = constasDataOf(constas);
    // The checker leaves some instance forms to the builder -- a `when` it cannot decide, a
    // template written in another instance's body, a static expansion, a `constas` or
    // open-rank body -- so the builder requests the checker's capture walk for every language
    // template it instantiates. The side that decides an instance exists stays the guard's
    // owner; the capture refusal is reported once, by the side that owns the rule, and the body
    // the builder then builds is the one checked here.
    std::optional<typecheck::InstanceRequestScope> checkerCaptureWalk;
    if (tmpl->func != nullptr && tmpl->func->type() == gct::NodeKind::FUNC &&
        !tmpl->func->ruleBinding() && !tmpl->func->nativeDeclaration()) {
        checkerCaptureWalk.emplace(typecheck::InstanceRequestOrigin::Checker);
    }
    // The compile-time values of the body the template is written in, for the on-demand check
    // of its body: the checker's normal walk is not active here, so the request names them.
    gct::node_ptr_t checked = source->instanceFunction(
        tmpl->func,
        instanceType,
        bindings,
        key,
        constas != nullptr ? &values : nullptr,
        &tmpl->localConstas);
    return checked != nullptr ? checked : tmpl->func;
}

GCT::node_ptr_t Builder::typedRestFunction(
    const generic_template_ptr_t &tmpl, FunctionType *instanceType, const type_bindings_t &bindings,
    const std::string &key, const ConstasValues *constas, const GCT::node_ptr_t &call) const {
    if (tmpl == nullptr || tmpl->func == nullptr) {
        return nullptr;
    }
    gct::Tree *owner = GCT::Tree::of(tmpl->func);
    if (owner == nullptr) {
        return nullptr;
    }
    gct::TypedBodySource *source = owner->typedBodySource();
    if (source == nullptr) {
        return nullptr;
    }
    const std::map<std::string, camel::core::data::data_ptr_t> values = constasDataOf(constas);
    std::optional<typecheck::InstanceRequestScope> checkerCaptureWalk;
    if (!tmpl->func->ruleBinding() && !tmpl->func->nativeDeclaration()) {
        checkerCaptureWalk.emplace(typecheck::InstanceRequestOrigin::Checker);
    }
    return source->restFunction(
        tmpl->func,
        instanceType,
        bindings,
        key,
        constas != nullptr ? &values : nullptr,
        call);
}

compile_graph_ptr_t Builder::instantiateGeneric(
    const generic_template_ptr_t &tmpl, const type_bindings_t &callBindings,
    const ExtentValues &extents, const ConstasValues &constas, const GCT::node_ptr_t &call,
    const std::vector<GenericValueParameter> *genericValueParameters,
    const RecordedInstance *recordedInstance) {
    ExpectedValueScope instanceScope(expectedValueType_, nullptr);
    // A predicate instance a guard reads is an answer folded into the graph that asked, not a
    // graph the program holds: it is built detached like a declaration check's helper.
    const bool checkOnly = declarationCheckDepth_ > 0 || conditionGuardDepth_ > 0;
    const bool checkRoot =
        checkOnly && declarationCheckRootTemplate_ == tmpl.get() && callBindings.empty();
    if (checkRoot && declarationCheckRootGraph_ != nullptr) {
        // A recursive call of the declaration's own check graph. The root graph is not in the
        // template's ordinary instance memo, so it is answered here; an open result type cannot
        // be handed back until the body knows it.
        if (declarationCheckRootFailed_) {
            if (speculative() != nullptr) {
                return nullptr;
            }
            throw BuildAbortException();
        }
        if (bodyStates_[declarationCheckRootGraph_.get()] == BodyState::Open &&
            !declarationCheckRootGraph_->funcType()->hasExitType()) {
            diags_->of(SemanticDiag::GenericInstantiationCycle)
                .atOrigin(call->origin())
                .commit(tmpl->name, typeBindingsToString(callBindings));
            throw BuildAbortException();
        }
        return declarationCheckRootGraph_;
    }
    // The key of an instance is the template's own type parameters and what they are bound to,
    // whatever else the caller passed: a call from the body gives just those, a predicate
    // evaluated for a `when` gives the template's outer bindings first (they are the template's
    // own, kept in `tmpl->outerBindings` and put in front of these when the body is built). Two
    // routes to one instance are one instance, and one diagnostic.
    const std::vector<std::string> ownNames = typeParameterNames(tmpl);
    type_bindings_t bindings;
    for (const auto &binding : callBindings) {
        const bool hiddenClause = binding.first.rfind(kClauseBindingPrefix, 0) == 0;
        const bool hiddenValue  = binding.first.rfind(kValueBindingPrefix, 0) == 0 ||
                                  binding.first.rfind(kValueKeyBindingPrefix, 0) == 0;
        const bool hiddenPassed = isPassedTemplateBinding(binding.first);
        const bool own =
            (hiddenClause || hiddenValue || hiddenPassed ||
             std::find(ownNames.begin(), ownNames.end(), binding.first) != ownNames.end()) &&
            findTypeBinding(tmpl->outerBindings, binding.first) == nullptr;
        const bool seen = findTypeBinding(bindings, binding.first) != nullptr;
        if (own && !seen) {
            bindings.push_back(binding);
        }
    }
    // The tuples a receiver parameter's generic function value takes in this instance: the
    // checker's own when its copy is the instance, else the builder's reading of the passed
    // value. The checker's tuples are part of the instance's identity; the builder takes them
    // from the record instead of deriving the same values again.
    const std::vector<std::pair<std::string, Type *>> *recordedOverrides =
        recordedInstance != nullptr && !recordedInstance->genericOverrides.empty()
            ? &recordedInstance->genericOverrides
            : nullptr;
    const auto valueOverrides = [&]() {
        if (recordedOverrides != nullptr) {
            return *recordedOverrides;
        }
        std::vector<std::pair<std::string, Type *>> overrides;
        if (genericValueParameters != nullptr) {
            overrides.reserve(genericValueParameters->size());
            for (const GenericValueParameter &parameter : *genericValueParameters) {
                overrides.emplace_back(parameter.name, parameter.parameterType);
            }
        }
        return overrides;
    };
    // All routes (inferred calls, function values and::<T>) enforce the same type rules.
    Type *concrete =
        substituteExtentValues(substituteFunctionType(tmpl->funcType, bindings), extents);
    if (recordedOverrides != nullptr ||
        (genericValueParameters != nullptr && !genericValueParameters->empty())) {
        // A receiver whose parameter is a generic function type: the parameter takes the tuple
        // of the passed template's bound `with` argument types in this instance. The hidden
        // binding the call added carries the template's identity in the key; the tuple is what
        // the checked copy and the graph of the instance both have at that position.
        concrete = withConcreteGenericValueParameters(
            tt::as_ptr<FunctionType>(concrete),
            valueOverrides());
    }
    if (TupleType *repeated = findRepeatedMark(concrete)) {
        diags_->of(SemanticDiag::TaggedTypeNesting)
            .atOrigin(call->origin())
            .commit(
                repeated->toString(),
                asTagged(repeated->payloadType())->payloadType()->toString());
        throw BuildAbortException();
    }
    rejectInvalidCollectionKey(concrete, call);
    const auto sameBindings = [&](const type_bindings_t &other) {
        if (other.size() != bindings.size()) {
            return false;
        }
        for (const auto &[name, type] : bindings) {
            Type *bound = findTypeBinding(other, name);
            if (bound == nullptr || !bound->equals(type)) {
                return false;
            }
        }
        return true;
    };
    // The `constas` values are part of the instance key too: two calls that differ only in a
    // string (or bool, or any other constant) are two instances (design principles 7.4).
    const auto sameConstas = [&](const ConstasValues &other) {
        if (other.size() != constas.size()) {
            return false;
        }
        for (const auto &[name, value] : constas) {
            const auto found = other.find(name);
            if (found == other.end()) {
                return false;
            }
            if (value.data == nullptr || found->second.data == nullptr) {
                if (value.data != found->second.data) {
                    return false;
                }
                continue;
            }
            if (!value.data->equals(found->second.data)) {
                return false;
            }
        }
        return true;
    };
    // One instance per set of types in the whole program, whichever module calls it: the
    // instance is a graph under the graph the function was declared in (the root graph for a
    // function of a module's top level), and its body resolves its names, and captures the
    // values of the top level, of the module that declares it. An instance whose body is
    // still being built is found here too: that is a recursive call.
    const bool foreign = tmpl->module != module_;
    if (checkOnly && !checkRoot) {
        // A helper instance of a declaration check is detached and remembered only among the
        // check's own graphs; it never becomes an ordinary instance of the template.
        auto &known = declarationCheckInstances_[tmpl.get()];
        for (const GenericInstance &instance : known) {
            if (!sameBindings(instance.bindings) || instance.extents != extents ||
                !sameConstas(instance.constas)) {
                continue;
            }
            if (instance.failed) {
                if (speculative() != nullptr) {
                    return nullptr;
                }
                throw BuildAbortException();
            }
            if (bodyStates_[instance.graph.get()] == BodyState::Open &&
                !instance.graph->funcType()->hasExitType()) {
                diags_->of(SemanticDiag::GenericInstantiationCycle)
                    .atOrigin(call->origin())
                    .commit(tmpl->name, typeBindingsToString(bindings));
                throw BuildAbortException();
            }
            return instance.graph;
        }
    }
    if (!checkOnly) {
        for (const GenericInstance &instance : tmpl->instances) {
            if (sameBindings(instance.bindings) && instance.extents == extents &&
                sameConstas(instance.constas)) {
                if (instance.failed) {
                    // Built once and it did not compile for these types. Outside a scope that is
                    // the program's error as much as it was the first time; inside one the answer
                    // is "no instance", and the reason the first build kept is handed on so a
                    // second program's attempt answers with the same cause.
                    if (speculative() != nullptr) {
                        speculative()->noteFailedMemo(instance.failureWhy);
                        return nullptr;
                    }
                    throw BuildAbortException();
                }
                // A recursive call of the instance being built can share its graph, but only once
                // its return type is known. A function with no declared return type has none yet:
                // returning the open graph would hand the caller half a type.
                if (bodyStates_[instance.graph.get()] == BodyState::Open &&
                    !instance.graph->funcType()->hasExitType()) {
                    diags_->of(SemanticDiag::GenericInstantiationCycle)
                        .atOrigin(call->origin())
                        .commit(tmpl->name, typeBindingsToString(bindings));
                    throw BuildAbortException();
                }
                // An instance is one graph whichever unit asked for it. The unit that asked first
                // owns it; every later requester is recorded on the same record so the merged table
                // names all of them.
                if (currentUnit() != nullptr && currentUnit()->module != nullptr) {
                    const std::string requester =
                        context_ != nullptr ? context_->moduleIdentity(*currentUnit()->module)
                                            : currentUnit()->module->name();
                    for (auto &record : program_->genericInstances_) {
                        if (record.graph.get() != instance.graph.get()) {
                            continue;
                        }
                        if (std::find(
                                record.requesters.begin(),
                                record.requesters.end(),
                                requester) == record.requesters.end()) {
                            record.requesters.push_back(requester);
                        }
                        break;
                    }
                }
                return instance.graph;
            }
        }
    }
    const auto isResourceBinding = [](const std::string &name, const Type *bound) {
        return name.rfind(kClauseBindingPrefix, 0) == 0 && bound != nullptr;
    };
    std::string typeText, bindingsText;
    const type_bindings_t nameBindings = camel::compile::typecheck::instanceOrderedBindings(
        tmpl->funcType,
        ownNames,
        tmpl->outerBindings,
        bindings);
    // The name lists the arguments in the order the declaration writes them, as the key does: the
    // instance's type parameters (head first), then its template and resource bindings in
    // parameter order.
    for (const auto &[name, bound] : nameBindings) {
        if (isPassedTemplateBinding(name)) {
            // A receiver's passed template: its identity (the template and the `with` parameters
            // its value binds) is what names the instance, under the receiver parameter's name.
            typeText += (typeText.empty() ? "" : ", ") + bound->toString();
            bindingsText += (bindingsText.empty() ? "" : ", ") + passedTemplateParameterName(name) +
                            " = " + bound->toString();
            continue;
        }
        if (isResourceBinding(name, bound)) {
            // A resource binding carries the type whose resources the call adopted (a callback or a
            // stream). Its parameter/element type is already an instance type argument; the hidden
            // binding adds only the resource the call's position names, in the clause's own text.
            // Function and stream are one branch: both bind by the clause, while `bindingsText` and
            // the instance key keep the whole bound type so instances differing only in resources
            // stay distinct. A callback's clause names its parameters the way its own type text
            // does; without the names the clause would print `#0` for `item`, and the name of an
            // instance would stop being the name its source uses.
            std::string clause;
            if (bound->code() == TypeCode::Stream) {
                clause =
                    camel::core::sem::toString(static_cast<const StreamType *>(bound)->resources());
            } else if (bound->code() == TypeCode::Function) {
                const auto *callback = static_cast<const FunctionType *>(bound);
                std::vector<std::string_view> argNames;
                if (callback->hasArgNames()) {
                    const size_t count = callback->withTypesCount() + callback->normTypesCount();
                    argNames.reserve(count);
                    for (size_t i = 0; i < count; ++i) {
                        argNames.push_back(callback->argNameAt(i));
                    }
                }
                camel::core::sem::SignatureText text;
                text.argNames = argNames;
                clause        = camel::core::sem::toString(callback->resources(), text);
            } else {
                // A parameter of any other kind carries the resource in its members (a field, an
                // element, a payload): its spelling with those members is what its instance
                // argument says, so two values of one named type whose fields reach differently
                // are two instances.
                clause = camel::core::type::resourceBindingText(bound);
            }
            if (!clause.empty()) {
                typeText += (typeText.empty() ? "" : ", ") + clause;
            }
            const std::string boundText =
                bound->code() == TypeCode::Function || bound->code() == TypeCode::Stream
                    ? bound->toString()
                    : camel::core::type::resourceBindingText(bound);
            bindingsText += (bindingsText.empty() ? "" : ", ") + name + " = " + boundText;
            continue;
        }
        typeText += (typeText.empty() ? "" : ", ") + bound->toString();
        bindingsText += (bindingsText.empty() ? "" : ", ") + name + " = " + bound->toString();
    }
    // The `constas` values in the order the declaration writes them, for the instance name
    // and the label of a diagnostic reported in the instance.
    std::string constasValues, constasText;
    const size_t withParams = tmpl->funcType->withTypesCount();
    for (size_t i = 0; i < withParams + tmpl->funcType->normTypesCount(); ++i) {
        if (i < withParams ? !tmpl->funcType->withIsConstasAt(i)
                           : !tmpl->funcType->normIsConstasAt(i - withParams)) {
            continue;
        }
        const std::string name(tmpl->funcType->argNameAt(i));
        const auto found = constas.find(name);
        if (found == constas.end()) {
            continue;
        }
        constasValues +=
            (constasValues.empty() ? "" : ", ") + constasDisplayTextOf(found->second.data);
        constasText += (constasText.empty() ? "" : ", ") + name + " = " +
                       constasDisplayTextOf(found->second.data);
    }
    const std::string instanceArguments = bindingsText.empty()  ? constasText
                                          : constasText.empty() ? bindingsText
                                                                : bindingsText + ", " + constasText;
    const std::string instanceTypes     = typeText.empty()        ? constasValues
                                          : constasValues.empty() ? typeText
                                                                  : typeText + ", " + constasValues;
    // A resource-only instance with no type argument and no resource clause to name is the
    // function itself (`count`, not `count<>`); the brackets appear when there is an argument or
    // a resource clause to write (`count<pure>`), which is what tells two instances apart.
    const std::string instanceName =
        instanceTypes.empty() ? tmpl->name : std::format("{}<{}>", tmpl->name, instanceTypes);
    std::vector<std::string> instanceTypeArgs;
    std::vector<std::string> instanceConstArgs;
    {
        // The same argument texts the instance key is made of: the manifest row's type and
        // `constas` arguments are this list, so the row's key and the table's key cannot differ.
        const InstanceArguments arguments = instanceArgumentsOf(tmpl, bindings, &constas);
        instanceTypeArgs                  = arguments.typeArgs;
        instanceConstArgs                 = arguments.constArgs;
    }
    // A type argument built out of the one an instance on the call cycle already holds asks for
    // an instance at every level (`T`, then `T[]`, then `T[][]`), so the family of instances has
    // no fixed point and no count of them is what bounds it. This is refused where the growth
    // first appears rather than by the count below, which stays as the bound of design principles
    // 7.5 for the recursion whose type arguments are many but do not contain one another.
    // Design principles 7.4: a named dimension is not such a growth -- it is not part of the
    // instance key at all -- so only the types the key is made of are compared.
    if (!checkOnly) {
        for (const GenericInstance &open : tmpl->instances) {
            const auto state = bodyStates_.find(open.graph.get());
            if (state == bodyStates_.end() || state->second != BodyState::Open) {
                continue;
            }
            for (const auto &[name, type] : bindings) {
                Type *earlier = findTypeBinding(open.bindings, name);
                if (earlier == nullptr || earlier->equals(type) ||
                    !typeHasProperPart(type, earlier)) {
                    continue;
                }
                diags_->of(SemanticDiag::GenericTypeArgumentGrows)
                    .atOrigin(call->origin())
                    .commit(name, tmpl->name, earlier->toString(), type->toString());
                throw BuildAbortException();
            }
        }
        if (tmpl->openInstances >= kMaxOpenInstancesOfOne ||
            instantiationDepth_ >= kMaxInstantiationDepth) {
            diags_->of(SemanticDiag::GenericInstantiationTooDeep)
                .atOrigin(call->origin())
                .commit(
                    tmpl->name,
                    typeBindingsToString(bindings),
                    tmpl->openInstances >= kMaxOpenInstancesOfOne
                        ? std::format(
                              "{} instances of it are already being built inside one another",
                              tmpl->openInstances)
                        : std::format(
                              "{} instantiations are already nested inside one another",
                              instantiationDepth_));
            throw BuildAbortException();
        }
    }

    // Where an error in the body is reported it also says which call asked for the instance:
    // a secondary location at the call. The one-line format prints it after the message as
    // " [in the instance ..., instantiated by the call at line:col]".
    const DiagLabel instanceLabel{
        SourceRange{call->origin()},
        tmpl->name.empty()
            ? std::format(
                  "in a list comprehension whose elements have type '{}'",
                  bindings.empty() ? std::string("?") : bindings.front().second->toString())
            : std::format(
                  "in the instance '{}' of the generic function '{}' with {}, instantiated by "
                  "the call",
                  instanceName,
                  tmpl->name,
                  instanceArguments),
        ""};
    // The name the instance goes by in a `static error` chain: the function with its type
    // arguments as a call writes them (`save_at::<i64[]>`); a comprehension's template has no
    // name, so it is described instead.
    const std::string chainName =
        tmpl->name.empty()
            ? std::format(
                  "a list comprehension whose elements have type '{}'",
                  bindings.empty() ? std::string("?") : bindings.front().second->toString())
        : instanceTypes.empty() ? tmpl->name
                                : std::format("{}::<{}>", tmpl->name, instanceTypes);

    // The instance is built where the function was declared, not where it is called.
    struct BuildState {
        Builder &self;
        compile_graph_ptr_t graph;
        node_scope_ptr_t nodeScope;
        graph_scope_ptr_t graphScope;
        decorated_scope_ptr_t decoratedScope;
        template_scope_ptr_t templateScope;
        type_bindings_t bindings;
        ExtentValues extents;
        ConstasValues constas;
        bool synced, varied, declaresVariable, calleeAllowed;
        node_handle_t lastSynced;
        camel::core::module::module_ptr_t module;
        std::vector<std::string> namespacePath;
        std::vector<const std::vector<Reference> *> usingFrames;
        GenericTemplate &opened;
        BuildState(
            Builder &b, GenericTemplate &t, const std::string &display,
            camel::source::origin_id_t callOrigin)
            : self(b), graph(b.currGraph_), nodeScope(b.nodeScope_), graphScope(b.graphScope_),
              decoratedScope(b.decoratedScope_), templateScope(b.templateScope_),
              bindings(b.typeBindings_), extents(b.extentBindings_), constas(b.constasBindings_),
              synced(b.synced_), varied(b.varied_), declaresVariable(b.declaresVariable_),
              calleeAllowed(b.genericCalleeAllowed_), lastSynced(b.lastSyncedNode_),
              module(b.module_), namespacePath(b.namespacePath_), usingFrames(b.usingFrames_),
              opened(t) {
            ++self.instantiationDepth_;
            ++opened.openInstances;
            self.instanceFrames_.push_back({display, callOrigin, {}});
        }
        ~BuildState() {
            --opened.openInstances;
            self.instanceFrames_.pop_back();
            self.module_               = module;
            self.namespacePath_        = std::move(namespacePath);
            self.usingFrames_          = std::move(usingFrames);
            self.currGraph_            = graph;
            self.nodeScope_            = nodeScope;
            self.graphScope_           = graphScope;
            self.decoratedScope_       = decoratedScope;
            self.templateScope_        = templateScope;
            self.typeBindings_         = std::move(bindings);
            self.extentBindings_       = std::move(extents);
            self.constasBindings_      = std::move(constas);
            self.synced_               = synced;
            self.varied_               = varied;
            self.declaresVariable_     = declaresVariable;
            self.genericCalleeAllowed_ = calleeAllowed;
            self.lastSyncedNode_       = lastSynced;
            --self.instantiationDepth_;
        }
    };

    // Whatever the body of this instance says goes to the scope's sink while it is built: a body
    // that does not compile for the types it was tried with may belong to a candidate nobody wants,
    // and it is the one thing a search is allowed to hold back (`SpeculativeInstantiation`). With
    // no scope open this changes nothing.
    BodyDiagnostics bodyDiags(*this);
    const size_t instanceIndex =
        checkOnly ? (checkRoot ? 0 : declarationCheckInstances_[tmpl.get()].size())
                  : tmpl->instances.size();
    const size_t diagsBefore   = diags_->count();
    const size_t errorsBefore  = diags_->count(Severity::Error);
    compile_graph_ptr_t graph;
    // The bookkeeping of a body that failed, wherever it failed: the instance is remembered as
    // failed (a second attempt at the same types is answered without building it again), what it
    // said is located and labelled as the instance's, and its graph leaves the graph it was tried
    // in. A candidate whose body does not compile for these types does not apply here, and its
    // graph is not a function the program has: left a subgraph, it would be part of the program as
    // a graph nothing calls -- encoded with the rest, walked by any pass that walks the closure,
    // and compiled by a backend that compiles what the closure holds.
    // A template declared at the top level keeps the graph it was declared in: that graph is its
    // unit's top graph, which belongs to no program and outlives every build. An instance built at
    // the top level is nested in the asking unit's top graph, whichever program (or run) asked.
    const auto markFailed = [&] {
        if (checkOnly) {
            // Check graphs are detached and their failure belongs to the check's own memo; the
            // template's ordinary instances and its outer graph are not touched.
            if (checkRoot) {
                declarationCheckRootFailed_ = true;
            } else {
                auto &known = declarationCheckInstances_[tmpl.get()];
                if (instanceIndex < known.size()) {
                    known[instanceIndex].failed = true;
                } else {
                    known.push_back({bindings, constas, extents, graph, true});
                }
            }
            if (foreign) {
                diags_->locateByOriginFrom(diagsBefore);
            }
            diags_->addRelatedToErrorsFrom(diagsBefore, instanceLabel, 3);
            return;
        }
        if (instanceIndex < tmpl->instances.size()) {
            tmpl->instances[instanceIndex].failed = true;
            // Keep the first body's reason with the failure: a second program can ask at the same
            // types, and the memo then answers it without a diagnostic of its own.
            if (speculative() != nullptr) {
                tmpl->instances[instanceIndex].failureWhy = speculative()->reason();
            }
        }
        if (graph && graph->outerGraph() != nullptr) {
            // The instance stays in `tmpl->instances` as the memo of the attempt, so the graph
            // object itself is kept; only the place in its outer graph's subgraphs goes.
            graph->outerGraph()->eraseSubGraph(graph);
        }
        if (foreign) {
            diags_->locateByOriginFrom(diagsBefore);
        }
        diags_->addRelatedToErrorsFrom(diagsBefore, instanceLabel, 3);
    };
    try {
        BuildState saved(*this, *tmpl, chainName, call->origin());
        AttrScope attrs(currentAttrs_, tmpl->attrs);
        currGraph_      = tmpl->ownerGraph;
        module_         = tmpl->module;
        namespacePath_  = tmpl->namespacePath;
        usingFrames_    = tmpl->usingFrames;
        nodeScope_      = tmpl->nodeScope;
        graphScope_     = tmpl->graphScope;
        decoratedScope_ = tmpl->decoratedScope;
        templateScope_  = tmpl->templateScope;
        typeBindings_   = tmpl->outerBindings;
        typeBindings_.insert(typeBindings_.end(), bindings.begin(), bindings.end());
        extentBindings_       = extents;
        constasBindings_      = constas;
        synced_               = false;
        varied_               = false;
        declaresVariable_     = false;
        genericCalleeAllowed_ = false;
        lastSyncedNode_       = {};

        // The builder's own substitution of the template's signature at the call's bindings. A
        // record's type is the checker's; a function type it writes with no clause takes the
        // clause this concrete type carries at that position (the one published from the actual
        // argument's value), so the instance made from the record and the one made from the
        // bindings alone have the same signature. The read goes through `recordedType`. The
        // checker's type is the record's: the changes below are made to a signature of this
        // instance, never to the one the record holds.
        FunctionType *concreteType = instantiateFunctionType(tmpl->funcType, bindings, &extents);
        // The record's type is the instance's signature: the declaration's type at the bindings,
        // with no `constas` parameter (a compile-time value, not a port) and the receiver's
        // generic-function parameters already concrete. A disagreement between it and the
        // signature the bindings make is the compiler's own error, not a reason to build another
        // instance. The record carries the resources the checker inferred for the declaration (a
        // clause the declaration did not write is its inferred `pure`), while the bindings alone
        // leave an unwritten clause open: the two agree in their types and parameters, and the
        // record's own clause is the one the instance carries.
        if (recordedInstance != nullptr && recordedInstance->type != nullptr) {
            FunctionType *bindingsType = concreteType;
            if (recordedOverrides != nullptr ||
                (genericValueParameters != nullptr && !genericValueParameters->empty())) {
                bindingsType = withConcreteGenericValueParameters(bindingsType, valueOverrides());
            }
            if (!camel::core::type::typeEqualsIgnoringResources(
                    recordedInstance->type,
                    bindingsType)) {
                reportInternalError(
                    call,
                    std::format(
                        "the checker's record of the instance of '{}' gives the type '{}' while "
                        "the bindings it states make '{}'",
                        tmpl->name,
                        recordedInstance->type->toString(),
                        bindingsType->toString()));
            }
        }
        const bool fromRecordedType =
            recordedInstance != nullptr && recordedInstance->type != nullptr;
        FunctionType *funcType =
            fromRecordedType
                ? tt::as_ptr<FunctionType>(recordedType(recordedInstance->type, concreteType))
                : concreteType;
        if (const StaticErrorType *failure = findStaticErrorType(funcType); failure != nullptr) {
            // The signature the call gives the declaration is a type expression that failed
            // (reference/types.cn.md 8.3): the call is the application that reached it.
            reportStaticError(failure, call->origin());
        }
        if (funcType->hasExitType()) {
            // A result type the declaration writes with a `constas` value it does not have yet
            // (`ShapeOf<F, const has_aux>`) is computed here, where the call's values are bound:
            // the application waited for them with the parameter's name in the value's place
            // (GCT, `TypeValue::ofParam`), and the type the call has is the one its values select.
            if (Type *resolved =
                    resolveConstasValueApplications(funcType->exitType(), constas, tmpl->func);
                resolved != funcType->exitType()) {
                if (fromRecordedType) {
                    funcType = funcType->withExitType(resolved);
                } else {
                    static_cast<OpenFunctionType *>(funcType)->setExitType(resolved);
                }
            }
        }
        // The instance is one per set of resources the call gives its parameters, and its own
        // declared type says what its body reaches from the moment it is made: a pass that later
        // puts a body into this graph is judged against this type, so the type cannot be narrower
        // than the sets the call brings. A declaration that wrote a clause keeps it and takes the
        // call's sets beside it; a declaration that wrote none is measured from its body instead
        // (the effect analysis's inferred signatures), so it stays open here.
        //
        // A `pure` clause is the one form this does not touch: it promises no write at all
        // (`uses only *`), so a call the body makes through a parameter that writes is a body
        // reaching past its promise, and widening the type would turn that violation into a
        // promise the source never made. The check reports it instead (`checkInferredResources`).
        camel::core::sem::ResourceSignature adopted;
        funcType = adoptCallbackClauses(funcType, bindings, &adopted);
        if (recordedOverrides != nullptr ||
            (genericValueParameters != nullptr && !genericValueParameters->empty())) {
            funcType = withConcreteGenericValueParameters(
                tt::as_ptr<FunctionType>(funcType),
                valueOverrides());
        }
        if (adopted.mode == camel::core::sem::ResourceSignature::Mode::Concrete &&
            funcType->resources().mode == camel::core::sem::ResourceSignature::Mode::Concrete &&
            !funcType->resources().pure()) {
            const camel::core::sem::ResourceSignature resources =
                camel::core::sem::both(funcType->resources(), adopted);
            if (fromRecordedType) {
                funcType = funcType->withResources(resources);
            } else {
                static_cast<OpenFunctionType *>(funcType)->setResources(resources);
            }
        }
        const auto graphId          = context_->graphIds().allocate();
        // A template written at the top level is a top-level template: its instances are top-level
        // graphs of the unit that asks for them wherever the call stands, and the call's own graph
        // does not decide that. (Reading a type argument above may have moved the builder off the
        // top level; the template's own level is what the instance belongs to.)
        const bool topLevelInstance =
            !checkOnly && (atTopLevel() || isTopLevelGraph(tmpl->ownerGraph.get()));
        // An instance of a top-level generic function is a top-level graph of the unit that asked
        // for it: it hangs from that unit's top graph, and belongs to the unit whoever declared
        // the template. An instance of a generic template written inside a body hangs from the
        // body's graph, like every other function of the body. A check graph is detached.
        const compile_graph_ptr_t instanceOuter =
            checkOnly
                ? nullptr
                : (topLevelInstance ? (currentUnit() != nullptr ? ensureUnitTopGraph(*currentUnit())
                                                                : tmpl->ownerGraph)
                                    : tmpl->ownerGraph);
        const auto instancePortOrigins = parameterPortOrigins(context_, tmpl->func);
        graph                          = tmpl->name.empty() ? createCompileGraph(
                                                                  draftOwners(),
                                                                  *context_->sourceContext(),
                                                                  graphId,
                                                                  funcType,
                                                                  instanceOuter,
                                                                  "",
                                                                  instancePortOrigins)
                                                            : createCompileGraph(
                                                                  draftOwners(),
                                                                  *context_->sourceContext(),
                                                                  graphId,
                                                                  funcType,
                                                                  instanceOuter,
                                                                  instanceName,
                                                                  instancePortOrigins);
        if (!checkOnly) {
            noteGraphCreator(graph.get());
            // The body of the instance is the template's: the names it reads resolve in the
            // module that declares the template, whichever unit asked for the instance. The unit
            // that owns the graph for the build output is not the module its table belongs to.
            if (tmpl->module != nullptr) {
                graph->setTableModule(
                    context_ != nullptr ? context_->moduleIdentity(*tmpl->module)
                                        : tmpl->module->name());
            }
        }
        if (checkOnly) {
            // A check graph is detached from the program: no subgraph link, no owner and no
            // manifest row. Its graph is kept for the effect pass and reported through the
            // declaration's root map.
            if (checkRoot) {
                declarationCheckRootGraph_                       = graph;
                declarationCheckRootGraphTemplates_[graph.get()] = tmpl.get();
                camel::utils::phase::count("gir.declaration_check.graphs", 1);
            } else {
                camel::utils::phase::count("gir.declaration_check.helper_graphs", 1);
            }
            declarationCheckGraphTemplates_[graph.get()] = tmpl.get();
            declarationCheckGraphs_.push_back(graph);
            declarationCheckGraphsSet_.insert(graph.get());
        }
        if (!checkOnly) {
            if (const auto declaring = program_->units_.find(tmpl->module.get());
                declaring != program_->units_.end() && !tmpl->name.empty()) {
                // Shown with the module that declares it (design principles 14.2).
                graph->setName(qualifiedName(*declaring->second, instanceName));
            }
        }
        if (topLevelInstance) {
            // The instance of a top-level generic function is a top-level graph of the unit that
            // asked for it (it hangs from that unit's top graph): what the instance is made of is
            // the template's body, and the file its nodes are written in is the template's
            // (`tableModule`), but which unit's output carries it is answered by the unit that
            // hangs from it.
            program_->genericInstanceGraphs_.insert(graph.get());
            if (!tmpl->name.empty()) {
                ProgramState::GenericInstanceRecord record;
                record.owner                 = currentUnit();
                record.templateModule        = tmpl->module.get();
                record.templateName          = templateBaseNameOf(*tmpl);
                record.templateNamespace     = templateNamespaceOf(*tmpl);
                record.templateQualifiedName = templateQualifiedNameOf(*tmpl);
                record.templateSignature =
                    tmpl->funcType != nullptr ? tmpl->funcType->toString() : std::string();
                record.templateOverload = tmpl->overload;
                record.instanceName    = instanceName;
                record.qualifiedName   = graph->name();
                record.signature       = funcType->toString();
                record.closedSignature = funcType->closed()->toString();
                record.typeArgs        = instanceTypeArgs;
                record.constArgs       = instanceConstArgs;
                record.declarationIdentity = tmpl->localDeclaration;
                record.enclosingInstance   = tmpl->localEnclosing;
                if (currentUnit() != nullptr && currentUnit()->module != nullptr) {
                    record.requesters.push_back(
                        context_ != nullptr ? context_->moduleIdentity(*currentUnit()->module)
                                            : currentUnit()->module->name());
                }
                record.graph = graph;
                record.named = true;
                program_->genericInstances_.push_back(std::move(record));
            }
        }
        if (checkOnly) {
            if (!checkRoot) {
                declarationCheckInstances_[tmpl.get()].push_back(
                    {bindings, constas, extents, graph, false});
            }
        } else {
            tmpl->instances.push_back({bindings, constas, extents, graph, false});
            program_->genericInstanceBodies_.insert(graph.get());
            program_->genericInstanceTemplates_[graph.get()] = tmpl.get();
            // A generic `#impl` function's executor is chosen here, at instantiation, because this
            // is where the instance's types are known (rule impl-kernel-site). An instance
            // whose type has no executor keeps the body and runs it: the body is the semantics, so
            // the result is the same, and `std::profile` tells the two paths apart.
            adoptImplKernel(tmpl, graph, funcType, bindings);
            // The instance takes the declaration's parameter defaults as they are: they are
            // constants, the same for every instance, and a call of the instance fills them.
            if (const auto found = defaults_.find(tmpl.get()); found != defaults_.end()) {
                defaults_[graph.get()] = found->second;
            }
        }
        // Scopes are kept by name under the scope they were entered from, here the scope the
        // function was declared in: two functions written in place, which have no name to
        // tell them apart, need two scopes; so do two generic overloads, which share their
        // name. Two overloads can also be given the same instance name -- `init::<P>(opt: Sgd,
        // params: P)` and `init::<P>(opt: Adam, params: P)` are both `init<Model>` for a
        // `Model` -- and they must not share a scope either: one instance's parameters would
        // answer for the other's names. Two instances of one template can share their printed
        // name too while their resource signatures differ in hidden components (a stream's
        // access mode or result alias); their scopes must still be distinct, or a `with`
        // parameter of the first answers for the second's name. The graph is the one thing no
        // two instances share.
        enterGraphScope(
            graph,
            std::format(
                "{}@{:p}#{:p}",
                instanceName,
                static_cast<void *>(tmpl.get()),
                static_cast<void *>(graph.get())));
        // The body keeps the `on nodes` tags of the generic declaration: they are the same for
        // every instance, and they were resolved once (tagFactsOf remembers by node).
        const TagFacts tags = tagFactsOf(tmpl->func, camel::core::tag::Func);
        // A type function the body applies to a `constas` parameter (`match type Bag<T, const n>`)
        // is settled while the body is built, and settling it folds the guards its declaration
        // writes: the values the call binds answer for them, the same values the result type is
        // computed with.
        std::unordered_map<std::string, data_ptr_t> bodyGuardValues;
        for (const auto &[name, held] : constas) {
            if (held.data != nullptr &&
                std::dynamic_pointer_cast<PrimaryData<bool>>(held.data) != nullptr) {
                bodyGuardValues[name] = held.data;
            }
        }
        GuardValueScope bodyGuardScope(*this, std::move(bodyGuardValues));
        const GCT::Node *recordedCopy =
            recordedInstance != nullptr ? recordedInstance->body : nullptr;
        std::string bodyKey;
        if (recordedInstance != nullptr && !recordedInstance->key.empty()) {
            // The record's identity is the bindings it states: a function value's resource clause
            // is published only when the builder has built that value's graph, which can be after
            // the checker walked this call. The key the walk wrote then names the instance with the
            // clause still open, while the bindings the record carries name the instance the call
            // actually asks for; the builder reads the key from those bindings, so one identity
            // names one copy (the copy the checker made at the open clause is not this identity's).
            const std::string identity = instanceKeyOf(tmpl, bindings, &constas);
            bodyKey                    = identity.empty() ? recordedInstance->key : identity;
            if (bodyKey != recordedInstance->key) {
                recordedCopy = nullptr;
            }
        } else if (recordedCopy != nullptr) {
            // A round's copy: the record keeps one key, for the last round it walked, and the
            // copy is in the instance table under the key that round made it with. The key the
            // record names for the round is read from the table, not computed again.
            const GCT::Tree *copyTree = GCT::Tree::of(recordedCopy);
            if (camel::compile::typecheck::GenericsState *state = existingGenerics();
                state != nullptr && copyTree != nullptr) {
                if (const auto *entry =
                        state->table.findByBody(copyTree, copyTree->idOf(recordedCopy));
                    entry != nullptr && entry->bodyTree == copyTree &&
                    entry->body == recordedCopy) {
                    bodyKey = entry->key.text;
                }
            }
            if (bodyKey.empty()) {
                // The record names a copy the instance table does not hold: no key to read, so
                // the call is built the way one without a checked copy is.
                recordedCopy = nullptr;
            }
        }
        if (bodyKey.empty()) {
            bodyKey = instanceKeyOf(tmpl, bindings, &constas);
        }
        // The declaration's own check graph is built from the declaration's body node; a helper
        // instance uses the checked copy the checker made for its key and reads through its record.
        // An instance the call's record names is that copy: the builder does not ask the checker
        // for another one.
        GCT::node_ptr_t bodyFunction = tmpl->func;
        std::optional<InstanceReadScope> instanceRead;
        if (!checkRoot) {
            if (recordedCopy != nullptr) {
                bodyFunction = const_cast<GCT::Node *>(recordedCopy);
            } else {
                bodyFunction =
                    typedInstanceFunction(tmpl, funcType, typeBindings_, bodyKey, &constas);
            }
            instanceRead.emplace(*this, bodyKey);
        }
        // The rounds a body's private records are keyed by belong to the body: an instance is
        // built from its own root, not inside the round the call that asked for it stands in.
        std::optional<InstanceRoundPathScope> instanceRounds;
        if (!checkRoot) {
            instanceRounds.emplace(*this);
        }
        if (funcType->hasExitType() && GCT::hasTypeOfPlaceholder(funcType->exitType())) {
            // A result type may be computed from the parameters (`AdamState<typeof(params)>`).
            // The checker has resolved it on the checked copy; read its answer there before the
            // body is checked against it. The declaration's own node is never asked: a generic
            // instance is built for the types this call bound, and only the copy holds them.
            try {
                graph->setExitType(resolveTypeNode(funcType->exitType(), bodyFunction));
                funcType = graph->funcType();
            } catch (...) {
                leaveScope();
                throw;
            }
        }
        buildFuncBody(
            bodyFunction,
            graph,
            funcType,
            instanceName,
            tags,
            &constas,
            genericValueParameters);
        // The instance carries the generic declaration's facts on its exit node, the way a named
        // function's graph does: `#macro` is one of them (design principles 9.8), read back by
        // tag::declaresMacro rather than written as a flag, and `#jit` another (tag::declaresJit).
        camel::core::tag::markMacro(graph->edit(), tags.declaration);
        camel::core::tag::markJit(graph->edit(), tags.declaration);
        leaveScope();
        // The instance's graph is built; its private records stay with the record: the same
        // instance is built again for another request of the same key (a library build after the
        // program's own), and that build reads the checker's records of the copy the way this one
        // did. The table lets them go when the program does.
    } catch (const BuildAbortException &) {
        markFailed();
        // A body that does not compile for the types it was tried with is not a function this
        // position necessarily wants: inside a scope the attempt is answered with "no instance" and
        // what the body said stays in the scope's sink (`SpeculativeInstantiation`). Outside one
        // the diagnostic stands and the build aborts, as it always did.
        if (speculative() != nullptr) {
            return nullptr;
        }
        throw;
    } catch (...) {
        // Not a language error: nothing about it is the caller's to judge.
        markFailed();
        throw;
    }
    // A statement of the body that fails is skipped so that the rest is still checked; the
    // instance is unusable all the same.
    if (diags_->count(Severity::Error) > errorsBefore) {
        markFailed();
        if (speculative() != nullptr) {
            return nullptr;
        }
        throw BuildAbortException();
    }
    return graph;
}

Type *Builder::resolveTypeNode(Type *type, const GCT::node_ptr_t &at) {
    if (type == nullptr) {
        return nullptr;
    }
    // A type the body writes may apply a type function to a `constas` parameter of the declaration
    // (`match type Bag<T, const n>`): the value is the instance's, the same one the result type is
    // computed with, so the application is settled before the type is read any further instead of
    // standing as a call.
    if (!constasBindings_.empty()) {
        type = resolveConstasValueApplications(type, constasBindings_, at);
    }
    // `typeof e` is a placeholder the front end made: the type layer holds a type variable named
    // `typeof#<n>`, and the expression the type layer knows nothing about is the tree's, under
    // that number (GCT::Tree::makeTypeOfPlaceholder). The tree asked is the one the type was
    // written in -- `at`'s -- because an instance of a generic function is built by the module that
    // calls it while the type was written in the module that declared it.
    const auto operandNamed = [&](const std::string &name) -> GCT::node_ptr_t {
        const GCT::Tree *written = at != nullptr ? GCT::Tree::of(at) : tree_;
        return written != nullptr ? written->typeOfOperandOf(name) : nullptr;
    };
    const auto operandOf = [&](Type *held) -> GCT::node_ptr_t {
        if (!GCT::isTypeOfPlaceholder(held)) {
            return nullptr;
        }
        const auto *variable = tt::as_ptr<TypeVarType>(held);
        return operandNamed(variable->name());
    };
    // `typeof e`: the type of the value `e` would have. A build-time tuple is taken without a
    // FILL, as `indices` and `...` take one. The type checker answers for a written type, in the
    // current static expansion round path (`typeofRoundTypes`), or outside any round from the
    // ordinary record (`typeofTypes`). It never reports `TypeOfNotAValue`. A refusal the checker
    // stated -- no matching overload, or a static access key that is not constant -- aborts
    // silently; any other missing operand type is the builder's internal error.
    const auto resolvePlaceholder = [&](Type *held) -> Type * {
        GCT::node_ptr_t expression = operandOf(held);
        GUARD(expression != nullptr, "typeof holds the expression it was made with.");
        const auto *variable   = tt::as_ptr<TypeVarType>(held);
        const std::string name = variable != nullptr ? variable->name() : std::string();
        if (const GCT::TypedTree::TypedNode *record = at != nullptr ? typedRecordOf(at) : nullptr;
            record != nullptr) {
            // Static expansion records are keyed by the round path the checker walked; an exact
            // path wins over a loop's `kAnyRound` record, which stands for every round of a loop
            // the checker could not count.
            if (const auto rounds = record->typeofRoundTypes.find(name);
                rounds != record->typeofRoundTypes.end()) {
                const auto &byPath = rounds->second;
                if (const auto exact = byPath.find(typeOfRounds_); exact != byPath.end()) {
                    return boundType(exact->second);
                }
                for (const auto &[path, type] : byPath) {
                    if (path.size() != typeOfRounds_.size()) {
                        continue;
                    }
                    bool matches = true;
                    for (size_t i = 0; i < path.size(); ++i) {
                        if (!path[i].matches(typeOfRounds_[i])) {
                            matches = false;
                            break;
                        }
                    }
                    if (matches) {
                        return boundType(type);
                    }
                }
            }
            const auto found = record->typeofTypes.find(name);
            if (found != record->typeofTypes.end()) {
                return boundType(found->second);
            }
            if (const auto reason = record->typeofFallbacks.find(name);
                reason != record->typeofFallbacks.end()) {
                if (reason->second ==
                    GCT::TypedTree::TypedNode::TypeOfFallback::ReportedNoMatching) {
                    // The checker stated the refusal at the operand; the build aborts without a
                    // second report and without inferring a type for it.
                    throw BuildAbortException();
                }
            }
        }
        const auto reportMissingType = [&]() {
            const std::string written = sourceTextOf(expression);
            diags_->of(InternalDiag::UnknownInternalError)
                .atOrigin(at != nullptr ? at->origin() : expression->origin())
                .commit(
                    "the typeof(" + written +
                    ") has no type: the checker recorded neither a type nor a refusal for it");
            throw BuildAbortException();
        };
        reportMissingType();
        return nullptr;
    };
    if (GCT::isTypeOfPlaceholder(type)) {
        return resolvePlaceholder(type);
    }
    if (GCT::hasTypeOfPlaceholder(type)) {
        // `typeof e` gives the type `e` would have and evaluates nothing, so it is a type
        // expression, not only a whole type: it may stand as the argument
        // of a type function, and `ElementOf<typeof xs>` is the element type of what `xs` holds.
        // Each `typeof` met on the way down is resolved to the type it stands for; the type
        // function is then applied to a concrete argument like any other.
        std::function<Type *(Type *)> resolveTypeOfs = [&](Type *held) -> Type * {
            if (GCT::isTypeOfPlaceholder(held)) {
                return resolvePlaceholder(held);
            }
            if (held->code() == MatchTypeType::typeCode()) {
                // A `match type` finds its subject where a type stands, so a `typeof` written
                // there is resolved the same way (`ElementOf<typeof xs>` is a `match type` whose
                // subject is the `typeof`). The subject is also what a case may name in its
                // result (`case set => KeyOf<T>` holds the `typeof` too), so every part of the
                // type is resolved; once the subject is the type `typeof` stood for, the case
                // that selects it is the one the `match type` is (typevar.cpp
                // `substituteTypeVars`).
                auto *match = tt::as_ptr<MatchTypeType>(held);
                std::vector<Type *> params;
                bool changed = false;
                for (Type *param : match->paramsSpan()) {
                    Type *resolved = resolveTypeOfs(param);
                    changed        = changed || resolved != param;
                    params.push_back(resolved);
                }
                if (!changed) {
                    return held;
                }
                // No binding is in play here: `expandTypePacks` is the substitution that asks a
                // type to evaluate with nothing bound, which is what the subject being the type
                // `typeof` stood for makes possible. A selected result is itself a type
                // expression, so resolving the subject does not stop at the match's boundary.
                Type *expanded = expandTypePacks(match->cloneWithParams(params));
                return expanded == held || !GCT::hasTypeOfPlaceholder(expanded)
                           ? expanded
                           : resolveTypeOfs(expanded);
            }
            if (held->code() == TypeCode::Struct) {
                auto *record = tt::as_ptr<StructType>(held);
                if (!record->named()) {
                    return held;
                }
                // Applying a named struct's type function leaves its declaration and arguments
                // in the instance. Resolve those arguments just as the arguments of any other
                // type function, and instantiate the same declaration anew (`AdamState<typeof
                // params>` is `AdamState<P>` once the expression's type is known). An unnamed
                // struct is not such an application and keeps the ordinary whole-type rule.
                std::vector<Type *> arguments;
                bool changed = false;
                for (Type *argument : record->typeArgs()) {
                    Type *resolved = resolveTypeOfs(argument);
                    changed        = changed || resolved != argument;
                    arguments.push_back(resolved);
                }
                return changed ? StructType::get(record->decl(), arguments) : held;
            }
            if (!held->isOtherType()) {
                return held;
            }
            auto *applied = static_cast<OtherType *>(held);
            if (!applied->typeArguments()) {
                return held;
            }
            std::vector<Type *> arguments;
            bool changed = false;
            for (Type *argument : applied->paramsSpan()) {
                Type *resolved = resolveTypeOfs(argument);
                changed        = changed || resolved != argument;
                arguments.push_back(resolved);
            }
            if (!changed) {
                return held;
            }
            if (held->code() == TypeCallType::typeCode() &&
                std::all_of(arguments.begin(), arguments.end(), [](Type *argument) {
                    return !containsTypeVar(argument);
                })) {
                // The arguments are concrete now, so the function is one the type it computes
                // stands for; one it does not accept stays a call and is reported where it is
                // used. The computed type may expose another type expression, which is resolved
                // here too rather than being left for the outer whole-type check. A type variable
                // still waits for `boundType` below, just as the `typeof` waited for this walk.
                const auto *call = tt::as_ptr<TypeCallType>(held);
                std::string error;
                if (Type *computed = TypeCallType::evaluate(call->name(), arguments, error)) {
                    return computed == held || !GCT::hasTypeOfPlaceholder(computed)
                               ? computed
                               : resolveTypeOfs(computed);
                }
            }
            return applied->cloneWithParams(arguments);
        };
        type = resolveTypeOfs(type);
    }
    if (GCT::hasTypeOfPlaceholder(type)) {
        diags_->of(SemanticDiag::TypeOfNotWholeType)
            .atOrigin(at != nullptr ? at->origin() : 0)
            .commit(describeTypeForReport(
                type,
                at != nullptr ? GCT::Tree::of(at) : tree_,
                constasValueBindings(constasBindings_)));
        throw BuildAbortException();
    }
    Type *bound = boundType(type);
    if (const StaticErrorType *failure = findStaticErrorType(bound); failure != nullptr) {
        // A type function whose body failed for the arguments this use gives (reference/types.cn.md
        // 8.3): the failure names the applications that reached it, and the build adds the
        // instances it is in. It is reported where the type is written.
        reportStaticError(failure, at != nullptr ? at->origin() : 0);
    }
    if (containsTypeCall(bound) && !containsTypeVar(bound)) {
        // A guard the type layer could not read is the reason the match is still there, when there
        // is one: pointing at the type would send the reader to the wrong place, since the case's
        // pattern may well reach it.
        if (pendingCaseGuardProblem_.has_value() && containsGuardedTypeMatch(bound)) {
            const WhenResult pending = *pendingCaseGuardProblem_;
            pendingCaseGuardProblem_.reset();
            reportWhenProblem(pending, bound->toString(), at);
        }
        // The variables are bound and the type function does not accept what they were bound to.
        std::string what = bound->toString();
        std::string why  = "it is not defined for its argument";
        describeUnevaluatedTypeCall(bound, what, why);
        diags_->of(SemanticDiag::TypeFunctionNotApplicable)
            .atOrigin(at != nullptr ? at->origin() : 0)
            .commit(what, why);
        throw BuildAbortException();
    }
    return bound;
}

Type *Builder::visitTypeNode(const GCT::node_ptr_t &gct) {
    ENTER("TYPE");
    Type *type = resolveTypeNode(gct->dataType(), gct);
    LEAVE("TYPE");
    return type;
}

} // namespace camel::compile::gir

namespace camel::compile::gir {

std::vector<std::string> genericSignaturesOf(const camel::core::module::Entity &entity) {
    std::vector<std::string> signatures;
    for (const camel::compile::TemplatePtr &tmpl : camel::compile::templatesOfEntity(entity)) {
        if (tmpl != nullptr && tmpl->funcType != nullptr) {
            signatures.push_back(tmpl->funcType->toString());
        }
    }
    return signatures;
}

generic_template_ptr_t Builder::girTemplateOf(const camel::compile::Template &tmpl) const {
    if (program_ != nullptr) {
        const auto found = program_->girTemplates_.find(&tmpl);
        if (found != program_->girTemplates_.end()) {
            camel::utils::phase::count("gir.templates.bridged_reads", 1);
            return found->second;
        }
    }
    camel::utils::phase::count("gir.templates.unbridged", 1);
    return nullptr;
}

std::vector<generic_template_ptr_t>
Builder::girTemplatesOfEntity(const camel::core::module::Entity &entity) const {
    std::vector<generic_template_ptr_t> templates;
    for (const camel::compile::TemplatePtr &decl : camel::compile::templatesOfEntity(entity)) {
        if (decl == nullptr) {
            continue;
        }
        if (generic_template_ptr_t tmpl = girTemplateOf(*decl); tmpl != nullptr) {
            templates.push_back(std::move(tmpl));
        }
    }
    return templates;
}

} // namespace camel::compile::gir
