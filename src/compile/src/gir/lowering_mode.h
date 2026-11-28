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
 * The mode is a compilation option (`camel --lowering ssa|legacy`), not an environment variable: a
 * variable is inherited by a child process and by the plan runner, so one side of a comparison
 * could carry it while the other did not, invisibly (design principles 9.3). The default is
 * `Legacy`, and the option exists only while the two lowerings are being compared.
 */
#pragma once

namespace camel::compile::gir {

enum class LoweringMode { Legacy, Ssa };

/// The lowering this compilation uses. `Legacy` until the option says otherwise.
LoweringMode loweringMode();

/// Set the lowering for this process. The command line is the only caller.
void setLoweringMode(LoweringMode mode);

} // namespace camel::compile::gir