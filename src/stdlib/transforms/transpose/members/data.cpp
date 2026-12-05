// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A `Data` node is a constant the walk reads and never places a cotangent on: the arm is
 * empty on purpose. It is a file rather than an omission so that the seven kinds below it
 * read as families and this one reads as the family with nothing to do.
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

bool MemberWalk::nodeData(const camel::runtime::GCNode *node) { return true; }

} // namespace camel::transforms
