#include "ssa_lowering.h"

#include <cstdio>
#include <stdexcept>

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
    }
    return "an unknown class";
}

void refuseUnloweredShape(LoweringClass kind, const std::string &where) {
    // The message says both halves: the construct as the program wrote it, and the class of shape
    // the lowering has no answer for. A refusal that named only one of them sends the reader to the
    // wrong file: "not implemented" alone reads like a missing feature, and the construct alone
    // reads like a defect in the program.
    const std::string message =
        std::string("[ssa] not implemented: ") + loweringClassName(kind) + " -- " + where;
    std::fprintf(stderr, "%s\n", message.c_str());
    std::fflush(stderr);
    // Stopping here is the point: continuing would run the cell lowering behind the reader's back,
    // and a graph built by the path nobody selected is a default that looks right.
    throw std::runtime_error(message);
}

} // namespace camel::compile::gir