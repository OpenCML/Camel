// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace camel::core::context {
class Context;
}

namespace camel::core::error {
class RuntimeFault;
}

namespace camel::execute {

/// The limit on non-tail recursion (design principles 3.6: tail recursion is optimized, non-tail
/// recursion gets a configurable limit). It counts the calls that are open at once and are not
/// in tail position; a tail call replaces its caller and is not counted.
///
/// It is given by --max-recursion-depth <n> (EntryConfig::maxRecursionDepth). Without the
/// option every scheduler stops at kDefaultMaxRecursionDepth: the default is 1000 on all of
/// them, and the parallel scheduler counts like the others (design principles 3.6).
///
/// What is counted is the same on every back end: each call of a function (written directly,
/// made through a function value, or made by a higher-order operator for an element) that is
/// open and was not a tail call. The one call the program does not make itself, the entry
/// graph's call of `main` (or of the initializer of a module-level value), is not counted
/// (kEntryCalls). So with a limit of L, `depth(L - 1)` called from `main` is the deepest that
/// runs, for `func depth(n) = if n == 0 then 0 else 1 + depth(n - 1)`: L calls of `depth` are
/// open at the bottom.
///
/// It is the same for every pipeline that produces the graph, too: a pass that rewrites a call
/// through a function value into a direct call (std::cxx::devirtualize does that to the entry's
/// call of `main`) changes the spelling of that call and nothing about the program, so the deepest
/// call that runs is the same with and without it. Each scheduler folds a tail call into its
/// caller's activation; the entry graph's activation and its call of `main` are exactly the two
/// activations the count subtracts, so the entry's call of its callee is made with an activation of
/// its own, whatever its spelling.
inline constexpr size_t kEntryCalls               = 1;
inline constexpr size_t kDefaultMaxRecursionDepth = 1000;
inline constexpr const char *kMaxRecursionDepthOption = "--max-recursion-depth";

/// The limit on nested calls while std::macro evaluates a call ahead of time (its evaluator has
/// no tail calls: every call counts). `--max-macro-depth <n>`, else kDefaultMaxMacroDepth.
inline constexpr size_t kDefaultMaxMacroDepth = 64;
inline constexpr const char *kMaxMacroDepthOption = "--max-macro-depth";

/// The limit on the rounds one loop may run while it is evaluated ahead of time (design principles
/// 9.8): a loop past it is a compile-time diagnostic where the build must evaluate it, and runtime
/// code where the build only opportunistically knew the call. It is one limit for `std::macro`
/// and for the build-time evaluator -- a `static` call, a `static for`/`static loop`, or a known
/// computation in a `static` expansion -- so the two have one default, not two.
/// 1,000,000 is the round limit `std::macro` already had; build-time evaluation adopts that
/// number rather than inventing a second one. `--max-static-rounds <n>`, else
/// kDefaultMaxStaticRounds. Rounds do not nest, so the count has no relation to the stack and its
/// range is wider than the depth limits'.
inline constexpr size_t kDefaultMaxStaticRounds     = 1'000'000;
inline constexpr size_t kMaxRoundsLimit             = size_t{1} << 40;
inline constexpr const char *kMaxStaticRoundsOption = "--max-static-rounds";

/// The largest value either limit accepts. The interpreters nest on the native stack (NodeVM
/// for every call, FastVM for calls through function values and higher-order operators, the
/// macro evaluator and std::prl for every call), so a count alone cannot promise that the stack
/// holds. Where the bounds of the native stack can be read (kNativeStackGuard), every nested
/// call also checks the stack, and running out of it is the same diagnostic as reaching the
/// count; the count may then be large. Elsewhere the count is all there is, and it cannot be
/// raised above the default.
#if (defined(__linux__) && defined(__GLIBC__)) || defined(_WIN32) || defined(__APPLE__)
inline constexpr bool kNativeStackGuard = true;
#else
inline constexpr bool kNativeStackGuard = false;
#endif
inline constexpr size_t kMaxDepthLimit = kNativeStackGuard ? 1000000 : kDefaultMaxRecursionDepth;

/// The native stack kept free on every platform: the guard refuses one more nested call when the
/// thread's stack pointer is less than this above the low bound of its stack. One rule and one
/// fixed amount for Windows and Linux (and macOS). The check reads the real remaining stack (the
/// bounds of the thread's stack and the stack pointer of the frame that checks); no estimate of
/// what one call takes part in it, and the amount does not follow the size of the thread's stack.
/// The margin covers the call that passed the check, its operators, and the construction of the
/// report. What makes a fixed margin enough is that a limit fault leaves a run by each activation
/// returning, not by raising it through the handler of every open call: the handler of an open
/// call keeps about 8-10 KiB of the native stack alive on Windows while it unwinds the next one
/// (`src/kernel/execute/limits.cpp`, measured on `feat.bindings.python_stack`), which no margin
/// independent of the depth could hold. The node VM and the bytecode VM carry the stop out as a
/// value (`limitStop_` in `src/stdlib/std/nvm/nodevm.h` and `src/stdlib/std/fvm/fastvm.h`).
inline constexpr size_t kNativeStackMargin = 256 * 1024;

/// Bytes of the frame pool of an interpreter that runs with `limit`: 4 KiB per call that may be
/// open (about 4 MiB for the default limit of 1000), up to 256 MiB. The pool is reserved once
/// and only the part in use is touched.
size_t framePoolBytes(size_t limit);

/// A depth limit written as text (an option value, an environment variable): a decimal integer
/// from 1 to kMaxDepthLimit. Anything else is no value.
std::optional<size_t> parseDepthLimit(std::string_view text);

struct RecursionLimit {
    size_t frames = kDefaultMaxRecursionDepth;
    /// Given by the option or the environment, not the default.
    bool given = false;
};

/// The limit in effect for a run in `context`: the option, else the environment, else the
/// default. A value of the environment that parseDepthLimit rejects is ignored here (the
/// command line reports it before anything runs).
RecursionLimit recursionLimit(const core::context::Context &context);
size_t macroDepthLimit(const core::context::Context &context);
/// A round limit written as text: a decimal integer from 1 to kMaxRoundsLimit.
std::optional<size_t> parseRoundLimit(std::string_view text);
/// The rounds one loop may run while it is evaluated ahead of time in `context`: the option, else
/// kDefaultMaxStaticRounds. `context` may be null for an evaluation that has no runtime context.
size_t staticRoundLimit(const core::context::Context *context);

/// The fault of a call that is not in tail position and would be open call number `limit + 1`.
/// `graphName` is the graph the call is written in. Every back end raises this one, so the
/// diagnostic reads the same on all of them; they report it at the call expression.
[[noreturn]] void throwRecursionLimitReached(std::string_view graphName, size_t limit);
/// The same fault as a value, for a back end that records it in its run and leaves by returning
/// (`limitStop_` in nodevm.h/fastvm.h): the report is then made once, at the activation that met
/// the limit. `RuntimeFault` is complete at the definition of the back end, not here.
camel::core::error::RuntimeFault recursionLimitFault(std::string_view graphName, size_t limit);
/// The fault of a call refused because the native stack of the thread is nearly full, with
/// `openCalls` calls open, before the count reached the limit.
[[noreturn]] void throwNativeStackExhausted(std::string_view graphName, size_t openCalls);
/// The same fault as a value (see `recursionLimitFault`).
camel::core::error::RuntimeFault
nativeStackExhaustedFault(std::string_view graphName, size_t openCalls);

/// Thrown when a run that carries its limits as a return value meets one of them. The fault
/// itself is recorded in the pass (`limitStop_`); this empty marker only leaves the walk that met
/// it, and none of the handlers of the walk catch it: not a fault (`catch (RuntimeFault)`), not a
/// report (`catch (Diagnostic)`), not a boundary's error value (`runAcrossBoundary`), and not a
/// callee's handed fault (`catch (PropagatedFault)`). The pass reports the fault at the activation
/// that met it and throws the report once, at its entry. It is distinct from every fault type on
/// purpose: a handler that catches one of those must not turn a limit into something else.
struct LimitStop {};

/// What stands in place of the limit in that diagnostic (throwNativeStackExhausted), for a back
/// end that raises it itself.
std::string nativeStackExhaustedDetail(size_t openCalls);

/// False when `--native-stack-guard off` was given: the checks of the native stack are then
/// skipped and only the counts stop a recursion. A switch for measuring where the stack really
/// ends (a raised limit then ends in a crash); not for normal use.
bool nativeStackGuardEnabled();
/// Applies `--native-stack-guard <on|off>`, before anything runs.
void setNativeStackGuardEnabled(bool enabled);
/// The bounds of the calling thread's native stack (it grows down from `high`); both 0 where
/// they cannot be read. Read once per thread.
void nativeStackBounds(uintptr_t &low, uintptr_t &high);
/// True when the calling thread has less native stack left than kNativeStackMargin: the room one
/// more nested call of an interpreter, the operators it calls and the report of a stop need. The
/// check is against the real remaining stack (the low bound and the stack pointer here), not an
/// estimate of what the calls made so far took. Always false where the stack bounds cannot be read
/// (!kNativeStackGuard).
bool nativeStackNearlyExhausted();
/// The lowest stack address at which the calling thread still passes that check: the low bound
/// plus kNativeStackMargin. Code that cannot call nativeStackNearlyExhausted (native code compiled
/// by std::jit) compares its stack pointer with this. 0 where the bounds cannot be read or the
/// guard is switched off: no stack pointer is below it.
uintptr_t nativeStackFloor();
/// Native stack the calling thread has used so far, in bytes (0 where it cannot be read).
size_t nativeStackUsed();
/// Size of the calling thread's native stack in bytes (0 where it cannot be read).
size_t nativeStackSize();

} // namespace camel::execute
