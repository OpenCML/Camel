// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator URI of `test::leak_count`: a kernel's URI writes the module separator as one colon,
 * which the pipeline displays as `::` (`pass.cpp`'s `passDisplayName`). The pass keeps one share
 * of a value the heap made and never gives it back; the counts check names it. It exists for the
 * plan entries that assert that report, the way `test::short_record` exists for the release
 * check.
 */

#pragma once

inline constexpr const char *kLeakCountTestPass = "test:leak_count";
