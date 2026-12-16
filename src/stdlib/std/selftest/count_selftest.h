// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The count self-test of the value representation (`std::gc::blocks`, beside the block self-test).
 * It checks the three-state count, aggregate and Ref holders, and an iterative release of a long
 * chain: the count mode releases on the last drop, so the chain must not be walked on the C++
 * stack. It throws when an invariant is broken.
 */

#pragma once

namespace camel::core::rtdata {

bool debugRunCountSelfTest();

} // namespace camel::core::rtdata