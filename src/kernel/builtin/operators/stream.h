// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"

/// A sequence value as the stream value a consumer reads through: `stream::<T>(xs: T[]) => T..` of
/// `lib/std/stream.cml` (the streams cut, note 1.4: an array in a stream position is a stream whose
/// elements are the array's own).
///
/// The operator makes no element and runs nothing -- an element of a stream exists when a consumer
/// asks for it -- so what it answers is the recipe that holds the sequence
/// (`camel/core/rtdata/stream.h`, `Stream::createSequence`), and a `for` over that value walks the
/// sequence by position instead of pulling a computed stream. It reads the sequence and answers a
/// value; nothing outside the call is touched and nothing it does can stop the program.
slot_t __stream__(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);