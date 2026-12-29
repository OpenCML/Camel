// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The name table of a program: the declarations of a module's top level and the one reading of
 * its export list. `ModuleNames::readExports` is the only place the export set is decided; the
 * module's declaration reads the entries it produced and builds their entities.
 */

#include "name_table.h"

#include "gir/builder.h"
#include "gir/builder_support.h"

#include "camel/core/context/context.h"
#include "camel/core/data/primary.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/text.h"
#include "camel/execute/executor.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <functional>

using namespace camel::core;
using namespace camel::core::module;
using namespace camel::core::type;

namespace camel::compile::name {

namespace {

std::vector<const Declaration *> emptyDeclarations;

/// The `from` clause of a body-less declaration: whether it writes one (`wrote`), and the URI
/// that clause names when its argument is a string the name phase can read (`readable`).
struct WrittenFrom {
    bool wrote    = false;
    bool readable = false;
    std::string uri;
};

WrittenFrom writtenFromOf(const gct::Tree &tree, const gct::node_ptr_t &declaration) {
    WrittenFrom from;
    if (const auto *uses = tree.tagUsesOf(declaration); uses != nullptr) {
        for (const gct::TagUse &use : *uses) {
            const Reference ref(use.name);
            if (!(ref.plain() && ref.ident() == "from")) {
                continue;
            }
            from.wrote = true;
            if (!use.args.empty() && use.args.front() != nullptr &&
                use.args.front()->type() == gct::NodeKind::DATA) {
                const camel::core::data::data_ptr_t data = use.args.front()->data();
                if (data != nullptr && data->type() != nullptr &&
                    data->type()->code() == TypeCode::String) {
                    from.uri =
                        static_cast<const camel::core::data::StringData *>(data.get())->data();
                    from.readable = true;
                }
            }
        }
    }
    return from;
}

} // namespace

std::string moduleQualifiedKey(const Module &module, const std::string &name) {
    std::string identity = camel::core::type::moduleIdentityText(&module);
    if (identity.empty()) {
        identity = module.name();
    }
    return identity + ":" + name;
}

void collectTopLevelBoundNames(const gct::node_ptr_t &node, std::vector<std::string> &names) {
    if (node == nullptr) {
        return;
    }
    switch (node->type()) {
    case gct::NodeKind::NREF:
        names.push_back(node->name());
        break;
    case gct::NodeKind::VARI:
    case gct::NodeKind::EXEC:
        for (size_t i = 0; i < node->size(); ++i) {
            if (node->at(i) == nullptr) {
                continue;
            }
            if (node->at(i)->type() == gct::NodeKind::NREF) {
                names.push_back(node->at(i)->name());
            } else if (node->type() == gct::NodeKind::VARI) {
                collectTopLevelBoundNames(node->at(i), names);
            }
        }
        break;
    default:
        break;
    }
}

bool ModuleNames::hasValue(const std::string &name) const { return values.contains(name); }

bool ModuleNames::hasFunctions(const std::string &name) const { return functions.contains(name); }

bool ModuleNames::hasGenerics(const std::string &name) const { return generics.contains(name); }

bool ModuleNames::hasDecorated(const std::string &name) const {
    return decoratedNames.contains(name);
}

bool ModuleNames::declaresAtTopLevel(const std::string &name) const {
    return hasValue(name) || hasFunctions(name) || hasGenerics(name);
}

bool ModuleNames::isExported(const std::string &name) const { return exportIndex.contains(name); }

const ExportEntry *ModuleNames::exportOf(const std::string &name) const {
    const auto it = exportIndex.find(name);
    return it == exportIndex.end() ? nullptr : &exports[it->second];
}

const std::vector<const Declaration *> &
ModuleNames::exportedDeclarations(const std::string &name) const {
    const ExportEntry *entry = exportOf(name);
    if (entry == nullptr) {
        return emptyDeclarations;
    }
    switch (entry->form) {
    case ExportForm::Functions:
    case ExportForm::Generic:
    case ExportForm::Value:
    case ExportForm::Decorated:
        return entry->declarations;
    default:
        return emptyDeclarations;
    }
}

ExportAnswer ModuleNames::exportAnswer(const std::string &name) const {
    if (module == nullptr) {
        return ExportAnswer::NotExported;
    }
    const Reference ref(name);
    const std::optional<entity> native = module->getNativeEntity(ref);
    const ExportEntry *entry           = exportOf(name);
    if (entry != nullptr) {
        switch (entry->form) {
        case ExportForm::Pass:
            if (entry->passExportable) {
                return ExportAnswer::Entity;
            }
            // A pass that does not become a value of its module exports nothing under its name;
            // only a native entity of the module itself (a declaration of a C++ module) remains.
            break;
        case ExportForm::Tag:
            return ExportAnswer::TagOnly;
        case ExportForm::Functions:
        case ExportForm::Generic:
        case ExportForm::Value:
        case ExportForm::Decorated:
            return ExportAnswer::Entity;
        case ExportForm::NativeOnly:
            return native.has_value() && native->isTag() ? ExportAnswer::TagOnly
                                                         : ExportAnswer::Entity;
        case ExportForm::OperatorOverloads:
            // The overload group is exported where the declaration exists; when the module
            // writes no overload of it and has no native group, nothing answers under the name
            // and the declaration reports it.
            if (hasFunctions(name) || hasGenerics(name) || native.has_value()) {
                return native.has_value() && native->isTag() && !hasFunctions(name) &&
                               !hasGenerics(name)
                           ? ExportAnswer::TagOnly
                           : ExportAnswer::Entity;
            }
            break;
        case ExportForm::Type:
        case ExportForm::Resource:
        case ExportForm::Skip:
        case ExportForm::Unresolved:
        case ExportForm::None:
            break;
        }
    }
    if (native.has_value()) {
        return native->isTag() ? ExportAnswer::TagOnly : ExportAnswer::Entity;
    }
    return ExportAnswer::NotExported;
}

void ModuleNames::readExports() {
    exports.clear();
    exportIndex.clear();
    if (module == nullptr || tree == nullptr) {
        return;
    }
    const gct::node_ptr_t root = tree->root();
    if (root == nullptr) {
        return;
    }
    gct::node_ptr_t expt = nullptr;
    for (size_t i = 0; i < root->size(); ++i) {
        if (root->at(i) != nullptr && root->at(i)->type() == gct::NodeKind::EXPT) {
            expt = root->at(i);
            break;
        }
    }
    if (expt == nullptr) {
        return;
    }
    const auto context = module->context();
    const bool prelude =
        context && context->preludeModule() != nullptr && context->preludeModule().get() == module;
    for (size_t i = 0; i < expt->exportCount(); ++i) {
        const Reference ref(expt->exportName(i));
        ExportEntry entry;
        entry.name                = ref.toString();
        entry.origin              = expt->origin();
        const std::string &name   = entry.name;
        const auto functionsHere  = functions.find(name);
        const auto genericsHere   = generics.find(name);
        const bool hasFunctions   = functionsHere != functions.end();
        const bool hasGenerics    = genericsHere != generics.end();
        const bool nativeEntity   = module->getNativeEntity(ref).has_value();
        const bool nativeGroup    = operators.contains(name);
        const bool nativeExpected = nativeEntity || nativeGroup;
        const auto passesHere     = passes.find(name);
        const bool decorated      = hasDecorated(name);
        entry.decorated           = decorated;
        if (passesHere != passes.end()) {
            // A pass: the name becomes a value of the module only through the pass's call.
            entry.form                = ExportForm::Pass;
            entry.passDeclaration     = passesHere->second.back()->node;
            // The pass's call is the operator its declaration names: the URI its `from` clause
            // writes, or the module's own key when it writes none (the executor's loaded rules
            // answer for that URI, as the declaration's operator asks them).
            const WrittenFrom written = writtenFromOf(*tree, entry.passDeclaration);
            const std::string passUri =
                written.readable ? written.uri : moduleQualifiedKey(*module, name);
            const bool callable =
                context && context->execMgr().findWithoutImport(passUri).has_value();
            const bool nameIsThePass = !hasFunctions && !hasGenerics;
            entry.passExportable     = callable && nameIsThePass && !nativeExpected;
        } else if (prelude && nativeGroup && !hasFunctions && !hasGenerics) {
            // The prelude's own operator group joins the built-in one of the same name.
            entry.form = ExportForm::Skip;
        } else if (ref.plain() && camel::core::isOverloadableOperatorGroup(ref.ident())) {
            // The overloads are exported by the pass the name is due in: a decorated name only
            // exports them once its body is built (the declaration's gate, as before).
            entry.form = ExportForm::OperatorOverloads;
        } else if (decorated) {
            // A decorated function is exported once its decorated graph exists.
            entry.form         = ExportForm::Decorated;
            entry.declarations = functionsHere->second;
        } else if (module->declaredTag(name).has_value()) {
            entry.form = ExportForm::Tag;
        } else if (types.contains(name)) {
            entry.form = ExportForm::Type;
        } else if (const auto valuesHere = values.find(name); valuesHere != values.end()) {
            // A name the module's own value statements bind is a value: a body-less declaration
            // (`export let nan: float`) has its native entity as that value, and its declaration
            // is the record of the type it writes.
            entry.form         = ExportForm::Value;
            entry.declarations = valuesHere->second;
        } else if (nativeExpected && !hasFunctions && !hasGenerics) {
            // The module's own native entity (a C++ module's declaration, or a body-less
            // declaration's operator group) is the entity of the name.
            entry.form = ExportForm::NativeOnly;
        } else if (hasFunctions) {
            entry.form         = ExportForm::Functions;
            entry.declarations = functionsHere->second;
        } else if (hasGenerics) {
            entry.form         = ExportForm::Generic;
            entry.declarations = genericsHere->second;
        } else if (module->resource(ref) != nullptr) {
            entry.form = ExportForm::Resource;
        } else {
            entry.form = ExportForm::Unresolved;
        }
        exportIndex.emplace(name, exports.size());
        exports.push_back(std::move(entry));
    }
}

ModuleNames &NameTable::adopt(const Module &module, std::unique_ptr<ModuleNames> names) {
    if (names == nullptr) {
        names         = std::make_unique<ModuleNames>();
        names->module = &module;
    }
    ModuleNames &kept = *names;
    modules_[&module] = std::move(names);
    return kept;
}

ModuleNames *NameTable::find(const Module *module) const {
    if (module == nullptr) {
        return nullptr;
    }
    const auto it = modules_.find(module);
    return it == modules_.end() ? nullptr : it->second.get();
}

void NameTable::release(const Module &module) {
    if (const auto it = modules_.find(&module); it != modules_.end()) {
        modules_.erase(it);
    }
}

const Module *NameTable::preludeOf(const Module &importer) const {
    const auto context = importer.context();
    return context ? context->preludeModule().get() : nullptr;
}

void NameTable::setMissingHook(
    std::function<void(const camel::core::module::Module &, const std::string &)> hook) {
    missingHook_ = std::move(hook);
}

ExportAnswer NameTable::exportAnswer(const Module &module, const std::string &name) const {
    const auto readOnce = [&]() -> ExportAnswer {
        if (const ModuleNames *names = find(&module)) {
            return names->exportAnswer(name);
        }
        // A module with no table is one the program did not read as Camel (the built-in module of
        // the prelude, a C++ module): what it exports is its own entity.
        if (const std::optional<entity> native = module.getNativeEntity(Reference(name))) {
            return native->isTag() ? ExportAnswer::TagOnly : ExportAnswer::Entity;
        }
        return ExportAnswer::NotExported;
    };
    const ExportAnswer answer = readOnce();
    // The name may be one the module's record left to its text: the pending read makes the
    // declaration, and the answer is read again. No answer is taken as final before it is asked.
    if (answer == ExportAnswer::NotExported && missingHook_) {
        missingHook_(module, name);
        return readOnce();
    }
    return answer;
}

ExportAnswer NameTable::headAnswer(const Module &head, const std::string &name) const {
    return exportAnswer(head, name);
}

RowResult NameTable::importedRow(
    const Module &importer, NameRow row, const std::string &name, bool operatorName) const {
    RowResult result;
    if (row == NameRow::Prelude) {
        result.builtin        = true;
        const Module *prelude = preludeOf(importer);
        if (prelude == nullptr || prelude == &importer) {
            return result;
        }
        const ExportAnswer answer = exportAnswer(*prelude, name);
        if (answer == ExportAnswer::Entity) {
            result.status = RowResult::Status::Held;
            if (const ModuleNames *names = find(prelude)) {
                result.declarations = names->exportedDeclarations(name);
            }
        }
        return result;
    }
    if (row != NameRow::ImportedByName && row != NameRow::EveryImport &&
        row != NameRow::AmbientImport) {
        return result;
    }
    const ImportLayer layer =
        row == NameRow::ImportedByName
            ? ImportLayer::Named
            : (row == NameRow::AmbientImport ? ImportLayer::Ambient : ImportLayer::All);
    const auto sources = importer.importedSourcesOf(Reference(name), layer);
    // A row holds the name when a binding's module exports an entity under it. A tag is an
    // entity to the import rows (a name imported by name and read as a value reports that a tag
    // is not a value, `TagNameAsValue`); only the block-head and prelude rows leave a tag out.
    bool anyEntity = false;
    std::vector<const Declaration *> declarations;
    // A named import is recorded both as a binding for its local name and as the one-name
    // namespace of that name, so the same source answers this reference twice. Its declarations
    // are one export set, not two: the same record is kept once.
    const auto addDeclarations = [&declarations](const std::vector<const Declaration *> &remote) {
        for (const Declaration *declaration : remote) {
            if (declaration == nullptr ||
                std::find(declarations.begin(), declarations.end(), declaration) !=
                    declarations.end()) {
                continue;
            }
            declarations.push_back(declaration);
        }
    };
    for (const auto &source : sources) {
        const std::string remoteName = source.second.toString();
        const ExportAnswer answer    = exportAnswer(*source.first, remoteName);
        if (answer == ExportAnswer::Entity) {
            anyEntity = true;
            if (const ModuleNames *names = find(source.first.get())) {
                addDeclarations(names->exportedDeclarations(remoteName));
            }
        } else if (answer == ExportAnswer::TagOnly) {
            anyEntity = true;
        }
    }
    switch (row) {
    case NameRow::ImportedByName:
        result.builtin = std::any_of(sources.begin(), sources.end(), [&](const auto &source) {
            return source.first.get() == preludeOf(importer);
        });
        if (!sources.empty() && anyEntity) {
            result.status       = RowResult::Status::Held;
            result.declarations = std::move(declarations);
        }
        break;
    case NameRow::EveryImport:
        result.builtin = !operatorName;
        if (operatorName || !sources.empty()) {
            result.status =
                anyEntity ? RowResult::Status::Held : RowResult::Status::HeldWithoutExport;
            if (anyEntity) {
                result.declarations = std::move(declarations);
            }
        }
        break;
    case NameRow::AmbientImport:
        result.builtin = true;
        if (!sources.empty()) {
            result.status =
                anyEntity ? RowResult::Status::Held : RowResult::Status::HeldWithoutExport;
            if (anyEntity) {
                result.declarations = std::move(declarations);
            }
        }
        break;
    default:
        break;
    }
    return result;
}

} // namespace camel::compile::name

namespace camel::compile::gir {

const camel::compile::name::ModuleNames *Builder::currentNames() const {
    return module_ != nullptr && program_ != nullptr ? program_->nameTable_.find(module_.get())
                                                     : nullptr;
}

const camel::compile::name::ModuleNames *
Builder::nameTableFor(const camel::core::module::Module &module) const {
    return program_ != nullptr ? program_->nameTable_.find(&module) : nullptr;
}

const camel::compile::name::NameTable &Builder::nameTables() const {
    static const camel::compile::name::NameTable empty;
    return program_ != nullptr ? program_->nameTable_ : empty;
}

void Builder::declareNames(
    const camel::core::module::module_ptr_t &module, const camel::compile::gct::Tree &tree) {
    if (module == nullptr || program_ == nullptr) {
        return;
    }
    if (program_->nameTable_.find(module.get()) != nullptr) {
        return;
    }
    program_->nameTable_.adopt(*module, buildModuleNames(*module, tree));
}

void Builder::rebuildNamesInPlace(
    const camel::core::module::module_ptr_t &module, const camel::compile::gct::Tree &tree) {
    if (module == nullptr || program_ == nullptr) {
        return;
    }
    // The table the module already has is the one every lookup holds: the names the tree now
    // holds are read into it, in place. The unit's table was empty before (its declaration rows
    // were pending), so no declaration address an earlier reading kept is replaced.
    std::unique_ptr<camel::compile::name::ModuleNames> fresh = buildModuleNames(*module, tree);
    if (camel::compile::name::ModuleNames *existing = program_->nameTable_.find(module.get());
        existing != nullptr) {
        *existing = std::move(*fresh);
    } else {
        program_->nameTable_.adopt(*module, std::move(fresh));
    }
}

std::unique_ptr<camel::compile::name::ModuleNames> Builder::buildModuleNames(
    const camel::core::module::Module &module, const camel::compile::gct::Tree &tree) {
    using namespace camel::compile::name;
    auto names                 = std::make_unique<ModuleNames>();
    names->module              = &module;
    names->tree                = &tree;
    const gct::node_ptr_t root = tree.root();
    if (root == nullptr) {
        names->readExports();
        return names;
    }
    // Whether a body-less declaration makes the module's own operator group of the name: the
    // declaration registers an operator rule, which is what `declareNativeOperator` decides
    // before it keeps one, and the group is the module's own. The name phase reads that from the
    // operator the declaration names -- the URI its `from` clause writes, or the module's own key
    // (`name_table.cpp#moduleQualifiedKey`) -- and the operator table, the executor's loaded rules
    // and the module's protocols, the checks the declaration applies; the declaration's shape
    // alone does not say it. The clause's own resolution (`tagFactsOf`) stays in the declaration;
    // a URI given by a constant clause argument is read by the declaration and counted as the
    // declaration's own here.
    const auto sameNameDeclarations = [&](const std::string &name) -> size_t {
        size_t same                                        = 0;
        std::function<void(const gct::node_ptr_t &)> count = [&](const gct::node_ptr_t &node) {
            if (node->type() == gct::NodeKind::DECL && node->nativeDeclaration() &&
                node->name() == name) {
                ++same;
            }
            for (size_t i = 0; i < node->size(); ++i) {
                if (node->at(i) != nullptr) {
                    count(node->at(i));
                }
            }
        };
        count(root);
        return same;
    };
    const auto makesOperatorGroup = [&](const gct::node_ptr_t &declaration) -> bool {
        if (!declaration->nativeDeclaration()) {
            return false;
        }
        const auto context = module.context();
        if (context != nullptr && context->preludeModule() != nullptr &&
            context->preludeModule().get() == &module) {
            // The prelude's body-less declarations are the built-in operators' declarations;
            // their groups join the built-in module's, which answers every one of them.
            return true;
        }
        const WrittenFrom written = writtenFromOf(tree, declaration);
        bool uriKnown             = written.readable;
        std::string uri;
        if (written.readable) {
            uri = written.uri;
        } else if (!written.wrote) {
            uri      = moduleQualifiedKey(module, declaration->name());
            uriKnown = true;
        }
        if (!uriKnown) {
            // A `from` argument this phase cannot read: the declaration is read as one of this
            // module's operators, as it was when the export list was read at the declaration.
            return true;
        }
        // The checks `declareNativeOperator` applies before it keeps a rule. A written `from`
        // names the protocol; a declaration with none is filed under the module's own key, which
        // names this module and no other.
        if (written.wrote) {
            const std::string protocol = uri.substr(0, uri.find(':'));
            if (!protocol.empty() && protocol != module.name()) {
                const auto protocols = module.operatorProtocols();
                if (std::find(protocols.begin(), protocols.end(), protocol) == protocols.end()) {
                    return false;
                }
            }
        }
        if (context == nullptr || !context->execMgr().findWithoutImport(uri).has_value()) {
            return false;
        }
        // An operator's record is made from its declaration for a pass, and a registered operator
        // can still be waiting for one: the group question is whether the operator exists, not
        // whether its record is already installed.
        if (camel::core::OperatorTable::instance().lookup(uri).has_value()) {
            return true;
        }
        return context->execMgr().passKernelOf(uri) != nullptr;
    };
    for (size_t i = 0; i < root->size(); ++i) {
        const gct::node_ptr_t &child = root->at(i);
        if (child == nullptr) {
            continue;
        }
        if (child->type() == gct::NodeKind::DECL) {
            auto declaration       = std::make_unique<Declaration>();
            declaration->name      = child->name();
            declaration->module    = &module;
            declaration->node      = child;
            declaration->ordinal   = static_cast<std::uint32_t>(names->declarations.size());
            declaration->defaults  = tree.parameterDefaultsOf(child);
            declaration->when      = tree.whenOf(child);
            Type *type             = child->at(0) != nullptr ? child->at(0)->dataType() : nullptr;
            declaration->signature = asFunctionType(type);
            Declaration *record    = declaration.get();
            if (child->nativeDeclaration()) {
                const bool pass            = isPassDeclaration(child);
                declaration->pass          = pass;
                declaration->kind          = pass ? NameKind::Function : NameKind::Operator;
                declaration->operatorGroup = makesOperatorGroup(child);
                if (pass) {
                    names->passes[child->name()].push_back(record);
                }
                if (declaration->operatorGroup) {
                    names->operators[child->name()].push_back(record);
                }
            } else if (child->isFunc()) {
                if (type != nullptr && isGenericHere(type, child)) {
                    declaration->kind = NameKind::Generic;
                    names->generics[child->name()].push_back(record);
                } else {
                    declaration->kind = NameKind::Function;
                    names->functions[child->name()].push_back(record);
                }
            } else {
                declaration->kind = NameKind::Type;
                names->types[child->name()].push_back(record);
            }
            names->declarations.push_back(std::move(declaration));
        } else if (child->type() == gct::NodeKind::FUNC) {
            // A function with a body: decorators are the annotations after the type and name.
            // A generic function is a template and is never a decorated declaration.
            if (child->nativeDeclaration()) {
                continue;
            }
            Type *type = child->at(0) != nullptr ? child->at(0)->dataType() : nullptr;
            if (type != nullptr && isGenericHere(type, child)) {
                continue;
            }
            if (!appliedDecoratorsOf(child).empty()) {
                names->decoratedNames.insert(child->name());
            }
        } else if (child->type() == gct::NodeKind::EXPT) {
            // Read once by readExports.
        } else {
            // A top-level value statement: the names it binds are the module's values.
            std::vector<std::string> bound;
            collectTopLevelBoundNames(child, bound);
            for (const std::string &valueName : bound) {
                auto declaration    = std::make_unique<Declaration>();
                declaration->kind   = NameKind::Value;
                declaration->name   = valueName;
                declaration->module = &module;
                declaration->node   = child;
                declaration->ordinal = static_cast<std::uint32_t>(names->declarations.size());
                Declaration *record = declaration.get();
                names->declarations.push_back(std::move(declaration));
                if (!names->values.contains(valueName)) {
                    names->values[valueName].push_back(record);
                }
            }
        }
    }
    // A top-level function is two nodes: the DECL record the name table knows it by, and the FUNC
    // node that defines it (its body). The graph builder registers a declaration's graph under
    // the FUNC node, so the two are paired here -- by written name, declared signature and
    // ordinal, the way a generic template is paired with its declaration -- and the declaration
    // keeps the definition a selected declaration is reached by.
    {
        std::unordered_map<std::string, std::vector<const Declaration *>> declared;
        std::unordered_map<std::string, size_t> defined;
        for (const auto &entry : names->declarations) {
            const Declaration *declaration = entry.get();
            if (declaration == nullptr || declaration->kind != NameKind::Function ||
                declaration->node == nullptr || declaration->node->type() != gct::NodeKind::DECL ||
                declaration->signature == nullptr) {
                continue;
            }
            declared[declaration->name + "\n" + declaration->signature->toString()].push_back(
                declaration);
        }
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != gct::NodeKind::FUNC ||
                child->nativeDeclaration() || child->name().empty()) {
                continue;
            }
            Type *type             = child->at(0) != nullptr ? child->at(0)->dataType() : nullptr;
            FunctionType *funcType = asFunctionType(type);
            if (funcType == nullptr || isGenericHere(type, child)) {
                continue;
            }
            const auto found = declared.find(child->name() + "\n" + funcType->toString());
            if (found == declared.end()) {
                continue;
            }
            const size_t ordinal = defined[found->first]++;
            if (ordinal < found->second.size()) {
                const_cast<Declaration *>(found->second[ordinal])->definition = child;
            }
        }
    }
    // The operator declarations of the unit a record states as facts: their rows are no nodes of
    // the tree, so the name phase reads them as the body-less operator declarations they stand
    // for. The table marks the name as the module's operator group (its export form is read from
    // that, and an exported one is exported with the group the declaration makes); the rule's
    // candidates and signature are the record's facts, which the candidate source reads itself.
    // The declaration states the signature the row writes, the one a declaration read from source
    // states, so a value use of the name (`typeOfOperatorValue`) reads the same type and a pass
    // declaration is not taken for an operator's.
    if (program_ != nullptr) {
        const auto facts = program_->catalogueNativeOperators_.find(&module);
        if (facts != program_->catalogueNativeOperators_.end()) {
            for (const ProgramState::CatalogueOperatorFact &fact : facts->second) {
                auto declaration           = std::make_unique<Declaration>();
                declaration->name          = fact.name;
                declaration->module        = &module;
                declaration->kind          = NameKind::Operator;
                declaration->operatorGroup = true;
                declaration->pass          = fact.pass;
                declaration->signature =
                    ProgramState::decodeCatalogueOperatorSignature(fact.signatureCell);
                declaration->ordinal = static_cast<std::uint32_t>(names->declarations.size());
                Declaration *record = declaration.get();
                names->operators[fact.name].push_back(record);
                names->declarations.push_back(std::move(declaration));
            }
        }
    }
    // The declaration templates: one for every generic function of the module's top level. The
    // generic FUNC node and the generic DECL record are paired by name, declared signature and
    // ordinal; the template is the declaration side's own fact, and the graph builder's template
    // is paired with it by the FUNC node when the module is declared. A generic written inside a
    // body is made by the graph builder where it is declared, not here.
    {
        std::vector<std::pair<std::string, std::string>> seen; // name, declared signature
        for (size_t i = 0; i < root->size(); ++i) {
            const gct::node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != gct::NodeKind::FUNC ||
                child->nativeDeclaration() || child->name().empty()) {
                continue;
            }
            Type *type = child->at(0) != nullptr ? child->at(0)->dataType() : nullptr;
            if (type == nullptr || !isGenericHere(type, child)) {
                continue;
            }
            FunctionType *funcType = asFunctionType(type);
            if (funcType == nullptr) {
                continue;
            }
            const std::string &written  = child->name();
            const bool isOperator       = camel::core::isOverloadableOperatorGroup(written);
            const std::string signature = funcType->toString();
            size_t ordinal              = 0;
            for (const auto &[seenName, seenSignature] : seen) {
                if (seenName == written && seenSignature == signature) {
                    ++ordinal;
                }
            }
            seen.emplace_back(written, signature);
            auto tmpl      = std::make_shared<Template>();
            tmpl->module   = &module;
            tmpl->name     = isOperator ? camel::core::displayNameOf(written) : written;
            tmpl->overload = std::to_string(ordinal);
            tmpl->func     = child;
            tmpl->funcType = funcType;
            tmpl->when     = tree.whenOf(child);
            tmpl->defaults = tree.parameterDefaultsOf(child);
            if (const auto *head = tree.headTypeParamsOf(child); head != nullptr) {
                tmpl->headParams = *head;
            }
            {
                // The namespace path a top-level template is in: the written name's own path
                // (a function of a namespace is written at the top level of the module).
                const Reference reference(written);
                const std::vector<std::string> path =
                    reference.plain() ? std::vector<std::string>{} : reference.paths();
                std::string qualified;
                for (const std::string &part : path) {
                    qualified += part + "::";
                }
                tmpl->qualifiedName = qualified + reference.ident();
            }
            bool paired      = false;
            const auto found = names->generics.find(written);
            if (found != names->generics.end()) {
                size_t sameSignature = 0;
                for (const Declaration *declaration : found->second) {
                    if (declaration == nullptr) {
                        continue;
                    }
                    const FunctionType *declaredSignature = declaration->signature;
                    if (declaredSignature == nullptr && declaration->node != nullptr &&
                        declaration->node->size() > 0 && declaration->node->at(0) != nullptr) {
                        declaredSignature = asFunctionType(declaration->node->at(0)->dataType());
                    }
                    if (declaredSignature == nullptr ||
                        declaredSignature->toString() != signature) {
                        continue;
                    }
                    if (sameSignature == ordinal) {
                        const_cast<Declaration *>(declaration)->templateDecl = tmpl.get();
                        const_cast<Declaration *>(declaration)->definition   = child;
                        paired                                               = true;
                        camel::utils::phase::count("typecheck.templates.decl_paired", 1);
                        break;
                    }
                    ++sameSignature;
                }
            }
            if (!paired) {
                camel::utils::phase::count("typecheck.templates.decl_unpaired", 1);
            }
            camel::utils::phase::count("typecheck.templates.created", 1);
            program_->templateStore_.add(tmpl);
            names->templates.push_back(tmpl);
        }
        // The other side of the pairing: a generic declaration record left without a template.
        for (const auto &[name, declarations] : names->generics) {
            (void)name;
            for (const Declaration *declaration : declarations) {
                if (declaration != nullptr && declaration->templateDecl == nullptr) {
                    camel::utils::phase::count("typecheck.templates.decl_records_unpaired", 1);
                }
            }
        }
    }
    names->readExports();
    return names;
}

bool Builder::functionNameVisible(const std::string &name) const {
    const ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr || graphScope_ == nullptr) {
        return false;
    }
    for (auto scope = graphScope_; scope != nullptr && scope != unit->graphScope;
         scope      = scope->outer()) {
        if (scope->has(name, false)) {
            return true;
        }
    }
    const camel::compile::name::ModuleNames *names = currentNames();
    // A program with no name table for the module reads the scope alone, as it did before the
    // table existed; every module of a program has one once it is declared.
    return names == nullptr || names->hasFunctions(name);
}

bool Builder::decoratedNameVisible(const std::string &name) const {
    const ModuleUnit *unit = currentModuleUnit();
    if (unit != nullptr && decoratedScope_ != nullptr) {
        for (auto scope = decoratedScope_; scope != nullptr && scope != unit->decoratedScope;
             scope      = scope->outer()) {
            if (scope->has(name, false)) {
                return true;
            }
        }
    }
    const camel::compile::name::ModuleNames *names = currentNames();
    return names == nullptr || names->hasDecorated(name);
}

std::optional<generic_ref_t> Builder::genericAt(const std::string &name) const {
    const ModuleUnit *unit = currentModuleUnit();
    bool local             = false;
    if (unit != nullptr && templateScope_ != nullptr) {
        for (auto scope = templateScope_; scope != nullptr && scope != unit->templateScope;
             scope      = scope->outer()) {
            if (scope->has(name, false)) {
                local = true;
                break;
            }
        }
    }
    const camel::compile::name::ModuleNames *names = currentNames();
    if (!local && names != nullptr && !names->hasGenerics(name)) {
        return std::nullopt;
    }
    return templateScope_ != nullptr ? templateScope_->get(name) : std::nullopt;
}

} // namespace camel::compile::gir