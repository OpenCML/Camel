// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#ifndef CAMEL_CLI_CPU_REPORT_H
#define CAMEL_CLI_CPU_REPORT_H

/**
 * When the environment names a descriptor in `CAMEL_CPU_REPORT_FD`, or a path in
 * `CAMEL_CPU_REPORT_FILE`, arrange for the process to write one line of JSON there as it exits: the
 * CPU time (user + system, in milliseconds) of the process, its threads and every child it waited
 * for. The test runner opens that descriptor, or names that file, to read what a case cost without
 * wrapping the program in a second process. A file is written beside its target and renamed onto
 * it, so a reader sees a whole line or no file. The variable is removed from the environment first,
 * so a program started by this one does not report into the same place. A process that ends on a
 * signal or through `_exit` writes nothing, and the reader treats that as no reading -- except that
 * on the descriptor shape a process the runner ends with SIGTERM writes one line from the handler
 * installed for it, with `signal` naming `SIGTERM`, and then ends the way the signal would have:
 * that is the reading a case killed at its bound is judged on, and one run still leaves one line.
 * Nothing happens when neither variable is set or well formed.
 *
 * Two platforms, two figures, and `accounting` in the line names which: on Linux and macOS the
 * figure is the process's tree (`tree`); on Windows it is the process's own CPU time (`self`),
 * because `GetProcessTimes` reads one process and a tree's figure needs a job object created before
 * the tree starts (test/tools/child-cpu/main.cpp). A margin that must cover the tree is therefore
 * not judged on a `self` line.
 */
void installCpuReport();

#endif
