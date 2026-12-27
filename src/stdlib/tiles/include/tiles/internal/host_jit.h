// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// In-process host lowering of a validated Tiles launch.

#pragma once

#include "tiles/internal/serial_execute.h"
#include "tiles/program.h"
#include <memory>
#include <optional>
#include <span>

namespace camel::tiles::kernel {

class HostKernel {
  public:
    /// A miss is discovered before a native invocation and leaves the buffers untouched.
    static std::optional<HostKernel>
    compile(const KernelBody &body, const SerialGrid &grid, std::string &reason);

    /// Run against the current invocation's buffers. Returns stores completed by native code.
    /// Wrong buffers are programming errors. The runtime checks canRun() before dispatch.
    size_t run(std::span<std::span<std::byte>> buffers) const;
    static bool canRun();

  private:
    struct Image;
    explicit HostKernel(std::shared_ptr<const Image> image);
    std::shared_ptr<const Image> image_;
};

struct HostResult {
    Shape shape;
    DType dtype;
    std::vector<std::byte> bytes;
    size_t stores;
};

/// A capability miss precedes execution. Once called, faults propagate without replay.
std::shared_ptr<const HostKernel> hostExecutable(
    Function *function, camel::facts::Store &facts, camel::core::context::Context &context,
    std::string &reason);
std::optional<HostResult>
executeHostProgram(const HostKernel &kernel, const Program &program, std::string &reason);

} // namespace camel::tiles::kernel
