/**
 * Which lowering the graph builder uses for a `var` and for the loop it is carried through.
 *
 * `Legacy` is the lowering the builder has always done: a `var` declaration owns a cell, a read of
 * the name reads that cell, and the reads are folded back into their writes after the graph is
 * built.
 *
 * `Ssa` emits the version a read takes directly: no cell is made, no `newVariable` is called, and
 * nothing is folded afterwards.
 *
 * The default is `Legacy`. The two lowerings are compared program by program before the old one is
 * removed, so nothing changes until the switch is set.
 */
#pragma once

namespace camel::compile::gir {

enum class LoweringMode { Legacy, Ssa };

/// The lowering this compilation uses. `CAMEL_GIR_LOWERING=ssa` selects `Ssa`; an unset variable
/// and every other value select `Legacy`.
LoweringMode loweringMode();

} // namespace camel::compile::gir