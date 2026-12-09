// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A unit whose own text names no kind: the switch arrives through the header's macro and the arms
// through its alias, so a prefilter that read only this file would skip the one unit the reading
// exists to find.
#include "alias.h"

int fixture_alias(fixture::K kind) {
    FIXTURE_KIND_SWITCH(kind) {
    case fixture::K::Value: return 1;
    case fixture::K::Wall: return 2;
    case fixture::K::Dead: return 3;
    case fixture::K::Program: return 4;
    }
    return 0;
}