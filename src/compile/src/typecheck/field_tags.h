// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The types a field's `tags` record has, shared by the type checker and the graph builder.
 *
 * A tag's arguments are one record (a `width(w: int)` gives `{ w: int }`, a tag with none gives
 * `{}`), and the fine tags of one field are one record whose fields are named by the tags. The
 * checker binds the second record as the type of the round's `tags`; the builder builds the value
 * of the same record. Both take the field's type from these functions, so the type the checker
 * reads and the type the builder gives the constant are one shape.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/composite/struct.h"

#include <string>
#include <vector>

namespace camel::compile::field_tags {

using camel::core::type::StructType;
using camel::core::type::StructTypeFactory;
using camel::core::type::Type;

/// One field of a tag's argument record: the parameter's name and the type it restores to.
struct Argument {
    std::string name;
    Type *type = nullptr;
};

/// One tag of a field: the name `tags.<name>` reads and the type of its arguments record.
struct Tag {
    std::string name;
    Type *arguments = nullptr;
};

/// The struct type of one tag's argument record. A parameter whose type is not known is left
/// out; every caller has already resolved the tag's arguments before asking.
inline Type *argumentsType(const std::vector<Argument> &arguments) {
    StructTypeFactory fields;
    for (const Argument &argument : arguments) {
        if (argument.type != nullptr) {
            fields.add(argument.name, argument.type);
        }
    }
    return fields.build();
}

/// The struct type of a field's `tags` record. Two tags of one name would be one field: the first
/// stands, as `StructDataFactory` keeps the first value it is given.
inline Type *tagsType(const std::vector<Tag> &tags) {
    StructTypeFactory fields;
    for (const Tag &tag : tags) {
        if (tag.arguments != nullptr) {
            fields.add(tag.name, tag.arguments);
        }
    }
    return fields.build();
}

} // namespace camel::compile::field_tags
