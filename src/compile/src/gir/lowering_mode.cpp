#include "lowering_mode.h"

namespace camel::compile::gir {

namespace {

/// `Legacy` until the command line sets it: the option exists only while the two lowerings are
/// compared, and the default has to be the path every caller already takes.
LoweringMode gLoweringMode = LoweringMode::Legacy;

} // namespace

LoweringMode loweringMode() { return gLoweringMode; }

void setLoweringMode(LoweringMode mode) { gLoweringMode = mode; }

} // namespace camel::compile::gir