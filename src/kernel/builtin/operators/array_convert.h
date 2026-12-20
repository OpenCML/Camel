// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"
#include "camel/core/type/base.h"
#include "camel/core/type/resolver.h"

/// A type name applied to a numeric array (`f32(xs)`, `int(xs)`): the elementwise conversion, one
/// operator per target element type (`std:op/atoi`, `std:op/atol`, `std:op/atof`, `std:op/atod`,
/// `std:op/atobf`, `std:op/atof6`). Their signatures are the declarations in `stdlib/prelude.cml`
/// (design principles 6.4): the result has the input's extents and the target element type.

slot_t __atoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

/// The same for the six integer widths added for design/release/operators/integers
/// (`std:op/arraytoi8`, `std:op/arraytoi16`, `std:op/arraytou8`, `std:op/arraytou16`,
/// `std:op/arraytou32`, `std:op/arraytou64`): the target element type is the result's.
slot_t __array_to_int__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
