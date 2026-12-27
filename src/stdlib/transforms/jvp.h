// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The forward-mode (jvp) transform of a function graph: `reinterp<jvp>(f)`.
 *
 * `reinterp` produces a *new function*, not a rewritten graph. A published program's graph is never
 * replaced (replacing it ends in SIGSEGV at the entry it makes), so the transform builds a graph of
 * its own, node by node, and hands it to the call site as a function value. That is the same shape
 * as `camel::autodiff::buildGradientGraph` for the reverse direction, and it is why this lives
 * beside a value-level transform rather than in the pass pipeline: a `RuntimeGraphRewritePass` must
 * answer with a program whose root is the graph it was given (src/kernel/execute/camel_pass.cpp),
 * which a new function cannot be.
 *
 * The signature is `reinterp<jvp>(f) : (..Lift<ParamsOf<F>>) => Lift<ResultOf<F>>`: every parameter
 * becomes a pair of the value and its tangent, and so does the result. The tangent of an input is
 * *passed in* by the caller -- `jvp(f)(2.0, 1.0)` asks for the derivative in the direction 1 -- not
 * found inside the function. In the new graph each primitive's tangent comes from *its rule*: the
 * transform asks the ruleset (`stdlib/rulesets/jvp.cml`) for the rule filed under that operator and
 * operand count, instantiates it at the primitive's types, and *applies* it at the match site. A
 * rule is a rewrite, and the right side of `x * w => (dx, dw) => mul_tangent(x, w, dx, dw)` is a
 * function of the tangents: the transform expands that one lambda layer while it builds, copying
 * the body into the new graph with the values the left side bound as its captures and the tangents
 * as its parameters. What stands where the operator stood is therefore a direct call to the named
 * rule function -- `mul_tangent(x, w, dx, dw)` -- and not a closure-valued node that a second call
 * reads (the two-call chain is what performing the rewrite as a *runtime* call produces, and it
 * belongs in a graph built at run time, not in this one). A constant's tangent is zero and a port's
 * is the tangent the caller passed; the result's tangent is what the chain of rules computed. There
 * is no table of laws here: a primitive with no rule in the ruleset is refused by name --
 * `skip=rule uri=...` and why -- rather than answered with 0 or 1, and the reading says where the
 * rules came from (`source=ruleset`).
 */

#pragma once

#include "walk_stop.h"

#include "camel/core/context/context.h"
#include "camel/core/forward.h"
#include "camel/core/source/ids.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/graph.h"

#include <cstdint>
#include <string>
#include <string_view>

class Function;

namespace camel::transforms {

/// The graph of `reinterp<jvp>(f)` and the program of the graphs built with it.
///
/// `program` is held through `ProgramHold`, not named by a bare pointer: the build reserves a
/// program of its own (`GraphDraftGroup`), and the group that rooted it is gone by the time this
/// value reaches the caller, which reads `graph` to make a function value out of it. A program
/// reserved while a program runs is one `GCGraphManager::reserve` does not root (program.cpp), so
/// between the group's end and that function value this member is the only root the program has --
/// and a safepoint that fell there would free it, leaving `graph` an address in a freed program.
/// Move-only, like the root it carries.
struct JvpGraph {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph = nullptr;
    /// Where the build stopped, when `graph` is null: the primitive the ruleset has no rule for, as
    /// the origin of that node in `function` (its source position), what the primitive is and why
    /// it was refused. A refusal that only prints is a reading, not a diagnosis: the kernel raises
    /// a fault *at this node* so the error names the operator in `f`, not the call that asked for
    /// `jvp`. A construct this transform has no reading for is refused the same way a primitive
    /// with no rule is -- at the construct, by name, stopping the build -- never copied and hoped
    /// for.
    ///
    /// The record is the walk's own (`WalkStop`, `walk_stop.h`): one type for every transform's
    /// stop, so a reader of a refusal reads the same fields whatever built the graph.
    WalkStop stop;
};

/// The signature `reinterp<jvp>(f)` has for `function`, or nullptr when the function has no forward
/// transform (its result is not a float, or it takes no `float` parameter).
camel::core::type::FunctionType *jvpSignature(camel::core::type::FunctionType *function);

/// The signature of the helper variant a lifted body calls for a value-only projection `function`:
/// `function`'s ordinary parameters (the values), then the tangent arguments `tangentArgs`'s tuple
/// members (the linear arguments), and the helper's result out. The type function
/// `JvpTangent<F, T, m>` expands to it and helper variants keep that application identity, so a
/// call reader takes the value count from the label's own expansion and the tangent count from
/// `T`. `movingCount` is the number of `F`'s `with` parameters that move (none for a helper
/// variant's value projection); the value segment is then the one the lift with that many moved
/// captures has.
camel::core::type::FunctionType *jvpTangentSignature(
    camel::core::type::FunctionType *function, camel::core::type::Type *tangentArgs,
    uint32_t movingCount = 0);

/// Builds the graph of `reinterp<jvp>(f)` for the graph `function` of `program`. The graph
/// `function` is read, never changed; the new graph is a member of a program of its own, the way
/// `buildGradientGraph` builds the reverse direction. `os` receives what was built: a graph the
/// caller cannot name yet is a graph nobody can check, so the reading is part of the interface.
/// `family` is the rule set whose laws every operator of the body is replaced by
/// (`reinterp_operator.h#ruleFamilyOfCall`): the lift asks it and nothing else.
/// With `movingCaptures` the captures of `function` carry directions too: the lifted graph lists a
/// capture port for the direction of each captured value that has a tangent space, after the
/// captures, so its closure is built over `(captures..., directions...)` (nested-transforms 2.4).
/// `movingWith` names the **declared** `with` parameters that move, one bit each in declaration
/// order (`liftSignature`): what `jvp(v)` of a function value reads from the answer type
/// (`Jvp<F, m>`). A lifted closure whose `with` parameter moves is called with that parameter's
/// value and direction as ordinary arguments.
JvpGraph buildJvpGraph(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    camel::runtime::GCGraph *function, std::ostream &os, const camel::core::RuleFamily &family,
    bool movingCaptures = false, uint32_t movingWith = 0);
/// Builds the graph of `reinterp<jvp>(f)` for the function value `function`: its graph is lifted
/// and its Program and table are the base the result is made over.
JvpGraph buildJvpGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family, bool movingCaptures = false,
    uint32_t movingWith = 0);
/// Builds the graph `jvp(f)` answers at the boundary a source program writes. A function of no
/// function parameter answers its lifted graph as it stands; a function with a function parameter
/// answers a boundary layer that lifts each function argument once and calls the lifted graph
/// (nested-transforms 2.5). The layer and the lifted graph are members of one group.
JvpGraph buildJvpBoundaryGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os, const camel::core::RuleFamily &family);

} // namespace camel::transforms
