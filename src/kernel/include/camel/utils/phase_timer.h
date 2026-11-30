// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Phase timing of one compiler run: where the wall-clock time and the heap allocations of
 * `camel x.cml <passes>` go, phase by phase (start-up, parse, GCT, GIR, each pass, teardown).
 *
 * Off by default. It is switched on by `camel --time-phases` (standard error),
 * `camel --time-phases=<file>` or by the environment variable CAMEL_TIME_PHASES=<file>
 * (`-` is standard error), and the report is one JSON
 * object: one entry per phase with its wall-clock time and its CPU time (user + system; -1 where
 * the platform has no such accounting), and with the counting allocator
 * also its allocations; benchmarks/compile/ renders the tables.
 *
 * The two times answer different questions. The wall clock is what a user waits for and what the
 * host's load stretches: a CPU-bound phase reads several times longer on a busy host without
 * having used more CPU. CPU time is what the phase itself cost, and it is what a ceiling that
 * should mean a regression is read against.
 *
 * Cost when off: a Scope is one load of a global flag and one branch at each end, and scopes
 * are only placed around whole phases (a module, a pass), never inside a loop over nodes.
 *
 * A phase is a named interval; phases nest (the GIR phase of a module contains the phases of
 * the modules it imports) and repeat (one "gct" per module). Each one records its start, its
 * duration and, when the counting allocator shim (test/tools/allocshim) is preloaded, the
 * number and bytes of heap allocations made while it was open. The shim is found by symbol
 * at run time; without it the allocation fields are absent from the report.
 *
 * The recorder is process-wide and meant for the thread that drives the compilation: scopes
 * opened on other threads are ignored (their nesting could not be told apart).
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace camel::utils::phase {

namespace detail {
void begin(std::string_view name, std::string_view detail);
void end();
} // namespace detail

/// Whether phases are being recorded. Out of line on purpose: libcamel is a DLL on Windows,
/// exported with WINDOWS_EXPORT_ALL_SYMBOLS, which exports functions but not variables, so
/// the flag itself cannot be read from another binary. Scopes are coarse; the call is cheap.
bool enabled();

/// Whether the counters will be read: a report was asked for (`enable`), not only recording
/// (`enableRecording`). Work that exists only to produce a counter, such as walking a tree to
/// count its nodes, is done under this and not under enabled().
bool counting();

/// Starts recording; the report goes to `path` (`-`: standard error) when report() is called.
/// The time origin of the report is this call. Calling it again only replaces the path.
void enable(const std::string &path);

/// Starts recording without a report file: another reader (the report of `std::profile`, which
/// asks for snapshot()) takes the phases. No file is written by report() in this mode.
void enableRecording();

/// Starts recording when the environment variable CAMEL_TIME_PHASES names a path.
void enableFromEnvironment();

/// One phase, open for the lifetime of the object. `name` is the kind of phase ("gct",
/// "pass"), `detail` what it was applied to (a module name, a pass name); the report keeps
/// them apart so that phases can be summed by kind.
class Scope {
  public:
    explicit Scope(std::string_view name, std::string_view detail = {}) : open_(enabled()) {
        if (open_) {
            detail::begin(name, detail);
        }
    }
    ~Scope() {
        if (open_) {
            detail::end();
        }
    }

    Scope(const Scope &)            = delete;
    Scope &operator=(const Scope &) = delete;

  private:
    bool open_;
};

/// Opens a phase that is closed by a later call of closeOpen() instead of by a scope: for an
/// interval that starts where a destructor runs (the teardown of a run). No-op when off.
void open(std::string_view name, std::string_view detail = {});
/// Closes the phase opened last, if any is open.
void closeOpen();

/// Adds `value` to the counter `name` of the report (object counts: "gct.nodes", ...). The
/// counters are for quantities that are free to obtain or are only computed under counting().
/// Ignored when nothing will read them.
void count(std::string_view name, uint64_t value);

/// Writes the report and stops recording. Phases still open are closed first. No-op when off.
void report();

/// The report as JSON, without stopping: what report() writes. For tests.
std::string toJson();

/// One phase as another report reads it (the `std::profile` report writes the compilation
/// phases in its own table). A phase that is still open has wallNs = the time so far.
struct PhaseRecord {
    std::string name;
    std::string detail;
    uint32_t depth = 0; // how many phases were open when this one opened
    int64_t startNs = 0;
    int64_t wallNs  = 0;
};
/// The phases recorded so far, in the order they opened (a parent precedes its children), copies
/// of them. Empty when recording is off.
std::vector<PhaseRecord> snapshot();

} // namespace camel::utils::phase
