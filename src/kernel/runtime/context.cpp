// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <format>
#include <mutex>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#if defined(__linux__)
#include <sched.h>
#endif

#include "camel/core/arrival_table.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/context/frame_activities.h"
#include "camel/core/type/resolver.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/global_config.h"
#include "camel/core/mm.h"
#include "camel/core/mm/deferred.h"
#include "camel/core/module/builtin.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/module/dynamic.h"
#include "camel/core/module/introspect.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/symbol.h"
#include "camel/core/tags.h"
#include "camel/execute/executor.h"
#include "camel/facts/facts.h"
#include "camel/ops/operator_record.h"
#include "camel/runtime/block_programs.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/freed_graph_watch.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_manager.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/utils/env.h"
#include "camel/utils/log.h"
#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/str.h"
#include "closure_programs.h"
#include "core/module/userdef_internal.h"

namespace camel::runtime {
/// The graph a function value names statically (camel/runtime/resources.cpp): the store's answer
/// to which function a node may run.
const camel::graph::Graph *functionValueTarget(
    const camel::runtime::Program &program, const camel::graph::Graph &graph, std::uint32_t node);
} // namespace camel::runtime

namespace fs = std::filesystem;
using namespace strutil;
using namespace camel::core::error;
using namespace camel::core::module;
using namespace camel::core::type;

namespace camel::core::context {

namespace {

/// The `Context` objects alive right now, for liveContextCount(): a reading that builds a context
/// in a scope reads it on both sides of that scope to see whether the context was destroyed.
std::atomic<size_t> gLiveContexts{0};

} // namespace

size_t liveContextCount() noexcept { return gLiveContexts.load(std::memory_order_acquire); }

context_ptr_t Context::handle() const {
    // A control block of this object's own with a deleter that does nothing: the handle never
    // keeps the context alive and never frees it, and it is not the control block of the owning
    // pointer, so taking one changes no reference count and the context keeps whatever lifetime
    // its owner gave it (see the declaration in context.h).
    return context_ptr_t(const_cast<Context *>(this), [](Context *) noexcept {});
}

namespace {

/// The exit code the entry graph leaves the process with. An exit code is an explicit effect:
/// only `process::exit(code)` gives one (design principles 10.6), and that code is already in the
/// context when the graph returns without one. What the graph returns is the value of `main`,
/// which is an ordinary function -- the program itself has no result -- so the returned value
/// does not stand for a code, whatever its type. A `T!` result that *is* an error value is the
/// one thing that still means something at this boundary: nobody handled it, so the program ends
/// with a non-zero code (who reports it: camel/execute/entry_args.h).
int deriveProcessExitCode(camel::runtime::GCGraph *graph, slot_t result, bool declared) {
    if (!declared || !graph || !graph->funcType() || !graph->funcType()->hasExitType())
        return 0;

    if (TupleType *fallible = asFallible(graph->funcType()->exitType())) {
        if (camel::core::rtdata::isErrorValue(result)) {
            return 1;
        }
    }
    return 0;
}

} // namespace

// ---- the module lookup (camel/core/context/module_resolver.h) -------------------------------
//
// One walk, used by the lookup and by the reason a `ModuleNotFound` carries: the same roots in the
// same order, the same idea of what a module file is. Nothing here reads the environment or the
// command line; the roots arrive as text (design principles 14.2).

bool isModuleName(const std::string &name) {
    if (name.empty())
        return false;
    size_t start = 0;
    for (;;) {
        const size_t dot = name.find('.', start);
        const size_t end = dot == std::string::npos ? name.size() : dot;
        if (end == start)
            return false; // an empty component: a leading dot, or two dots in a row
        for (size_t i = start; i < end; ++i) {
            if (name[i] == '/' || name[i] == '\\')
                return false; // a path separator has no place in a name
        }
        if (dot == std::string::npos)
            return true;
        start = dot + 1;
    }
}

ModuleResolver::ModuleResolver(std::string entryDir, std::vector<std::string> moduleRoots)
    : entryDir_(std::move(entryDir)), moduleRoots_(std::move(moduleRoots)) {}

void ModuleResolver::setModuleRoots(std::vector<std::string> roots) {
    moduleRoots_ = std::move(roots);
    invalidateListings();
}

void ModuleResolver::invalidateListings() { listings_.clear(); }

void ModuleResolver::splitLookup(
    const std::string &moduleName, std::string &dirPart, std::string &stem) {
    dirPart = moduleName;
    std::replace(dirPart.begin(), dirPart.end(), '.', '/');
    const size_t slash = dirPart.rfind('/');
    stem               = slash == std::string::npos ? dirPart : dirPart.substr(slash + 1);
    dirPart            = slash == std::string::npos ? std::string() : dirPart.substr(0, slash);
}

std::vector<std::string> ModuleResolver::searchRoots(const std::string &importerDir) const {
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    const auto add = [&](const std::string &dir) {
        if (dir.empty())
            return;
        fs::path path = camel::utils::pathFromUtf8(dir);
        if (!path.is_absolute()) {
            // A root written relative is relative to the entry file's directory: the command line
            // means `-I ../shared` the same way wherever the process was started from.
            path = camel::utils::pathFromUtf8(entryDir_) / path;
        }
        const std::string key = camel::utils::pathToUtf8(fs::absolute(path).lexically_normal());
        if (seen.insert(key).second)
            out.push_back(key);
    };
    // The importing module's own directory comes first; the entry program's own directory is
    // `entryDir_` and never a root for another module (design principles 14.2).
    add(importerDir);
    for (const std::string &root : moduleRoots_)
        add(root);
    return out;
}

const ModuleResolver::DirectoryListing &ModuleResolver::listingFor(const std::string &directory) {
    auto listing = listings_.find(directory);
    if (listing != listings_.end())
        return listing->second;

    DirectoryListing files;
    std::error_code ec;
    const fs::path dir = camel::utils::pathFromUtf8(directory);
    if (fs::is_directory(dir, ec)) {
        for (const auto &entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec))
                continue;
            const fs::path file = entry.path();
            // Only `.cml` and `.cmo` name a module file. A same-stem file of any other extension
            // (a Markdown document, an editor's leftover) is not a module, and a `.cmo` of the name
            // is what the name stands for.
            const std::string extension = camel::utils::pathToUtf8(file.extension());
            if (extension != ".cml" && extension != ".cmo")
                continue;
            const std::string stem = camel::utils::pathToUtf8(file.stem());
            if (extension == ".cmo") {
                files.cmo.insert(stem);
            } else {
                files.source.try_emplace(stem, camel::utils::pathToUtf8(file));
            }
        }
    }
    return listings_.emplace(directory, std::move(files)).first->second;
}

ModuleFile ModuleResolver::findUnder(const std::string &baseDir, const std::string &moduleName) {
    // A lookup key is a resolved module name, never an import spelling or a path: the relative
    // prefix is resolved against the importing module's name before this, and a leading dot here
    // would turn into a leading '/' below and search the filesystem root.
    if (!isModuleName(moduleName))
        return {};
    std::string dirPart;
    std::string stem;
    splitLookup(moduleName, dirPart, stem);

    const fs::path base = camel::utils::pathFromUtf8(baseDir);
    const fs::path dir  = dirPart.empty() ? base : base / camel::utils::pathFromUtf8(dirPart);

    // Within one directory: `D/xx.cmo`, then `D/xx.cml`; and, when `D/xx` is a directory itself,
    // the same two forms inside it (`D/xx/xx.cmo`, `D/xx/xx.cml`).
    const auto findIn = [&](const fs::path &directory) -> ModuleFile {
        const DirectoryListing &files =
            listingFor(camel::utils::pathToUtf8(directory.lexically_normal()));
        if (files.cmo.contains(stem))
            return {camel::utils::pathToUtf8(directory / (stem + ".cmo")), true};
        if (auto found = files.source.find(stem); found != files.source.end())
            return {found->second, false};
        return {};
    };
    ModuleFile found = findIn(dir);
    if (found.found())
        return found;
    return findIn(dir / camel::utils::pathFromUtf8(stem));
}

ModuleFile ModuleResolver::resolve(const std::string &moduleName, const std::string &importerDir) {
    camel::utils::phase::Scope phaseScope("resolve", moduleName);
    for (const std::string &root : searchRoots(importerDir)) {
        ModuleFile found = findUnder(root, moduleName);
        if (found.found())
            return found;
    }
    return {};
}

std::string ModuleResolver::directoryReason(const std::string &directory, const std::string &stem) {
    const fs::path dir = camel::utils::pathFromUtf8(directory);
    std::error_code ec;
    if (!fs::exists(dir, ec))
        return "path does not exist";
    if (!fs::is_directory(dir, ec))
        return "not a directory";
    const DirectoryListing &files = listingFor(camel::utils::pathToUtf8(dir.lexically_normal()));
    if (files.cmo.contains(stem) || files.source.contains(stem))
        return ""; // found: what happened to the file is the caller's to say
    return "no file '" + stem + ".cml' or '" + stem + ".cmo' in directory";
}

std::vector<std::string>
ModuleResolver::searchReport(const std::string &moduleName, const std::string &importerDir) {
    // Only a resolved module name can name the files to report on; a relative spelling names
    // nothing and is never turned into a path.
    if (!isModuleName(moduleName))
        return {};
    std::string dirPart;
    std::string stem;
    splitLookup(moduleName, dirPart, stem);

    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    for (const std::string &root : searchRoots(importerDir)) {
        const fs::path base = camel::utils::pathFromUtf8(root);
        const fs::path dir  = dirPart.empty() ? base : base / camel::utils::pathFromUtf8(dirPart);
        for (const fs::path &directory :
             {dir.lexically_normal(),
              (dir / camel::utils::pathFromUtf8(stem)).lexically_normal()}) {
            const std::string key = camel::utils::pathToUtf8(fs::absolute(directory));
            if (!seen.insert(key).second)
                continue;
            const std::string reason = directoryReason(key, stem);
            if (!reason.empty())
                out.push_back(key + ": " + reason);
        }
    }
    return out;
}

size_t hardwareThreadCount() {
#if defined(__linux__)
    // The cores this process may run on, not the machine's total. A run under a CPU mask (the
    // matrix pins a cell to two or twenty cores) must size every pool of it to what it may use: a
    // pool sized by `hardware_concurrency()` starts one worker per masked-out core, and those
    // workers have nothing to run but still contend for the cores that are left -- which is what a
    // cell's wall time then measures instead of the program.
    // The mask is Linux's alone: macOS has no per-process core mask to read, so the count there is
    // the machine's.
    cpu_set_t mask;
    CPU_ZERO(&mask);
    if (sched_getaffinity(0, sizeof(mask), &mask) == 0) {
        const int permitted = CPU_COUNT(&mask);
        if (permitted > 0) {
            return static_cast<size_t>(permitted);
        }
    }
#endif
    const unsigned hardware = std::thread::hardware_concurrency();
    return hardware == 0 ? 1 : static_cast<size_t>(hardware);
}

Context::Context(const EntryConfig &entryConf, const DiagsConfig &diagConf)
    : arrivalTable_(std::make_unique<camel::execute::ArrivalTable>()),
      frameActivities_(std::make_unique<FrameActivities>()), entryConfig_(entryConf),
      diagConfig_(diagConf), resolver_(entryConf.entryDir, entryConf.searchPaths) {
    gLiveContexts.fetch_add(1, std::memory_order_acq_rel);
}

size_t Context::threadLimit() const {
    return entryConfig_.maxThreads != 0 ? entryConfig_.maxThreads : hardwareThreadCount();
}

Context::~Context() {
    gLiveContexts.fetch_sub(1, std::memory_order_acq_rel);
    // The run is over: stop its clock and wake whatever wait was still held before the frames and
    // graphs a continuation would touch are given up. The table is the context's and goes with it.
    arrivalTable_.reset();
    // Runtime function objects stored inside modules may consult GCGraph-backed
    // closure metadata during teardown. Release module-owned runtime data before
    // dropping the graph closure so those metadata pointers stay valid for the
    // whole object destruction cascade.
    definitions_.reset();
    mainModule_.reset();
    modulesByPath_.clear();
    loadedModules_.clear();
    loadedModulePtrs_.clear();
    // The builders own modules and graphs, and a module no longer keeps its builder alive: release
    // the builders while the context still exists, so what they own is destroyed in its presence.
    // The entry program's assembly goes first: it names the program's root and units.
    entryProgramAssembly_.reset();
    graphBuildSession_.reset();
    builtinModules_.clear();
    exeMgr_.reset();
    if (runtimeGraphMgr_) {
        // The allocator is one per process and holds one root tracer and one sweeper per context:
        // this destructor gives back its own, and only its own, so a context that keeps running
        // beside this one keeps its graph roots marked and its graph space swept.
        camel::core::mm::autoSpace().unregisterExternalRootTracer(this);
        camel::core::mm::autoSpace().unregisterGraphSweeper(this);
    }
    runtimeGraphMgr_.reset();
    // The deferred-release queue is drained here, as the last step. The queue is one per process,
    // and the blocks the last collection found dead carry release callbacks (a DLPack producer's
    // deleter, a Python buffer's release) that no later collection will run when this is the end of
    // the runtime; the destruction above has just queued everything the modules' and the graph
    // manager's own teardown finalized. A context that is not the last one of the process needs
    // this as much as the last one does: a context whose destructor never runs leaves its releases
    // to whoever drains next (mm/deferred.h).
    camel::core::mm::runDeferredReleases();
}

camel::core::module::ProgramExports &Context::programExports() {
    // Created on first use, like the definition store. Compilation of a context
    // is single-threaded (the graph builder of the program is), so no lock is taken here.
    if (!programExports_) {
        programExports_ = std::make_unique<camel::core::module::ProgramExports>();
    }
    return *programExports_;
}

camel::runtime::DefinitionStore &Context::definitions() {
    // Created once, on the thread that first asks.
    static std::mutex creation;
    std::lock_guard lock(creation);
    if (!definitions_) {
        definitions_ = std::make_unique<camel::runtime::DefinitionStore>(*this);
    }
    return *definitions_;
}

camel::runtime::BlockPrograms &Context::blockPrograms() {
    // A pass registers a block while it builds the program, and the operator reads the store while
    // the program runs: the two do not overlap, and the store itself carries no lock.
    static std::mutex creation;
    std::lock_guard lock(creation);
    if (!blockPrograms_) {
        blockPrograms_ = std::make_unique<camel::runtime::BlockPrograms>();
    }
    return *blockPrograms_;
}

camel::facts::Store &Context::factsStore() { return *factsStore_; }

std::string EntryConfig::toString() const {
    std::ostringstream os;
    os << "{\n";
    os << "  entryDir: " << entryDir << "\n";
    os << "  entryFile: " << entryFile << "\n";
    os << "  searchPaths: [";

    bool first = true;
    for (const auto &path : searchPaths) {
        if (path.empty())
            continue;
        if (!first) {
            os << ", ";
        }
        os << path;
        first = false;
    }

    os << "]\n";
    os << "}";
    return os.str();
}

/// The key a module file is cached under: a resolved path, lexically normalized, so two spellings
/// of one file (`a/../b`) are one module and two files are two modules even when they have the
/// same name. Every path a lookup produces is absolute, built from the entry directory and the
/// module roots, so this needs no file-system access (a per-import `weakly_canonical` cost a
/// stat on every component).
std::string canonicalPathKey(const std::string &path) {
    return camel::utils::pathToUtf8(camel::utils::pathFromUtf8(path).lexically_normal());
}

/// True when `name` is a module name a file may be looked up under: see
/// `isModuleName` in camel/core/context/module_resolver.h, which is the one definition the lookup
/// and the semantic analysis both use.

namespace {

/// The load's answer when a module's statement disagrees with a value the process already
/// published: the registry refuses it with a `ShapeConflict` -- its own contract, which
/// `test::oper_shape` catches -- and the load turns it into the catalog's diagnostic, which names
/// the item, the two values and the operator.
///
/// The module whose load stated it is the position, and there is no line or column to give: a shape
/// is stated from C++ (`Registry::stateShape`), so nothing in the tree records where the statement
/// is. The report prints the position it cannot give as `?:?` and the note says whose load it was,
/// so a reader knows which module disagreed rather than being shown a made-up line.
camel::core::error::Diagnostic shapeConflictDiagnostic(
    const camel::core::module::Module &module, const camel::ops::ShapeConflict &conflict) {
    auto diagnostic =
        camel::core::error::DiagnosticBuilder::of(
            camel::core::error::SemanticDiag::OperatorShapeConflict)
            .commit(conflict.oper, conflict.item, conflict.published, conflict.stated);
    if (!module.path().empty()) {
        diagnostic.moduleName = module.name();
        diagnostic.modulePath = module.path();
    }
    diagnostic.notes.push_back(
        module.path().empty() ? std::string("stated while the built-in module was loading")
                              : std::format("stated while module '{}' was loading", module.name()));
    return diagnostic;
}

} // namespace

std::optional<module_ptr_t> Context::getBuiltinModule(const std::string &name) {
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S("Context", "Looking for built-in module: <{}>", name));
    auto it = builtinModules_.find(name);
    if (it != builtinModules_.end()) {
        return it->second;
    }

    const auto &factories = camel::core::module::builtinModuleFactories();
    auto factoryIt        = factories.find(name);
    if (factoryIt != factories.end()) {
        EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S("Context", "Loading built-in module: <{}>", name));
        camel::utils::phase::Scope phaseScope("builtin_module", name);
        module_ptr_t module = factoryIt->second(shared_from_this());
        {
            LoadingModuleScope loading(*this, name);
            // The load stated the operators and their shapes; the module's statements are all in,
            // so the records it filled are published now and a later statement of one is refused
            // (camel/ops/operator_record.h, "a record is completed while modules load"). A
            // statement that disagrees with a value the process already published is this load's
            // failure, not a state this code has no answer for: it leaves as the catalog's
            // diagnostic rather than as an exception nothing on this path catches.
            try {
                module->load(); // instantly load the builtin module
                camel::ops::Registry::instance().completeStatedShapes();
            } catch (const camel::ops::ShapeConflict &conflict) {
                throw shapeConflictDiagnostic(*module, conflict);
            }
        }
        builtinModules_[name] = module;
        return module;
    }

    return std::nullopt;
}

context_ptr_t Context::create(const EntryConfig &entryConf, const DiagsConfig &diagConf) {
    // A context starts by importing the builtin module the empty name stands for, and the factory
    // that makes it is one the install entry registers (`camel::boot()`): nothing
    // registers the built-in modules while the library loads, so a process that skipped the entry
    // has none. Say that here, once, in the catalogue's words -- the alternative is a context whose
    // first module read imports every name from a null module (`importAllRefsFromMod`).
    if (!camel::core::module::builtinModuleFactories().contains("")) {
        throw camel::core::error::DiagnosticBuilder::of(
            camel::core::error::SemanticDiag::RuntimeNotInstalled)
            .commit();
    }
    context_ptr_t ctx = std::shared_ptr<Context>(new Context(entryConf, diagConf));
    // A process makes a context per program it reads; the count and the address let a reader of
    // the log tell which context a later line is about, and this is the only place one is made.
    EXEC_WHEN_DEBUG({
        static std::atomic<unsigned> contextsCreated{0};
        CAMEL_LOG_DEBUG_S(
            "Context",
            "context #{} created at {}",
            contextsCreated.fetch_add(1, std::memory_order_relaxed) + 1,
            static_cast<const void *>(ctx.get()));
    });
    ctx->exeMgr_          = std::make_unique<ExecutorManager>(ctx);
    ctx->runtimeGraphMgr_ = std::make_unique<camel::runtime::GCGraphManager>();
    // The facts of this context's frozen graphs: one store for the context, made here so that the
    // graph manager can tell it about every graph the context makes (facts.h, "Which store holds
    // a graph"). ~Context gives the graphs back before it drops the store, so each graph's end is
    // announced to a store that is still there.
    //
    // The store's callee answer is this context's own, by the graph's identity: the program that
    // holds the graph says which graph its call reaches (`Program::calleeOf`), and the manager says
    // which program that is (`programOf`, by identity, not by a representation or an address). The
    // graph space's store cannot answer this itself -- a graph does not know its program -- and a
    // fact that walks calls (`arrangeable`) reads it here.
    camel::facts::GraphAccess frozenAccess =
        camel::facts::frozenGraphs(
            [context = ctx.get()](const camel::graph::Graph &graph, camel::facts::NodeId node)
                -> const camel::graph::Graph * {
                const camel::runtime::Program *program =
                    ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(graph);
                if (program == nullptr) {
                    return nullptr;
                }
                return static_cast<const camel::graph::Graph *>(program->calleeOf(
                    program->enclosingTable(dynamic_cast<const camel::runtime::GCGraph *>(&graph)),
                    graph,
                    static_cast<camel::runtime::gc_node_ref_t>(node)));
            },
            [context = ctx.get()](const camel::graph::Graph &graph, camel::facts::NodeId node)
                -> const camel::graph::Graph * {
                const camel::runtime::Program *program =
                    ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(graph);
                if (program == nullptr) {
                    return nullptr;
                }
                return camel::runtime::functionValueTarget(*program, graph, node);
            },
            // The function value and its environment table that bind this graph, as an opaque
            // token; the facts layer only hands it to the computations the owner registers.
            [context =
                 ctx.get()](const camel::graph::Graph &graph) -> camel::facts::FunctionBinding {
                const camel::runtime::Program *program =
                    ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(graph);
                const auto *frozen = dynamic_cast<const camel::runtime::GCGraph *>(&graph);
                return camel::facts::FunctionBinding{
                    program,
                    program != nullptr ? program->enclosingTable(frozen) : nullptr};
            },
            // The graphs this graph's reference table names, resolved by the program that holds
            // it: a function value, a nested body, a declaration tag. The closure of a
            // conservative fact walks these at any depth, as it always has.
            [context = ctx.get()](
                const camel::graph::Graph &graph) -> std::vector<const camel::graph::Graph *> {
                std::vector<const camel::graph::Graph *> referenced;
                const camel::runtime::Program *program =
                    ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(graph);
                const auto *frozen = dynamic_cast<const camel::runtime::GCGraph *>(&graph);
                if (program != nullptr && frozen != nullptr) {
                    program->traceGraphs(*frozen, [&](camel::runtime::GCGraph *next) {
                        referenced.push_back(next);
                    });
                }
                return referenced;
            },
            // The program's current environment-table answer for a name. A fact that reported a
            // NameRead is validated against this answer, so a table a commit rebound invalidates
            // it even when the graph that held the call did not move.
            [context = ctx.get()](const camel::graph::Graph &graph, std::string_view name)
                -> const camel::graph::Graph * {
                const camel::runtime::Program *program =
                    ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(graph);
                if (program == nullptr) {
                    return nullptr;
                }
                const auto found = camel::core::SymbolTable::instance().find(name);
                if (!found) {
                    return nullptr;
                }
                return static_cast<const camel::graph::Graph *>(program->calleeOfName(
                    program->enclosingTable(dynamic_cast<const camel::runtime::GCGraph *>(&graph)),
                    *found));
            },
            // The generation of those answers: a program version that becomes readable can bind a
            // name to another graph version (a commit), and a closure a fact walked under the
            // older bindings is walked again.
            []() { return camel::runtime::environmentTableEpoch(); });
    // A higher-order operator's function slot is answered through the access's function-target
    // hook by the same lookup the resource analysis reads; the compiler's draft store installs
    // the identical lookup, so a slot's clause and body are one answer from either owner.
    frozenAccess.functionSlotClause = camel::runtime::functionSlotClauseLookup(frozenAccess);
    ctx->factsStore_                = camel::facts::Store::create(std::move(frozenAccess), true);
    ctx->runtimeGraphMgr_->setFactsStore(ctx->factsStore_.get());
    // Registered under this context's address, so a second context beside this one (a language
    // server, a tool's second context, the Python binding) adds its roots instead of replacing
    // them, and destroying either one gives back only its own. The graph-space root tracer marks
    // the manager's rooted programs (the entry program, its detached and provisional programs, the
    // programs an explicit holder pinned) and, by the one external-holder rule, the values held
    // outside the graph constant pools with the closure they reach.
    camel::core::mm::autoSpace().registerExternalRootTracer(
        ctx.get(),
        "runtimeGraphRoots",
        [manager = ctx->runtimeGraphMgr_.get()](
            const camel::core::rtdata::Object::RefRelocator &relocate) {
            manager->markRootPrograms(relocate);
        });
    camel::core::mm::autoSpace().registerGraphSweeper(
        ctx.get(),
        "runtimeGraphSweeper",
        [manager = ctx->runtimeGraphMgr_.get()] { manager->sweepMarked(); });
    ctx->sourceContext_   = std::make_shared<camel::source::SourceContext>();
    ctx->runtimeDiagSink_ = std::make_shared<DiagnosticSink>("", "", ctx->sourceContext_);
    ctx->runtimeDiagSink_->setConfig(diagConf);
    ctx->runtimeErrorReporter_ =
        std::make_shared<RuntimeErrorReporter>(ctx->runtimeDiagSink_, ctx->sourceContext_);
    {
        // The globals module is the built-in module the empty name stands for; it is part of the
        // imported set from the start (`importedModules`).
        module_ptr_t globals = ctx->getBuiltinModule("").value();
        ctx->loadedModules_.push_back(globals);
        ctx->loadedModulePtrs_.insert(globals.get());
    }
    {
        size_t nPaths = 0;
        for (const auto &sp : entryConf.searchPaths) {
            if (!sp.empty())
                ++nPaths;
        }
        CAMEL_LOG_INFO_S(
            "Context",
            "run | context | entry={} | cwd={} | module_path_slots={}",
            entryConf.entryFile,
            entryConf.entryDir,
            nPaths);
    }
    return ctx;
}

namespace {

/// A diagnostic placed by token range (the GCT builder's) only gets a line and column once the
/// range is converted with the module's token stream; without this it prints as `?:?`.
void resolveTokenRanges(const std::shared_ptr<UserDefinedModule> &module) {
    if (!module || !module->diagnostics()) {
        return;
    }
    if (const auto *positions = module->tokenPositions()) {
        module->diagnostics()->fetchAll(*positions);
    }
}

} // namespace

size_t Context::dumpModuleWarnings(
    std::ostream &os, bool json, const std::vector<Diagnostic> &extra) const {
    std::vector<std::string> lines;
    for (const auto &mod : allUserModules()) {
        auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
        if (!ud || !ud->diagnostics() || ud->diagnostics()->hasErrors()) {
            continue;
        }
        resolveTokenRanges(ud);
        for (const Diagnostic *diag : ud->diagnostics()->findBySeverity(Severity::Warn)) {
            if (admitShownWarning()) {
                lines.push_back(json ? diag->toJson() : diag->toText(os));
            }
        }
    }
    for (const Diagnostic &diag : extra) {
        if (admitShownWarning()) {
            lines.push_back(json ? diag.toJson() : diag.toText(os));
        }
    }
    if (lines.empty()) {
        return 0;
    }
    if (json) {
        os << "[\n" << join(lines, ",\n") << "\n]\n";
    } else {
        const bool rich = camel::core::error::diagnosticFormat() == DiagFormat::Rich;
        os << join(lines, rich ? "\n\n" : "\n") << (rich ? "\n\n" : "\n");
    }
    os << std::flush;
    return lines.size();
}

void Context::dumpAllModuleDiagnostics(std::ostream &os, bool json, bool wrapInArray) const {
    dumpModuleDiagnostics(os, json, wrapInArray, allUserModules());
}

void Context::dumpModuleDiagnostics(
    std::ostream &os, bool json, bool wrapInArray, const std::vector<module_ptr_t> &modules) const {
    auto allMods = allUserModules();
    std::vector<module_ptr_t> modsErr;
    for (const auto &mod : modules) {
        auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
        if (ud && ud->diagnostics() && ud->diagnostics()->hasErrors()) {
            resolveTokenRanges(ud);
            modsErr.push_back(mod);
        }
    }
    // An imported module's errors come before those of the entry module, which may follow
    // from them (ImportedModuleHasErrors).
    std::stable_partition(modsErr.begin(), modsErr.end(), [&](const module_ptr_t &mod) {
        return mod != mainModule_;
    });
    if (json) {
        if (modsErr.empty()) {
            if (wrapInArray) {
                os << "[]\n" << std::flush;
            }
        } else {
            if (wrapInArray) {
                os << "[\n";
            }
            bool first = true;
            for (const auto &mod : modsErr) {
                auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
                if (!ud || !ud->diagnostics())
                    continue;
                if (!first)
                    os << ",\n";
                ud->diagnostics()->dump(os, true, false);
                first = false;
            }
            if (wrapInArray) {
                os << "\n]\n" << std::flush;
            }
        }
    } else {
        for (const auto &mod : modsErr) {
            auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
            if (!ud || !ud->diagnostics())
                continue;
            if (mod != mainModule_) {
                std::vector<std::string> importers;
                for (const auto &other : allMods) {
                    if (other != mod && other->imports(mod)) {
                        importers.push_back(other->name());
                    }
                }
                if (!importers.empty()) {
                    os << "[imported by " << join(importers, ", ") << "]\n";
                }
            }
            ud->diagnostics()->dump(os, false);
            if (camel::core::error::diagnosticFormat() == DiagFormat::Rich &&
                mod != modsErr.back()) {
                os << "\n";
            }
        }
        if (modsErr.empty()) {
            os << "[camel] Compilation failed but no diagnostics were collected. Try `npm run "
                  "debug` for assertions, or verify camel.exe and libcamel.dll are the same build "
                  "flavor (Release vs Debug).\n"
               << std::flush;
        }
    }
}

void Context::captureProcessExitCode(camel::runtime::GCGraph *graph, slot_t result) {
    processExitCode_ = deriveProcessExitCode(graph, result, entryResultDeclared_);
    if (entryResultHandler_) {
        entryResultHandler_(graph, result);
    }
}

std::vector<module_ptr_t> Context::importedModules() const {
    std::vector<module_ptr_t> result = loadedModules_;
    std::sort(result.begin(), result.end(), [](const module_ptr_t &a, const module_ptr_t &b) {
        return a->name() < b->name();
    });
    return result;
}

std::vector<module_ptr_t> Context::allUserModules() const {
    std::vector<module_ptr_t> result;
    std::unordered_set<module_ptr_t> seen;

    if (mainModule_) {
        if (std::dynamic_pointer_cast<UserDefinedModule>(mainModule_)) {
            result.push_back(mainModule_);
            seen.insert(mainModule_);
        }
    }

    for (const auto &mod : loadedModules_) {
        if (seen.count(mod))
            continue;
        if (std::dynamic_pointer_cast<UserDefinedModule>(mod)) {
            result.push_back(mod);
            seen.insert(mod);
        }
    }
    return result;
}

module_ptr_t
Context::importModule(const std::string &rawModuleName, const module::Module *importer) {
    if (rawModuleName.empty()) {
        return getBuiltinModule("").value_or(nullptr); // builtin module already loaded
    }

    if (entryConfig_.staticModulesOnly) {
        // A static deployment runs the modules linked into the image and registered at start-up.
        // A module already registered answers by its name; a built-in module is still reachable;
        // any other name would resolve to a file and is refused.
        for (const auto &module : loadedModules_) {
            if (module && module->name() == rawModuleName) {
                return module;
            }
        }
        if (auto builtin = getBuiltinModule(rawModuleName); builtin.has_value()) {
            return builtin.value();
        }
        throw DiagnosticBuilder::of(SemanticDiag::ModuleNotFound)
            .commit(
                rawModuleName,
                "static deployment refuses to load modules from files: link the module into the "
                "executable and register it at start-up, or use a dynamic host to load modules at "
                "runtime");
    }

    const std::string importerName = importer != nullptr ? importer->name() : std::string();
    CAMEL_LOG_INFO_S(
        "Context",
        "Importing module '{}' from current module '{}'.",
        rawModuleName,
        importerName);
    lastCmoLoadError_.clear();
    std::string nameProblem;
    auto candidates = getModuleNameCandidates(importerName, rawModuleName, nameProblem);
    if (!nameProblem.empty()) {
        // The spelling is a name the grammar accepts, but against this importer it names nothing.
        // It is reported as not found and never becomes a path to search.
        throw DiagnosticBuilder::of(SemanticDiag::ModuleNotFound)
            .commit(rawModuleName, nameProblem + "\n");
    }

    // Design principles 14.2: a module's import looks in its own directory first, then the module
    // roots, then the standard library, and the entry program follows the same rule. The entry
    // directory is therefore its own directory and never a root for another module: a library's
    // import resolves to the same place whoever imports it. Without that, the standard
    // library's own `import graph` in stdlib/rules.cml could find a same-named program of the
    // entry directory instead of stdlib/graph.cmo.
    const std::string importerDir = importerDirectory(importer);

    for (const auto &name : candidates) {
        auto [path, isCmo] = resolveModulePath(name, importerDir);
        if (!path.empty()) {
            if (auto cached = moduleAtPath(path)) {
                EXEC_WHEN_DEBUG(
                    CAMEL_LOG_DEBUG_S("Context", "Module '{}' found in cache ({}).", name, path));
                // Also a module being compiled right now: modules may import each other (design
                // principles 14.1). Its declarations are complete before any function body of the
                // program is built.
                return cached;
            }
            module_ptr_t module = loadModuleFrom(name, path, isCmo);
            if (auto accepted = acceptModule(std::move(module), path, name)) {
                return accepted;
            }
            // The file was found and it is not a usable module (a `.cmo` the loader refused: an
            // ABI mismatch, a missing symbol, a missing dependency, a file that is not a library at
            // all). The name stands for that file, and a module that is there and cannot be used is
            // an error: no other candidate name is tried, and no built-in module takes its place
            // (the import ends below with `lastCmoLoadError_` as the reason).
            break;
        }

        auto builtin = getBuiltinModule(name);
        if (builtin.has_value()) {
            EXEC_WHEN_DEBUG(
                CAMEL_LOG_DEBUG_S("Context", "Module '{}' found in built-in modules.", name));
            if (auto accepted = acceptModule(builtin.value(), "", name)) {
                return accepted;
            }
        }
    }

    std::string firstCandidate = candidates.empty() ? rawModuleName : candidates.front();
    std::ostringstream reason;
    bool hadCmoLoadError = !lastCmoLoadError_.empty();
    if (hadCmoLoadError) {
        reason << "Found .cmo but load failed: " << lastCmoLoadError_;
        lastCmoLoadError_.clear();
        std::vector<std::string> pathBases = resolver_.searchRoots(importerDir);
        if (!pathBases.empty()) {
            reason << " Search paths tried:";
            for (const auto &p : pathBases)
                reason << "\n  " << p;
        }
    } else {
        std::vector<std::string> diagLines = resolver_.searchReport(firstCandidate, importerDir);
        if (!diagLines.empty()) {
            reason << "Search attempts:";
            for (const auto &line : diagLines)
                reason << "\n  " << line;
        }
        if (candidates.size() > 1) {
            if (reason.tellp() > 0)
                reason << " ";
            reason << "Also tried module name(s): ";
            for (size_t i = 1; i < candidates.size(); ++i)
                reason << (i > 1 ? ", " : "") << "'" << candidates[i] << "'";
        }
    }
    std::string reasonStr = reason.str();
    if (reasonStr.empty())
        reasonStr = "No matching module file or builtin.";
    while (!reasonStr.empty() && reasonStr.back() == '\n')
        reasonStr.pop_back();
    reasonStr += "\n";
    throw DiagnosticBuilder::of(SemanticDiag::ModuleNotFound).commit(rawModuleName, reasonStr);
}

void Context::claimBuiltinSignature(
    const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule,
    camel::core::type::FunctionType *signature) {
    claimBuiltinSignature(rule, [signature] { return signature; });
}

void Context::claimBuiltinSignature(
    const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule,
    camel::core::type::DeclaredSignatureSource source) {
    for (auto &[claimed, signatures] : builtinClaims_) {
        if (claimed == rule) {
            signatures.push_back(std::move(source));
            return;
        }
    }
    builtinClaims_.push_back({rule, {std::move(source)}});
}

void Context::registerResolver(
    const std::string &uri, const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule) {
    if (uri.empty() || rule == nullptr) {
        return;
    }
    resolvers_[uri] = rule;
}

std::shared_ptr<camel::core::type::FuncTypeResolver>
Context::resolverOf(const std::string &uri) const {
    const auto found = resolvers_.find(uri);
    return found == resolvers_.end() ? nullptr : found->second;
}

const std::vector<camel::core::tag::ParamType> *
Context::coreTagParameterTypes(uint32_t tagId) const {
    const auto it = coreTagParameterTypes_.find(tagId);
    return it == coreTagParameterTypes_.end() ? nullptr : &it->second;
}

void Context::setCoreTagParameterTypes(
    uint32_t tagId, std::vector<camel::core::tag::ParamType> types) {
    coreTagParameterTypes_[tagId] = std::move(types);
}

const camel::core::tag::ParamType *
Context::tagParamType(const module::Module &importer, uint32_t tagId, size_t index) const {
    const camel::core::tag::Decl *decl = camel::core::tag::get(tagId);
    if (decl == nullptr) {
        return nullptr;
    }
    if (decl->module.empty()) {
        if (const auto *types = coreTagParameterTypes(tagId);
            types != nullptr && index < types->size()) {
            return &(*types)[index];
        }
        // Without a prelude the core tag's written type names are never resolved: no module's
        // compiler fills them in. A use that reads the parameter sees it unresolved.
        if (preludeModule_ == nullptr) {
            static const camel::core::tag::ParamType unresolved{};
            return &unresolved;
        }
        return nullptr;
    }
    const module::Module *declModule = importer.declaringModuleOfTag(tagId);
    if (declModule == nullptr) {
        return nullptr;
    }
    const auto *types = declModule->tagParameterTypes(tagId);
    if (types == nullptr || index >= types->size()) {
        return nullptr;
    }
    return &(*types)[index];
}

std::string Context::checkPreludeDeclarations() {
    if (preludeChecked_) {
        return preludeProblem_;
    }
    preludeChecked_ = true;
    for (const std::string &root : resolver_.searchRoots(std::string())) {
        const fs::path file = camel::utils::pathFromUtf8(root) / "prelude.cml";
        std::error_code ec;
        if (!fs::is_regular_file(file, ec) || ec) {
            continue;
        }
        const std::string path = camel::utils::pathToUtf8(file);
        auto prelude           = std::static_pointer_cast<UserDefinedModule>(
            UserDefinedModule::fromFile("prelude", path, shared_from_this()));
        preludeModule_ = prelude;
        // The prelude is registered under its path below, not through acceptModule: it gets its
        // identity here, as every module does when it is registered.
        ensureModuleIdentity(*prelude);
        // A module read with every program is registered under its path before this function
        // returns: `Context::importModule` finds it there instead of reading the file again, and a
        // second read reports the file's `from` declarations as naming an operator no loaded module
        // implements (`SemanticDiag::NativeDeclarationNotLoaded`), because only this pass holds the
        // built-in claims those declarations name.
        modulesByPath_[canonicalPathKey(path)] = prelude;
        try {
            prelude->compile(CompileStage::Declared);
        } catch (...) {
            // A file that does not parse is reported by its own diagnostics, below.
            if (!prelude->diagnostics() || !prelude->diagnostics()->hasErrors()) {
                throw;
            }
        }
        if (prelude->diagnostics() && prelude->diagnostics()->hasErrors()) {
            preludeProblem_ = path;
        } else {
            for (const auto &[rule, signatures] : builtinClaims_) {
                if (signatures.size() == 1) {
                    rule->graftDeclaredSignature(signatures.front());
                }
            }
        }
        builtinClaims_.clear();
        return preludeProblem_;
    }
    return preludeProblem_;
}

std::string Context::importerDirectory(const module::Module *importer) const {
    if (importer != nullptr && !importer->path().empty()) {
        return camel::utils::pathToUtf8(camel::utils::pathFromUtf8(importer->path()).parent_path());
    }
    // The entry program (and a program-level import, which stands where the program does): its
    // own directory is the entry file's directory. The entry file is the word the command line
    // wrote, and a bare file name (`camel edits.cml probes::count_adds`) carries no directory at
    // all: the parent of `edits.cml` is the empty path, which is no directory, so nothing beside
    // the program was searched and the module next to it was not found, while `./edits.cml` -- the
    // same file -- gave `.` and worked. The answer is the entry file's directory however the word
    // is spelled, and that directory is the context's entry directory: the working directory for a
    // bare name, and for `-` (a program read from stdin) too, where there is no file to ask.
    if (mainModule_ && !mainModule_->path().empty()) {
        const std::string dir =
            camel::utils::pathToUtf8(camel::utils::pathFromUtf8(mainModule_->path()).parent_path());
        if (!dir.empty()) {
            return dir;
        }
    }
    return entryConfig_.entryDir;
}

module_ptr_t Context::moduleAtPath(const std::string &path) const {
    auto it = modulesByPath_.find(canonicalPathKey(path));
    return it == modulesByPath_.end() ? nullptr : it->second;
}

namespace {

/// The normalised absolute path of a path word (empty when the word is empty). The two filesystem
/// calls are counted in the `--time-phases` report under the kind of path they normalise: a
/// module's own path (`module.identity.fs.module`, once per module) or a context-fixed path
/// (`module.identity.fs.context`: entry directory, roots, standard-library root; once per
/// context). Neither is counted per ask.
std::filesystem::path identityPath(const std::string &text, const char *kind) {
    if (text.empty()) {
        return {};
    }
    camel::utils::phase::count("module.identity.fs.absolute", 1);
    camel::utils::phase::count("module.identity.fs.normal", 1);
    camel::utils::phase::count(kind, 1);
    return std::filesystem::absolute(camel::utils::pathFromUtf8(text)).lexically_normal();
}

std::filesystem::path identityPath(const std::filesystem::path &path, const char *kind) {
    return identityPath(camel::utils::pathToUtf8(path), kind);
}

constexpr const char *kModulePath = "module.identity.fs.module";
constexpr const char *kFixedPath  = "module.identity.fs.context";

} // namespace

std::string Context::moduleIdentity(const camel::core::module::Module &module) const {
    ensureModuleIdentity(module);
    camel::utils::phase::count("module.identity.read", 1);
    return module.identity();
}

void Context::ensureModuleIdentity(const camel::core::module::Module &module) const {
    if (!module.identity().empty()) {
        return;
    }
    // The module keeps its identity itself (`Module::identity`): computed once when the context
    // registers the module and read by every later ask, not held in a table beside the modules
    // that callers would have to fill. A module that never went through registration (one a host
    // or a test built directly) is computed here on the first ask; the module is where the answer
    // is kept either way.
    std::string identity = computeModuleIdentity(module);
    module.setIdentity(std::move(identity));
    camel::utils::phase::count("module.identity.modules", 1);
}

const Context::IdentityPaths &Context::identityPaths() const {
    if (identityPaths_.ready) {
        return identityPaths_;
    }
    namespace fs = std::filesystem;
    IdentityPaths paths;
    paths.entry = camel::utils::pathToUtf8(identityPath(entryConfig_.entryDir, kFixedPath));
    if (const std::string envText = getEnv("CAMEL_STD_LIB"); !envText.empty()) {
        fs::path stdlibEnv = camel::utils::pathFromUtf8(envText);
        // A relative CAMEL_STD_LIB is resolved against the entry directory when the module roots
        // are built; mirror that here so the root still gets the standard-library name.
        if (!stdlibEnv.is_absolute() && !paths.entry.empty()) {
            stdlibEnv = camel::utils::pathFromUtf8(paths.entry) / stdlibEnv;
        }
        paths.stdlibEnv = camel::utils::pathToUtf8(identityPath(stdlibEnv, kFixedPath));
    }
    std::unordered_map<std::string, std::size_t> labelCounts;
    for (const std::string &rootText : entryConfig_.searchPaths) {
        if (rootText.empty()) {
            continue;
        }
        fs::path rawRoot = camel::utils::pathFromUtf8(rootText);
        if (!rawRoot.is_absolute() && !paths.entry.empty()) {
            rawRoot = camel::utils::pathFromUtf8(paths.entry) / rawRoot;
        }
        const fs::path root = identityPath(rawRoot, kFixedPath);
        if (root.empty()) {
            continue;
        }
        std::string rootName = camel::utils::genericPathToUtf8(root.filename());
        if (rootName.empty()) {
            rootName = "root";
        }
        const bool isStdlib =
            rootName == "stdlib" ||
            (!paths.stdlibEnv.empty() && root == camel::utils::pathFromUtf8(paths.stdlibEnv));
        // The standard library is one name wherever it is found: the install's own root and a copy
        // an install was pointed at are the same library, and the number of roots a run searches
        // before the one that holds a module is a property of the run, not of the module. Any
        // other root keeps its directory's name, numbered when two of them share one.
        std::string label = rootName;
        if (isStdlib) {
            label = "stdlib";
        } else {
            const std::size_t count = ++labelCounts[rootName];
            if (count > 1) {
                label += "#" + std::to_string(count);
            }
        }
        paths.roots.push_back(IdentityRoot{camel::utils::pathToUtf8(root), label, isStdlib});
    }
    paths.ready    = true;
    identityPaths_ = std::move(paths);
    return identityPaths_;
}

std::string Context::computeModuleIdentity(const camel::core::module::Module &module) const {
    namespace fs = std::filesystem;
    camel::utils::phase::count("module.identity.computed", 1);
    if (module.path().empty()) {
        return "@builtin/" + module.name();
    }
    const auto relativeUnder =
        [](const fs::path &path, const fs::path &root, std::string &relative) -> bool {
        if (root.empty()) {
            return false;
        }
        const fs::path candidate = path.lexically_relative(root);
        if (candidate.empty() || candidate.is_absolute()) {
            return false;
        }
        const std::string text = camel::utils::genericPathToUtf8(candidate);
        if (text.empty() || text == "." || text.rfind("..", 0) == 0) {
            return false;
        }
        relative = text;
        return true;
    };
    const IdentityPaths &paths = identityPaths();
    const fs::path entry       = camel::utils::pathFromUtf8(paths.entry);
    const fs::path resolved    = identityPath(module.path(), kModulePath);
    std::string relative;
    // The standard-library root keeps its name even when the entry program is installed beside it;
    // a module of the entry directory otherwise keeps its entry-root name, and only then do the
    // other roots of the search order name a module outside both.
    for (const IdentityRoot &root : paths.roots) {
        if (root.isStdlib &&
            relativeUnder(resolved, camel::utils::pathFromUtf8(root.root), relative)) {
            return "@" + root.label + "/" + relative;
        }
    }
    if (relativeUnder(resolved, entry, relative)) {
        return "@entry/" + relative;
    }
    for (const IdentityRoot &root : paths.roots) {
        if (relativeUnder(resolved, camel::utils::pathFromUtf8(root.root), relative)) {
            return "@" + root.label + "/" + relative;
        }
    }
    // A module outside the entry directory and every root known to the loader still has a stable
    // relative name when it can be named from the entry directory (a sibling reached through `..`).
    if (!entry.empty()) {
        const fs::path fromEntry = resolved.lexically_relative(entry);
        if (!fromEntry.empty() && !fromEntry.is_absolute()) {
            return "@entry/" + camel::utils::genericPathToUtf8(fromEntry);
        }
    }
    return "@file/" + camel::utils::genericPathToUtf8(resolved.filename());
}

void Context::setMainModule(module_ptr_t module) {
    mainModule_ = module;
    if (module != nullptr) {
        ensureModuleIdentity(*module);
    }
}

module_ptr_t Context::acceptModule(
    module_ptr_t module, const std::string &resolvedPath, const std::string &importName) {
    if (!module)
        return nullptr;
    // A module is registered here: its identity is computed once, now, and kept on the module.
    ensureModuleIdentity(*module);
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "Context",
        "Module '{}' loaded from file '{}'.",
        importName,
        module->path()));
    // Register before load so compile failures remain visible to dumpAllModuleDiagnostics. The
    // cache is keyed by the file the name resolved to, not by the name: two modules in
    // different directories that import the same name get the file beside each of them.
    if (!resolvedPath.empty()) {
        modulesByPath_[canonicalPathKey(resolvedPath)] = module;
    }
    if (module != mainModule_ && loadedModulePtrs_.insert(module.get()).second) {
        loadedModules_.push_back(module);
    }
    // A module written in Camel is compiled by the module that imports it, as far as
    // its declarations, once that module has bound its imports and declared its types
    // (GCT::Builder::visitModule), so that modules can import each other.
    if (!module->loaded() && !std::dynamic_pointer_cast<UserDefinedModule>(module)) {
        bool loadedOk = false;
        camel::utils::phase::Scope phaseScope("import", importName);
        {
            LoadingModuleScope loading(*this, module->name());
            // The same publishing as the built-in module's: a C++ module states the operators and
            // shapes it owns while it loads, and its statements are all in when `load` returns.
            // The same diagnostic too: a statement that disagrees with a published value is the
            // load's failure and names this module's path, not a state of this code.
            try {
                loadedOk = module->load();
                if (loadedOk) {
                    camel::ops::Registry::instance().completeStatedShapes();
                }
            } catch (const camel::ops::ShapeConflict &conflict) {
                throw shapeConflictDiagnostic(*module, conflict);
            }
        }
        if (!loadedOk) {
            // A module that was found and is in error is not a module that was not
            // found: its own diagnostics say what is wrong with it.
            auto ud = std::dynamic_pointer_cast<UserDefinedModule>(module);
            if (ud && ud->diagnostics() && ud->diagnostics()->hasErrors()) {
                throw DiagnosticBuilder::of(SemanticDiag::ImportedModuleHasErrors)
                    .commit(importName, module->path());
            }
            throw DiagnosticBuilder::of(SemanticDiag::ModuleNotFound)
                .commit(importName, "failed to compile or load module from " + module->path());
        }
    }
    // The purity of an operator must be declared (design principles 3.3). A module
    // that leaves it out still works, with its operators treated as having side
    // effects; it is told so. The modules of this repository are held to it by a
    // test (test/plans/feat/modules/stdlib_registry.plan.toml).
    if (module->loaded() && !std::dynamic_pointer_cast<UserDefinedModule>(module)) {
        camel::core::module::warnUndeclaredOperatorTraits(*module);
    }
    return module;
}

std::vector<std::string> Context::getModuleNameCandidates(
    const std::string &currentModule, const std::string &rawImportName, std::string &problem) {
    problem.clear();
    std::vector<std::string> candidates;

    if (rawImportName.empty())
        return std::vector<std::string>({""});

    if (rawImportName[0] == '.') {
        // A relative import spelling is resolved against the importing module's own name, not
        // against its directory (design principles 14.2: an import names a module, not a path).
        // When the prefix drops more components than the name has, the spelling names nothing:
        // the import fails here, before any lookup, rather than becoming a path.
        std::string resolved = resolveRelativeModuleName(currentModule, rawImportName, problem);
        if (problem.empty())
            candidates.push_back(std::move(resolved));
    } else {
        candidates.push_back(rawImportName);

        // relative-to-parent fallback
        auto base = split(currentModule, '.');
        for (int i = base.size(); i >= 0; --i) {
            std::vector<std::string> prefix(base.begin(), base.begin() + i);
            prefix.push_back(rawImportName);
            candidates.push_back(join(prefix, "."));
        }
    }

    return candidates;
}

std::string Context::resolveRelativeModuleName(
    const std::string &currentModule, const std::string &importName, std::string &problem) {
    problem.clear();

    int level = 0;
    size_t i  = 0;
    while (i < importName.size() && importName[i] == '.') {
        ++level;
        ++i;
    }

    std::string remaining = importName.substr(i);
    auto base             = split(currentModule, '.');

    if (static_cast<size_t>(level) > base.size()) {
        // The dots count components of the importing module's name to drop; with fewer components
        // than dots there is no name to form. This is not "not found in a directory": no import
        // and no file lookup exists, so the diagnostic says exactly that.
        problem = std::format(
            "The relative module name '{}' drops {} name component(s), and the importing module's "
            "name '{}' has {}: no module name can be formed, so no directory was searched. An "
            "import names a module: the dots drop components of the importing module's name, they "
            "do not walk the directory tree.",
            importName,
            level,
            currentModule,
            base.size());
        return {};
    }

    base.resize(base.size() - level);

    if (!remaining.empty()) {
        auto rest = split(remaining, '.');
        base.insert(base.end(), rest.begin(), rest.end());
    }

    return join(base, ".");
}

void Context::setModuleSearchPaths(std::vector<std::string> roots) {
    // The roots of record and the roots the lookup uses are one list, changed in one place: a
    // caller cannot leave the two disagreeing, and the lookup cannot answer the new list out of
    // the old list's directory listings (ModuleResolver::setModuleRoots drops them).
    entryConfig_.searchPaths = std::move(roots);
    resolver_.setModuleRoots(entryConfig_.searchPaths);
    // The context-fixed part of an identity was normalised from the old root list: the next
    // identity computed names its module by the new one. A module already registered keeps the
    // identity it was given when it was registered (`Module::identity`).
    identityPaths_ = IdentityPaths();
}

std::pair<std::string, bool>
Context::resolveModulePath(const std::string &moduleName, const std::string &importerDir) {
    // The one lookup: the importing module's own directory, then the module roots, in the order
    // `ModuleResolver::searchRoots` gives (design principles 14.2). A hit is what the name stands
    // for, and only `.cml` and `.cmo` name a module file.
    ModuleFile found = resolver_.resolve(moduleName, importerDir);
    return {found.path, found.isCmo};
}

std::string Context::getModulePath(const std::string &moduleName) {
    return resolveModulePath(moduleName, importerDirectory(nullptr)).first;
}

bool Context::moduleFileExists(const std::string &moduleName) {
    return !resolveModulePath(moduleName, importerDirectory(nullptr)).first.empty();
}

module_ptr_t
Context::loadModuleFrom(const std::string &moduleName, const std::string &path, bool isCmo) {
    if (path.empty())
        return nullptr;
    if (entryConfig_.staticModulesOnly) {
        const std::string message =
            "static deployment refuses module file '" + path + "' (module '" + moduleName +
            "'): link the module into the executable and register it at start-up, or use a dynamic "
            "host to load modules at runtime";
        if (isCmo) {
            lastCmoLoadError_ = message;
        }
        return nullptr;
    }
    if (isCmo) {
        camel::utils::phase::Scope phaseScope("cmo_load", moduleName);
        std::string err;
        module_ptr_t mod = loadCmoModule(moduleName, path, shared_from_this(), &err);
        if (!mod && !err.empty())
            lastCmoLoadError_ = std::move(err);
        if (!mod)
            return mod;
        // A `.cml` beside the `.cmo` is the declaration module of that module (design
        // principles 9.4, step 1): the C++ module implements its operators, and
        // the `.cml` is the single source of their signatures. It is not a shadow of the
        // `.cmo` — the `.cmo` is still what the lookup found and what the name stands for —
        // and it is not dead code.
        const fs::path declarations = camel::utils::pathFromUtf8(path).replace_extension(".cml");
        std::error_code ec;
        if (fs::is_regular_file(declarations, ec) && !ec) {
            // The declarations are checked against the executors and the operator traits of the
            // module they declare, which its own load registers. It loads once: this is the
            // only place the module is loaded before it is asked for an operator.
            {
                LoadingModuleScope loading(*this, mod->name());
                if (!mod->load()) {
                    return mod;
                }
            }
            camel::core::module::warnUndeclaredOperatorTraits(*mod);
            auto declared = std::static_pointer_cast<UserDefinedModule>(UserDefinedModule::fromFile(
                moduleName,
                camel::utils::pathToUtf8(declarations),
                shared_from_this()));
            declared->setDeclarationModule(true);
            declared->setImplementation(mod);
            // One module, not two (design principles 9.4): what the
            // C++ module exports — its types, its constants and the groups and tags it
            // declares — is what this module exports, and a `.cml` name is written into the
            // same tables. An importer of the name never learns there were two objects.
            declared->inheritExportsFrom(*mod);
            return declared;
        }
        return mod;
    }
    // The file of the entry module (which is registered under no module name): the entry
    // itself, not a second copy of it. A module may import itself, to no effect (design
    // principles 14.1), and another module may import the entry back.
    if (mainModule_ && !mainModule_->path().empty()) {
        std::error_code ec;
        if (fs::equivalent(
                camel::utils::pathFromUtf8(path),
                camel::utils::pathFromUtf8(mainModule_->path()),
                ec) &&
            !ec) {
            return mainModule_;
        }
    }
    return UserDefinedModule::fromFile(moduleName, path, shared_from_this());
}

const camel::runtime::Program *Context::entryProgram() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    return runtimeGraphMgr_->entry() ? runtimeGraphMgr_->entry() : loadEntryProgram();
}

const camel::runtime::Program *Context::entryProgramIfLoaded() const {
    return runtimeGraphMgr_ != nullptr ? runtimeGraphMgr_->entry() : nullptr;
}

const camel::runtime::Program *Context::loadEntryProgram() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->clear();
    GUARD(mainModule_ != nullptr, "Main module is not set in context.");
    auto rootModule = tt::as_shared<UserDefinedModule>(mainModule_);
    camel::utils::phase::Scope phaseScope("encode");
    camel::runtime::Program *program = runtimeGraphMgr_->reserve();
    // The program this context loads is of this context: a rewrite types the nodes it touches
    // through the rules of the context that holds them (`Program::context`).
    program->setContext(handle());
    // Encoding a compiled graph into a runtime program is the compiler's job, and this is the
    // kernel asking the compiler service for its loader: the kernel names no compile graph.
    const auto graph =
        camel::core::module::detail::UserDefinedModuleAccess::programGraph(*rootModule);
    GUARD(graph != nullptr, "The entry module has no program graph to encode.");
    const camel::core::module::CompilerService *service = camel::core::module::compilerService();
    if (service == nullptr || service->loader == nullptr) {
        // The one sentence, from the one place: a process that never installed a compiler answers
        // the same way whoever asks first.
        camel::core::module::reportNoCompiler(*rtmDiags());
        return nullptr;
    }
    service->loader->encodeProgram(graph, *rootModule, *program, false, entryProgramAssembly_);
    runtimeGraphMgr_->adoptEntry(program);
    return program;
}

camel::runtime::Program *Context::reserveProgram() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    camel::runtime::Program *program = runtimeGraphMgr_->reserve();
    // A program a context reserves is of that context: the rules a rewrite types its nodes
    // through are the context's, and they go out of the world with it.
    program->setContext(handle());
    return program;
}

camel::runtime::Program *Context::reserveClosureProgram() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    camel::runtime::Program *program = runtimeGraphMgr_->reserveClosure();
    program->setContext(handle());
    return program;
}

void Context::trackDetachedRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->trackDetached(program);
}

std::unique_ptr<camel::runtime::FreedGraphWatch> Context::watchFreedGraphs() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    return runtimeGraphMgr_->watchFreedGraphs();
}

void Context::settleRuntimeGraphs(const camel::runtime::Program *keep) {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->settle(keep);
}

void Context::collectRuntimeGraphs() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->collect();
}

void Context::rootProgramForRun(const camel::runtime::Program *program) {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->rootForRun(program);
}

void Context::unrootProgramForRun(const camel::runtime::Program *program) {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->unrootForRun(program);
}

void Context::enterRun() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->enterRun();
}

void Context::leaveRun() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->leaveRun();
}

void Context::noteUnboundRuntimeGraph(camel::runtime::GCGraph *graph) {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->noteUnbound(graph);
}

const camel::runtime::Program *
ContextRuntimeFacts::programOfRuntimeGraph(const camel::graph::Graph &graph) const {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    return context_->runtimeGraphMgr_->programOf(graph);
}

const camel::runtime::Program *ContextRuntimeFacts::programOfRuntimeGraphForFacts(
    const camel::graph::Graph &graph, const camel::runtime::EnvTable *valueTable,
    bool buildClosure) const {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    if (const camel::runtime::Program *program =
            context_->runtimeGraphMgr_->programForFacts(graph, valueTable);
        program != nullptr || !buildClosure) {
        return program;
    }
    // No program holds this graph: the value's program is the closure of its graph version and
    // table. A transform's value outlives the group program its graph was made in -- the value
    // keeps the graph and the table, and the pair names its closure program -- so the names it
    // reads and the facts about it stay answerable. The context's closure cache keeps the program;
    // the value made here only names the pair for the lookup.
    const auto *runtimeGraph = dynamic_cast<const camel::runtime::GCGraph *>(&graph);
    if (runtimeGraph == nullptr || !camel::core::mm::graphSpace().isAllocated(
                                       const_cast<camel::runtime::GCGraph *>(runtimeGraph))) {
        return nullptr;
    }
    // A closure program is determined by the pair (graph version, table). Without the table the
    // value carries, the answer is unknown -- null -- and no table is guessed. The value made
    // below only names the pair for the lookup.
    if (valueTable == nullptr) {
        return nullptr;
    }
    static const camel::core::type::TupleType *emptyClosure =
        camel::core::type::TupleType::create();
    Function *value = Function::create(
        const_cast<camel::runtime::GCGraph *>(runtimeGraph),
        emptyClosure,
        camel::core::mm::autoSpace(),
        valueTable);
    const camel::runtime::Program *closure = camel::runtime::closureProgramFor(*context_, value);
    value->releaseCount();
    return closure;
}

const camel::runtime::Program *
ContextRuntimeFacts::programOfEnvTable(const camel::runtime::EnvTable *valueTable) const {
    if (valueTable == nullptr || context_->runtimeGraphMgr_ == nullptr) {
        return nullptr;
    }
    const camel::runtime::Program *owner =
        context_->runtimeGraphMgr_->programOfEnvTable(valueTable);
    // A table can outlive the program that attached it (a value is no longer a root of its
    // program), and a caller of this reader is about to read the program: a freed one is no
    // answer.
    if (owner == nullptr ||
        !camel::core::mm::graphSpace().isAllocated(const_cast<camel::runtime::Program *>(owner))) {
        return nullptr;
    }
    return owner;
}

camel::runtime::ClosureProgramCache &Context::closureProgramCache() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    if (closureProgramCache_ == nullptr) {
        closureProgramCache_ =
            std::make_unique<camel::runtime::ClosureProgramCache>(*runtimeGraphMgr_);
    }
    return *closureProgramCache_;
}

void ContextRuntimeFacts::noteFactsRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    context_->runtimeGraphMgr_->noteFactsProgram(program);
}

void ContextRuntimeFacts::forgetFactsRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    context_->runtimeGraphMgr_->forgetFactsProgram(program);
}

void ContextRuntimeFacts::publishRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    context_->runtimeGraphMgr_->publish(program);
}

void ContextRuntimeFacts::forEachRuntimeProgram(
    const std::function<void(const camel::runtime::Program &)> &visit) const {
    if (context_->runtimeGraphMgr_ != nullptr) {
        context_->runtimeGraphMgr_->forEachProgram(visit);
    }
}

void ContextRuntimeFacts::pinRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    context_->runtimeGraphMgr_->pin(program);
}

void ContextRuntimeFacts::unpinRuntimeProgram(const camel::runtime::Program *program) {
    GUARD(context_->runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    context_->runtimeGraphMgr_->unpin(program);
}

void Context::releaseDetachedRuntimeGraphs() {
    GUARD(runtimeGraphMgr_ != nullptr, "Runtime graph manager is not initialized.");
    runtimeGraphMgr_->releaseDetached();
}

Context::LoadingModuleScope::LoadingModuleScope(Context &context, std::string name)
    : context_(context), previous_(std::move(context.loadingModuleName_)) {
    context_.loadingModuleName_ = std::move(name);
}

Context::LoadingModuleScope::~LoadingModuleScope() {
    context_.loadingModuleName_ = std::move(previous_);
}

std::string loadingModuleName(const Context *context) {
    return context != nullptr ? context->loadingModuleName() : std::string();
}

FrameActivities *frameActivities(const context_ptr_t &context) {
    return context != nullptr ? &context->frameActivities() : nullptr;
}

} // namespace camel::core::context
