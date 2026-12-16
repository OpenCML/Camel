// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The storage behind the checked build's test switch (`free_list.h`): how many bytes a value space
 * writes its record short by, so a test can turn the release comparison red and read the two
 * numbers it prints. The switch is set by the `test::short_record` pass and by nothing else.
 *
 * The shipping build keeps no second copy of a value's size, so there is no comparison to turn red
 * there and no storage to keep: this whole file compiles to nothing when `NDEBUG` is set.
 */

#include "camel/core/mm/alloc/free_list.h"

namespace camel::core::mm {

#ifndef NDEBUG

namespace {

/// Zero unless a test asked for a shift: a run that names no test pass writes the record exactly.
size_t shortRecordBytes = 0;

} // namespace

size_t shortRecordBytesForTest() noexcept { return shortRecordBytes; }

void setShortRecordBytesForTest(size_t bytes) noexcept { shortRecordBytes = bytes; }

#endif

} // namespace camel::core::mm