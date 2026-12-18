// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// Registers the tangent spaces of the builtin scalar and array types in the process's derivative
/// registry. The transform library reads them without loading the C++ autodiff engine, which is
/// why they are registered with the kernel rather than with that engine.
void registerBuiltinTangentSpaces();