// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#ifndef CAMEL_CLI_CRASH_REPORT_H
#define CAMEL_CLI_CRASH_REPORT_H

/**
 * On Linux, installs handlers for SIGSEGV, SIGBUS and SIGABRT that write the crashing thread's
 * stack to standard error and then let the default action end the process with the same signal. A
 * signal already handled by another runtime is left to that runtime. A no-op on other platforms.
 */
void installCrashReport();

#endif