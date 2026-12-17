// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A `Data` node is a constant the walk reads and never places a cotangent on: the arm is
 * empty on purpose. The one statement of that kind is `isConstantNode`, which both the member
 * walk and a seeded arm walk ask before they pass the node over.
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

bool MemberWalk::nodeData(gc_node_ref_t ref, const camel::runtime::GCNode *) {
    return isConstantNode(walkCtx, ref);
}

} // namespace camel::transforms
