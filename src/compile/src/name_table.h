// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The name table of a program: the declarations of each module's top level and the one list of
 * names the module exports, read before any type is checked and before any graph is built.
 *
 * A module's names are decided here, once: what a written name means in a body (its own
 * declaration, a tag, a function, a generic, a decorated function, a value, a native entity, or
 * a row of the import layers) and which names the module's export list publishes. The graph
 * builder reads this table for those decisions; its scopes keep the handles (the graphs, the
 * templates, the nodes), never the answer itself.
 *
 * The export list is decided in ONE place, `ModuleNames::readExports` in `name_table.cpp`: it
 * takes the export names and the module's own declaration facts (a pass, a declaration carrying
 * decorators, a native operator group, a value, a function, a generic, a type, a tag, a
 * resource) and writes the export entries of the table. Declaring the module only builds the
 * entities those entries name; it reads the entries and never classifies a name again.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/compile/template.h"
#include "camel/core/source/ids.h"
#include "name_resolver.h"

namespace camel::core::module {
class Module;
}

namespace camel::core::type {
class FunctionType;
}

namespace camel::compile::name {

/// The form a name takes in its module's export list, read once from the export list and the
/// module's declarations.
enum class ExportForm : unsigned char {
    /// No entry: the name is not in the module's export list.
    None,
    /// A pass declaration: the declaration is read where it is written and the name becomes a
    /// value of the module only through the pass's call, which `passExportable` decides.
    Pass,
    /// A function carrying decorators: its exported form is the decorated function, and it is
    /// exported once that function exists.
    Decorated,
    /// The functions of the name, as one overload set.
    Functions,
    /// The generic functions of the name.
    Generic,
    /// A value of the top level.
    Value,
    /// A tag the module declares.
    Tag,
    /// A type declaration: the module declares the type itself, the export list adds no entity.
    Type,
    /// A body-less declaration's operator group (or a C++ module's own entity): the module's own
    /// entity, exported where the declaration was read.
    NativeOnly,
    /// A resource: the declaration carries its own export flag.
    Resource,
    /// An overloadable operator group written as a function (`export func operator +`).
    OperatorOverloads,
    /// The name's rules join the built-in operator group of the same name; the module exports
    /// nothing of its own under it.
    Skip,
    /// Nothing of the module declares the name: the export list names a name the module has not
    /// written, reported when the module is declared.
    Unresolved,
};

/// What an importing module reads under one name: no entity, a tag only (a name that is not a
/// value), or an entity a value name can stand for.
enum class ExportAnswer : unsigned char {
    NotExported,
    TagOnly,
    Entity,
};

/// One top-level declaration of a module, with what a later step reads off it without a builder:
/// the function signature, the parameter defaults and the `when` condition when it has them.
struct Declaration {
    NameKind kind = NameKind::Unknown;
    std::string name;
    const camel::core::module::Module *module = nullptr;
    camel::compile::gct::node_ptr_t node;
    /// The declaration's ordinal in its module's name table: its position in `declarations`.
    /// The module and this ordinal name a declaration across the trees and copies of one program
    /// build, where a node address does not.
    std::uint32_t ordinal = 0;
    /// The function node that defines the declaration, when the tree has one: the body-bearing
    /// function a DECL record declares. The graph builder's graphs are registered under that
    /// node, so the builder reaches a selected declaration's graph through this field.
    camel::compile::gct::node_ptr_t definition;
    const camel::core::type::FunctionType *signature             = nullptr;
    const camel::compile::gct::Tree::ParameterDefaults *defaults = nullptr;
    const camel::compile::gct::Tree::WhenClause *when            = nullptr;
    /// The declaration is a pass (`isPassDeclaration`).
    bool pass = false;
    /// A body-less declaration that makes the module's operator group of its name.
    bool operatorGroup = false;
    /// The declaration template of a generic function: the declaration side's own fact, made by
    /// the name phase and paired with the declaration by name, signature and ordinal.
    const camel::compile::Template *templateDecl = nullptr;
};

/// One name of the module's export list, as the name phase decided it.
struct ExportEntry {
    std::string name;
    ExportForm form = ExportForm::None;
    /// For a pass: the name becomes a value of the module (the pass's call exists, the name is
    /// the pass's alone, and no native entity already answers under it).
    bool passExportable = false;
    /// The name has a top-level function with decorators: its forms are exported by the second
    /// call of the module's declaration, once the decorated graph exists.
    bool decorated = false;
    /// The declaration the pass name was written as.
    camel::compile::gct::node_ptr_t passDeclaration;
    /// Where the export list writes the name, for a report about it.
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    /// The value declarations the name publishes (a value, the functions of an overload set, the
    /// generic functions, a decorated function and its overloads, an exportable pass). Empty for
    /// a name whose entity is a native one or a tag.
    std::vector<const Declaration *> declarations;
};

/// The name table of one module.
class ModuleNames {
  public:
    const camel::core::module::Module *module = nullptr;
    const camel::compile::gct::Tree *tree     = nullptr;

    std::vector<std::unique_ptr<Declaration>> declarations;
    std::unordered_map<std::string, std::vector<const Declaration *>> values;
    std::unordered_map<std::string, std::vector<const Declaration *>> functions;
    std::unordered_map<std::string, std::vector<const Declaration *>> generics;
    std::unordered_map<std::string, std::vector<const Declaration *>> operators;
    std::unordered_map<std::string, std::vector<const Declaration *>> passes;
    std::unordered_map<std::string, std::vector<const Declaration *>> types;
    /// The module's declaration templates, in declaration order (the program's template store
    /// keeps them alive; the declarations name them through `templateDecl`).
    std::vector<camel::compile::TemplatePtr> templates;
    /// The names of the module's functions that carry decorators.
    std::unordered_set<std::string> decoratedNames;

    std::vector<ExportEntry> exports;
    std::unordered_map<std::string, std::size_t> exportIndex;

    bool hasValue(const std::string &name) const;
    bool hasFunctions(const std::string &name) const;
    bool hasGenerics(const std::string &name) const;
    bool hasDecorated(const std::string &name) const;
    /// Whether the name is declared at the module's top level as a value, a function, a generic
    /// or a decorated function (not a native declaration, a type or a tag).
    bool declaresAtTopLevel(const std::string &name) const;
    /// Whether the export list names this name.
    bool isExported(const std::string &name) const;
    const ExportEntry *exportOf(const std::string &name) const;
    /// What an importer reads under the name: its exported entity (program entity or the
    /// module's own), a tag only, or nothing.
    ExportAnswer exportAnswer(const std::string &name) const;
    /// The value declarations the name publishes; empty for a name with no value entity.
    const std::vector<const Declaration *> &exportedDeclarations(const std::string &name) const;

    /// The one read of the export list. Fills `exports`/`exportIndex` from the module's own
    /// declarations; the name phase calls it once, when the table is built.
    void readExports();
};

/// What one row of the import layers answers for a name.
struct RowResult {
    enum class Status : unsigned char {
        /// The row does not have the name: the lookup goes on to the next row.
        Absent,
        /// The row holds the name and an entity answers under it.
        Held,
        /// The row holds the name but no entity answers under it (the import does not export it).
        HeldWithoutExport,
    };
    Status status = Status::Absent;
    /// The built-in layer answers: what an imported name that is the prelude's own stands for.
    bool builtin = false;
    /// A `using namespace` of one of the module's own namespaces opened the name: the name to
    /// read again from the module's head.
    bool opened = false;
    std::string openedName;
    /// The value declarations the row names. Empty for a held name with no value entity.
    std::vector<const Declaration *> declarations;
};

/// The name tables of one program, built as its modules reach their name phase. The table
/// answers the import rows from the modules' export sets, so a module that imports another one
/// reads that module's table and never its own copy of the names.
class NameTable {
  public:
    /// Takes the table the name phase built for `module`; the module keeps it for the program.
    ModuleNames &
    adopt(const camel::core::module::Module &module, std::unique_ptr<ModuleNames> names);
    ModuleNames *find(const camel::core::module::Module *module) const;
    /// Drops the table the name phase built for `module`: a read that tried the module's
    /// declarations from the facts of its record and the checker did not accept them leaves the
    /// module to the rows or source path, which builds its names again.
    void release(const camel::core::module::Module &module);
    /// What `module` exports under `name`. A module without a table (a C++ module) answers from
    /// its own entities.
    ExportAnswer
    exportAnswer(const camel::core::module::Module &module, const std::string &name) const;
    /// Asks `hook` when a name finds no answer in the module's export set, before the answer is
    /// taken as final: the builder's pending read makes the declaration the record left to the
    /// unit's text and the answer is read again (modules-units.cn.md 6). The lookups stay as they
    /// are; this is the one place a missing answer is asked about.
    void setMissingHook(
        std::function<void(const camel::core::module::Module &, const std::string &)> hook);

    /// One row that needs no per-block using state: `ImportedByName`, `EveryImport`,
    /// `AmbientImport` or `Prelude`. `operatorName` is whether the written name is an operator's
    /// (an operator reads every binding even when no import names it).
    RowResult importedRow(
        const camel::core::module::Module &importer, NameRow row, const std::string &name,
        bool operatorName) const;
    /// One headed block's head: what the head's module exports under the name, as a value.
    ExportAnswer headAnswer(const camel::core::module::Module &head, const std::string &name) const;
    /// The prelude module of the context the importer belongs to; null when it has none.
    const camel::core::module::Module *preludeOf(const camel::core::module::Module &importer) const;

  private:
    std::unordered_map<const camel::core::module::Module *, std::unique_ptr<ModuleNames>> modules_;
    /// Asked when an export set has no answer for a name: the pending read's entry (see
    /// `setMissingHook`).
    std::function<void(const camel::core::module::Module &, const std::string &)> missingHook_;
};

/// The key a module gives one of its own names on the machine side: a name a module gives its
/// declarations and the things they name (a body-less declaration's operator, a pass's call, a
/// module variable's resource) is filed under the module's identity and the name
/// (`src/kernel/core/type/text.cpp#moduleIdentityText`, `@entry/a/lib.cml:edit`), so two modules of
/// one name keep apart; a module with no identity to ask for keeps its name. A written `from` is
/// not this key. The text a person reads stays the module's name (`Module::name`).
std::string moduleQualifiedKey(const camel::core::module::Module &module, const std::string &name);

/// The names a top-level value statement binds: `let x = ...` (NREF), `var x = ...` (VARI of an
/// NREF), `let a, b = ...` and the unpacking forms (an EXEC of NREFs, the first of which may be
/// a temporary the compiler names with a number).
void collectTopLevelBoundNames(
    const camel::compile::gct::node_ptr_t &node, std::vector<std::string> &names);

} // namespace camel::compile::name