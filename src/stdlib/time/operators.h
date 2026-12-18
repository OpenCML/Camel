// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once
#include "camel/core/arrival_request.h"
#include "camel/core/operator.h"
#include "camel/core/type.h"
#include <string>
#include <unordered_map>

namespace ctx = camel::core::context;

// 算子实现
slot_t __time_now__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// The wait: the moment is held in the run's arrival table and this thread sleeps on that entry when
// the back end runs one node at a time.
slot_t __time_until__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
// The same moment as an arrival request, for a scheduler that stops the node instead of running
// the blocking kernel; raises the same fault as `__time_until__` for a moment that is not a number.
bool __time_arrival__(
    ArgsView &with, ArgsView &norm, ctx::Context &ctx, camel::core::sem::ArrivalRequest &request);
slot_t __time_strftime__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);
slot_t __time_strptime__(ArgsView &with, ArgsView &norm, ctx::Context &ctx);

std::unordered_map<std::string, operator_t> getTimeOpsMap();
