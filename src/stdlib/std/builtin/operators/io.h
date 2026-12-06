// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"
#include "camel/core/type.h"

slot_t __op_print__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __op_println__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
slot_t __op_eprintln__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
/// The kernel of `debug::print` (module `debug`, `src/stdlib/debug/`): the text `print` writes, the
/// place the call was written in front of it, and the value given back. It is here because the text
/// of a value has one writing (`writeArguments`), not one per module that writes a value.
slot_t __op_debug_print__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
