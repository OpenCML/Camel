// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <string_view>

/*
 * The console as one resource: the one place a program's text reaches standard output and
 * standard error.
 *
 * Calls with no order between them run at the same time under a parallel scheduler, and one
 * `print` or `println` must come out whole, never with another call's text in the middle. Every
 * write here holds one process-wide lock for the whole call, so a text of any length reaches its
 * channel in one piece. The lock lives in libcamel, not in the module that writes: a module is a
 * separate shared object, and a lock declared in two of them would be two locks (see once.h).
 *
 * The two channels share the lock, so a write to standard error comes after what was written to
 * standard output is out, and the two channels reach the same person in the order the program
 * wrote them.
 */

namespace camel::utils {

/// Writes `text` to standard output in one piece; flushes after it when `flush` is set.
void writeStdout(std::string_view text, bool flush);

/// Flushes standard output, so what was written is out before a read or another channel's write.
void flushStdout();

/// Writes `text` to standard error in one piece, after standard output was flushed.
void writeStderr(std::string_view text);

} // namespace camel::utils
