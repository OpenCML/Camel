// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A parameter's cotangent, as a tuple member: the answer is assembled one member per
 * parameter the transposition answers for, and a parameter the body read member by member
 * is joined here out of the member cotangents the `Access` arm filed.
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

bool MemberWalk::nodePort(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    // The answer is assembled below, one member per parameter the transposition answers
    // for. A parameter's cotangent is a member of that tuple and never the exit itself
    // -- so even a function of one parameter answers a one-long tuple, which is the
    // shape the law states for every arity.
    //
    // A parameter the body reads **one member at a time** (`q.0` by place, `qq.a` by
    // name) never gets a cotangent of its own anywhere else: the `Accs` case below
    // files each member's cotangent in the `memberCotangents` table and marks this port
    // answered, and nothing joined those places back into the value the answer needs.
    // So this case is that join (`joinMemberRead`, above the walk), asked here for a
    // parameter and there for a call's answer.
    const auto slots = memberCotangents.find(ref);
    if (slots == memberCotangents.end()) {
        return true;
    }
    if (!joinMemberRead(ref, slots->second)) {
        return false;
    }
    return true;
}

} // namespace camel::transforms
