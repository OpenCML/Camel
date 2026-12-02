// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The SSA lowering of a `var` and of the loops it is carried through.
 *
 * The legacy lowering gives a declaration a cell (`:var/new`), reads the cell, and folds the reads
 * back into their writes after the graph is built. This lowering emits the version a read takes and
 * makes no cell at all: no `:var/new`, no `newVariable`, no `collapseNonEscapingVariableReads`.
 *
 * The cut takes the classes of program one at a time, in this order: flat (sequence, a `var` read
 * and written, arithmetic and calls), then a branch arm, then a loop-carried `var`, then a captured
 * `var`. A class with no answer yet must be **refused by name** -- a shape that quietly fell back
 * to the cell lowering would be a default that looks right and measures the wrong path.
 *
 * One shape has a name of its own and no step of the cut: a `var` written through a path
 * (`v[i] = e`, `v.f = e`). The cut does not take it at all -- the write needs somewhere to land and
 * a value is not such a place -- so its name is not a place in the order above, and it is refused
 * like every class that has no answer.
 *
 * A second name is the order's last step rather than a class inside it: an exported value, which is
 * a `var` at the top level of a module -- the resource the module's own functions and the modules
 * that import it read and write. Making a value stand for one goes with registering that value on
 * this path, so the step comes after the four above and it is refused by name until it is taken.
 */
#pragma once

#include <string>

namespace camel::compile::gir {

/// The classes of shape the SSA lowering answers for, in the order the cut takes them, the last
/// step
/// (`ExportedValue`, which follows the four), and the one shape the cut does not take at all
/// (`PathWrite`, which stands outside that order).
enum class LoweringClass {
    Flat,
    Arm,
    LoopCarried,
    Captured,
    ExportedValue,
    PathWrite,
    VarArgument,
    /// An arm of a value-position branch whose arm hands the merge a value of another type: the
    /// merge has one slot and every arm hands it the same shape, so an arm whose value does not fit
    /// that shape has no answer here. The graph built for it breaks its edge invariants, which is a
    /// defect of the compiler and not a report a reader can act on, so the shape is refused by name
    /// before the graph is written.
    ArmValueType,
    /// An arm that reads a value built in the other arm: both arms write one `var`, and the second
    /// arm's write takes the value the first arm left instead of the one the name entered the
    /// branch with. The node runs only when the first arm is taken while the second reads it
    /// whenever it runs, which the branch-arm invariant refuses (branch_arms.cpp). A graph that
    /// holds one is a defect of the compiler and not a report a reader can act on, so the shape is
    /// refused by name before the graph is written.
    ArmCrossingValue
};

/// The class's name as the refusal prints it.
const char *loweringClassName(LoweringClass kind);

/// The message a refusal carries: the class of shape the lowering has no answer for, and the
/// construct as the program wrote it.
///
/// The caller publishes it as a diagnostic, because the caller is what knows the source position of
/// the construct: the report points at that place and names the shape there. A shape this lowering
/// does not handle is **not** an internal error -- the program wrote it, and the default lowering
/// builds it -- so the message names the lowering that has no answer yet, never the compiler's own
/// state and never a claim about what a program can write.
std::string loweringRefusalMessage(LoweringClass kind, const std::string &where);

} // namespace camel::compile::gir