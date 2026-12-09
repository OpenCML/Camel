// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a run did, per operator, per step and per device (`std::profile`, design
 * docs/design/gpu/README.cn.md 5.6).
 *
 * The session is off unless the pipeline names `std::profile`: every hook below is one call
 * that reads a flag and returns, and the back ends pay it at the places where the answer is
 * counted anyway (one per loop round, one per device kernel, one per transfer). Nothing here
 * is compiled out in a release build: a pass that is not on the command line costs nothing,
 * and one that is works in every build.
 *
 * What is recorded, and where from:
 *
 *   - operators: the CPU time inside an operator call, per operator, through the timing thunks
 *     of profile/operators.h (a scheduler hands out a thunk in place of the operator it resolved
 *     while the session is on). One entry per URI, with its calls and its total time. The same
 *     row says how much of that time was inside the Camel allocators, how many allocations the
 *     call made, how many were data blocks and how many payload bytes they asked for
 *     (profile/allocation.h): an operator boundary alone cannot separate a kernel's arithmetic
 *     from the allocation and packing it does, and this column does the allocation part.
 *   - steps: a step is one round of a loop of the program (`loopRound`), which every back end
 *     reports from camel/execute/loop_frame.h: nvm, fvm, jit and the macro evaluator share
 *     `loopEnd`. The report reads the numbers per round of every loop that ran, and picks the
 *     loop that carries the most operators per round as the step loop of the program (the
 *     training loop of a training step; a loop nested in it has fewer operators per round). The
 *     step also says how many allocations one round made and what they cost.
 *   - fusion groups: the one pass a back end ran for a group of nodes (camel/execute/
 *     fusion_group.h) is not an operator call, so it gets a row of its own: the attribute that
 *     names the group, its members' operators in execution order, how many times it ran and what
 *     its kernel cost. Its members ran no operator, so they have no operator row; the row says
 *     how many operator executions each run stood for. The group row's executions plus the
 *     operator rows' calls are the program's operator executions: each one is counted once.
 *   - devices: one kernel launch, one host/device transfer and one synchronisation, recorded
 *     by the module that does them (tiles today: measures/kernels, uploads/downloads, waits).
 *   - compilation: the phase recorder of camel/utils/phase_timer.h (parse, GCT, GIR, every pass,
 *     the run), which the driver turns on when the pipeline names `std::profile`; a module that
 *     compiles on the device at run time (NVRTC) reports its own compile time with
 *     `deviceCompile`.
 *
 * The counters are atomics: a parallel scheduler records from its workers too. Step boundaries
 * are only taken on the thread that enabled the session (the driver's), which is where the
 * rounds of the program's own loops run.
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iosfwd>
#include <ostream>
#include <span>

#include "camel/profile/build_mode.h"

#include <string>
#include <string_view>

namespace camel::profile {

#ifdef CAMEL_DLL_EXPORTS
namespace detail {
/// The flag enabled() reads. Only the core's own translation units see it: libcamel exports
/// functions, not variables, so a module (and the tool) keeps calling the function.
extern std::atomic<bool> enabledFlag;
} // namespace detail
#endif

/// Whether the session is recording. Out of line on purpose: libcamel is a DLL on Windows,
/// which exports functions but not variables. One call, no branch in the caller's hot path.
bool enabled() noexcept;

/// `enabled()` for the core's own hot paths, where the call is measurable: an interpreter asks
/// once a round of a loop (camel/execute/loop_frame.h). Inside libcamel it is the flag itself;
/// anywhere else it is the exported call.
///
/// The answer is a constant `false` in a build without the session (`camel/profile/build_mode.h`):
/// the session's recorders and its per-round call stand in `if constexpr (kProfile)` at their call
/// sites, so a Release build carries neither the load nor the call, and the compiler folds the
/// branch away. A profile build reads the flag exactly as before, so what it prints is decided by
/// the pass parameters as it always was.
inline bool enabledInline() noexcept {
    if constexpr (!camel::profile::kProfile) {
        return false;
    }
#ifdef CAMEL_DLL_EXPORTS
    return detail::enabledFlag.load(std::memory_order_relaxed);
#else
    return enabled();
#endif
}

/// Starts recording (the driver's thread). Idempotent; `reset` empties what was recorded.
void enable();
void reset();

/// Records one round of the loop written at `origin` (one step of a program whose step loop is
/// that loop). Called by camel/execute/loop_frame.h from every back end.
void loopRound(uint64_t origin) noexcept;

/// Records one execution of a fusion group (camel/execute/fusion_group.h): `key` is the
/// attribute that names it and `name` its value (the name the module registered), `members` the
/// operators of the nodes it computed in execution order (the tail last), and `ns` what its
/// kernel cost. Called once per run of a group by the registry that ran it.
///
/// A group's name identifies one kernel and one shape: the first execution fixes the member list
/// a row shows, and later executions pass the same list. Its members ran no operator, so they get
/// no operator row; `runs * members.size()` is how many operator executions the group stood for,
/// and the report counts them exactly once.
void fusionGroup(
    std::string_view key, std::string_view name, std::span<const std::string_view> members,
    uint64_t ns);

/// The marks of one execution plan, when it is built: how many update nodes it decided reuse the
/// storage of the value they are given (layer 1), how many it left to the array's own count
/// (layer 2), and how many it decided copy (layer 3) (docs/design/arrays-memory/README.cn.md
/// 4.3.1). Every plan of the run reports its own marks; a plan built and never run counts too.
void planUpdateMarks(size_t reuseInput, size_t byArrayCount, size_t copy) noexcept;
/// An update operator asked the array itself whether its storage may be written where it is
/// (Array::canWriteInPlace) and this is the answer: true when the only reference to a block the
/// array owns is its own, so the update changed it there, false when the update copied. Asked at
/// every update an in-place form runs.
void arrayCountAnswer(bool inPlace) noexcept;

/// Which array primitive moved the payload: one per place that copies a whole array's elements --
/// the array primitives of `camel/core/rtdata/array.cpp`, and `Block::grow` in
/// `camel/core/mm/block.cpp`, which moves the bytes when the block under a growing array is
/// reallocated -- so a reading says where the copy came from and not only that one happened. The
/// primitive names the storage it moved as well: `GrowSlots` and `SecondName`'s slot branch copy a
/// slot array's own storage, the others copy a compact array's data block.
enum class ArrayCopySite : std::uint8_t {
    GrowSlots,   ///< `Array::reallocateSlots`: a slot array grew into its own storage
    GrowBlock,   ///< `Array::growCompact`: inline data, or a shared block, moved into a fresh block
    BlockGrow,   ///< `Block::grow`: the block under a growing array was reallocated and its bytes
                 ///< moved
    ReuseBlock,  ///< `Array::reusableBlock`: an update moved the payload into the block it will
                 ///< write
    EnsureBlock, ///< `Array::ensureBlock`: inline data moved into a block so another name can share
                 ///< it
    SecondName,  ///< `Array::shareForSecondName`: the second name got a copy of the inline payload
    Clone,       ///< `Array::clone`: a whole array copied (the copying form of an operator runs it)
    Count
};

inline constexpr size_t kArrayCopySites = static_cast<size_t>(ArrayCopySite::Count);

/// What one array copy moved: how many elements it copied and the payload bytes they took.
struct ArrayCopyCounts {
    uint64_t calls    = 0;
    uint64_t elements = 0;
    uint64_t bytes    = 0;
};

/// What `arrayCopied` recorded so far, one record per site in `ArrayCopySite` order.
struct ArrayCopyReading {
    ArrayCopyCounts sites[kArrayCopySites];
};

/// Records one array copy: `site` is the primitive that moved the payload, `elements` how many
/// elements it copied and `bytes` the payload bytes they took. Called from the array primitives
/// while the session is on.
void arrayCopied(ArrayCopySite site, uint64_t elements, uint64_t bytes) noexcept;

/// What `arrayCopied` has recorded so far: the reading of what the arrays copied, and where from.
/// It is the half the allocation counters cannot see -- a copy that reuses a block allocates
/// nothing, so it is absent from every allocation count.
ArrayCopyReading arrayCopyReading() noexcept;

/// The name a reading prints for a site ("grow-block", "clone", ...).
std::string_view arrayCopySiteName(ArrayCopySite site) noexcept;

/// `arrayCopied`, asked the way the array primitives ask it: the call and its branch are absent
/// from a release build (`camel/profile/build_mode.h`, `kProfile`), and a run with no session
/// (`std::profile` off) pays one flag read and no atomic.
inline void arrayCopy(ArrayCopySite site, uint64_t elements, uint64_t bytes) noexcept {
    if constexpr (camel::profile::kProfile) {
        if (enabledInline()) {
            arrayCopied(site, elements, bytes);
        }
    }
}

/// What `planUpdateMarks` and `arrayCountAnswer` have recorded so far, together: the marks are what
/// the plans decided and the counts are what the arrays answered when an in-place update asked, so
/// the two halves of storage reuse can be read side by side. A reading prints them
/// (camel/runtime/operator_reuse.h, `inspect --reuse`); nothing else changes because they exist.
struct UpdateReuseCounters {
    uint64_t plans        = 0; ///< plans whose marks were recorded
    uint64_t reuseInput   = 0; ///< update nodes a plan decided reuse their input's storage
    uint64_t byArrayCount = 0; ///< update nodes a plan left to the array's own count
    uint64_t copy         = 0; ///< update nodes a plan decided copy
    uint64_t inPlace      = 0; ///< arrays that answered `write it where it is`
    uint64_t copied       = 0; ///< arrays that answered `another holder has the bytes`
};
UpdateReuseCounters updateReuseCounters() noexcept;

/// One device kernel ran: `label` names it (the module's own label, "launch"), `ns` is what the
/// device spent on it when the caller measured that (0 otherwise).
void kernelLaunch(std::string_view label, uint64_t ns = 0);
/// `bytes` were moved between the host and a device; `toDevice` says which way.
void transferToDevice(uint64_t bytes);
void transferToHost(uint64_t bytes);
/// The host waited for a device (`what`: "stream", "event", "download", ...).
void synchronise(std::string_view what);
/// A module compiled code on the device at run time (NVRTC): `what` is the unit, `ns` the time.
void deviceCompile(std::string_view what, uint64_t ns);

/// Work of the runtime that is not an operator call but costs time, one line of the report's phases
/// section per `name` (`exec:plan`, `fvm:bytecode`), apart from the operator table: it counts the
/// spans and their time, and is no operator execution, so it is in none of the operator counts or
/// in "time inside operator calls". Recorded only while the session is on.
void phaseTime(std::string_view name, uint64_t ns);

/// Times its own lifetime as one `phaseTime` span of `name`; does nothing while the session is off.
/// `name` must outlive the scope.
class PhaseScope {
  public:
    explicit PhaseScope(std::string_view name) : name_(name), on_(enabled()) {
        if (on_) {
            start_ = std::chrono::steady_clock::now();
        }
    }
    PhaseScope(const PhaseScope &)            = delete;
    PhaseScope &operator=(const PhaseScope &) = delete;
    ~PhaseScope() {
        if (on_) {
            phaseTime(
                name_,
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now() - start_)
                                          .count()));
        }
    }

  private:
    std::string_view name_;
    bool on_;
    std::chrono::steady_clock::time_point start_{};
};

/// The back end that ran the program, as the report shows it (`std::fvm`).
void setBackend(std::string backend);
/// The device the back end ran on ("cpu", "cuda:0"); `cpu` when nothing said otherwise.
void setDevice(std::string device);

/// Why a loop over a tensor in the program stays on the host: the pass writes one of these per
/// LOOP node it finds (the place is the origin of the node, the reason names the operators and
/// what kept them off the device).
struct HostLoopHint {
    uint64_t origin = 0;
    std::string graph;
    /// The place in the source ("test/cases/<name>.cml:12:9"), when the origin resolves to one.
    std::string position;
    /// The operators of the body, in source order, comma separated ("tensor:add, tensor:mul").
    std::string operators;
    /// True when the body is a pure element-wise chain: one kernel could do the whole round.
    bool elementwise = false;
    /// The rounds make a tensor element by element (the sequence is a tensor's elements).
    bool tensor = false;
    /// Why it did not go to a device, as a sentence.
    std::string reason;
};
void addHostLoopHint(HostLoopHint hint);

/// Where the loop written at `origin` is in the source: the pass notes one of these per LOOP
/// node, so the report of a step says the file and the line rather than an origin number.
void noteLoopPosition(uint64_t origin, std::string position);

/// What the report writes.
struct ReportOptions {
    /// Rows of the operator table; 0 writes every operator that ran.
    size_t top = 24;
    /// Report the element-wise loops that ran on the host.
    bool hints = true;
    /// Print the text report when the run ends. False for a pass that only turns on a diagnostic
    /// (an effect trace, the allocator's statistics) and wants no report on the program's output.
    bool report = true;
};

/// What the pass was written with (`std::profile top=... hints=... json="..."`): the driver
/// reads it when the run ends, which is when the report is written.
void setReportOptions(const ReportOptions &options);
ReportOptions reportOptions();
/// A file the JSON report is also written to, empty for none.
void setJsonPath(std::string path);
std::string jsonPath();

/// The kernel-timing table (`std::profile opstats=true`). When it is on, a module that serves
/// its kernels from a dispatch map (tensor today) hands out timing trampolines instead of the
/// kernels and prints one row per operator when the run ends: calls, total time, time per call.
/// It is a reading of its own, not a part of the report, and it does not start the session.
void setKernelTiming(bool on);
bool kernelTiming() noexcept;

/// The variant trace (`std::profile variant_trace=true`): one line for every value whose type the
/// runtime reads while relocating it, with the three things that can disagree -- the value, the
/// type it is read as, and the tag and field count it carries. A reading of its own; it starts
/// nothing.
void setVariantTrace(bool on);
bool variantTrace() noexcept;

/// The commit-check counts (`std::profile commit_check_counts=true`): one line per commit with the
/// `--commit-check` reading in force, the graphs the published and the starting program hold, the
/// graphs the commit re-encoded, and the entries the check loop walked. A reading of its own; it
/// starts nothing, and it is set before any pass can execute the program. Only a profile build
/// carries the code that prints it (`camel/profile/build_mode.h`, `kProfile`); the flag itself is
/// kept in every build so that the site which prints needs no second question.
void setCommitCheckCounts(bool on);
bool commitCheckCounts() noexcept;

/// The live-version holders (`std::profile live_version_holders=true`): the collector's one line at
/// every sweep -- the current, detached, pinned, provisional and run-rooted programs and graphs,
/// the marked graphs no root holds, and the marked programs outside every root. A reading of what a
/// sweep still finds rooted; it starts nothing, and it is set before any pass can execute the
/// program. Only a profile build carries the code that prints it (`camel/profile/build_mode.h`,
/// `kProfile`), and off is the default in every build, so a profile run prints this line only when
/// it names the parameter.
void setLiveVersionHolders(bool on);
bool liveVersionHolders() noexcept;

/// Writes the text report (what `std::profile` prints) to `os`, and stops recording.
void reportText(std::ostream &os, const ReportOptions &options);
/// The same report as one JSON object, without stopping the recording (for tests and tools).
std::string reportJson(const ReportOptions &options);

/// The measured cost of the timing itself: nanoseconds per recorded operator call. Filled once,
/// at the first report, by timing the timestamp pair the thunks use.
double measurementOverheadNs();

} // namespace camel::profile
