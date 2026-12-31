// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The kernel side of the runtime a generated program uses: faults and the recursion limit, the
 * number rules, the two reduced-precision types, complex arithmetic, the entry arguments and the
 * scalar formatter. The kernel's handles are included from `camel/core/rtdata/handle.h`; the
 * heap values are still the standard library's and a generated program includes their headers
 * under `camel/standalone/` until they move into the kernel.
 *
 * The facade only gathers the kernel headers and forwards the heap names the standard library
 * still owns, so a generated program can write `rt::` for both. The function value header is
 * part of the facade because a generated function entry names its context and native entry.
 */

#pragma once

#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/handle.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/enum.h"
#include "camel/rt/complex.h"
#include "camel/rt/core.h"
#include "camel/rt/entry.h"
#include "camel/rt/format.h"
#include "camel/rt/half.h"
#include "camel/rt/num.h"

namespace camel::standalone {}

namespace camel::rt {
using namespace camel::standalone;
}