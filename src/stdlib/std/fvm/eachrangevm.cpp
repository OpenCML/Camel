// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The interpreter loop of a bytecode VM round that a host owns (callEachRange): the loop of
 * gotovm.cpp compiled a third time under another name, with one check at the start of each
 * root-frame node: a round a lower fault has abandoned stops there and returns to its host.
 *
 * The ordinary loop (gotovm.cpp compiled by itself) and the observer's loop (inspectvm.cpp) have
 * no such check: a round that a host did not hand over has no range host to leave it at, and the
 * check would put a load and a branch on every node of every program.
 */

#include "fastvm.h"

#define CAMEL_FVM_EACH_RANGE_LOOP 1
// Every use of the name in gotovm.cpp is the definition of the loop; fastvm.h is already read.
#define callBorrowed callBorrowedEachRange

#include "gotovm.cpp" // NOLINT(bugprone-suspicious-include)
