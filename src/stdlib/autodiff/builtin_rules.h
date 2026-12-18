// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// Registers the reverse-mode rules of the builtin arithmetic, conversions and array readers in
/// the process's derivative registry. The rules belong to the C++ autodiff engine, which reads
/// them while it builds a gradient; no other module reads them.
void registerBuiltinVjpRules();