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
    Function *function, runtime::fact::FactStore &facts,
    std::span<core::type::Type *const> parameterTypes = {});
void bindRegionArguments(
    Program &program, const std::vector<Argument> &arguments, runtime::fact::FactStore &facts);
Program prepareProgram(
    Function *function, const std::vector<Argument> &arguments, runtime::fact::FactStore &facts,
    bool staticRegion = false);
// Per-thread diagnostic for contract tests; never emits runtime output.
size_t compilationExtractions();
bool hasCompiledScope(Function *function, runtime::fact::FactStore &facts);
bool canCompileRegionTemplate(Function *function, runtime::fact::FactStore &facts);
void markShapeParameters(
    Function *function, runtime::fact::FactStore &facts, std::vector<size_t> positions);
std::vector<size_t> shapeParameters(Function *function, runtime::fact::FactStore &facts);
void markResidentView(Function *function, runtime::fact::FactStore &facts);
bool isResidentView(Function *function, runtime::fact::FactStore &facts);
void markQueuedRegion(Function *function, runtime::fact::FactStore &facts);
bool isQueuedRegion(Function *function, runtime::fact::FactStore &facts);
} // namespace camel::tiles
