// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a name written in a function body or an initializer stands for (design principles
 * 14.2, "模块与命名空间"; the graph model, section 8). Namespaces are not objects: a name of
 * a module is a path (`Tools::inc`), and these rules only decide which path a written name
 * means.
 *
 * There is one rule of precedence -- the first row that has the name wins -- and its rows are
 * listed in ONE place: `name_layers.h`. `name_resolver.cpp` asks that order for a value name and
 * for a type name, and `name_layers.h` decides and words the several-candidates case, so the two
 * chains report an ambiguous name in the same words and neither makes its own.
 *
 * This file keeps the helpers a value lookup reads from the module's own scopes and exports:
 * whether a name is declared locally, which qualified name it means, what the prelude exports.
 * Within a row, functions of one name form a set of overloads; across rows nothing is merged,
 * except the operators (`__add__` and the like), whose overloads come from everywhere.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/core/context/context_fwd.h"
#include "core/module/entity_internal.h"

using namespace camel::core::error;
using namespace camel::core::module;

namespace camel::compile::gir {

bool Builder::isOperatorName(const std::string &name) {
    return name.size() > 4 && name.starts_with("__") && name.ends_with("__");
}

Builder::ModuleUnit *Builder::currentModuleUnit() const {
    if (!module_) {
        return nullptr;
    }
    const auto it = program_->units_.find(module_.get());
    return it == program_->units_.end() ? nullptr : it->second.get();
}

bool Builder::declaredLocally(const std::string &name) const {
    const ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr) {
        return false;
    }
    // The scopes between the current one and the module's top level, which are not looked at.
    const auto below = [&](auto scope, const auto &top) {
        for (; scope && scope != top; scope = scope->outer()) {
            if (scope->has(name, false)) {
                return true;
            }
        }
        return false;
    };
    return below(nodeScope_, unit->nodeScope) || below(graphScope_, unit->graphScope) ||
           below(templateScope_, unit->templateScope) ||
           below(decoratedScope_, unit->decoratedScope);
}

bool Builder::declaredAtTopLevel(const ModuleUnit &unit, const std::string &name) const {
    // Whether a name is of the module's top level is the name table's reading of the module's
    // declarations; the unit's scopes hold the handles of what was declared.
    const camel::compile::name::ModuleNames *names =
        unit.module != nullptr ? nameTableFor(*unit.module) : nullptr;
    return names != nullptr && names->declaresAtTopLevel(name);
}

std::string Builder::moduleLevelName(const std::string &written) const {
    const ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr || declaredLocally(written)) {
        return written;
    }
    // `shapes::area` in the module `shapes` is `area` (N7).
    std::string own = written;
    if (const std::string &self = module_->name(); !self.empty() && own.starts_with(self + "::")) {
        own = own.substr(self.size() + 2);
    }
    // From the innermost namespace out (N1).
    for (size_t depth = namespacePath_.size() + 1; depth-- > 0;) {
        const std::string candidate = joinedName(namespacePath_, depth, own);
        if (declaredAtTopLevel(*unit, candidate)) {
            return candidate;
        }
    }
    return written;
}

std::optional<camel::core::module::entity> Builder::preludeEntity(const std::string &name) {
    if (module_ == nullptr || program_ == nullptr || program_->exports_ == nullptr ||
        context_ == nullptr) {
        return std::nullopt;
    }
    // Whether the prelude row holds a value name of `name` is the name table's reading of the
    // prelude's export set; the entity itself is fetched here.
    const camel::compile::name::RowResult row =
        program_->nameTable_.importedRow(*module_, NameRow::Prelude, name, false);
    if (row.status != camel::compile::name::RowResult::Status::Held) {
        return std::nullopt;
    }
    const module_ptr_t prelude = context_->preludeModule();
    if (prelude == nullptr || prelude.get() == module_.get()) {
        // Inside the prelude: its names are its own, layer 2, and a call there is resolved by the
        // module's own declarations alone.
        return std::nullopt;
    }
    auto found = program_->exports_->exportedEntity(*prelude, Reference(name));
    if (!found.has_value() || found->isTag()) {
        return std::nullopt;
    }
    return found;
}

bool Builder::sameParameterTypes(FunctionType *a, FunctionType *b) {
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
}

} // namespace camel::compile::gir
