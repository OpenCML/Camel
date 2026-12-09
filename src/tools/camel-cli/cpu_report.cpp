// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cpu_report.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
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

// Runs from `exit`, the one place every orderly end of the process passes through, so the report is
// written once and not at each `return` of `main`. The figure is the process's own CPU time plus
// the CPU time of every child it waited for, which the kernel folds in recursively: the same tree
// figure `test/tools/child-cpu/main.cpp` takes, and the one the timeout margin is judged on.
void writeCpuReport() {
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