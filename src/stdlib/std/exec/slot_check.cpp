// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The static check of the slot table (camel/runtime/exec_plan.h, checkSlotOwnership).
 */

#include "camel/runtime/exec_plan.h"
#include "slot_rows_internal.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace camel::runtime {

namespace {

/// Whether a fork group's record of a value is answered by the branch arms that make or take it
/// instead of by the group's chains: a value an arm makes lives in its slot on that arm's path
/// only, so its return at the graph's end would ask every chain to hold a slot only one arm
/// fills. The arm installs it at the merge, and the rows give its reference back there.
///
/// The check reads this from the plan itself: it is a fact of the plan's branches and slots, not
/// of the rows.
bool forkRecordAnsweredByItsArm(
    const ExecPlan &plan, const ExecPlan::ForkShared &shared, size_t count) {
    if (shared.value >= plan.topoIndexByRef.size()) {
        return false;
    }
    const uint32_t madeAt = plan.topoIndexByRef[shared.value];
    bool inArm            = false;
    bool atMerge          = false;
    for (const ExecBranch &branch : plan.branches) {
        if (shared.returnAt == branch.merge) {
            atMerge = true;
        }
        for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
            const uint32_t entry = plan.branchArmEntries[branch.armBegin + arm];
            const uint32_t tail  = plan.branchArmTails[branch.armBegin + arm];
            if (madeAt >= entry && madeAt <= tail && madeAt < branch.merge) {
                inArm = true;
            }
        }
    }
    if (shared.returnAt == count) {
        return inArm;
    }
    if (!atMerge) {
        return false;
    }
    // A record that returns where a branch meets: when the value is made in an arm, or is a
    // formal or a capture that arrives full and an arm takes in, the arms decide what the slot
    // holds at the merge; the check reads the arms as agreeing or disagreeing there, not the
    // chains as keeping one shared slot.
    if (inArm) {
        return true;
    }
    const gc_data_idx_t slot =
        shared.value < plan.dataIndexByRef.size() ? plan.dataIndexByRef[shared.value] : 0;
    for (const gc_data_idx_t formalSlot : plan.slotFormalSlots) {
        if (formalSlot == slot) {
            return true;
        }
    }
    return false;
}

} // namespace

/// The static check of slot-ownership.cn.md §9: every source full, every target empty, the frame
/// left with only the result, nothing asked for twice along any path the order takes, every read
/// a node makes of a value whose slot the table places answered by a row at its position, and the
/// graph's result handed to the return site at its end. A straight range walks its positions in
/// turn; a branch walks its head, each arm on its own copy of the state, and its merge, and the
/// arms' states must agree there. A
/// row that belongs to one arm runs on that arm's path alone. A repetition stands wherever its
/// first position falls: its round path is walked the same way from the round entry (a branch or
/// a repetition in the round is read as the round reads it), the round must come back to the
/// state it started from, and the exit path walks its own positions from that same entry. A graph
/// the table refused reports the refusal and is not checked.
ExecPlan::SlotCheck ExecPlan::checkSlotOwnership(const GCGraph &graph) const {
    return checkSlotOwnership(graph, slotRows, slotRowSegments);
}

ExecPlan::SlotCheck ExecPlan::checkSlotOwnership(
    const GCGraph &graph, std::span<const SlotRow> rows,
    std::span<const SlotRowSegment> segments) const {
    SlotCheck answer;
    if (!slotRowRefusal.empty()) {
        answer.checked = false;
        answer.passed  = false;
        answer.reason  = slotRowRefusal;
        return answer;
    }
    answer.checked       = true;
    // One segment of the table handed in, the way the plan's own lookup reads its segments: the
    // path's scope, falling back to the position's scope-zero segment. A moment of a structure
    // (an entry before the first position, an arm's own rows at its branch's head) is not a path
    // position: its rows are the ones the table wrote for that scope alone, and the scope-zero
    // rows of the head ran already as the ordinary position the moment stands at.
    const auto rowSegment =
        [&](size_t position, uint32_t scope, bool exact) -> std::span<const SlotRow> {
        const SlotRowSegment *common = nullptr;
        for (const SlotRowSegment &segment : segments) {
            if (segment.position != position) {
                continue;
            }
            if (segment.scope == scope) {
                return {rows.data() + segment.begin, segment.end - segment.begin};
            }
            if (!exact && segment.scope == 0) {
                common = &segment;
            }
        }
        if (common != nullptr) {
            return {rows.data() + common->begin, common->end - common->begin};
        }
        return {};
    };
    gc_data_idx_t widest = 0;
    for (const SlotRow &row : rows) {
        if (row.from.kind == SlotHolderKind::FrameSlot) {
            widest = std::max(widest, static_cast<gc_data_idx_t>(row.from.index));
        }
        if (row.to.kind == SlotHolderKind::FrameSlot || row.to.kind == SlotHolderKind::Element) {
            widest = std::max(widest, static_cast<gc_data_idx_t>(row.to.index));
        }
    }
    for (const gc_data_idx_t slot : slotFormalSlots) {
        widest = std::max(widest, slot);
    }
    std::vector<uint8_t> full(static_cast<size_t>(widest) + 1, 0);
    for (const gc_data_idx_t slot : slotFormalSlots) {
        full[slot] = 1;
    }
    std::string why;
    const auto applyRow = [&](const SlotRow &row, std::vector<uint8_t> &state, size_t position) {
        const auto says = [&](std::string text) {
            if (why.empty()) {
                why = std::format("at {}: {}", position, text);
            }
            return false;
        };
        const auto holds = [&](const SlotRef &r) {
            return r.index < state.size() && state[r.index] != 0;
        };
        switch (row.kind) {
        case SlotRowKind::Read:
            if (row.from.kind == SlotHolderKind::FrameSlot && !holds(row.from)) {
                return says(std::format("read of empty slot {}", row.from.index));
            }
            return true;
        case SlotRowKind::Drop:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (!holds(row.from)) {
                    return says(std::format("drop of empty slot {}", row.from.index));
                }
                state[row.from.index] = 0;
            }
            return true;
        case SlotRowKind::Copy:
            if (row.from.kind == SlotHolderKind::FrameSlot && !holds(row.from)) {
                return says(std::format("copy from empty slot {}", row.from.index));
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("copy into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Move:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (!holds(row.from)) {
                    return says(std::format("move from empty slot {}", row.from.index));
                }
                state[row.from.index] = 0;
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("move into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Make:
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("make into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Unpack: {
            // One whole action: the tuple is full and every port is empty before it, and after it
            // the tuple is empty and every port full -- or, when the members are copied and the
            // tuple kept, the tuple stays full. A table with a half-unpacked tuple is refused here.
            const bool fromSlot = row.from.kind == SlotHolderKind::FrameSlot;
            if (fromSlot && !holds(row.from)) {
                return says(std::format("unpack of empty slot {}", row.from.index));
            }
            for (uint32_t port = 0; port < row.portCount; ++port) {
                const SlotRef &target = slotRowUnpackPorts[row.portsOffset + port];
                if (target.kind == SlotHolderKind::FrameSlot &&
                    (target.index == 0 || target.index >= state.size() ||
                     state[target.index] != 0)) {
                    return says(std::format("unpack into full slot {}", target.index));
                }
            }
            if (fromSlot && !row.unpackCopies) {
                state[row.from.index] = 0;
            }
            for (uint32_t port = 0; port < row.portCount; ++port) {
                const SlotRef &target = slotRowUnpackPorts[row.portsOffset + port];
                if (target.kind == SlotHolderKind::FrameSlot) {
                    state[target.index] = 1;
                }
            }
            return true;
        }
        case SlotRowKind::Spread: {
            // One whole action: the run and the holder are full before it; the run's members become
            // the holder's elements and the holder keeps its own reference. The run's slot empties
            // unless the run is kept and each member copied.
            const bool fromSlot = row.from.kind == SlotHolderKind::FrameSlot;
            if (fromSlot && !holds(row.from)) {
                return says(std::format("spread of empty slot {}", row.from.index));
            }
            if (!holds(row.to)) {
                return says(std::format("spread into empty holder {}", row.to.index));
            }
            if (fromSlot && !row.unpackCopies) {
                state[row.from.index] = 0;
            }
            return true;
        }
        }
        return true;
    };
    // The walk's range: positions 0 .. topo.size(), the graph's end included.
    const size_t end = topo.size() + 1;
    std::vector<uint32_t> armPath;
    // The table is laid out by (position, scope): the segment of the path's innermost scope holds
    // exactly the rows the path runs at the position, so the walk reads one segment per position
    // and does not pick rows by scope itself. Mode 1 is a position on the path (the segment of the
    // scope the path is on); mode 2 is a moment of a structure: the entry of a repetition before
    // its first position, or an arm's own rows at its branch's head. The innermost scope is the
    // one that moment belongs to, and its segment holds that moment's rows alone.
    const auto runRows = [&](size_t position, std::vector<uint8_t> &state, int mode) {
        const uint32_t scope = (mode == 2 || !armPath.empty()) ? armPath.back() : 0u;
        for (const SlotRow &row : rowSegment(position, scope, mode == 2)) {
            if (!applyRow(row, state, position)) {
                return false;
            }
        }
        return true;
    };
    const auto walk = [&](auto &&self,
                          size_t from,
                          size_t to,
                          std::vector<uint8_t> &state,
                          bool &left,
                          const ExecLoop *skipLoop) -> bool {
        left = false;
        if (from > to) {
            return true;
        }
        for (size_t position = from; position <= to;) {
            // A node whose value is `never` gives no value: its own rows run (its arguments are
            // handed on) and the path ends there. Nothing after it on the path runs, and the frame
            // is scanned when it leaves (§7), so the rest of the frame is not compared at its end.
            if (position < step.size() && step[position] == ExecStep::Leave) {
                if (!runRows(position, state, 1)) {
                    return false;
                }
                left = true;
                return true;
            }
            // A repetition the table answered (rule 4): the round path runs the rows on the round
            // scope (the test true path, the body and the rows the repetition runs at its position)
            // from the round entry and must give the same state back; the exit path runs the rows
            // on the exit scope (the test false path, the condition's positions and the exit rows
            // at the repetition's position) from the round entry, so the path that takes no round
            // leaves the same state as the path that finishes one. A repetition whose condition
            // puts the test after the condition runs the condition's positions on both paths; one
            // whose test stands at its first position runs none between the first position and
            // the test. A row carries one scope. A repetition stands wherever its first position
            // falls (at the top of a path, in an arm, in another repetition's range): its round
            // path is walked by this same walk from the round entry, so a branch or another
            // repetition inside the round is read the way the round reads it, and the branch's
            // arms meet on the state the round continues from. The loop whose own range is being
            // walked is the one this call is for, and is not met again at its first position.
            const ExecLoop *loopHere = nullptr;
            for (const ExecLoop &loop : loops) {
                if (&loop == skipLoop || loop.guard) {
                    // A kept each's guard record is the same repetition once more, written for
                    // the guard pass after the real ones: it stands for no repetition here.
                    continue;
                }
                if (loop.begin == position && loop.begin <= loop.testAt &&
                    loop.testAt < loop.position) {
                    loopHere = &loop;
                    break;
                }
            }
            if (loopHere != nullptr && loopHere->position <= to) {
                const ExecLoop &loop  = *loopHere;
                const uint32_t loopAt = static_cast<uint32_t>(loopHere - loops.data());
                const uint32_t entryScope =
                    1u + static_cast<uint32_t>(branchArmEntries.size()) + 3u * loopAt;
                const uint32_t roundScope = entryScope + 1u;
                const uint32_t exitScope  = roundScope + 1u;
                // The rows of the entry moment run once, where the repetition is entered, on the
                // entry scope alone: the first values and the fresh arrays are in place before
                // either path starts and every round begins from the state they leave.
                std::vector<uint8_t> entry = state;
                bool ok                    = true;
                armPath.push_back(entryScope);
                ok = runRows(loop.begin, entry, 2);
                armPath.pop_back();
                if (!ok) {
                    return false;
                }
                std::vector<uint8_t> roundState = entry;
                bool roundLeft                  = false;
                armPath.push_back(roundScope);
                if (ok) {
                    ok = self(self, loop.begin, loop.position, roundState, roundLeft, &loop);
                }
                armPath.pop_back();
                if (!ok) {
                    return false;
                }
                // A round that ends the path never finishes: the frame leaves where the round
                // leaves and there is no round state to compare with the entry (a later round
                // does not run either). The path that takes no round still stands.
                if (!roundLeft && roundState != entry) {
                    std::string differing;
                    for (size_t slot = 0; slot < entry.size(); ++slot) {
                        if (entry[slot] != roundState[slot]) {
                            if (!differing.empty()) {
                                differing += ", ";
                            }
                            differing += std::to_string(slot);
                        }
                    }
                    if (why.empty()) {
                        why = std::format(
                            "at {}: a round of the repetition disagrees with its round entry on "
                            "slot(s) {}",
                            loop.begin,
                            differing);
                    }
                    return false;
                }
                std::vector<uint8_t> exitState = entry;
                bool exitLeft                  = false;
                armPath.push_back(exitScope);
                if (ok) {
                    // The exit path walks the same walk: the condition's positions -- a
                    // repetition's first position when it has no condition -- are the path's
                    // own, a branch among them is walked as a branch and another repetition in
                    // them is not met. The test's position and the repetition's own position
                    // then run on the exit scope.
                    if (loop.testAt > loop.begin) {
                        ok = self(self, loop.begin, loop.testAt - 1, exitState, exitLeft, &loop);
                    } else {
                        ok = runRows(loop.begin, exitState, 1);
                    }
                }
                if (ok && !exitLeft && loop.testAt > loop.begin) {
                    ok = runRows(loop.testAt, exitState, 1);
                }
                if (ok && !exitLeft) {
                    ok = runRows(loop.position, exitState, 1);
                }
                armPath.pop_back();
                if (!ok) {
                    return false;
                }
                if (exitLeft) {
                    // The path that takes no round leaves the frame here too: nothing after the
                    // repetition runs.
                    left = true;
                    return true;
                }
                state    = exitState;
                position = loop.position + 1;
                continue;
            }
            const ExecBranch *branch = branchAtStep(position);
            if (branch != nullptr && branch->head == position) {
                // The rows the path runs at the head (scope zero and the scopes of the paths the
                // walk is already on: a repetition's round or exit, an outer arm) happen before the
                // arms; the rows of one arm run on the state copy that arm starts from.
                if (!runRows(position, state, 1)) {
                    return false;
                }
                std::vector<uint8_t> chosen;
                bool haveChosen = false;
                for (uint32_t arm = 0; arm < branch->armCount; ++arm) {
                    std::vector<uint8_t> armState = state;
                    const uint32_t scope          = 1u + branch->armBegin + arm;
                    armPath.push_back(scope);
                    bool ok              = runRows(position, armState, 2);
                    bool armLeft         = false;
                    const uint32_t entry = branchArmEntries[branch->armBegin + arm];
                    const uint32_t tail  = branchArmTails[branch->armBegin + arm];
                    if (ok && entry < branch->merge) {
                        ok = self(
                            self,
                            entry,
                            std::min(tail, branch->merge - 1),
                            armState,
                            armLeft,
                            skipLoop);
                    }
                    if (ok && !armLeft) {
                        ok = runRows(branch->merge, armState, 1);
                    }
                    armPath.pop_back();
                    if (!ok) {
                        return false;
                    }
                    if (armLeft) {
                        // The arm ends the path (a `never` value in it): it never reaches the
                        // merge, so it has no state to compare there and the merge's rows do not
                        // run for it.
                        continue;
                    }
                    if (!haveChosen) {
                        chosen     = armState;
                        haveChosen = true;
                    } else if (armState != chosen) {
                        std::string differing;
                        for (size_t slot = 0; slot < chosen.size(); ++slot) {
                            if (chosen[slot] != armState[slot]) {
                                if (!differing.empty()) {
                                    differing += ", ";
                                }
                                differing += std::to_string(slot);
                            }
                        }
                        if (why.empty()) {
                            why = std::format(
                                "at {}: the arms of the branch disagree on slot(s) {}",
                                branch->merge,
                                differing);
                        }
                        return false;
                    }
                }
                if (!haveChosen) {
                    // Every arm ends the path: the branch's path leaves the frame.
                    left = true;
                    return true;
                }
                state    = chosen;
                position = branch->merge + 1;
                continue;
            }
            if (!runRows(position, state, 1)) {
                return false;
            }
            ++position;
        }
        return true;
    };
    bool left = false;
    if (end > 0 && !walk(walk, 0, end - 1, full, left, nullptr)) {
        answer.passed = false;
        answer.reason = why;
        return answer;
    }
    // §9.6: a slot several chains of a fork group read is read untouched by them; the row that
    // takes or gives back the reference stands where the group's chains meet, never inside one.
    for (const ExecPlan::ForkShared &shared : forkShared) {
        if (shared.loopIndex != UINT32_MAX || shared.region >= regions.size() ||
            shared.value >= dataIndexByRef.size()) {
            continue;
        }
        const gc_data_idx_t slot = dataIndexByRef[shared.value];
        if (slot == 0) {
            continue;
        }
        // The records the table answered by the arm's install at the merge are not the group's
        // chains' to hold, and the check asks the same question of them.
        if (forkRecordAnsweredByItsArm(*this, shared, end - 1)) {
            continue;
        }
        for (uint32_t c = 0; c < shared.chainCount; ++c) {
            const uint32_t chain = forkSharedChains[shared.chainBegin + c];
            if (chain >= regionChainHeadPlaces.size()) {
                continue;
            }
            const uint32_t last =
                std::min<uint32_t>(regionChainAfterPlaces[chain], static_cast<uint32_t>(end));
            for (const SlotRowSegment &segment : segments) {
                if (segment.position < regionChainHeadPlaces[chain] || segment.position >= last) {
                    continue;
                }
                for (uint32_t r = segment.begin; r < segment.end; ++r) {
                    const SlotRow &row = rows[r];
                    if ((row.kind == SlotRowKind::Move || row.kind == SlotRowKind::Drop) &&
                        row.from.kind == SlotHolderKind::FrameSlot && row.from.index == slot) {
                        answer.passed = false;
                        answer.reason = std::format(
                            "at {}: slot {} is shared by a fork group's chains and is taken inside "
                            "one of them",
                            segment.position,
                            slot);
                        return answer;
                    }
                }
            }
        }
    }
    // §9.5: with a path that ends by leaving the frame, the graph has no end to reach: the frame
    // is scanned where it leaves and what it holds there is given back then.
    if (!left) {
        for (size_t slot = 0; slot < full.size(); ++slot) {
            if (full[slot] != 0) {
                answer.passed = false;
                answer.reason = std::format("slot {} still full at the graph's end", slot);
                return answer;
            }
        }
        // The caller takes the graph's result, and the graph's end is where it is handed over:
        // a result held in a frame slot leaves with a Move into the return holder, a counted
        // constant is copied out of the constant pool. The frame being empty at the end says
        // nothing about this -- a result the table dropped from its slot with a Drop, or a
        // constant it never copied, leaves the return site unwritten and the frame just as empty.
        if (tailValueRef != kInvalidNodeRef && tailValueRef < graph.nodeCount() &&
            valueIsCounted(graph.view(), tailValueRef)) {
            const gc_node_ref_t tail = tailValueRef;
            const gc_data_idx_t slot = tail < dataIndexByRef.size() ? dataIndexByRef[tail] : 0;
            const bool constant      = graph.view().kindOf(tail) == camel::graph::NodeKind::Data;
            bool handed              = false;
            for (const SlotRow &row : rowSegment(topo.size(), 0, false)) {
                if (row.to.kind != SlotHolderKind::Return || row.to.index != 0) {
                    continue;
                }
                if (constant) {
                    handed = row.kind == SlotRowKind::Copy &&
                             row.from.kind == SlotHolderKind::Constant && row.from.index == tail;
                } else if (slot > 0) {
                    handed = row.kind == SlotRowKind::Move &&
                             row.from.kind == SlotHolderKind::FrameSlot && row.from.index == slot;
                } else {
                    handed = row.kind == SlotRowKind::Move || row.kind == SlotRowKind::Copy;
                }
                if (handed) {
                    break;
                }
            }
            if (!handed) {
                answer.passed = false;
                answer.reason = std::format(
                    "at {}: the graph's result is not handed to the return site",
                    topo.size());
                return answer;
            }
        }
    }
    // The uses the table has to answer for are the graph's: the value a node reads is one of its
    // data predecessors, and the slot that value lives in has to be the source of a row at the
    // node's position. The table's own Make and Read rows are not the word on this: a table that
    // left a read out is asked here against the graph that reads it. Structural nodes write their
    // own rows (a repetition's node, a branch's pick, a port, a gate), and a value a repetition's
    // rows hand on or a construction the plan elided is not the node's to read at its position.
    // The asks are about the values the table itself places: a slot some row fills (a Make, or a
    // Move or Copy into it) is the table's to hand to the reader. A port arrives full from the
    // frame, a repetition's state or item and a join's gate are placed by the construct that owns
    // them; when no row fills their slot the table has put nothing there for a reader to miss.
    std::vector<uint8_t> placed(static_cast<size_t>(widest) + 1, 0);
    for (const SlotRow &row : rows) {
        if (row.to.kind == SlotHolderKind::FrameSlot && row.to.index < placed.size()) {
            placed[row.to.index] = 1;
        }
    }
    for (size_t position = 0; position < topo.size(); ++position) {
        if (position >= step.size() || step[position] != ExecStep::Node ||
            (position < elidedAt.size() && elidedAt[position] != 0)) {
            continue;
        }
        const gc_node_ref_t node = topo[position];
        if (node >= graph.nodeCount()) {
            continue;
        }
        const camel::graph::NodeKind kind = graph.view().kindOf(node);
        if (kind != camel::graph::NodeKind::Oper && kind != camel::graph::NodeKind::Call &&
            kind != camel::graph::NodeKind::Bind) {
            continue;
        }
        bool loopHanded = false;
        for (const ExecLoop &loop : loops) {
            if ((loop.position < topo.size() && topo[loop.position] == node) ||
                loop.bodyResultNode == node || loop.elidedFillNode == node) {
                loopHanded = true;
                break;
            }
        }
        if (loopHanded) {
            continue;
        }
        for (const gc_node_ref_t value : dataPredecessorsReadAsValues(graph, node)) {
            if (value >= graph.nodeCount() || !valueIsCounted(graph.view(), value)) {
                continue;
            }
            const gc_data_idx_t slot = value < dataIndexByRef.size() ? dataIndexByRef[value] : 0;
            if (slot <= 0 || static_cast<size_t>(slot) >= placed.size() || placed[slot] == 0) {
                continue;
            }
            bool found = false;
            for (const SlotRowSegment &segment : segments) {
                if (segment.position != position) {
                    continue;
                }
                for (uint32_t r = segment.begin; r < segment.end; ++r) {
                    const SlotRow &row = rows[r];
                    if (row.from.kind != SlotHolderKind::FrameSlot || row.from.index != slot) {
                        continue;
                    }
                    // A Drop after the node and a Make's source are not the row the node reads:
                    // a Drop releases the slot and a Make builds from a scratch slot, so a table
                    // that left the read out and kept its Drop has given the reader nothing.
                    if (row.kind == SlotRowKind::Drop || row.kind == SlotRowKind::Make) {
                        continue;
                    }
                    found = true;
                    break;
                }
                if (found) {
                    break;
                }
            }
            if (!found) {
                answer.passed = false;
                answer.reason = std::format(
                    "at {}: the node reads slot {} and the table has no row for it",
                    position,
                    slot);
                return answer;
            }
        }
    }
    answer.passed = true;
    return answer;
}

} // namespace camel::runtime
