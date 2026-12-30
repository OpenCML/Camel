// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Running a graph on the reference executor, for a caller that holds no function value.
 *
 * A pass written in Camel is one such caller: the pipeline compiles the pass's module and keeps
 * its tool program, and running that program's graphs is the interpreter's work, not the
 * pipeline's. So this is an interface, not a dependency: the reference executor implements it
 * (`src/stdlib/std/nvm/nodevm.cpp`) and installs it while the program loads, and
 * `src/kernel/execute/camel_pass.cpp` never names the executor it runs a pass on
.
 */

#pragma once

// Moved here so a layer above the pipeline (the standard library's Camel-pass applier, the
// driver that dispatches a pipeline word) can include it: the declaration is the interface, and
// src/kernel/execute/ keeps an include shim under the old name so nothing else moves.

#include "camel/core/context/context_fwd.h"
#include "camel/core/slot.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include <span>

namespace camel::execute::detail {

/// Runs `graph` of `program` with `arguments` for its ordinary parameters and `withArguments` for
/// its `with` parameters, and returns its value. The caller owns what it passes: `program` must
/// stay alive and rooted for the call, and so must the arguments. A body that captured values
/// reads them from the closure nodes of its graph, which only a caller holding the function value
/// can fill; a caller that passes no closure leaves them empty.
using GraphCaller = slot_t (*)(
    const camel::core::context::context_ptr_t &ctx, const camel::runtime::Program *program,
    camel::runtime::GCGraph *graph, std::span<const slot_t> arguments,
    std::span<const slot_t> withArguments, std::span<const slot_t> closure);

/// Installs the caller. Called once, by the reference executor, while the program loads.
void setGraphCaller(GraphCaller caller);

/// The installed caller, or null before the reference executor has loaded.
GraphCaller graphCaller();

} // namespace camel::execute::detail

/// A graph caller, registered by its unit's install entry and not while the library loads.
///
/// `setGraphCaller` above is the interface; this macro is the fact that says who answers it. It is
/// written in the translation unit that implements the caller, so the table that walks it names a
/// file the linker has a reason to take: the table calls the function this macro defines, so a
/// static link keeps the translation unit, and a caller whose file the link drops cannot be named
/// by the table at all.
///
/// `scripts/gen-registrations.mjs` reads every use of it and writes the unit's
/// `registrations.gen.cpp` (design 3.6: one macro per registration kind, one table per block or
/// module, walked by that unit's own entry). The slot is one, so a unit writes this macro once: a
/// second use in the same unit is a check failure rather than a caller that silently loses.
///
///     CAMEL_GRAPH_CALLER(callOnReferenceExecutor)
///
/// The macro defines `camel::graph_callers::camelGraphCaller_<name>()`, which returns the function
/// the name stands for; it defines nothing that runs while the library loads.
#define CAMEL_GRAPH_CALLER(fn)                                                                     \
    namespace camel::graph_callers {                                                               \
    ::camel::execute::detail::GraphCaller camelGraphCaller_##fn() { return &fn; }                  \
    }