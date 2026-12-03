// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Status shared by generated kernels and the host that observes their completion.

#pragma once
#include <cstddef>
#include <cstdint>

namespace camel::tiles {
struct Program;
namespace kernel {
struct alignas(8) FaultRecord {
    uint32_t source   = UINT32_MAX;
    uint32_t reserved = 0;
    int64_t index     = 0;
};
static_assert(
    offsetof(FaultRecord, source) == 0 && offsetof(FaultRecord, index) == 8 &&
    sizeof(FaultRecord) == 16);
void checkFault(const Program &program, const FaultRecord &fault);
} // namespace kernel
} // namespace camel::tiles
