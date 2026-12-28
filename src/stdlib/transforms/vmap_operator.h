// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator half of `reinterp<vmap>(f)`: `vmap(f)` as a native operator of the `transforms`
 * module.
 *
 * Same split as `jvp`'s (jvp_operator.h): a resolver for the type of `vmap(f)` and a kernel that
 * builds the batched graph when the call runs. The lifted type is `Vmap<F>`: every ordinary
 * parameter and the result take one dimension of unknown length in front of them (`Lift<T>` is
 * `RowsOf<T>` for a value place), and a function-valued place takes its lifted self, a function
 * on batches (`Lift` is `liftedTypeOf`, vmap.cpp), never one row holding a function. A function a
 * forward transform lifted batches over the lifted signature itself (`vmapMemberSignature`). The
 * signature is what `vmapSignature` (vmap.h) computes.
 */

#pragma once

#include "camel/core/operator.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

/// The operator groups of the batching transform (`transforms:vmap`), beside the module's.
const std::vector<oper_group_ptr_t> &vmapOperatorGroups();
std::unordered_map<std::string, operator_t> vmapOperatorKernels();
/// Publishes the purity and the graph-reading traits of `vmap`.
void registerVmapOperatorMetadata();

} // namespace camel::transforms