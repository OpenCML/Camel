// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <iostream>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "build_stamp.h"
#include "cache_options.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/rtdata/collection.h"
#include "camel/core/trace.h"
#include "camel/execute/cpu_isa.h"
#include "camel/execute/devices.h"
#include "camel/execute/limits.h"
#include "camel/execute/pass.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/profile/build_mode.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_manager.h"
#include "camel/utils/log.h"
#include "camel/utils/path.h"
#include "camel/utils/str.h"
#include "clipp/clipp.h"
#include "config.h"
#include "gpu_info.h"
#include "opencmlrc.h"

#include <filesystem>

using namespace clipp;
using namespace std;
namespace fs = std::filesystem;

namespace {

/// The word the version line names a build by. The switch that compiles the run-time diagnostics in
/// is the same one that names the build here, so the line cannot say "Build" about a build that
/// keeps the counters: a reader of `--version` learns what the binary can answer, not where it was
/// collected or which configuration its caller asked for.
const char *camelBuildWord() {
    if constexpr (camel::profile::kProfile) {
        return "Profile";
    }
#ifdef NDEBUG
    return "Build";
#else
    return "Debug";
#endif
}

LogLevel parseLogLevelToken(std::string_view s) {
    std::string t(strutil::trim(s));
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) {
        return static_cast<char>(::tolower(c));
    });
    if (t == "trace")
        return LogLevel::Trace;
    if (t == "debug")
        return LogLevel::Debug;
    if (t == "info")
        return LogLevel::Info;
    if (t == "warn" || t == "warning")
        return LogLevel::Warn;
    if (t == "fatal")
        return LogLevel::Fatal;
    if (t == "off")
        return LogLevel::Off;
    std::cerr << "Unknown log level: '" << s << "'" << std::endl;
    std::exit(1);
}

LogCategoryPreset parseLogPresetToken(std::string_view s) {
    std::string t(strutil::trim(s));
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) {
        return static_cast<char>(::tolower(c));
    });
    if (t.empty() || t == "none")
        return LogCategoryPreset::None;
    if (t == "wall")
        return LogCategoryPreset::Wall;
    if (t == "extra")
        return LogCategoryPreset::Extra;
    std::cerr << "Unknown --log-preset: '" << s << "'" << std::endl;
    std::exit(1);
}

std::vector<std::string> splitCommaScopes(std::string_view s) {
    std::vector<std::string> out;
    std::string acc;
    for (char c : s) {
        if (c == ',') {
            std::string p(strutil::trim(acc));
            if (!p.empty())
                out.push_back(std::move(p));
            acc.clear();
        } else {
            acc += c;
        }
    }
    std::string p(strutil::trim(acc));
    if (!p.empty())
        out.push_back(std::move(p));
    return out;
}

bool parseTimeitSpecValue(
    std::string_view spec, std::string &outPassName, unsigned int &outIterations) {
    const std::string trimmed(strutil::trim(spec));
    const size_t slashPos = trimmed.rfind('/');
    if (slashPos == std::string::npos || slashPos == 0 || slashPos + 1 >= trimmed.size()) {
        std::cerr << "Invalid --timeit value: '" << spec
                  << "'. Expected format '<pass>/<iterations>'." << std::endl;
        return false;
    }

    outPassName = strutil::trim(trimmed.substr(0, slashPos));
    const std::string countToken(strutil::trim(trimmed.substr(slashPos + 1)));
    if (outPassName.empty() || countToken.empty()) {
        std::cerr << "Invalid --timeit value: '" << spec
                  << "'. Expected format '<pass>/<iterations>'." << std::endl;
        return false;
    }

    unsigned int parsedIterations = 0;
    const char *begin             = countToken.data();
    const char *end               = countToken.data() + countToken.size();
    auto [ptr, ec]                = std::from_chars(begin, end, parsedIterations);
    if (ec != std::errc() || ptr != end || parsedIterations == 0) {
        std::cerr << "Invalid --timeit iteration count in '" << spec
                  << "'. Iterations must be a positive integer." << std::endl;
        return false;
    }

    outIterations = parsedIterations;
    return true;
}

/// Reads a depth limit given by `option` (its raw text in `optionText`; empty when the option
/// is absent) or else by the environment variable `envName`. `out` gets the option's value;
/// the environment's is read where it is used (camel::execute::recursionLimit) and is only
/// checked here. False, with a message on stderr, when the text in effect is no limit.
bool readDepthLimit(const std::string &optionText, const char *option, size_t &out) {
    const auto refuse = [](const char *what, std::string_view text) {
        std::cerr << "Invalid " << what << " value: '" << text
                  << "'. Expected an integer from 1 to " << camel::execute::kMaxDepthLimit << "."
                  << std::endl;
        return false;
    };
    if (!optionText.empty()) {
        const auto value = camel::execute::parseDepthLimit(optionText);
        if (!value) {
            return refuse(option, optionText);
        }
        out = *value;
        return true;
    }
    return true;
}

/// As readDepthLimit, for the rounds of a loop (a wider range).
bool readRoundLimit(const std::string &optionText, const char *option, size_t &out) {
    const auto refuse = [](const char *what, std::string_view text) {
        std::cerr << "Invalid " << what << " value: '" << text
                  << "'. Expected an integer from 1 to " << camel::execute::kMaxRoundsLimit << "."
                  << std::endl;
        return false;
    };
    if (!optionText.empty()) {
        const auto value = camel::execute::parseRoundLimit(optionText);
        if (!value) {
            return refuse(option, optionText);
        }
        out = *value;
        return true;
    }
    return true;
}

/// The largest limit a memory option accepts, in megabytes (1 TiB): a value that is not a
/// positive integer below it is no limit.
constexpr size_t kMaxMemoryOptionMb = size_t{1} << 20;

/// One word of a list option: `kind=minor` is the key `kind` with the value `minor`, a bare
/// `moves` is a key with no value.
struct SpecWord {
    std::string key;
    std::string value;
};

/// The words of `--gc-stress kind=minor,alloc=1000`: commas separate them, empty ones are skipped.
std::vector<SpecWord> splitSpec(const std::string &spec) {
    std::vector<SpecWord> words;
    size_t begin = 0;
    while (begin <= spec.size()) {
        const size_t comma     = spec.find(',', begin);
        const size_t end       = comma == std::string::npos ? spec.size() : comma;
        const std::string word = spec.substr(begin, end - begin);
        if (!word.empty()) {
            const size_t equals = word.find('=');
            words.push_back(
                equals == std::string::npos
                    ? SpecWord{word, ""}
                    : SpecWord{word.substr(0, equals), word.substr(equals + 1)});
        }
        if (comma == std::string::npos) {
            break;
        }
        begin = comma + 1;
    }
    return words;
}

/// A number an option took: 0 is "the default", and the upper bound is what the option can mean.
bool readNumberOption(
    const std::string &text, const char *option, size_t &out, unsigned long long maximum) {
    unsigned long long value = 0;
    auto [ptr, ec]           = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || ec != std::errc() || ptr != text.data() + text.size() || value > maximum) {
        std::cerr << "Invalid " << option << " value: '" << text
                  << "'. Expected a number from 0 to " << maximum << " (0: the default)."
                  << std::endl;
        return false;
    }
    out = static_cast<size_t>(value);
    return true;
}

/// `on`/`off` (also `true`/`false`, `1`/`0`) for an option.
bool readSwitchOption(const std::string &text, const char *option, bool &out) {
    if (text == "on" || text == "true" || text == "1") {
        out = true;
        return true;
    }
    if (text == "off" || text == "false" || text == "0") {
        out = false;
        return true;
    }
    std::cerr << "Invalid " << option << " value: '" << text << "'. Expected on or off."
              << std::endl;
    return false;
}

bool readMegabyteLimit(const std::string &text, const char *option, size_t &out) {
    if (text.empty()) {
        return true;
    }
    unsigned long long megabytes = 0;
    const char *begin            = text.data();
    const char *end              = text.data() + text.size();
    auto [ptr, ec]               = std::from_chars(begin, end, megabytes);
    if (ec != std::errc() || ptr != end || megabytes == 0 || megabytes > kMaxMemoryOptionMb) {
        std::cerr << "Invalid " << option << " value: '" << text
                  << "'. Expected a number of megabytes from 1 to " << kMaxMemoryOptionMb << "."
                  << std::endl;
        return false;
    }
    out = static_cast<size_t>(megabytes);
    return true;
}

/// Left-to-right over argv: last `--log-level` / `-v*` wins; then applies preset/include and stderr
/// sink.
void applyCamelCliLogging(int argc, char **argv) {
    static std::atomic<bool> stderrSinkRegistered{false};

    LogLevel lastLevel      = LogLevel::Fatal;
    std::string lastPreset  = "none";
    std::string lastInclude = "";

    for (int i = 1; i < argc; ++i) {
        std::string_view a = argv[i];
        if (a == "-l" || a == "--log-level") {
            if (i + 1 < argc)
                lastLevel = parseLogLevelToken(argv[++i]);
            continue;
        }
        if (a == "--log-preset") {
            if (i + 1 < argc)
                lastPreset = argv[++i];
            continue;
        }
        if (a == "--log-include") {
            if (i + 1 < argc)
                lastInclude = argv[++i];
            continue;
        }
        if (a == "-vvvv") {
            lastLevel = LogLevel::Trace;
            continue;
        }
        if (a == "-vvv") {
            lastLevel = LogLevel::Debug;
            continue;
        }
        if (a == "-vv") {
            lastLevel = LogLevel::Info;
            continue;
        }
        if (a == "-v" || a == "--verbose") {
            lastLevel = LogLevel::Warn;
            continue;
        }
    }

    Logger::SetGlobalLogThreshold(lastLevel);
    Logger::SetLogCategoryPreset(parseLogPresetToken(lastPreset));
    if (!lastInclude.empty())
        Logger::SetScopeAllowPrefixes(splitCommaScopes(lastInclude));
    else
        Logger::SetScopeAllowPrefixes({});

    if (lastLevel != LogLevel::Off) {
        Logger::SetColorEnabled(true);
        bool expected = false;
        if (stderrSinkRegistered.compare_exchange_strong(expected, true))
            Logger::AddOutputStream(&std::cerr);
    }
}

const char *kWarningOptionsHelp =
    "\nWARNINGS\n"
    "        -Wno-<name>        do not report the warning <name> (e.g. -Wno-ignored-side-effect)\n"
    "        -Wnone             report no warnings\n"
    "        -Werror            report every warning as an error\n"
    "        -Werror=<name>     report the warning <name> as an error\n"
    "        -Wno-error=<name>  keep <name> a warning under -Werror\n"
    "        <name> is a diagnostic name as `camel explain` prints it; case, '-' and '_' are ignored.\n";

/// `--time-phases` is taken out of argv by main() before the parser runs (camel-cli/main.cpp).
const char *kMeasurementOptionsHelp =
    "\nMEASUREMENT\n"
    "        --time-phases         write the time of each phase of the run as JSON to stderr\n"
    "        --time-phases=<file>  write it to <file> (also: CAMEL_TIME_PHASES=<file>); with\n"
    "                              the counting allocator shim preloaded, also the allocations\n";

} // namespace

int exitCode = 0;

namespace CmdLineArgs {
Command selectedCommand = Command::Run;

namespace Global {
string logLevelArg;
} // namespace Global

namespace Diag {
string format               = "";
string color                = "auto";
int maxErrors               = camel::core::error::kDefaultMaxErrors;
int maxWarnings             = 1000;
vector<string> warningSpecs = {};
string explain              = "";
} // namespace Diag

namespace Run {
string outputFile               = "";
string package                  = "";
string schedular                = "";
string errorFormat              = ""; // from --diag-format; "" = not given; see Diag::format
string stdLibPath               = ""; // "" means use the default path
vector<string> includeDirs      = {}; // Include directories
vector<string> targetFiles      = {};
vector<string> passes           = {}; // from --passes comma-separated or positional
string passesOpt                = ""; // raw --passes "a,b,c"
string timeitSpec               = ""; // raw --timeit "std::jit/10"
string inputFile                = ""; // from --input (alternative to first positional as file)
string resolvedInputPath        = ""; // computed: inputFile or targetFiles[0]
vector<string> resolvedPassList = {}; // computed: passes or derived from targetFiles
vector<string> fallbackPasses   = {::runPassName()};
string runPassTarget            = ""; // passes.run; "" = the kernel's default target
string timeitPass               = "";
unsigned int timeitIterations   = 0;
bool timeitEnabled              = false;
string dumpAfterEachPassDir     = "";
vector<string> entryArgs        = {};

bool profile       = false;
bool noCache       = false;
string cacheDir    = "";    // --cache-dir <path>; "" = __cmc__ beside each source
bool cacheRootOnly = false; // --cache-root-only: read only the cache root, never beside a source
bool semanticOnly  = false;
int maxThreads     = -1; // -1 means use the maximum number of threads

string maxRecursionDepthOpt = ""; // raw --max-recursion-depth
string maxMacroDepthOpt     = ""; // raw --max-macro-depth
string maxStaticRoundsOpt   = ""; // raw --max-static-rounds
string commitCheck          = ""; // --commit-check tiered|all ("" = not given)
string gcSpec = ""; // raw --gc (kind=...,large_threshold_kb=...,large_budget_mb=...,graph_mb=...)
string spacesSpec =
    ""; // raw --spaces (block_mb=...,segment_kb=...,meta_mb=...,graph_mb=...,perm_mb=...)
string blockLimitOpt       = ""; // from --spaces block_mb=... (megabytes)
string graphGcMbOpt        = ""; // from --gc graph_mb=... (megabytes)
string gcKindOpt           = ""; // from --gc kind=... (mark-sweep or count)
string gcLargeThresholdOpt = ""; // from --gc large_threshold_kb=...
string gcLargeBudgetOpt    = ""; // from --gc large_budget_mb=...
string gcGrowthPercentOpt  = ""; // from --gc growth_percent=...
string gcHeapLimitOpt      = ""; // from --gc heap_limit_mb=...
string spaceSegmentKbOpt   = ""; // from --spaces segment_kb=...
string metaSpaceLimitOpt   = ""; // from --spaces meta_mb=...
string graphSpaceLimitOpt  = ""; // from --spaces graph_mb=...
string permSpaceLimitOpt   = ""; // from --spaces perm_mb=...
string gcStressOpt         = ""; // raw --gc-stress (alloc=...,safepoint=...)
string gcCheckOpt          = ""; // raw --gc-check (verify=..., mark, config, foreign)
string collOpt             = ""; // raw --coll (leaf=...,fanout=...,pad=...,validate=...)
string nativeStackGuardOpt = ""; // raw --native-stack-guard (on|off)
string devicesOpt          = ""; // raw --devices (cpu|ordinal[,ordinal...])
string tensorIsaOpt        = ""; // raw --tensor-isa (native|generic)
string profileModeOpt      = ""; // raw --profile-mode (normal|full)
size_t maxRecursionDepth   = 0;  // 0: not given on the command line
size_t maxMacroDepth       = 0;
size_t maxStaticRounds     = 0;
} // namespace Run

namespace Check {
bool lexical          = false; // Whether to check lexical errors
bool syntaxOnly       = false; // Whether to check syntax only
bool ignoreDefiFile   = false; // Whether to ignore the definition file
string configFilePath = "";    // Configuration file path
} // namespace Check

namespace CheckModule {
string baseline    = ""; // Empty: the baseline stands beside the module as `<module>.interface.tsv`
bool writeBaseline = false; // Record the current interface and stop
} // namespace CheckModule

namespace Inspect {
bool dumpTokens      = false; // Whether to dump tokens
bool dumpCST         = false; // Whether to dump Concrete Syntax Tree
bool dumpAST         = false; // Whether to dump Abstract Syntax Tree
bool dumpGCT         = false; // Whether to dump Graph Construction Tree
bool dumpGIR         = false; // Whether to dump Graph Intermediate Representation
bool dumpTNS         = false; // Whether to dump Topological Node Sequence
bool dumpOps         = false; // Whether to dump the operators of the imported modules
bool dumpInstances   = false; // Whether to dump the index semantics of every operator node
bool dumpFacts       = false; // Whether to compute and dump the graph facts of the program
std::string factKind = "";    // The one kind `--fact` names, empty when no kind was named
bool dumpTags        = false; // Whether to dump the tags the program declares
bool dumpAttrs       = false; // Whether to dump the attribute-fate table and check its coverage
bool dumpTies        = false; // Whether to dump the canonical numbering's tie groups
bool dumpCopies      = false; // Whether to dump what the plan decided about every update node
bool dumpReuse =
    false; // Whether to dump each operator node's uses, last use and the run's reuse counts
bool dumpLoopState =
    false;             // Whether to dump, per loop state, the plan's decision beside the build's
bool dumpLoopStateWhy =
    false; // With --loop-state, whether to name the condition that answered not in place
bool geneCode = false; // Whether to generate code from GIR
int passUntil = -1;    // Pass until the given pass
} // namespace Inspect

} // namespace CmdLineArgs

using namespace CmdLineArgs;
using namespace CmdLineArgs::Run;
using namespace CmdLineArgs::Check;
using namespace CmdLineArgs::CheckModule;
using namespace CmdLineArgs::Inspect;

namespace {

/// Removes the -W... arguments from argv and records them (without "-W") in Diag::warningSpecs.
/// Only arguments in front of the first positional one after which passes follow are options;
/// a pass is never named -W..., so the whole argv is scanned.
std::vector<char *> takeWarningArguments(int argc, char *argv[]) {
    std::vector<char *> rest;
    for (int i = 0; i < argc; ++i) {
        std::string_view a = argv[i];
        if (i > 0 && a.size() > 2 && a.starts_with("-W")) {
            Diag::warningSpecs.emplace_back(a.substr(2));
        } else {
            rest.push_back(argv[i]);
        }
    }
    return rest;
}

/// Turns the diagnostics options into the process-wide render configuration and warning
/// policy. Returns false (after printing why) on a value or a warning name that does not exist.
bool applyDiagnosticOptions() {
    using namespace camel::core::error;

    // Format: `--diag-format`, the same option in every command, and the only place it comes
    // from. The format changes what a run prints, and a setting that changes output does not come
    // from the environment (design principles 10.3;
    // docs/design/tooling/cli.cn.md 4): the same command line gives the same
    // result on every machine.
    std::string format = Run::errorFormat.empty() ? std::string("text") : Run::errorFormat;
    if (format != "text" && format != "short" && format != "json") {
        std::cerr << "Error: unknown diagnostics format '" << format
                  << "'. Expected text, short or json." << std::endl;
        return false;
    }
    Diag::format = format;

    ColorMode color = ColorMode::Auto;
    if (Diag::color == "always") {
        color = ColorMode::Always;
    } else if (Diag::color == "never") {
        color = ColorMode::Never;
    } else if (Diag::color != "auto") {
        std::cerr << "Error: unknown --color value '" << Diag::color
                  << "'. Expected auto, always or never." << std::endl;
        return false;
    }
    setDiagnosticRenderConfig(format == "short" ? DiagFormat::Short : DiagFormat::Rich, color);

    if (Diag::maxErrors < 0 || Diag::maxWarnings < 0) {
        std::cerr << "Error: --max-errors and --max-warnings take a non-negative number."
                  << std::endl;
        return false;
    }

    // Warning names are checked against the catalog: a misspelt -Wno-<name> that silently did
    // nothing would be worse than no option. The catalog is built when the first name is checked,
    // so a run that names no warning does not pay for it.
    std::vector<std::string> known;
    bool catalogRead = false;
    auto checkName   = [&](const std::string &spec, const std::string &name) {
        if (!catalogRead) {
            for (const DiagCatalogEntry &entry : diagnosticCatalog()) {
                if (entry.severity == Severity::Warn) {
                    known.push_back(normalizeDiagnosticName(entry.name));
                }
            }
            catalogRead = true;
        }
        const std::string key = normalizeDiagnosticName(name);
        if (std::find(known.begin(), known.end(), key) != known.end()) {
            return true;
        }
        std::cerr << "Error: -W" << spec << ": no warning is named '" << name
                  << "'. The warnings are:";
        for (const DiagCatalogEntry &entry : diagnosticCatalog()) {
            if (entry.severity == Severity::Warn) {
                std::cerr << " " << entry.name;
            }
        }
        std::cerr << std::endl;
        return false;
    };
    WarningPolicy policy;
    policy.maxShown = static_cast<size_t>(Diag::maxWarnings);
    for (const std::string &spec : Diag::warningSpecs) {
        if (spec == "error") {
            policy.allAsErrors = true;
        } else if (spec == "none") {
            policy.disableAll = true;
        } else if (spec.starts_with("error=")) {
            if (!checkName(spec, spec.substr(6)))
                return false;
            policy.asErrors.push_back(spec.substr(6));
        } else if (spec.starts_with("no-error=")) {
            if (!checkName(spec, spec.substr(9)))
                return false;
            policy.notAsErrors.push_back(spec.substr(9));
        } else if (spec.starts_with("no-")) {
            if (!checkName(spec, spec.substr(3)))
                return false;
            policy.disabled.push_back(spec.substr(3));
        } else {
            std::cerr << "Error: unknown option -W" << spec << "." << kWarningOptionsHelp;
            return false;
        }
    }
    setWarningPolicy(std::move(policy));
    return true;
}

/// `camel explain`: prints the catalog entry named by `target` (a name, with or without the type
/// prefix, or a code such as 0x04000002). Returns false when nothing matches.
bool explainDiagnostic(const std::string &target) {
    using namespace camel::core::error;
    const std::string key = normalizeDiagnosticName(target);
    uint32_t code         = 0;
    bool isCode           = false;
    if (target.starts_with("0x") || target.starts_with("0X")) {
        const char *begin = target.data() + 2;
        const char *end   = target.data() + target.size();
        auto [ptr, ec]    = std::from_chars(begin, end, code, 16);
        isCode            = ec == std::errc() && ptr == end;
    }
    bool found = false;
    for (const DiagCatalogEntry &entry : diagnosticCatalog()) {
        if (isCode ? entry.code != code : normalizeDiagnosticName(entry.name) != key) {
            continue;
        }
        if (found) {
            cout << "\n";
        }
        found = true;
        // The templates of every type but RuntimeDiag are std::format strings, in which a
        // literal brace is written twice.
        auto literal = [&](std::string text) {
            if (entry.type == DiagType::RuntimeDiag) {
                return text;
            }
            for (const char *doubled : {"{{", "}}"}) {
                for (size_t at = text.find(doubled); at != std::string::npos;
                     at        = text.find(doubled, at + 1)) {
                    text.erase(at, 1);
                }
            }
            return text;
        };
        cout << to_string(entry.type) << "::" << entry.name << "  (0x"
             << Diagnostic::hex8(entry.code) << ", " << to_string(entry.severity) << ")\n\n"
             << "  message: " << literal(entry.message) << "\n";
        if (!entry.suggestion.empty()) {
            cout << "  help:    " << literal(entry.suggestion) << "\n";
        }
        cout << "\n  {0}, {1}, ... stand for the values a concrete report fills in. A triggering "
                "example is in docs/diagnostics.md.\n";
    }
    if (!found) {
        std::cerr << "Error: no diagnostic is named or numbered '" << target
                  << "'. docs/diagnostics.md lists them all." << std::endl;
    }
    return found;
}

/// The two places a run's collected spaces and its other spaces are set: `--gc
/// large_threshold_kb=4,...` and `--spaces block_mb=2048,segment_kb=...`. Each word is
/// one setting, named as the table lists it; a key neither knows is refused here rather than
/// silently ignored.
/// One sentence for every option that reads key=value words: a space around a word is a typo, not
/// a name, so it is said so and the word is printed as it is written (`--gc a=1,b=2`, without the
/// space the writer put after a comma). The word is still refused -- what changes is only what the
/// run says about it. Returns false, so a caller can `return` it.
bool explainCommaSpace(
    const char *option, const std::string &raw, const std::string &value,
    const std::vector<std::string> &names) {
    std::string trimmed = raw;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front()))) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
        trimmed.pop_back();
    }
    for (const auto &name : names) {
        if (trimmed == name) {
            std::cerr << "Invalid " << option << " key: '" << raw
                      << "'. A comma separates the words and no space follows it: write '" << option
                      << " " << trimmed << "=" << (value.empty() ? "..." : value) << "'"
                      << std::endl;
            return false;
        }
    }
    std::cerr << "Invalid " << option << " key: '" << raw << "'. Expected " << names.front();
    for (size_t i = 1; i < names.size(); ++i) {
        std::cerr << ", " << names[i];
    }
    std::cerr << "." << std::endl;
    return false;
}
bool applyMachineSpecs() {
    struct Key {
        const char *name;
        std::string *target;
    };
    const Key gcKeys[] = {
        {"large_threshold_kb", &Run::gcLargeThresholdOpt},
        {"large_budget_mb", &Run::gcLargeBudgetOpt},
        {"growth_percent", &Run::gcGrowthPercentOpt},
        {"heap_limit_mb", &Run::gcHeapLimitOpt},
        {"graph_mb", &Run::graphGcMbOpt},
        {"kind", &Run::gcKindOpt},
    };
    const Key spaceKeys[] = {
        {"block_mb", &Run::blockLimitOpt},
        {"segment_kb", &Run::spaceSegmentKbOpt},
        {"meta_mb", &Run::metaSpaceLimitOpt},
        {"graph_mb", &Run::graphSpaceLimitOpt},
        {"perm_mb", &Run::permSpaceLimitOpt},
    };
    const auto take =
        [](const char *option, const std::string &spec, const Key *keys, size_t count) {
            for (const auto &word : splitSpec(spec)) {
                const Key *found = nullptr;
                for (size_t i = 0; i < count; ++i) {
                    if (word.key == keys[i].name) {
                        found = &keys[i];
                        break;
                    }
                }
                if (found == nullptr) {
                    std::vector<std::string> names;
                    names.reserve(count);
                    for (size_t i = 0; i < count; ++i) {
                        names.emplace_back(keys[i].name);
                    }
                    return explainCommaSpace(option, word.key, word.value, names);
                }
                if (word.value.empty()) {
                    std::cerr << "Invalid " << option << " word: '" << word.key
                              << "'. Expected key=value." << std::endl;
                    return false;
                }
                *found->target = word.value;
            }
            return true;
        };
    return take("--gc", Run::gcSpec, gcKeys, std::size(gcKeys)) &&
           take("--spaces", Run::spacesSpec, spaceKeys, std::size(spaceKeys));
}

/// clipp's positional parameter accepts any non-empty text, so an option it does not know
/// (`--bogus`, `-x`) is taken for the input file. Report it as an unknown option instead; a
/// file whose name really begins with '-' is written './-name'.
bool rejectUnknownOptions() {
    for (const string &arg : Run::targetFiles) {
        if (arg.size() > 1 && arg.front() == '-') {
            std::cerr << "Error: unknown option '" << arg
                      << "'. Run 'camel --help' for the options accepted." << std::endl;
            exitCode = 1;
            return false;
        }
    }
    return true;
}

} // namespace

bool parseArgs(int argc, char *argv[], ParsedOptions &options) {
    // An option the command line no longer has is refused by the parser itself: a long word
    // matches an option name whole (see `parameter::match` in third_party/clipp), so a spelling
    // that was renamed or merged into a subcommand reaches the unknown-option report below
    // instead of being read as the option it begins with, with the rest attached to it.
    const bool startupProfile = std::getenv("CAMEL_STARTUP_PROFILE") != nullptr;
    auto startupLast          = std::chrono::steady_clock::now();
    auto startupMark          = [&](const char *stage) {
        if (!startupProfile)
            return;
        const auto now = std::chrono::steady_clock::now();
        std::cerr << "ARGS " << stage << " "
                  << std::chrono::duration<double, std::micro>(now - startupLast).count() << "us\n";
        startupLast = std::chrono::steady_clock::now();
    };
    bool showVersion           = false; // Version information
    bool showGpuInfo           = false;
    bool showHelp              = false; // Help information
    bool showDocs              = false; // Documentation information
    vector<string> docsModules = {};    // `camel docs [<module>]: which module's documentation
    bool showAbout             = false; // About information
    bool showZen               = false; // Show Zen of Camel

    std::string logPresetConsumed;
    std::string logIncludeConsumed;
    std::string traceConsumed;

    auto globalOps =
        (option("-vvvv") % "log threshold: trace (shortcut)",
         option("-vvv") % "log threshold: debug (shortcut)",
         option("-vv") % "log threshold: info (shortcut)",
         (option("-v", "--verbose") % "log threshold: warn (shortcut)"),
         ((option("-l", "--log-level") & value("level", Global::logLevelArg)) %
          "fatal|warn|info|debug|trace|off (default: fatal)"),
         ((option("--log-preset") & value("preset", logPresetConsumed)) %
          "scope filter preset: none|wall|extra"),
         ((option("--log-include") & value("scopes", logIncludeConsumed)) %
          "comma-separated scope prefixes (overrides preset list)"),
         ((option("--trace") & value("areas", traceConsumed)) %
          "print the compiler's step-by-step readings for these areas, comma-separated: "
          "transforms|plan|effects|fold (default: none)"));

    // How diagnostics are reported, for every command that compiles. The -W... options are
    // taken out of argv before clipp sees it (applyWarningArguments): their value is joined to
    // the flag, which clipp cannot express.
    auto diagOps =
        ((option("--diag-format") & value("format", Run::errorFormat)) %
             "diagnostics format: text (default), short or json; the same option in every command",
         (option("--color") & value("when", Diag::color)) %
             "colours in diagnostics: auto (only on a terminal), always or never",
         (option("--max-errors") & integer("n", Diag::maxErrors)) %
             "compile errors reported before giving up (default 20; 0: no limit)",
         (option("--max-warnings") & integer("n", Diag::maxWarnings)) %
             "warnings shown (default 1000); further ones are counted, not printed");

    auto run =
        (option("-P", "--profile").set(profile) %
             "record a trace of the stages into profile_reports/ (debug builds only: a release "
             "build accepts the option and writes nothing)",
         (option("-S", "--scheduler") & value("scheduler type", schedular)) % "scheduler type",
         (option("-t", "--threads") & integer("max threads", maxThreads)) % "max threads",
         (option("--max-recursion-depth") & value("calls", maxRecursionDepthOpt)) %
             "limit on calls open at once that are not tail calls (default: 1000 on every "
             "scheduler)",
         (option("--max-macro-depth") & value("calls", maxMacroDepthOpt)) %
             "limit on nested calls while std::macro evaluates a call (default: 64)",
         (option("--max-static-rounds") & value("rounds", maxStaticRoundsOpt)) %
             "limit on the rounds one loop may run while it is evaluated ahead of time, for "
             "std::macro and the build-time evaluator alike (default: 1000000)",
         (option("--commit-check") & value("tiered|all", commitCheck)) %
             "which graphs a commit checks: tiered (default) asks the graphs the commit "
             "re-encoded, "
             "the questions their edits owe; all asks every graph of the program every question",
         (option("--gc") & value("key=value,...", gcSpec)) %
             "the collected spaces of a run, as key=value words: "
             "kind=mark-sweep|count (mark-sweep is the default; count lets the counts alone "
             "release values), large_threshold_kb=4, large_budget_mb=64, growth_percent=400, "
             "heap_limit_mb=N, graph_mb=64 (the graph space asks for a collection after this much "
             "growth)",
         (option("--spaces") & value("key=value,...", spacesSpec)) %
             "the spaces of a run, as key=value words: block_mb=2048 (the data-block space), "
             "segment_kb=N (the first segment of every growable space), meta_mb=N, graph_mb=N and "
             "perm_mb=N (the limits of the meta, graph and permanent spaces)",
         (option("--gc-stress") & value("alloc=...,safepoint=...", gcStressOpt)) %
             "collect under stress: alloc=N collects every N allocations, safepoint=N every N "
             "safepoints",
         (option("--gc-check") & value("verify=...,config,mark,counts,free,foreign", gcCheckOpt)) %
             "read the collector: verify=before|after|both checks the invariants around a "
             "collection, config prints the resolved configuration at start, mark compares the "
             "marks the root walk clears with the whole graph space, counts reports a reachable "
             "value whose count is zero and an unreachable value whose count is still positive, "
             "free checks each release against its allocation record and free-list neighbours, "
             "foreign prints the counted blocks at exit",
         (option("--coll") & value("leaf=...,fanout=...,pad=...,validate=...", collOpt)) %
             "the widths of a Map or Set tree: leaf=N entries per leaf (0: unbounded, one sorted "
             "array), fanout=N children per branch, pad=on|off (off allocates a table for its "
             "content only), validate=on|off checks every table an operation returns",
         (option("--native-stack-guard") & value("on|off", nativeStackGuardOpt)) %
             "check the native stack on every nested call (default on); off measures where the "
             "stack really ends and is not for normal use",
         (option("--devices") & value("cpu|ordinal[,ordinal...]", devicesOpt)) %
             "devices a pipeline may use: cpu (the host only) or CUDA ordinals in order (e.g. 0 "
             "or 0,1); a device named here must be there",
         (option("--tensor-isa") & value("native|generic", tensorIsaOpt)) %
             "instruction set the kernels may use: native (default; what the processor reports) or "
             "generic (the portable units only, whatever the processor has)",
         (option("--profile-mode") & value("normal|full", profileModeOpt)) %
             "mode of the profiler of --profile: full also opens the Perfetto UI when the report "
             "is written",
         option("--no-cache").set(noCache) % "do not use cache",
         (option("--cache-dir") & value("path", cacheDir)) %
             "where the module cache writes and looks first (default: __cmc__ beside each source)",
         option("--cache-root-only").set(cacheRootOnly) %
             "read and write the cache only under --cache-dir (needs --cache-dir)",
         (option("-I", "--include") & values("include dir", includeDirs)) % "add include directory",
         (option("-L", "--stdlib") & value("stdlib path", stdLibPath)) % "add stdlib path",
         diagOps,
         (option("--passes") & value("pass1 key=value,pass2", passesOpt)) %
             "pass list as comma-separated, each pass followed by its parameters as key=value "
             "words (e.g. --passes std::opt safe_fp=true,std::fvm)",
         (option("--timeit") & value("pass/iterations", timeitSpec)) %
             "measure one pass N times from a fresh graph (e.g. --timeit std::jit/10)",
         (option("--input") & value("input file", inputFile)) %
             "input file (optional if positional given)",
         (option("--dump-after-each-pass") & value("dir", dumpAfterEachPassDir)) %
             "write the graph (readable DOT + stats JSON) before the first pass and after each "
             "pass that returns a graph",
         repeatable(option("--arg") & value("name=value", entryArgs)) %
             "value of a parameter of main (repeatable): a literal for a scalar, a .npy file for "
             "a tensor, a directory of .npy files for a struct of tensors",
         (option("-o", "--output") & value("output file", outputFile)) %
             "where the value main returns is written (default: stdout): a scalar as text, a "
             "tensor as .npy, a struct or tuple as a directory of those",
         option("--reuse").set(dumpReuse) %
             "print, at the end of the run, what its plans decided about storage reuse and what "
             "the arrays answered (in-place or copied); with `inspect`, the same reading plus one "
             "line per operator node",
         option("--loop-state-why").set(dumpLoopStateWhy) %
             "with --loop-state, name on a row whose plan answer is not in place the condition "
             "of the rule that decided it: why=chain (nothing on the round's chain is an update), "
             "why=form (an update on it has no in-place form), why=held (a reader of an earlier "
             "value keeps it), why=beside (the round reads the state beside its update) or "
             "why=rounds (a reader of the loop's value reads the rounds as a sequence); a state "
             "whose value is not an array carries no condition, and without this flag the row is "
             "the row it is without it",
         option("--loop-state").set(dumpLoopState) %
             "print, for every value of a loop's state, the decision the plan computes beside the "
             "form that decision names for the round's updates (the operator the node runs), and "
             "whether the two agree",
         globalOps,
         opt_values("input", targetFiles) %
             "input file (optional if --input given; at least one required)");

    // The subcommand table is below, after the grammars: an entry names the grammar that reads the
    // rest of its line, so the table has to be written where those grammars exist.
    // The information commands are subcommands, not options: they are not a setting of a run.
    // Each is its own group, so the first word of the command line decides which one it is.
    auto infoFlags =
        (option("-V", "--version").set(showVersion).set(selectedCommand, Command::Info) %
             "show version",
         option("--gpu-info").set(showGpuInfo).set(selectedCommand, Command::Info) %
             "report the installed GPU backend and runtime versions as JSON",
         option("-h", "--help").set(showHelp).set(selectedCommand, Command::Info) %
             "show this help message");
    auto docsCommand =
        opt_values("module", docsModules) % "module whose documentation is shown (default: all)";
    clipp::group aboutCommand;
    clipp::group zenCommand;
    auto explainCommand = value("name or code", Diag::explain) % "the diagnostic to describe";

    // The grammars of `check` and `inspect` are made where a command line or the usage needs them,
    // not on every run: each copies the shared groups, and a plain run reads neither.
    const auto makeCheck = [&]() -> clipp::group {
        return (
            option("-i", "--lexical-only").set(lexical) %
                "lexical analysis only: report lexical errors and stop before parsing",
            option("-s", "--syntax-only").set(syntaxOnly) %
                "lexical and syntax analysis only: stop before names and types are checked",
            diagOps,
            (option("-c", "--config") & value("config file path", configFilePath)) %
                "config file path",
            option("-e", "--ignore").set(Check::ignoreDefiFile) % "ignore the definition file",
            option("-o", "--output") & value("output file", outputFile = "stdout") % "output file",
            globalOps,
            values("input", targetFiles) % "input file");
    };

    const auto makeCheckModule = [&]() -> clipp::group {
        return (
            (option("--baseline") & value("file", CheckModule::baseline)) %
                "recorded interface baseline to compare with (default: <module>.interface.tsv)",
            option("--write-baseline").set(CheckModule::writeBaseline) %
                "record the module's current exported interface as the baseline and stop",
            diagOps,
            globalOps,
            values("module", targetFiles) % "module file");
    };

    const auto makeInspect = [&]() -> clipp::group {
        return (
            joinable(
                option("-t", "-T").set(dumpTokens) % "dump tokens",
                option("-s", "-S").set(dumpCST) % "dump concrete syntax tree",
                option("-a", "-A").set(dumpAST) % "dump abstract syntax tree",
                option("-c", "-C").set(dumpGCT) % "dump graph construct tree",
                option("-g", "-G").set(dumpGIR) % "dump graph intermediate representation"),
            option("--tok", "--token-stream").set(dumpTokens) % "dump tokens",
            option("--cst", "--concrete-syntax-tree").set(dumpCST) % "dump concrete syntax tree",
            option("--ast", "--abstract-syntax-tree").set(dumpAST) % "dump abstract syntax tree",
            option("--gct", "--graph-construct-tree").set(dumpGCT) % "dump graph construct tree",
            option("--gir", "--graph-ir").set(dumpGIR) % "dump graph intermediate representation",
            option("--tns", "--topo-node-seq").set(dumpTNS) %
                "dump topological sorted node sequence",
            option("--ops", "--operators").set(dumpOps) %
                "list the operators of the built-in module and of every module the program "
                "imports: name, URI, parameter counts, declared purity, signature",
            option("--instances").set(dumpInstances) %
                "print the index semantics (iteration domain, access maps, reduction law) of every "
                "operator node whose operator declares them",
            option("--tags").set(dumpTags) %
                "print the tags the program declares, with the positions each allows and the "
                "passes "
                "it names (read_by), and the facts written on its declarations and struct fields",
            option("--facts").set(dumpFacts) %
                "print the graph facts of every kind the fact framework registers and of every "
                "kind "
                "the older store registers (tensor shapes, index instances, effect summaries, "
                "control regions, freedom to arrange, ...), each with its stamp and with the "
                "library "
                "that answered it",
            (option("--fact") & value("kind", factKind)) %
                "print the facts of one kind, named as it is registered ('core.arrangeable'); a "
                "key "
                "no kind is registered under is reported as no such kind rather than printed as an "
                "empty table",
            option("--attrs").set(dumpAttrs) %
                "print every node attribute the tree can write with its fate in the interpreter, "
                "the dumps, the ONNX export and Tiles, then fail if a loaded module interned an "
                "attribute key the table does not classify",
            option("--ties").set(dumpTies) %
                "print the tie groups the canonical numbering met -- how wide each is, how much of "
                "it the node key left equal, and which parts were too wide to enumerate -- so that "
                "a "
                "known limitation is reported and not silently arranged in the creation order",
            option("--copies").set(dumpCopies) %
                "print what the execution plan decided about every update node (an append, a path "
                "assignment, a sort rebinding): one line per update saying whether it reuses the "
                "storage of the value it is given (in-place) or allocates new storage (copied)",
            option("--reuse").set(dumpReuse) %
                "print, for every operator node, how many nodes read its value, after which "
                "position "
                "in the plan it is never read again, and what the run recorded about storage reuse "
                "(the plans' marks and the arrays' answers); the alias column is `unknown` at "
                "compile "
                "time, because whether another live value shares the bytes is a run-time fact",
            option("--loop-state-why").set(dumpLoopStateWhy) %
                "with --loop-state, name on a row whose plan answer is not in place the condition "
                "of the rule that decided it: why=chain (nothing on the round's chain is an "
                "update), "
                "why=form (an update on it has no in-place form), why=held (a reader of an earlier "
                "value keeps it), why=beside (the round reads the state beside its update) or "
                "why=rounds (a reader of the loop's value reads the rounds as a sequence); a state "
                "whose value is not an array carries no condition, and without this flag the row "
                "is "
                "the row it is without it",
            option("--loop-state").set(dumpLoopState) %
                "print, for every value of a loop's state, the decision the plan computes beside "
                "the form that decision names for the round's updates (the operator the node "
                "runs), and whether the two agree; a state whose chain the reading cannot follow "
                "is "
                "reported as such and counted apart",
            option("--gen", "--gene-code").set(geneCode) % "generate code from AST",
            (option("-p", "-P", "--pass-until") & integer("pass until", passUntil)) %
                "pass until the given pass",
            diagOps,
            globalOps,
            values("input", targetFiles) % "input file");
    };

    // The subcommands, in the one table every place that needs them reads: the word the command
    // line is read by, the grammar that reads what follows that word, the usage line `--help`
    // prints, and the information the word turns on. A name added here is a subcommand in all of
    // those places at once, and no place dispatches on the word's position in the table.
    clipp::group docsGrammar    = docsCommand | infoFlags;
    clipp::group aboutGrammar   = infoFlags;
    clipp::group zenGrammar     = infoFlags;
    clipp::group explainGrammar = infoFlags; // the name is read from the line, not by the grammar
    struct Subcommand {
        const char *name;            // the word, as the first argument of the command line
        Command command;             // what the run is doing, once that word is the first argument
        const char *usage;           // the line `--help` prints for it
        std::function<clipp::group()> grammar; // makes the settings the word takes after it
        bool *info;             // the information word this one turns on (null: none)
        bool nameIsTheArgument; // the word after this one is its argument, not a flag
    };

    const Subcommand kSubcommands[] = {
        {"docs",
         Command::Info,
         "camel docs [<module>...]",
         [&] { return docsGrammar; },
         &showDocs,
         false},
        {"about", Command::Info, "camel about", [&] { return aboutGrammar; }, &showAbout, false},
        {"zen", Command::Info, "camel zen", [&] { return zenGrammar; }, &showZen, false},
        {"explain",
         Command::Info,
         "camel explain <name or code>",
         [&] { return explainGrammar; },
         nullptr,
         true},
        {"check", Command::Check, "camel check [options] <file>", makeCheck, nullptr, false},
        {"check-module",
         Command::CheckModule,
         "camel check-module [options] <module>",
         makeCheckModule,
         nullptr,
         false},
        {"inspect",
         Command::Inspect,
         "camel inspect [options] <file>",
         makeInspect,
         nullptr,
         false},
    };

    // The word is read before the grammar is built, so the groups are alternatives only where the
    // command line has no word: a group that loses its command would otherwise fall back to a plain
    // run, and its settings would be read as the ones of a run.
    // A subcommand is the first word of the command line and only that: it is not a setting a run
    // carries, so a word written after an option is refused with the sentence that says so instead
    // of falling through to a run that then wants an input file.
    const char *word = argc > 1 ? argv[1] : nullptr;
    const Subcommand *named = nullptr;
    for (const Subcommand &sub : kSubcommands) {
        if (word != nullptr && std::string_view(word) == sub.name) {
            named           = &sub;
            selectedCommand = sub.command;
            if (sub.info != nullptr) {
                *sub.info = true;
            }
            break;
        }
    }
    if (named == nullptr) {
        word = nullptr;
        for (int i = 2; i < argc; ++i) {
            for (const Subcommand &sub : kSubcommands) {
                if (std::string_view(argv[i]) == sub.name) {
                    std::cerr << "Error: the subcommand '" << sub.name
                              << "' is written first: 'camel " << sub.name
                              << " <arguments>' takes no setting of a run before it." << std::endl;
                    exitCode = 1;
                    return false;
                }
            }
        }
    }

    // `--help` lists what the command line can be: the run's settings and each subcommand's line,
    // both taken from the table above.
    // Only the usage and the man page print the grammar of every command, so it is made there.
    const auto makeCli = [&]() -> clipp::group {
        return docsCommand | aboutCommand | zenCommand | explainCommand | run | infoFlags |
               makeCheck() | makeCheckModule() | makeInspect();
    };
    // The subcommands a reader can use are printed from the same table their names are read from,
    // so a name added there is a name `--help` lists, with the line the table carries.
    const auto subcommandUsage = [&kSubcommands] {
        std::string lines;
        for (const Subcommand &sub : kSubcommands) {
            lines += "\t";
            lines += sub.usage;
            lines += '\n';
        }
        return lines;
    };
    startupMark("construct");

    std::vector<char *> args = takeWarningArguments(argc, argv);
    if (word != nullptr && args.size() > 1) {
        args.erase(args.begin() + 1); // the word is the command; what it governs follows it
    }
    argc = static_cast<int>(args.size());
    argv = args.data();
    startupMark("warnings");

    // The grammar that reads the line is the one the word picked: a subcommand's group holds its
    // own settings, and a line without a word is a run's. It is a named object, not the temporary
    // `run | infoFlags` was: `parsing_result` keeps the readings it made of the group it parsed
    // with, so a group destroyed at the end of the call leaves `parsed` pointing into freed storage
    // -- every command read it once more in `operator bool` (ASAN: heap-use-after-free, read of
    // size 1, `clipp::group::child_t::is_param()` from `config.cpp#parseArgs`).
    const clipp::group runGrammar = run | infoFlags;
    const clipp::group namedGrammar = named != nullptr ? named->grammar() : clipp::group();
    const parsing_result parsed     = [&]() -> parsing_result {
        if (named == nullptr) {
            return parse(argc, argv, runGrammar);
        }
        if (named->nameIsTheArgument) {
            // The name is the argument the word introduced, so it is read here and the parser
            // is left with the flags: a diagnostic name is never a setting of the parser.
            if (argc > 1) {
                Diag::explain = argv[1];
            }
            return parse(1, argv, namedGrammar);
        }
        return parse(argc, argv, namedGrammar);
    }();
    if (!parsed) {
        // Name what did not parse (an unknown option, a missing value, a conflict) before the
        // usage: a command line that cannot be honoured is an error, not a run with a default.
        std::cerr << "Error: invalid command line:";
        for (const auto &argument : parsed) {
            if (argument.any_error()) {
                std::cerr << " '" << argument.arg() << "'";
            }
        }
        std::cerr << std::endl;
        cout << "Usage: " << endl;
        cout << "\tcamel [options] [<target file>]  (run: need --input or positional)\n";
        cout << usage_lines(makeCli(), "camel") << endl;
        cout << subcommandUsage();
        cout << kWarningOptionsHelp;
        exitCode = 1;
        return false;
    }
    if (!rejectUnknownOptions()) {
        return false;
    }
    if (!applyMachineSpecs()) {
        exitCode = 1;
        return false;
    }

    startupMark("parse");
    applyCamelCliLogging(argc, argv);
    startupMark("logging");
    if (!applyDiagnosticOptions()) {
        exitCode = 1;
        return false;
    }
    startupMark("diagnostics");

    if (!Diag::explain.empty()) {
        exitCode = explainDiagnostic(Diag::explain) ? 0 : 1;
        return false;
    }

    if (showVersion) {
        cout << "Camel v" << VERSION << " (" << camelBuildWord() << " " << camelBuildFootprint()
             << ")" << endl;
    }

    if (showGpuInfo) {
        printGpuInfo();
    }

    if (showHelp) {
        cout << make_man_page(makeCli(), "camel");
        cout << subcommandUsage();
        cout << kWarningOptionsHelp;
        cout << kMeasurementOptionsHelp;
        cout << camel_cli::cacheOptionsHelp();
    }

    if (showDocs) {
        cout << "Not implemented yet" << endl;
    }

    if (showAbout) {
        cout << "Camel v" << VERSION << " (" << camelBuildWord() << " " << camelBuildFootprint()
             << ")";
        cout <<
#include "ABOUT"
            ;
    }

    if (showZen) {
        cout <<
#include "ZEN"
            ;
    }

    if (selectedCommand == Command::Info) {
        return false;
    }

    // The trace areas a run asked for (`--trace transforms,plan`): a name that is not in the
    // registry is refused here rather than silently tracing nothing, because a run that prints no
    // reading and says nothing about why is the failure mode this option exists to remove.
    if (!traceConsumed.empty()) {
        const std::string unknown = camel::core::enableTraceAreas(traceConsumed);
        if (!unknown.empty()) {
            std::cerr << "Invalid --trace value: '" << unknown << "'. Expected "
                      << camel::core::traceAreaList() << ", comma-separated." << std::endl;
            exitCode = 1;
            return false;
        }
    }

    // Resolve input path and pass list so main does not branch on --input/--passes
    if (selectedCommand == Command::Run || selectedCommand == Command::Inspect ||
        selectedCommand == Command::Check || selectedCommand == Command::CheckModule) {
        Run::resolvedInputPath = Run::inputFile.empty()
                                     ? (Run::targetFiles.empty() ? "" : Run::targetFiles[0])
                                     : Run::inputFile;
    }
    if (selectedCommand == Command::Run) {
        if (!Run::passesOpt.empty()) {
            // Commas separate passes; inside one, `key=value` words follow the pass name.
            Run::passes = groupPassWords(splitPassList(Run::passesOpt));
        }
        if (!Run::timeitSpec.empty()) {
            if (!parseTimeitSpecValue(Run::timeitSpec, Run::timeitPass, Run::timeitIterations)) {
                // A usage error is not a successful run: the value was refused above.
                exitCode = 1;
                return false;
            }
            Run::timeitEnabled = true;
        }
        if (!Run::passes.empty()) {
            Run::resolvedPassList = Run::passes;
        } else if (!Run::inputFile.empty()) {
            // `--input file a b`: every positional word is a pass or one of its parameters.
            Run::resolvedPassList = groupPassWords(Run::targetFiles);
        } else if (!Run::targetFiles.empty()) {
            // The first positional word is the program; the rest are passes and parameters.
            Run::resolvedPassList = groupPassWords(Run::targetFiles, 1);
        }
        if (Run::timeitEnabled && Run::resolvedPassList.empty()) {
            Run::resolvedPassList.push_back(Run::timeitPass);
        }

        // `.opencmlrc`: read from the entry file's directory upward, the nearest file only, and
        // only its two settings (`passes.default`, `passes.run`). A file that is wrong is refused
        // here, before any pass is resolved or run -- never ignored and never replaced by a
        // default. `passes.default` is the pipeline a command line that writes no pass runs;
        // whatever is left when a list is done always goes to `std::run`.
        string cwd = camel::utils::currentDirectory();
        string entryDir = Run::resolvedInputPath.empty()
                              ? ""
                              : camel::utils::pathToUtf8(
                                    fs::absolute(camel::utils::pathFromUtf8(Run::resolvedInputPath))
                                        .parent_path());
        vector<string> resolvedPassList;
        if (!opencmlrc::resolvePassListWithRc(
                entryDir,
                cwd,
                Run::resolvedPassList,
                resolvedPassList,
                &Run::runPassTarget)) {
            exitCode = 1;
            return false;
        }
        Run::resolvedPassList = std::move(resolvedPassList);
        // The pass `std::run` stands for, when the file names one. The pipeline is resolved after
        // this point, so the value is in place before any pass name is checked or run; an empty
        // value leaves the kernel's default (`std::fvm`).
        ::setRunPassTarget(Run::runPassTarget);

        // The two depth limits: the option only. A value that is not an integer in range is
        // refused here, before anything is compiled or run.
        if (!readDepthLimit(
                Run::maxRecursionDepthOpt,
                camel::execute::kMaxRecursionDepthOption,
                Run::maxRecursionDepth) ||
            !readDepthLimit(
                Run::maxMacroDepthOpt,
                camel::execute::kMaxMacroDepthOption,
                Run::maxMacroDepth) ||
            !readRoundLimit(
                Run::maxStaticRoundsOpt,
                camel::execute::kMaxStaticRoundsOption,
                Run::maxStaticRounds)) {
            std::exit(1);
        }

        // --commit-check: the two readings of which graphs a commit checks.
        if (!Run::commitCheck.empty() && Run::commitCheck != "tiered" &&
            Run::commitCheck != "all") {
            std::cerr << "Error: --commit-check " << Run::commitCheck
                      << " is not a reading; give tiered or all." << std::endl;
            std::exit(1);
        }


        // The memory limits: --spaces block_mb and --gc graph_mb. Both must be read before the
        // spaces they bound exist.
        size_t blockLimitMb   = 0;
        size_t graphGcFloorMb = 0;
        if (!readMegabyteLimit(Run::blockLimitOpt, "--spaces block_mb", blockLimitMb) ||
            !readMegabyteLimit(Run::graphGcMbOpt, "--gc graph_mb", graphGcFloorMb)) {
            std::exit(1);
        }
        if (blockLimitMb != 0 &&
            !camel::core::mm::selectBlockSpaceLimit(blockLimitMb * camel::core::mm::MB)) {
            std::cerr << "Error: --spaces block_mb was read after the data-block space was set up."
                      << std::endl;
            std::exit(1);
        }
        if (graphGcFloorMb != 0) {
            camel::runtime::setGraphCollectionFloorBytes(graphGcFloorMb * camel::core::mm::MB);
        }

        // The collector's sizing and its checks, and the widths of a collection tree: --gc-*,
        // --spaces segment_kb and the three space limits, --coll. Each has to be read before the
        // space or the first table it shapes exists.
        {
            camel::core::mm::AllocatorSizing sizing{};
            struct NumberOption {
                const std::string &text;
                const char *option;
                size_t *target;
            };
            const NumberOption numbers[] = {
                {Run::gcLargeThresholdOpt, "--gc large_threshold_kb", &sizing.largeThresholdKb},
                {Run::gcLargeBudgetOpt, "--gc large_budget_mb", &sizing.largeBudgetMb},
                {Run::gcGrowthPercentOpt, "--gc growth_percent", &sizing.growthPercent},
                {Run::gcHeapLimitOpt, "--gc heap_limit_mb", &sizing.heapLimitMb},
                {Run::spaceSegmentKbOpt, "--spaces segment_kb", &sizing.spaceSegmentKb},
                {Run::metaSpaceLimitOpt, "--spaces meta_mb", &sizing.metaSpaceLimitMb},
                {Run::graphSpaceLimitOpt, "--spaces graph_mb", &sizing.graphSpaceLimitMb},
                {Run::permSpaceLimitOpt, "--spaces perm_mb", &sizing.permSpaceLimitMb},
            };
            bool sizingGiven = false;
            for (const auto &number : numbers) {
                if (number.text.empty()) {
                    continue;
                }
                if (!readNumberOption(number.text, number.option, *number.target, 1u << 20)) {
                    std::exit(1);
                }
                sizingGiven = true;
            }
            if (sizingGiven && !camel::core::mm::selectAllocatorSizing(sizing)) {
                std::cerr << "Error: a sizing option was read after the run-time heap was set up."
                          << std::endl;
                std::exit(1);
            }

            if (!Run::gcKindOpt.empty()) {
                const std::optional<camel::core::mm::CollectorMode> mode =
                    camel::core::mm::parseCollectorMode(Run::gcKindOpt);
                if (!mode) {
                    std::cerr << "Invalid --gc kind: '" << Run::gcKindOpt
                              << "'. Expected mark-sweep or count." << std::endl;
                    std::exit(1);
                }
                if (!camel::core::mm::selectCollectorMode(*mode)) {
                    std::cerr << "Error: --gc kind was read after the run-time heap was set up."
                              << std::endl;
                    std::exit(1);
                }
            }

            camel::core::mm::AllocatorChecks checks{};
            bool checksGiven = false;
            for (const auto &word : splitSpec(Run::gcStressOpt)) {
                checksGiven = true;
                if (word.key == "alloc") {
                    if (!readNumberOption(
                            word.value,
                            "--gc-stress alloc",
                            checks.stressEveryAllocations,
                            1u << 20)) {
                        std::exit(1);
                    }
                } else if (word.key == "safepoint") {
                    if (!readNumberOption(
                            word.value,
                            "--gc-stress safepoint",
                            checks.stressEverySafepoints,
                            1u << 20)) {
                        std::exit(1);
                    }
                } else {
                    explainCommaSpace("--gc-stress", word.key, word.value, {"alloc", "safepoint"});
                    std::exit(1);
                }
            }
            for (const auto &word : splitSpec(Run::gcCheckOpt)) {
                checksGiven = true;
                if (word.key == "mark") {
                    checks.markCheck = true;
                } else if (word.key == "config") {
                    checks.printConfig = true;
                } else if (word.key == "foreign") {
                    checks.printForeignResources = true;
                } else if (word.key == "counts") {
                    checks.checkCounts = true;
                } else if (word.key == "free") {
                    checks.checkFree = true;
                } else if (word.key == "verify") {
                    if (word.value == "before" || word.value == "pre") {
                        checks.verifyBefore = true;
                    } else if (word.value == "after" || word.value == "post") {
                        checks.verifyAfter = true;
                    } else if (word.value == "both") {
                        checks.verifyBefore = true;
                        checks.verifyAfter  = true;
                    } else {
                        std::cerr << "Invalid --gc-check verify: '" << word.value
                                  << "'. Expected before, after or both." << std::endl;
                        std::exit(1);
                    }
                } else {
                    explainCommaSpace(
                        "--gc-check",
                        word.key,
                        word.value,
                        {"foreign", "config", "mark", "counts", "free", "verify"});
                    std::exit(1);
                }
            }
            if (checksGiven && !camel::core::mm::selectAllocatorChecks(checks)) {
                std::cerr << "Error: --gc-stress or --gc-check was read after the run-time heap "
                             "was set up."
                          << std::endl;
                std::exit(1);
            }

            camel::core::rtdata::table::ShapeRequest shape;
            for (const auto &word : splitSpec(Run::collOpt)) {
                if (word.key == "leaf") {
                    size_t leaf = 0;
                    if (!readNumberOption(word.value, "--coll leaf", leaf, 1u << 20)) {
                        std::exit(1);
                    }
                    shape.leafCapacity = leaf;
                } else if (word.key == "fanout") {
                    size_t fanout = 0;
                    if (!readNumberOption(word.value, "--coll fanout", fanout, 1u << 20)) {
                        std::exit(1);
                    }
                    shape.fanout = fanout;
                } else if (word.key == "pad") {
                    bool padded = false;
                    if (!readSwitchOption(word.value, "--coll pad", padded)) {
                        std::exit(1);
                    }
                    shape.padded = padded;
                } else if (word.key == "validate") {
                    bool validate = false;
                    if (!readSwitchOption(word.value, "--coll validate", validate)) {
                        std::exit(1);
                    }
                    shape.validate = validate;
                } else {
                    std::cerr << "Invalid --coll key: '" << word.key
                              << "'. Expected leaf, fanout, pad or validate." << std::endl;
                    std::exit(1);
                }
            }
            if (!Run::collOpt.empty() && !camel::core::rtdata::table::selectShape(shape)) {
                std::cerr << "Error: --coll was read after the first collection was made."
                          << std::endl;
                std::exit(1);
            }
        }

        // --native-stack-guard: off is the switch for measuring where the stack ends.
        if (!Run::nativeStackGuardOpt.empty()) {
            if (Run::nativeStackGuardOpt == "off") {
                camel::execute::setNativeStackGuardEnabled(false);
            } else if (Run::nativeStackGuardOpt == "on") {
                camel::execute::setNativeStackGuardEnabled(true);
            } else {
                std::cerr << "Invalid --native-stack-guard value: '" << Run::nativeStackGuardOpt
                          << "'. Expected on or off." << std::endl;
                std::exit(1);
            }
        }

        // --devices: the devices a pipeline may use (design principles 13.7). Read before any
        // module can ask for one; a device named here is a requirement, not a preference.
        if (!Run::devicesOpt.empty()) {
            std::string why;
            const auto selection = camel::execute::parseDeviceSelection(Run::devicesOpt, why);
            if (!selection) {
                std::cerr << "Error: --devices '" << Run::devicesOpt << "': " << why << "."
                          << std::endl;
                std::exit(1);
            }
            camel::execute::selectDevices(*selection);
        }

        // --tensor-isa: the instruction set the kernels may use. Read before the first kernel is
        // chosen, because a module selects its unit from it once.
        if (!Run::tensorIsaOpt.empty()) {
            std::string why;
            const auto isa = camel::execute::parseCpuIsa(Run::tensorIsaOpt, why);
            if (!isa) {
                std::cerr << "Error: --tensor-isa '" << Run::tensorIsaOpt << "': " << why << "."
                          << std::endl;
                std::exit(1);
            }
            camel::execute::selectCpuIsa(*isa);
        }

        // --profile-mode: the mode of the advanced profiler that --profile starts.
        if (!Run::profileModeOpt.empty()) {
            if (Run::profileModeOpt != "normal" && Run::profileModeOpt != "full") {
                std::cerr << "Invalid --profile-mode value: '" << Run::profileModeOpt
                          << "'. Expected normal or full." << std::endl;
                std::exit(1);
            }
            if (!Run::profile) {
                std::cerr << "Error: --profile-mode needs --profile." << std::endl;
                std::exit(1);
            }
        }

        if (Run::timeitEnabled && Run::profile) {
            std::cerr << "Error: --timeit cannot be combined with --profile." << std::endl;
            exitCode = 1;
            return false;
        }
    }

    // Run requires at least one input source: --input or positional file
    if (selectedCommand == Command::Run && Run::resolvedInputPath.empty()) {
        std::cerr
            << "Error: Run requires an input file. Use --input <file> or provide a positional file."
            << std::endl;
        exitCode = 1;
        return false;
    }
    // A module check is about one file, and its baseline is recorded beside that file: without a
    // file there is nowhere to read or write one, and standard input has no module to check.
    if (selectedCommand == Command::CheckModule && Run::resolvedInputPath.empty()) {
        std::cerr << "Error: check-module requires a module file." << std::endl;
        exitCode = 1;
        return false;
    }

    return true;
}
