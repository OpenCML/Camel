// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/operator.h"

#include <string>
#include <unordered_map>

namespace camel::debug {

/// The one operator of the debug module. Its kernel is `__op_debug_print__`, beside the text it
/// writes: `print` and `debug::print` are one writing of how a value's text is made, and a second
/// copy here would be a second answer to what `{}` writes.
std::unordered_map<std::string, operator_t> operatorKernels();

/// Publishes the traits, the resources, the call-site position and the derivative rule of the
/// module's own operator.
void registerOperatorMetadata();

} // namespace camel::debug