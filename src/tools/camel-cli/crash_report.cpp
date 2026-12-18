// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The handlers that print a fatal signal's stack to standard error before the process ends.

#include "crash_report.h"

#if defined(__linux__)
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>

namespace {

constexpr int kMaxFrames = 64;
void *frames[kMaxFrames];

// The main thread reports a stack overflow from here; a worker thread reports on its own stack.
// Signal delivery and the unwinding stay on the crashing thread either way.
alignas(16) char altStack[64 * 1024];

void writeAll(const char *text) {
    const char *end = text;
    while (*end != '\0') {
        ++end;
    }
    while (text < end) {
        const ssize_t written = ::write(STDERR_FILENO, text, static_cast<size_t>(end - text));
        if (written > 0) {
            text += written;
            continue;
        }
        if (written < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
}

const char *signalName(int signo) {
    switch (signo) {
    case SIGSEGV:
        return "SIGSEGV";
    case SIGBUS:
        return "SIGBUS";
    case SIGABRT:
        return "SIGABRT";
    default:
        return "SIG?";
    }
}

// Only asynchronous-signal-safe calls from here on: no allocation, iostream or stdio formatting.
void onCrash(int signo) {
    writeAll("[crash backtrace] signal=");
    writeAll(signalName(signo));
    writeAll("\n");
    const int depth = ::backtrace(frames, kMaxFrames);
    if (depth > 0) {
        ::backtrace_symbols_fd(frames, depth, STDERR_FILENO);
    }
    struct sigaction plain{};
    plain.sa_handler = SIG_DFL;
    sigemptyset(&plain.sa_mask);
    ::sigaction(signo, &plain, nullptr);
    (void)::raise(signo);
}

bool handledBeforeStart(int signo) {
    struct sigaction current{};
    if (::sigaction(signo, nullptr, &current) != 0) {
        return true;
    }
    if ((current.sa_flags & SA_SIGINFO) != 0) {
        return current.sa_sigaction != nullptr;
    }
    return current.sa_handler != SIG_DFL;
}

} // namespace
#endif

void installCrashReport() {
#if defined(__linux__)
    // Another runtime that already owns one of these signals (a sanitizer or a preloaded stack
    // facility) keeps the report it installed. An ordinary start has the default disposition.
    if (handledBeforeStart(SIGSEGV) || handledBeforeStart(SIGBUS) || handledBeforeStart(SIGABRT)) {
        return;
    }
    // The first backtrace() may load the unwinder and allocate, which must not happen inside the
    // signal handler. Warm it once while the process is still starting and no handler is installed.
    void *warm[1];
    (void)::backtrace(warm, 1);
    stack_t alternative{};
    alternative.ss_sp    = altStack;
    alternative.ss_size  = sizeof(altStack);
    alternative.ss_flags = 0;
    ::sigaltstack(&alternative, nullptr);
    struct sigaction action{};
    action.sa_handler = onCrash;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_ONSTACK | SA_RESETHAND;
    ::sigaction(SIGSEGV, &action, nullptr);
    ::sigaction(SIGBUS, &action, nullptr);
    ::sigaction(SIGABRT, &action, nullptr);
#endif
}