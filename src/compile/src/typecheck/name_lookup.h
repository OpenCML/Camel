// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The checker's readings of a value name at the module and import layers: the declarations a
 * module's own table holds under a name, the row a `using namespace` in force opens, the import
 * rows a value name is read through and the row that answers, the module-level name the rows are
 * asked under, the namespace path of a top-level declaration, the block head whose module exports
 * a name as an entity, and the value type a module's operator declaration states. They hold no
 * checker state; the table, the scopes and the module are passed in.
 */

#pragma once

#include "checker_helpers.h"
#include "name_layers.h"
#include "name_resolver.h"
#include "name_table.h"

#include "camel/compile/gct/node.h"
#include "camel/core/module/module.h"
#include "camel/core/ref.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace camel::compile::typecheck {

using ::Reference;
using camel::core::type::Type;

/// The declarations a module's own table holds under `name`: its functions first, then its
/// generics, in the order the table read them. A null entry is skipped.
inline void declarationsUnder(
    const name::ModuleNames &table, const std::string &name,
    std::vector<const name::Declaration *> &out) {
    if (const auto functions = table.functions.find(name); functions != table.functions.end()) {
        for (const name::Declaration *declaration : functions->second) {
            if (declaration != nullptr) {
                out.push_back(declaration);
            }
        }
    }
    if (const auto generics = table.generics.find(name); generics != table.generics.end()) {
        for (const name::Declaration *declaration : generics->second) {
            if (declaration != nullptr) {
                out.push_back(declaration);
            }
        }
    }
}

/// The declarations a `using namespace` in force brings under `written` (`Builder::throughUsing`
/// for a namespace of this module): each opened namespace, relative to the namespace the code is
/// written in, joins with `written` to a top-level declaration of the module. A function of a
/// namespace is written at the module's top level under its qualified name, so the table answers
/// for it once the qualified name is formed; a qualified name the module does not declare is
/// read through the opened namespace's import row, as `Builder::throughUsing` reads it after the
/// module's own names. `frames` are the `using namespace` lists in force, outermost first.
/// The declarations it brings are put in `declarations`; returns whether the row holds the name.
/// `imported` and `builtin` report the layer that held it when the import row answered.
inline bool usingNamespaceRow(
    const name::NameTable &names, const camel::core::module::Module &module,
    const std::vector<const std::vector<Reference> *> &frames,
    const std::vector<std::string> &namespacePath, const std::string &written,
    std::vector<const name::Declaration *> &declarations, bool *imported = nullptr,
    bool *builtin = nullptr) {
    const name::ModuleNames *table = names.find(&module);
    for (const std::vector<Reference> *frame : frames) {
        if (frame == nullptr) {
            continue;
        }
        for (const Reference &using_ : *frame) {
            const std::string prefixed = using_.toString() + "::" + written;
            if (table != nullptr) {
                for (std::size_t depth = namespacePath.size() + 1; depth-- > 0;) {
                    const std::string candidate = joinedName(namespacePath, depth, prefixed);
                    if (!table->declaresAtTopLevel(candidate)) {
                        continue;
                    }
                    declarationsUnder(*table, candidate, declarations);
                    if (!declarations.empty()) {
                        return true;
                    }
                }
            }
            const name::RowResult found =
                names.importedRow(module, NameRow::ImportedByName, prefixed, false);
            if (found.status == name::RowResult::Status::Held) {
                declarations = found.declarations;
                if (imported != nullptr) {
                    *imported = !found.builtin;
                }
                if (builtin != nullptr) {
                    *builtin = found.builtin;
                }
                return true;
            }
        }
    }
    return false;
}

/// What the import rows answer for a value name. A row that answers stops the walk: `held` is the
/// row holding the name (`RowView::held`), `entity` whether it holds a value entity
/// (`RowResult::Held`), `builtin` and `imported` the row's built-in layer flags, `opened` a
/// `using namespace` in force that holds the name with no top-level declaration, and
/// `declarations` what the row brings.
struct ImportRowAnswer {
    bool answered = false;
    bool held     = false;
    bool entity   = false;
    bool builtin  = false;
    bool imported = false;
    bool opened   = false;
    std::vector<const name::Declaration *> declarations;
};

/// The import rows a value name is read through, from the row of a name imported by name through
/// the prelude, in `nameRows`' order: each row is asked under the name it reads (the written
/// name, or the module-level name for the prelude), and the first row that holds the name
/// answers. `usingAnswer` is the answer of the using-namespace row, which needs the `using
/// namespace` lists in force and the opened module's own table and is therefore answered by the
/// caller; null when no `using namespace` is in force, so the row is passed over.
inline ImportRowAnswer importRowAnswer(
    const name::NameTable &names, const camel::core::module::Module &module,
    const std::string &written, const std::string &preludeName,
    const ImportRowAnswer *usingAnswer) {
    for (const NameRowMeaning &meaning : rowsFrom(NameRow::ImportedByName)) {
        switch (meaning.row) {
        case NameRow::UsingNamespace:
            if (usingAnswer != nullptr) {
                return *usingAnswer;
            }
            continue;
        case NameRow::ImportedByName: {
            const name::RowResult found =
                names.importedRow(module, NameRow::ImportedByName, written, false);
            if (found.status != name::RowResult::Status::Held) {
                continue;
            }
            ImportRowAnswer answer;
            answer.answered     = true;
            answer.held         = true;
            answer.entity       = true;
            answer.builtin      = found.builtin;
            answer.imported     = !found.builtin;
            answer.declarations = found.declarations;
            return answer;
        }
        case NameRow::EveryImport:
        case NameRow::AmbientImport: {
            const name::RowResult found = names.importedRow(module, meaning.row, written, false);
            if (found.status == name::RowResult::Status::Absent) {
                continue;
            }
            ImportRowAnswer answer;
            answer.answered     = true;
            answer.held         = true;
            answer.entity       = found.status == name::RowResult::Status::Held;
            answer.builtin      = found.builtin;
            answer.imported     = !found.builtin;
            answer.declarations = found.declarations;
            return answer;
        }
        case NameRow::Prelude: {
            // The prelude's entity is the prelude's export of the module-qualified name; a
            // prelude that is this module itself answers nothing (`preludeEntity`).
            const name::RowResult found =
                names.importedRow(module, NameRow::Prelude, preludeName, false);
            if (found.status != name::RowResult::Status::Held) {
                continue;
            }
            ImportRowAnswer answer;
            answer.answered     = true;
            answer.held         = true;
            answer.entity       = true;
            answer.builtin      = true;
            answer.declarations = found.declarations;
            return answer;
        }
        default:
            continue;
        }
    }
    return ImportRowAnswer{};
}

/// The module-level name of a name no local scope holds: a written name qualified by the module's
/// own name is read without it; then the candidate the namespace chain from the innermost
/// namespace out names, and the written name when none is declared at the top level.
inline std::string moduleLevelNameOf(
    const camel::core::module::Module &module, const std::vector<std::string> &namespacePath,
    const std::string &written, const name::NameTable &names) {
    std::string own                = written;
    const std::string &self        = module.name();
    const name::ModuleNames *table = names.find(&module);
    if (!self.empty() && own.starts_with(self + "::")) {
        own.erase(0, self.size() + 2);
    }
    for (std::size_t depth = namespacePath.size() + 1; depth-- > 0;) {
        const std::string candidate = joinedName(namespacePath, depth, own);
        if (table != nullptr && table->declaresAtTopLevel(candidate)) {
            return candidate;
        }
    }
    return written;
}

/// The namespace path of a top-level declaration (`Builder::namespacesOf`): the tree's own record
/// when it has one, else the path its written name (or the first bound name of the statement)
/// states. `recorded` is the tree's record, null when it has none.
inline std::vector<std::string>
namespacePathOf(const std::vector<std::string> *recorded, const gct::node_ptr_t &node) {
    if (recorded != nullptr) {
        return *recorded;
    }
    std::string named =
        node->type() == gct::NodeKind::DECL || node->type() == gct::NodeKind::FUNC ||
                node->type() == gct::NodeKind::NREF || node->type() == gct::NodeKind::DREF
            ? node->name()
            : std::string();
    if (named.empty()) {
        std::vector<std::string> bound;
        name::collectTopLevelBoundNames(node, bound);
        for (const std::string &candidate : bound) {
            if (!checker_helpers::pathOfName(candidate).empty()) {
                named = candidate;
                break;
            }
        }
    }
    return checker_helpers::pathOfName(named);
}

/// The innermost block head whose module exports `written` as an entity: the BlockHead row a
/// headed block's body reads the name from, a head that exports a tag not being one. Null when no
/// head answers.
inline const camel::core::module::Module *headExportingEntity(
    const name::NameTable &names,
    const std::vector<std::shared_ptr<camel::core::module::Module>> &heads,
    const std::string &written) {
    for (auto head = heads.rbegin(); head != heads.rend(); ++head) {
        if (*head == nullptr) {
            continue;
        }
        if (names.headAnswer(**head, written) == name::ExportAnswer::Entity) {
            return head->get();
        }
    }
    return nullptr;
}

/// The value type of a name the table lists as an operator group: a native function that also
/// stands as the module's operator for its own name (`nodes(d: Graph) => Node[]`). Its one
/// declaration's signature is the type a value use of the name has; a group of several overloads
/// has no one type, and a declaration with an open or rest signature no stated one.
inline Type *operatorValueType(const name::Declaration &decl, const name::NameTable &names) {
    if (decl.when != nullptr || decl.pass || decl.module == nullptr) {
        return nullptr;
    }
    const name::ModuleNames *declaring = names.find(decl.module);
    if (declaring == nullptr || declaring->decoratedNames.contains(decl.name)) {
        return nullptr;
    }
    Type *signature = const_cast<camel::core::type::FunctionType *>(decl.signature);
    auto *funcType  = camel::core::type::asFunctionType(signature);
    if (funcType == nullptr || !checker_helpers::isConcrete(signature) ||
        !funcType->hasExitType() || !checker_helpers::isConcrete(funcType->exitType()) ||
        funcType->hasRest() || funcType->hasConstas() || funcType->hasWithRest()) {
        return nullptr;
    }
    return signature;
}

} // namespace camel::compile::typecheck
