// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The runtime-kernel face of compile-time evaluation: an operator the evaluator met over
 * constants is run through the kernel its resolved identity names. The evaluator holds no
 * builder; it needs only the context whose executor holds that kernel.
 */

#pragma once

#include "const_eval.h"
