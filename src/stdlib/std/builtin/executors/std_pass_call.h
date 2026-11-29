// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <string>
#include <unordered_map>

#include "camel/execute/executor.h"

/// The operators the `std` protocol answers as pass calls: every pass whose kernel the operator
/// table holds and whose implementation transforms a function value (design principles 9.1, 9.2).
/// The map is read from the table, so a pass registered there is callable from a program without a
/// second statement naming it -- there is no list of passes beside the table.
///
/// A scheduling pass is not in the map: it executes the program it is given instead of handing a
/// function value back, so a program has nothing to name there.
const std::unordered_map<std::string, operator_t> &getStdProtocolOpsMap();

/// Declares those operators' traits: a call to a pass yields a program and reads nothing else, so
/// it is pure (design principles 3.4: what a pass may arrange). Called once at load, before any
/// declaration that names one of them is compiled.
void declareStdPassCallTraits();