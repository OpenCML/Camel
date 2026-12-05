// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one switch that decides whether a build carries the run-time diagnostics.
 *
 * `CAMEL_PROFILE_BUILD` is set by the build, never by a run: the top-level CMakeLists.txt gives it
 * to every target that links `camel_options`, as 1 for the profile configuration (`npm run
 * profile`, RelWithDebInfo) and 0 for Release and Debug. A translation unit that sees no definition
 * compiles as Release, so a file added later cannot be a diagnostic by accident.
 *
 * Why a compile-time switch and not a run-time flag: the counting stood on the hot path of every
 * operator call and of every scope the parallel scheduler decides, and a run-time flag could only
 * make the additions cheap, never make them absent -- an unwritten request to count still put one
 * cache line's worth of writes per call on every worker (`std::prl -t 8` on a loop with one branch
 * a round measured 1.01x the single-threaded interval against 6.1x with the writes gone).
 *
 * What the switch does not change: what a profile build prints. Whether `diag=true`, `counts=true`
 * or a `std::profile` option prints anything is still decided by the pass parameters, so a profile
 * build behaves exactly like the Release build it replaces, except that it carries the code able to
 * answer.
 *
 * `kProfile` is a `constexpr bool` and every use is `if constexpr (kProfile)`, not `#if`: both
 * builds compile both sides of the code, which is what keeps a merge that builds only one
 * configuration from hiding a compile error in the other.
 */

#pragma once

#ifndef CAMEL_PROFILE_BUILD
#define CAMEL_PROFILE_BUILD 0
#endif

namespace camel::profile {

/// True only in the profile build (`npm run profile`).
inline constexpr bool kProfile = CAMEL_PROFILE_BUILD != 0;

} // namespace camel::profile