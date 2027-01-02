// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resolution of a written name, for both front ends (design principles 14.2, "模块与命名空间";
 * the graph model, section 8). `name_layers.h` is the one list of rows and the one decision of
 * precedence; this file asks it for a type name and a value name, and records what each lookup
 * found for the later steps. The builders keep their own tables and their own answers for a row;
 * what is shared here is the walk, the candidate decision, and the record -- not a second copy of
 * who owns which name.
 *
 * A resolution never changes what the builders already do: the row probes are the same rules,
 * moved here so that the two chains are read against one order and one report. The type chain
 * reads a `TypeName` from the type builder's scopes and imports; the value chain reads a
 * `ValueLookup` from the graph builder's scopes, imports and native entities.
 */

#include "name_resolver.h"

#include "gct/builder.h"
#include "gir/builder.h"
#include "gir/builder_helpers.h"

#include "gct/builder_internal.h"

#include "camel/compile/gir/value_entity.h"
#include "camel/compile/rule_match_table.h"
#include "camel/compile/semantic_recorder.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/module.h"
#include "camel/core/operator.h"
#include "camel/core/ref.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

namespace camel::compile::gct {

using namespace camel::core::error;
using namespace camel::core::module;
using namespace camel::core::type;

Type *Builder::lookupTypeByRows(const Reference &ref, const AST::node_ptr_t &ast) {
    const std::string written = ref.toString();
    // A declaration that failed declares nothing (visitTypeDecl): a use of its name follows from
    // that error, and is not built from the half-built type the declaration left where its own
    // fields were resolved. The scopes are asked after this, because a name is in its own scope
    // while its fields are read (a struct that holds itself through an array needs that).
    if (poisonedTypes_.contains(written)) {
        throw BuildAbortException();
    }
    // The module's own name may qualify its names (design principles 14.2).
    std::string own = written;
    if (const std::string &self = module_->name(); !self.empty() && own.starts_with(self + "::")) {
        own = own.substr(self.size() + 2);
    }
    // What the builders report about a use of a type name: the type it denotes and where that
    // type is declared, when the declaration is in the sources (not for a built-in name or a
    // type variable). The language server reads this instead of resolving type names itself.
    const auto report = [&](Type *type, origin_id_t decl) -> Type * {
        if (resolvingTagParamType_) {
            return type;
        }
        if (auto *recorder = static_cast<camel::compile::SemanticRecorder *>(
                context_ ? context_->semanticRecorder() : nullptr)) {
            recorder->typeReferenced(ast->load()->origin(), ref.ident(), decl, type);
        }
        return type;
    };
    // Where the module a name is imported from declared it.
    const auto importedOrigin = [&](const Reference &name) -> origin_id_t {
        if (const auto source = module_->importedSource(name, ImportLayer::Named)) {
            return source->first->typeDeclarationOrigin(source->second);
        }
        return 0;
    };
    // What one written type name stands for, and whether the language server is told about this
    // use: a name of this module's own declaration is, a name read from a module's exports alone
    // is not, and that difference is the answer's and not the probe's to keep.
    struct TypeName {
        Type *type;
        origin_id_t declaredAt;
        bool reported;
    };
    // The names a written type reads, by the rows of `name_layers.h` and in that table's order: a
    // type name has no local row (parameters and lets are values) and no operator row (a shape is
    // not an operator), so those rows answer "not this row's" and the order is the table's alone.
    const RowAnswer<TypeName> answer = NameResolver::resolve<TypeName>(
        NameRow::Module,
        [&](NameRow row) -> RowAnswer<TypeName> {
            switch (row) {
            case NameRow::Local:
            case NameRow::EveryImport:
                return RowAnswer<TypeName>::absent();
            case NameRow::Module: {
                // This module's own types, from the innermost namespace out. The built-in type
                // names (`int`, `Map`, ...) are at the top of the scopes, where the module's
                // own names begin, and a declaration's head type variables are in these scopes
                // too: they are the declaration's own names, read from the same stack.
                for (size_t depth = namespacePath_.size() + 1; depth-- > 0;) {
                    std::vector<std::string> parts(
                        namespacePath_.begin(),
                        namespacePath_.begin() + depth);
                    const Reference candidate(own);
                    parts.insert(parts.end(), candidate.paths().begin(), candidate.paths().end());
                    parts.push_back(candidate.ident());
                    const Reference lookup(parts);
                    const auto scoped = typeScope_->get(lookup);
                    if (!scoped.has_value()) {
                        continue;
                    }
                    // A use of a name the declaration declares at its head is a binding
                    // occurrence: an argument at that position can give the variable its type
                    // (design principles 7.5). The scope entry is the declaration's own
                    // occurrence, so a name of an enclosing declaration (or a static-for's
                    // dimension) is still a plain use.
                    if (scoped.value()->code() == TypeCode::TypeVar && headTypeVarTypes_) {
                        const auto &name = tt::as_ptr<TypeVarType>(scoped.value())->name();
                        const auto head  = headTypeVarTypes_->find(name);
                        if (head != headTypeVarTypes_->end() && head->second == scoped.value()) {
                            return RowAnswer<TypeName>::has(
                                TypeName{
                                    TypeVarType::create(name, true),
                                    camel::source::kInvalidOriginId,
                                    true});
                        }
                    }
                    // An imported type named `Map` or `Set` comes before the built-in of that
                    // name.
                    if (isCollectionPrototype(scoped.value())) {
                        if (const auto imported = module_->getImportedType(ref);
                            imported.has_value()) {
                            return RowAnswer<TypeName>::has(
                                TypeName{imported.value(), importedOrigin(ref), true});
                        }
                    }
                    return RowAnswer<TypeName>::has(
                        TypeName{scoped.value(), module_->typeDeclarationOrigin(lookup), true});
                }
                // The types the module itself exports without a type declaration in this
                // file: a `.cml` beside a `.cmo` is that C++ module's declaration module, so
                // what the C++ module exports is directly visible here, as if it were written
                // at the top of this file (design principles 9.4, rule 1).
                if (const auto exported = module_->getExportedType(Reference(own));
                    exported.has_value()) {
                    return RowAnswer<TypeName>::has(TypeName{exported.value(), 0, false});
                }
                return RowAnswer<TypeName>::absent();
            }
            case NameRow::BlockHead: {
                // Inside a headed block, the head's module is where a handle type comes from
                // and the only place it comes from (graph-editing design 15.1): the types that
                // module exports are readable by bare name in the body the head stands for,
                // and the same names outside such a body stay unresolved, which is what says
                // the block's head, not the program, is their source.
                for (auto head = blockHeadModules_.rbegin(); head != blockHeadModules_.rend();
                     ++head) {
                    if (const auto exported = (*head)->getExportedType(ref); exported.has_value()) {
                        return RowAnswer<TypeName>::has(TypeName{exported.value(), 0, false});
                    }
                }
                return RowAnswer<TypeName>::absent();
            }
            case NameRow::ImportedByName: {
                // Imported by name, or through a module or namespace prefix.
                if (const auto imported = module_->getImportedType(ref, ImportLayer::Named)) {
                    return RowAnswer<TypeName>::has(
                        TypeName{imported.value(), importedOrigin(ref), true});
                }
                if (const auto source = module_->importedSource(ref, ImportLayer::Named)) {
                    // Imported, and not declared (yet): perhaps the types form a cycle across
                    // modules.
                    rejectTypeCycle(source->first, source->second, ref, ast);
                }
                return RowAnswer<TypeName>::absent();
            }
            case NameRow::UsingNamespace: {
                // The types a `using namespace` in force brings. Two frames that bring
                // different types are one written name with several meanings -- the row's own
                // rule (design principles 14.2) -- and the report is the table's.
                std::vector<std::string> shown;
                std::vector<Type *> types;
                std::vector<origin_id_t> origins;
                for (const auto &frame : usingFrames_) {
                    for (const Reference &using_ : frame) {
                        const std::string prefixed = using_.toString() + "::" + written;
                        Type *type                 = nullptr;
                        origin_id_t origin         = 0;
                        // The full name of the candidate, for the report.
                        std::string name = prefixed;
                        for (size_t depth = namespacePath_.size() + 1;
                             depth-- > 0 && type == nullptr;) {
                            std::string path;
                            for (size_t i = 0; i < depth; ++i) {
                                path += namespacePath_[i] + "::";
                            }
                            const Reference lookup(path + prefixed);
                            if (const auto scoped = typeScope_->get(lookup)) {
                                type   = scoped.value();
                                origin = module_->typeDeclarationOrigin(lookup);
                                name   = module_->qualifiedName(lookup);
                            }
                        }
                        if (type == nullptr) {
                            if (const auto imported = module_->getImportedType(
                                    Reference(prefixed),
                                    ImportLayer::Named)) {
                                type   = imported.value();
                                origin = importedOrigin(Reference(prefixed));
                                if (const auto source = module_->importedSource(
                                        Reference(prefixed),
                                        ImportLayer::Named)) {
                                    name = source->first->qualifiedName(source->second);
                                }
                            }
                        }
                        if (type != nullptr &&
                            std::ranges::none_of(types, [&](Type *have) { return have == type; })) {
                            types.push_back(type);
                            origins.push_back(origin);
                            shown.push_back(name);
                        }
                    }
                }
                if (types.empty()) {
                    return RowAnswer<TypeName>::absent();
                }
                if (types.size() == 1) {
                    return RowAnswer<TypeName>::has(TypeName{types.front(), origins.front(), true});
                }
                return RowAnswer<TypeName>::many(std::move(shown));
            }
            case NameRow::AmbientImport: {
                // What the built-in module and the modules of operators bring along (design
                // principles 14.2).
                if (const auto ambient = module_->getImportedType(ref, ImportLayer::Ambient)) {
                    return RowAnswer<TypeName>::has(TypeName{ambient.value(), 0, true});
                }
                return RowAnswer<TypeName>::absent();
            }
            case NameRow::Prelude: {
                // The prelude is the built-in module's declaration file, so a name of it needs
                // no import; its own names are its own layer where it is written, so this asks
                // only for the modules that read it.
                if (context_ != nullptr && context_->preludeModule() != nullptr &&
                    context_->preludeModule().get() != module_.get()) {
                    if (const auto fromPrelude =
                            context_->preludeModule()->getExportedType(Reference(written))) {
                        return RowAnswer<TypeName>::has(TypeName{fromPrelude.value(), 0, true});
                    }
                }
                return RowAnswer<TypeName>::absent();
            }
            }
            return RowAnswer<TypeName>::absent();
        },
        diags_,
        written,
        [&](auto &diag) { diag.at(ast->load()->tokenRange()); });
    if (answer.found.has_value()) {
        if (!answer.found->reported) {
            return answer.found->type;
        }
        return report(answer.found->type, answer.found->declaredAt);
    }
    if (wholeImportFailed_ || poisonedTypes_.contains(written)) {
        throw BuildAbortException();
    }
    // A plain name that answers no type is an unknown type -- unless the name stands for a value:
    // a dimension name, and the name of a `constas` parameter, denote compile-time numbers the
    // types count with, so where a type is written such a name is a value and no type can be made
    // of it (design principles 7.4, 7.6). A declaration's type variables are declared at its head,
    // never inferred from a parameter type (design principles 7.5).
    if (dimNames_ != nullptr && dimNames_->contains(written)) {
        diags_->of(SemanticDiag::ValueWhereTypeRequired)
            .at(ast->load()->tokenRange())
            .commit(written, "a type is required here");
        throw BuildAbortException();
    }
    diags_->of(SemanticDiag::UnresolvedTypeReference).at(ast->load()->tokenRange()).commit(written);
    throw BuildAbortException();
}

} // namespace camel::compile::gct

namespace camel::compile::gir {

using namespace camel::core::module;

std::optional<Builder::UsingMatch>
Builder::throughUsing(const std::string &written, const GCT::node_ptr_t &at) {
    const ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr || usingFrames_.empty()) {
        return std::nullopt;
    }
    using camel::core::module::detail::EntityAccess;
    std::vector<UsingMatch> matches;
    for (const auto *frame : usingFrames_) {
        if (frame == nullptr) {
            continue;
        }
        for (const Reference &using_ : *frame) {
            const std::string prefixed = using_.toString() + "::" + written;
            UsingMatch match;
            match.shown = prefixed;
            // A namespace of the module itself, relative to where the code is written.
            for (size_t depth = namespacePath_.size() + 1; depth-- > 0;) {
                const std::string candidate = joinedName(namespacePath_, depth, prefixed);
                if (declaredAtTopLevel(*unit, candidate)) {
                    match.ownName = candidate;
                    match.shown   = module_->qualifiedName(Reference(candidate));
                    break;
                }
            }
            if (match.ownName.empty()) {
                // Whether a name import holds an entity under `prefixed` is the name table's
                // reading of the imported module's export set; the entity is fetched here.
                if (program_->nameTable_
                        .importedRow(*module_, NameRow::ImportedByName, prefixed, false)
                        .status != name::RowResult::Status::Held) {
                    continue;
                }
                match.entity = importedEntity(prefixed, ImportLayer::Named);
                if (!match.entity) {
                    continue;
                }
                // Shown by its full name in the module it comes from, whatever the import
                // and the `using` called the module and the namespace (an alias, a name
                // imported by itself).
                if (const auto source = module_->importedSource(prefixed, ImportLayer::Named)) {
                    match.shown = source->first->qualifiedName(source->second);
                }
            }
            const bool known = std::ranges::any_of(matches, [&](const UsingMatch &have) {
                if (!match.ownName.empty()) {
                    return have.ownName == match.ownName;
                }
                if (!have.entity ||
                    EntityAccess::isNode(*have.entity) != EntityAccess::isNode(*match.entity)) {
                    return false;
                }
                if (EntityAccess::isNode(*match.entity)) {
                    return EntityAccess::node(*have.entity) == EntityAccess::node(*match.entity);
                }
                if (EntityAccess::isGraphSet(*match.entity) &&
                    EntityAccess::isGraphSet(*have.entity)) {
                    return *EntityAccess::graphSet(*have.entity) ==
                           *EntityAccess::graphSet(*match.entity);
                }
                return false;
            });
            if (!known) {
                matches.push_back(std::move(match));
            }
        }
    }
    if (matches.empty()) {
        return std::nullopt;
    }
    if (matches.size() == 1) {
        return matches.front();
    }
    // Several: functions of different parameter types from each form one set of overloads;
    // anything else (values, generic functions, operators, the same parameter types twice)
    // cannot be told apart.
    auto merged    = std::make_shared<graph_set_t>();
    bool mergeable = true;
    for (const UsingMatch &match : matches) {
        graph_set_ptr_t graphs;
        if (!match.ownName.empty()) {
            if (auto own = unit->graphScope->get(match.ownName, false);
                own.has_value() && !unit->decoratedScope->has(match.ownName, false)) {
                graphs = std::make_shared<graph_set_t>((*own)->begin(), (*own)->end());
            }
        } else if (EntityAccess::isGraphSet(*match.entity)) {
            // The entity carries the set as the opaque handle the module layer keeps; the copy
            // this merge reads is the compile side's own view of it.
            graphs = asCompileGraphSet(EntityAccess::graphSet(*match.entity));
        }
        if (graphs == nullptr) {
            mergeable = false;
            break;
        }
        for (const auto &graph : *graphs) {
            for (const auto &have : *merged) {
                if (sameParameterTypes(have->funcType(), graph->funcType())) {
                    mergeable = false;
                }
            }
            merged->push_back(graph);
        }
    }
    if (!mergeable) {
        // The candidates by their full names, in the order the frames were read; the words and
        // the report are `name_layers.h`'s, since a name that means several things is decided
        // there and not by the reader that happened to ask.
        std::vector<std::string> shown;
        shown.reserve(matches.size());
        for (const UsingMatch &match : matches) {
            shown.push_back(match.shown);
        }
        reportAmbiguousName(diags_, written, shown, [&](auto &diag) {
            diag.atOrigin(at->origin());
        });
    }
    UsingMatch overloads;
    overloads.shown  = written;
    overloads.entity = EntityAccess::makeGraphSet(eraseCompileGraphSet(merged));
    return overloads;
}

Builder::ValueLookup Builder::resolveValueName(
    const std::string &written, const std::string &preludeName, const GCT::node_ptr_t &at) {
    ValueLookup out;

    if (auto optNode = nodeAt(preludeName); optNode.has_value()) {
        out.form = ValueLookup::Form::Node;
        out.node = optNode.value();
        return out;
    }

    // A name a body-less `from` declaration and a declaration with a body both write is one
    // overload set (design principles 9.4). A name a nested scope declares is that scope's
    // before it is the module's or an import's, so the set is asked only where no scope inside
    // the module has the name.
    const auto declaredInsideAFunction = [&] {
        for (graph_scope_ptr_t scope = graphScope_; scope != nullptr && scope->outer() != nullptr;
             scope                   = scope->outer()) {
            if (scope->get(preludeName, false).has_value()) {
                return true;
            }
        }
        for (template_scope_ptr_t scope = templateScope_;
             scope != nullptr && scope->outer() != nullptr;
             scope = scope->outer()) {
            if (scope->get(preludeName, false).has_value()) {
                return true;
            }
        }
        return false;
    };
    auto mergedOverloads = declaredInsideAFunction() ? std::optional<OperatorOverloads>{}
                                                     : mergedOverloadsNamed(preludeName);
    if (mergedOverloads.has_value()) {
        out.form      = ValueLookup::Form::Overloads;
        out.overloads = std::move(mergedOverloads);
        return out;
    }

    if (auto optTemplate = genericAt(preludeName); optTemplate.has_value()) {
        out.form    = ValueLookup::Form::Generic;
        out.generic = optTemplate.value();
        return out;
    }

    if (auto named = graphsAt(preludeName);
        named.has_value() && !decoratedGraphAt(preludeName).has_value()) {
        // A function with decorators of the top level is what its decorators make of it,
        // which exists once its body is built: built now when it is not.
        for (const auto &candidate : **named) {
            auto known = program_->topLevelFunctions_.find(candidate.get());
            if (known == program_->topLevelFunctions_.end()) {
                continue;
            }
            if (!appliedDecoratorsOf(known->second->gct).empty()) {
                ensureFunctionBuilt(candidate);
            }
        }
    }
    auto optDecorated = decoratedGraphAt(preludeName);
    if (optDecorated.has_value() && overloadsOfDecorated(preludeName, *optDecorated) != nullptr) {
        // A decorated function that shares its name with other functions: the name stands
        // for the set, and a call chooses among them (visitLinkNode).
        optDecorated.reset();
    }
    if (optDecorated.has_value()) {
        out.form      = ValueLookup::Form::Decorated;
        out.decorated = *optDecorated;
        return out;
    }

    auto optGraphs = graphsAt(preludeName);
    if (optGraphs.has_value() && !optGraphs.value()->empty()) {
        out.form   = ValueLookup::Form::Graphs;
        out.graphs = *optGraphs;
        return out;
    }

    if (module_ != nullptr) {
        // A body-less declaration of this module, or a name the C++ module it declares brings
        // (its constants among them), is this module's own too, and is looked up here, before
        // what an import brings under the same name (design principles 14.1; rule 1: the
        // `.cml` and the `.cmo` are one module).
        for (const std::string &candidate : {preludeName, written}) {
            auto native = ownNativeEntity(Reference(candidate));
            if (!native.has_value()) {
                continue;
            }
            if (native->isOperGroup() || native->isValue()) {
                out.form   = ValueLookup::Form::Native;
                out.native = *native;
                return out;
            }
        }
    }

    // The rows below the scopes, in `name_layers.h`'s order: an import by name, a `using
    // namespace`, the read of every binding at once, what the imports bring unasked, and the
    // prelude. Which row answers is the table's order and not this file's.
    const RowAnswer<ValueLookup> answer = NameResolver::resolve<ValueLookup>(
        NameRow::BlockHead,
        [&](NameRow row) -> RowAnswer<ValueLookup> {
            const auto answered = [&](ValueLookup lookup) {
                return RowAnswer<ValueLookup>::has(std::move(lookup));
            };
            const auto fromEntity = [&](std::optional<entity> found) {
                ValueLookup lookup;
                lookup.form   = ValueLookup::Form::Entity;
                lookup.entity = std::move(found);
                return answered(std::move(lookup));
            };
            switch (row) {
            case NameRow::Local:
            case NameRow::Module:
                // The scopes and the module's own names were answered above.
                return RowAnswer<ValueLookup>::absent();
            case NameRow::BlockHead: {
                // The body of a headed block reads the module its head names, as a module's own
                // names are read: from that module's exports alone, and only while the body is
                // being built (design 15.1). The innermost head answers first.
                if (program_->exports_ == nullptr) {
                    return RowAnswer<ValueLookup>::absent();
                }
                for (auto head = blockHeadModules_.rbegin(); head != blockHeadModules_.rend();
                     ++head) {
                    if (*head == nullptr) {
                        continue;
                    }
                    // Which head holds the name as a value is the name table's reading of the
                    // head module's export set; the entity itself is fetched here.
                    if (program_->nameTable_.headAnswer(**head, written) !=
                        name::ExportAnswer::Entity) {
                        continue;
                    }
                    auto found = program_->exports_->exportedEntity(**head, Reference(written));
                    if (found.has_value() && !found->isTag()) {
                        return fromEntity(std::move(found));
                    }
                }
                return RowAnswer<ValueLookup>::absent();
            }
            case NameRow::ImportedByName: {
                // A name brought by name is the name the program means, whatever it is: the
                // reference written here with an import of it in force has that import's entity.
                // Whether the import holds an entity under the name is the name table's reading
                // of the imported module's export set.
                const name::RowResult row = program_->nameTable_.importedRow(
                    *module_,
                    NameRow::ImportedByName,
                    written,
                    false);
                if (row.status == name::RowResult::Status::Held) {
                    if (auto named = importedEntity(written, ImportLayer::Named);
                        named.has_value()) {
                        return fromEntity(std::move(named));
                    }
                }
                return RowAnswer<ValueLookup>::absent();
            }
            case NameRow::UsingNamespace: {
                // A `using namespace` applies to the block it is written in; two that bring
                // things that cannot be told apart are AmbiguousName (name_layers.h).
                auto match = throughUsing(written, at);
                if (!match.has_value()) {
                    return RowAnswer<ValueLookup>::absent();
                }
                if (!match->ownName.empty()) {
                    // A name of this module, opened by a `using namespace` of one of its
                    // namespaces: the answer is the module's own name, read again from its head.
                    ValueLookup lookup;
                    lookup.form       = ValueLookup::Form::Opened;
                    lookup.openedName = match->ownName;
                    return answered(std::move(lookup));
                }
                if (!match->entity.has_value()) {
                    return RowAnswer<ValueLookup>::nothing();
                }
                return fromEntity(match->entity);
            }
            case NameRow::EveryImport: {
                // An operator takes its overloads from every layer, and a name a prefix of an
                // imported module or namespace reaches is read from every binding at once.
                const name::RowResult row = program_->nameTable_.importedRow(
                    *module_,
                    NameRow::EveryImport,
                    written,
                    isOperatorName(written));
                if (row.status == name::RowResult::Status::Absent) {
                    return RowAnswer<ValueLookup>::absent();
                }
                if (row.status == name::RowResult::Status::Held) {
                    if (auto merged = importedEntity(written); merged.has_value()) {
                        return fromEntity(std::move(merged));
                    }
                }
                return RowAnswer<ValueLookup>::nothing();
            }
            case NameRow::AmbientImport: {
                const name::RowResult row = program_->nameTable_.importedRow(
                    *module_,
                    NameRow::AmbientImport,
                    written,
                    false);
                if (row.status == name::RowResult::Status::Absent) {
                    return RowAnswer<ValueLookup>::absent();
                }
                if (row.status == name::RowResult::Status::Held) {
                    if (auto ambient = importedEntity(written, ImportLayer::Ambient);
                        ambient.has_value()) {
                        return fromEntity(std::move(ambient));
                    }
                }
                return RowAnswer<ValueLookup>::nothing();
            }
            case NameRow::Prelude: {
                // The prelude is what the built-in module brings, and what it exports comes along
                // unasked: a name of it needs no import.
                if (auto fromPrelude = preludeEntity(preludeName); fromPrelude.has_value()) {
                    return fromEntity(std::move(fromPrelude));
                }
                return RowAnswer<ValueLookup>::absent();
            }
            }
            return RowAnswer<ValueLookup>::absent();
        },
        diags_,
        written,
        [&](auto &diag) { diag.atOrigin(at->origin()); });

    const bool builtinLayer = [&] {
        switch (answer.row) {
        case NameRow::ImportedByName:
            // Whether the name was imported from the prelude is the name table's reading of the
            // name's import bindings.
            return program_->nameTable_
                .importedRow(*module_, NameRow::ImportedByName, written, false)
                .builtin;
        case NameRow::EveryImport:
            // An operator's overloads come from every layer and `importedEntity` has already
            // merged them; only an ordinary name's answer here is one layer's.
            return !isOperatorName(written);
        case NameRow::AmbientImport:
        case NameRow::Prelude:
            return true;
        default:
            return false;
        }
    }();

    if (!answer.holds) {
        return out;
    }

    out.importedName = true;
    out.builtinLayer = builtinLayer;
    if (answer.found.has_value()) {
        out              = std::move(*answer.found);
        out.importedName = true;
        out.builtinLayer = builtinLayer;
        if (out.form == ValueLookup::Form::Node && out.node != nullptr) {
            out.node = canonicalTopNode(out.node);
        }
        return out;
    }

    // A row that has the name stops the walk there, and an import of a name does not imply that
    // the imported module exported it (reported below).
    out.form = ValueLookup::Form::Entity;
    return out;
}

} // namespace camel::compile::gir

namespace camel::compile {

using camel::compile::RuleMatchShape;

namespace {

const RuleMatchLookup
ruleShapeInModule(const camel::core::module::Module &module, const std::string &name) {
    if (name.empty() || module.context() == nullptr) {
        return {};
    }
    const std::string identity = module.context()->moduleIdentity(module);
    return camel::compile::ruleMatchTableOf(*module.context()).lookup(identity, name);
}

/// The shape of `name` in the module `name` imports: the name's binding decides the module it
/// stands for and the name the rule carries there (a prefix import answers `lib::rule`, a named
/// import the name it binds). No import answering `name` means no rule outside the module.
const RuleMatchLookup
importedRuleShape(const camel::core::module::Module &module, const std::string &name) {
    if (name.empty()) {
        return {};
    }
    const auto source = module.importedSource(Reference(name));
    if (!source.has_value() || source->first == nullptr) {
        return {};
    }
    RuleMatchLookup found = ruleShapeInModule(*source->first, source->second.toString());
    if (found.shape != nullptr || found.ambiguous()) {
        return found;
    }
    return ruleShapeInModule(*source->first, source->second.ident());
}

} // namespace

RuleMatchLookup
ruleShapeInScope(const camel::core::module::Module &module, const std::string &written) {
    if (written.empty()) {
        return {};
    }
    // The module's own rules first, then the rules its imports bind the name to. A name two rules
    // share stops the walk where it is read: the rules it names are the answer, not a fall-through.
    if (RuleMatchLookup shape = ruleShapeInModule(module, written);
        shape.shape != nullptr || shape.ambiguous()) {
        return shape;
    }
    if (RuleMatchLookup shape = importedRuleShape(module, written);
        shape.shape != nullptr || shape.ambiguous()) {
        return shape;
    }
    // A name written with a path no import of the module answers stands for the rule its last part
    // names in the module's scope, as the table answered such a name before the module was asked.
    const size_t split = written.rfind("::");
    if (split == std::string::npos) {
        return {};
    }
    const std::string shortName = written.substr(split + 2);
    if (RuleMatchLookup shape = ruleShapeInModule(module, shortName);
        shape.shape != nullptr || shape.ambiguous()) {
        return shape;
    }
    return importedRuleShape(module, shortName);
}

} // namespace camel::compile