// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The batching transform of a function graph: `reinterp<vmap>(f)`.
 *
 * `reinterp` produces a *new function*, not a rewritten graph (the same rule `jvp`
 * follows): the transform builds a graph of its own and hands it to the call site as
 * a function value. The ruleset is `stdlib/rulesets/vmap.cml`, whose `Lift<T>` is `RowsOf<T>` for a
 * value: one dimension of unknown length in front of it (`f32` holds a batch of `f32` rows). A
 * function value lifts to its lifted self rather than to rows of functions (`liftedTypeOf`,
 * vmap.cpp).
 *
 * Why this reads a rule differently from `jvp`, and why that is not a second mechanism: a rule's
 * right side is two arrows, the outer one taking the primitive's operands and the inner one taking
 * the lifted half. In a `jvp` graph the operands exist (the value chain is copied, and only the
 * tangent is the rule's), so both arrows are called. In a `vmap` graph they do not exist: `Lift<T>`
 * replaced the whole chain with batches, so an unbatched operand is a value the graph has none of,
 * and handing a batch to the outer arrow is a type error. So the transform reads the *name* the
 * rule's right side calls -- `RuleObject::rhsCallee`, filed with the rule by the compiler
 * (`camel/core/rule_index.h`) -- and calls that function with the batches as its arguments. The
 * rule mechanism is unchanged; what differs is which half of a rule a transform can ask for.
 *
 * The key a batching rule is filed under -- the spelling the rule's left side writes, and how many
 * operands that spelling takes -- is read off the operator itself
 * (`camel/core/forward.h#ruleKeyOf`): this transform keeps no table of its own, and the two
 * operators whose key cannot be derived are named, with their reasons, in `ruleKeyExceptions()`.
 * Which *module* those rules are written in is not this transform's to name either: the family the
 * walk holds answers every question (`camel/core/forward.h#RuleFamily`), and a call -- which has a
 * head but no operator URI -- is asked by its head (`RuleFamily::ruleByHead`). Every answer is a
 * rule object, not a name to look up again.
 *
 * What is built today is the elementwise tier, `matmul`, the reductions along an axis, and calls: a
 * body of ports, constants, primitives that have a rule, and calls, which are *asked about* -- by
 * the callee's name and its argument count, the key a call already has -- like any primitive. A
 * call the family holds no rule for is a call of the callee batched itself (design 4.1): one graph
 * per callee, taking the batch of each of its parameters. A primitive with no rule and any other
 * construct (a branch, a loop) is refused *by name* at the node it was written at -- never copied
 * and hoped for (design principles 12.1). The count is part of the answer: `asked=1 found=0
 * missing=1` at a call says the family was asked and had nothing, which is a hole somebody can
 * fill; `asked=0` would say the walk never arrived. A reduction is batched in terms of the axis it
 * was given (`sum_axis` at one axis further in), and the reductions over every axis (`tensor:sum`)
 * have no batching rule: a batch of rows under them is not the rows' sums, and the whole-array form
 * takes no axis to shift. `reshape` is the next tier.
 */

#pragma once

#include "walk_stop.h"

#include "camel/core/context/context.h"
#include "camel/core/forward.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/source/ids.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/graph.h"

#include <iosfwd>
#include <string>
#include <vector>

class Function;

namespace camel::transforms {

/// The graph of `reinterp<vmap>(f)` and the program of the graphs built with it.
///
/// `program` is held through `ProgramHold`: the group that reserved it is gone by the time this
/// value reaches the caller, a program reserved while a program runs is one `reserve` does not
/// root, and a safepoint between the two would free the program `graph` is a graph of.
struct VmapGraph {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph = nullptr;
    /// Where the build stopped, when `graph` is null: the primitive (or construct) the transform
    /// could not lift, as the origin of that node in `function`. `WalkStop` is the walk's record
    /// (`walk_stop.h`) and the one every transform's refusal is read from.
    WalkStop stop;
    /// The reading of the ruleset: how many primitives were asked about, how many of them the
    /// family had a rule for, and which rules those were, in the order the walk asked. A ruleset
    /// that is written is not a ruleset that is used, so the count is part of what the transform
    /// answers -- an elementwise body and a body of zero primitives would otherwise look alike.
    size_t asked = 0;
    size_t found = 0;
    std::vector<std::string> rules;
};

/// The signature `reinterp<vmap>(f)` has for `function`: `(Lift<T>) => Lift<U>` for a function
/// `(T) => U` of one ordinary parameter -- `RowsOf` for a value place, the lifted self for a
/// function place (`Lift` is `liftedTypeOf`, vmap.cpp) -- or nullptr when the function is outside
/// what the transform builds (a `with` parameter, a function of another shape, or a body it cannot
/// lift). A function a forward transform lifted batches over the lifted signature itself: every
/// port the lift gives it takes rows, and its lifted answer's members take rows of their own.
camel::core::type::FunctionType *vmapSignature(camel::core::type::FunctionType *function);

/// Builds the batched graph of `function` and prints what it built.
///
/// `captured` is the closure tuple of the function *value* being transformed: the values the
/// function captured where it was written. They are not the graph's to know -- a graph the front
/// end builds records its captures by port and not by value -- so the caller that holds the value
/// hands them in. Each one enters the batched graph as a constant, in the source graph's capture
/// order, so a body that reads a capture reads that value and not the batch element.
///
/// `family` is the rule set whose laws every primitive of the body is replaced by
/// (`reinterp_operator.h#ruleFamilyOfCall`): the walk asks it and nothing else.
///
/// `signature` is the batch signature the caller decided `function` batches to (`vmapSignature`
/// for its type, the batch of the lifted signature for a function value a forward transform
/// lifted -- a lift of a declaration keeps an open signature, which cannot carry the `Jvp` label,
/// so the type layer cannot name it and the record the lift left on the graph can); null refuses
/// by name.
VmapGraph buildVmapGraph(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    camel::runtime::GCGraph *function, const ::Tuple *captured, std::ostream &os,
    const camel::core::RuleFamily &family, camel::core::type::FunctionType *signature);
/// Builds the batched graph for the function value `function`: its graph is batched and its
/// Program and table are the base the result is made over. The batch signature is chosen here,
/// once: `vmapSignature` on the graph's type, or, for a graph whose signature is a lift of an open
/// declaration (no label can stand on it; the record `liftedSourceOf` reads names it), the batch of
/// that lifted signature (`vmapMemberSignature`).
///
/// `answerSignature` is the type the call was answered with, when the caller wrote the operator
/// node itself: the lift's shared walk writes `transforms:vmap` on a function value the body
/// computes, answered with the lifted signature of its type (`vmapMemberSignature`, every port a
/// row), and a `with` parameter is no reason for that signature to be refused -- the lifted callee
/// takes each port as a row and the call hands a batch per row, the same way a callee lifted by
/// its code is called. It is used only where the graph's own type names no batch signature, and
/// only when it is that lifted signature of the graph's type; a source-written `vmap(f)` resolves
/// through `vmapSignature` and never reaches it.
VmapGraph buildVmapGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    const ::Tuple *captured, std::ostream &os, const camel::core::RuleFamily &family,
    camel::core::type::FunctionType *answerSignature = nullptr);

} // namespace camel::transforms