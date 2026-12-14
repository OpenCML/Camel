// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A driver for the reading of a segment that cannot hold the block it was sized for, compiled by
// hand (the space is not reachable from a program: no pass hands the allocator a size it did not
// compute, and no caller passes it anything but the slot size as alignment):
//
//   clang++ -std=c++23 -O1 -I<repo>/src/kernel/include \
//       src/kernel/core/mm/{growable,debug_hook}.cpp src/kernel/core/debug_breakpoint.cpp \
//       src/kernel/utils/{assert,log,log_format,phase_timer}.cpp src/kernel/profile/profile.cpp \
//       test/tools/mm/sized_segment.cpp -o mm_sized
//   ./mm_sized [bytes]
//
// The build host's g++ is 12.3 and its standard library has no `<format>`, which this file and the
// space both include, so the driver is built and run on the workstation with clang++ 22.1.0; the
// project itself builds on the host as usual.
//
// A space that sizes a new segment from the request always grows one big enough for the block, so
// asking it for a block far above its configured segment size does not reach the branch this
// reading is about: the space grows to the request and hands it out (that is exit 0, the sizing is
// right -- and it is the shipped code's answer). The reading is what the branch does when the
// sizing is wrong, and the shape of a wrong sizing is the one line in `nextSegmentBytes` that lifts
// a new segment to the block: a copy of the tree with that line taken out sizes a segment of the
// configured size for a block far above it, and the branch is reached.
//
// Exit 0 when the block was handed out (the sizing grew a segment to it), 1 when the space answered
// with a memory-exhaustion error, 2 for a usage error. A space that stops as an invariant violation
// ends the process where the report is: nothing is printed after it.

#include "camel/core/mm/alloc/growable.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>

int main(int argc, char **argv) {
    const std::size_t bytes =
        argc > 1 ? static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10)) : std::size_t{1} << 20;

    camel::core::mm::GrowableSpaceConfig config;
    config.name            = "block";
    config.holds           = "data blocks";
    config.segmentBytes    = std::size_t{4096};
    config.maxSegmentBytes = std::size_t{4096};

    camel::core::mm::GrowableFreeListAllocator space(config);
    std::printf(
        "sized_segment: asking for %zu bytes of data blocks; a segment starts at %zu\n",
        bytes,
        config.segmentBytes);

    try {
        void *block = space.alloc(bytes);
        std::printf(
            "sized_segment: handed out a block of %zu bytes, so the space grew a segment to the "
            "request\n",
            bytes);
        (void)block;
        return 0;
    } catch (const std::exception &error) {
        std::printf(
            "sized_segment: answered with a memory error instead of stopping on a wrong size: %s\n",
            error.what());
        return 1;
    }
}