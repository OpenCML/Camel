// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A generic function value passed to a generic receiver: the template identity its position
 * carries for the receiver's version, and the concrete type that position takes in the receiver
 * instance.
 */

#pragma once

#include "camel/compile/gct/node.h"
#include "camel/compile/gct/tree.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typevar.h"

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::compile {

/// The signature a generic function value still has once its first `boundWith` `with` arguments
/// are bound to it: those parameters are not part of the type a position sees. They are bound in
/// declaration order; the flags and the names of the rest are kept. A signature whose shape this
/// cannot rebuild is returned unchanged, so the position still says no (`Pass` does not match an
/// unbound `with`). The type checker states a generic function value's type with it and the graph
/// builder states the graph value's type with it, so a value the checker records and the value
/// the graph builds are one type.
inline camel::core::type::FunctionType *
functionTypeAfterBoundWith(const camel::core::type::FunctionType *signature, size_t boundWith) {
    if (signature == nullptr || boundWith == 0) {
        return const_cast<camel::core::type::FunctionType *>(signature);
    }
    const size_t withCount = signature->withTypesCount();
    if (boundWith > withCount || signature->hasWithRest()) {
        return const_cast<camel::core::type::FunctionType *>(signature);
    }
    camel::core::type::FunctionTypeFactory factory;
    if (signature->hasExitType()) {
        factory.setExitType(signature->exitType());
    }
    for (size_t i = boundWith; i < withCount; ++i) {
        const std::string name(signature->argNameAt(i));
        if (signature->withIsConstasAt(i)) {
            factory.addWithConstasArg(name, signature->withTypeAt(i));
        } else {
            factory.addWithArg(
                name,
                signature->withTypeAt(i),
                signature->withIsVarAt(i),
                signature->withNeedsCompileTimeAt(i));
        }
    }
    const size_t normCount = signature->normTypesCount();
    for (size_t i = 0; i < normCount; ++i) {
        const bool rest = signature->hasRest() && i + 1 == normCount;
        if (rest) {
            factory.addRestArg(std::string(signature->argNameAt(withCount + i)));
        } else {
            const std::string name(signature->argNameAt(withCount + i));
            if (signature->normIsConstasAt(i)) {
                factory.addConstasArg(name, signature->normTypeAt(i));
            } else {
                factory.addNormArg(name, signature->normTypeAt(i), signature->normIsVarAt(i));
            }
        }
    }
    return factory.build();
}

/// The name of the binding a generic receiver carries for one of its generic-function parameters.
/// The value is the identity of the template the caller passed (its qualified name, the `with`
/// parameters its value has bound, and the module it is declared in). It is part of the instance
/// key, so a receiver specialized for one template is not the instance of another, and one
/// template is one instance however its applications type it.
inline std::string passedTemplateBindingName(std::string_view parameterName) {
    return std::string("$template:") + std::string(parameterName);
}

inline bool isPassedTemplateBinding(std::string_view name) {
    return name.starts_with("$template:");
}

/// The receiver parameter a passed-template binding stands for (`$template:f` -> `f`).
inline std::string passedTemplateParameterName(std::string_view bindingName) {
    return std::string(bindingName.substr(std::string_view("$template:").size()));
}

/// The identity text of a generic function value: the template's qualified name, the `with`
/// parameters its value binds (`with <a, b>`), and the module identity that tells two modules of
/// one name apart. The text takes no function type: what the receiver's applications do with the
/// template is what fixes their instances, and the value's own applied types are none of them.
inline std::string passedTemplateIdentityText(
    const std::string &moduleIdentity, const std::string &qualifiedName,
    const std::vector<std::string> &boundWithNames) {
    std::string text = qualifiedName;
    if (!boundWithNames.empty()) {
        text += " with <";
        for (size_t i = 0; i < boundWithNames.size(); ++i) {
            text += (i == 0 ? "" : ", ") + boundWithNames[i];
        }
        text += ">";
    }
    text += " in " + moduleIdentity;
    return text;
}

/// The identity text of a declaration a compile-time callable `with` argument names: a generic
/// template's qualified name, or an overload group's group name, in the identity of the module
/// that names it (`@entry/left.cml::twice`), the shape `typeIdentityText` gives a named type. One
/// producer: the checker and the graph builder both key a callable's expansion by this text, so
/// two same-signature declarations (`twice`, `thrice`) key two instances and one declaration
/// keys one.
inline std::string
callableIdentityText(const std::string &moduleIdentity, const std::string &name) {
    if (moduleIdentity.empty()) {
        return name;
    }
    return moduleIdentity + "::" + name;
}

/// The start of the source place an origin names: the file and the byte offset its primary span
/// begins at. False when the context holds no span for it (a node made without source).
inline bool callableSourcePlaceOf(
    const camel::source::SourceContext &source, camel::source::origin_id_t origin,
    std::pair<camel::source::source_file_id_t, std::size_t> &place) {
    if (origin == camel::source::kInvalidOriginId) {
        return false;
    }
    const camel::source::OriginRecord *record = source.origin(origin);
    if (record == nullptr || record->primarySpan == camel::source::kInvalidSpanId) {
        return false;
    }
    const camel::source::SourceSpan *span = source.span(record->primarySpan);
    if (span == nullptr || !span->valid()) {
        return false;
    }
    place = {span->fileId, span->startOffset};
    return true;
}

/// Whether the subtree of `root` holds `wanted`.
inline bool callableNodeHolds(const gct::Node *root, const gct::Node *wanted) {
    if (root == nullptr || wanted == nullptr) {
        return false;
    }
    if (root == wanted) {
        return true;
    }
    for (std::size_t i = 0; i < root->size(); ++i) {
        const gct::node_ptr_t child = root->at(i);
        if (child != nullptr && callableNodeHolds(child.get(), wanted)) {
            return true;
        }
    }
    return false;
}

/// The identity text of a callable `with` argument whose declaration group is written inside a
/// body (`first`'s local `bump` overloads): the group's name in the identity of the module that
/// names it, and the place the group has in the source: the name of the declaration it is
/// written in (`first`), and which of that declaration's same-named groups it is, counted in
/// source order. A group a body declares is that body's declaration, not the module's, so two
/// bodies' groups of one name are two declarations and their instances do not mix; a module-level
/// group keeps the `module::name` text. The place is read from the call's node, the same node the
/// checker and the builder hold, and from the source positions of the name's declarations, never
/// from a process, a compile or the order the tree was built, so both sides compute one text
/// across processes and cache reads: the hidden `$template:` binding carries it and the instance
/// key reads it.
inline std::string callableLocalIdentityText(
    const std::string &moduleIdentity, const std::string &name, const gct::Tree *tree,
    const gct::Node *written, const camel::source::SourceContext *source) {
    std::string outerName;
    std::size_t ordinal = 1;
    if (tree != nullptr && written != nullptr) {
        // The named function the call is written in: the innermost one whose body's subtree holds
        // the call. A lambda carries no name and claims nothing, so a name written in a lambda is
        // still written in the function around it.
        const gct::Node *outer = nullptr;
        std::size_t outerId    = static_cast<std::size_t>(gct::Tree::kInvalidNodeId);
        for (std::size_t id = 0; id < tree->nodeCount(); ++id) {
            const gct::Node *node = tree->nodeOf(static_cast<gct::Tree::NodeId>(id));
            if (node == nullptr || node->type() != gct::NodeKind::FUNC || node->name().empty() ||
                id >= outerId) {
                continue;
            }
            bool holds = false;
            for (std::size_t child = 1; child < node->size() && !holds; ++child) {
                holds = callableNodeHolds(node->at(child).get(), written);
            }
            if (holds) {
                outer   = node;
                outerId = id;
            }
        }
        outerName = outer != nullptr ? outer->name() : std::string();
        // The same-named local declarations written beside the call: the group's place among the
        // declaration's same-named groups is the count of the places before the call's place in
        // source order. A name that is a module declaration is not local and is not counted.
        std::vector<const gct::Node *> declarations;
        for (std::size_t id = 0; id < tree->nodeCount(); ++id) {
            const gct::Node *node = tree->nodeOf(static_cast<gct::Tree::NodeId>(id));
            if (node == nullptr || node->type() != gct::NodeKind::FUNC || node->name() != name ||
                tree->enclosingFunctionOf(node) != outer) {
                continue;
            }
            declarations.push_back(node);
        }
        std::pair<camel::source::source_file_id_t, std::size_t> usePlace;
        const bool haveUse =
            source != nullptr && callableSourcePlaceOf(*source, written->origin(), usePlace);
        std::set<std::pair<camel::source::source_file_id_t, std::size_t>> before;
        std::set<camel::source::origin_id_t> beforeIds;
        for (const gct::Node *declaration : declarations) {
            std::pair<camel::source::source_file_id_t, std::size_t> place;
            if (source != nullptr && callableSourcePlaceOf(*source, declaration->origin(), place)) {
                if (haveUse && place < usePlace) {
                    before.insert(place);
                }
            } else if (
                !haveUse && declaration->origin() != camel::source::kInvalidOriginId &&
                written->origin() != camel::source::kInvalidOriginId &&
                declaration->origin() < written->origin()) {
                beforeIds.insert(declaration->origin());
            }
        }
        ordinal = (haveUse ? before.size() : beforeIds.size()) + 1;
    }
    const std::string place = outerName.empty() ? std::string("@") : outerName;
    return callableIdentityText(moduleIdentity, name) + "#" + place + "." + std::to_string(ordinal);
}

/// The type that carries a template identity as a binding value. A type variable is a type with
/// no structure and no runtime value, so the identity is compared, printed and keyed as the text
/// it is, and takes part in no assignability or instantiation of a signature.
inline camel::core::type::Type *passedTemplateIdentityType(const std::string &identityText) {
    return camel::core::type::TypeVarType::create(identityText, false);
}

/// The concrete type a receiver's generic-function parameter has in its instance: the tuple of
/// the types of the template's bound `with` arguments, in declaration order. The values travel
/// through the receiver call in this tuple, and the body applies the template with them; a
/// template with no bound `with` argument carries the empty tuple.
inline camel::core::type::Type *
passedTemplateParameterType(const std::vector<camel::core::type::Type *> &boundWithTypes) {
    return camel::core::type::TupleType::create(boundWithTypes);
}

/// The receiver's signature with each generic-function parameter it receives replaced by the
/// concrete type that parameter has in this instance (the tuple of the bound `with` argument
/// types). The type checker and the graph builder both start from the declared signature and
/// both call this, so the checked copy and the graph carry one signature for one instance.
inline camel::core::type::FunctionType *withConcreteGenericValueParameters(
    camel::core::type::FunctionType *signature,
    const std::vector<std::pair<std::string, camel::core::type::Type *>> &overrides) {
    if (signature == nullptr || overrides.empty()) {
        return signature;
    }
    for (const auto &[name, type] : overrides) {
        const size_t withCount = signature->withTypesCount();
        bool replaced          = false;
        for (size_t i = 0; i < withCount; ++i) {
            if (signature->argNameAt(i) == name) {
                signature = signature->withWithTypeAt(i, type);
                replaced  = true;
                break;
            }
        }
        if (!replaced) {
            for (size_t i = 0; i < signature->normTypesCount(); ++i) {
                if (signature->argNameAt(withCount + i) == name) {
                    signature = signature->withNormTypeAt(i, type);
                    break;
                }
            }
        }
    }
    return signature;
}

} // namespace camel::compile
