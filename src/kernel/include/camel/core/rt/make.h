// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

#include <cstdint>
#include <source_location>
#include <string_view>

namespace camel::rt {

/// One place in the source that makes a value. The identifier is what a value records in a debug
/// build; the report mode names the site by this record, and groups the sites by directory.
struct AllocationSite {
    uint32_t id = 0;
    std::string_view file;
    std::string_view function;
    std::string_view directory;
    uint32_t line = 0;
};

/// Registers a call site and returns its stable identifier. The same file, function and line
/// always get the same identifier. Zero is reserved for "no site recorded".
uint32_t registerAllocationSite(const std::source_location &site) noexcept;
AllocationSite allocationSite(uint32_t id) noexcept;
std::string_view allocationSiteFile(uint32_t id) noexcept;
std::string_view allocationSiteDirectory(uint32_t id) noexcept;
uint32_t allocationSiteLine(uint32_t id) noexcept;

/// The identifier of the thread reading this. It is assigned once per thread and never reused.
uint32_t currentThreadId() noexcept;

/// Records the site and the calling thread on a value in a debug build. The shipping build has no
/// fields for them and the call is compiled out at the factory below.
void recordAllocation(
    camel::core::rtdata::Object *object, const std::source_location &site) noexcept;

} // namespace camel::rt