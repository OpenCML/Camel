// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A cast or a copy passes its first input through: the cotangent of the output is the
 * cotangent of that input, and there is nothing else to place. The two labels are one
 * answer and the switch gave them one arm, so they keep one entry.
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

bool MemberWalk::nodeCastCopy(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    const auto norm = function->normInputsOf(ref);
    if (!norm.empty()) {
        addCotangent(norm.front(), cotangent[ref]);
    }
    return true;
}

} // namespace camel::transforms
