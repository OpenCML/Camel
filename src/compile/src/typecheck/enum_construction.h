// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What an enum construction's written name (`Shape::Circle`) names, and the field types its
 * arguments stand in: read from the name table, the imports and the enum's declaration alone.
 */

#pragma once

#include "camel/core/module/module.h"
#include "camel/core/ref.h"
#include "camel/core/type/base.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/typevar.h"
#include "name_table.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace camel::compile::typecheck {

using camel::core::type::Type;

struct EnumVariantInfo {
    camel::core::type::EnumType *type             = nullptr;
    size_t tag                                    = 0;
    const camel::core::type::EnumVariant *variant = nullptr;
};

/// `Shape::Circle` as the variant of a type this module declares or imports. A qualified name
/// whose prefix is not a type, or whose short name is not a variant, is not construction.
inline std::optional<EnumVariantInfo> enumVariantOfName(
    const camel::compile::name::NameTable &names, const camel::core::module::Module &module,
    const std::string &written) {
    const size_t last = written.rfind("::");
    if (last == std::string::npos || last == 0 || last + 2 >= written.size()) {
        return std::nullopt;
    }
    const std::string prefix    = written.substr(0, last);
    const std::string shortName = written.substr(last + 2);
    Type *resolved              = nullptr;
    if (const name::ModuleNames *table = names.find(&module); table != nullptr) {
        if (const auto found = table->types.find(prefix); found != table->types.end()) {
            for (const name::Declaration *declaration : found->second) {
                if (declaration == nullptr || declaration->node == nullptr ||
                    declaration->node->size() == 0 || declaration->node->at(0) == nullptr) {
                    continue;
                }
                resolved = declaration->node->at(0)->dataType();
                if (resolved != nullptr) {
                    break;
                }
            }
        }
    }
    if (resolved == nullptr) {
        if (const auto imported = module.getImportedType(Reference(prefix)); imported.has_value()) {
            resolved = *imported;
        }
    }
    if (resolved == nullptr) {
        return std::nullopt;
    }
    camel::core::type::EnumType *type = camel::core::type::asEnumType(resolved);
    if (type == nullptr && resolved->code() == camel::core::type::TypeCode::TypeFunc) {
        type = camel::core::type::asEnumType(
            static_cast<camel::core::type::TypeFunctionType *>(resolved)->body());
    }
    if (type == nullptr || type->decl() == nullptr || !type->decl()->defined()) {
        return std::nullopt;
    }
    const auto variant = type->decl()->findVariant(shortName);
    if (!variant.has_value()) {
        return std::nullopt;
    }
    EnumVariantInfo info;
    info.type    = type;
    info.tag     = *variant;
    info.variant = &type->decl()->variants()[*variant];
    return info;
}

/// The field types a construction's arguments stand in: the instance's when it is known, the
/// declaration's written field types otherwise.
inline const std::vector<camel::core::type::Type *> &
enumFieldTypes(const EnumVariantInfo &info, const camel::core::type::EnumType *expected) {
    if (expected != nullptr && expected->decl() == info.type->decl() && expected->complete() &&
        !expected->pending()) {
        return expected->variant(info.tag).fieldTypes;
    }
    if (!info.type->decl()->generic() && info.type->complete() && !info.type->pending()) {
        return info.type->variant(info.tag).fieldTypes;
    }
    return info.variant->fieldTypes;
}

} // namespace camel::compile::typecheck
