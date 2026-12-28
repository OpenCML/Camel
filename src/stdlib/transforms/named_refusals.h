// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The shapes every transform refuses by name before its walk reaches an operator it has no rule
 * for: an `each arrived`, a `->first` read and a stream (design principles 12.1; 0.3.0 skeleton
 * section 7). One scan, one sentence per shape, shared by `jvp` and `vmap` -- `vjp` asks `jvp`, so
 * it is named by the same words -- so the three transforms cannot drift apart on what they call
 * these constructs or on the place they point at.
 *
 * A refusal is a record (`WalkStop`), raised by the operator the same way every other refusal is:
 * the caller only hands it back. The scan reads only the graph the transform was handed; it does
 * not descend into callees, because the lift names a construct where it reaches it and a callee
 * that is never lifted (a constant call) is not a construct the transform meets.
 */

#pragma once

#include "walk_stop.h"

#include <optional>

namespace camel::runtime {
class Program;
class GCGraph;
} // namespace camel::runtime

namespace camel::facts {
class Store;
}

namespace camel::transforms {

/// The stream question a transform asks. A derivative keeps a loop whose delivered sequence is
/// read only by terminal readers (`firstStreamConstructForDerivative`): its rounds reach the cut as
/// a final state. `vmap` batches no loop at all and reads every stream construct as a stream
/// (`firstStreamConstruct`), so it names the stream before its loop refusal would name the loop.
enum class StreamQuestion { Derivative, Any };

/// The first construct of `function` the transform refuses by name, or nothing when the graph has
/// none of them. `store` is the context's fact store; `program` names the callee of a `Func` node
/// so a call to a `->first` reader (a named function or a library reader such as `prelude::first`)
/// is recognised by the callee's `core.sequenceUse` fact, never by its name.
std::optional<WalkStop> firstNamedRefusal(
    const camel::runtime::GCGraph &function, const camel::runtime::Program *program,
    camel::facts::Store *store, StreamQuestion streamQuestion);

} // namespace camel::transforms