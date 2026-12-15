// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The memory operators the language exposes for diagnostics: `std::mem::blocks()` and
 * `std::mem::collect()`. The first reads the block counters and returns them as a struct, so a
 * program can assert between two operations how many buffers an operation allocated (design
 * principles 10.5; the per-operation allocation tests of step 9). A self-test pass could only
 * report once, at the end; a callable function is read where the question is asked. The second
 * runs one collection where the program asks for it, so a reading of the counters is the one of a
 * collected heap: what is left is what a live object holds, not what the collector has yet to take
 * back.
 */

#pragma once

#include "camel/core/operator.h"
#include "camel/core/type.h"

namespace camel::core::type {
class StructType;
}

/// The struct type of `std::mem::blocks()`: `{ allocs: int, frees: int, live: int, bytes: int }`.
/// One object per process, so the operator's static type and the value it builds are the same
/// type.
camel::core::type::StructType *memBlocksStructType();

slot_t __builtin__mem_blocks__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

/// `std::mem::collect()`: one full collection, run where the program asks for it. The reading
/// `blocks()` gives is the one of a collected heap, so a block the collector has been holding
/// for an object nothing holds any more has left the count by the time this returns.
slot_t __builtin__mem_collect__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);