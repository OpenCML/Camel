// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#ifndef CAMEL_CLI_CPU_REPORT_H
#define CAMEL_CLI_CPU_REPORT_H

/**
 * When the environment names a descriptor in `CAMEL_CPU_REPORT_FD`, arrange for the process to
 * write one line of JSON to it as it exits: the CPU time (user + system, in milliseconds) of the
 * process, its threads and every child it waited for. The test runner opens that descriptor to read
 * what a case cost without wrapping the program in a second process. The variable is removed from
 * the environment first, so a program started by this one does not report into the same descriptor.
 * A process that ends on a signal or through `_exit` writes nothing, and the reader treats that as
 * no reading. Nothing happens when the variable is unset or malformed, and on Windows.
 */
void installCpuReport();

#endif
