// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The static check of the slot table (camel/runtime/exec_plan.h, checkSlotOwnership).
 */

#include "camel/execute/slot_presence.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/node_operator.h"
#include "slot_rows_internal.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <map>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <vector>

namespace camel::runtime {

namespace {

/// The value whose slot holds a fork group's shared object where the group's chains meet. An arm
/// installs its result into the branch's slot at the merge, and the region that encloses the
/// branch reads the branch's value from then on: the record's value is followed through the
/// installs to the value the group's chains actually read. `kInvalidNodeRef` when an arm installs
/// the value where the group's chains meet: that install hands the reference on, so the group
/// lays no release of its own. The walk stops at an installed value that has no runtime slot -- a
/// zero or a negative data index, the latter a constant in the graph's static area -- and answers
/// the holder it had reached; the planner's copy of this walk reads the two cases the same way.
gc_node_ref_t forkSharedHolder(const ExecPlan &plan, const ExecPlan::ForkShared &shared) {
    if (plan.graph == nullptr || shared.value == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }
    const camel::graph::GraphView &view = plan.graph->view();
    gc_node_ref_t holder                = shared.value;
    for (size_t round = 0; round <= plan.branches.size(); ++round) {
        const ExecBranch *installing = nullptr;
        for (const ExecBranch &branch : plan.branches) {
            bool installs = false;
            for (const gc_node_ref_t result : view.armResultsOf(branch.pick)) {
                if (result == holder || valueBehindGates(*plan.graph, result) == holder) {
                    installs = true;
                    break;
                }
            }
            if (installs && (installing == nullptr || branch.merge < installing->merge)) {
                installing = &branch;
            }
        }
        if (installing == nullptr) {
            return holder;
        }
        if (installing->merge == shared.returnAt) {
            return kInvalidNodeRef;
        }
        if (installing->merge > shared.returnAt || installing->value == kInvalidNodeRef ||
            installing->value == holder ||
            (installing->value < plan.dataIndexByRef.size() &&
             plan.dataIndexByRef[installing->value] <= 0)) {
            return holder;
        }
        holder = installing->value;
    }
    return holder;
}

/// Whether a fork group's record of a value is answered by the branch arms that make or take it
/// instead of by the group's chains. An arm's install at the group's meeting place answers it: the
/// install hands the reference on, so a release there would ask the chains to hold a slot the row
/// empties (`forkSharedHolder` answers that case with no value). A formal or a capture that arrives
/// full and an arm takes in is answered too: the arms decide what the slot holds at the merge.
///
/// The check reads this from the plan itself: it is a fact of the plan's branches and slots, not
/// of the rows.
bool forkRecordAnsweredByItsArm(
    const ExecPlan &plan, const ExecPlan::ForkShared &shared, size_t count) {
    if (shared.value >= plan.topoIndexByRef.size()) {
        return false;
    }
    if (forkSharedHolder(plan, shared) == kInvalidNodeRef) {
        return true;
    }
    if (shared.returnAt == count) {
        return false;
    }
    bool atMerge = false;
    for (const ExecBranch &branch : plan.branches) {
        if (shared.returnAt == branch.merge) {
            atMerge = true;
            break;
        }
    }
    if (!atMerge) {
        return false;
    }
    const gc_node_ref_t holder = forkSharedHolder(plan, shared);
    const gc_data_idx_t slot =
        holder < plan.dataIndexByRef.size() ? plan.dataIndexByRef[holder] : 0;
    for (const gc_data_idx_t formalSlot : plan.slotFormalSlots) {
        if (formalSlot != slot) {
            continue;
        }
        // The arms answer a formal or capture only when one of their results is installed into
        // that slot at this merge. A formal the arms merely read keeps the value it arrived with,
        // so the group's chains hold the reference to the merge and the group lays its release
        // there, as it does for every other shared value.
        for (const ExecBranch &branch : plan.branches) {
            if (branch.merge != shared.returnAt || plan.graph == nullptr) {
                continue;
            }
            for (const gc_node_ref_t result : plan.graph->view().armResultsOf(branch.pick)) {
                if (result < plan.dataIndexByRef.size() &&
                    plan.dataIndexByRef[result] == formalSlot) {
                    return true;
                }
            }
        }
        return false;
    }
    return false;
}

/// The values a node reads before the rows of its position run: the operands an operator or a bind
/// reads, and the selector and the arm cases a pick reads to choose its arm (`refuseEmptyInputs`,
/// slot_exec.cpp; a pick's selector and case values are read where it stands, `selectBranchArm`).
/// The rest of a pick's inputs are the values its arms hand on: they are made where the arms run,
/// not where the pick stands. A gate forwards the value its first ordinary input holds and no
/// instruction reads that input at the gate's position (`positionValueAt`); it is a reader only
/// where a branch head runs the gate, the head reading the value to pick its arm. A loop, an each,
/// a join and a call hand their inputs to the driver, which the rows answer at the entries and the
/// space; their inputs are not read here.
template <typename Each>
void eachValueInputRead(const GCGraph &graph, gc_node_ref_t node, bool branchHead, Each each) {
    const camel::graph::NodeKind kind = graph.view().kindOf(node);
    const auto norm                   = graph.normInputsOf(node);
    if (kind == camel::graph::NodeKind::Gate) {
        if (branchHead && !norm.empty()) {
            each(norm.front());
        }
        return;
    }
    if (kind == camel::graph::NodeKind::Pick) {
        if (!norm.empty()) {
            each(norm.front());
        }
        for (const gc_node_ref_t input : graph.withInputsOf(node)) {
            each(input);
        }
        return;
    }
    if (kind != camel::graph::NodeKind::Oper && kind != camel::graph::NodeKind::Bind) {
        return;
    }
    for (const gc_node_ref_t input : norm) {
        each(input);
    }
    for (const gc_node_ref_t input : graph.withInputsOf(node)) {
        each(input);
    }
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
    // The frame slot a row reads its source out of: a frame slot of the frame, or a capture the
    // frame copied in from a slot outside it (a capture index above zero names that frame slot; a
    // capture of zero or below is the constant pool or the static area, which no frame slot holds;
    // slot_exec.cpp `readSource`). A row that reads a capture reads the slot the run reads, and
    // the check holds it to the same fullness as a plain frame-slot source.
    const auto readSlot = [](const SlotRef &ref) -> gc_data_idx_t {
        if (ref.kind == SlotHolderKind::FrameSlot) {
            return static_cast<gc_data_idx_t>(ref.index);
        }
        if (ref.kind == SlotHolderKind::Capture && static_cast<int32_t>(ref.index) > 0) {
            return static_cast<gc_data_idx_t>(static_cast<int32_t>(ref.index));
        }
        return 0;
    };
    gc_data_idx_t widest = 0;
    for (const SlotRow &row : rows) {
        widest = std::max(widest, readSlot(row.from));
        if (row.to.kind == SlotHolderKind::FrameSlot || row.to.kind == SlotHolderKind::Element) {
            widest = std::max(widest, static_cast<gc_data_idx_t>(row.to.index));
        }
    }
    for (const gc_data_idx_t slot : slotFormalSlots) {
        widest = std::max(widest, slot);
    }
    // The values the nodes read: an input slot no row names is still one the check must see at
    // the node's position (an empty record is a read before any fill), so the record covers the
    // slots the reads name as well.
    for (const gc_node_ref_t node : topo) {
        eachValueInputRead(graph, node, true, [&](gc_node_ref_t input) {
            if (input < dataIndexByRef.size()) {
                const gc_data_idx_t slot = dataIndexByRef[input];
                if (slot > 0) {
                    widest = std::max(widest, slot);
                }
            }
        });
    }
    std::vector<uint8_t> full(static_cast<size_t>(widest) + 1, 0);
    for (const gc_data_idx_t slot : slotFormalSlots) {
        full[slot] = 1;
    }
    // The slots a plain word has been written into: a `Word` row only asks that its
    // source slot was written and its target is a valid slot; a word is no reference, so it records
    // no fullness. The record is monotone: a slot once written stays written.
    std::vector<uint8_t> written(static_cast<size_t>(widest) + 1, 0);
    for (const gc_data_idx_t slot : slotFormalSlots) {
        written[slot] = 1;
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
        const auto holdsSlot = [&](gc_data_idx_t slot) {
            return static_cast<size_t>(slot) < state.size() && state[slot] != 0;
        };
        switch (row.kind) {
        case SlotRowKind::Read: {
            const gc_data_idx_t from = readSlot(row.from);
            if (from != 0 && !holdsSlot(from)) {
                return says(std::format("read of empty slot {}", from));
            }
            return true;
        }
        case SlotRowKind::Drop:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (!holds(row.from)) {
                    return says(std::format("drop of empty slot {}", row.from.index));
                }
                state[row.from.index] = 0;
            }
            return true;
        case SlotRowKind::Copy: {
            const gc_data_idx_t from = readSlot(row.from);
            if (from != 0 && !holdsSlot(from)) {
                return says(std::format("copy from empty slot {}", from));
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("copy into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
                written[row.to.index] = 1;
            }
            return true;
        }
        case SlotRowKind::Move: {
            const gc_data_idx_t from = readSlot(row.from);
            if (from != 0) {
                if (!holdsSlot(from)) {
                    return says(std::format("move from empty slot {}", from));
                }
                state[from] = 0;
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("move into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
                written[row.to.index] = 1;
            }
            return true;
        }
        case SlotRowKind::Make:
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return says(std::format("make into full slot {}", row.to.index));
                }
                state[row.to.index] = 1;
                written[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Word: {
            // A plain value's word: the check only asks that the source slot was
            // written and the target slot is valid; no fullness is recorded.
            const gc_data_idx_t from = readSlot(row.from);
            if (from != 0 && (static_cast<size_t>(from) >= state.size() || written[from] == 0)) {
                return says(std::format("word from unwritten slot {}", from));
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (row.to.index == 0 || row.to.index >= state.size()) {
                    return says(std::format("word into invalid slot {}", row.to.index));
                }
                written[row.to.index] = 1;
            } else if (row.to.kind == SlotHolderKind::Element) {
                if (row.to.index == 0 || row.to.index >= state.size()) {
                    return says(std::format("word into invalid element slot {}", row.to.index));
                }
            }
            return true;
        }
        case SlotRowKind::Unpack: {
            // One whole action: the tuple is full and every port is empty before it, and after it
            // the tuple is empty and every port full -- or, when the members are copied and the
            // tuple kept, the tuple stays full. A table with a half-unpacked tuple is refused here.
            const gc_data_idx_t from = readSlot(row.from);
            const bool fromSlot      = from != 0;
            if (fromSlot && !holdsSlot(from)) {
                return says(std::format("unpack of empty slot {}", from));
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
                state[from] = 0;
            }
            for (uint32_t port = 0; port < row.portCount; ++port) {
                const SlotRef &target = slotRowUnpackPorts[row.portsOffset + port];
                if (target.kind == SlotHolderKind::FrameSlot) {
                    state[target.index] = 1;
                    written[target.index] = 1;
                }
            }
            return true;
        }
        case SlotRowKind::Spread: {
            // One whole action: the run and the holder are full before it; the run's members become
            // the holder's elements and the holder keeps its own reference. The run's slot empties
            // unless the run is kept and each member copied.
            const gc_data_idx_t from = readSlot(row.from);
            const bool fromSlot      = from != 0;
            if (fromSlot && !holdsSlot(from)) {
                return says(std::format("spread of empty slot {}", from));
            }
            if (!holds(row.to)) {
                return says(std::format("spread into empty holder {}", row.to.index));
            }
            if (fromSlot && !row.unpackCopies) {
                state[from] = 0;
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
        const uint32_t scope = (mode == 2 || mode == 3 || !armPath.empty()) ? armPath.back() : 0u;
        // The node at its position reads its value inputs before the position's rows run; the
        // executor refuses a counted value whose slot holds no value there (`refuseEmptyInputs`).
        // The record says the slot is full when a row filled it and none cleared it since, so a
        // read of a slot the record has empty asks the table for the fill it left out. A moment of
        // a structure (mode 2) is before the node runs; a merge carries an arm's value in, a leave
        // ends the path, and an elided position does not run its node. The rows a path that takes
        // no round owns (mode 3) stand for no node of that path: the executor only runs the exit
        // scope's own rows there (`applySlotRowsOwnedAtPosition`), and no node runs before them.
        if (mode != 2 && mode != 3 && position < topo.size() && position < step.size()) {
            const ExecStep at = step[position];
            if ((at == ExecStep::Node || at == ExecStep::BranchHead) &&
                (position >= elidedAt.size() || elidedAt[position] == 0)) {
                const gc_node_ref_t node = topo[position];
                if (node < graph.nodeCount()) {
                    bool read = true;
                    eachValueInputRead(
                        graph,
                        node,
                        at == ExecStep::BranchHead,
                        [&](gc_node_ref_t input) {
                            if (!read || input >= dataIndexByRef.size()) {
                                return;
                            }
                            const gc_data_idx_t slot = dataIndexByRef[input];
                            if (slot <= 0 || static_cast<size_t>(slot) >= state.size()) {
                                return;
                            }
                            if (state[slot] != 0) {
                                return;
                            }
                            if (!slotHoldsNoValue(graph.view().typeOf(input), NullSlot)) {
                                return;
                            }
                            if (why.empty()) {
                                why = std::format(
                                    "at {}: node {} reads slot {} and the slot holds no value "
                                    "(kind "
                                    "{}, input {})",
                                    position,
                                    node,
                                    slot,
                                    static_cast<int>(graph.view().kindOf(node)),
                                    input);
                            }
                            read = false;
                        });
                    if (!read) {
                        return false;
                    }
                }
            }
        }
        // The node at the position writes its own value before the position's rows (a moment of a
        // structure, mode 2, is before the node runs): a plain word the node makes is written for
        // the Word rows that follow it. The record is the weak one Word asks for.
        if (mode != 2 && mode != 3 && position < topo.size()) {
            const gc_node_ref_t node = topo[position];
            if (node < dataIndexByRef.size()) {
                const gc_data_idx_t slot = dataIndexByRef[node];
                if (slot > 0 && static_cast<size_t>(slot) < written.size()) {
                    written[slot] = 1;
                }
            }
        }
        for (const SlotRow &row : rowSegment(position, scope, mode == 2 || mode == 3)) {
            if (mode == 3 && row.scope != scope) {
                continue; // a row every path through the position runs is no row of the stop's
            }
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
                // Every later round starts from the state the round before it left, and the
                // entry's rows ran once: the round's rows have to hold on that state as well, not
                // only on the entry's (where a slot a later round reads was filled).
                if (!roundLeft) {
                    std::vector<uint8_t> later = roundState;
                    bool laterLeft             = false;
                    armPath.push_back(roundScope);
                    ok = self(self, loop.begin, loop.position, later, laterLeft, &loop);
                    armPath.pop_back();
                    if (!ok) {
                        return false;
                    }
                    if (!laterLeft && later != roundState) {
                        if (why.empty()) {
                            why = std::format(
                                "at {}: a later round of the repetition does not leave the state "
                                "its round left",
                                loop.begin);
                        }
                        return false;
                    }
                }
                std::vector<uint8_t> exitState = entry;
                bool exitLeft                  = false;
                armPath.push_back(exitScope);
                if (ok) {
                    // The exit path walks the same walk: the condition's positions -- a
                    // repetition's first position when it has no condition -- are the path's
                    // own, a branch among them is walked as a branch and another repetition in
                    // them is not met. A LOOP's condition is the path's: the condition is
                    // evaluated and its test then decides whether a round is taken. An EACH's
                    // condition is the round's own: the element is taken before it runs, so a
                    // space with no element fails the test before it runs (see below). The
                    // test's position and the repetition's own position then run on the exit
                    // scope. A keyed each's positions before its test are the key region: a key
                    // region runs with the keys the rounds group, so the path that takes no
                    // round runs none of its rows or nodes.
                    if (loop.keyed) {
                        // The test's rows (run below) are the path's own.
                    } else if (
                        loop.join != ExecLoop::Join::Loop && loop.hasCond &&
                        loop.testAt > loop.begin) {
                        // An EACH's condition is the round's own: the test takes the round's
                        // element before the condition's positions run, and a space with no element
                        // left fails the test before they run. The path that takes no round runs
                        // none of their nodes and so none of their reads; the rows the exit scope
                        // itself owns at those positions -- the only ones the stop runs
                        // (`applySlotRowsOwnedAtPosition`) -- still run.
                        for (uint32_t at = loop.begin; ok && at < loop.testAt; ++at) {
                            ok = runRows(at, exitState, 3);
                        }
                    } else if (loop.testAt > loop.begin) {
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
        // The records the table answered by the arm's install at the merge are not the group's
        // chains' to hold, and the check asks the same question of them.
        if (forkRecordAnsweredByItsArm(*this, shared, end - 1)) {
            continue;
        }
        const gc_node_ref_t holder = forkSharedHolder(*this, shared);
        const gc_data_idx_t slot   = holder < dataIndexByRef.size() ? dataIndexByRef[holder] : 0;
        if (slot <= 0) {
            continue; // no frame slot: a static value is the graph's and no chain holds it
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
                        readSlot(row.from) == slot) {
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

namespace {

const char *slotHolderClass(ExecPlan::SlotHolderKind kind) {
    switch (kind) {
    case ExecPlan::SlotHolderKind::CalleeFormal:
        return "formal";
    case ExecPlan::SlotHolderKind::Capture:
        return "capture";
    case ExecPlan::SlotHolderKind::Operator:
        return "operator";
    case ExecPlan::SlotHolderKind::Return:
        return "return";
    case ExecPlan::SlotHolderKind::Aggregate:
        return "member";
    case ExecPlan::SlotHolderKind::Element:
        return "element";
    default:
        return nullptr;
    }
}

} // namespace

ExecPlan::SlotAudit ExecPlan::auditSlotTable(const GCGraph &graph) const {
    SlotAudit answer;
    if (!slotRowRefusal.empty()) {
        answer.checked = false;
        answer.reason  = slotRowRefusal;
        return answer;
    }
    answer.checked                              = true;
    const std::vector<SlotRow> &rows            = slotRows;
    const std::vector<SlotRowSegment> &segments = slotRowSegments;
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
    std::vector<uint8_t> initialFull(static_cast<size_t>(widest) + 1, 0);
    std::vector<uint8_t> initialWritten(static_cast<size_t>(widest) + 1, 0);
    for (const gc_data_idx_t slot : slotFormalSlots) {
        initialFull[slot]    = 1;
        initialWritten[slot] = 1;
    }

    // ---- The edge classes of the table, read from the rows alone. ----
    std::set<std::string> classes;
    const auto loopScope = [&](size_t loopIndex, uint32_t which) {
        return 1u + static_cast<uint32_t>(branchArmEntries.size()) +
               3u * static_cast<uint32_t>(loopIndex) + which;
    };
    std::vector<std::pair<size_t, uint32_t>> loopExits;
    for (size_t i = 0; i < loops.size(); ++i) {
        if (loops[i].guard) {
            continue;
        }
        loopExits.push_back({loops[i].position, loopScope(i, 2)});
    }
    const auto familyOf = [&](size_t position, uint32_t scope, SlotHolderKind kind) -> std::string {
        const char *base = slotHolderClass(kind);
        if (base == nullptr) {
            return {};
        }
        if (kind == SlotHolderKind::Aggregate) {
            for (const auto &[p, s] : loopExits) {
                if (p == position && s == scope) {
                    return "loop-member";
                }
            }
        }
        return base;
    };
    // A target is the holder some row installs into (not a frame slot, a constant or a source-only
    // capture): keyed by the position whose rows write it, the holder kind and the index.
    using Target = std::tuple<size_t, uint32_t, uint32_t>;           // position, kind, index
    using Placed = std::tuple<size_t, uint32_t, uint32_t, uint32_t>; // + scope
    std::map<Target, size_t> writtenAt;
    std::map<Placed, size_t> writtenInScope;
    for (const SlotRowSegment &segment : segments) {
        for (uint32_t r = segment.begin; r < segment.end; ++r) {
            const SlotRow &row = rows[r];
            const auto note    = [&](const SlotRef &to) {
                if (slotHolderClass(to.kind) == nullptr) {
                    return;
                }
                ++writtenAt[Target{segment.position, static_cast<uint32_t>(to.kind), to.index}];
                ++writtenInScope[Placed{
                    segment.position,
                    segment.scope,
                    static_cast<uint32_t>(to.kind),
                    to.index}];
            };
            switch (row.kind) {
            case SlotRowKind::Copy:
            case SlotRowKind::Move:
            case SlotRowKind::Word:
            case SlotRowKind::Make:
            case SlotRowKind::Spread:
                note(row.to);
                break;
            case SlotRowKind::Unpack:
                for (uint32_t port = 0; port < row.portCount; ++port) {
                    note(slotRowUnpackPorts[row.portsOffset + port]);
                }
                break;
            default:
                break;
            }
        }
    }
    for (const auto &[key, count] : writtenInScope) {
        if (count > 1) {
            const auto &[position, scope, kind, index] = key;
            const std::string family = familyOf(position, scope, static_cast<SlotHolderKind>(kind));
            if (!family.empty()) {
                classes.insert("duplicate:" + family);
            }
        }
    }
    // The rows the table owes each edge: a call's formals, a construction's and a bind's aggregate
    // members, a loop value's members and its round unpack, an in-place operand's install, the
    // return at the graph's end. Each target is written by exactly one row.
    std::map<Target, std::string> expected;
    const auto expect =
        [&](size_t position, SlotHolderKind kind, uint32_t index, const std::string &family) {
            expected.emplace(Target{position, static_cast<uint32_t>(kind), index}, family);
        };
    const std::vector<uint8_t> placedSlot = [&] {
        std::vector<uint8_t> placed(static_cast<size_t>(widest) + 1, 0);
        for (const SlotRow &row : rows) {
            if (row.to.kind == SlotHolderKind::FrameSlot && row.to.index < placed.size()) {
                placed[row.to.index] = 1;
            }
        }
        return placed;
    }();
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
        if (kind == camel::graph::NodeKind::Call || kind == camel::graph::NodeKind::Func) {
            const auto norm    = graph.normInputsOf(node);
            const auto with    = graph.withInputsOf(node);
            const size_t arity = norm.size() + (kind == camel::graph::NodeKind::Call
                                                    ? (with.empty() ? size_t{0} : with.size() - 1)
                                                    : with.size());
            for (size_t ordinal = 0; ordinal < arity; ++ordinal) {
                expect(
                    position,
                    SlotHolderKind::CalleeFormal,
                    static_cast<uint32_t>(ordinal),
                    "formal");
            }
        } else if (kind == camel::graph::NodeKind::Bind) {
            uint32_t ordinal = 0;
            for (const gc_node_ref_t pred : graph.normInputsOf(node)) {
                if (pred < graph.nodeCount() && valueIsCounted(graph.view(), pred)) {
                    expect(position, SlotHolderKind::Aggregate, ordinal, "member");
                }
                ++ordinal;
            }
            for (const gc_node_ref_t pred : graph.withInputsOf(node)) {
                if (pred < graph.nodeCount() && valueIsCounted(graph.view(), pred)) {
                    expect(position, SlotHolderKind::Aggregate, ordinal, "member");
                }
                ++ordinal;
            }
        } else if (
            kind == camel::graph::NodeKind::Oper &&
            nodeOperatorOf(graph, node) == NodeOperator::Fill) {
            const auto payload = runtime::fillPayloadOf(graph, node);
            if (payload.has_value()) {
                const auto norm = graph.normInputsOf(node);
                size_t k        = 0;
                for (size_t at1 = 1; at1 < norm.size(); ++at1) {
                    if (norm[at1] < graph.nodeCount() && valueIsCounted(graph.view(), norm[at1])) {
                        expect(position, SlotHolderKind::Aggregate, payload->slotOf(k), "member");
                    }
                    ++k;
                }
            }
        }
        if (kind == camel::graph::NodeKind::Oper && position < refTransfersOperandAt.size() &&
            refTransfersOperandAt[position] != 0 &&
            !(position < storageReuseAt.size() && storageReuseAt[position] == StorageReuse::Copy)) {
            expect(position, SlotHolderKind::Operator, node, "operator");
        }
    }
    if (tailValueRef != kInvalidNodeRef && tailValueRef < graph.nodeCount() &&
        valueIsCounted(graph.view(), tailValueRef)) {
        expect(topo.size(), SlotHolderKind::Return, 0, "return");
    }
    std::string staticWhy;
    const auto noteWhy = [&](std::string text) {
        if (staticWhy.empty()) {
            staticWhy = std::move(text);
        }
    };
    for (size_t i = 0; i < loops.size(); ++i) {
        const ExecLoop &loop = loops[i];
        if (loop.guard || loop.position >= topo.size() || loop.delivers ||
            loop.join != ExecLoop::Join::Loop) {
            continue;
        }
        const uint32_t exitScope  = loopScope(i, 2);
        const uint32_t roundScope = loopScope(i, 1);
        const bool components     = loop.stateComponents;
        const bool collects       = loop.collectionCount != 0;
        // The shapes the emission reads a repetition's value by: a collecting repetition (the
        // state's ports and the arrays into the value's members at its position), a repetition
        // whose state is its body's own components (the same members at its position), and a
        // repetition of several plain state values with no collection (a state tuple the entry
        // makes with its members and the round unpacks at the test).
        const bool plainState = !components && !collects && loop.stateCount > 1;
        const bool arrayOnly =
            collects && !components && loop.stateCount == 0 && loop.collectionSlotList.empty();
        if ((components || collects || plainState) && loop.valueType != nullptr) {
            for (size_t j = 0; j < loop.stateCount && j < loop.valueType->size(); ++j) {
                const camel::core::type::Type *memberType = loop.valueType->typeAt(j);
                if (memberType != nullptr && memberType->isGCTraced()) {
                    expect(
                        plainState ? loop.begin : loop.position,
                        SlotHolderKind::Aggregate,
                        static_cast<uint32_t>(j),
                        "loop-member");
                }
            }
        }
        if (collects && !arrayOnly) {
            for (size_t c = 0; c < loop.collectionCount; ++c) {
                expect(
                    loop.position,
                    SlotHolderKind::Aggregate,
                    static_cast<uint32_t>(loop.stateCount + c),
                    "loop-member");
            }
        }
        const uint32_t unpackAt =
            components || arrayOnly ? UINT32_MAX : (collects ? loop.position : loop.testAt);
        // A repetition of plain state words unpacks its state tuple at its test; one that
        // collects unpacks its round result at its position when it has state ports to fill. A
        // collection with no state at all installs each round's value into the arrays directly.
        const bool expectsUnpack =
            unpackAt != UINT32_MAX && (plainState || (collects && loop.stateCount > 0));
        if (expectsUnpack) {
            size_t unpackRows = 0;
            for (const SlotRowSegment &segment : segments) {
                if (segment.position != unpackAt || segment.scope != roundScope) {
                    continue;
                }
                for (uint32_t r = segment.begin; r < segment.end; ++r) {
                    if (rows[r].kind == SlotRowKind::Unpack) {
                        ++unpackRows;
                    }
                }
            }
            if (unpackRows == 0) {
                classes.insert("missing:unpack");
                noteWhy(
                    std::format(
                        "at {}: a repetition (state {} collections {} cond {} components {}) has "
                        "no "
                        "unpack row at {}",
                        loop.position,
                        loop.stateCount,
                        loop.collectionCount,
                        loop.hasCond ? 1 : 0,
                        components ? 1 : 0,
                        unpackAt));
            } else if (unpackRows > 1) {
                classes.insert("duplicate:unpack");
            }
        }
        (void)exitScope;
    }
    for (const auto &[key, family] : expected) {
        const auto &[position, kind, index] = key;
        const auto found                    = writtenAt.find(key);
        if (found == writtenAt.end()) {
            classes.insert("missing:" + family);
        }
    }
    (void)placedSlot;

    // ---- The path walk, over the counted slots and the plain words alike. ----
    std::string firstClass;
    std::string why;
    const auto fail = [&](const std::string &cls, std::string text) {
        if (firstClass.empty()) {
            firstClass = cls;
            why        = std::move(text);
        }
        return false;
    };
    // The slot each node reads as a value at its position: counted ones must be full, plain ones
    // must have been written on the path before the node runs.
    std::vector<std::vector<std::pair<gc_data_idx_t, uint8_t>>> readsAt(topo.size());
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
            if (value >= graph.nodeCount()) {
                continue;
            }
            const gc_data_idx_t slot = value < dataIndexByRef.size() ? dataIndexByRef[value] : 0;
            if (slot <= 0 || static_cast<size_t>(slot) >= initialFull.size()) {
                continue;
            }
            const bool counted = valueIsCounted(graph.view(), value);
            if (counted && !placedSlot[slot] && !initialWritten[slot]) {
                continue;
            }
            readsAt[position].push_back({slot, counted ? uint8_t{1} : uint8_t{0}});
        }
    }
    const auto applyRow = [&](const SlotRow &row,
                              std::vector<uint8_t> &state,
                              std::vector<uint8_t> &written,
                              size_t position) {
        const auto holds = [&](const SlotRef &r) {
            return r.index < state.size() && state[r.index] != 0;
        };
        switch (row.kind) {
        case SlotRowKind::Read:
            if (row.from.kind == SlotHolderKind::FrameSlot && !holds(row.from)) {
                return fail(
                    "read-empty",
                    std::format("at {}: read of empty slot {}", position, row.from.index));
            }
            return true;
        case SlotRowKind::Drop:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (!holds(row.from)) {
                    return fail(
                        "drop-empty",
                        std::format("at {}: drop of empty slot {}", position, row.from.index));
                }
                state[row.from.index] = 0;
            }
            return true;
        case SlotRowKind::Copy:
            if (row.from.kind == SlotHolderKind::FrameSlot && !holds(row.from)) {
                return fail(
                    "copy-from-empty",
                    std::format("at {}: copy from empty slot {}", position, row.from.index));
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return fail(
                        "copy-into-full",
                        std::format("at {}: copy into full slot {}", position, row.to.index));
                }
                state[row.to.index]   = 1;
                written[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Move:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (!holds(row.from)) {
                    return fail(
                        "move-from-empty",
                        std::format("at {}: move from empty slot {}", position, row.from.index));
                }
                state[row.from.index] = 0;
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return fail(
                        "move-into-full",
                        std::format("at {}: move into full slot {}", position, row.to.index));
                }
                state[row.to.index]   = 1;
                written[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Make:
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (!row.to.index || row.to.index >= state.size() || state[row.to.index] != 0) {
                    return fail(
                        "make-into-full",
                        std::format("at {}: make into full slot {}", position, row.to.index));
                }
                state[row.to.index]   = 1;
                written[row.to.index] = 1;
            }
            return true;
        case SlotRowKind::Word:
            if (row.from.kind == SlotHolderKind::FrameSlot) {
                if (row.from.index == 0 || row.from.index >= state.size() ||
                    written[row.from.index] == 0) {
                    return fail(
                        "word-from-unwritten",
                        std::format(
                            "at {}: word from unwritten slot {}",
                            position,
                            row.from.index));
                }
            }
            if (row.to.kind == SlotHolderKind::FrameSlot) {
                if (row.to.index == 0 || row.to.index >= state.size()) {
                    return fail(
                        "word-into-invalid",
                        std::format("at {}: word into invalid slot {}", position, row.to.index));
                }
                written[row.to.index] = 1;
            } else if (row.to.kind == SlotHolderKind::Element) {
                if (row.to.index == 0 || row.to.index >= state.size()) {
                    return fail(
                        "word-into-invalid-element",
                        std::format(
                            "at {}: word into invalid element slot {}",
                            position,
                            row.to.index));
                }
            }
            return true;
        case SlotRowKind::Unpack: {
            const bool fromSlot = row.from.kind == SlotHolderKind::FrameSlot;
            if (fromSlot && !holds(row.from)) {
                return fail(
                    "unpack-from-empty",
                    std::format("at {}: unpack of empty slot {}", position, row.from.index));
            }
            for (uint32_t port = 0; port < row.portCount; ++port) {
                const SlotRef &target = slotRowUnpackPorts[row.portsOffset + port];
                if (target.kind == SlotHolderKind::FrameSlot &&
                    (target.index == 0 || target.index >= state.size() ||
                     state[target.index] != 0)) {
                    return fail(
                        "unpack-into-full",
                        std::format("at {}: unpack into full slot {}", position, target.index));
                }
            }
            if (fromSlot && !row.unpackCopies) {
                state[row.from.index] = 0;
            }
            for (uint32_t port = 0; port < row.portCount; ++port) {
                const SlotRef &target = slotRowUnpackPorts[row.portsOffset + port];
                if (target.kind == SlotHolderKind::FrameSlot) {
                    state[target.index]   = 1;
                    written[target.index] = 1;
                }
            }
            return true;
        }
        case SlotRowKind::Spread: {
            const bool fromSlot = row.from.kind == SlotHolderKind::FrameSlot;
            if (fromSlot && !holds(row.from)) {
                return fail(
                    "spread-from-empty",
                    std::format("at {}: spread of empty slot {}", position, row.from.index));
            }
            if (!holds(row.to)) {
                return fail(
                    "spread-into-empty",
                    std::format("at {}: spread into empty holder {}", position, row.to.index));
            }
            if (fromSlot && !row.unpackCopies) {
                state[row.from.index] = 0;
            }
            return true;
        }
        }
        return true;
    };
    const size_t end = topo.size() + 1;
    std::vector<uint32_t> armPath;
    // The condition's positions on the exit path: the nodes there read the element and state
    // ports the round's rows bind, and the path that takes no round runs none of them, so what
    // those nodes read is the round path's question and not this path's.
    int exitHeadSkip   = 0;
    const auto runRows = [&](size_t position,
                             std::vector<uint8_t> &state,
                             std::vector<uint8_t> &written,
                             int mode) {
        const uint32_t scope = (mode == 2 || !armPath.empty()) ? armPath.back() : 0u;
        if (mode != 2 && position < topo.size()) {
            if (exitHeadSkip == 0) {
                for (const auto &[slot, counted] : readsAt[position]) {
                    if (counted != 0) {
                        if (state[slot] == 0) {
                            return fail(
                                "counted-read-empty",
                                std::format(
                                    "at {}: the node reads slot {} after the table gave it back",
                                    position,
                                    slot));
                        }
                    } else if (written[slot] == 0) {
                        return fail(
                            "read-unwritten-plain",
                            std::format(
                                "at {}: the node reads plain slot {} before any row wrote it",
                                position,
                                slot));
                    }
                }
            }
            const gc_node_ref_t node = topo[position];
            if (node < dataIndexByRef.size()) {
                const gc_data_idx_t slot = dataIndexByRef[node];
                if (slot > 0 && static_cast<size_t>(slot) < written.size()) {
                    written[slot] = 1;
                }
            }
        }
        for (const SlotRow &row : rowSegment(position, scope, mode == 2)) {
            if (!applyRow(row, state, written, position)) {
                return false;
            }
        }
        return true;
    };
    const auto walk = [&](auto &&self,
                          size_t from,
                          size_t to,
                          std::vector<uint8_t> &state,
                          std::vector<uint8_t> &written,
                          bool &left,
                          const ExecLoop *skipLoop) -> bool {
        left = false;
        if (from > to) {
            return true;
        }
        for (size_t position = from; position <= to;) {
            if (position < step.size() && step[position] == ExecStep::Leave) {
                if (!runRows(position, state, written, 1)) {
                    return false;
                }
                left = true;
                return true;
            }
            const ExecLoop *loopHere = nullptr;
            for (const ExecLoop &loop : loops) {
                if (&loop == skipLoop || loop.guard) {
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
                const uint32_t roundScope         = entryScope + 1u;
                const uint32_t exitScope          = roundScope + 1u;
                std::vector<uint8_t> entry        = state;
                std::vector<uint8_t> entryWritten = written;
                bool ok                           = true;
                armPath.push_back(entryScope);
                ok = runRows(loop.begin, entry, entryWritten, 2);
                armPath.pop_back();
                if (!ok) {
                    return false;
                }
                std::vector<uint8_t> roundState   = entry;
                std::vector<uint8_t> roundWritten = entryWritten;
                bool roundLeft                    = false;
                armPath.push_back(roundScope);
                if (ok) {
                    ok = self(
                        self,
                        loop.begin,
                        loop.position,
                        roundState,
                        roundWritten,
                        roundLeft,
                        &loop);
                }
                armPath.pop_back();
                if (!ok) {
                    return false;
                }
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
                    return fail(
                        "round-state-disagree",
                        std::format(
                            "at {}: a round of the repetition disagrees with its round entry on "
                            "slot(s) {}",
                            loop.begin,
                            differing));
                }
                std::vector<uint8_t> exitState   = entry;
                std::vector<uint8_t> exitWritten = entryWritten;
                bool exitLeft                    = false;
                // The exit path walks the same walk: the condition's positions -- a repetition's
                // first position when it has no condition -- are the path's own, a branch among
                // them is walked as a branch and another repetition in them is not met. The
                // test's position and the repetition's own position run on the exit scope. The
                // condition's nodes read the element and state ports its round's rows bind, so
                // their reads belong to the round path.
                ++exitHeadSkip;
                if (ok) {
                    armPath.push_back(exitScope);
                    if (loop.testAt > loop.begin) {
                        ok = self(
                            self,
                            loop.begin,
                            loop.testAt - 1,
                            exitState,
                            exitWritten,
                            exitLeft,
                            &loop);
                    } else {
                        ok = runRows(loop.begin, exitState, exitWritten, 1);
                    }
                    armPath.pop_back();
                }
                --exitHeadSkip;
                if (ok && !exitLeft && loop.testAt > loop.begin) {
                    armPath.push_back(exitScope);
                    ok = runRows(loop.testAt, exitState, exitWritten, 1);
                    armPath.pop_back();
                }
                if (ok && !exitLeft) {
                    armPath.push_back(exitScope);
                    ok = runRows(loop.position, exitState, exitWritten, 1);
                    armPath.pop_back();
                }
                if (!ok) {
                    return false;
                }
                if (exitLeft) {
                    left = true;
                    return true;
                }
                state    = exitState;
                written  = exitWritten;
                position = loop.position + 1;
                continue;
            }
            const ExecBranch *branch = branchAtStep(position);
            if (branch != nullptr && branch->head == position) {
                if (!runRows(position, state, written, 1)) {
                    return false;
                }
                std::vector<uint8_t> chosen;
                std::vector<uint8_t> chosenWritten;
                bool haveChosen = false;
                for (uint32_t arm = 0; arm < branch->armCount; ++arm) {
                    std::vector<uint8_t> armState   = state;
                    std::vector<uint8_t> armWritten = written;
                    const uint32_t scope            = 1u + branch->armBegin + arm;
                    armPath.push_back(scope);
                    bool ok              = runRows(position, armState, armWritten, 2);
                    bool armLeft         = false;
                    const uint32_t entry = branchArmEntries[branch->armBegin + arm];
                    const uint32_t tail  = branchArmTails[branch->armBegin + arm];
                    if (ok && entry < branch->merge) {
                        ok = self(
                            self,
                            entry,
                            std::min(tail, branch->merge - 1),
                            armState,
                            armWritten,
                            armLeft,
                            skipLoop);
                    }
                    if (ok && !armLeft) {
                        ok = runRows(branch->merge, armState, armWritten, 1);
                    }
                    armPath.pop_back();
                    if (!ok) {
                        return false;
                    }
                    if (armLeft) {
                        continue;
                    }
                    if (!haveChosen) {
                        chosen        = armState;
                        chosenWritten = armWritten;
                        haveChosen    = true;
                    } else {
                        if (armState != chosen) {
                            std::string differing;
                            for (size_t slot = 0; slot < chosen.size(); ++slot) {
                                if (chosen[slot] != armState[slot]) {
                                    if (!differing.empty()) {
                                        differing += ", ";
                                    }
                                    differing += std::to_string(slot);
                                }
                            }
                            return fail(
                                "arm-state-disagree",
                                std::format(
                                    "at {}: the arms of the branch disagree on slot(s) {}",
                                    branch->merge,
                                    differing));
                        }
                        for (size_t slot = 0; slot < chosenWritten.size(); ++slot) {
                            chosenWritten[slot] =
                                (chosenWritten[slot] != 0 && armWritten[slot] != 0) ? uint8_t{1}
                                                                                    : uint8_t{0};
                        }
                    }
                }
                if (!haveChosen) {
                    left = true;
                    return true;
                }
                state    = chosen;
                written  = chosenWritten;
                position = branch->merge + 1;
                continue;
            }
            if (!runRows(position, state, written, 1)) {
                return false;
            }
            ++position;
        }
        return true;
    };
    bool left                        = false;
    std::vector<uint8_t> walkFull    = initialFull;
    std::vector<uint8_t> walkWritten = initialWritten;
    if (end > 0 && !walk(walk, 0, end - 1, walkFull, walkWritten, left, nullptr)) {
        classes.insert(firstClass);
        answer.reason = why;
    } else {
        for (const ExecPlan::ForkShared &shared : forkShared) {
            if (shared.loopIndex != UINT32_MAX || shared.region >= regions.size() ||
                shared.value >= dataIndexByRef.size()) {
                continue;
            }
            if (forkRecordAnsweredByItsArm(*this, shared, end - 1)) {
                continue;
            }
            const gc_node_ref_t holder = forkSharedHolder(*this, shared);
            const gc_data_idx_t slot = holder < dataIndexByRef.size() ? dataIndexByRef[holder] : 0;
            if (slot == 0) {
                continue;
            }
            bool taken = false;
            for (uint32_t c = 0; c < shared.chainCount && !taken; ++c) {
                const uint32_t chain = forkSharedChains[shared.chainBegin + c];
                if (chain >= regionChainHeadPlaces.size()) {
                    continue;
                }
                const uint32_t last =
                    std::min<uint32_t>(regionChainAfterPlaces[chain], static_cast<uint32_t>(end));
                for (const SlotRowSegment &segment : segments) {
                    if (segment.position < regionChainHeadPlaces[chain] ||
                        segment.position >= last) {
                        continue;
                    }
                    for (uint32_t r = segment.begin; r < segment.end; ++r) {
                        const SlotRow &row = rows[r];
                        if ((row.kind == SlotRowKind::Move || row.kind == SlotRowKind::Drop) &&
                            row.from.kind == SlotHolderKind::FrameSlot && row.from.index == slot) {
                            classes.insert("fork-shared-taken");
                            answer.reason = std::format(
                                "at {}: slot {} is shared by a fork group's chains and is taken "
                                "inside one of them",
                                segment.position,
                                slot);
                            taken = true;
                            break;
                        }
                    }
                    if (taken) {
                        break;
                    }
                }
            }
        }
        if (!left) {
            for (size_t slot = 0; slot < walkFull.size(); ++slot) {
                if (walkFull[slot] != 0) {
                    classes.insert("still-full-at-end");
                    answer.reason = std::format("slot {} still full at the graph's end", slot);
                    break;
                }
            }
            if (tailValueRef != kInvalidNodeRef && tailValueRef < graph.nodeCount() &&
                valueIsCounted(graph.view(), tailValueRef)) {
                const gc_node_ref_t tail = tailValueRef;
                const gc_data_idx_t slot = tail < dataIndexByRef.size() ? dataIndexByRef[tail] : 0;
                const bool constant = graph.view().kindOf(tail) == camel::graph::NodeKind::Data;
                bool handed         = false;
                for (const SlotRow &row : rowSegment(topo.size(), 0, false)) {
                    if (row.to.kind != SlotHolderKind::Return || row.to.index != 0) {
                        continue;
                    }
                    if (constant) {
                        handed = row.kind == SlotRowKind::Copy &&
                                 row.from.kind == SlotHolderKind::Constant &&
                                 row.from.index == tail;
                    } else if (slot > 0) {
                        handed = row.kind == SlotRowKind::Move &&
                                 row.from.kind == SlotHolderKind::FrameSlot &&
                                 row.from.index == slot;
                    } else {
                        handed = row.kind == SlotRowKind::Move || row.kind == SlotRowKind::Copy;
                    }
                    if (handed) {
                        break;
                    }
                }
                if (!handed) {
                    classes.insert("result-not-handed");
                    answer.reason = std::format(
                        "at {}: the graph's result is not handed to the return site",
                        topo.size());
                }
            }
        }
        // The node reads the table has to answer for: a counted value whose slot the table places
        // is read at a row of the node's position (the check above asks the same question).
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
                const gc_data_idx_t slot =
                    value < dataIndexByRef.size() ? dataIndexByRef[value] : 0;
                if (slot <= 0 || static_cast<size_t>(slot) >= placedSlot.size() ||
                    placedSlot[slot] == 0) {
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
                    classes.insert("node-read-no-row");
                    answer.reason = std::format(
                        "at {}: the node reads slot {} and the table has no row for it",
                        position,
                        slot);
                }
            }
        }
    }
    if (answer.reason.empty()) {
        answer.reason = staticWhy;
    }
    answer.classes.assign(classes.begin(), classes.end());
    return answer;
}

} // namespace camel::runtime
