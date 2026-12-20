// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"

slot_t __itoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __atos__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ctoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ztoc__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ctoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ztoz__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

// bf16 and f16 are floating types of the language with a written conversion of their own (design
// principles 7.3): `bf16(x)`, `f16(x)` and `x as bf16` all come here, round to nearest with ties
// to even once, and need no numeric permission. `h` in a name is bf16 and `f6` is f16.
slot_t __itobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __bftobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stobf__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __itof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ltof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __ftof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __dtof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __f6tof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __stof6__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __bftoi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __bftol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __bftof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __bftod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

slot_t __f6toi__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __f6tol__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __f6tof__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __f6tod__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

// The scalar conversions over the eight integer types (design/release/operators/integers,
// section 4): the identity of a same-type conversion, the kernel of a pair that always succeeds,
// and the one kernel of a pair that may fail (`camel/core/numeric_convert_slot.h`).
slot_t __same_value__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __convert_safe__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __convert_checked__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

/// A conversion as an ordinary operator: `cast::<T, U>` of `lib/std/prelude.cml`, the
/// operator the CAST node kind becomes (plan 2.3, step 2). The target type is the call's result
/// type and the source type is the operand's own, so the kernel asks those two facts and hands them
/// to the type's own conversion -- the rule the CAST node ran, not a second one.
slot_t __cast_value__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);

/// Entering as an ordinary operator: `enter::<T, U>` of `lib/std/prelude.cml`. The same step as a
/// conversion and the same two facts, minus the safety table: this is the step the **compiler**
/// inserts to make two types meet, so it always succeeds (design principles 5.1, "entering is not a
/// conversion"). A conversion the program writes is `__cast_value__` above.
slot_t __enter_value__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
