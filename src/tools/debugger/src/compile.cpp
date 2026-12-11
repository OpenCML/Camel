// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "compile.h"
#include "camel/compile/windows_parser_guard.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/global_config.h"
#include "camel/core/module/userdef.h"
#include "camel/parse/parse.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"
#include "core/module/userdef_internal.h"
#include "gir_json.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
namespace mm = camel::core::mm;

using namespace camel::core::error;
using namespace camel::parse;
using namespace camel::core::context;
using namespace camel::core::module;

namespace debugger {

namespace {

/// How a compilation behaves while the debugger collects it. The debugger compiles the same
/// sources the command line does, so it must collect the same errors and stop in the same place:
/// what is compiled here includes modules compiled while the session runs (a pass library is
/// compiled when a pass name is resolved), and a limit of its own would let the debugger stop on a
/// diagnostic the command line records and goes on past.
DiagsConfig compileDiagsConfig() {
    return DiagsConfig{
        .total_limit         = -1,
        .per_severity_limits = {{Severity::Error, kDefaultMaxErrors - 1}},
    };
}

/// A program's first run-time error is its last: the fault ends the run, as it does on the command
/// line, whichever compile limit was asked for.
DiagsConfig runtimeDiagsConfig() {
    return DiagsConfig{.total_limit = -1, .per_severity_limits = {{Severity::Error, 0}}};
}

} // namespace

CompilationState createCompilationStateForPath(const std::string &path) {
    fs::path entryPath(path);
    std::string entryDir = fs::absolute(entryPath).parent_path().string();
    auto searchPaths     = camel::utils::buildModuleSearchPaths(entryDir);

    const DiagsConfig compileDiags = compileDiagsConfig();
    auto ctx                       = Context::create(
        EntryConfig{.entryDir = entryDir, .entryFile = path, .searchPaths = std::move(searchPaths)},
        compileDiags);
    // The compile sinks are the ones the command line compiles with; the run-time sink stops at
    // its first error like the command line's.
    ctx->runtimeDiagSink()->setConfig(runtimeDiagsConfig());
    GlobalConfig::SetInspectionMode(true);
    // The entry module is named by its file (design principles 10.2), as in the CLI.
    const std::string entryModuleName = camel::utils::moduleNameOfFile(path);
    auto diagnostics = std::make_shared<Diagnostics>(entryModuleName, path, ctx->sourceContext());
    diagnostics->setConfig(compileDiags);
    auto parser = std::make_shared<CamelParser>(diagnostics);
    parser->setSourceContext(ctx->sourceContext());
    auto mainModule = std::make_shared<UserDefinedModule>(entryModuleName, path, ctx, parser);
    ctx->setMainModule(mainModule);
    (void)mm::autoSpace();
    (void)mm::metaSpace();
    (void)mm::permSpace();
    return {ctx, parser, mainModule};
}

namespace {

std::pair<std::string, std::string> getGirJsonFromCurrentState(const std::string &graphId) {
    auto &st = getState();
    if (!st.ctx)
        return {"", "run first"};
    if (!st.mainModule || !st.mainModule->loaded())
        return {"", "run first"};
    const auto graphOwner =
        camel::core::module::detail::UserDefinedModuleAccess::programGraph(*st.mainModule);
    const void *graph = graphOwner.get();
    if (!graph)
        return {"", "no graph"};
    return getGirJsonFromCompileGraph(graph, graphId);
}

std::pair<std::string, std::string>
getGirJsonByPath(const std::string &path, const std::string &graphId) {
    if (!fs::exists(path))
        return {"", "file not found"};
    std::ifstream file(path);
    if (!file.is_open())
        return {"", "cannot open file"};
    CompilationState state = createCompilationStateForPath(path);
    try {
        state.parser->parse(file);
        // A file that does not parse is a diagnostic against the module, not an exception out of
        // this query: compileForLoad records it on the module (camel/core/module/userdef.h), and
        // the answer below is the same one every other failed compile gets.
        camel::core::module::compileForLoad(state.mainModule, CompileStage::Done);
        if (!state.mainModule->loaded())
            return {"", "compile failed"};
        const auto graphOwner =
            camel::core::module::detail::UserDefinedModuleAccess::programGraph(
                *state.mainModule);
        const void *graph = graphOwner.get();
        if (!graph)
            return {"", "no graph"};
        return getGirJsonFromCompileGraph(graph, graphId);
    } catch (const std::exception &e) {
        return {"", std::string(e.what())};
    }
}

} // namespace

std::pair<std::string, std::string>
getGirJson(const std::string &path, const std::string &graphId) {
    // Prefer the run's own compile: graph ids and originIds only make sense within the
    // SourceContext of the compilation that produced the executed runtime graphs. A fresh
    // compile (byPath) would assign different ids on every call, breaking debugger matching.
    auto fromState = getGirJsonFromCurrentState(graphId);
    if (fromState.second.empty())
        return fromState;
    if (fromState.second != "run first")
        return fromState; // Run state exists but the graph lookup failed; surface the error.
    if (getState().hasFile())
        return getGirJsonByPath(getState().targetFile, graphId);
    if (!path.empty())
        return getGirJsonByPath(path, graphId);
    return fromState;
}

} // namespace debugger
