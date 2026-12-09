// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A unit that names no kind anywhere and includes no header that does: the prefilter may skip it,
// and this one is what proves the skip is counted rather than the unit silently dropped.
int fixture_quiet(int value) {
    switch (value) {
    case 1: return 1;
    default: return 0;
    }
}