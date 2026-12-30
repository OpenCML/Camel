// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The self-check of the slot table's static check: for each graph the program compiled, the
 * table it wrote is handed to the check three times broken on purpose -- with a read of a value
 * the graph reads left out, with the row that hands the result to the return site turned into a
 * drop, and with the copy of a counted constant result left out -- and the check has to report
 * each one. The plan's own table is never changed: the check reads a copy of its rows and
 * segments.
 *
 * A table the plan refused to write is skipped: a refusal is the answer that graph gets.
 *
 * Prints one line per graph (the rows it has and the breaks the check missed), then the summary
 * the plan entry pins:
 *   SLOT_CHECK_SELFCHECK tables <n> missed-use <caught|none|missed> drop-result <...>
 *     constant-copy <...> uncaught <n> ok
 * `none` is a graph set with no row of that kind to break (the case does not have the shape),
 * `caught` is at least one break the check reported and none it missed, `missed` is one it let
 * through. `ok` is printed only when nothing was missed; a run that misses anything says FAILED
 * in its place.
 */

#include "camel/passes/test/slot_check_selfcheck.h"

#include <cstddef>
#include <format>
#include <string>
#include <vector>

#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/program.h"
#include "camel/runtime/slot_table.h"

namespace {

using namespace camel::runtime;

/// The rows of a table with row `index` taken out, every segment closed over the gap: the table a
/// writer leaves when it forgets a row.
void eraseRow(
    std::vector<ExecPlan::SlotRow> &rows, std::vector<ExecPlan::SlotRowSegment> &segments,
    size_t index) {
    rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(index));
    for (ExecPlan::SlotRowSegment &segment : segments) {
        if (segment.begin > index) {
            --segment.begin;
        }
        if (segment.end > index) {
            --segment.end;
        }
    }
}

/// One kind of break: whether a table with the shape to break was seen, and whether the check
/// reported every break of that shape.
struct Kind {
    size_t seen    = 0;
    size_t caught  = 0;
    size_t missed  = 0;
    const char *state() const { return seen == 0 ? "none" : missed == 0 ? "caught" : "missed"; }
};

} // namespace

const Function *SlotCheckSelfCheckPass::apply(
    const camel::runtime::Program *program, std::ostream &os) {
    requestSlotTable(true);
    Kind missedUse;
    Kind dropResult;
    Kind constantCopy;
    size_t tables   = 0;
    size_t uncaught = 0;
    for (auto *graph : program->graphs()) {
        if (!graph->hasNodePayload()) {
            continue;
        }
        const auto heldPlan  = graph->execPlan();
        const ExecPlan &plan = *heldPlan;
        if (!plan.slotRowRefusal.empty()) {
            continue;
        }
        const std::string name = graph->name();
        const ExecPlan::SlotCheck base = plan.checkSlotOwnership(*graph);
        if (!base.checked || !base.passed) {
            os << "SLOT_CHECK_SELFCHECK " << name << " baseline failed: " << base.reason << "\n";
            ++uncaught;
            continue;
        }
        ++tables;
        Kind here;
        // A read of a value the graph reads left out: the check has to ask the graph, not only
        // read the rows, and say the node's read has no row.
        for (size_t i = 0; i < plan.slotRows.size(); ++i) {
            if (plan.slotRows[i].kind != ExecPlan::SlotRowKind::Read ||
                plan.slotRows[i].from.kind != ExecPlan::SlotHolderKind::FrameSlot) {
                continue;
            }
            std::vector<ExecPlan::SlotRow> rows = plan.slotRows;
            std::vector<ExecPlan::SlotRowSegment> segments = plan.slotRowSegments;
            eraseRow(rows, segments, i);
            const ExecPlan::SlotCheck check = plan.checkSlotOwnership(*graph, rows, segments);
            ++here.seen;
            ++missedUse.seen;
            if (!check.checked || check.passed) {
                ++here.missed;
                ++missedUse.missed;
            } else {
                ++here.caught;
                ++missedUse.caught;
            }
            break;
        }
        // The row that hands the result to the return site turned into a drop: the frame is just
        // as empty at the graph's end, so only the result check can see it.
        for (size_t i = 0; i < plan.slotRows.size(); ++i) {
            const ExecPlan::SlotRow &row = plan.slotRows[i];
            if (row.kind != ExecPlan::SlotRowKind::Move ||
                row.to.kind != ExecPlan::SlotHolderKind::Return) {
                continue;
            }
            std::vector<ExecPlan::SlotRow> rows = plan.slotRows;
            std::vector<ExecPlan::SlotRowSegment> segments = plan.slotRowSegments;
            rows[i].kind = ExecPlan::SlotRowKind::Drop;
            const ExecPlan::SlotCheck check = plan.checkSlotOwnership(*graph, rows, segments);
            ++here.seen;
            ++dropResult.seen;
            if (!check.checked || check.passed) {
                ++here.missed;
                ++dropResult.missed;
            } else {
                ++here.caught;
                ++dropResult.caught;
            }
            break;
        }
        // A counted constant result's copy left out: the constant pool is not the frame, so the
        // frame's end is empty either way and only the result check can see the missing copy.
        for (size_t i = 0; i < plan.slotRows.size(); ++i) {
            const ExecPlan::SlotRow &row = plan.slotRows[i];
            if (row.kind != ExecPlan::SlotRowKind::Copy ||
                row.from.kind != ExecPlan::SlotHolderKind::Constant ||
                row.to.kind != ExecPlan::SlotHolderKind::Return) {
                continue;
            }
            std::vector<ExecPlan::SlotRow> rows = plan.slotRows;
            std::vector<ExecPlan::SlotRowSegment> segments = plan.slotRowSegments;
            eraseRow(rows, segments, i);
            const ExecPlan::SlotCheck check = plan.checkSlotOwnership(*graph, rows, segments);
            ++here.seen;
            ++constantCopy.seen;
            if (!check.checked || check.passed) {
                ++here.missed;
                ++constantCopy.missed;
            } else {
                ++here.caught;
                ++constantCopy.caught;
            }
            break;
        }
        uncaught += here.missed;
        os << "SLOT_CHECK_SELFCHECK " << name << " rows " << plan.slotRows.size() << " breaks "
           << here.seen << " missed " << here.missed << "\n";
    }
    requestSlotTable(false);
    os << "SLOT_CHECK_SELFCHECK tables " << tables << " missed-use " << missedUse.state()
       << " drop-result " << dropResult.state() << " constant-copy " << constantCopy.state()
       << " uncaught " << uncaught << (uncaught == 0 ? " ok" : " FAILED") << "\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(
    slotCheckSelfCheckKernel, kSlotCheckSelfCheckTestPass,
    camel::execute::makePass<SlotCheckSelfCheckPass>());
