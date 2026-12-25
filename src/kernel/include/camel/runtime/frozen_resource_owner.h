// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// The boundary between a frozen program and the graph-keyed resource owner. The owner answers
/// which graph a call or a function value names and how a graph version moves; the resource
/// queries take that owner and never the program itself.

#include "camel/runtime/resources.h"

namespace camel::runtime {

class Program;

/// The owner of a frozen program's graphs: calls resolve through the program's environment
/// tables, a function constant names the graph it holds, and footprints are cached by the
/// program's closure revision.
ResourceOwner frozenResourceOwner(const Program &program);

} // namespace camel::runtime
