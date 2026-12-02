// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// DLPack device identity, shared by storage blocks and array interchange.

#pragma once

#include <cstdint>

namespace camel::core::array {

enum DLDeviceType : int32_t {
    kDLCPU  = 1,
    kDLCUDA = 2,
};

struct DLDevice {
    int32_t device_type;
    int32_t device_id;
};

} // namespace camel::core::array
