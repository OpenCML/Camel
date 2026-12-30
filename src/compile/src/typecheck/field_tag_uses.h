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
camel::core::type::Type *tagParameterType(
    const camel::core::module::Module &module, camel::core::tag::TagId id, size_t index);

/// One written tag use and the tags a group use names: the arguments' types and values, kept in
/// `tags` under the first tag of each name. A use naming no declared tag, or a tag that does not
/// apply to a field, adds nothing: the graph builder reports those when it reads the facts.
void collectFieldTagUse(
    const camel::core::module::Module &module, const gct::TagUse &use,
    std::vector<ResolvedFieldTag> &tags, std::unordered_set<std::string> &names,
    std::unordered_set<camel::core::tag::TagId> &seen);

} // namespace camel::compile::typecheck
