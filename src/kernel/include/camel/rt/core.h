// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The runtime of the programs std::cpp writes: faults, the recursion limit, the end of a
 * program, and the thread it runs on (docs/design/cpp-standalone/README.cn.md, sections 7 and
 * 3.3).
 *
 * This header belongs to the kernel's public surface (camel/rt.h) and uses the C++20 standard
 * library and camel/utils/big_stack_thread.h only. A generated program links the kernel
 * archive named by its link plan; the runtime entry here is the one the kernel keeps, not a
 * second copy in the standard library.
 *
 * Faults. A place of the program where a fault can happen is a Site, a constant the generated
 * program defines. It holds the report of that fault in the two formats of `camel` (`text`, the
 * default, and `short`), rendered by the compiler when it wrote the program, so that the text is
 * the one the interpreters print, byte for byte. The program prints the `text` form: the format is
 * the compiler's `--diag-format`, and nothing reads it out of the environment at run time. What is
 * known only when the fault happens (an index, a length) is written there as a placeholder,
 * the byte 0x1F followed by one digit, the position of the value among the arguments of
 * fault(). A value the compiler did know when it wrote the program (the recursion limit the
 * program was translated with) is written as that value, and `Site::filled` names it: fault()
 * puts the value in effect in its place, so a different limit in the environment still shows
 * in the report (design note 7.4).
 */

#pragma once

#include "camel/utils/big_stack_thread.h"

#ifdef CAMEL_RT_ALLOCATIONS
#include "camel/core/rt/make.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace camel::rt {

// ---- Faults ----

/// A place where a fault can happen, and what a fault there reports (see the file comment).
/// An `attempt` turns the fault into an error value of kind, message and location.
struct Site {
    const char *text;     // the report in the default format
    const char *brief;    // the report in the one-line format
    const char *kind;     // the diagnostic's name without its prefix: "DivisionByZero"
    const char *message;  // its message
    const char *location; // `file.cml:line:col`, the file without its directory
    const char *filled;   // a value the compiler knew, written in the report: fault() replaces
                          // its first occurrence in the message; null when there is none
};

/// A place where an operator of a runtime module runs (bridge.h): what kind of fault it raises
/// is known only when it does, so the report is put together then from the diagnostic the
/// runtime gives and these parts, rendered by the compiler like a Site.
struct Place {
    const char *excerpt;  // the source excerpt of the default format: `  --> file:line:col` ...
    const char *where;    // the start of the one-line format: `(module)file:line:col`
    const char *location; // `file.cml:line:col`, the file without its directory
};

/// The byte that, followed by a digit, stands for a value only known when the fault happens.
inline constexpr char kFaultValueMark = '\x1f';

/// `text` with the values in place of their marks.
inline std::string withValues(std::string_view text, const std::vector<std::string> &values) {
    std::string out;
    out.reserve(text.size() + 32);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == kFaultValueMark && i + 1 < text.size()) {
            const std::size_t k = static_cast<std::size_t>(text[i + 1] - '0');
            if (k < values.size()) {
                out += values[k];
            }
            ++i;
            continue;
        }
        out.push_back(text[i]);
    }
    return out;
}

/// A fault: it ends the program with a located report unless an `attempt` catches it, which
/// makes it an error value of its kind, message and location.
class Fault {
  public:
    struct Texts {
        std::string text;     // the report in the default format
        std::string brief;    // the report in the one-line format
        std::string kind;     // for an error value
        std::string message;  // for an error value
        std::string location; // for an error value
    };

    explicit Fault(Texts texts) : texts_(std::move(texts)) {}

    /// The report in the default format, or in the one-line format.
    const std::string &report(bool brief) const { return brief ? texts_.brief : texts_.text; }
    const std::string &kind() const { return texts_.kind; }
    const std::string &message() const { return texts_.message; }
    const std::string &location() const { return texts_.location; }

  private:
    Texts texts_;
};

/// Raises a fault at `site`; `values` are the texts the report's marks stand for, and, for a
/// site with a known value (`filled`), the value in effect.
[[noreturn]] inline void fault(const Site &site, const std::vector<std::string> &values = {}) {
    const auto replaceFirst = [](std::string &text, std::string_view from, std::string_view to) {
        if (from.empty()) {
            return;
        }
        if (const std::size_t at = text.find(from); at != std::string::npos) {
            text.replace(at, from.size(), to);
        }
    };
    std::string message = withValues(site.message, values);
    std::string text    = withValues(site.text, values);
    std::string brief   = withValues(site.brief, values);
    if (site.filled != nullptr && site.filled[0] != '\0' && !values.empty()) {
        // The compiler wrote how it knew the value (the limit the program was translated
        // with); the message in the reports is replaced by the one with the value in effect.
        const std::string translated = site.message;
        std::string actual           = translated;
        replaceFirst(actual, site.filled, values.front());
        replaceFirst(text, translated, actual);
        replaceFirst(brief, translated, actual);
        message = std::move(actual);
    }
    throw Fault(
        Fault::Texts{
            std::move(text),
            std::move(brief),
            site.kind,
            std::move(message),
            site.location});
}

/// `exit(n)`: the program ends with exit code `n` once the output is written. A C++ exception,
/// so that the stack unwinds (and no `attempt` takes it for a fault).
struct ExitRequest {
    int code;
};

[[noreturn]] inline void exit(int64_t code) { throw ExitRequest{static_cast<int>(code)}; }

// ---- The bottom type ----

/// `never` (design principles 3.9): the type nothing inhabits. A value of it stands where a value
/// of any type is wanted -- the arm of a branch that gives no value, the right of a `let`, the
/// argument of a call -- so it converts to every type, and no conversion is ever taken: the only
/// way to be of this type is to end the program.
struct Never {
    template <typename T> operator T() const {
        std::abort(); // not reached: `fail` throws before it gives anything back
    }
};

/// `fail('Kind', message)` (:op/fail, src/kernel/builtin/operators/tagged.cpp): the fault the
/// program raises itself, reported where the call stands, under the kind the program wrote (design
/// principles 3.9). Nothing of it is returned.
[[noreturn]] inline Never fail(const Site &site, std::string_view message) {
    fault(site, {std::string(message)});
}

// ---- The recursion limit ----

/// The number of calls that are open, not in tail position, below the current function (design
/// principles 3.9; camel/execute/limits.h). It is an argument of every generated function that
/// makes calls, so that it lives in a register.
using Depth = uint32_t;

/// The limit in effect: the one the program was translated with (set by run()).
inline uint32_t recursionLimit = 1000;

/// The largest limit: what camel/execute/limits.h accepts where the native stack is guarded.
inline constexpr uint32_t kMaxRecursionLimit = 1000000;

/// One more open call, made at `site` from a function `depth` calls deep. With a limit L, the
/// L-th open call is the last that is made (the entry's call of `main` is not counted: main
/// runs at depth 0). The report names the calling graph and the limit (value 0).
inline Depth call(Depth depth, const Site &site) {
    if (depth >= recursionLimit) [[unlikely]] {
        fault(site, {std::to_string(recursionLimit)});
    }
    return depth + 1;
}

// ---- Output ----

/// Writes `text` to standard output as it is (no line-end translation, see run()).
inline void write(std::string_view text) { std::fwrite(text.data(), 1, text.size(), stdout); }

/// Writes `text` to standard error as it is: what `debug::print` writes (format.h), so what the
/// program itself outputs stays apart from what the debugger sees.
inline void writeErr(std::string_view text) { std::fwrite(text.data(), 1, text.size(), stderr); }

// ---- Running a program ----

namespace detail {

/// The native stack the program runs on: room for `limit` open calls of a generous frame
/// size, at least 64 MiB and at most 1 GiB. Only the pages a deep recursion touches are used.
inline std::size_t stackBytesFor(uint32_t limit) {
    constexpr std::size_t kBytesPerCall = 512;
    constexpr std::size_t kMin          = std::size_t{64} << 20;
    constexpr std::size_t kMax          = std::size_t{1} << 30;
    return std::clamp(static_cast<std::size_t>(limit) * kBytesPerCall, kMin, kMax);
}

} // namespace detail

/// Runs the entry of a generated program and gives the process's exit code.
///
/// `entry` runs `main` and gives 0, or 1 when `main`'s declared `T!` failed (nobody handled the
/// error value). The exit code of the program is `exit(n)`'s alone (design principles 9.8): the
/// value `main` returns is an ordinary function's value and never a code. A fault ends the
/// program: the output written so far is flushed, then the report is written to standard error,
/// which is where `camel` writes its own diagnostics (src/tools/camel-cli/check.cpp), so the
/// program's standard output stays the program's own, and the exit code is 1.
///
/// The program runs on a thread of its own whose stack has room for the recursion limit;
/// `translatedLimit` is the limit the program was translated with.
template <typename Entry> int run(uint32_t translatedLimit, Entry &&entry) {
#ifdef _WIN32
    // The program writes the same bytes on every platform (design principles 11.5): no CRLF.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    recursionLimit = translatedLimit;

    int code = 0;
    // CAMEL_TIME set: the wall time of the program's own `main` is written to standard error at
    // exit (one line, `camel-time exec_ns=<n>`). Off by default.
    const bool timed = std::getenv("CAMEL_TIME") != nullptr;
    std::chrono::steady_clock::time_point began, ended;
    camel::utils::BigStackThread thread(detail::stackBytesFor(recursionLimit), [&] {
        began = std::chrono::steady_clock::now();
        try {
            code = entry();
        } catch (const Fault &f) {
            std::fflush(stdout);
            // The program's own output is standard output; a fault's report is a diagnostic and
            // goes to standard error, where `camel` writes its diagnostics, so a program's output
            // is the same whether it ended in a fault or not (see run()). The form is the text one:
            // a generated program has no `--diag-format` of its own, and the format is a switch of
            // the compiler's rather than a setting read from the environment (design principles
            // 9.3, `docs/technical/47_command_line_over_environment.md`).
            const std::string report = f.report(false);
            std::fwrite(report.data(), 1, report.size(), stderr);
            std::fwrite("\n", 1, 1, stderr);
            std::fflush(stderr);
            code = 1;
        } catch (const ExitRequest &request) {
            code = request.code;
        }
        ended = std::chrono::steady_clock::now();
    });
    thread.join();
    std::fflush(stdout);
    if (timed) {
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(ended - began);
        std::fprintf(stderr, "camel-time exec_ns=%lld\n", static_cast<long long>(ns.count()));
    }
#ifdef CAMEL_RT_ALLOCATIONS
    detail::printAllocationReadings(stderr);
#endif
    return code;
}

} // namespace camel::rt
