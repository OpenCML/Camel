// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "ssa_lowering.h"

namespace camel::compile::gir {

const char *loweringClassName(LoweringClass kind) {
    switch (kind) {
    case LoweringClass::Flat:
        return "flat (sequence, `var` read and written, arithmetic, call)";
    case LoweringClass::Arm:
        return "a branch arm";
    case LoweringClass::LoopCarried:
        return "a loop-carried `var`";
    case LoweringClass::Captured:
        return "a captured `var`";
    case LoweringClass::ExportedValue:
        return "an exported value (a `var` at the top level of a module)";
    case LoweringClass::PathWrite:
        return "a `var` written through a path (an element or a field)";
    case LoweringClass::VarArgument:
        return "a `var` handed to a call that writes it through its `var` parameter";
    case LoweringClass::ArmValueType:
        return "a branch arm whose value does not fit the branch's type";
    case LoweringClass::ArmCrossingValue:
        return "a branch arm that reads a value the other arm built";
    }
    return "an unknown class";
}

std::string loweringRefusalMessage(LoweringClass kind, const std::string &where) {
    // The message says both halves: the construct as the program wrote it, and the class of shape
    // the lowering has no answer for. A refusal that named only one of them sends the reader to the
    // wrong file: the class alone reads like a defect in the program, and the construct alone reads
    // like a missing feature in the compiler.
    //
    // Which lowering answers, the message says by name: a `var` at the top level of a module is a
    // shape a program writes, and what has no answer for it is this option, not the compiler.
    return std::string("--lowering ssa does not handle ") + loweringClassName(kind) +
           " yet: " + where;
}

} // namespace camel::compile::gir