// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The loader of modules written in Camel: the compiler's half of the dependency the kernel
 * inverted (`camel/core/module/source_loader.h`).
 *
 * The kernel owns the module object (`UserDefinedModule`) and the stage machine that loads it;
 * this file owns what reading the source and compiling it means -- the parse tree, the graph
 * construction tree, the graph a program built -- and it lives here, beside the compiler, because
 * the kernel does not read source and does not compile (design principles 10: a pass sees graphs,
 * and what it is handed is a graph).
 *
 * `SourceModuleFrontEnd` is the one object the kernel reaches through its loader slot; it is
 * registered when the library loads, from the bottom of this file. Its state per module is
 * `UserDefinedModuleFrontEnd`, held by the module as an opaque handle.
 *
 * The steps, in order: read the source (`readSource`), build the construction tree
 * (`buildConstructionTree`), declare the module into its program (`declare`), build and link that
 * program (`buildProgram`).
 */

#include <sstream>

#include "camel/compile/windows_parser_guard.h"

#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "core/module/entity_internal.h"
#include "core/module/userdef_internal.h"

#include "camel/compile/gct.h"
#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/compile/gir/encode.h"
#include "camel/compile/template.h"
#include "camel/compile/typecheck/type_checker.h"
#include "camel/core/debug_breakpoint.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/detail/pass_declarations.h"
#include "camel/parse/parse.h"
#include "camel/runtime/install.h"
#include "camel/utils/type.h"
#include "src/compile/src/gct/builder.h"
#include "src/compile/src/gir/builder.h"
#include "src/compile/src/gir/overload_candidates.h"
#include "src/compile/src/typecheck/declaration_candidates.h"

#include "camel/core/error/diagnostics.h"

#include "camel/utils/log.h"
#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

using namespace std;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::error;
using namespace camel::parse;

namespace camel::core::module::detail {

/// What the compiler keeps of one module between the steps of loading it: the reader of its
/// source, the tree it is built from, and the graphs made out of it. Declared opaquely in
/// userdef.h and held by the module as a `std::shared_ptr<void>`, so the kernel names none of
/// these types.
struct UserDefinedModuleFrontEnd {
    /// True when the module was declared from the declarations its cache record carries before
    /// its source was read: no parse tree exists, and the tree below is the one its declarations
    /// were made from.
    bool declaredFromCache = false;
    /// True when the module's construction tree was rebuilt from the declaration rows of its
    /// cache record without parsing its source: the tree below is that tree, and the declaration
    /// that follows it is the loader's own step, as for a module read from source.
    bool catalogueDeclared = false;
    /// The reader of the module's source: its abstract syntax tree, its concrete tree and the
    /// positions of its tokens. Null until the source is read, and for a module that has none.
    camel::parse::parser_ptr_t parser;
    /// The graph construction tree of the module. It is kept for as long as the module: generic
    /// functions are lowered again from it, also by modules that import this one.
    std::unique_ptr<GCT::Tree> tree;
    /// The module's overload candidate source and type checker, kept alive with the tree: the
    /// graph builder asks the checker for a checked copy of a generic body in each instance,
    /// after the module loading step has returned.
    std::shared_ptr<camel::compile::gir::OverloadCandidates> overloadCandidates;
    /// The composite candidate source the checker reads: generic templates from the declaration
    /// side, everything else from `overloadCandidates` (the graph builder's adapter).
    std::shared_ptr<camel::compile::typecheck::DeclarationCandidates> declarationCandidates;
    std::shared_ptr<camel::compile::typecheck::TypeChecker> typeChecker;
};

namespace {

/// The front end of `module`, made by this loader. Null when no loader ever attached one, which
/// is the case of every module built before the loader ran and of a build with none.
UserDefinedModuleFrontEnd *frontEndOf(const UserDefinedModule &module) {
    return static_cast<UserDefinedModuleFrontEnd *>(
        UserDefinedModuleAccess::frontEnd(module).get());
}

/// Number of nodes of an AST, for the phase report.
template <typename NodePtr> uint64_t countNodes(const NodePtr &root) {
    uint64_t count = 0;
    if (root) {
        root->traverse([&](const auto &) { ++count; });
    }
    return count;
}

/// The module as the graph builder takes it: the same object, and the builder's own signature
/// names the kernel's pointer type.
module_ptr_t asModule(UserDefinedModule &module) { return module.shared_from_this(); }

/// The text one record of the type checker reads as: the choices it states for the node, with no
/// address of this build in it, so a build and a read-back of the same declarations compare item
/// by item. `type` is the node's type, `expected` its position's, and the rest the fields the
/// record carries; a field a record does not set says so in a word of its own.
std::string declarationChoiceText(
    const camel::compile::gct::TypedTree::TypedNode &record,
    const std::function<std::string(const camel::core::type::Type *)> &typeText) {
    using namespace camel::compile::gct;
    using TypedNode = camel::compile::gct::TypedTree::TypedNode;
    const auto join = [](const std::vector<std::string> &items, const char *separator) {
        std::string out;
        for (const std::string &item : items) {
            if (!out.empty()) {
                out += separator;
            }
            out += item;
        }
        return out;
    };
    const TypedTree::SelectedDecl &selected = record.selected;
    std::string text;
    // The identity pointers themselves are left out: a declaration a record states as a fact names
    // its declaration where a parsed one names its declaration's node, so those pointers differ
    // between the read paths for one choice, whose kind, signature, URI and resolution are the
    // same. The choice is the kind and the signature, the URI and the rule identity, not where
    // the identity pointer was found.
    text += "type=" + typeText(record.type);
    text += ";expected=" + typeText(record.expected);
    text += ";selected=" + std::to_string(static_cast<int>(selected.kind)) +
            (selected.declaration != nullptr ? "+decl" : "-decl") +
            (selected.resolvedOperator.group != nullptr ? "+group" : "-group") +
            (selected.resolvedOperator.ruleEntity != nullptr ? "+rule" : "-rule") +
            (selected.resolvedOperator.native ? "+native" : "-native") +
            (selected.resolvedOperator.negated ? "+negated" : "-negated") +
            "/sig:" + typeText(selected.signature) + "/uri:" + selected.nativeUri +
            "/op:" + selected.resolvedOperator.uri + ":" +
            std::to_string(selected.resolvedOperator.ruleIndex) + ":" +
            typeText(selected.resolvedOperator.funcType);
    text += ";binding=" + std::to_string(static_cast<int>(record.binding.kind)) +
            (record.binding.declaration != nullptr ? "+decl" : "-decl") +
            (record.binding.writable ? "+w" : "-w") + (record.binding.captured ? "+c" : "-c");
    text += std::string(";pending=") + (record.pending ? "1" : "0");
    if (const std::shared_ptr<const TypedTree::ResolutionRecord> &resolution = record.resolution;
        resolution != nullptr) {
        const TypedTree::ResolutionRecord &one = *resolution;
        std::vector<std::string> ambiguity;
        for (const std::string &item : one.ambiguity) {
            ambiguity.push_back(item);
        }
        std::vector<std::string> unmet;
        for (const auto &[candidate, condition] : one.unmetConditions) {
            unmet.push_back(candidate + "=>" + condition);
        }
        std::vector<std::string> bindings;
        for (const auto &[name, bound] : one.bindings) {
            bindings.push_back(name + "=" + typeText(bound));
        }
        std::vector<std::string> typeBindings;
        for (const camel::core::type::Type *bound : one.typeBindings) {
            typeBindings.push_back(typeText(bound));
        }
        std::vector<std::string> constas;
        for (const auto &[name, value] : one.constas) {
            constas.push_back(name);
        }
        std::vector<std::string> enclosingConstas;
        for (const auto &[name, value] : one.enclosingConstas) {
            enclosingConstas.push_back(name);
        }
        text += ";res=" + std::to_string(static_cast<int>(one.status)) + ":" +
                std::to_string(one.candidateCount) + (one.initialAdapted ? "+i" : "-i") +
                (one.literalRetryAdapted ? "+l" : "-l") + (one.operatorProgram ? "+p" : "-p") +
                "/amb:" + join(ambiguity, "|") + "/unmet:" + join(unmet, "|") +
                "/bind:" + join(bindings, "|") + "/tbind:" + join(typeBindings, "|") +
                "/rounds:" + std::to_string(one.rounds.size()) +
                (one.selectedTemplate != nullptr ? "+seltmpl" : "-seltmpl") +
                "/selsig:" + typeText(one.selectedSourceSignature) +
                "/instance:" + one.instanceKey + ":" + typeText(one.instanceType) +
                "/constas:" + join(constas, "|") + "/enclosing:" + join(enclosingConstas, "|") +
                (one.checkedBody != nullptr ? "+body" : "-body");
    } else {
        text += ";res=-";
    }
    if (record.loop.has_value()) {
        std::vector<std::string> states;
        for (const TypedTree::LoopStateFact &state : record.loop->states) {
            states.push_back(
                typeText(state.type) + (state.declaration != nullptr ? "+d" : "-d") +
                (state.carried ? "+c" : "-c"));
        }
        std::vector<std::string> elements;
        for (const camel::core::type::Type *element : record.loop->elements) {
            elements.push_back(typeText(element));
        }
        text += ";loop=" + join(states, "|") + "/" + join(elements, "|") +
                (record.loop->stream ? "+stream" : "-stream");
    } else {
        text += ";loop=-";
    }
    if (record.each.has_value()) {
        std::vector<std::string> leaves;
        for (const TypedTree::EachLeafFact &leaf : record.each->leaves) {
            leaves.push_back(leaf.name + "=" + typeText(leaf.type));
        }
        std::vector<std::string> projections;
        for (const TypedTree::EachLeafFact &leaf : record.each->projections) {
            projections.push_back(leaf.name + "=" + typeText(leaf.type));
        }
        text += ";each=" + record.each->keyName + ":" + typeText(record.each->keyType) + ":" +
                std::to_string(static_cast<int>(record.each->keyProblem)) + ":" +
                record.each->keyProblemName +
                "/sources:" + std::to_string(record.each->sources.size()) +
                "/leaves:" + join(leaves, "|") + "/proj:" + join(projections, "|");
    } else {
        text += ";each=-";
    }
    if (record.narrowing.has_value()) {
        const auto names = [&](const std::vector<TypedTree::NarrowingFacts::NameType> &arm) {
            std::vector<std::string> out;
            for (const auto &one : arm) {
                out.push_back(one.name + "=" + typeText(one.type));
            }
            return join(out, "|");
        };
        text += ";narrow=" + names(record.narrowing->thenArm) + "/" +
                names(record.narrowing->elseArm) + "/" + names(record.narrowing->after) + "/" +
                names(record.narrowing->afterElse) + "/" + typeText(record.narrowing->reopened);
    } else {
        text += ";narrow=-";
    }
    {
        std::vector<std::string> types;
        for (const auto &[name, type] : record.typeofTypes) {
            types.push_back(name + "=" + typeText(type));
        }
        text += ";typeof=" + join(types, "|") +
                "/rounds:" + std::to_string(record.typeofRoundTypes.size()) +
                "/fallbacks:" + std::to_string(record.typeofFallbacks.size());
    }
    text += ";static=" + (record.staticAccessKey.has_value() ? *record.staticAccessKey : "-") +
            (record.staticAccessKeyRefused ? "+refused" : "-refused") +
            "/fold:" + std::to_string(static_cast<int>(record.staticAccessFoldRefusal)) + ":" +
            record.staticAccessFoldCall + ":" + record.staticAccessFoldReason +
            "/rounds:" + std::to_string(record.staticAccessRoundKeys.size());
    if (record.lambda.has_value()) {
        const TypedTree::LambdaCompletion &lambda = *record.lambda;
        text += ";lambda=" + typeText(lambda.signature) +
                "/packs:" + std::to_string(lambda.packs.size()) +
                (lambda.refused ? "+refused" : "-refused") + ":" + lambda.refusalName + ":" +
                lambda.refusalReason;
    } else {
        text += ";lambda=-";
    }
    return text;
}

/// The checker's records for a module's declarations, one line a record and one line each
/// declaration's head: the module's identity, the declaration's kind, name and shape, the read
/// path that made the declaration tree, the declaration the node belongs to, the path from the
/// declaration's node to the node (`-` on the head line), and the record's or head's text.
/// Written when `CAMEL_TEST_DECLARATION_CHOICES` names a file, appended one run after another, so
/// the declarations of a build and of a read-back compare item by item.
void dumpDeclarationChoices(
    UserDefinedModule &module, const GCT::Tree &tree, const char *readPath) {
    const char *path = std::getenv("CAMEL_TEST_DECLARATION_CHOICES");
    if (path == nullptr || *path == '\0') {
        return;
    }
    const camel::compile::gct::node_ptr_t root = tree.root();
    if (root == nullptr) {
        return;
    }
    const camel::core::context::Context *context = module.context().get();
    const std::string moduleKey =
        context != nullptr ? context->moduleIdentity(module) : module.name();
    const auto typeText = [](const camel::core::type::Type *type) {
        return type != nullptr ? type->toString() : std::string("-");
    };
    std::string lines;
    std::function<void(
        const camel::compile::gct::Node *,
        const std::string &,
        const std::string &,
        const std::string &)>
        walk;
    walk = [&](const camel::compile::gct::Node *node,
               const std::string &declaration,
               const std::string &pathFromRoot,
               const std::string &declarationKey) {
        if (node == nullptr) {
            return;
        }
        const camel::compile::gct::TypedTree::TypedNode *record =
            tree.typed().find(tree.idOf(node));
        if (record != nullptr) {
            lines += declarationKey + "\t" + readPath + "\t" + declaration + "\t" + pathFromRoot +
                     "\t" + declarationChoiceText(*record, typeText) + "\n";
        }
        for (std::size_t i = 0; i < node->size(); ++i) {
            walk(node->at(i), declaration, pathFromRoot + "." + std::to_string(i), declarationKey);
        }
    };
    for (std::size_t i = 0; i < root->size(); ++i) {
        const camel::compile::gct::node_ptr_t child = root->at(i);
        if (child == nullptr || child->type() == camel::compile::gct::NodeKind::EXPT) {
            continue;
        }
        std::string kind;
        std::string shape;
        if (child->type() == camel::compile::gct::NodeKind::DECL) {
            kind  = "decl";
            shape = child->size() > 0 && child->at(0) != nullptr
                        ? typeText(child->at(0)->dataType())
                        : std::string("-");
        } else if (child->type() == camel::compile::gct::NodeKind::FUNC && !child->name().empty()) {
            kind  = "func";
            shape = child->size() > 0 && child->at(0) != nullptr
                        ? typeText(child->at(0)->dataType())
                        : std::string("-");
        } else if (child->type() == camel::compile::gct::NodeKind::NREF) {
            kind = "value";
        } else {
            kind = "stmt";
        }
        const std::string key         = moduleKey + "|" + kind + "|" + child->name() + "|" + shape;
        const std::string declaration = child->name();
        lines += key + "\t" + readPath + "\t" + declaration +
                 "\t-\thead=" + std::to_string(static_cast<int>(child->type())) + ":" + shape +
                 "\n";
        walk(child, declaration, std::string(), key);
    }
    if (!lines.empty()) {
        std::ofstream out(camel::utils::pathFromUtf8(path), std::ios::app | std::ios::binary);
        out << lines;
    }
}

/// The type-checking stage of one module's declaration: the overload candidate source, the
/// composite candidates over it, the checker on `tree` and the check, kept on the front end with
/// the tree. The cold path, the rows read-back path and the facts path call this one place, so a
/// declaration is checked the same way whichever path set it out.
void runDeclarationCheck(
    UserDefinedModule &module, GCT::Tree &tree, UserDefinedModuleFrontEnd &frontEnd,
    const diagnostics_ptr_t &diagnostics) {
    camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
    frontEnd.overloadCandidates =
        std::make_shared<camel::compile::gir::OverloadCandidates>(builder, *asModule(module));
    frontEnd.declarationCandidates =
        std::make_shared<camel::compile::typecheck::DeclarationCandidates>(builder.nameTables());
    frontEnd.declarationCandidates->setRest(frontEnd.overloadCandidates.get());
    frontEnd.typeChecker = std::make_shared<camel::compile::typecheck::TypeChecker>(
        tree,
        diagnostics,
        *asModule(module),
        builder.nameTables(),
        frontEnd.declarationCandidates.get(),
        builder.generics());
    frontEnd.typeChecker->check();
}

/// The start of a program of its own (`UserDefinedModule::compileAsProgram`) and of a host call's
/// resolution (`resolveHostCall`): one fresh builder with the module's prelude and imports
/// declared, then the module itself. The flags on the modules say they are being built as a
/// program of their own for as long as this object lives: they are cleared when it is destroyed,
/// so the same module may be built again for another program.
struct OwnProgramStart {
    explicit OwnProgramStart(UserDefinedModule &m) : module(m) {
        UserDefinedModuleAccess::setBuildingAProgramOfItsOwn(module, true);
        // The context keeps this program's builder for as long as it keeps the context's graph
        // build session. A declaration registers the module's rules in the context's rule table
        // with this builder as their owner (`registerDeclaredRules`), and rule values made and
        // rewritten later resolve them there: a program whose declarations reached that table has
        // to outlive the build that made them, the resolution a host call makes included. The
        // builder owns what the module's graphs refer to.
        module.context()->programBuildSessions().push_back(builder);
    }
    ~OwnProgramStart() {
        UserDefinedModuleAccess::setBuildingAProgramOfItsOwn(module, false);
        for (const auto &mod : imported) {
            UserDefinedModuleAccess::setBuildingAProgramOfItsOwn(*mod, false);
        }
    }
    OwnProgramStart(const OwnProgramStart &)            = delete;
    OwnProgramStart &operator=(const OwnProgramStart &) = delete;

    /// Declares the prelude, the imports and the module into `builder`. Each declaration reports
    /// into `diagsOf` of its module: the module's own diagnostics for a program of its own, and
    /// the caller's one sink for a host call, whose failure belongs to that call and not to the
    /// module. False when a module's tree is not there, an import does not compile, or a
    /// declaration has errors.
    bool declare(const std::function<diagnostics_ptr_t(UserDefinedModule &)> &diagsOf) {
        // A module written in Camel may import a library written in Camel (item 1): the pass
        // module is a program of its own, so its builder needs those imports declared and built
        // too. They are declared here, in import order, and built by buildFrom before this
        // module. Their graphs in this program are separate from the graphs the same module has
        // in the program that loaded it; the builder keeps them, and the export table of the
        // imported module is filled by this declaration, as it is whenever a library is compiled.
        std::unordered_set<const UserDefinedModule *> seen;
        std::function<bool(const std::shared_ptr<UserDefinedModule> &)> collectImports =
            [&](const std::shared_ptr<UserDefinedModule> &mod) -> bool {
            if (mod.get() == &module || !seen.insert(mod.get()).second) {
                return true;
            }
            if (!compileForLoad(mod, CompileStage::GCT)) {
                return false;
            }
            for (const auto &site : mod->importSites()) {
                if (auto other = std::dynamic_pointer_cast<UserDefinedModule>(site.mod)) {
                    if (!collectImports(other)) {
                        return false;
                    }
                }
            }
            imported.push_back(mod);
            return true;
        };
        // The prelude is every program's ambient layer (design principles 14.2, layer 5): a body
        // names what the prelude declares without importing it, and the table this builder owns
        // was empty when it was made. The imports gathered below are the module's own, and the
        // prelude is nobody's import, so it is gathered first, with its own imports (the prelude
        // names what the `types` module declares), and declared before this module's imports --
        // a declaration is known before any body is built (10.1). Without it a library that walks
        // a range finds neither `Range` nor the `for` the prelude declares beside it, and fails
        // with LoopSequenceNotIterable: the program the context compiled declared the prelude into
        // the context's table, and this is another program's.
        if (auto prelude =
                std::dynamic_pointer_cast<UserDefinedModule>(module.context()->preludeModule());
            prelude != nullptr && prelude.get() != &module) {
            if (!collectImports(prelude)) {
                return false;
            }
        }
        for (const auto &site : module.importSites()) {
            if (auto other = std::dynamic_pointer_cast<UserDefinedModule>(site.mod)) {
                if (!collectImports(other)) {
                    return false;
                }
            }
        }
        for (const auto &mod : imported) {
            // The module object may already export names for the program that loaded it. Those
            // names are that program's, and they stay there: this builder has its own export
            // table (Builder::exports), so declaring the module again records this program's
            // graphs (task).
            UserDefinedModuleFrontEnd *importedFrontEnd = frontEndOf(*mod);
            if (importedFrontEnd == nullptr || !importedFrontEnd->tree) {
                return false;
            }
            builder->declareModule(mod, *importedFrontEnd->tree, diagsOf(*mod));
            if (diagsOf(*mod)->hasErrors()) {
                return false;
            }
            // Its graphs belong to this program's builder, not to the program it was loaded as
            // part of: setProgramGraph must not replace the graph it had there.
            UserDefinedModuleAccess::setBuildingAProgramOfItsOwn(*mod, true);
        }
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr || !frontEnd->tree) {
            return false;
        }
        builder->declareModule(asModule(module), *frontEnd->tree, diagsOf(module));
        return !diagsOf(module)->hasErrors();
    }

    UserDefinedModule &module;
    std::shared_ptr<camel::compile::gir::Builder> builder =
        std::make_shared<camel::compile::gir::Builder>(module.context());
    std::vector<std::shared_ptr<UserDefinedModule>> imported;
};

/// The first error of a diagnostics sink as a diagnostic a caller can hold after the sink is
/// gone: its range resolved against the module's token positions, so its file, line, column and
/// rendered text stay readable wherever it is shown.
std::shared_ptr<const Diagnostic>
heldDiagnostic(const UserDefinedModule &module, const Diagnostics &sink) {
    const auto errors = sink.errors();
    if (errors.empty()) {
        return nullptr;
    }
    auto first             = std::make_shared<Diagnostic>(*errors.front());
    const std::string path = diagnosticPath(*first);
    if (const auto *positions = module.tokenPositions()) {
        first->fetchRange(RangeConverter(*positions));
    }
    if (first->modulePath.empty() && !path.empty()) {
        first->modulePath = path;
    }
    return first;
}

} // namespace

/// The loader the kernel reaches: one object, registered at load time. Everything it does is a
/// step of loading a module written in Camel, and the module's own state -- the stage, the
/// diagnostics, the graph -- stays the kernel's.
class SourceModuleFrontEnd final : public SourceModuleLoader {
  public:
    SourceModuleFrontEnd() = default;

    Attached attach(UserDefinedModule &module, const std::shared_ptr<void> &source) override {
        auto frontEnd = std::make_shared<UserDefinedModuleFrontEnd>();
        Attached attached;
        attached.frontEnd = frontEnd;
        if (const auto reader = std::static_pointer_cast<CamelParser>(source)) {
            frontEnd->parser     = reader;
            attached.diagnostics = reader->diagnostics();
            reader->setSourceContext(module.context()->sourceContext());
        } else {
            attached.diagnostics = std::make_shared<Diagnostics>(
                module.name(),
                module.path().empty()
                    ? "<in-memory>"
                    : camel::utils::pathToUtf8(
                          fs::absolute(camel::utils::pathFromUtf8(module.path()))),
                module.context()->sourceContext());
            attached.diagnostics->setConfig(module.context()->diagConfig());
            frontEnd->parser = std::make_shared<CamelParser>(attached.diagnostics);
            frontEnd->parser->setSourceContext(module.context()->sourceContext());
        }
        // The module this parse reads, by the identity the compiler files its rows and rule heads
        // under: the name alone is shared by every module called `lib`, the identity is not.
        attached.diagnostics->setModuleIdentity(module.context()->moduleIdentity(module));
        return attached;
    }

    void beginEntryProgram(const camel::core::module::Module &module) override {
        // The entry module is about to compile: the program's build is under way, and the modules
        // the reading reaches are read with the program's own builder.
        camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
        builder.noteSourceRead(module);
    }

    bool readSource(UserDefinedModule &module) override {
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr) {
            return false;
        }
        const diagnostics_ptr_t &diagnostics = module.diagnostics();
        // The entry program's build is noted when its compile begins (beginEntryProgram); the
        // note is repeated here for a read of the entry's source that comes without that call.
        // The entry's source may already have been parsed by its reader, and a unit it imports
        // is read with the program's own builder: the state is noted for every read, not only for
        // a parse here.
        camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
        builder.noteSourceRead(module);
        if (!frontEnd->parser->ast() && !frontEnd->declaredFromCache &&
            !frontEnd->catalogueDeclared) {
            const auto factsCheck = [&](GCT::Tree &built) {
                // The declarations the record states as facts are checked on a diagnostics of
                // their own: a check that does not accept them is a record that does not answer,
                // and leaves nothing on the module's diagnostics, which the rows or source path
                // that takes the unit next reports into. The diagnostic count and the first
                // diagnostic are logged with the decline's reason.
                auto trial = std::make_shared<camel::core::error::Diagnostics>(
                    module.name(),
                    diagnostics->modulePath(),
                    diagnostics->sourceContext());
                trial->setConfig(diagnostics->getConfig());
                trial->setModuleIdentity(diagnostics->moduleIdentity());
                runDeclarationCheck(module, built, *frontEnd, trial);
                if (trial->hasErrors()) {
                    const std::vector<const camel::core::error::Diagnostic *> errors =
                        trial->errors();
                    const std::string first =
                        errors.empty() ? std::string()
                                       : errors.front()->name + ": " + errors.front()->message;
                    CAMEL_LOG_INFO_S(
                        "Module",
                        "Module '{}' fact declarations were not accepted by the checker: {} "
                        "error(s), first: {}.",
                        module.name(),
                        errors.size(),
                        first);
                    return false;
                }
                dumpDeclarationChoices(module, built, "facts");
                return true;
            };
            const auto typeCheck = [&](GCT::Tree &built) {
                runDeclarationCheck(module, built, *frontEnd, diagnostics);
                dumpDeclarationChoices(module, built, "rows");
                return !diagnostics->hasErrors();
            };
            const auto clearCheck = [&]() {
                frontEnd->typeChecker.reset();
                frontEnd->declarationCandidates.reset();
                frontEnd->overloadCandidates.reset();
            };
            // The cache is asked before the source is parsed: a unit whose record carries its
            // declarations completely is declared from them here, and its source is never read
            // for the declarations (camel/compile/cache/unit_cache.h, units.cn.md 4.3). A record
            // that does not answer leaves the module to the source path below.
            std::unique_ptr<GCT::Tree> tree;
            if (builder.declareUnitBeforeParse(asModule(module), tree, factsCheck, clearCheck) &&
                tree != nullptr) {
                frontEnd->tree              = std::move(tree);
                frontEnd->declaredFromCache = true;
                return !diagnostics->hasErrors();
            }
            // A unit whose record carries its declarations as a catalogue of rows is rebuilt from
            // the text those rows name: the slices are parsed and lowered into the tree the
            // declarations are made from, without reading the source as a whole. A record that
            // does not answer leaves the module to the source path below; one that was taken and
            // then failed leaves its errors on the module.
            std::unique_ptr<GCT::Tree> catalogueTree;
            if (builder.readCatalogueDeclarations(asModule(module), catalogueTree, typeCheck)) {
                if (catalogueTree == nullptr) {
                    return false;
                }
                frontEnd->tree              = std::move(catalogueTree);
                frontEnd->catalogueDeclared = true;
                return !diagnostics->hasErrors();
            }
            // The module cache is asked again by the graph builder, after this parse and the
            // declarations are done and the imports are known (camel/compile/cache/unit_cache.h):
            // a hit then stops the build of the unit's function bodies.
            camel::utils::phase::Scope phaseScope("parse", module.name());
            const auto override = module.context()->sourceOverride(module.path());
            std::istringstream buffer(override.value_or(""));
            std::ifstream ifs;
            if (!override)
                ifs.open(camel::utils::pathFromUtf8(module.path()));
            if (!override && !ifs.good()) {
                throw DiagnosticBuilder::of(SemanticDiag::ModuleNotFound)
                    .commit(module.name(), "module file not found or unreadable: " + module.path());
            }
            if (!frontEnd->parser->parse(
                    override ? static_cast<std::istream &>(buffer)
                             : static_cast<std::istream &>(ifs))) {
                throw DiagnosticBuilder::of(SemanticDiag::ModuleParseFailed).commit(module.path());
            }
        }
        return !diagnostics->hasErrors();
    }

    bool buildConstructionTree(UserDefinedModule &module) override {
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr) {
            return false;
        }
        if (frontEnd->declaredFromCache || frontEnd->catalogueDeclared) {
            // Declared from its record before any source was read, or rebuilt from the record's
            // declaration rows: the tree is the one that was read, and there is nothing to build.
            return true;
        }
        const diagnostics_ptr_t &diagnostics = module.diagnostics();
        auto ast                             = frontEnd->parser->ast();
        {
            camel::utils::phase::Scope phaseScope("gct", module.name());
            auto gctBuilder    = GCT::Builder(module.context(), asModule(module));
            frontEnd->tree     = gctBuilder.build(ast, diagnostics);
            if (frontEnd->tree != nullptr) {
                // The name phase: the module's declarations and its export set are read into the
                // program's name table before the type-checking stage reads names, so the table
                // is complete for the module when that stage runs.
                camel::compile::gir::Builder::of(module.context())
                    .declareNames(asModule(module), *frontEnd->tree);
            }
            // The type-checking stage reads the construction tree before the graph builder
            // declares or builds it, and leaves its records in the tree beside the nodes.
            if (frontEnd->tree != nullptr && !diagnostics->hasErrors()) {
                runDeclarationCheck(module, *frontEnd->tree, *frontEnd, diagnostics);
                dumpDeclarationChoices(module, *frontEnd->tree, "source");
            }
        }
        if (camel::utils::phase::counting()) {
            // Counting walks both trees: a phase of its own, so that the cost of measuring is not
            // read as a cost of compiling.
            camel::utils::phase::Scope phaseScope("(counting)");
            camel::utils::phase::count("modules", 1);
            camel::utils::phase::count("ast.nodes", countNodes(ast));
            camel::utils::phase::count("gct.nodes", frontEnd->tree ? frontEnd->tree->nodeCount() : 0);
        }
        EXEC_WHEN_DEBUG(
            { camel::DebugBreakpoint::Hit("GCT", frontEnd->tree ? frontEnd->tree->root() : nullptr); });
        return frontEnd->tree != nullptr && !diagnostics->hasErrors();
    }

    bool declare(UserDefinedModule &module) override {
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr || !frontEnd->tree) {
            return false;
        }
        if (frontEnd->declaredFromCache) {
            // Already declared from its record in readSource: the declaration is done.
            return !module.diagnostics()->hasErrors();
        }
        // No phase of its own: the kernel opens `declare` around this call where the loading of a
        // module measures it, and `library` where a library declares its imports, so the phase
        // report keeps saying what it said before the compiler became a step behind a loader.
        camel::compile::gir::Builder::of(module.context())
            .declareModule(asModule(module), *frontEnd->tree, module.diagnostics());
        return !module.diagnostics()->hasErrors();
    }

    bool declaredBeforeParse(const UserDefinedModule &module) const override {
        const UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        return frontEnd != nullptr && frontEnd->declaredFromCache;
    }

    bool buildProgram(UserDefinedModule &module) override {
        camel::utils::phase::Scope phaseScope("gir", module.name());
        const bool ok = camel::compile::gir::Builder::of(module.context()).buildProgram();
        if (!ok || module.diagnostics()->hasErrors()) {
            return false;
        }
        return true;
    }

    bool buildLibrary(UserDefinedModule &module) override {
        if (frontEndOf(module) == nullptr) {
            return false;
        }
        // The `library` phase is the kernel's: it opens around the declaration and this build
        // together.
        // The module is built by the graph builder of its program, not one of its own: the
        // modules written in Camel it imports are declared there already, by compileImportedModules
        // when this module's construction tree was built (each of them had to be declared before a
        // body could name what it exports). Building the library on the same builder keeps the
        // graphs those modules export the ones their importer names, and the whole import closure
        // is in one place, so buildLibrary builds the imported bodies too.
        auto &builder = camel::compile::gir::Builder::of(module.context());
        // A library build gets the same per-unit lines and total as a program build when the time
        // report is asked for; without a report there is no `gir` line here, as before.
        std::unique_ptr<camel::utils::phase::Scope> girPhase;
        if (camel::utils::phase::counting()) {
            girPhase = std::make_unique<camel::utils::phase::Scope>("gir", module.name());
        }
        if (!builder.buildLibrary(asModule(module)) || module.diagnostics()->hasErrors()) {
            return false;
        }
        // buildLibrary set the program graph (the kernel's stage is Done now); the builder owns
        // what the graphs of the module refer to and is owned by the context's graph build
        // session, so the module keeps no reference back to it.
        return true;
    }

    UserDefinedModule::ProgramStatus buildProgramOfItsOwn(
        UserDefinedModule &module, const std::string &entryFunction, std::string &problem,
        std::shared_ptr<void> &root, camel::core::type::FunctionType *expected) override {
        using Status = UserDefinedModule::ProgramStatus;
        camel::utils::phase::Scope phaseScope("library", module.name());
        OwnProgramStart start(module);
        if (!start.declare([](UserDefinedModule &mod) { return mod.diagnostics(); })) {
            return Status::Failed;
        }
        auto builder = start.builder;
        // The export table is filled by the declaration: the function the program runs must be one
        // non-generic function of this module, exactly as registerCamelPass demands of a pass.
        const auto entity =
            builder->exports().exportedEntity(module, Reference(entryFunction));
        if (!entity) {
            // A function that is there but not exported is the mistake `module::name` cannot tell
            // from a name that is not there; only the construction tree can.
            problem = module.declaresFunction(entryFunction)
                          ? std::format(
                                "'{}' declares '{}' but does not export it", module.name(),
                                entryFunction)
                          : std::format("'{}' exports no '{}'", module.name(), entryFunction);
            return Status::NoSuchFunction;
        }
        using Access = camel::core::module::detail::EntityAccess;
        if (expected != nullptr) {
            // A pass over the function `expected` is the instance of a generic function (design
            // principles 10.1).
            if (!Access::isGenericTemplate(*entity)) {
                problem = std::format(
                    "'{}::{}' is not a generic function", module.name(), entryFunction);
                return Status::NotAFunction;
            }
        } else if (
            Access::isGenericTemplate(*entity) || !Access::isGraphSet(*entity) ||
            !Access::graphSet(*entity) || Access::graphSet(*entity)->size() != 1) {
            const bool oneResourceTemplate = [&] {
                if (!Access::isGenericTemplate(*entity)) {
                    return false;
                }
                const std::vector<camel::compile::TemplatePtr> templates =
                    camel::compile::templatesOfEntity(*entity);
                return templates.size() == 1 && templates.front() != nullptr &&
                       camel::compile::isResourceGenericTemplate(*templates.front());
            }();
            if (!oneResourceTemplate) {
                problem = std::format(
                    "'{}::{}' is not one non-generic function",
                    module.name(),
                    entryFunction);
                return Status::NotAFunction;
            }
        }
        // The graph build of a program of its own gets the same per-unit lines and total as a
        // program build when the time report is asked for; without a report it has none.
        std::unique_ptr<camel::utils::phase::Scope> girPhase;
        if (camel::utils::phase::counting()) {
            girPhase = std::make_unique<camel::utils::phase::Scope>("gir", module.name());
        }
        if (!builder->buildLibraryEntry(asModule(module), entryFunction, expected) ||
            module.diagnostics()->hasErrors()) {
            if (!builder->libraryEntryProblem().empty()) {
                problem = builder->libraryEntryProblem();
            }
            return Status::Failed;
        }
        auto built = builder->rootGraph();
        if (built == nullptr) {
            return Status::Failed;
        }
        root = built;
        // The context keeps the builder of this program of its own for as long as it keeps the
        // context's graph build session (OwnProgramStart): the builder owns what the module's
        // graphs refer to.
        // The module is not marked built: this program's exports are this program's, and another
        // program that loads the module (the one being transformed, another pass) declares it into
        // its own export table (task). The front end (parse, GCT) is done, which is what the
        // module object shares with every program.
        return Status::Built;
    }

    UserDefinedModule::ProgramStatus resolveHostCall(
        UserDefinedModule &module, const std::string &entryFunction,
        const std::vector<camel::core::type::Type *> &argumentTypes, std::string &problem,
        camel::core::type::FunctionType **instanceType, std::string *instanceKey,
        std::shared_ptr<const Diagnostic> *diagnostic) override {
        using Status = UserDefinedModule::ProgramStatus;
        // The resolution's own diagnostics belong to the host call that asked, not to the module:
        // a type variable the argument types do not fix, or a `when` no candidate's condition
        // meets, is the call's error, and the module stays usable for the calls that do fit. The
        // sink carries the module's name and source context, so the diagnostic renders and points
        // into the module's file exactly as the compile-time one does.
        const diagnostics_ptr_t sink = std::make_shared<Diagnostics>(
            module.name(),
            module.diagnostics() != nullptr ? module.diagnostics()->modulePath() : std::string(),
            module.diagnostics() != nullptr ? module.diagnostics()->sourceContext() : nullptr);
        const auto keepDiagnostic = [&]() {
            if (diagnostic != nullptr) {
                *diagnostic = heldDiagnostic(module, *sink);
            }
        };
        OwnProgramStart start(module);
        if (!start.declare([&](UserDefinedModule &) { return sink; })) {
            const auto errors = sink->errors();
            problem = errors.empty() ? std::string("the module does not compile")
                                     : errors.front()->name + ": " + errors.front()->message;
            keepDiagnostic();
            return Status::Failed;
        }
        using Access = camel::core::module::detail::EntityAccess;
        const auto entity =
            start.builder->exports().exportedEntity(module, Reference(entryFunction));
        if (!entity) {
            problem = module.declaresFunction(entryFunction)
                          ? std::format(
                                "'{}' declares '{}' but does not export it",
                                module.name(),
                                entryFunction)
                          : std::format("'{}' exports no '{}'", module.name(), entryFunction);
            return Status::NoSuchFunction;
        }
        if (!Access::isGenericTemplate(*entity)) {
            return Status::NotAFunction;
        }
        // A resource-generic export -- one whose every template declares no type parameter (an
        // exported callback such as `callback_sum(f: (x: int) => int, x: int) => int`) -- is the
        // ordinary function the host calls through libraryFunction, not an instance the argument
        // types pick.
        bool declaresTypeParameters = false;
        for (const auto &tmpl : camel::compile::templatesOfEntity(*entity)) {
            if (tmpl != nullptr && !camel::compile::isResourceGenericTemplate(*tmpl)) {
                declaresTypeParameters = true;
                break;
            }
        }
        if (!declaresTypeParameters) {
            return Status::NotAFunction;
        }
        camel::compile::gir::Builder::HostCallResolution resolution;
        try {
            start.builder->inModule(asModule(module), [&](camel::compile::gir::Builder &builder) {
                resolution = builder.resolveHostEntry(entryFunction, argumentTypes);
            });
        } catch (const BuildAbortException &) {
            // The builder has reported the diagnostic the compile-time call would report; it is
            // in the sink and leaves as the call's cause.
            keepDiagnostic();
            problem = "no candidate takes the argument types";
            return Status::Failed;
        }
        if (!resolution.resolved) {
            keepDiagnostic();
            return Status::Failed;
        }
        if (instanceType != nullptr) {
            *instanceType = resolution.instanceType;
        }
        if (instanceKey != nullptr) {
            *instanceKey = std::move(resolution.instanceKey);
        }
        return Status::Built;
    }

    std::vector<UserDefinedModule::ExportedFunction>
    exportedFunctions(const UserDefinedModule &module) const override {
        std::vector<UserDefinedModule::ExportedFunction> functions;
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr || !frontEnd->tree) {
            return functions;
        }
        const auto root = frontEnd->tree->root();
        if (root == nullptr) {
            return functions;
        }
        // The export list says what the module offers; the declarations say which of those names
        // are functions and with which type. Both are read from the construction tree: no graph is
        // built, so a module that is parsed answers this even when it does not compile.
        std::unordered_set<std::string> exported;
        for (size_t i = 0; i < root->size(); ++i) {
            const auto &child = root->at(i);
            if (child->type() != GCT::NodeKind::EXPT) {
                continue;
            }
            for (size_t name = 0; name < child->exportCount(); ++name) {
                exported.insert(child->exportName(name));
            }
        }
        for (size_t i = 0; i < root->size(); ++i) {
            const auto &child = root->at(i);
            if (child->type() != GCT::NodeKind::DECL || !child->isFunc() ||
                !exported.contains(child->name()) || child->at(0) == nullptr) {
                continue;
            }
            functions.push_back(UserDefinedModule::ExportedFunction{
                child->name(),
                tt::as_ptr<camel::core::type::FunctionType>(child->at(0)->dataType())});
        }
        return functions;
    }

    bool declaresFunction(
        const UserDefinedModule &module, const std::string &name) const override {
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr || !frontEnd->tree) {
            return false;
        }
        const auto root = frontEnd->tree->root();
        if (root == nullptr) {
            return false;
        }
        for (size_t i = 0; i < root->size(); ++i) {
            const auto &child = root->at(i);
            if (child->type() == GCT::NodeKind::DECL && child->isFunc() &&
                child->name() == name) {
                return true;
            }
        }
        return false;
    }

    const camel::core::error::TokenPositions *
    tokenPositions(const UserDefinedModule &module) const override {
        UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        if (frontEnd == nullptr || !frontEnd->parser) {
            return nullptr;
        }
        return &frontEnd->parser->tokenPositions();
    }

    void encodeProgram(
        const std::shared_ptr<void> &graph, UserDefinedModule &module,
        camel::runtime::Program &program, bool freshIds) override {
        const auto root =
            std::static_pointer_cast<camel::compile::gir::DraftGraphBuilder>(graph);
        if (!freshIds) {
            // The entry program is what its build linked. A module declared into this program's
            // builder after that build -- a pass library the pipeline loaded and the definition
            // library of an operator its tool needed -- made its graphs on this root graph, and
            // they are another program's: the entry program holds what `buildProgram` left
            // (Builder::pruneToTheProgram), not what was laid on top of it afterwards.
            if (auto session = module.context()->graphBuildSession()) {
                std::static_pointer_cast<camel::compile::gir::Builder>(session)
                    ->pruneToTheProgram();
            }
        }
        std::unordered_map<camel::runtime::GraphId, std::string> directCalleeKeys;
        std::vector<camel::compile::gir::graph_ptr_t> unitGraphs;
        if (freshIds) {
            // A program of its own: a definition's function or a pass library's entry. The
            // bodies of the hit units `root` reaches are loaded into this program before the
            // encode -- the one call a program of its own takes (`encodeOwnProgramRoots`), the
            // same one a rule instance's sides go through -- so a declaration graph the cache
            // hit left without a body is never encoded from its empty draft. The builder that
            // declared the graph is the one whose units the cache hits are in.
            camel::compile::gir::Builder *const owner =
                camel::compile::gir::Builder::owningBuilderOf(module.context(), root.get());
            if (owner == nullptr) {
                camel::compile::gir::encodeToRuntimeProgram(
                    root,
                    program,
                    &module.context()->graphIds());
                return;
            }
            std::vector<camel::runtime::GCGraph *> encoded;
            std::unique_ptr<camel::compile::gir::DeferredFunctionValues> deferred;
            std::vector<camel::runtime::GraphBlockDeferredFunctionValue> loaderDeferred;
            std::string why;
            std::string failedUnit;
            if (!owner->encodeOwnProgramRoots(
                    program,
                    {root},
                    encoded,
                    why,
                    &failedUnit,
                    &deferred,
                    &loaderDeferred)) {
                // The hit's body passed every check made before this program existed; loading it
                // into a program of its own failed on what only that program knows. The report
                // names the unit and the link's reason, and nothing is encoded from a placeholder.
                camel::compile::gir::reportCacheBodyLoadFailure(
                    camel::compile::gir::CacheBodyLoadFailure(failedUnit, why),
                    *module.diagnostics());
            }
            // A library's program of its own is made with the tables of the library's manifest:
            // the graphs this encode took in belong to the library's modules, and its root to
            // the library's entry. The tables are attached here, where the program is made, so
            // no later reader has to ask where the graphs came from.
            if (owner->buildsLibraryProgram()) {
                owner->buildEnvTables(program);
            }
            // The static function values were left without their tables until the program had
            // them; they are made now, each with the table of the graph that holds its graph.
            if (deferred != nullptr) {
                camel::compile::gir::materializeDeferredFunctionValues(program, *deferred);
            }
            // The function values of the bodies loaded into this program (a cache hit's graph
            // that carries one) wait for the same tables; they are made now too.
            if (!loaderDeferred.empty()) {
                const std::string detail =
                    camel::runtime::fillGraphBlockFunctionValues(program, loaderDeferred);
                if (!detail.empty()) {
                    camel::compile::gir::reportCacheBodyLoadFailure(
                        camel::compile::gir::CacheBodyLoadFailure(
                            failedUnit,
                            "the function values of the loaded bodies cannot be made: " + detail),
                        *module.diagnostics());
                }
            }
            return;
        }
        auto &builder = camel::compile::gir::Builder::of(module.context());
        // The bodies this program loads from the cache name their callees and function values by
        // environment-table key: the key names a function the writer built from source, so build
        // the named functions here too before the keys are read. A name of a graph the program
        // does not otherwise reach is still a graph this program holds, so it joins the roots the
        // encode lays out.
        const std::vector<camel::compile::gir::graph_ptr_t> namedFunctionTargets =
            builder.buildNamedFunctionTargets();
        // A capturing function graph of a cacheable unit is given the one shape a cache body
        // carries (its captures as With parameters) before the encode below makes the runtime
        // graphs the writer records.
        builder.canonicalizeCacheableGraphs();
        directCalleeKeys = builder.environmentKeysByGraph();
        // The units compiled from source are encoded whole: a function nothing calls is still
        // part of its unit's output and a name its table holds, and a cache body read back names
        // its callees by that name whether or not a source body reaches them.
        unitGraphs = builder.unitGraphsToEncode();
        for (const camel::compile::gir::graph_ptr_t &target : namedFunctionTargets) {
            if (target != nullptr &&
                std::find(unitGraphs.begin(), unitGraphs.end(), target) == unitGraphs.end()) {
                unitGraphs.push_back(target);
            }
        }
        // The entry program's own encode: the declaration graphs its cache hits left without a
        // body are encoded empty here and their bodies are loaded into the program afterwards, at
        // the declarations' numbers (`loadCachedUnitBodies`). The static areas' function values
        // are left for after the tables exist: their tables are the tables of the graphs that
        // hold their graphs, and the tables are built from the graphs the program holds, a cache
        // hit's loaded bodies included.
        auto deferred = camel::compile::gir::encodeToRuntimeProgramDeferringFunctionValues(
            root,
            program,
            &directCalleeKeys,
            unitGraphs);
        // The program's graphs now exist: a unit whose body was taken from the cache is loaded at
        // the graph numbers its declarations already have, and the units built from source are
        // offered to the writer. A program of its own (fresh numbers) is neither.
        std::vector<camel::runtime::GraphBlockDeferredFunctionValue> loaderDeferred;
        try {
            builder.loadCachedUnitBodies(program, &loaderDeferred);
        } catch (const camel::compile::gir::CacheBodyLoadFailure &failure) {
            // The body passed every check made before the program existed; binding it can still
            // fail on what only the bound program knows. The unit's diagnostic names the link's
            // reason, and the program is not handed to the run.
            camel::compile::gir::reportCacheBodyLoadFailure(failure, *module.diagnostics());
        }
        // The tables name the graphs the program holds, including the bodies just loaded from the
        // cache; build them after that load and before the writer offers the units. The deferred
        // function values then take their tables before anything reads the program.
        builder.buildEnvTables(program);
        camel::compile::gir::materializeDeferredFunctionValues(program, *deferred);
        // A function value a loaded body carries was left without its table too: it is made now,
        // each with the table of the graph its block names.
        if (!loaderDeferred.empty()) {
            const std::string detail =
                camel::runtime::fillGraphBlockFunctionValues(program, loaderDeferred);
            if (!detail.empty()) {
                camel::compile::gir::reportCacheBodyLoadFailure(
                    camel::compile::gir::CacheBodyLoadFailure(
                        {},
                        "the function values of the loaded bodies cannot be made: " + detail),
                    *module.diagnostics());
            }
        }
        builder.writeUnitsToCache(program);
    }

    std::shared_ptr<void> definitionGraph(
        const module_ptr_t &module, const Reference &name, size_t params) override {
        using Access = camel::core::module::detail::EntityAccess;
        const auto entity =
            module->context()->programExports().exportedEntity(*module, name);
        if (!entity) {
            return nullptr;
        }
        const auto graphs = Access::graphSet(*entity);
        if (!graphs) {
            return nullptr;
        }
        // The signature (design 9.2) says which overload the definition is: its operands are the
        // function's ordinary parameters, and a definition has no `with` parameter.
        for (const auto &candidate : *graphs) {
            const auto graph =
                std::static_pointer_cast<camel::compile::gir::DraftGraphBuilder>(candidate);
            const auto *type = graph ? graph->funcType() : nullptr;
            if (type != nullptr && type->normTypesCount() == params && type->withTypesCount() == 0) {
                return graph;
            }
        }
        return nullptr;
    }
};

/// The loader this block contributes: every module written in Camel is loaded through this object,
/// and no kernel file names it.
SourceModuleFrontEnd theSourceModuleLoader;

const void *UserDefinedModuleAccess::constructionTree(const UserDefinedModule &module) {
    UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
    return frontEnd == nullptr ? nullptr : frontEnd->tree.get();
}

} // namespace camel::core::module::detail

// The compiler's name in the kernel's compiler slot. Handing it over installs nothing: the kernel
// keeps the pointer and calls it the first time something needs a module written in Camel compiled,
// so a host that links this block and never compiles never pays for it. The entry below is what the
// slot calls; it registers nothing itself, because the service it publishes is what answers whether
// a compiler is installed, and a host that installs the compiler directly leaves the slot as it
// found it. In shape (c) the full-host library does not exist: the start-up object in
// src/stdlib/std/boot.cpp owns this entry and loads the compiler beside the kernel on first need.
#if !defined(CAMEL_COMPONENT_SHARED) || !CAMEL_COMPONENT_SHARED
extern "C" void camel_install_compiler_provider() {
    camel::core::module::setCompilerProvider(&camel_install_compiler);
}
#endif

// The compiler's installation entry: loading the library registers nothing by itself, and the two
// things the kernel needs from this block are published when a host asks for them, once. A host
// that never asks has no compiler, and every module written in Camel reports that.
//
// One publication, not two registrations: `publishCompilerService` publishes the reader and the
// loader together, and the service is what the kernel reads as "the compiler is here".
extern "C" void camel_install_compiler() {
    static std::once_flag once;
    std::call_once(once, [] {
        // The kernel's three entries first (design 3.6): a pass read from source is declared
        // against the analysis kinds and its body calls the built-in operators, so a host that
        // installs the compiler without the standard library still finds the kinds the declaration
        // names and the operators the program names. The built-in entry is the kernel's own: it
        // walks the built-in module factories and the operators' records under src/kernel/builtin,
        // so naming all three entries installs what `camel::boot()` installs, and the compiler
        // works in a host that never installs the standard library.
        camel_install_kernel();
        camel_install_builtin();
        camel_install_kernel_analysis();
        camel::core::module::CompilerService service;
        service.loader = &camel::core::module::detail::theSourceModuleLoader;
        service.reader = &camel::execute::detail::thePassSourceReader();
        camel::core::module::publishCompilerService(service);
        // Nothing registers the slot here. This entry is reached two ways -- called by the kernel's
        // slot, which is the ordinary one, or called directly by a host -- and registering from
        // inside it writes the slot that called it: the kernel's install holds the lock across the
        // call, so a registration here waits on itself. The published service is what says the
        // compiler is installed, and the kernel reads that before it wants a provider at all.
    });
}

// ---- What the tools read of a module's front end ------------------------------------------

namespace camel::compile {

std::shared_ptr<camel::parse::CamelParser>
parserOf(const camel::core::module::UserDefinedModule &module) {
    const auto frontEnd = camel::core::module::detail::UserDefinedModuleAccess::frontEnd(module);
    const auto state =
        static_cast<camel::core::module::detail::UserDefinedModuleFrontEnd *>(frontEnd.get());
    return state == nullptr
               ? nullptr
               : std::static_pointer_cast<camel::parse::CamelParser>(state->parser);
}

const camel::compile::gct::Tree *
treeOf(const camel::core::module::UserDefinedModule &module) {
    return static_cast<const camel::compile::gct::Tree *>(
        camel::core::module::detail::UserDefinedModuleAccess::constructionTree(module));
}

} // namespace camel::compile
