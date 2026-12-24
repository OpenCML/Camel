// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Process-local source templates. No input data, GC pointers or device owners.

#pragma once
#include "tiles/program.h"

namespace camel::tiles::kernel {
// The emitted source and whether any emitted kernel writes the fault record. The runtime reads
// the second answer instead of deriving it again from nodes or launch names.
struct EmittedCuda {
    std::string source;
    bool writesFault = false;
};
EmittedCuda emitCUDA(Program &program);
struct GenerationCacheStats {
    size_t hits, misses, entries, retainedBytes;
};
GenerationCacheStats generationCacheStats();
} // namespace camel::tiles::kernel
