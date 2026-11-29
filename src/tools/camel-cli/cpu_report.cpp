// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "cpu_report.h"

#include <cstdio>
#include <cstdlib>

#ifndef _WIN32
#include <sys/resource.h>
#include <sys/time.h>
#include <unistd.h>

namespace {

int reportFd = -1;

double milliseconds(const timeval &t) {
    return static_cast<double>(t.tv_sec) * 1000.0 + static_cast<double>(t.tv_usec) / 1000.0;
}

// Runs from `exit`, the one place every orderly end of the process passes through, so the report is
// written once and not at each `return` of `main`.
void writeCpuReport() {
    rusage self{};
    rusage children{};
    if (getrusage(RUSAGE_SELF, &self) != 0 || getrusage(RUSAGE_CHILDREN, &children) != 0) {
        return;
    }
    const double ms = milliseconds(self.ru_utime) + milliseconds(self.ru_stime) +
                      milliseconds(children.ru_utime) + milliseconds(children.ru_stime);
    char line[160];
    const int length = std::snprintf(
        line,
        sizeof line,
        "{\"cpu_ms\":%.3f,\"exit_code\":null,\"signal\":null,\"error\":null,\"reading\":null}\n",
        ms);
    if (length > 0) {
        const ssize_t written = ::write(reportFd, line, static_cast<size_t>(length));
        (void)written;
    }
}

} // namespace
#endif

void installCpuReport() {
#ifndef _WIN32
    const char *value = std::getenv("CAMEL_CPU_REPORT_FD");
    if (value == nullptr || *value == '\0') {
        return;
    }
    char *end     = nullptr;
    const long fd = std::strtol(value, &end, 10);
    unsetenv("CAMEL_CPU_REPORT_FD");
    if (*end != '\0' || fd < 3 || fd > 1023) {
        return;
    }
    reportFd = static_cast<int>(fd);
    std::atexit(writeCpuReport);
#endif
}
