// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/rtdata/base.h"

namespace camel::runtime {
class Program;
}

namespace camel::core::rtdata {

/// The three things a heap value does with a graph-space program it holds by a raw pointer: it
/// roots the program for as long as it holds it, gives the root back in its finalizer, and hands
/// the program to the collector in `updateRefs`, which marks it through the slot and follows it
/// where the graph space moves it, the value writing the slot back. These are that sequence with
/// one spelling: `Handle` and `Stream` both go through them.
///
/// They are declared in the core layer because a core value (`Stream`) holds a program, and the
/// core layer does not include the runtime header that defines `Program`; the definitions are the
/// runtime's (`program.cpp`), beside `ProgramGraphHold::pinHolder` and
/// `ProgramGraphHold::unpinHolder`.
///
/// `program` is nullable: a holder with no program pins nothing, lets nothing go, and traces a
/// slot that names nothing. `traceHeldProgram` answers a program the graph space does not
/// allocate as it was.
void pinHeldProgram(const camel::runtime::Program *program) noexcept;
void unpinHeldProgram(const camel::runtime::Program *program) noexcept;
const camel::runtime::Program *traceHeldProgram(
    const camel::runtime::Program *program, const Object::RefRelocator &relocate,
    RefTraceInfo info);

} // namespace camel::core::rtdata
