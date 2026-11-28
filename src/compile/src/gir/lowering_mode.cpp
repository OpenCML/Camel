#include "lowering_mode.h"

#include "camel/utils/env.h"

namespace camel::compile::gir {

LoweringMode loweringMode() {
    // Read on every call rather than cached: a process that measures both lowerings sets the
    // variable between compilations, and a cached answer would quietly measure the same path twice.
    const std::string mode = getEnv("CAMEL_GIR_LOWERING");
    return mode == "ssa" ? LoweringMode::Ssa : LoweringMode::Legacy;
}

} // namespace camel::compile::gir