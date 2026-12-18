// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Internal static-region artifact and fresh-input binding boundary.

#pragma once
#include "tiles/program.h"

#include <vector>

namespace camel::runtime {
class GCGraph;
}

namespace camel::tiles {
Program compileRegionTemplate(
    Function *function, camel::facts::Store &facts,
    std::span<core::type::Type *const> parameterTypes = {});
void bindRegionArguments(
    Program &program, const std::vector<Argument> &arguments, camel::facts::Store &facts);
Program prepareProgram(
    Function *function, const std::vector<Argument> &arguments, camel::facts::Store &facts,
    bool staticRegion = false);
// Per-thread diagnostic for contract tests; never emits runtime output.
size_t compilationExtractions();
bool hasCompiledScope(Function *function, camel::facts::Store &facts);
bool canCompileRegionTemplate(Function *function, camel::facts::Store &facts);
void markShapeParameters(
    Function *function, camel::facts::Store &facts, std::vector<size_t> positions);
std::vector<size_t> shapeParameters(Function *function, camel::facts::Store &facts);
void markQueuedRegion(Function *function, camel::facts::Store &facts);
bool isQueuedRegion(Function *function, camel::facts::Store &facts);
} // namespace camel::tiles
