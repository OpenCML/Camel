// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "bytecode.h"
#include "camel/core/oper_id.h"

#include <unordered_map>

namespace camel::fvm {

/// The operators the bytecode runs as one instruction, by OperId, for a compile that inlines
/// them. The names this map is built from are spelled in `inline_operators_registry.cpp`, beside
/// the instruction each one becomes; a reader of the back end asks here and names no operator.
/// Built once, on the first call: the ids are process-local, so nothing that leaves the process
/// may keep a copy of one.
const std::unordered_map<camel::core::OperId, OpCode> &inlineOperatorsByOperId();

} // namespace camel::fvm