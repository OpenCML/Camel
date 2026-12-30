// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/module_resolver.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/core/graph_id.h"
#include "camel/core/slot.h"
#include "camel/core/source/manager.h"
#include "camel/core/tag_param_type.h"
#include "camel/core/type/resolver.h"

#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace camel::graph {
/// The graph as a value: the identity `programOfRuntimeGraph` is asked about (camel/graph/graph.h).
class Graph;
} // namespace camel::graph

namespace camel::runtime {
class GCGraph;
class GCGraphManager;
class BlockPrograms;
class ClosureProgramCache;
class FreedGraphWatch;
class Program;
class EnvTable;
class DefinitionStore;
} // namespace camel::runtime

namespace camel::facts {
class Store;
} // namespace camel::facts

namespace camel::core::module {
class Module;
class ProgramExports;
} // namespace camel::core::module

namespace camel::core::type {
class FuncTypeResolver;
class FunctionType;
} // namespace camel::core::type

// Forward declarations for execute (avoid circular include with executor.h)
class Executor;
class ExecutorManager;

namespace camel::execute {
/// The run's clock and the waits it holds, owned by the context (camel/core/arrival_table.h).
class ArrivalTable;
} // namespace camel::execute

namespace camel::core::context {

class Frame;
class FrameActivities;
class Context;

using context_ptr_t = std::shared_ptr<Context>;
using module_ptr_t  = std::shared_ptr<module::Module>;

/// The worker threads a run may use when nothing gave a number: the machine's core count, at least
/// 1. Reading it creates nothing.
size_t hardwareThreadCount();

/// How many `Context` objects are alive in this process right now. Read-only: it counts what the
/// constructor and the destructor do and changes nothing else, so a reading that builds a context
/// in a scope can tell whether that context was destroyed when the scope ended.
size_t liveContextCount() noexcept;

struct EntryConfig {
    std::string entryDir;                 // root path of the context, used for loading modules
    std::string entryFile;                // entry module path
    std::vector<std::string> searchPaths; // search paths for modules
    // The thread limit of the run (`-t` on the command line); 0 means not given. It is the one
    // number every pool of the run takes its size from: Context::threadLimit() resolves it, the
    // parallel schedulers use it directly and a module installs it into its own pool when it
    // loads. There is no environment variable for it (design principles 10.3).
    size_t maxThreads = 0;
    // Limit on non-tail recursion (`--max-recursion-depth`) and on nested calls of the macro
    // evaluator (`--max-macro-depth`); 0 means not given: see camel/execute/limits.h for the
    // environment variables and the defaults.
    size_t maxRecursionDepth = 0;
    size_t maxMacroDepth     = 0;
    // Limit on the rounds of one loop under std::macro (`--max-macro-rounds`); 0: not given.
    size_t maxMacroRounds = 0;

    // `--commit-check all`: every commit asks every graph of the program it produces all the
    // questions of a commit, not only the graphs it re-encoded and the tier of the edit kind.
    bool commitChecksAll = false;
    // Editor analysis can omit the executable entry and supply unsaved module texts.
    bool requireEntry = true;
    // This run's modules are the ones linked into the image and registered through
    // registerStaticModule; a module file (.cmo or .cml) is refused. It is a property of this
    // context, so a dynamic context in the same process still loads modules.
    bool staticModulesOnly = false;
    std::function<std::optional<std::string>(const std::string &)> sourceOverride;

    std::string toString() const;
};

class Context : public std::enable_shared_from_this<Context> {
    /// The run's clock and the waits it holds. It belongs to the context and is destroyed with
    /// it, as the loop activities are: two contexts in one process are two clocks and two sets of
    /// waits, and a context's waits never see another's. Declared first so it is the last member
    /// destroyed; the destructor stops its driver before the frames and graphs go, because a
    /// callback that outlived them would be handed storage this context made.
    std::unique_ptr<camel::execute::ArrivalTable> arrivalTable_;
    /// The loop activities of the frames this context runs. The table belongs to the context and
    /// is destroyed with it; declared after the clock so that frames are gone before the clock
    /// that could wake on them. A pass execution scope enters and leaves this table, and every
    /// frame of the context reaches it through its graph record.
    std::unique_ptr<FrameActivities> frameActivities_;
    EntryConfig entryConfig_;
    error::DiagsConfig diagConfig_;

    /// The context-fixed part of a module's identity (see computeModuleIdentity): the entry
    /// directory, the module roots with the labels they name modules by, and the standard-library
    /// root the environment names. Normalised once, the first time an identity is computed, and
    /// read for every module after; a module's own path is the only path normalised per module.
    struct IdentityRoot {
        std::string root;
        std::string label;
        bool isStdlib = false;
    };
    struct IdentityPaths {
        bool ready = false;
        std::string entry;
        std::string stdlibEnv;
        std::vector<IdentityRoot> roots;
    };
    mutable IdentityPaths identityPaths_;

    module_ptr_t mainModule_;
    /// The modules loaded from a file, by the canonical path of that file. A module's import
    /// resolves in its own directory first (design principles 14.2), so two modules in different
    /// directories that import the same name are two different modules: the cache is keyed by
    /// the file a name resolved to, not by the name.
    std::unordered_map<std::string, module_ptr_t> modulesByPath_;
    /// Every module loaded so far, in load order, once each: the iteration order of
    /// `allUserModules` and `importedModules` cannot lose one of two same-named modules.
    std::vector<module_ptr_t> loadedModules_;
    /// The pointers in `loadedModules_`, so the same module is listed once.
    std::unordered_set<const module::Module *> loadedModulePtrs_;
    /// The type declarations being built right now, outermost first, across every module (see
    /// enterTypeDeclaration).
    std::vector<std::pair<const module::Module *, std::string>> typeDeclarations_;
    /// The type declarations found on a cycle (see markTypeCycle).
    std::set<std::pair<const module::Module *, std::string>> typeCycleMembers_;
    std::unordered_map<std::string, module_ptr_t> builtinModules_;
    /// See `loadingModuleName()`: empty when no module's `load` is running.
    std::string loadingModuleName_;

    std::unique_ptr<ExecutorManager> exeMgr_;
    std::unique_ptr<camel::runtime::GCGraphManager> runtimeGraphMgr_;
    /// The closure programs, by graph version and table; see closureProgramCache().
    std::unique_ptr<camel::runtime::ClosureProgramCache> closureProgramCache_;
    /// The facts of this context's frozen graphs (camel/facts/facts.h). The destructor gives the
    /// graphs back before this member is destroyed, so a graph's end is announced to a live store;
    /// a store that went first would leave the announcement with nothing to find, which is what
    /// `forgetGraph` is written for. The store is shared because a graph's last act can pin it
    /// from another thread while the context is being torn down.
    std::shared_ptr<camel::facts::Store> factsStore_;
    camel::runtime::GraphIdAllocator graphIds_;
    /// See definitions(). Created on first use.
    std::unique_ptr<camel::runtime::DefinitionStore> definitions_;
    /// See blockPrograms(). Created on first use.
    std::unique_ptr<camel::runtime::BlockPrograms> blockPrograms_;
    error::diagnostic_sink_ptr_t runtimeDiagSink_;
    error::runtime_error_reporter_ptr_t runtimeErrorReporter_;
    camel::source::source_context_ptr_t sourceContext_;
    std::unordered_map<std::string, void *>
        loadedDllHandles_; // .cmo path -> handle; keep DLLs loaded.
    std::optional<int> processExitCode_;
    std::function<void(camel::runtime::GCGraph *, slot_t)> entryResultHandler_;
    /// See setEntryResultDeclared.
    bool entryResultDeclared_ = true;
    /** Most recent reason a ".cmo found but failed to load" case occurred, used by ModuleNotFound
     * diagnostics. */
    mutable std::string lastCmoLoadError_;
    /// See setPassFact.
    std::unordered_map<std::string, std::shared_ptr<const void>> passFacts_;
    /// See setSemanticRecorder. Opaque: the semantic recorder's type is the compiler's.
    void *semanticRecorder_ = nullptr;
    /// The compiler's registry of the drafts its graph builders made, keyed by draft address.
    /// Opaque here: the compiler's GIR builder owns the type and creates it on first use. Declared
    /// before the exports and the builder sessions so that it is destroyed after both: a graph an
    /// export still names, or a builder the sessions release, is unregistered while the registry
    /// still exists.
    std::shared_ptr<void> draftOwners_;
    /// The container images the programs this context compiles share (see unitCacheImages).
    /// Opaque here: the compiler's unit cache owns the type. Declared before the exports and the
    /// builder sessions so that the builders, which refer to the images, are destroyed first.
    std::shared_ptr<void> unitCacheImages_;
    /// The exported entities of the program this context is building (see programExports).
    /// Declared before the builder session so that the builder, which refers to it, is
    /// destroyed first.
    std::unique_ptr<module::ProgramExports> programExports_;
    /// See graphBuildSession.
    std::shared_ptr<void> graphBuildSession_;
    /// See programBuildSessions.
    std::vector<std::shared_ptr<void>> programBuildSessions_;
    /// See genericRuleTemplates.
    std::shared_ptr<void> genericRuleTemplates_;
    /// See libraryState. Declared after the graph manager, so what a library keeps (a watch over
    /// the graphs the manager frees, for one) ends before the manager does.
    std::mutex libraryStateMutex_;
    std::unordered_map<std::string, std::shared_ptr<void>> libraryState_;
    /// The lookup of a module name: the one order it is searched in, what counts as a module file,
    /// and the directory listings that answer it (include/camel/core/context/module_resolver.h).
    /// It is built from the entry directory and the module roots of this context, and re-rooting a
    /// context drops its listings.
    ModuleResolver resolver_;

    std::optional<module_ptr_t> getBuiltinModule(const std::string &name);
    /// The module names an import spelling stands for, in the order they are looked up. The
    /// grammar allows a relative prefix before a dotted name (`.`/`..`/`...`; see
    /// docs/reference/program.cn.md 5): its dots drop that many components from the
    /// importing module's own name, so the names returned here are resolved names, never the
    /// spelling itself (design principles 14.2: an import names a module, not a path). `problem`
    /// is set instead when the prefix drops more components than the name has; no candidate and
    /// no directory lookup exists then.
    std::vector<std::string> getModuleNameCandidates(
        const std::string &currentModule, const std::string &rawImportName, std::string &problem);
    /// The resolved name a relative spelling stands for (`..lib` in `a.b` is `lib`), or empty and
    /// `problem` set when it drops more components than `currentModule` has.
    std::string resolveRelativeModuleName(
        const std::string &currentModule, const std::string &importName, std::string &problem);
    /// Resolve a module name in the order of design principles 14.2, through the one lookup: the
    /// importing module's own directory, then the module roots (`-I` in the order given,
    /// `CAMEL_PACKAGES`), then the standard library. An empty `importerDir` means the entry
    /// program, whose own directory is `entryDir`.
    std::pair<std::string, bool>
    resolveModulePath(const std::string &moduleName, const std::string &importerDir);
    /// The directory of the importing module: the directory of the file it was loaded from, or
    /// the entry file's directory for the entry program and for a program-level import (a pass
    /// library, a definition).
    std::string importerDirectory(const module::Module *importer) const;
    /// The module already loaded from the file `path`, if any: the import cache is keyed by the
    /// file a name resolved to, so two modules that resolved to different files are two modules
    /// even when they have the same name.
    module_ptr_t moduleAtPath(const std::string &path) const;
    /// The context-fixed paths of an identity, normalised once (see identityPaths_).
    const IdentityPaths &identityPaths() const;
    /// Spells `module`'s identity from its path and `identityPaths()`: the one place the
    /// root-relative name is formed (`@stdlib/`, `@entry/`, `@<root>/`, `@file/`, `@builtin/`).
    std::string computeModuleIdentity(const module::Module &module) const;
    /// Gives `module` its identity if it has none yet: at registration (acceptModule, the prelude,
    /// the main module) or, for a module that never went through those, on the first ask from
    /// moduleIdentity. The identity lives on the module (Module::identity) and is computed at most
    /// once per module.
    void ensureModuleIdentity(const module::Module &module) const;
    /// Register the module a name resolved to and finish loading it (a `.cmo` as a dynamic
    /// library). Null when there is none. `resolvedPath` is the file the lookup found, which for
    /// a `.cmo` with declarations beside it is not `module->path()`.
    module_ptr_t acceptModule(
        module_ptr_t module, const std::string &resolvedPath, const std::string &importName);
    /// Load the module at a path that was resolved for it (a `.cmo` as a dynamic library, any
    /// other file as source). Kept apart from the lookup so a caller can name the directory the
    /// path was found in.
    module_ptr_t loadModuleFrom(const std::string &moduleName, const std::string &path, bool isCmo);

  public:
    /// Register a module whose code is linked into this image: the same accept-and-publish path a
    /// dynamically loaded module takes, without reading a declaration file beside it. The module
    /// entry is `camel/core/module/dynamic.h`'s `registerStaticModule`.
    module_ptr_t acceptStaticModule(module_ptr_t module, const std::string &importName) {
        return acceptModule(std::move(module), "", importName);
    }
    /// The prelude's declaration file (`prelude.cml` of a module root) is the one source
    /// of the built-in signatures, so it is read with every program: a file that does not parse
    /// fails the compile with its own diagnostics, located in that file. Read once. A tree without
    /// the file (a tool run without a standard library) has nothing to read.
    /// Answers the path of the file when it has errors (they are in the context's module list),
    /// and the empty string otherwise.
    std::string checkPreludeDeclarations();
    /// The module of the prelude's declaration file once it was read, else null: a dependency of
    /// every program.
    module_ptr_t preludeModule() const { return preludeModule_; }
    /// The resolved parameter types of a core tag (one the kernel declares, with no module),
    /// stored once while this context's prelude is built; null when none was stored.
    const std::vector<camel::core::tag::ParamType> *coreTagParameterTypes(uint32_t tagId) const;
    /// Stores the resolved parameter types of a core tag while the prelude is built.
    void setCoreTagParameterTypes(uint32_t tagId, std::vector<camel::core::tag::ParamType> types);
    /// The resolved type of parameter `index` of `tagId` as a use in `importer` reads it. The
    /// declaration module is reached along the importer's own declaration, the ambient prelude,
    /// or a direct import; the context's module list is never searched. Null when no result was
    /// stored. A core tag in a context without a prelude is Unresolved: no module fills it in.
    const camel::core::tag::ParamType *
    tagParamType(const module::Module &importer, uint32_t tagId, size_t index) const;
    /// A declaration of the prelude names the built-in rule `rule` and writes its signature. The
    /// claims are applied once the whole file is read: a rule that exactly one declaration names
    /// gets that declaration's signature for the parameters of its calls (an overload set, or a
    /// family covered by several declarations, gets none of them).
    void claimBuiltinSignature(
        const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule,
        camel::core::type::FunctionType *signature);
    /// The same claim from a source: the declaration's signature is asked of `source` when the
    /// claim is grafted and the rule is first asked its grafted signature, never before.
    void claimBuiltinSignature(
        const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule,
        camel::core::type::DeclaredSignatureSource source);
    /// The type rule of an operator, as this context's own modules declare it. A rule's signature
    /// names the types the declarations of this context wrote -- a `Range` is the `Range` this
    /// context's prelude declared -- so the rule belongs to the context and goes with it. Two
    /// contexts of one process therefore answer with their own rules, and a rule is never read
    /// here after the context that wrote it is gone: the object that registers one is a group this
    /// context's module holds.
    void registerResolver(
        const std::string &uri, const std::shared_ptr<camel::core::type::FuncTypeResolver> &rule);
    /// The rule registered for the operator with this URI, or null when this context has none: a
    /// reader says so rather than dereferencing nothing.
    std::shared_ptr<camel::core::type::FuncTypeResolver> resolverOf(const std::string &uri) const;

  private:
    bool preludeChecked_ = false;
    std::string preludeProblem_;
    module_ptr_t preludeModule_;
    /// The resolved parameter types of the core tags, by tag id, written while the prelude is
    /// built (see tagParamType).
    std::map<uint32_t, std::vector<camel::core::tag::ParamType>> coreTagParameterTypes_;
    std::vector<std::pair<
        std::shared_ptr<camel::core::type::FuncTypeResolver>,
        std::vector<camel::core::type::DeclaredSignatureSource>>>
        builtinClaims_;
    /// The rules this context's modules hold, by the URI of the operator each one answers
    /// (registerResolver). Read through resolverOf, never through the process's operator table:
    /// what the table keeps is what an operator is and what implements it, not what its calls are
    /// typed as here.
    std::unordered_map<std::string, std::shared_ptr<camel::core::type::FuncTypeResolver>>
        resolvers_;

    Context(const EntryConfig &entryConf, const error::DiagsConfig &diagConf);

  public:
    ~Context();

    static context_ptr_t create(
        const EntryConfig &entryConf       = EntryConfig(),
        const error::DiagsConfig &diagConf = error::DiagsConfig());

    /**
     * A handle to this context that does not keep it alive.
     *
     * The context owns the modules, the executor manager and the builders it made, and those
     * objects refer back to it (a module registers its executors and compiles its programs on the
     * context it belongs to, and a pass compiles on the context whose graph it is rewriting). The
     * reference they hold must not be an owning one: a context whose own members hold it is kept
     * alive by itself, never reaches its destructor, and a context that is not the last one of the
     * process is then never destroyed -- neither the allocator registration it gives back nor the
     * deferred releases it drains ever happen, and a run that builds a context per iteration keeps
     * every one of them. A caller that holds an owning `context_ptr_t` passes `handle()` to what
     * the context will own, and the object that receives it must not outlive the context (design
     * principles 3.5: how the registration of an object root set is held is implementation, not
     * semantics).
     */
    context_ptr_t handle() const;

    /**
     * `handle()` of `context`, for the constructors of the objects the context owns.
     *
     * The conversion belongs in the constructor of the object that keeps the reference, and not
     * at the places that build one: they hand on an owning `context_ptr_t` from `Context::create`
     * or from another object of the same context, so a construction site added later cannot
     * forget the rule. A null context stays null.
     */
    static context_ptr_t handleOf(const context_ptr_t &context) {
        return context ? context->handle() : context_ptr_t{};
    }

    /// The table of loop activities of the frames this context runs. It is the context's own:
    /// another context in the same process has another table, so one context's pass execution
    /// scope never drops the other's activities. A frame reaches this table through the graph
    /// record its pool or active-frame store fills when acquiring the frame.
    FrameActivities &frameActivities() { return *frameActivities_; }

    /// This context's clock and arrival table. Every wait and every `now()` of the run reads this
    /// table; another context's run has another.
    camel::execute::ArrivalTable &arrivalTable() { return *arrivalTable_; }
    const camel::execute::ArrivalTable &arrivalTable() const { return *arrivalTable_; }

    bool requireEntry() const { return entryConfig_.requireEntry; }
    /// The command that does not execute the program (an inspection or a translation pass)
    /// lifts the entry requirement after the context is created, before the program is built.
    void setRequireEntry(bool value) { entryConfig_.requireEntry = value; }
    /// The modules this run may use are registered through registerStaticModule; module files are
    /// refused. The default dynamic context keeps loading `.cmo` and `.cml` as before.
    bool staticModulesOnly() const { return entryConfig_.staticModulesOnly; }
    std::optional<std::string> sourceOverride(const std::string &path) const {
        return entryConfig_.sourceOverride ? entryConfig_.sourceOverride(path) : std::nullopt;
    }
    const std::string &entryDir() const { return entryConfig_.entryDir; }
    /// The canonical identity of a loaded module: its resolved path relative to the root it was
    /// found under, with that root named (`@entry/`, `@stdlib/`, `@<root>/`, `@builtin/`), never
    /// an absolute host path. Two modules of the same name under different roots have different
    /// identities; one module reached through different importers has one identity. The root name
    /// is the root directory's name, with `#n` added after the first root of a repeated name in
    /// search order, and `@stdlib` is the standard-library root (also where `CAMEL_STD_LIB`
    /// points). A module with no path is a built-in and is named by its module name. The identity
    /// is computed once, when the module is registered (a module that never went through
    /// registration gets it on the first ask), and kept on the module (Module::identity): every
    /// later read returns that name and does no path work.
    std::string moduleIdentity(const module::Module &module) const;
    /// The entry program's own file, as the host named it; empty when the program was not read from
    /// a file. The entry module's name is this file's name without its extension, which is the name
    /// the program's own declarations are written under.
    const std::string &entryFile() const { return entryConfig_.entryFile; }
    /// The roots a module is looked for under, in order. A pass declaration is a module
    /// declaration, so the pipeline finds `std.cml`, `onnx.cml`, ... here.
    const std::vector<std::string> &searchPaths() const { return entryConfig_.searchPaths; }
    /// Replace the module roots, and drop what the lookup remembered about the directories of the
    /// old ones: a directory listing answers a question about one root list, so a context that is
    /// re-rooted cannot be answered out of a listing another root list produced. A host that
    /// serves more than one program from one context (the Python binding's `load`, which adds a
    /// directory per call) re-roots it here rather than keeping a context whose roots are the ones
    /// of its first call.
    void setModuleSearchPaths(std::vector<std::string> roots);
    size_t maxThreads() const { return entryConfig_.maxThreads; }
    /// The threads the run may use: `maxThreads()` when `-t` gave one, else the hardware
    /// concurrency. The value of record for every pool of the run.
    size_t threadLimit() const;
    size_t maxRecursionDepth() const { return entryConfig_.maxRecursionDepth; }
    size_t maxMacroDepth() const { return entryConfig_.maxMacroDepth; }
    size_t maxMacroRounds() const { return entryConfig_.maxMacroRounds; }
    /// Whether a commit asks every graph of the program every question (`--commit-check all`).
    bool commitChecksAll() const { return entryConfig_.commitChecksAll; }
    error::DiagsConfig diagConfig() const { return diagConfig_; }
    module_ptr_t mainModule() const { return mainModule_; }
    error::diagnostics_ptr_t rtmDiags() const { return runtimeDiagSink_; }
    error::diagnostic_sink_ptr_t runtimeDiagSink() const { return runtimeDiagSink_; }
    error::runtime_error_reporter_ptr_t runtimeErrorReporter() const {
        return runtimeErrorReporter_;
    }
    camel::source::source_context_ptr_t sourceContext() const { return sourceContext_; }
    /// The program the entry module's load made (camel/runtime/program.h): the front end encodes
    /// the main module's graphs into it the first time it is asked for. It is the starting value
    /// of a pipeline and is never replaced: a rewrite or a pass that follows returns a program of
    /// its own and nothing publishes it here.
    const camel::runtime::Program *entryProgram();
    /// The entry program when the context has one already, without loading it: null while the
    /// entry module is still being compiled, and in a context that never loads one.
    const camel::runtime::Program *entryProgramIfLoaded() const;
    /// Encodes the main module's graphs into the program `entryProgram` hands out.
    const camel::runtime::Program *loadEntryProgram();
    /// A new, empty Program owned by the context, for whoever builds one.
    camel::runtime::Program *reserveProgram();
    /// A new, empty Program for the closure of one function value: not rooted by the context or
    /// the manager. The graph version that is the closure's root traces it, and the context's
    /// closure cache keeps the pair (graph version, table) that names it (program.h,
    /// closureProgramFor).
    camel::runtime::Program *reserveClosureProgram();
    /// The closure programs of this context, one per (graph version, table) pair. The cache and
    /// its lock belong to the context; it holds a watch over the graphs this context frees so an
    /// entry keyed by a graph's address ends with that graph.
    camel::runtime::ClosureProgramCache &closureProgramCache();
    /// See GCGraphManager::trackDetached / releaseDetached.
    void trackDetachedRuntimeProgram(const camel::runtime::Program *program);
    void releaseDetachedRuntimeGraphs();
    /// See GCGraphManager::settle / rootForRun / enterRun / release.
    void settleRuntimeGraphs(const camel::runtime::Program *keep = nullptr);
    /// A watch over the graphs this context frees: a cache keyed by a graph's address holds one and
    /// drops its entries for the graphs it is told ended (camel/runtime/graph.h,
    /// `FreedGraphWatch`).
    std::unique_ptr<camel::runtime::FreedGraphWatch> watchFreedGraphs();
    /// See GCGraphManager::collect.
    void collectRuntimeGraphs();
    void rootProgramForRun(const camel::runtime::Program *program);
    void unrootProgramForRun(const camel::runtime::Program *program);
    void enterRun();
    void leaveRun();
    /// See GCGraphManager::noteUnbound: a graph a rewrite encoded and has not bound in a
    /// program yet, which the collector frees once the pass is over if nothing binds it.
    void noteUnboundRuntimeGraph(camel::runtime::GCGraph *graph);
    /// The newest published (finished) program of the context that holds this graph (see
    /// GCGraphManager::programOf), nullptr when none does. The graph is named by its identity,
    /// not by a representation: a reader holding a `const graph::Graph *` -- a callee, a fact's
    /// anchor, a pass's root -- asks here without knowing which representation it has, and a
    /// draft answers nullptr. A graph in both a committed program and an active draft answers the
    /// committed one; `makeProgram` publishes a finished runtime satellite the same way.
    const camel::runtime::Program *programOfRuntimeGraph(const camel::graph::Graph &graph) const;
    /// The program the facts store resolves a graph in: like `programOfRuntimeGraph`, and also a
    /// finished, read-only encoded transform group's program or closure program that is not
    /// committed. A draft and a session's working copy are not answers; a graph a working copy
    /// shares with a committed program still answers the committed one. When the value's own table
    /// (`Function::envTable`) is given, a program whose tables hold that very table is preferred:
    /// every program owns its own table set, so the table answers the program the value was made
    /// in -- a published program first, then a facts-visible one (a closure, the program a pass
    /// runs on while it runs). Without such a program the graph-only answer is used; and when no
    /// program holds the graph, a runtime graph's closure program is built for the pair (its graph
    /// and table) and is the answer, so a value whose program is gone -- a transform's value over a
    /// graph its group's program no longer keeps -- still reads its names (`closureProgramFor`).
    /// `buildClosure` is false for the lookup a closure build itself makes, which must not build a
    /// second closure for the pair it is building.
    const camel::runtime::Program *programOfRuntimeGraphForFacts(
        const camel::graph::Graph &graph, const camel::runtime::EnvTable *valueTable = nullptr,
        bool buildClosure = true) const;
    /// The program that attached the environment table set `valueTable` is in
    /// (`Program::setEnvTables`), or nullptr when no program did or it has been freed. A table
    /// names no program of its own: the graph manager records the program that attached its set,
    /// and this is the reader for a caller holding the table only (the table a definition library
    /// was built with, a value's table).
    const camel::runtime::Program *
    programOfEnvTable(const camel::runtime::EnvTable *valueTable) const;
    /// Marks a finished, read-only program (an encoded transform group's or a closure's) readable
    /// to the facts store (see GCGraphManager::noteFactsProgram); it is not published.
    void noteFactsRuntimeProgram(const camel::runtime::Program *program);
    /// Takes the facts-readable mark back when the program is finished as a source of facts (see
    /// GCGraphManager::forgetFactsProgram): a pass registers its closure program and forgets it
    /// when the pass is over, so the facts-visible registry has the same length before and after.
    void forgetFactsRuntimeProgram(const camel::runtime::Program *program);
    /// Makes a finished program an answer to `programOfRuntimeGraph` and
    /// `forEachRuntimeProgram`; see GCGraphManager::publish. A program is published once, when
    /// its tables, graphs and root are complete, and is read-only from then on.
    void publishRuntimeProgram(const camel::runtime::Program *program);
    /// Visits every published program the context's graph space holds, newest first (see
    /// GCGraphManager::forEachProgram). A reader that holds a graph only as a `GraphView` -- the
    /// debugger, a dump -- finds the program that holds it here. Nothing is returned: the sweep
    /// frees a program, so the visit is the whole answer.
    void
    forEachRuntimeProgram(const std::function<void(const camel::runtime::Program &)> &visit) const;
    /// See GCGraphManager::pin: programs the core keeps for the context's lifetime (the
    /// definition graphs of operators) and programs a holder keeps outside the heap for as long
    /// as it holds them (a draft group's, see camel/runtime/draft_session.h#GraphDraftGroup).
    void pinRuntimeProgram(const camel::runtime::Program *program);
    /// See GCGraphManager::unpin: the holder is done with a program it pinned.
    void unpinRuntimeProgram(const camel::runtime::Program *program);
    /// The allocator of the program's GraphIds (camel/core/graph_id.h): every graph the
    /// front end builds and every graph a rewrite creates takes its id from here.
    camel::runtime::GraphIdAllocator &graphIds() { return graphIds_; }
    /// The facts of this context's frozen graphs (camel/facts/facts.h): one store for the whole
    /// context, keyed by the graph as a value, made here rather than by whoever asks first so that
    /// the graph manager can tell it about every graph the context makes. A graph's facts end with
    /// the graph (`forgetGraph`), not with the store.
    camel::facts::Store &factsStore();
    /// The same store, through a context a caller holds only for reading: a fact store is a cache,
    /// and asking it changes nothing the context is. A reader that has the program and nothing else
    /// (a printer, a query) asks it this way.
    camel::facts::Store &factsStore() const { return const_cast<Context *>(this)->factsStore(); }
    /// The definition graphs of operators built in this context (camel/runtime/definitions.h):
    /// their libraries are compiled the first time a definition is asked for, and their
    /// graphs kept (pinned) for as long as the context.
    camel::runtime::DefinitionStore &definitions();
    /// The programs the bodies of blocks compiled to, in this context (camel/runtime/
    /// block_programs.h): registered when a block is compiled, pinned here so they outlive the
    /// module, and read by the block's operator when it runs.
    camel::runtime::BlockPrograms &blockPrograms();
    const ExecutorManager &execMgr() const { return *exeMgr_; }

    /// Sets the entry module and gives it its identity, which is computed once here (an entry
    /// module is not passed through acceptModule).
    void setMainModule(module_ptr_t module);

    // ---- Type declarations in progress (design principles 14.1) ----------------------------
    // Modules may import each other's types (10.1). A type declaration of one module that
    // needs a type of another module compiles that module's types in the middle of its own
    // declaration; when that module needs, in turn, the type being declared, the types form a
    // cycle across the modules. Each module has its own construction-tree builder, so the
    // declarations in progress are kept here, where all of them see them.
    /// Records that the type `name` of `mod` is being declared (until the matching leave).
    void enterTypeDeclaration(const module::Module *mod, const std::string &name) {
        typeDeclarations_.emplace_back(mod, name);
    }
    void leaveTypeDeclaration() { typeDeclarations_.pop_back(); }
    /// The declarations in progress, outermost first.
    const std::vector<std::pair<const module::Module *, std::string>> &
    typeDeclarationsInProgress() const {
        return typeDeclarations_;
    }
    /// Remembers the members of a cycle that was reported, so that the failures that follow
    /// from it (in the other modules of the cycle) are not reported again.
    void markTypeCycle(const module::Module *mod, const std::string &name) {
        typeCycleMembers_.emplace(mod, name);
    }
    bool onReportedTypeCycle(const module::Module *mod, const std::string &name) const {
        return typeCycleMembers_.contains({mod, name});
    }

    // ---- Tags written in the program (design principles 9.2, 9.6) ----------------------------

    /// Returns main module plus all UserDefinedModules loaded so far (excluding builtin), once
    /// each even when two of them have the same name.
    std::vector<module_ptr_t> allUserModules() const;

    /// The built-in module and every module imported so far, sorted by name.
    std::vector<module_ptr_t> importedModules() const;

    /// Dump diagnostics from main and all imported modules that have errors; json=true for JSON
    /// format. `wrapInArray` is `Diagnostics::dump`'s: with false (JSON only) the objects are
    /// written without the surrounding `[` and `]`, so a caller that is itself writing a JSON
    /// object can nest them.
    void dumpAllModuleDiagnostics(std::ostream &os, bool json, bool wrapInArray = true) const;

    /// Dump the diagnostics of those of `modules` that have errors, in the order given, with
    /// the rendering and the `[imported by ...]` lines of `dumpAllModuleDiagnostics`. A caller
    /// that already decided which modules its command is about (a program's import closure and
    /// not a pass library, `tools/camel-cli/module_failures.h`) prints those and does not
    /// re-implement the rendering; `dumpAllModuleDiagnostics` is this over every user module.
    void dumpModuleDiagnostics(
        std::ostream &os, bool json, bool wrapInArray,
        const std::vector<module_ptr_t> &modules) const;

    /// Dump the Warn-level diagnostics of the user modules that compiled without an error (the
    /// modules with errors show theirs through dumpAllModuleDiagnostics). Text: one line per
    /// warning; JSON: one array, the same objects as the error array. Nothing is written when
    /// there is no warning. Returns the number of warnings written. `extra` are warnings that
    /// belong to no module (about the command line), written after the modules' in the same
    /// form, so that JSON output stays one array.
    size_t dumpModuleWarnings(
        std::ostream &os, bool json,
        const std::vector<camel::core::error::Diagnostic> &extra = {}) const;

    /// The module whose `load` is running, if any. A module registers its executors while it
    /// loads, so this names the registration's owner: the name a protocol registered twice reports
    /// beside the one that registered it first.
    const std::string &loadingModuleName() const { return loadingModuleName_; }

    /// Names the context as loading `name` for the length of one module's `load`, and puts back
    /// the name it had when the scope ends -- a module's load may import another module, and the
    /// inner load's registrations belong to the inner module.
    class LoadingModuleScope {
      public:
        LoadingModuleScope(Context &context, std::string name);
        ~LoadingModuleScope();
        LoadingModuleScope(const LoadingModuleScope &)            = delete;
        LoadingModuleScope &operator=(const LoadingModuleScope &) = delete;

      private:
        Context &context_;
        std::string previous_;
    };

    void clearProcessExitCode() { processExitCode_.reset(); }
    /** The program ended itself with `exit(code)` (camel/core/process_exit.h). */
    void setProcessExitCode(int code) { processExitCode_ = code; }
    /** Every scheduling pass reports the value the entry graph returned here. That value is
     * `main`'s own and gives no exit code (design principles 10.6); the one exception is an
     * unhandled error value, which ends the program non-zero. */
    void captureProcessExitCode(camel::runtime::GCGraph *graph, slot_t result);
    /**
     * Who else wants the value the entry graph returned (camel/execute/entry_args.h writes it
     * to a file on request). Called from captureProcessExitCode, while the value is live.
     */
    using EntryResultHandler = std::function<void(camel::runtime::GCGraph *, slot_t)>;
    void setEntryResultHandler(EntryResultHandler handler) {
        entryResultHandler_ = std::move(handler);
    }
    /**
     * Whether the entry function declares its return type. The value of `main` is a function's
     * value either way; the declaration decides only whether the driver may write it out
     * (design principles 10.6). The front end that knows the declaration says so here; without a
     * word from it the value counts.
     */
    void setEntryResultDeclared(bool declared) { entryResultDeclared_ = declared; }
    bool entryResultDeclared() const { return entryResultDeclared_; }
    int processExitCodeOr(int fallback = 0) const { return processExitCode_.value_or(fallback); }

    /**
     * A fact a pass leaves for the passes that run after it on this context: something it
     * decided that the graph it hands on does not show (why a call is still a call). The key
     * names the fact and fixes the type of the value; the header that declares the key declares
     * the type and the typed accessors (camel/passes/opt/config.h: the growth budget).
     * A later pass reads a fact to explain what it finds, never to decide what a program means.
     */
    void setPassFact(const std::string &key, std::shared_ptr<const void> value) {
        passFacts_[key] = std::move(value);
    }
    std::shared_ptr<const void> passFact(const std::string &key) const {
        const auto it = passFacts_.find(key);
        return it == passFacts_.end() ? nullptr : it->second;
    }

    /**
     * Who is told what the builders learn about the names and types of the modules compiled on
     * this context. Opaque here: the interface is the semantic recorder's and the compilers that
     * install one own it, so the runtime side carries the handle without naming its type (the
     * reader that has it casts it back). Null, the default, for a compilation that only wants the
     * graph. Not owned: it must outlive the compilations.
     */
    void setSemanticRecorder(void *recorder) { semanticRecorder_ = recorder; }
    void *semanticRecorder() const { return semanticRecorder_; }

    /**
     * The registry of the compile-time drafts built on this context, shared by the graph builder
     * of its program and by the builders of the programs its modules compile of their own. Opaque
     * here: the compiler's GIR builder owns the type and creates it on first use. It is declared
     * before the program's exports and builder sessions, so it outlives every graph they hold.
     */
    std::shared_ptr<void> &draftOwners() { return draftOwners_; }
    const std::shared_ptr<void> &draftOwners() const { return draftOwners_; }

    /**
     * The graph builder of the program compiled on this context: one for all of its modules,
     * which build their functions and their top-level values into one `__root__` graph
     * (design principles 14.1). Opaque here: the compiler's GIR builder owns it and creates it
     * on first use; the runtime side only carries the handle.
     */
    std::shared_ptr<void> &graphBuildSession() { return graphBuildSession_; }

    /**
     * The graph builders of the programs a module compiled of its own (a pass module), one per
     * entry function. They own the modules and graphs they made, as the graph build session does,
     * and the context keeps them for as long as it keeps that session (`~Context` releases both).
     * Opaque here: the compiler's GIR builder owns them.
     */
    std::vector<std::shared_ptr<void>> &programBuildSessions() { return programBuildSessions_; }

    /**
     * The containers this context has read, one image per source, shared by the graph builders of
     * every program it compiles (`camel/compile/cache/unit_cache.h`, `UnitCacheImages`): a unit
     * another program of the same context wrote is read again, and two contexts share nothing.
     * Opaque here: the unit cache owns the type and creates it on first use.
     */
    std::shared_ptr<void> &unitCacheImages() { return unitCacheImages_; }

    /**
     * The templates of the generic rules this context has compiled, and the instances made from
     * them: one table per context, indexed by the id a rule value keeps (`ruleId - 1`), so that a
     * rule value holds an id rather than a pointer and an instance is made once. Opaque here: the
     * table's type belongs to camel/compile/gir/rule_templates.h, which creates it on first use.
     */
    std::shared_ptr<void> &genericRuleTemplates() { return genericRuleTemplates_; }

    /**
     * What a library keeps for the life of this context, under a key the library chooses (its own
     * name and the table's: `rewrite.compiled_rules`). One slot per key, empty until the library
     * puts its table in it; the type of the table is the library's and is opaque here. A table that
     * refers to graphs by address holds no program (`ProgramHold`) and learns of the graphs the
     * manager frees through `watchFreedGraphs`: a cache that roots what it caches keeps itself
     * alive. The slot is destroyed with the context, before the manager.
     */
    std::shared_ptr<void> &libraryState(const std::string &key) {
        std::lock_guard lock(libraryStateMutex_);
        return libraryState_[key];
    }

    /**
     * The exported entities of the program compiled on this context: the names each module
     * declares for this program, with the graphs this program built (design principles 14.1;
     * one table per program, task). The graph builder of the context's program shares this
     * table; a program of its own (a pass compiled by compileAsProgram) has one of its own, so
     * the same module can be declared in both without either seeing the other's graphs.
     *
     * Created on first use. Readers that are not the graph builder (the semantic analysis, an
     * operator's definition lookup) read it here.
     */
    camel::core::module::ProgramExports &programExports();

    /** Called by loadCmoModule to retain a loaded .cmo handle and prevent unloading. */
    void addLoadedDll(const std::string &path, void *handle) { loadedDllHandles_[path] = handle; }

    module_ptr_t
    importModule(const std::string &rawModuleName, const module::Module *importer = nullptr);
    /// Whether a file for the module is found on the search paths, whether or not it can be
    /// loaded: what tells a name with no module behind it from a module that is there and cannot
    /// be used.
    bool moduleFileExists(const std::string &moduleName);
    /// The file the module name resolves to, asked from the entry program: the one lookup the
    /// loader uses (`ModuleResolver`), so a caller that has a name and wants the file it stands for
    /// does not look the name up a second way. Empty when the name resolves to no file. A `.cmo` is
    /// answered as the `.cmo`: what the name stands for is that file, and the `.cml` beside it is
    /// its declaration module (design principles 9.4).
    std::string getModulePath(const std::string &moduleName);
};

} // namespace camel::core::context
