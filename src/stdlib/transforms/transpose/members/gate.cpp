// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A gate forwards its first input and waits on the rest: the cotangent goes to the value,
 * never to a statement the gate waits on.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "transpose/walk_member.h"

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

bool MemberWalk::nodeGate(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    // The gate forwards its first input and waits on the rest: the
    // cotangent goes to the value, never to a statement the gate waits on.
    const gc_node_ref_t forwarded = valueBehindGates(*function, ref);
    if (forwarded != rt::kInvalidNodeRef) {
        addCotangent(forwarded, cotangent[ref]);
    }
    return true;
}

} // namespace camel::transforms
