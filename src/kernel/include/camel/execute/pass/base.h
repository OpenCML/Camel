// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/slot.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class Function;

class GraphIRPass {
  protected:
    camel::core::context::context_ptr_t context_;

  public:
    GraphIRPass(const camel::core::context::context_ptr_t &ctx) : context_(ctx) {};
    virtual ~GraphIRPass() = default;

    // Compile finishes before pass execution starts. A pass works over a program -- the closure
    // of a function value when it is applied to one -- and produces a function value of its type:
    // a C++ pass returns `passResultFunction` (the root function of the program it made), and a
    // pass written in Camel returns the function value its body produced, which may be any
    // function of that type, with its own captures. It returns the function over the program it
    // was given when it did not rewrite, nullptr when it consumed the program.
    // The function value it returns comes with the one reference of its own the pass made it with
    // (a pass that answers with a value someone else holds answers with one of its own): the driver
    // that receives the answer carries that reference with the value and gives it back when it
    // stops carrying the value. A pass consumes the program, not the value it was applied to.
    virtual const Function *apply(const camel::runtime::Program *program, std::ostream &os) = 0;

    /// Applies the pass when the pipeline holds the function value itself: `program` is the
    /// closure of `function` (its graph is the program's root), and `function` carries the
    /// captures the value was made with. A pass that only rewrites graphs answers through
    /// `apply`; a pass whose subject is the function value -- a pass written in Camel, or a
    /// scheduling pass that runs it -- overrides this and reads `function`. Its answer is the
    /// function value the pass hands on, with the same meaning as the answer of `apply`.
    ///
    /// The scheduling back ends that can be the entry -- `std::nvm`, `std::fvm`, `std::jit`
    /// (the fast VM with the JIT enabled) and `std::prl` -- root the value and fill its entry
    /// frame's captures through `camel::execute::bindEntryFunctionCaptures`, so the captures a
    /// value was made with are one rule for all four.
    virtual const Function *applyWithFunction(
        const camel::runtime::Program *program, const Function *function, std::ostream &os) {
        (void)function;
        return apply(program, os);
    }

    // A pass is `(f: F) => F!` (design principles 10.1): it can fail, and its failure is an error
    // value, not a diagnostic. A pass that cannot produce the program calls failWithErrorValue
    // with the value camel::core::rtdata::makeError made and returns nullptr; the pipeline stops
    // at that pass, and the error is reported the way an error value nobody handled is (3.9): on
    // standard error, with a non-zero exit code. A failure that is already decided while compiling
    // is still a diagnostic (the comment a pass writes about itself): only what the pass finds out
    // when it runs belongs here.
    /// Ends the pass with an error value instead of a program (design principles 10.1, `(f: F) =>
    /// F!`). It cannot be `[[nodiscard]]` -- it returns nothing -- so the obligation is stated
    /// instead:
    /// **the caller must then check `hasErrorValue()` and either hand the value to the driver that
    /// ran it or turn it into a diagnostic.** Setting it and continuing is how a pass's answer
    /// disappears; `applyRegisteredPass` and `applyPassesDetailed` are the two readers that make
    /// sure it does not.
    void failWithErrorValue(
        slot_t error, std::shared_ptr<const camel::core::error::Diagnostic> cause = nullptr) {
        errorValue_ = error;
        errorCause_ = std::move(cause);
    }
    [[nodiscard]] bool hasErrorValue() const { return errorValue_ != NullSlot; }
    [[nodiscard]] slot_t errorValue() const { return errorValue_; }
    /// The inner diagnostic that explains the error value, when the pass has one: it is handed on
    /// with the error value so the report can print it as `caused by:` instead of only a sentence.
    [[nodiscard]] std::shared_ptr<const camel::core::error::Diagnostic> errorCause() const {
        return errorCause_;
    }

    // A pass that reads or rewrites graphs with several writings (writings.h). The pass driver
    // extracts one writing per value before a pass that consumes the program (a back end, an
    // exporter), and refuses the others; a pass that declares it reads the state is given the
    // program with its equivalences instead, whether it consumes it (the dumps: `std::gir`,
    // `std::rgir`, `std::jgir` draw the classes) or rewrites it (the rules library).
    virtual bool acceptsWritings() const { return false; }

    // A pass whose only rewriting interface is the graph module's -- `open`, `replace`, `erase`,
    // `add_constant` and the rest of stdlib/graph.cml, which is every handle a pass written in
    // Camel has on a graph. Such a pass cannot make a node that carries an access, cannot splice a
    // body in and cannot change what a node is, so for it "no access appears and no order is lost"
    // is a theorem (docs/design/evaluation/effect-facts.cn.md 4: the checks are for the C++ passes,
    // whose interface is wider).
    //
    // This answers a fact about the pass, not the question of whether the two commit checks are
    // asked of it. That question is the caller's, because it depends on the build: a shipped build
    // reads the theorem and does not pay for the check, a debug or test build asks anyway
    // (`camelPassCommitChecksEnabled`) -- a theorem nobody reads is a guess.
    virtual bool rewritesThroughTheGraphModuleOnly() const { return false; }

    /// Graphs the pass was given through its own parameters, beside the target program: the
    /// programs of the function values a `with` parameter carries and of the module that declares
    /// the pass. A rule set a pass body holds is such a value; its graph is part of the pass as
    /// it runs, not an edit it made. The boundary counts these as given (`pass.cpp`,
    /// `introducedGraphsViolation`), so a function value a pass hands back into the program it
    /// rewrites is not refused for the library graph it names. Read after the pass ran, so a
    /// pass that builds its parameters while it runs records them before it returns them.
    virtual std::vector<uint32_t> parameterGraphIds() const { return {}; }

  private:
    /// The error value this pass ended with, or NullSlot when it did not fail (failWithErrorValue).
    /// The driver reads it in the same safepoint window as `apply`, so a value the pass made is
    /// still live when it is reported.
    slot_t errorValue_ = NullSlot;
    /// The inner diagnostic that explains `errorValue_`, when there is one (failWithErrorValue).
    std::shared_ptr<const camel::core::error::Diagnostic> errorCause_;
};

/// The function value a pass hands on for the program it made: the root function of `program`
/// with an empty closure. A pass that keeps the program it was given returns the function over
/// that program; a result over the same function graph is the caller's function rewritten, so the
/// driver keeps the closure the pass was applied to, while another graph or a value with captures
/// of its own is used as it is.
const Function *passResultFunction(const camel::runtime::Program *program);

using PassFactory =
    std::function<std::unique_ptr<GraphIRPass>(const camel::core::context::context_ptr_t &ctx)>;

/**
 * Registers a pass contributed by a module under the operator URI its declaration names, such as
 * `tensor:fuse` (the source name a pipeline writes is `tensor::fuse`).
 *
 * Modules register their passes when they are loaded (during compilation, before any pass runs).
 * Lookup consults the built-in `std` scope first, so modules cannot shadow built-in passes. One
 * operator, one kernel: a second registration of the same URI is ignored, not replaced.
 */
void registerModulePass(const std::string &operatorUri, PassFactory factory);

enum class PassApplyStatus {
    Transformed,
    Consumed,
    Failed,
    /// A pass ended with an error value (`(f: F) => F!`, design principles 10.1). The pipeline
    /// stopped at that pass; the run reports the value with `reportPassErrorValue`
    /// (camel/execute/entry_args.h), the way an error value nobody handled is reported (3.9). A
    /// driver must not report it a second time, and must not run the passes after it.
    Errored,
};

struct PassApplyResult {
    // program-holder-exempt: kept-by-another-root -- the pipeline's provisional set roots it
    // until the pass settles (GCGraphManager::settle).
    const camel::runtime::Program *program = nullptr;
    PassApplyStatus status{PassApplyStatus::Transformed};
    /// The error value the pass ended with, when the status is `Errored` and NullSlot otherwise.
    /// The run reports it with `reportPassErrorValue` (camel/execute/entry_args.h) before the next
    /// safepoint: nothing roots the value but the frame the pass made it in.
    slot_t errorValue = NullSlot;
    /// The inner diagnostic that explains `errorValue`, when the pass carried one; the driver hands
    /// it to `reportPassErrorValue` so the outer report prints it as `caused by:`.
    std::shared_ptr<const camel::core::error::Diagnostic> errorCause;

    /// The pass list did not finish: nothing after the pass that stopped it runs, the fallback
    /// list included.
    bool failed() const {
        return status == PassApplyStatus::Failed || status == PassApplyStatus::Errored;
    }
    bool consumed() const { return status == PassApplyStatus::Consumed; }
    /// The pass ended with an error value, which the driver has already reported.
    bool errored() const { return status == PassApplyStatus::Errored; }
};

/**
 * The scheduling pass `std::run` stands for. `std::run` is the step that runs the program, written
 * when which back end runs it is not the point; its target is `std::fvm` unless the run
 * configuration names another scheduling pass (`passes.run` in `.opencmlrc`). A front end that
 * reads a configuration calls `setRunPassTarget` with that value, before any pass list is checked
 * or run; an empty name leaves the default. The value has to name a scheduling pass: a run whose
 * `std::run` would not run the program is refused before anything runs, and the diagnostic names
 * `passes.run` (see `requireKnownPasses`).
 */
void setRunPassTarget(const std::string &name);
std::string runPassTarget();

/**
 * The name of the pass that runs the program (`std::run`) and the scheduling pass it stands for
 * when the run configuration names none (`std::fvm`). Both are one string in the build, written
 * here beside the declaration and the kernel that are the pass; a front end, a debugger and a
 * tool that need either one ask for it instead of writing the name again.
 */
// A constant, not a lookup: a tool may read one while its own statics are being built, and that is
// before `camel::initialize()` has added the directories libcamel is found in. On Windows the
// executable loads libcamel lazily (/DELAYLOAD), so a call made that early ends the process with
// "module not found" (0xC06D007E) before any output -- the rule main() follows by calling
// initialize() first. Written once, here, beside the declaration it belongs to.
inline constexpr const char *kRunPassName          = "std::run";
inline constexpr const char *kRunPassDefaultTarget = "std::fvm";

inline constexpr const char *runPassName() { return kRunPassName; }

/**
 * Checks every name of a pass list, after alias resolution, before anything runs. Passes
 * contributed by modules ("tensor::fuse", "onnx::export_model") exist once the program's modules
 * are loaded, so this is called after compilation. Throws RuntimeDiag::UnrecognizedGraphPass
 * with stage `pass:<name>` for the first unknown name, after listing the available passes on
 * stderr. applyPassesDetailed calls it for its own list; a driver that runs several lists
 * (the given passes, then the fallback) calls it for all of them first.
 *
 * With a context, naming a module's pass (`<module>::<pass>`) loads that module first, as an
 * `import` of it would: a pass named on the command line is available to the program, which
 * need not import a module it does not use. A module
 * that cannot be found leaves the name unknown, which is reported as before.
 *
 * A list that names `std::run` also checks the pass `std::run` stands for: it must be a
 * scheduling pass, and the diagnostic for one that is not names `passes.run`.
 */
void requireKnownPasses(
    const std::vector<std::string> &passes,
    const camel::core::context::context_ptr_t &ctx = nullptr);

/**
 * The index of the first scheduling pass of the list: it executes the program and answers with
 * the residual graph or an empty one, so the passes written after it can never run. A rewriting
 * pass and a translation pass both hand a graph on and do not stop the list. nullopt when there
 * is no scheduling pass. Unknown names are skipped.
 */
std::optional<size_t> firstConsumingPass(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx);

/**
 * True when the list ends without executing anything: its last pass is `std::nop`, the
 * scheduling pass that produces no effect. A translation pass does not answer this -- it prints
 * or exports the graph and hands it on, so the run still happens. False for an empty list: the
 * fallback scheduling pass then runs the program.
 *
 * A caller decides with this whether the entry module must define `main`: a program that is
 * only printed is not executed, and every scheduling pass but `std::nop` executes.
 */
bool passListEndsWithoutExecuting(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx);

/**
 * True when the pipeline asks for the kernel-timing table.
 *
 * A module's kernel map is built while the program compiles, so the module can install its timing
 * trampolines only if the flag is set before the first module is parsed -- which is why this asks
 * before the pass is built (`camel::profile::setKernelTiming`). Which pass asks, and through which
 * of its parameters, is that pass's own statement: a reader answers it (`KernelTimingProbe`), and
 * the install entry of the block that declares the pass hands the reader over
 * (`registerKernelTimingProbe`), so no pass and no parameter is named here.
 */
bool pipelineAsksKernelTiming(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx);

/// Answers, for one pipeline, whether the kernel-timing table is asked for. `passes` is the
/// pipeline as written (each word a specification); `ctx` is the context the run compiles in. A
/// reader reads its pass's parameters through the declaration, the way the dispatch reads them
/// (design principles 10.3), so the answer is not a reading of the text.
using KernelTimingProbe = bool (*)(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx);

/// Hands the reader that answers `pipelineAsksKernelTiming` to the kernel.
///
/// The install entry of the block that declares the asking pass makes this call, before any
/// program compiles; a process that registers no reader answers false, and every reader is asked
/// in the order it was registered.
void registerKernelTimingProbe(KernelTimingProbe probe);

/**
 * The warning RuntimeDiag::PassesNeverRun for the passes written after the first consuming pass
 * of the list, or nullopt when there are none.
 */
std::optional<camel::core::error::Diagnostic> passesNeverRunWarning(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx);

/**
 * Applies passes to the given graph.
 *
 * Return value contract:
 * - `PassApplyStatus::Failed`: pass execution failed; caller should inspect `ctx->rtmDiags()`
 * - `PassApplyStatus::Errored`: a pass ended with an error value (`(f: F) => F!`, design
 *   principles 10.1) and the pipeline stopped there; the caller reports it with
 *   `reportPassErrorValue` (camel/execute/entry_args.h). `failed()` is true for this too, so a
 *   caller that only asks whether the list finished still stops.
 * - `PassApplyStatus::Consumed`: execution/scheduling finished successfully and consumed the graph
 * - non-null graph: pass transformed the graph and left it for later passes
 */
PassApplyResult applyPassesDetailed(
    const camel::runtime::Program *program, const std::vector<std::string> &passes,
    const camel::core::context::context_ptr_t &ctx, std::ostream &os);

/// The outcome of one registered pass run, for a pass that runs another pass on the program it
/// is given (std::opt runs the rules library's algebra, `rules::simplify`, as its algebraic
/// stage). `function` is the function value the pass produced; `functionRoot` keeps it and the
/// program it names alive while the result is held. `program` is the program the function names,
/// unchanged when a rewrite pass produced nothing; `changed` says whether the produced program
/// holds graphs of different content.
///
/// The result carries the reference the pass handed on with `function` (the driver's rule for the
/// value a pass answers with, `GraphIRPass::apply`): a caller that passes the function value on to
/// the next pass, or answers with it, keeps that reference with the value and gives it back when
/// it stops carrying the value; a caller that takes only `program` gives the reference back with
/// `releaseFunction`.
struct PassRunResult {
    /// The function value the pass handed on, or null when the pass failed or executed the
    /// program.
    const Function *function = nullptr;
    /// Keeps `function` (and through it its program) rooted for as long as this result lives.
    std::shared_ptr<camel::core::mm::RootHandle> functionRoot;
    // program-holder-exempt: kept-by-another-root -- the program a pass produced is in the
    // provisional set until the caller settles, and `functionRoot` keeps the function value that
    // names it alive with this result.
    const camel::runtime::Program *program = nullptr;
    bool changed                           = false;
    // An execution pass that succeeded leaves no program: it ran, and what is left is the empty
    // graph. Every other `program == nullptr` is a failure.
    bool executedTheProgram = false;

    /// Gives back the reference the pass handed on with `function` and drops the root that follows
    /// the value: for a caller that takes `program` alone and leaves the function value behind. The
    /// root goes first: a value whose last reference this is must not be freed under a handle that
    /// still names it.
    void releaseFunction();
};

/// Runs the pass `spec` (as the pipeline writes it: `name key=value ...`) on `program`,
/// importing the module that contributes a `<module>::<pass>` name. This is the same resolution
/// and stage handling the pipeline uses, without the pipeline's own bookkeeping: a rewrite pass
/// that itself names another pass uses it. Returns {nullptr, true} when the pass failed (the
/// diagnostics say why). A pass that ends with an error value (design principles 10.1) hands it to
/// `caller`, the pass that named it, which then ends with the same value: the error is reported
/// once, by the driver, and is not lost with the inner pass.
PassRunResult applyRegisteredPass(
    const camel::runtime::Program *program, const std::string &spec,
    const camel::core::context::context_ptr_t &ctx, std::ostream &os, GraphIRPass *caller = nullptr,
    const camel::runtime::GCGraph *entry = nullptr);
/// The same applied to the function value a pass call names: its graph is the execution entry
/// and its closure (`ProgramGraphHold::holdClosureOf`) is the program base the pass is given. The
/// answer is the function value the pass produced: a rewrite of the named function graph keeps the
/// call's closure, while another function graph or a value with captures of its own answers with
/// its own.
PassRunResult applyRegisteredPass(
    const Function *function, const std::string &spec,
    const camel::core::context::context_ptr_t &ctx, std::ostream &os,
    GraphIRPass *caller = nullptr);
/// The source spelling of an operator URI: a pipeline writes `std::opt` for the operator
/// `std:opt`, and the rest of the URI (`cxx::cse`) keeps its `::` (the module separator is the
/// first colon -- `module:name`, pass_declarations.h). It is the same rule read backwards, and it
/// is what a caller that has a URI and must spell it the way a pipeline does uses.
std::string passDisplayName(std::string_view operatorUri);

/// The boundary check, for a caller that holds the two programs and nothing else: a step inside a
/// pass -- `std::opt`'s fold, cse, algebra, dce and order rounds run through
/// `rewriteReachableGraphs`, not through `applyRegisteredPass` -- has the program before and after
/// the step, while `passBoundaryViolation` wants the effects collected once before the pass began.
/// This walks the before-program for them, which is why the pipeline passes the effects it already
/// has instead of calling this.
///
/// Returns true when it refused: the diagnostic is recorded.
bool checkPassBoundary(
    const camel::core::context::context_ptr_t &ctx, const std::string &spec,
    const camel::runtime::Program &before, const camel::runtime::Program &after);

/// The boundary check for a caller that holds the two function values: the closure of each value
/// (its graph and tables, `ProgramGraphHold::holdClosureOf`) is what the effects are read from, not
/// the program the value happens to live in.
bool checkPassBoundary(
    const camel::core::context::context_ptr_t &ctx, const std::string &spec, const Function &before,
    const Function &after);

/// Whether the two commit checks of the effect analysis (docs/design/evaluation/effect-facts.cn.md
/// 4) are asked of a pass whose rewriting interface is the graph module alone -- the exemption of
/// `GraphIRPass::rewritesThroughTheGraphModuleOnly`, which every pass written in Camel answers with
/// yes (src/kernel/execute/camel_pass.cpp).
///
/// Such a pass cannot build the defect the checks look for, so the saving is kept where it is paid
/// for and the theorem is read everywhere else: **a shipped build (`NDEBUG`) does not ask, a debug
/// build asks, and a test asks through `setCamelPassCommitChecksEnabled`** -- a theorem nobody
/// reads is a guess, and a suite that never runs the check cannot say whether the theorem still
/// holds.
///
/// It is a build option and a test's own request, never an environment variable: what a run does is
/// decided by the program, the command line and the build options, and the same rule is written for
/// pass settings ("pass parameters, not environment variables", AGENTS.md).
bool camelPassCommitChecksEnabled();

/// Asks for the checks (or not) for the rest of the process. A release build is the only one whose
/// default is "no", so a test that reads the Camel-pass path in a release build is what calls this.
void setCamelPassCommitChecksEnabled(bool enabled);
