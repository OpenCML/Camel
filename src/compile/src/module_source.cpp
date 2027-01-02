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
 * program (`buildClosure`).
 */

#include <sstream>

#include "camel/compile/rule_match_table.h"
#include "camel/compile/windows_parser_guard.h"

#include "camel/core/context/context.h"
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
#include "src/compile/src/declaration_check.h"
#include "src/compile/src/gct/builder.h"
#include "src/compile/src/gir/builder.h"
#include "src/compile/src/gir/overload_candidates.h"
#include "src/compile/src/typecheck/declaration_candidates.h"

#include "camel/core/error/diagnostics.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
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
    /// Checks of modules that import this one and were built while this one was still being
    /// compiled (an import cycle): their names are not all in the table until this module's own
    /// names are declared, so their checks wait and run here, before this module's check.
    std::vector<std::function<void()>> pendingChecks;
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

/// The type-checking stage of one declaration: the overload candidate source, the composite
/// candidates over it, the checker on `tree` and the check, all made here and returned as one
/// set. The cold path, the rows read-back path, the facts path and the source body an evaluation
/// asks for all call this one place, so a declaration is checked the same way whichever path set
/// it out; the caller decides where the set lives. A set whose tree is the module's own leaves
/// `tree` empty: the module front end keeps that tree as long as it keeps the check.
std::shared_ptr<camel::compile::detail::DeclarationCheck> runDeclarationCheck(
    UserDefinedModule &module, GCT::Tree &tree, const diagnostics_ptr_t &diagnostics) {
    auto check = std::make_shared<camel::compile::detail::DeclarationCheck>();
    camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
    check->overloadCandidates =
        std::make_shared<camel::compile::gir::OverloadCandidates>(builder, *asModule(module));
    check->declarationCandidates =
        std::make_shared<camel::compile::typecheck::DeclarationCandidates>(builder.nameTables());
    check->declarationCandidates->setRest(check->overloadCandidates.get());
    check->typeChecker = std::make_shared<camel::compile::typecheck::TypeChecker>(
        tree,
        diagnostics,
        *asModule(module),
        builder.nameTables(),
        check->declarationCandidates.get(),
        builder.generics());
    check->typeChecker->check();
    return check;
}

/// Puts the check a declaration check made on the module's own tree on the front end, where the
/// unit's later checks and its type-checker records find it. The set is released here: the
/// front end now owns its three members as it owned the last check's, and the tree they name is
/// the front end's own.
void adoptDeclarationCheck(
    UserDefinedModuleFrontEnd &frontEnd,
    std::shared_ptr<camel::compile::detail::DeclarationCheck> check) {
    frontEnd.typeChecker.reset();
    frontEnd.declarationCandidates.reset();
    frontEnd.overloadCandidates.reset();
    if (check == nullptr) {
        return;
    }
    frontEnd.overloadCandidates    = std::move(check->overloadCandidates);
    frontEnd.declarationCandidates = std::move(check->declarationCandidates);
    frontEnd.typeChecker           = std::move(check->typeChecker);
}

/// Declares into `builder` the closure of the module `module`: the prelude, the modules it
/// imports (the imports of each first, in import order) and `module` itself, reading every
/// construction tree that is not there yet. Each declaration reports into its own module's
/// diagnostics. A module the builder already holds is left as it is: its declarations and its
/// exports are that builder's already, and declaring it a second time would declare its names
/// twice. `imported` receives the modules of the closure the builder did not hold before, in the
/// order they were declared; null when the caller needs none. False when a module's tree is not
/// there, an import does not compile, or a declaration has errors.
bool declareClosure(
    camel::compile::gir::Builder &builder, UserDefinedModule &module,
    std::vector<std::shared_ptr<UserDefinedModule>> *imported = nullptr) {
    // A module written in Camel may import a library written in Camel (item 1): the program's
    // builder needs those imports declared too. They are gathered here, in import order, and
    // declared below. Their graphs in this program are separate from the graphs the same module
    // has in the program that loaded it; the builder keeps them, and the export table of the
    // imported module is filled by this declaration, as it is whenever a library is compiled.
    std::vector<std::shared_ptr<UserDefinedModule>> closure;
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
        closure.push_back(mod);
        return true;
    };
    // The prelude is every program's ambient layer (design principles 14.2, layer 5): a body
    // names what the prelude declares without importing it. It is nobody's import, so it is
    // gathered first, with its own imports (the prelude names what the `types` module declares),
    // and declared before this module's imports -- a declaration is known before any body is
    // built (10.1). Without it a module that walks a range finds neither `Range` nor the `for`
    // the prelude declares beside it, and fails with LoopSequenceNotIterable.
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
    for (const auto &mod : closure) {
        if (builder.declaresModule(mod)) {
            continue;
        }
        // One builder and one export table serve every program of the context: a module another
        // program already declared is left as it is, with the names and graphs it has there.
        UserDefinedModuleFrontEnd *importedFrontEnd = frontEndOf(*mod);
        if (importedFrontEnd == nullptr || !importedFrontEnd->tree) {
            return false;
        }
        builder.declareModule(mod, *importedFrontEnd->tree, mod->diagnostics());
        if (mod->diagnostics()->hasErrors()) {
            return false;
        }
        if (imported != nullptr) {
            imported->push_back(mod);
        }
    }
    if (builder.declaresModule(asModule(module))) {
        return true;
    }
    UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
    if (frontEnd == nullptr || !frontEnd->tree) {
        return false;
    }
    builder.declareModule(asModule(module), *frontEnd->tree, module.diagnostics());
    return !module.diagnostics()->hasErrors();
}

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

    /// The modules whose construction trees are being built, outermost first: the module a
    /// deferred check waits for is the outermost one, whose name table is the last the cycle
    /// completes.
    std::vector<UserDefinedModule *> buildStack;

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
        // The rules the parse reads file their shapes in the context's table: the table is the
        // context's, so two contexts of one process never read each other's shapes.
        frontEnd->parser->setRuleMatchSink(&camel::compile::ruleMatchTableOf(*module.context()));
        return attached;
    }

    void beginEntryProgram(const camel::core::module::Module &module) override {
        // The entry module is about to compile: the program's build is under way, and the modules
        // the reading reaches are read with the program's own builder.
        camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
        builder.noteSourceRead(module);
    }

    void beginProgramOfItsOwn(const camel::core::module::Module &module) override {
        // A program of its own is being compiled: its build reads no record, so what its reading
        // declares is declared from source.
        camel::compile::gir::Builder::of(module.context()).noteOwnProgramCompiling(true);
    }

    void endProgramOfItsOwn(const camel::core::module::Module &module) override {
        camel::compile::gir::Builder::of(module.context()).noteOwnProgramCompiling(false);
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
        if (!frontEnd->parser->ast() && !frontEnd->declaredFromCache) {
            // The check objects are kept for a declaration a lookup reads later (the pending rows
            // of a unit declared from its record, units.cn.md 6): the front end and the
            // diagnostics outlive this read, so they are captured by value; the module alone is
            // captured by reference, as the object the parameter names.
            const auto factsCheck = [&, frontEnd, diagnostics](GCT::Tree &built) {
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
                adoptDeclarationCheck(*frontEnd, runDeclarationCheck(module, built, trial));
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
                return true;
            };
            const auto typeCheck = [&, frontEnd, diagnostics](GCT::Tree &built) {
                adoptDeclarationCheck(*frontEnd, runDeclarationCheck(module, built, diagnostics));
                return !diagnostics->hasErrors();
            };
            const auto clearCheck = [&, frontEnd]() {
                frontEnd->typeChecker.reset();
                frontEnd->declarationCandidates.reset();
                frontEnd->overloadCandidates.reset();
            };
            // The check of a body read back from the unit's source for a compile-time evaluation
            // is the read's own: it checks on a diagnostics of its own, and the set it returns
            // owns the tree the body was built on with the checker that read it. The module's
            // front end is not touched: the unit's own tree keeps its checker, and the pending
            // rows read later still check on it.
            const auto evaluationCheck = [&, diagnostics](std::unique_ptr<GCT::Tree> built)
                -> std::shared_ptr<camel::compile::detail::DeclarationCheck> {
                auto trial = std::make_shared<camel::core::error::Diagnostics>(
                    module.name(),
                    diagnostics->modulePath(),
                    diagnostics->sourceContext());
                trial->setConfig(diagnostics->getConfig());
                trial->setModuleIdentity(diagnostics->moduleIdentity());
                std::shared_ptr<camel::compile::detail::DeclarationCheck> check =
                    runDeclarationCheck(module, *built, trial);
                // The set owns the tree the checker names, so the checker goes before the tree
                // when the set is released -- whether the check took or not.
                check->tree = std::move(built);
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
                    return nullptr;
                }
                return check;
            };
            // The cache is asked before the source is parsed: a unit whose record carries its
            // declarations is declared from them here -- the rows that state their facts at
            // once, the rows that state none when a name they hold is first looked up -- and its
            // source is read only for the rows a lookup asks for (camel/compile/cache/unit_cache.h,
            // units.cn.md 4.3). A record that does not answer leaves the module to the source path
            // below.
            std::unique_ptr<GCT::Tree> tree;
            if (builder.declareUnitBeforeParse(
                    asModule(module),
                    tree,
                    factsCheck,
                    typeCheck,
                    clearCheck,
                    evaluationCheck) &&
                tree != nullptr) {
                frontEnd->tree              = std::move(tree);
                frontEnd->declaredFromCache = true;
                return !diagnostics->hasErrors();
            }
            // Neither the record nor its declaration rows declared the module: its declarations
            // are built from its source, counted once for the stage the cache declined at
            // (`cache.source.<why>`). A module the cache was not asked about has no stage and is
            // not counted.
            builder.noteCacheSourceFallback(module);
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
        if (frontEnd->declaredFromCache) {
            // Declared from its record before any source was read: the tree is the one that was
            // read, and there is nothing to build.
            return true;
        }
        const diagnostics_ptr_t &diagnostics = module.diagnostics();
        auto ast                             = frontEnd->parser->ast();
        // The modules whose construction trees are in progress: a check a cycle defers waits for
        // the outermost of them, whose names are the last the cycle declares.
        struct BuildFrame {
            std::vector<UserDefinedModule *> &stack;
            explicit BuildFrame(std::vector<UserDefinedModule *> &s, UserDefinedModule &m)
                : stack(s) {
                stack.push_back(&m);
            }
            ~BuildFrame() { stack.pop_back(); }
        } buildFrame(buildStack, module);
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
                // Checks a cycle deferred wait for the last name table it completes, the outermost
                // module's: its own table is in place now, and so is every module imported while
                // its construction tree was being built. They run before this module's check, as
                // an imported module's check ran before its importer's.
                std::vector<std::function<void()>> pending = std::move(frontEnd->pendingChecks);
                frontEnd->pendingChecks.clear();
                if (!diagnostics->hasErrors()) {
                    for (const std::function<void()> &check : pending) {
                        check();
                    }
                }
            }
            // The type-checking stage reads the construction tree before the graph builder
            // declares or builds it, and leaves its records in the tree beside the nodes. A
            // module importing one whose construction tree is still being built cannot be
            // checked yet: the imported module's names are not in the table (an import cycle),
            // and the check waits for the outermost module of the cycle.
            if (frontEnd->tree != nullptr && !diagnostics->hasErrors()) {
                bool deferred = false;
                for (const auto &site : module.importSites()) {
                    const auto *imported = dynamic_cast<const UserDefinedModule *>(site.mod.get());
                    if (imported == nullptr || !imported->compiling()) {
                        continue;
                    }
                    UserDefinedModuleFrontEnd *owner = frontEndOf(*buildStack.front());
                    if (owner != nullptr) {
                        owner->pendingChecks.push_back([&module, frontEnd, diagnostics]() {
                            if (frontEnd->tree != nullptr && !diagnostics->hasErrors()) {
                                adoptDeclarationCheck(
                                    *frontEnd,
                                    runDeclarationCheck(module, *frontEnd->tree, diagnostics));
                            }
                        });
                        deferred = true;
                    }
                    break;
                }
                if (!deferred) {
                    adoptDeclarationCheck(
                        *frontEnd,
                        runDeclarationCheck(module, *frontEnd->tree, diagnostics));
                }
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
        camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
        if (builder.declaresModule(asModule(module))) {
            // Declared into this program's builder already: a host call's resolution declares the
            // module whose generic it reads, and the module's own compile may come later.
            return !module.diagnostics()->hasErrors();
        }
        // No phase of its own: the kernel opens `declare` around this call where the loading of a
        // module measures it, and `library` where a library declares its imports, so the phase
        // report keeps saying what it said before the compiler became a step behind a loader.
        builder.declareModule(asModule(module), *frontEnd->tree, module.diagnostics());
        return !module.diagnostics()->hasErrors();
    }

    bool declaredBeforeParse(const UserDefinedModule &module) const override {
        const UserDefinedModuleFrontEnd *frontEnd = frontEndOf(module);
        return frontEnd != nullptr && frontEnd->declaredFromCache;
    }

    bool buildClosure(UserDefinedModule &module, bool callEntry) override {
        if (frontEndOf(module) == nullptr) {
            return false;
        }
        // The `library` phase is the kernel's: it opens around the declaration and this build
        // together.
        // The module is built by the graph builder of the context, the one builder every program
        // of the context is built by: the modules written in Camel it imports are declared there
        // already, by compileImportedModules when this module's construction tree was built (each
        // of them had to be declared before a body could name what it exports). Building the
        // closure on the same builder keeps the graphs those modules export the ones their
        // importer names, and the whole import closure is in one place, so the closure builds the
        // imported bodies too. The program it builds is the entry program, whose assembly the
        // context holds.
        auto &builder  = camel::compile::gir::Builder::of(module.context());
        auto &assembly = builder.entryAssembly();
        // A program's own build opens its `gir` row; a library build gets the same per-unit lines
        // and total when the time report is asked for, and none without it, as before.
        std::unique_ptr<camel::utils::phase::Scope> girPhase;
        if (callEntry || camel::utils::phase::counting()) {
            girPhase = std::make_unique<camel::utils::phase::Scope>("gir", module.name());
        }
        if (!builder.buildClosure(asModule(module), callEntry, assembly) ||
            module.diagnostics()->hasErrors()) {
            return false;
        }
        // buildClosure set the program graph (the kernel's stage is Done now); the builder owns
        // what the graphs of the module refer to and is owned by the context's graph build
        // session, so the module keeps no reference back to it.
        return true;
    }

    UserDefinedModule::ProgramStatus compileProgram(
        UserDefinedModule &module, const std::string &entryFunction, std::string &problem,
        std::shared_ptr<void> &root, std::shared_ptr<void> &programAssembly,
        camel::core::type::FunctionType *expected) override {
        using Status = UserDefinedModule::ProgramStatus;
        camel::utils::phase::Scope phaseScope("library", module.name());
        auto &builder = camel::compile::gir::Builder::of(module.context());
        // The program's assembly: the caller holds it and hands it to the encode of this program,
        // and the scope keeps it current for the declaration and the build below, so the root the
        // declaration makes and the deep helpers that read the program are this program's, not
        // the entry program's.
        auto assembly = std::make_shared<camel::compile::gir::Builder::ProgramAssembly>();
        camel::compile::gir::Builder::ProgramAssemblyScope activeAssembly(builder, *assembly);
        // The module and its imports are declared into the context's builder, the one builder
        // every program of the context is built by: what another program already declared and
        // built is reused (a unit is built once), and the module's names, its graphs and its rule
        // heads are the context's.
        if (!declareClosure(builder, module)) {
            return Status::Failed;
        }
        // The export table is filled by the declaration: the function the program runs must be one
        // non-generic function of this module, exactly as registerCamelPass demands of a pass.
        const auto entity = builder.exports().exportedEntity(module, Reference(entryFunction));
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
        std::string buildProblem;
        if (!builder.buildClosure(
                asModule(module),
                true,
                *assembly,
                &entryFunction,
                expected,
                &buildProblem) ||
            module.diagnostics()->hasErrors()) {
            if (!buildProblem.empty()) {
                problem = buildProblem;
            }
            return Status::Failed;
        }
        if (assembly->root == nullptr) {
            return Status::Failed;
        }
        root            = assembly->root;
        programAssembly = assembly;
        // The module is not marked built: its graph in the program that loaded it stays that
        // module's own, and the front end (parse, GCT) is done, which is what the module object
        // shares with every program.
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
        // The module is declared into the program's builder, where a library's declaration goes:
        // the resolution reads its exports and its templates there, and makes no builder of its
        // own for the question. The declaration's errors are the module's own; the resolution's
        // reports go to `sink` (the `inModule` below), so the module's own diagnostics stay as
        // they were.
        camel::compile::gir::Builder &builder = camel::compile::gir::Builder::of(module.context());
        if (!declareClosure(builder, module)) {
            // The module (or an import it loads) has a declaration error; its own diagnostics
            // say which, and the caller reports them as the library's failure.
            problem = "the module does not compile";
            return Status::Failed;
        }
        using Access = camel::core::module::detail::EntityAccess;
        const auto entity = builder.exports().exportedEntity(module, Reference(entryFunction));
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
            builder.inModule(
                asModule(module),
                [&](camel::compile::gir::Builder &in) {
                    resolution = in.resolveHostEntry(entryFunction, argumentTypes);
                },
                sink);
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
        camel::runtime::Program &program, bool freshIds,
        const std::shared_ptr<void> &programAssembly) override {
        const auto root = std::static_pointer_cast<camel::compile::gir::DraftGraphBuilder>(graph);
        std::unordered_map<camel::runtime::GraphId, std::string> directCalleeKeys;
        std::vector<camel::compile::gir::graph_ptr_t> unitGraphs;
        using ProgramAssembly = camel::compile::gir::Builder::ProgramAssembly;
        // Every encode names its program: the assembly the build made -- the entry program's for
        // the entry program, the one `compileProgram` built and the caller held for a program of
        // its own (or a rule instance's, the entry program's).
        ProgramAssembly *const encodedAssembly =
            static_cast<ProgramAssembly *>(programAssembly.get());
        if (encodedAssembly == nullptr) {
            return;
        }
        ProgramAssembly &assembly = *encodedAssembly;
        // The encode is where the named function targets' bodies and the tables are made: the
        // one builder keeps this program current for those deep helpers while the encode runs, as
        // `buildClosure` did for the build, and a program of its own reads its own assembly here,
        // never the entry program's.
        auto &encodingBuilder = camel::compile::gir::Builder::of(module.context());
        camel::compile::gir::Builder::ProgramAssemblyScope activeAssembly(
            encodingBuilder,
            assembly);
        if (freshIds) {
            // A program of its own: a definition's function or a pass library's entry. The
            // bodies of the hit units `root` reaches are loaded into this program before the
            // encode -- the one call a program of its own takes (`encodeOwnProgramRoots`), the
            // same one a rule instance's sides go through -- so a declaration graph the cache
            // hit left without a body is never encoded from its empty draft. The one builder of
            // the context is the one its units are in.
            auto &owner = encodingBuilder;
            std::vector<camel::runtime::GCGraph *> encoded;
            std::unique_ptr<camel::compile::gir::DeferredFunctionValues> deferred;
            std::vector<camel::runtime::GraphBlockDeferredFunctionValue> loaderDeferred;
            std::string why;
            std::string failedUnit;
            if (!owner.encodeOwnProgramRoots(
                    program,
                    {root},
                    assembly,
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
            // no later reader has to ask where the graphs came from. The assembly says whether the
            // program built is a library's (a root that calls an entry function) and which units
            // its build held.
            if (!assembly.entryFunction.empty()) {
                owner.buildEnvTables(program, assembly);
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
        auto &builder = encodingBuilder;
        // The bodies this program loads from the cache name their callees and function values by
        // environment-table key: the key names a function the writer built from source, so build
        // the named functions here too before the keys are read. A name of a graph the program
        // does not otherwise reach is still a graph this program holds, so it joins the roots the
        // encode lays out.
        const std::vector<camel::compile::gir::graph_ptr_t> namedFunctionTargets =
            builder.buildNamedFunctionTargets(assembly);
        directCalleeKeys = builder.environmentKeysByGraph(assembly, false);
        // The units compiled from source are encoded whole: a function nothing calls is still
        // part of its unit's output and a name its table holds, and a cache body read back names
        // its callees by that name whether or not a source body reaches them.
        unitGraphs = builder.unitGraphsToEncode(assembly);
        for (const camel::compile::gir::graph_ptr_t &target : namedFunctionTargets) {
            if (target != nullptr &&
                std::find(unitGraphs.begin(), unitGraphs.end(), target) == unitGraphs.end()) {
                unitGraphs.push_back(target);
            }
        }
        // The entry program's own encode: the declaration graphs its cache hits left without a
        // body are encoded empty here and their bodies are loaded into the program afterwards, at
        // the declarations' numbers (`loadUnitBodies`, shared numbering). The static areas'
        // function values are left for after the tables exist: their tables are the tables of the
        // graphs that hold their graphs, and the tables are built from the graphs the program
        // holds, a cache hit's loaded bodies included.
        // The entry module's declarations are the program's top-level graphs, which the root's
        // child list names; another module's declarations are rooted by that module's table, and
        // an instance another module's row names is held only while a holder reaches it.
        const std::string rootModule = module.context()->moduleIdentity(module);
        // The program's top-level graphs are its own: the root belongs to this program, and the
        // list the splice filled names no graph of another program.
        const std::vector<camel::compile::gir::graph_ptr_t> rootSubGraphs =
            builder.programTopSubgraphs(assembly);
        auto deferred = camel::compile::gir::encodeToRuntimeProgramDeferringFunctionValues(
            root,
            program,
            &directCalleeKeys,
            unitGraphs,
            nullptr,
            &rootModule,
            &rootSubGraphs);
        // The program's graphs now exist: a unit whose body was taken from the cache is loaded at
        // the graph numbers its declarations already have, and the units built from source are
        // offered to the writer. A program of its own (fresh numbers) is neither.
        std::vector<camel::runtime::GraphBlockDeferredFunctionValue> loaderDeferred;
        {
            camel::compile::gir::Builder::UnitBodiesLoad load;
            load.program                = &program;
            load.numbering              = camel::compile::gir::Builder::UnitBodyNumbering::Shared;
            load.deferredFunctionValues = &loaderDeferred;
            std::string why;
            std::string failedUnit;
            if (!builder.loadUnitBodies(load, assembly, why, &failedUnit)) {
                // The body passed every check made before the program existed; binding it can
                // still fail on what only the bound program knows. The unit's miss is recorded and
                // its diagnostic names the link's reason; the program is not handed to the run.
                camel::compile::cache::recordCacheMiss(
                    failedUnit,
                    "the cached body could not be loaded: " + why);
                camel::compile::gir::reportCacheBodyLoadFailure(
                    camel::compile::gir::CacheBodyLoadFailure(failedUnit, why),
                    *module.diagnostics());
            }
        }
        // The tables name the graphs the program holds, including the bodies just loaded from the
        // cache; build them after that load and before the writer offers the units. The deferred
        // function values then take their tables before anything reads the program.
        builder.buildEnvTables(program, assembly);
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
        builder.writeUnitsToCache(program, assembly);
    }

    std::shared_ptr<void>
    definitionGraph(const module_ptr_t &module, const Reference &name, size_t params) override {
        using Access      = camel::core::module::detail::EntityAccess;
        const auto entity = module->context()->programExports().exportedEntity(*module, name);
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

void readPendingDeclarations(const camel::core::context::context_ptr_t &context) {
    if (context == nullptr) {
        return;
    }
    camel::compile::gir::Builder::of(context).readPendingRows();
}

} // namespace camel::compile
