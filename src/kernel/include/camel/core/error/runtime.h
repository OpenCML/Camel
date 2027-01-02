// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/graph_id.h"

#include <cstdint>
#include <exception>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace camel::core::context {
class Context;
class Frame;
} // namespace camel::core::context
namespace camel::runtime {
class GCGraph;
}

namespace camel::core::error {

/// The message of `diag` with `args` put in place of `{0}`, `{1}`, ... the sentence a
/// diagnostic reports, without its position or help. For a report nested inside another — the
/// reason an entry argument was refused says what made it unreadable (design principles 13.2).
std::string runtimeDiagMessage(RuntimeDiag diag, const std::vector<std::string> &args);

enum class RuntimeFaultPolicy : uint8_t {
    AbortCurrentExecution,
    AbortCurrentTask,
    FatalProcess,
};

enum class ExecutionSiteKind : uint8_t {
    Node,
    BytecodePc,
    TaskNode,
    JitPc,
    Unknown,
};

struct ExecutionSiteHint {
    ExecutionSiteKind kind                  = ExecutionSiteKind::Unknown;
    camel::runtime::GCGraph *runtimeGraph   = nullptr;
    size_t pc                               = 0;
    camel::source::origin_id_t cachedOrigin = camel::source::kInvalidOriginId;
    /// Keep the site that raised the fault in the report as a related position, beside the
    /// position the hint names. Off by default: a fault of a macro is reported where the macro
    /// stands and the call that ran it adds nothing, and a kernel that reports a fault of the
    /// program it was asked to translate wants both -- the construct the fault is about, and the
    /// call that asked for the work, which is what tells two calls of the same kernel apart.
    bool keepRaiseSite = false;
};

struct ExecutionSite {
    ExecutionSiteKind kind                  = ExecutionSiteKind::Unknown;
    camel::runtime::GCGraph *runtimeGraph   = nullptr;
    size_t pc                               = 0;
    camel::source::origin_id_t cachedOrigin = camel::source::kInvalidOriginId;
    std::thread::id threadId = std::this_thread::get_id();
    size_t frameDepth        = 0;
    std::string taskLabel;
};

struct ResolvedRuntimeLocation {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    bool hasRange                     = false;
    CharRange range{};
    std::string sourcePath;
};

class DiagnosticSink : public Diagnostics {
  public:
    using Diagnostics::Diagnostics;
};

using diagnostic_sink_ptr_t        = std::shared_ptr<DiagnosticSink>;
using runtime_error_reporter_ptr_t = std::shared_ptr<class RuntimeErrorReporter>;

namespace runtime_fault_detail {

inline std::string argToString(const std::string &value) { return value; }
inline std::string argToString(std::string &&value) { return std::move(value); }
inline std::string argToString(const char *value) {
    return value ? std::string(value) : std::string();
}
inline std::string argToString(char *value) { return value ? std::string(value) : std::string(); }
inline std::string argToString(bool value) { return value ? "true" : "false"; }

template <typename T> std::string argToString(const T &value) {
    std::ostringstream os;
    os << value;
    return os.str();
}

} // namespace runtime_fault_detail

/// A query of a declaration with parameters named parts that are no value's operands (in either
/// order a commutative operator allows). It is not a fault of the program: a condition that reads
/// such a query is false -- the rule does not apply here, the pass does not fail, because a
/// condition is the judgement of whether a rule applies. Whoever evaluates a condition catches
/// it; a run that does not is a defect.
class FactQueryNoValue : public std::exception {
  public:
    explicit FactQueryNoValue(std::string what) : what_(std::move(what)) {}
    const char *what() const noexcept override { return what_.c_str(); }

  private:
    std::string what_;
};

/// A report the fault carries beside its own place: the same work met more than one place it has
/// to refuse, and each of them is a report of its own.
///
/// A pass that works on a whole function (`grad`) refuses every call of a function value it cannot
/// differentiate, not only the first: each refused call is collected, so that a reader fixes them
/// all in one round (design principles 12.1), and the pass that raises the fault is the only one
/// that knows how many there are. What a run shows of them is one fault, naming the first in
/// source order, which is the report a run-time fault records; the others are attached to that
/// one as its related positions, one entry each with its own place and its own reason, and the
/// run-time sink's rule ends the run there (the macro evaluator reports them that way).
struct CarriedReport {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    std::vector<std::string> formatArgs;
    /// Places the report is about beside the one it stands at: where the refused value was chosen.
    std::vector<DiagLabel> related;
};

class RuntimeFault : public std::exception {
  public:
    RuntimeFault(
        RuntimeDiag diag, std::vector<std::string> formatArgs = {}, std::string detail = "",
        std::exception_ptr cause = nullptr, ExecutionSiteHint hint = {},
        RuntimeFaultPolicy policy          = RuntimeFaultPolicy::AbortCurrentExecution,
        std::vector<CarriedReport> carried = {}, std::string kind = {},
        std::vector<std::string> notes = {}, std::string errorLocation = {});

    template <typename... Args> static RuntimeFault make(RuntimeDiag diag, Args &&...args) {
        std::vector<std::string> formatArgs;
        formatArgs.reserve(sizeof...(Args));
        (formatArgs.push_back(runtime_fault_detail::argToString(std::forward<Args>(args))), ...);
        return RuntimeFault(diag, std::move(formatArgs));
    }

    RuntimeDiag diag() const { return diag_; }
    /// The kind of the fault as the program wrote it (`fail('Kind', message)`), or empty for every
    /// fault the compiler, a kernel or a pass raises. A fault that has one is reported and isolated
    /// under that kind instead of the name of the catalogue entry it travels as (design
    /// principles 3.6: `fail` raises a fault whose kind the program chooses).
    const std::string &kind() const { return kind_; }
    const std::vector<std::string> &formatArgs() const { return formatArgs_; }
    const std::string &detail() const { return detail_; }
    std::exception_ptr cause() const { return cause_; }
    const ExecutionSiteHint &hint() const { return hint_; }
    RuntimeFaultPolicy policy() const { return policy_; }
    /// The reports this fault carries beside its own (see CarriedReport): empty for a fault that
    /// met one place, one entry per refused place for a fault a whole-function pass raised.
    const std::vector<CarriedReport> &carried() const { return carried_; }
    /// Lines the report says in words beside its place, with no source range of their own: what a
    /// fault knows as text where the mechanism of a related position would need a range.
    const std::vector<std::string> &notes() const { return notes_; }
    /// The place the error this fault took the place of records: `x!` on a failed value raises the
    /// error as a fault at the `!` and carries the place the error structure holds (design
    /// principles 3.6), which is text and not a range. A boundary that boxes the fault into an
    /// error value gives the error that place as its location; a report of the fault itself still
    /// stands at the `!` and says the error's place beside it. Empty for a fault that is its own
    /// error.
    const std::string &errorLocation() const { return errorLocation_; }

    const char *what() const noexcept override;

  private:
    RuntimeDiag diag_;
    std::vector<std::string> formatArgs_;
    std::string detail_;
    std::string kind_;
    std::exception_ptr cause_;
    ExecutionSiteHint hint_;
    RuntimeFaultPolicy policy_;
    std::vector<CarriedReport> carried_;
    std::vector<std::string> notes_;
    std::string errorLocation_;
    mutable std::string what_;
};

class RuntimeLocationResolver {
  public:
    explicit RuntimeLocationResolver(camel::source::source_context_ptr_t sourceContext)
        : sourceContext_(std::move(sourceContext)) {}

    ResolvedRuntimeLocation resolve(const ExecutionSite &site) const;

  private:
    camel::source::source_context_ptr_t sourceContext_;
};

class RuntimeErrorReporter {
  public:
    RuntimeErrorReporter(
        diagnostic_sink_ptr_t sink, camel::source::source_context_ptr_t sourceContext)
        : sink_(std::move(sink)), resolver_(std::move(sourceContext)) {}

    /// Records the fault in the sink and returns the recorded diagnostic (or throws, when the
    /// sink stops at the first error).
    Diagnostic report(const RuntimeFault &fault, const ExecutionSite &site) const;
    /// The same located diagnostic, not recorded anywhere (`persisted` stays false): what a
    /// fault inside a fault-isolation boundary is carried to the boundary as.
    Diagnostic describe(const RuntimeFault &fault, const ExecutionSite &site) const;
    diagnostic_sink_ptr_t sink() const { return sink_; }

  private:
    diagnostic_sink_ptr_t sink_;
    RuntimeLocationResolver resolver_;
};

ExecutionSite makeGraphExecutionSite(
    camel::source::source_context_ptr_t sourceContext, camel::runtime::GCGraph *graph,
    size_t frameDepth = 0, std::string taskLabel = "");
ExecutionSite makePcExecutionSite(
    camel::source::source_context_ptr_t sourceContext, const camel::core::context::Frame *frame,
    size_t pc, size_t frameDepth = 0, std::string taskLabel = "",
    ExecutionSiteKind kind = ExecutionSiteKind::BytecodePc);

/// The runtime graph a site names, as the error site reads it: its id and its name. The frozen
/// graph (camel/runtime/graph.h) states both, and the site is the core's; these readers answer
/// it without the core holding the graph's layout. A null graph is no graph: the id is
/// `kInvalidGraphId` and the name is empty.
camel::runtime::GraphId runtimeGraphIdOf(const camel::runtime::GCGraph *graph) noexcept;
std::string runtimeGraphNameOf(const camel::runtime::GCGraph *graph);

/// Reports a fault at `site`. Outside every fault-isolation boundary the diagnostic is recorded
/// in the context's sink; inside one (FaultIsolationScope) a fault that can be isolated is only
/// described: the diagnostic returned was not recorded, and whoever catches it at the boundary
/// turns it into an error value. Inside a DescribedFaultScope nothing is recorded either.
/// Either way the caller throws what is returned.
Diagnostic reportRuntimeFault(
    camel::core::context::Context &ctx, const RuntimeFault &fault, const ExecutionSite &site);

// ---- Fault isolation (design principles 3.6; docs/design/evaluation/evaluation.cn.md 6) ----

/// Whether a fault with this diagnostic may become an error value at a fault-isolation
/// boundary. An allow-list of the faults of a program's own computation: defects and limits of
/// the compiler (internal errors, unknown operators, graph capacity, memory) are never isolated,
/// and a diagnostic added later is not isolated until it is listed here.
/// DESIGN-QUESTION(attempt-fault-set)
bool isIsolatableFault(RuntimeDiag diag);

/// Whether `d` is a fault on its way to a fault-isolation boundary: described by
/// reportRuntimeFault inside a boundary, so never recorded, and of an isolatable kind.
bool isIsolatedFault(const Diagnostic &d);

/// Whether an open fault boundary catches this fault, which is what makes it a value the program
/// can read rather than a report: a boundary is open on the calling thread and the fault is of a
/// kind one turns into an error value. A back end that hands a fault to the run's observer asks
/// this, so the answer to "does a boundary take it" is made here and not once per back end.
bool faultIsCaughtByBoundary(const RuntimeFault &fault);

/// Number of fault-isolation boundaries open around what the calling thread is running.
uint32_t faultIsolationDepth();

/// Opens one boundary on the calling thread for its lifetime.
class FaultIsolationScope {
  public:
    FaultIsolationScope();
    ~FaultIsolationScope();
    FaultIsolationScope(const FaultIsolationScope &)            = delete;
    FaultIsolationScope &operator=(const FaultIsolationScope &) = delete;
};

/// A task that runs on another thread on behalf of code inside boundaries: while the object
/// lives the calling thread counts `depth` open boundaries, afterwards what it had.
class InheritedFaultIsolation {
  public:
    explicit InheritedFaultIsolation(uint32_t depth);
    ~InheritedFaultIsolation();
    InheritedFaultIsolation(const InheritedFaultIsolation &)            = delete;
    InheritedFaultIsolation &operator=(const InheritedFaultIsolation &) = delete;

  private:
    uint32_t saved_;
};

/// Opened by a scheduler that decides itself which fault is recorded (the parallel scheduler:
/// of the faults of elements that ran concurrently, only the one of the smallest index is the
/// fault of the run). While one is open on the calling thread, reportRuntimeFault describes
/// every fault and records none, whatever interpreter raises it; the scheduler records the
/// diagnostic it lets through. Scopes nest; a task on another thread opens its own.
class DescribedFaultScope {
  public:
    DescribedFaultScope();
    ~DescribedFaultScope();
    DescribedFaultScope(const DescribedFaultScope &)            = delete;
    DescribedFaultScope &operator=(const DescribedFaultScope &) = delete;
};

template <typename... Args>
[[noreturn]] inline void throwRuntimeFault(RuntimeDiag diag, Args &&...args) {
    throw RuntimeFault::make(diag, std::forward<Args>(args)...);
}

/// A call through a function value reaches a graph this run holds no code for: the value names a
/// graph whose runtime form was never materialized. One wording for every back end, because which
/// back end ran is not what the program did -- the program called a value, and the graph that value
/// names was never planned, so nothing can say what entering it would run. Which graphs a run
/// materializes, and where it does so, is the execution layer's own arrangement; a value that names
/// a graph outside that arrangement is a gap there and not an error of the program.
[[noreturn]] inline void throwUnmaterializedCallTarget() {
    throw RuntimeFault(
        RuntimeDiag::RuntimeError,
        {"a call through a function value reaches a graph whose runtime form was never "
         "materialized: the value names a graph this run holds no code to enter. A run "
         "materializes "
         "the graphs it plans, and the graph this value names was never planned, so nothing can "
         "say "
         "what entering it would run. This is a gap of the execution layer, not an error of the "
         "program."});
}

} // namespace camel::core::error
