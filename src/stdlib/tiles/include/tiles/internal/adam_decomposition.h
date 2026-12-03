// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Graph decomposition of a device-scoped optimizer call.
#pragma once

#include "camel/core/oper_id.h"
#include "camel/runtime/node_kind.h"

namespace camel::core::context {
class Context;
}
namespace camel::runtime {
class GCGraph;
class Program;
} // namespace camel::runtime
namespace camel::tiles {
class GpuScopes;

// A node fact for this pass, with no Camel tag declaration. A direct #op declaration
// of the internal implementation cannot authorize the device candidate.
inline constexpr char kAdamRatesGuardAttr[] = ":tiles.internal.adam-rates-guard";

enum class AdamOperator { Other, Initialize, Update, HostMetadata };
AdamOperator classifyAdamOperator(core::OperId oper);
bool canDecomposeAdam(
    const runtime::GCGraph &graph, runtime::gc_node_ref_t node, const GpuScopes &scopes,
    AdamOperator operation);
const runtime::Program *
decomposeAdam(core::context::Context &context, const runtime::Program *program);
} // namespace camel::tiles
