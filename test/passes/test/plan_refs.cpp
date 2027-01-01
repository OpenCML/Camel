// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The plan's answer to "which references come back, and where" (camel/runtime/exec_plan.h, "The
 * references that come back"), printed so that it is a reading and not an intention. No back end
 * reads the plan's table yet, so nothing else in the tree can show it is right; this pass is what
 * makes a change to it visible.
 *
 * One line per graph, which is the balance:
 *   PLAN_REFS <graph> produced <n> copies <n> give-backs <n> kept <n> handoffs <n> incoming <n>
 *     ... tail <ref> ... tail-kind <KIND> balanced yes|no
 * then one line per value that is made, arrives as a formal, or is read from outside:
 *   PLAN_REFS <graph> at <position> value <ref> kind <KIND> copies <n> kept <0|1> uses <n>
 * and one line per reference that comes back: `give` at the position of the value's last use (or
 * at its own producing position when nothing reads it). A handoff moves a reference into a call's
 * formal without changing the count and counts as a use of the value.
 *   PLAN_REFS <graph> at <position> give <ref> x<n>
 *
 * Route 4's column and the entries the same walk lays out are printed beside them, under their own
 * prefixes so that a reader (and the entries below) can tell the two readings apart:
 *   PLAN_LAST_USE <graph> at <position> value <ref> last-use <position|none>
 *   PLAN_REF_ENTRIES <graph> at <position> retain <ref> x<n>
 *   PLAN_REF_ENTRIES <graph> at <position> give <ref> x<n>
 *   PLAN_REF_ENTRIES <graph> at <position> handoff <ref> x<n>
 *   PLAN_REF_ENTRIES <graph> entry give <ref> x<n>
 *   PLAN_REF_ENTRIES <graph> retains <n> give-backs <n> handoffs <n> incoming <n> kept <n>
 *     ... balanced yes|no
 * `entry give` is the give-back of a formal nothing reads: its port has no position in the walk, so
 * the row runs at the call entry and is printed at the entry rather than at a position.
 * `last-use none` is an answer and not a gap: nothing reads that value, so its producing reference
 * comes back at its own position. The entries are the schedule one row per thing to do -- the holds
 * a producing node's output takes (`retain`), the references that come back (`give`) and the
 * references a call moves into a formal (`handoff`) -- and their balance is
 * `produced + incoming + retains == give-backs + handoffs + kept`, recomputed here from the rows
 * themselves.
 *
 * The marked operators are asked one question of their own, because they are the one kind of node
 * whose elements are called by an operator rather than by the plan's own shape:
 *   PLAN_REF_MARKED <graph> at <position> node <ref> gives <n>
 *   PLAN_REF_MARKED <graph> marked <n> with-give <n>
 * `gives` is how many references the plan says come back at that position, `with-give` how many of
 * the graph's marked positions have at least one. A position with `gives 0` is an answer: an
 * operator over integers has nothing to give back. What the line is for is a position that *does*
 * carry a row -- a `foreach` whose closure names a `state::Ref` -- because that is a counted
 * reference a back end can be caught being short.
 *
 * `produced` is the number of values the plan counts (ports and nodes that only forward a value are
 * not among them), `copies` the references beyond each value's own, `give-backs` the references
 * that come back when a use ends, `handoffs` the references a call moves into a formal without a
 * count, `incoming` the values a graph's formals arrive owning, and `kept` the values whose
 * producing reference does not come back inside the graph -- the program keeps it (the graph's
 * result), or a loop reads it again after the round that read it, so the round's give-back cannot
 * be placed at the use (exec_plan.cpp, `repeatsWithoutMakingIt`). The columns balance as
 * `produced + copies + incoming == give-backs + handoffs + kept`, and `balanced` is that
 * arithmetic recomputed here from the numbers the plan reports, not from the plan's own answer.
 *
 * A graph whose plan is empty prints only its summary line: a pass with nothing to say says it.
 */

#include "camel/passes/test/plan_refs.h"

#include <string>
#include <string_view>
#include <unordered_map>

#include "camel/core/operator_table.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/program.h"
#include "camel/graph/oper_shape.h"

const Function *PlanRefsTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::runtime;
    // The pass is the sweep: it reads the slot table (`execPlanForScan`), which a release plan
    // computes for no other reader before a back end runs it.
    for (auto *graph : program->graphs()) {
        if (!graph->hasNodePayload()) {
            continue;
        }
        const auto heldPlan    = execPlanForScan(*graph);
        const ExecPlan &plan   = *heldPlan;
        const std::string name = graph->name();
        const size_t produced  = plan.refProducedTotal();
        const size_t copies    = plan.refCopiesTotal();
        const size_t giveBacks = plan.refGiveBacksTotal();
        const size_t handoffs  = plan.refHandoffsTotal();
        const size_t incoming  = plan.refIncomingTotal();
        const size_t kept      = plan.refKeptTotal();
        bool balanced          = plan.refBalanceHolds();
        // The same arithmetic, from the numbers printed: a reader must be able to check the line.
        balanced = balanced && produced + copies + incoming == giveBacks + handoffs + kept;
        os << "PLAN_REFS " << name << " produced " << produced << " copies " << copies
           << " give-backs " << giveBacks << " kept " << kept << " handoffs " << handoffs
           << " incoming " << incoming;
        if (plan.tailValueRef == kInvalidNodeRef) {
            os << " tail none";
        } else {
            const GCNode *tail = graph->node(plan.tailValueRef);
            os << " tail " << plan.tailValueRef << " tail-kind "
               << (tail == nullptr ? std::string_view("NONE")
                                   : camel::runtime::storedKindName(tail->kind));
        }
        os << " balanced " << (balanced ? "yes" : "no") << "\n";
        // The uses of each value, counted from the rows themselves: a reference comes back once per
        // use, and a value that nothing reads comes back at its own position instead.
        std::unordered_map<gc_node_ref_t, size_t> usesOf;
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            for (const ExecPlan::RefGiveBack &row : plan.refGiveBacksAt(i)) {
                if (row.at != row.value) {
                    usesOf[row.value] += row.count;
                }
            }
        }
        // A handoff is a use of the value: the reference stays alive, but its formal holds it now.
        for (const ExecPlan::RefEntry &entry : plan.refEntries) {
            if (entry.kind == ExecPlan::RefEntryKind::Handoff) {
                usesOf[entry.value] += entry.count;
            }
        }
        // The copies of each value, read from the holds the plan takes for it: the plan has one
        // column of the holds (`refHoldsAt`, by the position that takes them) and the entries are
        // the same schedule as rows, so a value's copies are the `Retain` rows that name it. One
        // table of the holds, one answer.
        std::unordered_map<gc_node_ref_t, size_t> copiesOf;
        for (const ExecPlan::RefEntry &entry : plan.refEntries) {
            if (entry.kind == ExecPlan::RefEntryKind::Retain) {
                copiesOf[entry.value] += entry.count;
            }
        }
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            const gc_node_ref_t ref = plan.topo[i];
            const bool incoming        = plan.isIncomingRefFormal(ref);
            const bool external =
                ref < plan.refExternalAt.size() && plan.refExternalAt[ref] != 0;
            if ((i < plan.refProducedAt.size() && plan.refProducedAt[i] != 0) || incoming ||
                external) {
                const GCNode *node = graph->node(ref);
                os << "PLAN_REFS " << name << " at " << i << " value " << ref << " kind "
                   << (node == nullptr ? std::string_view("NONE")
                                       : camel::runtime::storedKindName(node->kind))
                   << " copies "
                   << copiesOf[ref] << " kept " << static_cast<int>(plan.refKeptAt[i]) << " uses "
                   << usesOf[ref] << "\n";
            }
            for (const ExecPlan::RefGiveBack &row : plan.refGiveBacksAt(i)) {
                os << "PLAN_REFS " << name << " at " << i << " give " << row.value << " x"
                   << row.count << "\n";
            }
            // The same schedule keyed the way an instruction is: what a back end emitted at this
            // position would do, one count for the holds taken and one for the ones given back.
            // `refHoldsAt` is the plan's only column of the holds,
            // so what is printed here is what a back end reads.
            const uint32_t taken = i < plan.refHoldsAt.size() ? plan.refHoldsAt[i] : 0;
            const uint32_t given = i < plan.refGiveBackAt.size() ? plan.refGiveBackAt[i] : 0;
            if (taken != 0 || given != 0) {
                os << "PLAN_REFS " << name << " at " << i << " count +" << taken << " -" << given
                   << "\n";
            }
        }
        // Route 4's column, printed as it is: for every value the table counts, the position after
        // which it is never read again. `none` is an answer (nothing reads the value) and not a
        // gap.
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            const bool producedHere =
                i < plan.refProducedAt.size() && plan.refProducedAt[i] != 0;
            const bool incomingHere = plan.isIncomingRefFormal(plan.topo[i]);
            if (!producedHere && !incomingHere) {
                continue;
            }
            os << "PLAN_LAST_USE " << name << " at " << i << " value " << plan.topo[i]
               << " last-use ";
            const uint32_t last =
                i < plan.lastUseAt.size() ? plan.lastUseAt[i] : ExecPlan::kNoLastUse;
            if (last == ExecPlan::kNoLastUse) {
                os << "none";
            } else {
                os << last;
            }
            os << "\n";
        }
        // The same schedule as the entries a back end reads, one row per thing to do, and the
        // balance recomputed from the rows: `produced + retains == give-backs + kept`.
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            for (const ExecPlan::RefEntry &entry : plan.refEntriesAt(i)) {
                const std::string_view kind =
                    entry.kind == ExecPlan::RefEntryKind::Retain ? "retain"
                    : entry.kind == ExecPlan::RefEntryKind::Handoff ? "handoff"
                                                                  : "give";
                os << "PLAN_REF_ENTRIES " << name << " at " << i << " " << kind << " value "
                   << entry.value << " x" << entry.count << "\n";
            }
        }
        // The entry rows of the formals no position names: the walk reaches no port for them, so
        // the row runs at the call entry and names no position.
        for (const ExecPlan::RefAction &action : plan.refEntryFormalGiveBacks) {
            os << "PLAN_REF_ENTRIES " << name << " entry give value " << action.value << " x"
               << action.count << "\n";
        }
        os << "PLAN_REF_ENTRIES " << name << " retains "
           << plan.refEntriesOfKind(ExecPlan::RefEntryKind::Retain) << " give-backs "
           << plan.refEntriesOfKind(ExecPlan::RefEntryKind::GiveBack) << " handoffs "
           << plan.refEntriesOfKind(ExecPlan::RefEntryKind::Handoff) << " incoming "
           << plan.refIncomingTotal() << " kept " << plan.refKeptTotal() << " balanced "
           << (plan.refEntriesBalance() ? "yes" : "no") << "\n";
        
        // Every marked operator of this graph, and how many references the plan says come back at
        // its position. A marked operator calls its function once per element, and a value an
        // element captures is held and given back at the operator's position like any other value's
        // (a `foreach` whose closure names a `state::Ref` is such a shape).
        // A position with `gives 0` is an answer and not a gap -- an operator over
        // integers holds nothing to give back -- so the counts are printed rather than argued
        // about, and `scripts/check-plan-refs.mjs` reads them over every case the tree has.
        size_t marked         = 0;
        size_t withGive       = 0;
        const auto &operators = camel::core::OperatorTable::instance();
        for (size_t i = 0; i < plan.topo.size(); ++i) {
            const gc_node_ref_t ref = plan.topo[i];
            const GCNode *node      = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
            if (body == nullptr || !operators.isMarked(body->oper)) {
                continue;
            }
            const uint32_t given = i < plan.refGiveBackAt.size() ? plan.refGiveBackAt[i] : 0;
            os << "PLAN_REF_MARKED " << name << " at " << i << " node " << ref << " gives " << given
               << "\n";
            ++marked;
            if (given != 0) {
                ++withGive;
            }
        }
        os << "PLAN_REF_MARKED " << name << " marked " << marked << " with-give " << withGive
           << "\n";
        // The new table of the redo (slot-ownership.cn.md): the rows are printed as counts
        // and the check's answer, one line per graph. A graph the table was not computed for says
        // why (`reason`), so the all-cases reading can group the graphs by the construct that
        // stopped it; a table that fails the check prints its rows under PLAN_SLOTS_ROW.
        {
            const ExecPlan::SlotCheck check = plan.checkSlotOwnership(*graph);
            size_t copies = 0, moves = 0, drops = 0, makes = 0, reads = 0, unpacks = 0, spreads = 0;
            for (const ExecPlan::SlotRow &row : plan.slotRows) {
                switch (row.kind) {
                case ExecPlan::SlotRowKind::Copy: ++copies; break;
                case ExecPlan::SlotRowKind::Move: ++moves; break;
                case ExecPlan::SlotRowKind::Drop: ++drops; break;
                case ExecPlan::SlotRowKind::Make: ++makes; break;
                case ExecPlan::SlotRowKind::Read: ++reads; break;
                case ExecPlan::SlotRowKind::Unpack: ++unpacks; break;
                case ExecPlan::SlotRowKind::Spread: ++spreads; break;
                case ExecPlan::SlotRowKind::Word: break;
                }
            }
            os << "PLAN_SLOTS " << name << " rows " << plan.slotRows.size() << " copy " << copies
               << " move " << moves << " drop " << drops << " make " << makes << " read " << reads << " unpack " << unpacks
               << " spread " << spreads
               << " checked " << (check.checked ? "yes" : "no") << " passed "
               << (check.passed ? "yes" : "no") << " reason "
               << (check.reason.empty() ? std::string_view("none")
                                         : std::string_view(check.reason))
               << "\n";
            if (!plan.slotRowRefusal.empty()) {
                // The table was not built for this graph: the name says which shape stopped it.
                os << "PLAN_SLOTS_REFUSED " << name << " reason " << plan.slotRowRefusal << "\n";
            }
            // The all-cases reading of the edges the table leaves unanswered (ordinary words and
            // counts alike): the classes the sweep groups by, one line per graph that has any.
            {
                const ExecPlan::SlotAudit audit = plan.auditSlotTable(*graph);
                if (!audit.classes.empty()) {
                    os << "PLAN_SLOTS_CLASS " << name << " classes ";
                    for (size_t i = 0; i < audit.classes.size(); ++i) {
                        if (i != 0) {
                            os << ",";
                        }
                        os << audit.classes[i];
                    }
                    if (!audit.reason.empty()) {
                        os << " reason " << audit.reason;
                    }
                    os << "\n";
                }
            }
            const auto holderName = [](ExecPlan::SlotHolderKind kind) {
                switch (kind) {
                case ExecPlan::SlotHolderKind::FrameSlot: return std::string_view("slot");
                case ExecPlan::SlotHolderKind::Constant: return std::string_view("const");
                case ExecPlan::SlotHolderKind::CalleeFormal: return std::string_view("formal");
                case ExecPlan::SlotHolderKind::Operator: return std::string_view("operator");
                case ExecPlan::SlotHolderKind::Return: return std::string_view("return");
                case ExecPlan::SlotHolderKind::Capture: return std::string_view("capture");
                case ExecPlan::SlotHolderKind::Aggregate: return std::string_view("aggregate");
                case ExecPlan::SlotHolderKind::Element: return std::string_view("element");
                }
                return std::string_view("?");
            };
            const bool debug = name == "main";
            if (debug) {
                // The diagnostics the reading of the repetitions was designed from: a graph's
                // repetition records and the slot of every node of the order it runs in. Only a
                // program's own graph says these; the graphs it imports would flood the reading.
                for (const ExecBranch &branch : plan.branches) {
                    os << "PLAN_SLOTS_ARM " << name << " pick " << branch.pick << " head "
                       << branch.head << " merge " << branch.merge;
                    const auto armResults = graph->view().armResultsOf(branch.pick);
                    for (size_t arm = 0; arm < armResults.size(); ++arm) {
                        const gc_node_ref_t result = armResults[arm];
                        os << " arm" << arm << " result " << result;
                        if (result < plan.dataIndexByRef.size()) {
                            os << " slot " << plan.dataIndexByRef[result] << " kind "
                               << static_cast<int>(graph->view().kindOf(result));
                        }
                    }
                    os << "\n";
                }
                for (uint32_t r = 0; r < plan.regions.size(); ++r) {
                    const ExecPlan::ExecRegion &region = plan.regions[r];
                    if (region.chainCount < 2) {
                        continue;
                    }
                    os << "PLAN_SLOTS_CHAINS " << name << " region " << r << " chains "
                       << region.chainCount;
                    for (uint32_t c = 0; c < region.chainCount; ++c) {
                        os << " c" << c << ":";
                        const uint32_t begin = plan.regionChainStarts[region.chainBegin + c];
                        const uint32_t end   = plan.regionChainStarts[region.chainBegin + c + 1];
                        for (uint32_t k = begin; k < end; ++k) {
                            const uint32_t itemIndex =
                                plan.regionItems[region.itemBegin + plan.regionChains[k]];
                            const gc_node_ref_t node = plan.items[itemIndex].node;
                            const uint32_t position  = node < plan.topoIndexByRef.size()
                                                           ? plan.topoIndexByRef[node]
                                                           : ExecPlan::kNotInPlan;
                            os << " " << position;
                        }
                    }
                    os << "\n";
                }
                for (const ExecPlan::ForkShared &shared : plan.forkShared) {
                    os << "PLAN_SLOTS_FORK " << name << " value " << shared.value << " slot "
                       << (shared.value < plan.dataIndexByRef.size()
                               ? plan.dataIndexByRef[shared.value]
                               : 0)
                       << " region " << shared.region << " loop " << shared.loopIndex
                       << " returnAt " << shared.returnAt << " chains";
                    for (uint32_t c = 0; c < shared.chainCount; ++c) {
                        os << " " << plan.forkSharedChains[shared.chainBegin + c];
                    }
                    os << "\n";
                }
                for (size_t ji = 0; ji < plan.joins.size(); ++ji) {
                    const ExecJoin &join = plan.joins[ji];
                    os << "PLAN_SLOTS_JOIN " << name << " at " << join.position << " begin "
                       << join.begin << " slot " << join.slot << " inputs";
                    for (const gc_data_idx_t slot : join.inputSlots) {
                        os << " " << slot;
                    }
                    os << " segments";
                    for (const ExecJoinSegment &segment : join.segments) {
                        os << " " << segment.begin << ".." << segment.end << "@"
                           << segment.resultSlot << (segment.spread ? "s" : "");
                    }
                    os << "\n";
                }
                for (size_t li = 0; li < plan.loops.size(); ++li) {
                    const ExecLoop &loop = plan.loops[li];
                    os << "PLAN_SLOTS_LOOP " << name << " at " << loop.position << " begin "
                       << loop.begin << " condEnd " << loop.condEnd << " test " << loop.testAt
                       << " state " << loop.stateCount << " stateSlot " << loop.stateSlot
                       << " components " << (loop.stateComponents ? 1 : 0) << " iterates "
                       << (loop.iterates ? 1 : 0) << " collection " << loop.collectionCount
                       << " hasCond " << (loop.hasCond ? 1 : 0) << " hasFilter "
                       << (loop.hasFilter ? 1 : 0) << " delivers " << (loop.delivers ? 1 : 0)
                       << " terminal " << (loop.terminalRecord ? 1 : 0) << " keyed "
                       << (loop.keyed ? 1 : 0) << " join " << static_cast<int>(loop.join)
                       << " roundReturn " << static_cast<int>(loop.roundReturn) << " bodyPortsAt "
                       << loop.bodyPortsOffset << " bodyPortCount " << loop.bodyPortCount
                       << " filterPortsAt " << loop.filterPortsOffset << " filterPortCount "
                       << loop.filterPortCount << " condPortCount " << loop.condPortCount
                       << " iterable " << loop.iterableSlot << " round " << loop.roundSlot
                       << " roundValue " << loop.roundValueSlot << " indexPort "
                       << loop.indexPortSlot << " bodyResult " << loop.bodyResultSlot
                       << " bodyResultNode " << loop.bodyResultNode
                       << " condResult " << loop.condResultSlot << " filterResult "
                       << loop.filterResultSlot << " stateSlots";
                    for (uint32_t j = 0; j < loop.stateCount && loop.stateComponents; ++j) {
                        os << " " << loop.stateSlots[j];
                    }
                    if (loop.keyed) {
                        os << " keyedBody " << loop.keyedBodyBegin << ".." << loop.keyedBodyEnd
                           << " keyedSources " << loop.keyedSources.size();
                        for (size_t r = 0; r < loop.keyedKeys.size(); ++r) {
                            const ExecEachKeyedRegion &entry = loop.keyedKeys[r];
                            os << " key" << r << " " << entry.begin << ".." << entry.end
                               << " result " << entry.resultSlot << " portAt " << entry.portOffset;
                        }
                        for (size_t r = 0; r < loop.keyedConds.size(); ++r) {
                            const ExecEachKeyedRegion &entry = loop.keyedConds[r];
                            os << " cond" << r << " " << entry.begin << ".." << entry.end
                               << " result " << entry.resultSlot << " portAt " << entry.portOffset;
                        }
                    }
                    os << " slots";
                    if (loop.handsOutARun) {
                        os << " handed";
                    }
                    if (!loop.collectionSlotList.empty()) {
                        os << " colSlots";
                        for (const gc_data_idx_t slot : loop.collectionSlotList) {
                            os << " " << slot;
                        }
                    }
                    const size_t from = loop.slotsOffset;
                    const size_t to = li + 1 < plan.loops.size()
                                          ? plan.loops[li + 1].slotsOffset
                                          : plan.loopSlots.size();
                    for (size_t k = from; k < to && k < plan.loopSlots.size(); ++k) {
                        os << " " << plan.loopSlots[k];
                    }
                    os << "\n";
                }
                for (size_t position = 0; position < plan.topo.size(); ++position) {
                    const gc_node_ref_t at = plan.topo[position];
                    os << "PLAN_SLOTS_TOPO " << name << " at " << position << " node " << at
                       << " kind " << static_cast<int>(graph->view().kindOf(at));
                    if (at < plan.dataIndexByRef.size()) {
                        os << " slot " << plan.dataIndexByRef[at];
                    }
                    if (at < plan.regionOf.size()) {
                        os << " region " << plan.regionOf[at];
                    }
                    os << "\n";
                }
                // The laid-out segments as the executor and the check read them: one line per
                // segment, then its rows in the segment's order. A position whose rows are only
                // scope zero's prints one segment with scope zero; a repetition's entry moment
                // prints scope entry, its rows alone; an arm's rows at a branch head print scope
                // arm, its rows alone.
                const auto rowKindName = [](ExecPlan::SlotRowKind kind) {
                    switch (kind) {
                    case ExecPlan::SlotRowKind::Copy: return std::string_view("copy");
                    case ExecPlan::SlotRowKind::Move: return std::string_view("move");
                    case ExecPlan::SlotRowKind::Drop: return std::string_view("drop");
                    case ExecPlan::SlotRowKind::Make: return std::string_view("make");
                    case ExecPlan::SlotRowKind::Read: return std::string_view("read");
                    case ExecPlan::SlotRowKind::Unpack: return std::string_view("unpack");
                    case ExecPlan::SlotRowKind::Spread: return std::string_view("spread");
                    case ExecPlan::SlotRowKind::Word: return std::string_view("word");
                    }
                    return std::string_view("?");
                };
                for (const ExecPlan::SlotRowSegment &segment : plan.slotRowSegments) {
                    os << "PLAN_SLOTS_SEG " << name << " at " << segment.position << " scope "
                       << segment.scope << " begin " << segment.begin << " end " << segment.end
                       << "\n";
                }
                for (const ExecPlan::SlotRowSegment &segment : plan.slotRowSegments) {
                    for (uint32_t r = segment.begin; r < segment.end; ++r) {
                        const ExecPlan::SlotRow &row = plan.slotRows[r];
                        os << "PLAN_SLOTS_SEGROW " << name << " at " << segment.position << " seg "
                           << segment.scope << " scope " << row.scope << " "
                           << rowKindName(row.kind) << " from " << holderName(row.from.kind) << " "
                           << row.from.index << " to " << holderName(row.to.kind) << " "
                           << row.to.index;
                        if (row.kind == ExecPlan::SlotRowKind::Unpack) {
                            os << " ports " << row.portsOffset << " " << row.portCount << " copies "
                               << row.unpackCopies;
                        }
                        if (row.kind == ExecPlan::SlotRowKind::Spread) {
                            os << " copies " << row.unpackCopies;
                        }
                        os << "\n";
                    }
                }
            }
            if (check.checked && !check.passed) {
                for (const ExecBranch &branch : plan.branches) {
                    os << "PLAN_SLOTS_BRANCH " << name << " pick " << branch.pick
                       << " value " << branch.value << " head " << branch.head << " merge "
                       << branch.merge << " arms " << branch.armCount << " entries";
                    for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                        os << " " << plan.branchArmEntries[branch.armBegin + arm];
                    }
                    os << " tails";
                    for (uint32_t arm = 0; arm < branch.armCount; ++arm) {
                        os << " " << plan.branchArmTails[branch.armBegin + arm];
                    }
                    os << "\n";
                }
                // The laid-out table prints as the executor reads it: one line per row of each
                // segment of a position, in the segment's order (the table is the one truth; the
                // row's own scope and the segment's scope say where the row is laid).
                for (const ExecPlan::SlotRowSegment &segment : plan.slotRowSegments) {
                    for (uint32_t r = segment.begin; r < segment.end; ++r) {
                        const ExecPlan::SlotRow &row = plan.slotRows[r];
                        const char *kind = row.kind == ExecPlan::SlotRowKind::Copy ? "copy"
                                         : row.kind == ExecPlan::SlotRowKind::Move ? "move"
                                         : row.kind == ExecPlan::SlotRowKind::Drop ? "drop"
                                         : row.kind == ExecPlan::SlotRowKind::Make ? "make"
                                         : row.kind == ExecPlan::SlotRowKind::Unpack ? "unpack"
                                         : row.kind == ExecPlan::SlotRowKind::Spread ? "spread"
                                         : row.kind == ExecPlan::SlotRowKind::Word ? "word"
                                         : "read";
                        os << "PLAN_SLOTS_ROW " << name << " at " << segment.position << " " << kind
                           << " from " << holderName(row.from.kind) << " " << row.from.index
                           << " to " << holderName(row.to.kind) << " " << row.to.index;
                        if (row.scope != 0) {
                            os << " scope " << row.scope;
                        }
                        if (segment.scope != row.scope) {
                            os << " segment " << segment.scope;
                        }
                        os << "\n";
                    }
                }
            }
        }
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only passes this file implements. Each name is the constant its own header
/// declares, so the name a pipeline writes and the class that answers it are one fact.

} // namespace
CAMEL_PASS_KERNEL(planRefsKernel, kPlanRefsTestPass, camel::execute::makePass<PlanRefsTestPass>());

