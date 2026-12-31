// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <sstream>

#include "cache_options.h"
#include "camel/compile/module_source.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/module/introspect.h"
#include "camel/core/module/userdef.h"
#include "camel/core/node_attrs.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/tags.h"
#include "camel/core/type.h"
#include "camel/execute/devices.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/limits.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass/snapshot.h"
#include "camel/execute/pass/warnings.h"
#include "camel/facts/core_kinds.h"
#include "camel/facts/facts.h"
#include "camel/facts/kind_registry.h"
#include "camel/facts/range.h"
#include "camel/init.h"
#include "camel/parse/ast/builder.h"
#include "camel/parse/entry.h"
#include "camel/parse/parse.h"
#include "camel/profile/profile.h"
#include "camel/runtime/canonical.h"
#include "camel/runtime/graph_limits.h"
#include "camel/runtime/install.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/operator_reuse.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/storage_reuse.h"
#include "camel/utils/big_stack_thread.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/log.h"
#include "camel/utils/memperf.h"
#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"
#include "check.h"
#include "check_module.h"
#include "command_line.h"
#include "config.h"
#include "cpu_report.h"
#include "crash_report.h"
#include "diag_limit.h"
#include "module_failures.h"
#include "src/kernel/profile/advanced/advanced_tracer.h"
#include "src/kernel/profile/core/trace.h"
#include "src/stdlib/std/gir/dot/graphviz.h"
#include "src/stdlib/std/stats/stats.h"
#include "src/stdlib/std/tns/topo_node_seq.h"
#include "src/tools/codegen/source/generator.h"
#include "timeit.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mm = camel::core::mm;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace std;
using namespace camel::core::error;
using namespace camel::parse;

namespace fs = std::filesystem;

using namespace CLI;

#define DEBUG_LEVEL -1

string targetFile = "";

namespace {

/// State of `--dump-after-each-pass <dir>`: one readable DOT (std::gir format, with the
/// origin/span/srcfile attributes of each node) and one GRAPH_STATS JSON per snapshot.
/// Snapshot 00 is the graph before the first pass; snapshot N is the output of the N-th pass
/// that returned a graph. Passes that consume the graph (scheduling and translation passes)
/// leave nothing to dump.
struct PassDumpState {
    fs::path dir;
    context_ptr_t ctx;
    size_t next = 0;
};

string passDumpStem(size_t index, const string &passName) {
    string safe;
    for (size_t i = 0; i < passName.size(); ++i) {
        const char c = passName[i];
        if (c == ':' && i + 1 < passName.size() && passName[i + 1] == ':') {
            safe += '.';
            ++i;
        } else if (isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-') {
            safe += c;
        } else {
            safe += '_';
        }
    }
    return std::format("{:02}_{}", index, safe);
}

void writePassDump(PassDumpState &state, const string &passName, camel::runtime::GCGraph *graph) {
    const string stem = passDumpStem(state.next++, passName);
    {
        std::ofstream dot(state.dir / (stem + ".gir.dot"), std::ios::binary);
        dot << dumpCompactRuntimeGraph(graph, state.ctx);
    }
    {
        std::ofstream stats(state.dir / (stem + ".stats.json"), std::ios::binary);
        stats << collectGraphStats(state.ctx, graph).toJson() << '\n';
    }
}

// The pass snapshot handler is the pipeline's own hook: it is told about the graph as the pass
// that made it holds it, before anything reads the graph, so the handle here is the
// implementation's and not the view's. What is done with it -- a dump, a statistics reading --
// goes through the reads those two already take.
void passDumpHandler(const char *passName, size_t, camel::runtime::GCGraph *graph, void *userData) {
    writePassDump(*static_cast<PassDumpState *>(userData), passName ? passName : "", graph);
}

} // namespace

namespace {

/// `text` as a JSON string literal: what `inspect --facts`'s readers parse.
std::string jsonText(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += c;
        }
    }
    return out + "\"";
}

/// One `FACT-KIND-ABSENT` line: the tool was asked for a kind by name and no store registers one
/// under that key. A key nobody registered and a table with no rows are different answers -- an
/// enumeration of the kinds that are registered never mentions the one that is not -- so the
/// absence is printed as its own line and fails the command instead of passing over it.
std::string factKindAbsent(std::string_view kind, std::string_view why) {
    return "FACT-KIND-ABSENT {\"kind\":" + jsonText(kind) + ",\"reason\":" + jsonText(why) + "}";
}

} // namespace

namespace phase = camel::utils::phase;

/// The whole of a `camel` command. main() is only the frame around it that the phase report
/// (camel/utils/phase_timer.h) needs: the report is written when everything this function
/// owns has been destroyed, so that the teardown of a run is a phase like the others.
namespace {

// `--diag-format json` writes one report per run. Each sink below has its own array to write --
// the compiler's diagnostics, the module warnings and the warnings a pass raises -- so in this
// format they write them into a buffer, and the guard joins those documents into the one array the
// stream carries when the run ends. A report with nothing in it is `[]` and not an empty stream,
// so a reader always parses a document. Text and short keep writing where they wrote.
std::ostream *passWarningOut = nullptr;

std::ostream &passWarningStream() {
    return passWarningOut != nullptr ? *passWarningOut : std::cerr;
}

class JsonReports {
  public:
    bool enabled = false;
    std::ostringstream buffer;

    ~JsonReports() {
        if (!enabled) {
            return;
        }
        const std::string text = buffer.str();
        std::string body;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '[') {
                continue;
            }
            size_t depth  = 0;
            size_t j      = i;
            bool inString = false;
            for (; j < text.size(); ++j) {
                const char c = text[j];
                if (inString) {
                    if (c == '\\') {
                        ++j;
                    } else if (c == '"') {
                        inString = false;
                    }
                    continue;
                }
                if (c == '"') {
                    inString = true;
                } else if (c == '[') {
                    ++depth;
                } else if (c == ']' && --depth == 0) {
                    break;
                }
            }
            std::string inner  = text.substr(i + 1, j - i - 1);
            const size_t first = inner.find_first_not_of(" \t\r\n");
            if (first != std::string::npos) {
                const size_t last = inner.find_last_not_of(" \t\r\n");
                inner             = inner.substr(first, last - first + 1);
                if (!body.empty()) {
                    body += ",\n";
                }
                body += inner;
            }
            i = j;
        }
        std::cerr << (body.empty() ? "[]" : "[\n" + body + "\n]") << std::endl;
    }
};

} // namespace

namespace {

/// Where the `std::profile` session's report goes, and the guard that writes it once.
std::ostream *profileReportOut = nullptr;

/// The report of a whole run (`std::profile report=true`), written by whichever of the two
/// reaches it first: the statement after a run that returns, or the exit handler the driver
/// registers beside it. A run that ends by dying -- a memory space's limit, a fault the program
/// raised -- never reaches a statement after it, and that run is the one its report is wanted for
/// most; an exit handler still runs there (camel/profile/profile.h, and the space reports that
/// already print this way in camel/core/mm.h).
void writeProfileReportOnce() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (profileReportOut == nullptr || !camel::profile::enabled() ||
            !camel::profile::reportOptions().report) {
            return;
        }
        camel::profile::reportText(*profileReportOut, camel::profile::reportOptions());
        profileReportOut->flush();
    });
}

} // namespace

#if !defined(NDEBUG)
namespace {

// A debug build runs an interpreted call on about 8 KiB of native stack on x86-64, and builds
// one nested static expansion in about 64-67 KiB (docs/cli.md, "Resource limits"). The measured
// worst case is rounded up here; the limits themselves are fixed numbers (1000 open calls, 128
// nested static expansions, 448 expression layers).
inline constexpr size_t kDebugStackBytesPerOpenCall = std::size_t{8} * 1024;
inline constexpr size_t kDebugStackCompileBytes     = std::size_t{128} * 68 * 1024;
inline constexpr size_t kDebugStackMarginBytes      = std::size_t{8} * 1024 * 1024;
inline constexpr size_t kDebugStackMinBytes         = std::size_t{32} * 1024 * 1024;
inline constexpr size_t kDebugStackMaxBytes         = std::size_t{64} * 1024 * 1024;

// The stack the command thread gets. The default and smaller limits keep the 32 MiB floor that
// the fixed compile-time limits need; a raised limit adds the tested per-call upper bound and
// compile reserve. The cap keeps a native recursion of 900000 levels under a limit of 1000000
// from finishing: compiled `depth` at about 80 bytes a level takes about 69 MiB for those levels,
// more than the 63.75 MiB the 64 MiB cap leaves usable, while 128 MiB would leave 127.75 MiB
// usable and was measured to finish the recursion (docs/cli.md, "Resource limits").
size_t debugCommandStackBytes(size_t maxRecursionDepth) {
    const size_t byLimit = maxRecursionDepth > kDebugStackMaxBytes / kDebugStackBytesPerOpenCall
                               ? kDebugStackMaxBytes
                               : maxRecursionDepth * kDebugStackBytesPerOpenCall;
    const size_t wanted  = byLimit + kDebugStackCompileBytes + kDebugStackMarginBytes;
    return std::clamp(wanted, kDebugStackMinBytes, kDebugStackMaxBytes);
}

// Reads the recursion limit before the argument parser runs, because the stack of the command
// thread that will run the parser and the program has to be chosen first. The parser still
// validates the option and sets Run::maxRecursionDepth; this only sizes the stack, and falls
// back to the default when the option is absent or invalid (the parser refuses the latter).
size_t requestedMaxRecursionDepth(const std::vector<std::string> &arguments) {
    constexpr std::string_view kOption = camel::execute::kMaxRecursionDepthOption;
    size_t limit                       = camel::execute::kDefaultMaxRecursionDepth;
    for (size_t i = 1; i < arguments.size(); ++i) {
        const std::string &arg = arguments[i];
        std::string_view value;
        if (arg == kOption) {
            if (i + 1 >= arguments.size()) {
                limit = camel::execute::kDefaultMaxRecursionDepth;
                continue;
            }
            value = arguments[++i];
        } else if (
            arg.size() > kOption.size() && arg.starts_with(kOption) && arg[kOption.size()] == '=') {
            value = std::string_view(arg).substr(kOption.size() + 1);
        } else {
            continue;
        }
        if (const auto parsed = camel::execute::parseDepthLimit(value)) {
            limit = *parsed;
        } else {
            limit = camel::execute::kDefaultMaxRecursionDepth;
        }
    }
    return limit;
}

} // namespace
#endif

int runCommand(int argc, char *argv[]) {
    std::optional<phase::Scope> startupPhase(std::in_place, "startup");
    camel::ScopedRuntime camelRuntime;
    // What the command line decided for this run, owned here: the parse fills it, and the context
    // below is built from it. A choice of one run lives in one place, not in the process.
    ParsedOptions options;
    if (!parseArgs(argc, argv, options))
        return exitCode;

    ostream &os = cout;

    const string errorFormat = Diag::format;

    std::unique_ptr<istream> input;

    if (Run::resolvedInputPath.empty()) {
        input      = std::make_unique<istream>(std::cin.rdbuf());
        targetFile = "stdin"; // for error reporting
        CAMEL_LOG_INFO_S("Main", "Reading from standard input.");
    } else {
        targetFile = Run::resolvedInputPath;
        auto file  = std::make_unique<std::ifstream>(camel::utils::pathFromUtf8(targetFile));
        if (!file->is_open()) {
            std::cerr << "Error: Cannot open file " << targetFile << endl;
            return 1;
        }
        input = std::move(file);
        CAMEL_LOG_INFO_S("Main", "Reading from file '{}'.", targetFile);
    }
    // Compile errors are collected up to --max-errors, so one run reports all it can find. A
    // limit of N lets N errors through: the container gives up when one more than its limit
    // has been stored, hence N - 1.
    const DiagsConfig compileDiagsConfig =
        Diag::maxErrors > 0
            ? DiagsConfig{
                  .total_limit         = -1,
                  .per_severity_limits = {{Severity::Error, Diag::maxErrors - 1}},
              }
            : DiagsConfig{.total_limit = -1};
    // A run-time fault ends the run: the first one stored is the last.
    const DiagsConfig runtimeDiagsConfig{
        .total_limit         = -1,
        .per_severity_limits = {{Severity::Error, 0}},
    };
    // The program is named by its file, as a library module is (design principles 14.2): the name
    // a diagnostic prints before the position is the entry module's, `counts` for `counts.cml`.
    const std::string entryModuleName = camel::utils::moduleNameOfFile(targetFile);
    diagnostics_ptr_t diagnostics     = make_shared<Diagnostics>(entryModuleName, targetFile);
    diagnostics->setConfig(compileDiagsConfig);

    bool useJsonFormat = (errorFormat == "json");
    JsonReports jsonReports;
    jsonReports.enabled = useJsonFormat;
    // A pass warning is written by a handler that takes no context, so where it goes is named here.
    passWarningOut = useJsonFormat ? &jsonReports.buffer : nullptr;
    // Where a diagnostic is written: standard error, in every format. Standard output holds what
    // the program wrote and nothing else, so a tool that reads the JSON array reads it from the
    // stream no other output shares (`2>` and nothing else), and the two formats differ in their
    // shape only, and the array is not on the stream the program writes to.
    std::ostream &diagOut = useJsonFormat ? jsonReports.buffer : std::cerr;

    if (selectedCommand == Command::Check && (Check::lexical || Check::syntaxOnly)) {
        return checkFrontend(*input, diagnostics, Check::lexical, useJsonFormat, diagOut);
    }

    // Initialize memory management subsystems before any run-mode graph work.
    {
        phase::Scope phaseScope("mm_init");
        (void)mm::autoSpace();
        (void)mm::metaSpace();
        (void)mm::permSpace();
    }

    if (selectedCommand == Command::Run && Run::timeitEnabled) {
        return runTimeitMode(os, useJsonFormat, &diagOut);
    }

    fs::path entryPath = camel::utils::pathFromUtf8(targetFile);
    // if targetFile is relative (or "stdin"), the entryDir is the current working directory
    // if targetFile is absolute, the entryDir is the parent directory of targetFile
    std::string entryDir = camel::utils::pathToUtf8(fs::absolute(entryPath).parent_path());
    auto searchPaths     = camel::utils::buildModuleSearchPaths(
        entryDir,
        camel::utils::ModuleSearchPathOptions{
            .stdlibOverride = Run::stdLibPath,
            .includeDirs    = Run::includeDirs});
    {
        auto installRoot = camel::utils::resolveInstallRoot();
        std::size_t n    = 0;
        for (const auto &p : searchPaths) {
            if (!p.empty())
                ++n;
        }
        const std::string stdlibNote =
            Run::stdLibPath.empty() ? "(CAMEL_STD_LIB unset, use default)" : Run::stdLibPath;
        LogInfoPathList(
            "Main",
            [&] {
                return std::format(
                    "run | module paths | {} entries | CAMEL_HOME={} | entry_dir={} | stdlib={}",
                    n,
                    camel::utils::pathToUtf8(installRoot),
                    entryDir,
                    stdlibNote);
            },
            searchPaths);
    }

    std::optional<phase::Scope> contextPhase(std::in_place, "context");
    // The entry module must define `main` only when the command executes the program.
    // `inspect` and `check` analyse a module (a library included) and never enter it; passes
    // that translate the graph (std::gir, std::jgir, ...) do the same. Requiring `main` there
    // would reject a valid library before its graphs can be dumped or checked. Deciding this
    // for the pass list needs the context, because a pass may be contributed by a module.
    const bool analyseOnly = selectedCommand == Command::Inspect ||
                             selectedCommand == Command::Check ||
                             selectedCommand == Command::CheckModule;
    // Everything from the context's creation to the end of the run is inside the handler block
    // below: an exception out of `Context::create` -- a load's diagnostic, a memory limit, a state
    // this version does not build -- is answered by the same handlers as the rest of the run.
    // Created outside them, it had no handler at all between here and `main` and the process ended
    // in `std::terminate`: the window around the create was the defect, so the block starts at it.
    context_ptr_t ctx;
    // Declared here and filled inside the block: `nullptr` is the reading the `Diagnostic` handler
    // needs for a report raised before anything was parsed (a module whose load failed), where no
    // token position can be converted.
    parser_ptr_t parser;
    // The one rendering of "a state this version does not build", shared by the two places that can
    // meet one: an exception that is not a diagnostic, and a memory limit reached before there is a
    // sink to report it with. No code is added for either -- `InternalDiag::UnknownInternalError`
    // is the existing answer.
    auto reportInternalError = [&](const std::string &what) {
        if (useJsonFormat) {
            os << "[\n"
               << DiagnosticBuilder::of(InternalDiag::UnknownInternalError).commit(what).toJson()
               << "\n]" << endl;
        } else {
            diagOut << "camel: internal error: " << what
                    << "\nThis is a defect of the compiler, not an error of the program: a shape a "
                       "program can write reached a build with no answer for it."
                    << endl;
        }
    };
    auto compileSummary = [&](bool limitReached) {
        if (!ctx) {
            // Raised before the context existed: there is no program whose modules could have
            // failed, so there is nothing to count.
            return;
        }
        if (useJsonFormat || diagnosticFormat() != DiagFormat::Rich) {
            return;
        }
        size_t errors = 0, warnings = 0;
        // The same scope the diagnostic report used: a pass library the pass list loaded is not
        // part of the program, so its errors are not counted in the program's summary either.
        // `compileSummary` is only called on paths that asked ProgramDependencies.
        for (const auto &mod :
             camel_cli::findModuleFailures(ctx, camel_cli::ModuleScope::ProgramDependencies)
                 .modules) {
            auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
            if (ud && ud->diagnostics()) {
                errors += ud->diagnostics()->count(Severity::Error);
                warnings += ud->diagnostics()->count(Severity::Warn);
            }
        }
        if (errors == 0) {
            return;
        }
        diagOut << "\ncamel: " << errors << (errors == 1 ? " error" : " errors");
        if (warnings > 0) {
            diagOut << ", " << warnings << (warnings == 1 ? " warning" : " warnings");
        }
        if (limitReached) {
            diagOut << "; stopped at the limit of " << Diag::maxErrors
                    << " errors (--max-errors <n> raises it, 0 removes it)";
        }
        diagOut << endl;
    };
    // `std::profile`'s report is written once, by whichever of the run's own end or this exit
    // handler reaches it first (`writeProfileReportOnce`): the statement after the run keeps it
    // where a run that returns has always printed it, and the handler covers the run that ends by
    // dying. The stream is the one the report already used: standard output, or standard error
    // under `--diag-format json`, where the diagnostics array owns standard output.
    profileReportOut = useJsonFormat ? &std::cerr : &os;
    std::atexit(writeProfileReportOnce);
    try {
        ctx = Context::create(
            EntryConfig{
                .entryDir          = entryDir,
                .entryFile         = targetFile,
                .searchPaths       = std::move(searchPaths),
                .maxThreads        = Run::maxThreads > 0 ? static_cast<size_t>(Run::maxThreads) : 0,
                .maxRecursionDepth = Run::maxRecursionDepth,
                .maxMacroDepth     = Run::maxMacroDepth,
                .requireEntry      = !analyseOnly,
                .maxStaticRounds   = Run::maxStaticRounds,
                .commitChecksAll   = Run::commitCheck == "all",
            },
            compileDiagsConfig);
        // However the run ends (main returns, a fault, exit(n)), it ends by returning from here:
        // the external resources the program still holds are released first, before the context
        // and the modules that own their release code go away (design principles 3.6).
        struct ReleaseExternalResources {
            ~ReleaseExternalResources() {
                // A value still live when the run ends releases what it holds outside the heap and
                // finalizes once. The foreign handles keep their own exit path below. The count
                // check comes first, while the values still carry the counts the program left:
                // finalizing one changes what is held.
                if (camel::core::mm::autoSpaceExists()) {
                    camel::core::mm::autoSpace().checkCountsAtExit();
                    camel::core::mm::autoSpace().finalizeValuesAtExit();
                }
                // The program has stopped, so the lifetimes the count already released are finished
                // now: a wrapper no collection reached leaves its block released and not yet
                // finalized, and counting that as "pending" would make the same program answer two
                // numbers depending on which collection followed the last death (design
                // principles 3.3).
                camel::core::rtdata::finishReleasedLifetimesAtExit();
                // `--gc-check foreign`: what the program had not released when it stopped, read
                // before anything is disposed, and the counters of a lifetime that is a count
                // (design principles 3.3: a `Ref<T>` box is freed by the last handle to go).
                const bool reportForeign = camel::core::mm::allocatorChecks().printForeignResources;
                const auto foreignBefore = camel::core::rtdata::foreignResourceStats();
                const size_t disposed    = camel::core::rtdata::disposeAllForeignResources();
                if (reportForeign) {
                    const auto anchor = camel::core::rtdata::countedCreationAnchor();
                    std::cout << "FOREIGN_RESOURCES"
                              << " created=" << foreignBefore.createdControlBlocks
                              << " counted=" << foreignBefore.createdCountedBlocks
                              << " released=" << foreignBefore.releasedControlBlocks
                              << " live=" << foreignBefore.liveControlBlocks
                              << " disposed=" << disposed
                              << " finalized=" << foreignBefore.finalizedWrappers
                              << " creations=" << anchor.creations << " checks=" << anchor.checks
                              << " found=" << anchor.found << " missing=" << anchor.missing
                              << " rows=" << anchor.rows << " rows_seen=" << anchor.rowsSeen
                              << '\n';
                    std::cout.flush();
                }
                // Everything the values and blocks held has been released by now: the spaces give
                // their empty pages and pooled segments back to the OS (a run that ended cleanly
                // leaves no mapping behind).
                camel::core::mm::releaseSpacesAtExit();
            }
        } releaseExternalResources;
        ctx->runtimeDiagSink()->setConfig(runtimeDiagsConfig);

        parser = std::make_shared<CamelParser>(diagnostics);
        // The entry module's name is its file's name (design principles 14.2). Nothing is loaded
        // under the placeholder `main`: the name is what the entry module's own qualified
        // references
        // (`counts::twice` in `counts.cml`) and the tags it declares are written with.
        auto mainModule = make_shared<UserDefinedModule>(entryModuleName, targetFile, ctx, parser);
        ctx->setMainModule(mainModule);
        // The pass list is resolved against a context that has the program's module. Doing it
        // before the build leaves the entry requirement decided before anything is compiled.
        if (selectedCommand == Command::Run &&
            passListEndsWithoutExecuting(Run::resolvedPassList, ctx)) {
            ctx->setRequireEntry(false);
        }
        contextPhase.reset();
        startupPhase.reset();
        // Declared after everything a run owns (the context, the parser, the entry module), so it
        // is destroyed before them, on whichever path the function is left: the phase it opens
        // then covers their destruction, and main() closes it.
        struct TeardownPhase {
            ~TeardownPhase() { phase::open("teardown"); }
        } teardownPhase;

        // Printed after the compile diagnostics in the text formats meant for a person: how many
        // there were, and whether the compiler stopped at the limit.

        // The phase split of the compilation is recorded from here on, always: it starts before
        // any pass runs, and `std::profile` is the reader of what is already being recorded (the
        // overhead of recording is a clock read at each phase boundary, and phases are whole
        // steps -- a module, a pass -- never a loop over nodes). A run that names no profile pass
        // pays that and nothing more; no phase file is written unless a reader asks for one.
        phase::enableRecording();
        // `std::profile opstats=true` is the pass's other reading of the compilation, and it is
        // asked here for the same reason: a module's kernel map is built while the program
        // compiles (a native declaration is checked against the kernel that serves it), so the map
        // holds timing trampolines only if the flag is set before the first module is parsed. Set
        // in the pass's constructor, as it once was, the flag arrived after the map it decides had
        // already been built: the table was asked for and never written
        // (`test/plans/feat/modules/tensor.plan.toml#op_stats.table`).
        if (selectedCommand == Command::Run &&
            pipelineAsksKernelTiming(Run::resolvedPassList, ctx)) {
            camel::profile::setKernelTiming(true);
        }
        std::optional<phase::Scope> parsePhase(std::in_place, "parse", entryModuleName);
        const bool parsedOk = parser->parse(*input);
        parsePhase.reset();
        if (!parsedOk) {
            // Syntax errors: nothing after the parser can run, and compiling the module would
            // only read and parse the file a second time.
            //
            // The program's dependencies, not every module in the context: resolving the pass
            // list above imported the pass's library, and that library is not part of the
            // program the user asked to run. Its own parse error is reported by pass resolution
            // (as `InvalidPassParameter`) when the program gets that far; printing it here, as
            // a bare `SyntaxDiag`, would answer a question the user did not ask.
            camel_cli::reportModuleFailures(
                ctx,
                camel_cli::findModuleFailures(ctx, camel_cli::ModuleScope::ProgramDependencies),
                diagOut,
                useJsonFormat);
            compileSummary(false);
            return 1;
        }
        CAMEL_LOG_INFO_S("Main", "run | parse | done | {}", targetFile);

        if (selectedCommand == Command::Inspect) {
            if (Inspect::dumpTokens) {
                parser->dumpTokens(os);
            }
            if (Inspect::dumpCST) {
                parser->dumpCST(os);
            }
            if (Inspect::dumpAST) {
                auto ast = parser->ast();
                if (ast) {
                    ast->print(os);
                }
            }
            if (Inspect::geneCode) {
                auto ast = parser->ast();
                if (ast) {
                    ASTCodeGen::Generator generator = ASTCodeGen::Generator();
                    os << generator.generate(ast);
                }
            }
            if (!Inspect::dumpGCT && !Inspect::dumpGIR && !Inspect::dumpTNS && !Inspect::dumpOps &&
                !Inspect::dumpInstances && !Inspect::dumpFacts && !Inspect::dumpTags &&
                !Inspect::dumpAttrs && !Inspect::dumpTies && !Inspect::dumpCopies &&
                !Inspect::dumpReuse && !Inspect::dumpLoopState && Inspect::factKind.empty()) {
                // Inspect Command ends here if only
                // tokens, CST or AST is requested
                return 0;
            }
        }

        if (selectedCommand == Command::Inspect) {
            // A module that does not parse is a diagnostic against that module, not an exception
            // out of the command: `compileForLoad` is the one place that decides it
            // (camel/core/module/userdef.h), and the question below is the one report every
            // compile of a module ends at.
            if (Inspect::dumpGCT || Inspect::dumpGIR || Inspect::dumpTNS) {
                camel::core::module::compileForLoad(mainModule, CompileStage::GCT);
            }
            if (Inspect::dumpGIR || Inspect::dumpTNS || Inspect::dumpOps ||
                Inspect::dumpInstances || Inspect::dumpFacts || Inspect::dumpTags ||
                Inspect::dumpAttrs || Inspect::dumpTies || Inspect::dumpCopies ||
                Inspect::dumpReuse || Inspect::dumpLoopState || !Inspect::factKind.empty()) {
                camel::core::module::compileForLoad(mainModule, CompileStage::Done);
            }
            // Every dump below reads something the compile produced, so the question is asked
            // once, before the first one: did anything fail? A dump of a partial tree is not an
            // answer, and exiting 0 on one would be silence on that output path. For `--ops` the
            // listing is what stdout carries, so the diagnostics and the declaration files that
            // failed go to stderr.
            //
            // The scope is the program's dependencies: these dumps are of the program `inspect`
            // compiled, and the failure that makes a dump untrue is one in its entry module or
            // in a module it imports. Nothing else has been loaded on this path.
            const bool listing = Inspect::dumpOps;
            if (camel_cli::failIfModuleErrors(
                    ctx,
                    camel_cli::ModuleScope::ProgramDependencies,
                    listing ? std::cerr : os,
                    useJsonFormat,
                    listing ? &std::cerr : nullptr)) {
                if (!listing) {
                    compileSummary(false);
                }
                return 1;
            }
        } else {
            phase::Scope phaseScope("compile", entryModuleName);
            // The same one exit as every other load of a module (see the `inspect` branch above):
            // the report this command ends at is `failIfModuleErrors`, below.
            camel::core::module::compileForLoad(mainModule, CompileStage::Done);
        }

        if (selectedCommand == Command::Inspect) {
            if (Inspect::dumpGCT && camel::compile::treeOf(*mainModule)) {
                camel::compile::treeOf(*mainModule)->print(os);
            }
            if (Inspect::dumpGIR) {
                GraphVizDumpPass pass(ctx);
                (void)pass.apply(ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)), os);
            }
            if (Inspect::dumpTNS) {
                TopoNodeSeqDumpPass pass(ctx);
                (void)pass.apply(ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)), os);
            }
            if (Inspect::dumpInstances) {
                if (ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root()) {
                    camel::runtime::dumpOperatorInstances(
                        *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)),
                        os);
                }
            }
            if (Inspect::dumpTags) {
                // What the program declares as tags, and the facts written on its declarations
                // and fields (design principles 9.2). The `on nodes` facts are node attributes,
                // shown by the graph dumps (`attrs=`). A declaration a record left to its text is
                // read here: the listing is of the declarations the program holds, and a tag's
                // fact on one is written when that declaration is read (a lookup reads the row).
                camel::compile::readPendingDeclarations(ctx);
                camel::core::tag::dumpStandard(os);
                auto modules = ctx->allUserModules();
                for (const auto &module : modules) {
                    camel::core::tag::dump(*module, os);
                }
            }
            if (Inspect::dumpFacts || !Inspect::factKind.empty()) {
                // One store, one command: every FACT line names the one library it came from.
                bool factsFailed = false;
                // The kind asked for by name, when one was (`--fact`). An enumeration of the
                // registered kinds cannot report a kind nobody registered, so the absence is
                // resolved here, by name, and printed as its own answer.
                std::vector<camel::facts::KindId> wantedFacts;
                const bool allKinds = Inspect::dumpFacts;
                if (!allKinds) {
                    // A kind id names one store's record, while the one store's `findKind`
                    // answers any key: ask the directory which library registered the kind, and
                    // ask that library for the id. The retired library's store was deleted with
                    // the merge, so a kind it once owned has no store to ask here; such a kind,
                    // like a key nobody registered, falls to `factKindAbsent` below and fails
                    // the inspect.
                    const std::optional<camel::fact_detail::KindLibrary> owner =
                        camel::fact_detail::kindLibraryOf(Inspect::factKind);
                    if (owner == camel::fact_detail::KindLibrary::Facts) {
                        wantedFacts.push_back(camel::facts::findKind(Inspect::factKind));
                    } else {
                        os << factKindAbsent(
                                  Inspect::factKind,
                                  "no such fact kind: no store registers a kind under this key")
                           << "\n";
                        factsFailed = true;
                    }
                }

                if (allKinds || !wantedFacts.empty()) {
                    auto *root =
                        ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root();
                    camel::facts::Store *store =
                        root != nullptr ? camel::facts::storeHolding(*root) : nullptr;
                    if (store == nullptr) {
                        // No store holds this graph, so the framework has nothing to answer with:
                        // a red, not an empty half of the table.
                        os << factKindAbsent(
                                  Inspect::factKind.empty() ? "core.*" : Inspect::factKind,
                                  root == nullptr
                                      ? "the program compiled to no root graph"
                                      : "no fact store holds the program's root graph")
                           << "\n";
                        factsFailed = true;
                    } else {
                        // One kind at a time, so a kind whose computation refuses a graph is one
                        // line about that kind instead of the end of the table. A refusal is an
                        // answer ("this graph has no plan until its values are extracted"), so it
                        // fails the command only when that kind was asked for by name.
                        //
                        // Every graph the program reaches, not only the root graph: the kinds
                        // computed per graph are counted per graph, and asking only the root graph
                        // printed none of them while their answers existed -- an empty half of the
                        // table that read like an answer. They are computed and dumped graph by
                        // graph, and the dump below leaves them out so a root graph's answers are
                        // not printed twice. A kind asked for by name is isolated: `--fact` prints
                        // that kind and nothing else, so the per-graph pass covers only the kinds
                        // the command names.
                        const std::vector<camel::facts::KindId> moved{
                            camel::facts::effectsKind(),
                            camel::facts::loopDomainKind(),
                            camel::facts::resourcesKind(),
                            camel::facts::portNeedsWholeSequenceKind(),
                            camel::facts::shapeKind(),
                            camel::facts::constantKind(),
                            camel::facts::instanceKind(),
                            camel::facts::reorderKind(),
                            camel::facts::permissionsKind(),
                            camel::facts::targetsKind(),
                            camel::facts::callsKind(),
                            camel::facts::rangeKind()};
                        std::vector<camel::facts::KindId> movedWanted;
                        for (const camel::facts::KindId kind : moved) {
                            if (allKinds ||
                                std::find(wantedFacts.begin(), wantedFacts.end(), kind) !=
                                    wantedFacts.end()) {
                                movedWanted.push_back(kind);
                            }
                        }
                        // A program kind, or a value kind that joins across calls, answers one
                        // fixed point over the calls the program reaches: the scope is opened for
                        // the command and held while the facts are asked, so every kind printed
                        // sees the same solved program.
                        std::optional<camel::facts::ProgramScope> scope;
                        if (allKinds) {
                            scope.emplace(store->beginProgramScope(*root));
                        } else {
                            for (const camel::facts::KindId kind : wantedFacts) {
                                const camel::facts::KindInfo &info = camel::facts::kindInfo(kind);
                                if (info.program ||
                                    info.dependence == camel::facts::Dependence::CallStructure) {
                                    scope.emplace(store->beginProgramScope(*root));
                                    break;
                                }
                            }
                        }
                        const std::vector<camel::runtime::GCGraph *> graphs =
                            camel::runtime::collectReachableGraphs(
                                *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)));
                        for (auto *graph : graphs) {
                            if (graph == nullptr || movedWanted.empty()) {
                                continue;
                            }
                            camel::facts::Store *each = camel::facts::storeHolding(*graph);
                            if (each == nullptr) {
                                continue;
                            }
                            try {
                                camel::facts::computeAll(*each, *graph, graph->view(), movedWanted);
                                camel::facts::dump(
                                    *each,
                                    *graph,
                                    graph->view(),
                                    os,
                                    movedWanted,
                                    graph->name());
                            } catch (const std::exception &error) {
                                for (const camel::facts::KindId kind : movedWanted) {
                                    os << "FACT-KIND-REFUSED {\"kind\":"
                                       << jsonText(camel::facts::kindInfo(kind).key)
                                       << ",\"reason\":" << jsonText(error.what()) << "}\n";
                                }
                                factsFailed = factsFailed || !Inspect::factKind.empty();
                            }
                        }
                        // One kind at a time, so a kind whose computation refuses a graph is one
                        // line about that kind instead of the end of the table. A refusal is an
                        // answer ("this graph has no plan until its values are extracted"), so it
                        // fails the command only when that kind was asked for by name.
                        const std::vector<camel::facts::KindId> kinds =
                            allKinds ? camel::facts::registeredKinds() : wantedFacts;
                        for (const camel::facts::KindId kind : kinds) {
                            if (std::find(movedWanted.begin(), movedWanted.end(), kind) !=
                                movedWanted.end()) {
                                continue;
                            }
                            const std::vector<camel::facts::KindId> one{kind};
                            try {
                                camel::facts::computeAll(*store, *root, root->view(), one);
                            } catch (const std::exception &error) {
                                os << "FACT-KIND-REFUSED {\"kind\":"
                                   << jsonText(camel::facts::kindInfo(kind).key)
                                   << ",\"reason\":" << jsonText(error.what()) << "}\n";
                                factsFailed = factsFailed || !Inspect::factKind.empty();
                            }
                        }
                        // The dump reads an empty list as "every registered kind", so it is called
                        // only when the kinds it is asked to print remain after the moved pass.
                        // For `--fact <moved kind>` nothing remains and everything asked for was
                        // already printed graph by graph; calling it with the empty list would
                        // print every stored fact of the root, the program kinds included.
                        std::vector<camel::facts::KindId> dumpKinds =
                            allKinds ? camel::facts::registeredKinds() : wantedFacts;
                        dumpKinds.erase(
                            std::remove_if(
                                dumpKinds.begin(),
                                dumpKinds.end(),
                                [&](camel::facts::KindId kind) {
                                    return std::find(
                                               movedWanted.begin(),
                                               movedWanted.end(),
                                               kind) != movedWanted.end();
                                }),
                            dumpKinds.end());
                        if (!dumpKinds.empty()) {
                            camel::facts::dump(*store, *root, root->view(), os, dumpKinds);
                        }
                    }
                }
                if (factsFailed) {
                    return 1;
                }
            }
            if (Inspect::dumpTies) {
                // The tie groups the canonical numbering met (design principles 10, "the graph
                // interface does not see the spelling"). A part too wide to enumerate is ordered by
                // the graph's own structure -- the node's fragment, then the shape it has among the
                // nodes it reads and the nodes that read it -- and this is where a part those cuts
                // leave equal is reported: the numbering has no criterion of the graph left for it,
                // and it places that part in the order the nodes were created in rather than
                // passing that order off as a compared minimum.
                if (ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root()) {
                    const camel::runtime::CanonicalProgram numbering(
                        *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)),
                        *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root());
                    os << numbering.tiesText();
                }
            }
            if (Inspect::dumpCopies) {
                // What the plan decided about every update node (design principles 3.5): whether
                // an append, a path assignment or a sort rebinding reuses the storage of the value
                // it is given or allocates new storage. The decision is the plan's, made once
                // (camel/runtime/exec_plan.h, StorageReuse); this only prints it. Read with
                // `camel/runtime/storage_reuse.h`: the tool reports, it does not make an update
                // in-place.
                camel::runtime::dumpStorageReuse(
                    *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)),
                    os,
                    ctx->sourceContext().get());
            }
            if (Inspect::dumpReuse) {
                // What each operator node's value was told and what the run recorded about storage
                // reuse: the second reading of the same subject --copies answers for update nodes
                // (camel/runtime/operator_reuse.h). Read here, beside --copies, because both read
                // the plan the compile produced; the observed half is the counters, which are the
                // run's and stay 0 under inspect (nothing executes).
                camel::runtime::dumpOperatorReuse(
                    *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)),
                    os,
                    ctx->sourceContext().get());
            }
            if (Inspect::dumpLoopState) {
                // The third reading of the same subject: what the plan computes about a loop's
                // state, beside the form that decision names for the round's updates (the operator
                // the node runs). Read here, beside the other two, because all three read the
                // same plan; nothing here decides anything
                // (camel/runtime/storage_reuse.h#dumpLoopStateReuse). `--loop-state-why` asks the
                // same reading to name the condition that answered "not in place" on a row; the row
                // is the row without it.
                camel::runtime::dumpLoopStateReuse(
                    *ctx->entryProgram(camel::compile::entryProgramAssembly(ctx)),
                    os,
                    ctx->sourceContext().get(),
                    Inspect::dumpLoopStateWhy);
            }
            if (Inspect::dumpAttrs) {
                // The imports are loaded first, as for --ops: a module registers its attribute
                // keys when it loads, and the check is about every key the program can see.
                for (const auto &module : ctx->importedModules()) {
                    if (!module->loaded()) {
                        module->load();
                    }
                }
                // The standard tags (the permissions and #strict) are attribute keys too; they
                // are interned by the tag registry, not by a module the program imports.
                camel::core::tag::declareStandardTags();
                if (!camel::core::attr::dumpFates(os)) {
                    return 1;
                }
            }
            if (Inspect::dumpOps) {
                // An import that names nothing the program uses is loaded here, so that the
                // listing does not depend on what the program happens to call.
                auto modules = ctx->importedModules();
                for (const auto &module : modules) {
                    if (!module->loaded()) {
                        module->load();
                    }
                }
                // The inventory is of the declarations the modules hold, not of the names the
                // program looked up: a row a record left to its text is read here, before the
                // listing, as it is for the tags (an operator row is one of them, and a listing
                // that skipped it would be short by every operator the program did not call).
                camel::compile::readPendingDeclarations(ctx);
                // A listing is only worth printing when nothing it should contain is missing. A
                // module that failed to compile leaves its operators out, and this tool is how
                // the inventory is checked: exiting 0 with a shorter list is the silence that
                // hid the `pyplot`/`python` registration gap. Loading a
                // module here can still fail (a module nothing compiled yet), so the same
                // question the compile asked is asked again, after the load, by the same helper.
                // A module that is not imported is not looked at, and a C++ module whose
                // signatures are computed (no `.cml` beside its `.cmo`) has no declaration file
                // to fail.
                //
                // The scope is every user module: the listing is the inventory of every module
                // the context holds, including the imported ones just loaded above. A
                // module that failed to compile leaves its operators out wherever it sits, so
                // this is the one command whose question is about all of them.
                if (camel_cli::failIfModuleErrors(
                        ctx,
                        camel_cli::ModuleScope::AllUserModules,
                        std::cerr,
                        useJsonFormat,
                        &std::cerr)) {
                    return 1;
                }
                camel::core::module::dumpOperators(modules, os);
            }
            return 0;
        }

        // The program's dependencies, not every module in the context: a run is about the entry
        // module and what it imports. Resolving the pass list above imported the pass's library
        // (and compiling a pass written in Camel imported what that library imports), so a pass
        // library that does not parse has its diagnostics in the context by now — but it is not
        // a dependency of the program, and stopping here would replace the pass resolution's
        // `InvalidPassParameter` (with the parse error as its secondary location) with the raw
        // parse diagnostic. A pass that is really unusable is reported by the pipeline,
        // which runs next and has the pass's name to put in the message.
        if (camel_cli::failIfModuleErrors(
                ctx,
                camel_cli::ModuleScope::ProgramDependencies,
                diagOut,
                useJsonFormat)) {
            compileSummary(false);
            return 1;
        }
        // The program compiled. Its warnings go to stderr, before anything runs and whatever
        // the log level: stdout stays the program's output (and, on an error, the diagnostics
        // array), which is what tools parse. With them, the warning about passes written after
        // a pass that consumes the graph: they can never run.
        std::vector<Diagnostic> commandLineWarnings;
        if (selectedCommand == Command::Run) {
            if (auto neverRun = passesNeverRunWarning(Run::resolvedPassList, ctx)) {
                // Not added to a container, so the warning policy is applied here.
                if (applyWarningPolicy(*neverRun)) {
                    commandLineWarnings.push_back(std::move(*neverRun));
                }
            }
        }
        ctx->dumpModuleWarnings(diagOut, useJsonFormat, commandLineWarnings);
        for (const Diagnostic &warning : commandLineWarnings) {
            if (warning.severity == Severity::Error) {
                // -Werror made a command-line warning an error: it was reported above with
                // the warnings, and the program is not run.
                return 1;
            }
        }

        CAMEL_LOG_INFO_S(
            "Main",
            "run | compile | runtime_root={} | user_modules={}",
            ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root()
                ? ctx->entryProgram(camel::compile::entryProgramAssembly(ctx))->root()->name()
                : std::string{"<none>"},
            ctx->allUserModules().size());

        if (selectedCommand == Command::CheckModule) {
            return camel_cli::runCheckModule(*ctx, *mainModule, os, diagOut, useJsonFormat);
        }

        if (selectedCommand == Command::Run) {
            ctx->clearProcessExitCode();
            EXEC_WHEN_DEBUG({
                if (Run::profile) {
                    // Initialize and start advanced tracing using profiler configuration
                    profiler::AdvancedTracer::Config config;
                    config.enablePerfettoIntegration = true;
                    config.perfettoOutput            = "profile_reports/camel_trace.perfetto-trace";
                    config.outputFile                = "profile_reports/camel_trace.json";
                    config.openPerfettoUI            = Run::profileModeOpt == "full";
                    profiler::start_advanced_tracing(config);
                }
            });

            // memperf::enable_logging(true);

            memperf::start();

            try {
                // All pass names, the fallback's included, are checked before the first
                // snapshot is written and before any pass runs: an unknown name anywhere
                // on the command line leaves no effect and no artefact.
                requireKnownPasses(Run::resolvedPassList, ctx);
                requireKnownPasses(Run::fallbackPasses, ctx);
                // `--devices` names devices the run must have. The check is made once,
                // here: the program's modules are loaded (a module registers its validator
                // when it loads) and nothing has run yet. A program that never reaches a
                // device operation reports a device that is not there all the same.
                if (auto failure = camel::execute::validateSelectedDevices()) {
                    auto diagnostic = DiagnosticBuilder::of(RuntimeDiag::DeviceUnavailable)
                                          .commit(failure->ordinal, failure->reason);
                    // The run's configuration, not a line of the program: the runtime sink
                    // is created without a module, so name the entry file here and leave the
                    // position unknown (the short format writes `?`).
                    diagnostic.moduleName = entryModuleName;
                    diagnostic.modulePath = targetFile;
                    try {
                        ctx->runtimeDiagSink()->add(std::move(diagnostic));
                    } catch (const DiagnosticsLimitExceededBaseException &) {
                        // The sink stops at its first error; the diagnostic is stored and
                        // dumped below.
                    }
                    ctx->runtimeDiagSink()->dump(diagOut, useJsonFormat);
                    return 1;
                }
                // The entry program is compiled and encoded before the try that collects a pass's
                // diagnostics: a diagnostic raised by compiling the program is the compile's to
                // report, not a pass's to absorb.
                const auto *program = ctx->entryProgram(camel::compile::entryProgramAssembly(ctx));
                // The loaded program is no root of the context: the driver holds it while it
                // sets the run up, and the passes hold what they are given.
                std::optional<camel::runtime::ProgramHold> programHold;
                try {
                    programHold.emplace(*ctx, program);
                    if (phase::counting()) {
                        // The size of the program as the passes receive it.
                        const GraphStats stats = collectGraphStats(*program, program->root());
                        phase::count("graph.graphs", stats.graphs);
                        phase::count("graph.nodes", stats.nodes);
                        phase::count("graph.edges", stats.edges);
                    }
                    // The values given for the parameters of `main` become constants of the
                    // entry graph before the first pass sees it.
                    program = camel::execute::bindEntryArgumentSpecs(ctx, program, Run::entryArgs);
                    if (program == nullptr) {
                        ctx->runtimeDiagSink()->dump(diagOut, useJsonFormat);
                        return 1;
                    }
                    programHold.emplace(*ctx, program);
                    // What `main` returns goes to the output when its declaration asks for it: the
                    // file given with -o, else standard output for the values that join the
                    // program's output. The value is `main`'s own; the exit code comes only from
                    // `process::exit(code)` (design principles 10.6), never from the returned
                    // value.
                    ctx->setEntryResultDeclared(
                        camel::parse::entryDeclaresReturnType(parser->ast().get()).value_or(true));
                    camel::execute::writeEntryResultTo(
                        ctx,
                        Run::outputFile.empty() || Run::outputFile == "stdout" ? std::string()
                                                                               : Run::outputFile,
                        useJsonFormat,
                        &diagOut);
                    static PassDumpState passDump;
                    if (!Run::dumpAfterEachPassDir.empty()) {
                        passDump.dir = camel::utils::pathFromUtf8(Run::dumpAfterEachPassDir);
                        passDump.ctx = ctx;
                        std::error_code ec;
                        fs::create_directories(passDump.dir, ec);
                        if (ec) {
                            std::cerr << "Error: cannot create snapshot directory "
                                      << camel::utils::pathToUtf8(passDump.dir) << ": "
                                      << ec.message() << endl;
                            return 1;
                        }
                        writePassDump(passDump, "input", program->root());
                        setPassSnapshotHandler(&passDumpHandler, &passDump);
                    }
                    // A pass's warnings about the program go where the compiler's go: to
                    // stderr, in the format of the diagnostics, when the pass has run.
                    static bool passWarningsAsJson = false;
                    passWarningsAsJson             = useJsonFormat;
                    setPassWarningHandler(
                        [](const char *, const std::vector<Diagnostic> &raised, void *) {
                            std::vector<const Diagnostic *> warnings;
                            for (const Diagnostic &warning : raised) {
                                if (admitShownWarning()) {
                                    warnings.push_back(&warning);
                                }
                            }
                            if (warnings.empty()) {
                                return;
                            }
                            const bool rich = diagnosticFormat() == DiagFormat::Rich;
                            if (passWarningsAsJson) {
                                passWarningStream() << "[\n";
                            }
                            for (size_t i = 0; i < warnings.size(); ++i) {
                                const bool last = i + 1 == warnings.size();
                                passWarningStream()
                                    << (passWarningsAsJson
                                            ? warnings[i]->toJson()
                                            : warnings[i]->toText(passWarningStream()))
                                    << (passWarningsAsJson ? (last ? "\n" : ",\n")
                                                           : (rich ? "\n\n" : "\n"));
                            }
                            if (passWarningsAsJson) {
                                passWarningStream() << "]\n";
                            }
                            passWarningStream() << std::flush;
                        },
                        nullptr);
                    // From here the passes hold what they are given, and the pipeline's own value
                    // is the result of each; nothing keeps the loaded program once the first pass
                    // is past it.
                    programHold.reset();
                    auto result = applyPassesDetailed(program, Run::resolvedPassList, ctx, os);
                    program     = result.program;
                    if (result.errored()) {
                        // The pass ended with an error value: the pipeline stopped there, and the
                        // error is reported the way an error value nobody handled is (design
                        // principles 10.1, 3.6) -- standard error, and a non-zero exit code.
                        return camel::execute::reportPassErrorValue(
                            ctx,
                            result.errorValue,
                            useJsonFormat,
                            result.errorCause,
                            &diagOut);
                    }
                    if (result.failed()) {
                        const auto &diags = ctx->runtimeDiagSink();
                        if (diags->hasErrors()) {
                            diags->dump(diagOut, useJsonFormat);
                            return 1;
                        }
                        diagOut << "[camel] execution failed without diagnostics after resolved "
                                   "passes."
                                << endl;
                        return 1;
                    }
                    if (!result.consumed()) {
                        auto fallbackResult =
                            applyPassesDetailed(program, Run::fallbackPasses, ctx, os);
                        program = fallbackResult.program;
                        if (fallbackResult.errored()) {
                            return camel::execute::reportPassErrorValue(
                                ctx,
                                fallbackResult.errorValue,
                                useJsonFormat,
                                fallbackResult.errorCause,
                                &diagOut);
                        }
                        if (fallbackResult.failed()) {
                            const auto &diags = ctx->runtimeDiagSink();
                            if (diags->hasErrors()) {
                                diags->dump(diagOut, useJsonFormat);
                                return 1;
                            }
                            diagOut << "[camel] execution failed without diagnostics after "
                                       "fallback passes."
                                    << endl;
                            return 1;
                        }
                    }
                } catch (Diagnostic &d) {
                    if (!d.persisted) {
                        ctx->runtimeDiagSink()->add(std::move(d));
                    }
                }
            } catch (DiagnosticsLimitExceededBaseException &e) {
                const auto &diags = ctx->runtimeDiagSink();
                diags->dump(diagOut, useJsonFormat);
                // The run failed, so it has to say why. The dump above says it when it reached the
                // diagnostic the limit stopped on; when it did not -- a limit reached while the
                // program was being compiled, which the runtime sink holds no place for -- nothing
                // has been said about why. Standard error, in the form of the dump, so that a
                // diagnostics array on standard output stays an array and a JSON one stays JSON.
                const std::array<camel_cli::DumpedSink, 1> dumped{
                    camel_cli::dumpedSink(diags.get())};
                camel_cli::reportLimitLine(e, dumped, std::cerr, useJsonFormat);
                return 1;
            }

            memperf::stop();

            memperf::report(os);

            // `--reuse` on a run: the observed half of the reading, at the end, where both groups
            // of counters exist -- what the plans decided and what the arrays answered. The rows
            // themselves are the compile-time half and belong to `inspect`.
            if (Inspect::dumpReuse) {
                camel::runtime::dumpObservedReuse(os);
            }

            // `std::profile`: the report of the whole run. It is written here because only the
            // driver has seen the compilation, the pipeline and the fallback pass; the session
            // itself was started by the pass. The text form joins the program's output; under
            // `--diag-format json` it goes to standard error, so the diagnostics array on the
            // standard output keeps its shape. A run that ends before this statement -- a pass
            // that dies, a fault -- gets the same report from the exit handler registered above,
            // and the guard makes the two one report.
            writeProfileReportOnce();

            if (!useJsonFormat && warningsNotShown() > 0) {
                std::cerr << "camel: " << warningsNotShown()
                          << " more warning(s) not shown (--max-warnings " << Diag::maxWarnings
                          << ")" << std::endl;
            }

            EXEC_WHEN_DEBUG({
                if (Run::profile) {
                    profiler::stop_advanced_tracing();
                    profiler::generate_advanced_report();
                }
            });

            return ctx->processExitCodeOr(0);
        }
    } catch (DiagnosticsLimitExceededBaseException &e) {
        // A limit reached before the context existed -- a module's load hit it -- has no program
        // and no module report to add: the limit line is the whole answer.
        if (!ctx) {
            camel_cli::reportLimitLine(e, {}, std::cerr, useJsonFormat);
            return 1;
        }
        // The compile stopped at its error limit. Report the program's own modules, the ones
        // `module_failures.h` names; a pass library is not one of them.
        const camel_cli::ModuleFailures failures =
            camel_cli::findModuleFailures(ctx, camel_cli::ModuleScope::ProgramDependencies);
        camel_cli::reportModuleFailures(ctx, failures, diagOut, useJsonFormat);
        // The report above holds the diagnostic the limit stopped on when the dump reached it.
        // The question is asked of every module and of the run-time sink, not only of the modules
        // that failed: a container the report left out holds nothing of what was shown, and the
        // sink holds the one a fault during the run hit the limit on.
        // Standard error, in the form of the report, where the note about the warnings a limit
        // dropped also goes, so that a diagnostics array on standard output stays an array.
        auto dumped = camel_cli::moduleDiagSinks(ctx->allUserModules());
        dumped.push_back(camel_cli::dumpedSink(ctx->runtimeDiagSink().get()));
        camel_cli::reportLimitLine(e, dumped, std::cerr, useJsonFormat);
        compileSummary(true);
        return 1;
    } catch (Diagnostic &d) {
        // The same report a diagnostic sink writes: one diagnostic in the text or JSON shape,
        // not a separate frame for a diagnostic that happened to be raised out of the run. A
        // token position is resolved when there is a parser to resolve it; a diagnostic raised
        // before anything was parsed (a module whose load failed, say) has none to resolve. It is
        // still the compiler's report, not an internal error of the build.
        if (parser) {
            RangeConverter conv(parser->tokenPositions());
            d.fetchRange(conv);
        }
        Diagnostics report(d.moduleName, d.modulePath, d.sourceContext);
        report.add(std::move(d));
        report.dump(diagOut, useJsonFormat);
        return 1;
    } catch (const mm::MemoryExhausted &e) {
        if (!ctx) {
            // The space ran out while the context was being made: there is no sink to report it
            // with, so it is told as any other state this version has no answer for.
            reportInternalError(e.what());
            return 1;
        }
        // A memory space reached its limit outside any pass (while the program was compiled
        // into graphs). The pass driver and the graph builder report theirs; this is the rest.
        // It is a limit the program ran into, told as a diagnostic with the space, the usage,
        // the limit and the setting that raises it.
        setPipelineStage("compile");
        try {
            auto diag = ctx->runtimeDiagSink()->of(RuntimeDiag::MemoryExhausted);
            if (e.origin() != camel::source::kInvalidOriginId) {
                diag.atOrigin(e.origin());
            }
            diag.commit(std::string(), std::string(e.what()));
        } catch (const DiagnosticsLimitExceededBaseException &) {
            // The sink stops at its first error; the diagnostic is recorded and dumped below.
        }
        setPipelineStage("");
        ctx->runtimeDiagSink()->dump(diagOut, useJsonFormat);
        return 1;
    } catch (const camel::runtime::NodeInputLimitExceeded &e) {
        // A graph node past the 65535 inputs a node record addresses, outside any pass: the program
        // was encoded into graphs. It is the same resource limit the pass driver reports, at the
        // node's own source origin; the compile-time path has no pass to name, so the stage is
        // "compile" and the report carries the node's position.
        if (!ctx) {
            reportInternalError(e.what());
            return 1;
        }
        setPipelineStage("compile");
        try {
            auto diag = ctx->runtimeDiagSink()->of(RuntimeDiag::NodeInputLimitExceeded);
            if (e.origin() != camel::source::kInvalidOriginId) {
                diag.atOrigin(e.origin());
            }
            diag.commit(e.node(), e.inputs());
        } catch (const DiagnosticsLimitExceededBaseException &) {
            // The sink stops at its first error; the diagnostic is recorded and dumped below.
        }
        setPipelineStage("");
        ctx->runtimeDiagSink()->dump(diagOut, useJsonFormat);
        return 1;
    } catch (exception &e) {
        // An exception that is not a diagnostic and was not raised inside a pass (the pass
        // driver reports those itself): a state this version does not build, its text printed with
        // it (never bare, as in a line reading `bad any_cast`), the program not blamed, and the
        // text never asking the reader to send it. JSON output stays a diagnostics array.
        reportInternalError(e.what());
        ASSERT(false, e.what());
        return 1;
    } catch (...) {
        diagOut << "Unknown error occurred." << endl;
        ASSERT(false, "Unknown error occurred.");
        return 1;
    }

    return 0;
}

#ifdef _WIN32
int wmain(int argc, wchar_t *argv[]) {
#else
int main(int argc, char *argv[]) {
#endif
    installCrashReport();
    // Before the first call into libcamel: on Windows the executable loads libcamel.dll lazily
    // (/DELAYLOAD), and initialize() is what adds the directories it is found in. A call made
    // earlier ends the process with "module not found" (0xC06D007E) before any output.
    // initialize() is idempotent; runCommand's ScopedRuntime calls it again.
    // `CAMEL_HOME` is checked first, before the library it would locate: it is the one environment
    // variable that picks the installation a run reads its standard library from, and a value that
    // does not name an installation is an error about that variable, not a "module not found"
    // somewhere later (design principles: an illegal value is an error, and the message says which
    // value).
    if (const std::string problem = camel::utils::camelHomeProblem(); !problem.empty()) {
        std::cerr << "Error: " << problem << std::endl;
        return 1;
    }
    camel::initialize();
    // The runtime library installs what it contributes here, at startup, and not while it
    // loads: a pass registers from this entry (`camel/runtime/install.h`, S2 of the split
    // design), so a static library contributes every kernel it was compiled with.
    camel::boot();
    camel_install_compiler_provider();
    installCpuReport();
    // The command line is UTF-8 from here on: on Windows `wmain` is what receives it as UTF-16,
    // and the narrow `main` form is decoded in the process code page (see command_line.h).
    std::vector<std::string> arguments = camel::utils::utf8Arguments(argc, argv);
    // `--time-phases` (report to standard error) and `--time-phases=<file>` are taken out of
    // argv here, before the argument parser runs, so that the report covers the start of the
    // run as well. The file is joined to the option: a separate value would take the program
    // that follows for the file, and the report would be written over the program.
    //
    // `-I` / `--include` are taken out the same way. clipp's repeatable value parameter keeps
    // consuming the non-option arguments that follow it, so `camel -I root prog.cml` handed
    // `prog.cml` to `-I` as a second root and left the run without an input file. One root per
    // occurrence, in command-line order, is the promised form (docs/cli.md).
    // `--no-cache` and `--cache-dir` are taken out before the argument parser runs, for the same
    // reason as the words above: they have to hold before the first module is loaded. The reading
    // is the one the debugger shares (`cache_options.h`).
    camel_cli::CacheOptions cacheOptions;
    std::string cacheError;
    std::optional<std::string> timePhasesPath;
    std::vector<std::string> remaining =
        camel_cli::takeCacheOptions(arguments, cacheOptions, cacheError);
    if (!cacheError.empty()) {
        std::cerr << cacheError << std::endl;
        return 1;
    }
#if !defined(NDEBUG)
    const std::size_t commandStackBytes =
        debugCommandStackBytes(requestedMaxRecursionDepth(remaining));
#endif
    Run::noCache       = cacheOptions.noCache;
    Run::cacheDir      = cacheOptions.cacheDir;
    Run::cacheRootOnly = cacheOptions.rootOnly;
    std::vector<char *> args;
    for (size_t i = 0; i < remaining.size(); ++i) {
        std::string &arg = remaining[i];
        if (i > 0 && arg == "--time-phases") {
            timePhasesPath = "-";
        } else if (i > 0 && arg.starts_with("--time-phases=")) {
            timePhasesPath = std::string(arg.substr(std::string_view("--time-phases=").size()));
        } else if (i > 0 && (arg == "-I" || arg == "--include")) {
            if (i + 1 >= remaining.size()) {
                std::cerr << "Error: " << arg << " requires a directory." << std::endl;
                return 1;
            }
            Run::includeDirs.push_back(remaining[++i]);
        } else if (i > 0 && arg.starts_with("--include=")) {
            std::string dir = arg.substr(std::string_view("--include=").size());
            if (dir.empty()) {
                std::cerr << "Error: --include requires a directory." << std::endl;
                return 1;
            }
            Run::includeDirs.push_back(std::move(dir));
        } else if (i > 0 && arg.size() > 2 && arg.starts_with("-I")) {
            Run::includeDirs.push_back(arg.substr(2));
        } else {
            // The parser only reads an argument; the strings above outlive the call.
            args.push_back(arg.data());
        }
    }
    // The directory is made and proved writable before the first unit is looked at. A run that
    // also said `--no-cache` touches no cache at all, so that path is not made then.
    if (!camel_cli::applyCacheOptions(cacheOptions, cacheError)) {
        std::cerr << cacheError << std::endl;
        return 1;
    }
    args.push_back(nullptr);
    // The phase recorder keeps to the thread that enabled it: scopes opened on another thread
    // are ignored (camel/utils/phase_timer.h). The request is therefore enabled on the thread
    // that runs the command, which is the caller's thread except in a debug build (below). The
    // teardown phase opens from a destructor near the end of runCommand and closes
    // here, on the same thread, after the objects the command owns are gone.
    auto command = [&]() -> int {
        phase::enableFromEnvironment();
        if (timePhasesPath) {
            phase::enable(*timePhasesPath);
        }
        const int code = runCommand(static_cast<int>(args.size()) - 1, args.data());
        phase::closeOpen();
        return code;
    };
    int code = 0;
#if !defined(NDEBUG)
    // The limits of the language are fixed numbers -- 1000 open calls, 448 expression layers,
    // 128 nested static expansions -- and a debug build has to meet them where a release build
    // does (docs/cli.md, "Resource limits"). Its frames are unoptimised: on x86-64 an
    // interpreted call nests about 8 KiB of native stack (a release build's about 1.6 KiB) and
    // the build of 128 nested static expansions about 64 KiB each, more than the 7.75 MiB an
    // 8 MiB main thread leaves usable above the guard's fixed 256 KiB margin; so on the main
    // thread the guard would answer "the native stack of the thread ... is full" before 1000
    // open calls and before 128 expansions. Linux and macOS have no linker option for the main
    // thread's stack, and Windows links its tools with 192 MiB in every configuration. A debug
    // build runs the command on a thread sized from this run's recursion limit: the default
    // limit keeps the 32 MiB floor the compile-time limits need, and a raised limit adds the
    // measured per-call upper bound. The request is capped at 64 MiB, which still meets the
    // guard before a native recursion of 900000 levels under a limit of 1000000 (compiled
    // `depth` at about 80 bytes a level takes about 69 MiB for those levels, more than the
    // 63.75 MiB the cap leaves usable). A release build stays on the main thread.
    camel::utils::BigStackThread thread(commandStackBytes, [&] { code = command(); });
    thread.join();
#else
    code = command();
#endif
    phase::report();
    return code;
}
