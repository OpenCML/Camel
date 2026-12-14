// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cpu_report.h"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <unistd.h>
#endif

namespace {

// Where the report goes. A descriptor the runner opened (`CAMEL_CPU_REPORT_FD`), or a file it named
// (`CAMEL_CPU_REPORT_FILE`): the second shape exists because a native process on Windows is given
// descriptors 0, 1 and 2 by its CRT and nothing else, so a fourth pipe is a channel only a node
// child can be handed. A file is opened beside its target and renamed onto it, so a reader sees a
// whole line or no file.
int reportFd = -1;
std::string reportFile;

void emit(const char *line, size_t length) {
    if (reportFd >= 0) {
#ifndef _WIN32
        const ssize_t written = ::write(reportFd, line, length);
        (void)written;
#endif
        return;
    }
    if (reportFile.empty())
        return;
    const std::string temporary = reportFile + ".tmp";
    std::FILE *file             = std::fopen(temporary.c_str(), "wb");
    if (file == nullptr)
        return;
    const bool written = std::fwrite(line, 1, length, file) == length;
    const bool closed  = std::fclose(file) == 0;
    if (written && closed) {
        std::rename(temporary.c_str(), reportFile.c_str());
    } else {
        std::remove(temporary.c_str());
    }
}

#ifdef _WIN32

// Runs from `exit`, the one place every orderly end of the process passes through, so the report is
// written once and not at each `return` of `main`.
//
// On Windows this figure is the process's own CPU time and not its tree's: `GetProcessTimes` reads
// one process, and the tree's figure needs a job object created before the tree starts -- which is
// what `test/tools/child-cpu/main.cpp` does around a case. `accounting` says `self` so that a
// reader of the line cannot mistake it for the tree figure the timeout margin is judged on; the
// runner wraps a case on this platform instead of asking it to report itself.
void writeCpuReport() {
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user) == 0)
        return;
    const auto ticks = [](const FILETIME &value) {
        ULARGE_INTEGER parts{};
        parts.LowPart  = value.dwLowDateTime;
        parts.HighPart = value.dwHighDateTime;
        return static_cast<double>(parts.QuadPart);
    };
    const double ms = (ticks(kernel) + ticks(user)) / 10000.0;
    char line[200];
    const int length = std::snprintf(
        line,
        sizeof line,
        "{\"cpu_ms\":%.3f,\"exit_code\":null,\"signal\":null,\"error\":null,\"reading\":null,"
        "\"accounting\":\"self\"}\n",
        ms);
    if (length > 0)
        emit(line, static_cast<size_t>(length));
}

#else

double milliseconds(const timeval &t) {
    return static_cast<double>(t.tv_sec) * 1000.0 + static_cast<double>(t.tv_usec) / 1000.0;
}

// Set by whichever writer got there first: one run leaves one line, whether it ended through `exit`
// or was ended by SIGTERM.
volatile sig_atomic_t reportWritten = 0;

// The handler below runs where no library call is safe to make, so its line is built from integers
// by hand: `snprintf` may read the locale and allocate, and the figure is three decimals of a
// millisecond, which is the microsecond count over a thousand and its remainder.
char *appendText(char *at, const char *text) {
    while (*text != '\0')
        *at++ = *text++;
    return at;
}

char *appendUnsigned(char *at, unsigned long long value) {
    char digits[24];
    int count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    while (count > 0)
        *at++ = digits[--count];
    return at;
}

char *appendThousandths(char *at, unsigned value) {
    *at++ = static_cast<char>('0' + (value / 100) % 10);
    *at++ = static_cast<char>('0' + (value / 10) % 10);
    *at++ = static_cast<char>('0' + value % 10);
    return at;
}

// Runs from `exit`, the one place every orderly end of the process passes through, so the report is
// written once and not at each `return` of `main`. The figure is the process's own CPU time plus
// the CPU time of every child it waited for, which the kernel folds in recursively: the same tree
// figure `test/tools/child-cpu/main.cpp` takes, and the one the timeout margin is judged on.
void writeCpuReport() {
    if (reportWritten != 0)
        return;
    reportWritten = 1;
    rusage self{};
    rusage children{};
    if (getrusage(RUSAGE_SELF, &self) != 0 || getrusage(RUSAGE_CHILDREN, &children) != 0) {
        return;
    }
    const double ms = milliseconds(self.ru_utime) + milliseconds(self.ru_stime) +
                      milliseconds(children.ru_utime) + milliseconds(children.ru_stime);
    char line[200];
    const int length = std::snprintf(
        line,
        sizeof line,
        "{\"cpu_ms\":%.3f,\"exit_code\":null,\"signal\":null,\"error\":null,\"reading\":null,"
        "\"accounting\":\"tree\"}\n",
        ms);
    if (length > 0)
        emit(line, static_cast<size_t>(length));
}

// The bound in test/tools/run-tests.mjs ends a case that overran with SIGTERM before it kills the
// tree, because a case that reports its own CPU time is the one the timeout verdict is judged on --
// and `exit` does not run when a signal ends the process, so that figure would be missing from
// exactly the runs the reading exists for. Only what a handler may call is called here (`write`,
// `getrusage`, `sigaction`, `raise`); the disposition goes back to the default before the `raise`,
// so the process ends the way the signal would have ended it.
void writeCpuReportOnSignal(int) {
    if (reportWritten == 0) {
        reportWritten = 1;
        rusage self{};
        rusage children{};
        if (getrusage(RUSAGE_SELF, &self) == 0 && getrusage(RUSAGE_CHILDREN, &children) == 0) {
            const long long micros = (static_cast<long long>(self.ru_utime.tv_sec) +
                                      static_cast<long long>(self.ru_stime.tv_sec) +
                                      static_cast<long long>(children.ru_utime.tv_sec) +
                                      static_cast<long long>(children.ru_stime.tv_sec)) *
                                         1000000LL +
                                     static_cast<long long>(self.ru_utime.tv_usec) +
                                     static_cast<long long>(self.ru_stime.tv_usec) +
                                     static_cast<long long>(children.ru_utime.tv_usec) +
                                     static_cast<long long>(children.ru_stime.tv_usec);
            char line[256];
            char *at = line;
            at       = appendText(at, "{\"cpu_ms\":");
            at       = appendUnsigned(at, static_cast<unsigned long long>(micros / 1000));
            *at++    = '.';
            at       = appendThousandths(at, static_cast<unsigned>(micros % 1000));
            at       = appendText(
                at,
                ",\"exit_code\":null,\"signal\":\"SIGTERM\",\"error\":null,\"reading\":null,"
                "\"accounting\":\"tree\"}\n");
            emit(line, static_cast<size_t>(at - line));
        }
    }
    struct sigaction plain{};
    plain.sa_handler = SIG_DFL;
    sigemptyset(&plain.sa_mask);
    ::sigaction(SIGTERM, &plain, nullptr);
    ::raise(SIGTERM);
}

#endif

} // namespace

void installCpuReport() {
    const char *file   = std::getenv("CAMEL_CPU_REPORT_FILE");
    const char *fdText = std::getenv("CAMEL_CPU_REPORT_FD");
#ifndef _WIN32
    if (fdText != nullptr && *fdText != '\0') {
        char *end     = nullptr;
        const long fd = std::strtol(fdText, &end, 10);
        unsetenv("CAMEL_CPU_REPORT_FD");
        if (*end == '\0' && fd >= 3 && fd <= 1023) {
            reportFd = static_cast<int>(fd);
            std::atexit(writeCpuReport);
            // The bound ends a case that overran with SIGTERM before its tree is killed (the runner
            // asks only the process that reports its own CPU time to end that way), and `exit`
            // never runs on a signal: without this handler the figure would be missing from exactly
            // the runs the timeout verdict is judged on. A handler that cannot be installed leaves
            // the atexit report as it was, and the reading says it reported nothing.
            struct sigaction ended{};
            ended.sa_handler = writeCpuReportOnSignal;
            sigemptyset(&ended.sa_mask);
            ::sigaction(SIGTERM, &ended, nullptr);
            return;
        }
    }
#else
    (void)fdText;
#endif
    if (file != nullptr && *file != '\0') {
        reportFile = file;
#ifdef _WIN32
        _putenv_s("CAMEL_CPU_REPORT_FILE", "");
#else
        unsetenv("CAMEL_CPU_REPORT_FILE");
#endif
        std::atexit(writeCpuReport);
    }
}