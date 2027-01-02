// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A loop whose rounds can run as a repetition, written as one.
 *
 * `vmap` lifts a repetition of the body's rows: an EACH whose rounds are the rows of the batch.
 * What a loop has to be for its rounds to be such a repetition -- they commute, they do not
 * write, the space and (when it keeps a value) the condition are one for the whole batch, the
 * round answers its value through no branch or repetition of its own -- is judged here, once,
 * and the loop is rewritten into the EACH the lift then reads. The judgment and the rewrite live
 * in one place so that the refusal names the loop and the condition that failed, and so that a
 * function's callees (a `flatten` inside a lifted body) are read the same way as the body itself.
 *
 * The rewrite is one shape: the function's new version, with every loop the judgment takes
 * standing as an EACH where it stood. The round's value is the body's value, the space is the
 * loop's space, the state the loop carried, the append that grew it, the branch that kept a round
 * and the read of the collected array are replaced and given up; the nodes of the round's value
 * are the EACH's body, the condition (when it keeps) is its own region over the same element, and
 * the round counter is a port the EACH owns. Nothing is lifted here: the EACH this writes is an
 * ordinary repetition (`docs/design/transforms/library.cn.md` §4), and the lift of its body is the
 * walk's.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_hold.h"

#include <string>

namespace camel::transforms {

/// One function with its liftable loops written as EACHes, and the program that holds its graph.
/// `graph` is the function's new version (the function itself is never changed). A loop the
/// judgment refuses or the edit cannot write abandons the whole attempt: nothing is committed,
/// `graph` stays null and `program` stays empty, and `refusedLoop` names -- in the function the
/// attempt opened from -- the first loop not taken, with `construct` and `why` its two halves.
/// No loop refused: `refusedLoop` is `kInvalidNodeRef` and the new version stands.
struct LoopToEach {
    camel::runtime::ProgramHold program;
    camel::runtime::GCGraph *graph            = nullptr;
    camel::runtime::gc_node_ref_t refusedLoop = camel::runtime::kInvalidNodeRef;
    std::string construct;
    std::string why;
};

/// The new version of `function` with each LOOP the judgment takes written as an EACH.
/// `function` is read, never changed, and `program` is the program it names its callees in. A
/// refused loop returns no new version: the caller answers the refusal by the loop's name.
LoopToEach loopToEachOf(
    const camel::core::context::context_ptr_t &context, const camel::runtime::Program *program,
    const camel::runtime::GCGraph &function);

} // namespace camel::transforms
