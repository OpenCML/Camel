// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator URI of `test::short_record`: a kernel's URI writes the module separator as one colon,
 * which the pipeline displays as `::` (`pass.cpp`'s `passDisplayName`). The pass is a Debug build's:
 * its kernel is written under `#ifndef NDEBUG`.
 */

#pragma once

inline constexpr const char *kShortRecordTestPass = "test:short_record";