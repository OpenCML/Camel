// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// The program name without the program: the declarations that name a Program without reading it.
///
/// A file that only hands a program on (a pointer, a reference, a result type) or names it in a
/// signature takes this header; one that reads a program's tables (graphs, root, contains,
/// dependencies, ...) takes `camel/runtime/program.h`.

#pragma once

namespace camel::runtime {

class Program;

} // namespace camel::runtime
