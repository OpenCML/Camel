// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The kernel's one door to the compiler for a module written in Camel.
 *
 * The kernel owns such a module (`UserDefinedModule`): its name, its diagnostics, the stage the
 * loading reached, and the graph it hands out. Reading that module's source, building its
 * construction tree and compiling it into a program is the compiler's business, and the compiler
 * is a layer *above* the kernel: `kernel/` includes neither `parse/` nor `compile/` (design
 * principles 10: a pass sees graphs, and what it is handed is a graph).
 *
 * So the kernel declares the steps and the compiler implements them, in one object registered
 * here when the library loads (`src/compile/src/module_source.cpp`). The kernel holds the slot and
 * calls through it. A build that links no compiler registers none: it loads the modules written in
 * C++ and reports a clear diagnostic when a module written in Camel is asked for.
 *
 * Nothing here names a parser, a tree or a graph. The front end's state travels as an opaque
 * handle (`std::shared_ptr<void>`) that only the loader interprets, and every answer the kernel
 * reads back is one of the kernel's own types.
 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "camel/core/error/diagnostics.h"
#include "camel/core/module/userdef.h"

namespace camel::runtime {
class Program;
}

namespace camel::core::module {

/// The steps of loading a module written in Camel, and the few questions the kernel asks of its
/// front end once they have run. Implemented beside the compiler and published in the compiler
/// service (`camel/core/module/compiler_service.h`); the kernel asks the service for it.
class SourceModuleLoader {
  public:
    virtual ~SourceModuleLoader() = default;

    /// What `attach` hands back: the front end's state, opaque, and the diagnostics the module
    /// reports into -- the ones a reader the caller handed over already had, or the ones the
    /// loader made for a module that had none.
    struct Attached {
        std::shared_ptr<void> frontEnd;
        camel::core::error::diagnostics_ptr_t diagnostics;
    };

    /// Gives `module` its front end: the reader of its source -- `source`, the reader the caller
    /// already made, handed over opaquely, or one made for the module when it is null -- the
    /// diagnostics it reports into, and whatever else reading the source will need. Called once,
    /// from the module's constructor.
    virtual Attached attach(UserDefinedModule &module, const std::shared_ptr<void> &source) = 0;

    /// Called once when the entry module of the context starts to compile, before any module the
    /// reading reaches is read: the program's build is under way from here, and what a module read
    /// during it may be declared from its record is decided from this moment on.
    virtual void beginEntryProgram(const Module &module) { (void)module; }

    /// Called when the module starts to compile as a program of its own (`compileAsProgram`) --
    /// the entry module or a library's -- and again when that compile returns. Such a program's
    /// build takes no body from a record (see `Builder::buildClosure`), so the modules its reading
    /// reaches are declared from their sources: a record whose functions are its facts does not
    /// declare them for a build that reads no body.
    virtual void beginProgramOfItsOwn(const Module &module) { (void)module; }
    virtual void endProgramOfItsOwn(const Module &module) { (void)module; }

    /// Reads the module's source into its parse tree. False when the file is not there or does
    /// not parse; the module's diagnostics say which.
    virtual bool readSource(UserDefinedModule &module) = 0;

    /// Builds the module's graph construction tree: what it declares, before any graph is built.
    /// False when a declaration is refused.
    virtual bool buildConstructionTree(UserDefinedModule &module) = 0;

    /// Declares the module into its program: its functions, its top-level values and its types
    /// become known there, and its exports readable, before any function body is built.
    virtual bool declare(UserDefinedModule &module) = 0;

    /// Whether `readSource` already declared the module from declarations its interface carries:
    /// the construction tree and the declaration then have nothing left to do, and the loading
    /// opens no phase row for either.
    virtual bool declaredBeforeParse(const UserDefinedModule &module) const {
        (void)module;
        return false;
    }

    /// Builds and links the closure of the module `module` -- its unit and the units it imports,
    /// on the graph builder of the context (one builder for every program of the context). With
    /// `callEntry` the root graph calls the program's entry (`main`, the module being the
    /// context's entry module); without it this is a library's build, no entry call (see
    /// `UserDefinedModule::compileAsLibrary`). Either way the program is the entry program: what
    /// it builds joins that program's assembly, which the context holds. The module is done when
    /// this returns true, having been handed the root graph through `setProgramGraph`.
    virtual bool buildClosure(UserDefinedModule &module, bool callEntry) = 0;

    /// Builds the module as a program of its own whose entry is `entryFunction` (see
    /// `UserDefinedModule::compileAsProgram`) on the context's builder: `root`, opaque, is the
    /// root graph it built, and `programAssembly`, opaque, is that program's assembly, which the
    /// caller holds and hands to `encodeProgram`.
    virtual UserDefinedModule::ProgramStatus compileProgram(
        UserDefinedModule &module, const std::string &entryFunction, std::string &problem,
        std::shared_ptr<void> &root, std::shared_ptr<void> &programAssembly,
        camel::core::type::FunctionType *expected) = 0;

    /// Resolves a host's call of the exported function `entryFunction` with arguments whose
    /// types are `argumentTypes` (see `UserDefinedModule::resolveHostCall`): `Built` with
    /// `instanceType` the concrete function type of the instance the types call for and
    /// `instanceKey` its compile-time instance key; `Failed` with the compile-time diagnostic
    /// (at the declaration, resolved against the module's file) handed back in `diagnostic`; and
    /// `NoSuchFunction` / `NotAFunction` as `compileProgram` reports them -- `NotAFunction`
    /// here for a name that is no type-parameter generic function, which the host calls as an
    /// ordinary function.
    virtual UserDefinedModule::ProgramStatus resolveHostCall(
        UserDefinedModule &module, const std::string &entryFunction,
        const std::vector<camel::core::type::Type *> &argumentTypes, std::string &problem,
        camel::core::type::FunctionType **instanceType, std::string *instanceKey,
        std::shared_ptr<const camel::core::error::Diagnostic> *diagnostic) = 0;

    /// The functions the module exports, in declaration order (see
    /// `UserDefinedModule::exportedFunctions`). Only the construction tree is read, so a module
    /// that is parsed answers even when it does not compile.
    virtual std::vector<UserDefinedModule::ExportedFunction>
    exportedFunctions(const UserDefinedModule &module) const = 0;

    /// Whether the module declares a top-level function `name`, exported or not.
    virtual bool
    declaresFunction(const UserDefinedModule &module, const std::string &name) const = 0;

    /// Where the tokens of the module's source are: null before the source is read, and for a
    /// module that has none.
    virtual const camel::core::error::TokenPositions *
    tokenPositions(const UserDefinedModule &module) const = 0;

    /// Writes the graphs reachable from `graph` -- a root graph this loader built -- into
    /// `program`, with `graph`'s runtime graph as its root. With `freshIds` those graphs take new
    /// ids from the module's context instead of keeping the compile graphs' own, so that one
    /// program never holds two graphs of one id (the definition graphs of operators; see
    /// `camel/compile/gir/encode.h`). `programAssembly` is the program's assembly
    /// (`Builder::ProgramAssembly` in the compiler; opaque here): the units the program holds,
    /// its root and its entry, which the encode reads -- the entry program's for the encode of
    /// the entry program, and the one `compileProgram` built for the encode of a program of its
    /// own. Every encode names its program this way.
    virtual void encodeProgram(
        const std::shared_ptr<void> &graph, UserDefinedModule &module,
        camel::runtime::Program &program, bool freshIds,
        const std::shared_ptr<void> &programAssembly) = 0;

    /// The graph of `module`'s exported function `name` that takes `params` ordinary parameters
    /// and no `with` parameter: the definition graph of an operator
    /// (`camel/runtime/definitions.h`). Null when the function has no such overload -- or is not
    /// one function at all, which the export table already answers for.
    virtual std::shared_ptr<void>
    definitionGraph(const module_ptr_t &module, const Reference &name, size_t params) = 0;
};

/// Whether the kernel's registrations are in place: true only after the kernel's table has been
/// walked, so a reader that sees true sees a filled registry. A host that installed nothing sees
/// false, and a module built then reports it instead of reading an empty registry. Uncalled by a
/// host that starts with its install entry.
bool kernelInstalled();

/// The provider a host hands over (`camel_install_compiler_provider`): a function that publishes
/// the compiler's service. The kernel calls it, under the load lock, the first time a loader is
/// wanted and there is no service. A host that hands none -- a closed program, a host that installs
/// only the kernel -- keeps loading the modules written in C++, and every module written in Camel
/// reports that this process has no compiler.
void setCompilerProvider(void (*provider)());

/// Publishes the compiler's service when a provider was handed and there is no service yet. True
/// when a loader is there afterwards. Idempotent: a caller that finds the service in place returns
/// without calling the provider.
bool installCompilerIfNeeded();

} // namespace camel::core::module