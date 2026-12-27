// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * When the new slot table is computed.
 *
 * The table (docs/design/release/internals/slot-ownership.cn.md) has no back end reading it yet:
 * until one does, its rows are computed only where they are read -- a debug build, which checks
 * every new plan (§9), and the sweep pass (`test::plan_refs`), which asks for them in a release
 * build through `requestSlotTable`. A release program computes nothing for the table.
 *
 * The flag is one process's, set by the sweep pass for its run. It lives here rather than in
 * `exec_plan.h` so that asking for the table is one small header's business and the plan's own
 * header, which most of the module includes, is not rebuilt to change it.
 */

#pragma once

namespace camel::runtime {

/// Asks for the slot table to be computed for every plan built after this call, or stops asking.
void requestSlotTable(bool wanted);

/// Whether the slot table is asked for in this process.
bool slotTableRequested();

} // namespace camel::runtime
