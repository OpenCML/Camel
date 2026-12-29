// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A field's written `tags` uses, resolved to the tag declarations the module or its imports name:
 * each use's parameter types and argument record value. One use and one module are all this
 * reads; the checker's walk keeps the collection state.
 */

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/compile/gir/ruleset_tag.h"
#include "camel/core/data/base.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/module/module.h"
#include "camel/core/ref.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/struct.h"
#include "camel/utils/type.h"
#include "field_tags.h"

#include <cstddef>
#include <string>
#include <unordered_set>
#include <vector>

namespace camel::compile::typecheck {

struct ResolvedFieldTag {
    std::string qualified;
    camel::compile::field_tags::Tag tag;
    camel::core::data::data_ptr_t value;
};

struct FieldTagCollection {
    bool known = false;
    std::vector<ResolvedFieldTag> tags;
};

/// The type a tag parameter resolved to in the module that declares the tag, for the type of
/// `tags`. Only a value type is readable here: a function, a type parameter and an unresolved
/// parameter are not read, and the graph builder refuses a tag argument accordingly.
inline camel::core::type::Type *tagParameterType(
    const camel::core::module::Module &module, camel::core::tag::TagId id, size_t index) {
    if (module.context() == nullptr) {
        return nullptr;
    }
    const camel::core::tag::ParamType *resolved = module.context()->tagParamType(module, id, index);
    if (resolved == nullptr || resolved->kind != camel::core::tag::ParamTypeKind::Value) {
        return nullptr;
    }
    return resolved->type;
}

/// One written tag use and the tags a group use names: the arguments' types and values, kept in
/// `tags` under the first tag of each name. A use naming no declared tag, or a tag that does not
/// apply to a field, adds nothing: the graph builder reports those when it reads the facts.
inline void collectFieldTagUse(
    const camel::core::module::Module &module, const gct::TagUse &use,
    std::vector<ResolvedFieldTag> &tags, std::unordered_set<std::string> &names,
    std::unordered_set<camel::core::tag::TagId> &seen) {
    const std::optional<camel::core::tag::TagId> id =
        camel::compile::gir::resolveTagUse(module, module.context()->programExports(), use.name);
    if (!id.has_value()) {
        return; // the graph builder reports the undeclared tag when it reads the facts
    }
    const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
    if (decl == nullptr) {
        return;
    }
    if (decl->isGroup()) {
        if (!seen.insert(*id).second) {
            return;
        }
        for (const Reference &member : decl->aliases) {
            gct::TagUse memberUse = use;
            memberUse.name        = member.toString();
            collectFieldTagUse(module, memberUse, tags, names, seen);
        }
        return;
    }
    if ((decl->on & camel::core::tag::Field) == 0) {
        return; // the builder reports a tag written where it does not apply
    }
    std::vector<camel::compile::field_tags::Argument> arguments;
    camel::core::data::StructDataFactory argumentRecord;
    bool argumentsKnown = true;
    for (size_t i = 0; i < use.args.size(); ++i) {
        const std::string name = i < decl->params.size() ? decl->params[i].name : std::to_string(i);
        camel::core::type::Type *type = nullptr;
        if (i < decl->params.size()) {
            type = tagParameterType(module, *id, i);
        } else if (decl->variadic && !decl->params.empty()) {
            type = tagParameterType(module, *id, decl->params.size() - 1);
        } else if (decl->names) {
            type = camel::core::type::Type::String();
        }
        if (type == nullptr) {
            return; // a function or unresolved argument has no readable value here
        }
        arguments.push_back(camel::compile::field_tags::Argument{name, type});
        const gct::node_ptr_t argument = i < use.args.size() ? use.args[i] : nullptr;
        if (argument != nullptr && argument->type() == gct::NodeKind::DATA) {
            argumentRecord.add(name, argument->data());
        } else {
            argumentsKnown = false;
        }
    }
    camel::core::data::data_ptr_t tagValue;
    if (argumentsKnown) {
        camel::core::type::Type *argumentsType =
            camel::compile::field_tags::argumentsType(arguments);
        tagValue = argumentRecord.buildAs(tt::as_ptr<camel::core::type::StructType>(argumentsType));
        if (tagValue == nullptr) {
            tagValue = argumentRecord.build();
        }
    }
    // Two tags of one name would be one field of the record. The builder reports the
    // conflict when it reads the facts; the checker keeps the first for the type it binds.
    if (!names.insert(decl->ident).second) {
        return;
    }
    tags.push_back(
        ResolvedFieldTag{
            decl->name,
            camel::compile::field_tags::Tag{
                decl->ident,
                camel::compile::field_tags::argumentsType(arguments)},
            std::move(tagValue)});
}

} // namespace camel::compile::typecheck
