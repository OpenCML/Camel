// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The reference executor's answer to `camel::core::exec::regionOpener()`: one consumption of a
 * region recipe, whose producer the reference executor's walks drive (`streams note 2.2`).
 *
 * Installed where the other slots this block answers are installed (`install.cpp`), so nothing in
 * it runs while the library loads and a run whose block never installed it finds the slot empty.
 */

#pragma once

#include <memory>

#include "camel/core/context/context.h"
#include "camel/core/exec/stream_activity.h"
#include "camel/core/slot.h"

std::unique_ptr<camel::core::exec::StreamActivity>
openRegionOnReferenceExecutor(const ::Stream &recipe);

/// The reference executor's answer to one pull of a stream value that is a function value, the
/// other encoding `T..` has (`camel/execute/stream_value_pull.h`): the value is called once, with
/// nothing, and what it answers is the pull's `(element, rest)?`.
slot_t pullStreamValueOnReferenceExecutor(slot_t value);