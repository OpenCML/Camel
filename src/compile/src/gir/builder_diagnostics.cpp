// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The diagnostics of a built program: effects that are dropped, values that nothing takes, and
 * the notes that explain a conversion. The rules that decide what is effectful are the program's
 * effect analysis's (effect_analysis.cpp); this file reports over its settled facts.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/sequence_use.h"
#include "camel/execute/entry_args.h"
#include "camel/graph/draft_view.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/region_roots.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"

#include <atomic>
#include <cctype>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

using camel::runtime::GenericRuleEntry;
using camel::runtime::genericRuleEntry;

struct RuleCondition {
    // The condition graph of an ordinary rule, null for a generic one.
    compile_graph_ptr_t graph;
    // Where the rule is written: the maker call of the declaration.
    camel::source::origin_id_t where = camel::source::kInvalidOriginId;
    // The templates of a generic rule, null for an ordinary one.
    const GenericRuleEntry *entry = nullptr;
    // The block of an action rule (`=> edit { … }`), null for every other rule. Its effect type
    // is checked at the definition: the block may write its own draft and observed resources,
    // and nothing outside the draft (graph-editing README 16.4).
    compile_graph_ptr_t action;
    // The rule's name as the declaration wrote it (the maker's name argument).
    std::string ruleName;
};

struct TemplateEffect {
    bool found = false;
    std::string subject;
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
};

void Builder::layRegionWriteEdges(const std::vector<ModuleUnit *> &units) {
    // Each region's exit holds one `GATE` (design principles 3.1): its first input is the value
    // the region hands out, and the rest are the nodes of the region that are inferred to write an
    // external resource or a handle (an operator, a call, a branch and a loop alike), whether or
    // not anyone reads their values; no edge joins the writes to one another.
    //
    // So what is laid here is a GATE, not a fan-in of sync edges: the exit receives the writes as
    // **normal inputs** and nothing joins the writes to one another. That is what makes the
    // promise keepable at all -- a statement has one sync predecessor that is its place in the
    // chain (the draft's `setSyncInputs` refuses two places, and a read's waits on writes stand
    // beside the place), while a GATE holds as many inputs as it likes, one per write the region
    // owes.
    //
    // Three rules, and they are the whole of what this lays:
    //
    //   * every region gets **one** GATE: its `norm` is the value the region hands out first and
    //     the region's writes after it, in that order;
    //   * the writes are *not* ordered among themselves -- no sync edge joins two of them, and no
    //     sync predecessor is invented. The order of two writes on one resource is what
    //     `orderEffectsOnOneResource` lays, by the order they are written in, and the order of two
    //     writes on two resources is nothing the graph has to keep(that is
    //     `std::gir` evidence: swapping a `println` with a write to a file leaves the graph the
    //     same);
    //   * nothing searches for another root afterwards. The graph holds no rule about regions and
    //     writes: a GATE's inputs are read by it like any other input, so the walks that ask what
    //     runs (`computeExecutionOrder`, `liveNodesOf`, `reportDroppedEffects`) reach the writes
    //     through ordinary edges and derive nothing (design principles 11.1).
    //
    // What the GATE is *for* is the half no edge could carry: the value a region hands out is read
    // by its owner (the merge's `with` input, the LOOP's), so a write hung on that value is live
    // exactly when the owner is -- and a write inside an arm or a loop body is now live because the
    // arm or the body hands its value out through a GATE that reads it.
    //
    // The exit is `GCRegion::result` for a region, and the graph's own `exit`/`output`/`return`
    // node for the body (region 0 has no result: `setRegionResult` takes only ids above 0). A
    // region whose GATE cannot be reached -- no result, no owner that reads it, no merge to wait on
    // it -- is left as it is rather than given a dead GATE: an unreachable GATE would be a write
    // carried by nothing, which is worse than the reading it replaces because it looks like a
    // carrier.
    //
    // `exit` first, and the three are not interchangeable: `output` and `exit` are the node the
    // graph's execution ends at, which is what a write is carried by, while `return` is the node a
    // *value* is read from -- for a body whose statements end in a value nobody returns, `return`
    // names a node of another type
    // (`test/cases/compile/transforms/chain_place_after_a_branch.cml`).
    effects().regionWrites_.clear();
    for (const ModuleUnit *unit : units) {
        for (const compile_graph_ptr_t &graph : unit->builtBodies) {
            effects().regionWrites_.clear();
            DraftGraphBuilder *body = graph.get();
            auto &draft             = body->transaction().edit();
            // The region questions below are asked through the view (camel/runtime/region_roots.h):
            // one implementation for both representations, so this builder reads its draft through
            // the same face a frozen graph is read through.
            const camel::graph::DraftGraphAdapter view(draft);
            const auto exitOf       = [&draft](uint32_t region) -> runtime::gc_node_ref_t {
                if (region == 0) {
                    for (runtime::gc_node_ref_t root :
                         {draft.exitNode(), draft.outputNode(), draft.returnNode()}) {
                        if (root != runtime::kInvalidNodeRef) {
                            return root;
                        }
                    }
                    return runtime::kInvalidNodeRef;
                }
                return region < draft.regionCount() ? draft.region(region).result
                                                    : runtime::kInvalidNodeRef;
            };
            // The exit is a node of the region it is the exit of. The body is region 0, and a node
            // of an arm or of a loop's parts is not in the body: it runs only when the region that
            // chose it does.
            //
            // A tag block (or any other region that only records where a node was written) is
            // not such a region: it is transparent, and a node written in one that stands in the
            // body runs with the body. So the body's exit may be a node of such a block -- a body
            // written as nothing but `#strict { println(1); println(2) }` ends at the second
            // `println`, a node of the block's region -- and asking `decidingRegionOf` is what
            // says the node is the body's own. Asking the raw region membership here said the
            // exit was not the body's, so the first `println` was never hung on the body's GATE
            // and the body lost it.
            //
            // The one shape that is not a node *of* its region is a region's own `result`: what an
            // arm hands out need not be built inside the arm. A constant the arm ends with is
            // placed in the region that encloses it (the arm's `result` names it all the same), and
            // the write rule is about the value the reader takes, not about where the value was
            // built -- `test/cases/compile/ref/refwrite_shapes.cml` writes into a box and then
            // hands out a `1`, and refusing that exit left the write carried by nothing.
            const auto exitInRegion = [&draft,
                                       &view](uint32_t region, runtime::gc_node_ref_t exit) {
                if (exit == runtime::kInvalidNodeRef || !draft.alive(exit)) {
                    return false;
                }
                if (region != 0 && region < draft.regionCount() &&
                    draft.region(region).result == exit) {
                    return true;
                }
                if (region == 0) {
                    return runtime::decidingRegionOf(view, exit) == 0;
                }
                const uint32_t at = draft.nodeRegion(exit);
                return at != 0 && draft.regionWithin(at, region);
            };
            // Whether `from` reaches `target` through the edges that carry "used" -- data, `with`,
            // control and sync: the reading is "`target` is upstream of `from`", because the walk
            // follows inputs.
            const auto reachesBack =
                [&draft](runtime::gc_node_ref_t from, runtime::gc_node_ref_t target) {
                    std::vector<runtime::gc_node_ref_t> work{from};
                    std::unordered_set<runtime::gc_node_ref_t> seen{from};
                    while (!work.empty()) {
                        const runtime::gc_node_ref_t at = work.back();
                        work.pop_back();
                        if (at == target) {
                            return true;
                        }
                        for (std::span<const runtime::gc_node_ref_t> inputs :
                             {draft.normInputsOf(at),
                              draft.withInputsOf(at),
                              draft.syncInputsOf(at)}) {
                            for (runtime::gc_node_ref_t input : inputs) {
                                if (seen.insert(input).second) {
                                    work.push_back(input);
                                }
                            }
                        }
                    }
                    return false;
                };
            // Whether the statement *writes* the value the region's exit names -- the box a region
            // hands out, where the statement is the write into it (the operator's declaration says
            // which operand of it, if any, the operator writes in place).
            //
            // It is the one shape the "the statement reads the exit" reading below must not leave
            // out. A write into the box a region hands out reads that box, so the reading sees the
            // statement and the exit as the same value and concludes the box carries the write --
            // which is false: the box carries its own value, the write changes what it holds, and
            // no edge says so. `test/cases/compile/ref/refwrite_shapes.cml`'s `r6` shape is that
            // body (`return c` after `state::set(c, 3)`): it answered 0, the value the box started
            // with, because the write was left on no chain and no GATE read it.
            const auto writesTheExit = [&draft, body](
                                           runtime::gc_node_ref_t statement,
                                           runtime::gc_node_ref_t exit) {
                if (nodeKindOf(draft.ref(statement)) != runtime::GCNodeKind::Oper) {
                    return false;
                }
                const oper_idx_ptr_t *op = body->operTarget(draft.ref(statement));
                // A statement a pass wrote by URI alone records no declaration here, and this walk
                // can name no write of it: the answer is "not this node", the same as for a node
                // of another kind.
                if (op == nullptr) {
                    return false;
                }
                const auto &table = camel::core::OperatorTable::instance();
                const auto oper   = table.lookup((*op)->uri());
                if (!oper.has_value()) {
                    return false;
                }
                for (const auto &[isWith, inputs] :
                     {std::pair{false, draft.normInputsOf(statement)},
                      std::pair{true, draft.withInputsOf(statement)}}) {
                    for (size_t index = 0; index < inputs.size(); ++index) {
                        if (inputs[index] == exit && table.writesOperand(*oper, isWith, index)) {
                            return true;
                        }
                    }
                }
                return false;
            };
            // Whether the value the region hands out is the one its reader takes. An arm is read
            // by the merge that closes its branch, and the merge takes the arm's `with` slot: a
            // branch whose arms write one `var` puts the value that write stored in that slot
            // instead of the arm's own result (`Builder::buildBranch`, the carried write), and then
            // the arm's exit -- the statement the arm ends with, or the GATE the block hands its
            // value out through -- is read by nothing. Everything below that says "it runs with the
            // exit" is then false: the exit does not run, so nothing behind it does.
            const auto readerTakesExit = [&draft, &view](
                                             uint32_t region, runtime::gc_node_ref_t exit) {
                if (region == 0 || region >= draft.regionCount() ||
                    draft.region(region).kind != runtime::GCRegionKind::Arm) {
                    return true;
                }
                const runtime::gc_node_ref_t owner = runtime::decidingOwnerOf(view, region);
                if (owner == runtime::kInvalidNodeRef || !draft.alive(owner) ||
                    nodeKindOf(draft.ref(owner)) != runtime::GCNodeKind::Pick) {
                    return true;
                }
                // The arms' values follow the selector in the branch's normal inputs.
                const auto owned = draft.normInputsOf(owner);
                if (owned.empty()) {
                    return true;
                }
                const auto slots    = owned.subspan(1);
                const uint32_t slot = draft.region(region).index;
                if (slot >= slots.size() || !draft.alive(slots[slot])) {
                    return true;
                }
                return slots[slot] == exit;
            };
            // What a region owes, per region, in node order: every statement in it that writes,
            // whatever else the statement already waits on.
            //
            // Whether the region runs is *not* asked here (design principles 3.1):
            // the writes are the front end's promise, and the
            // GATE below is what makes them live. Reading
            // `liveNodesOf` here would make the promise conditional on a liveness walk that runs
            // before the GATE exists, and then a body whose writes are not (yet) live would collect
            // none of them and no GATE would ever be built.
            std::unordered_map<uint32_t, std::vector<runtime::gc_node_ref_t>> chains;
            // The regions whose own exit is one of their writes: the region hands the write out, so
            // the write runs whenever the region does, and the region runs when its owner does.
            // Whether the owner runs is the fixpoint below's question and not this walk's, so such
            // a region is recorded for that fixpoint and the write is not hung on the region's own
            // gate (a gate reading the value it hands out says nothing about whether that value
            // runs).
            std::unordered_set<uint32_t> carriedByOwner;
            for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
                if (!draft.alive(id)) {
                    continue;
                }
                const auto ref = static_cast<runtime::gc_node_ref_t>(id);
                // A branch written as a statement is a statement of the region it is written in,
                // and it joins that region's chain as the merge that closes it: the PICK stands
                // outside its arms, so an edge from it would cross the branch's cut (the branch-arm
                // invariant refuses that), while the merge is a node of the region and runs once
                // the arm that is taken is done -- which is what orders the statements after the
                // branch behind it (`region_roots.branch_statement_kinds`: the box an arm writes
                // must hold its value by the time the next statement reads it).
                runtime::gc_node_ref_t statement = runtime::kInvalidNodeRef;
                if (nodeKindOf(draft.ref(id)) == runtime::GCNodeKind::Pick) {
                    // A branch that joins no value: the merge that closes it has no value type, so
                    // the branch is a statement of the region it is written in (design principles
                    // 3.1, 4.1). A branch whose merge joins a value nobody reads is not this shape
                    // (`region_roots.branch_value_dropped`), which is why the test is on the merge.
                    if (isVoidGraphExitType(nodeTypeOf(draft.ref(ref)))) {
                        statement = ref;
                    }
                } else if (writesForRegionOf(body, draft.ref(id))) {
                    statement = ref;
                }
                if (statement == runtime::kInvalidNodeRef || !draft.alive(statement)) {
                    continue;
                }
                const uint32_t region = runtime::decidingRegionOf(view, statement);
                const runtime::gc_node_ref_t exit = exitOf(region);
                // A statement that only *reads* the exit runs whenever the exit does; when the
                // reader takes another value the exit runs for no one, so the statement is hung
                // here like any other.
                const bool exitIsRead =
                    exit != runtime::kInvalidNodeRef && readerTakesExit(region, exit);
                if (exit == runtime::kInvalidNodeRef) {
                    continue;
                }
                if (exit == statement && exitIsRead) {
                    // A write that is what the region hands out runs with the region, and the
                    // region runs with its owner. Where the owner is a statement whose value
                    // nothing takes, that is the owner's own question -- "is it a write of the
                    // region it is written in?" -- and the fixpoint below answers it (design
                    // principles 3.1: a region's writes are its roots, and a repetition written as
                    // a statement is one of the writes of the region it stands in when the region
                    // it owns writes). Recording the region here is what lets the owner be named by
                    // the enclosing region's gate; the write itself needs nothing more, since the
                    // region already hands it out.
                    carriedByOwner.insert(region);
                    continue;
                }
                if (!exitInRegion(region, exit)) {
                    continue; // the exit is not a node of this region: the seed answers this write
                }
                // A statement already on its region's chain is hung on the exit anyway. "It is
                // already carried, so it needs no second reason to run" is true of the write
                // **inside a region that runs** and false of the region itself: a `sync` block
                // whose value nobody takes runs only because something reads what it holds, and the
                // something is this GATE. Hanging every write, chained or not, is also what
                // the design asks for: the region's exit reads the region's writes
                // (`test/ cases/opt/e9/rc23_seed429_sync_arm.cml`: `q(5)` is the last statement of
                // the block `case _ => sync { q(5); return 0; }`, and with it hung on the exit the
                // block's own GATE is read, the arm runs and `q(5)` prints).
                // A statement that reads the exit is not hung a second time when its own value is
                // read: the exit is a value it reads, so it runs whenever its reader runs, and its
                // reader is behind the exit -- an edge from it would close a cycle the graph
                // refuses, and a second reason for it to run would say nothing new. That reading
                // holds only while the exit runs (`exitIsRead`) and only while something takes the
                // statement's value (`normUsersOf`): a statement nobody reads runs for no one, and
                // then the exit is not what carries it. `arm_read`'s printed form is that shape --
                // `{ let cml1 = t + 1; t = cml1; report('int', before, cml1); cml1 }`, where the
                // `report` call takes the value the arm hands out and nothing takes the call: the
                // call was left off the arm's exit and the printed program printed one line of the
                // two the origin printed.
                //
                // A write into the exit is the exception, and it is the whole reason this reading
                // is asked rather than assumed: the box a region hands out is a value the write
                // *changes*, not one it is behind, so the box carries nothing of it
                // (`writesTheExit` above, and `refwrite_shapes.cml`'s `r6`).
                if (exitIsRead && reachesBack(statement, exit) &&
                    !writesTheExit(statement, exit) &&
                    (!draft.normUsersOf(statement).empty() ||
                     !draft.withUsersOf(statement).empty())) {
                    continue;
                }
                chains[region].push_back(statement);
            }
            // A branch or a loop written in a region is one of that region's writes when the region
            // it owns writes (operators, calls, branches and loops alike).
            // The GATE inside the arm carries the arm's write but cannot make the arm run --
            // an arm runs because its owner runs -- so what makes it run is the owner being one of
            // the enclosing region's GATE's inputs. Walked to a fixpoint, because an arm may hold a
            // loop whose body writes, and then the loop's owner is a write of the arm.
            const auto markOwnerOf = [&draft, &view, &chains](uint32_t region) {
                if (region == 0 || region >= draft.regionCount()) {
                    return false;
                }
                const runtime::gc_node_ref_t owner = runtime::decidingOwnerOf(view, region);
                if (owner == runtime::kInvalidNodeRef || !draft.alive(owner)) {
                    return false;
                }
                const runtime::DraftNodeHeader *header = draft.header(owner);
                if (header == nullptr) {
                    return false;
                }
                // The merge and not the PICK, for the reason the collection above names: the PICK
                // stands outside its arms and an edge that names it crosses the branch's cut, while
                // the merge is a node of the region the branch is written in and runs once the arm
                // that is taken is done.
                runtime::gc_node_ref_t statement = runtime::kInvalidNodeRef;
                if (header->kind == runtime::GCNodeKind::Pick) {
                    statement = owner;
                } else if (runtime::ownsControlRegions(header->kind)) {
                    // A LOOP and an EACH are the same statement in this reading: what they own --
                    // a LOOP's condition and body, an EACH's condition and body -- are regions of
                    // this graph, so when those write, the owner is one of the writes of the region
                    // it stands in, and it is the owner an edge has to name (the regions it owns
                    // move with it). Asking `ownsControlRegions`, the predicate
                    // `GraphDraft::eraseNode` dissolves those regions by, rather than naming the
                    // kinds, is what keeps the next region owner from being forgotten here: this
                    // list said `Pick` and `Loop` and the `EACH` was missing from it, which is the
                    // one kind of mistake a written list makes -- it compiles, it runs, and nothing
                    // reports that a region owner was left out.
                    statement = owner;
                }
                if (statement == runtime::kInvalidNodeRef || !draft.alive(statement)) {
                    return false;
                }
                std::vector<runtime::gc_node_ref_t> &bucket =
                    chains[runtime::decidingRegionOf(view, statement)];
                if (std::ranges::find(bucket, statement) != bucket.end()) {
                    return false;
                }
                bucket.push_back(statement);
                return true;
            };
            for (bool grew = true; grew;) {
                grew = false;
                std::vector<uint32_t> owing;
                owing.reserve(chains.size());
                for (const auto &[region, writes] : chains) {
                    if (!writes.empty()) {
                        owing.push_back(region);
                    }
                }
                for (uint32_t region : owing) {
                    grew = markOwnerOf(region) || grew;
                }
                // A region that hands its own write out owes the same question as one that does
                // not: its owner runs only if the owner is a write of the region it stands in. The
                // owner is named by that region's gate when it has to be, and a region whose owner
                // already runs adds nothing -- `markOwnerOf` says whether it put anything new in.
                for (uint32_t region : carriedByOwner) {
                    grew = markOwnerOf(region) || grew;
                }
            }
            // One GATE, one region: its `norm` is the value the region hands out first and the
            // region's writes after it, in that order, with no edge between the writes (the
            // author's "这些写之间不加边"). Nothing is invented as a sync predecessor; an order
            // that has to be kept is `orderEffectsOnOneResource`'s, laid by the order the
            // statements are written in.
            //
            // The GATE has to be reachable from the graph's exit, or it carries nothing: the
            // execution walk refuses a region whose result nothing the exit depends on reads, and a
            // write hanging off an unreachable GATE would be exactly the silent effect the promise
            // is about. So the value the region hands out is re-pointed at the GATE -- the owner's
            // input where the owner reads it (the merge's `with`, the LOOP's), and the merge's
            // place in its block's chain where it does not (a branch written as a statement joins
            // no value). A region whose GATE can be made reachable neither way is left as it was.
            // The laying itself is one mechanism with two callers -- this build and a rewrite that
            // brings a region its first write (`graph.inline`) -- so it lives in the runtime and is
            // called from both (camel/runtime/region_roots.h, `layRegionGate`).
            const auto gateOf =
                [&](uint32_t region,
                    const std::vector<runtime::gc_node_ref_t> &writes) -> runtime::gc_node_ref_t {
                return runtime::layRegionGate(draft, region, writes);
            };
            // Ascending, so that the GATEs -- and the ids a dump prints -- are laid the same way
            // every time the same program is built.
            std::vector<uint32_t> owing;
            owing.reserve(chains.size());
            for (const auto &[region, writes] : chains) {
                if (!writes.empty()) {
                    owing.push_back(region);
                }
            }
            std::sort(owing.begin(), owing.end());
            for (uint32_t region : owing) {
                gateOf(region, chains.at(region));
            }
        }
    }
    effects().regionWrites_.clear();
}

void Builder::reportResourceViolation(
    const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised,
    const camel::core::sem::ResourceSignature &measured, camel::source::origin_id_t noteOrigin,
    const FunctionType *type) {
    // What the clause does not promise, said in the terms the clause is written in: the caller of
    // this function can see only the clause, so the report names the resources the body reaches
    // that the clause leaves out.
    //
    // `uses only [...]` is a restriction on every access, including reads: the first access the
    // selectors do not cover is named with its direction and the list it missed. The body's actual
    // set is beside the selectors in `promised`, so the covering question is asked against the
    // selectors alone (`onlyAllowsAccess`), not against the set.
    if (promised.onlySet) {
        std::string resource;
        bool write = false;
        for (const auto &use : measured.ambient) {
            if (use.modifiers.observed) {
                continue;
            }
            if (!sem::onlyAllowsAccess(
                    promised,
                    sem::writes(use.mode),
                    sem::ResourceClass::Ambient,
                    use.name)) {
                resource = sem::resourceDisplayName(use.name);
                write    = sem::writes(use.mode);
                break;
            }
        }
        if (resource.empty()) {
            for (const auto &use : measured.params) {
                if (use.cls == sem::ResourceClass::Handle && !sem::onlyAllowsAccess(
                                                                 promised,
                                                                 sem::writes(use.mode),
                                                                 sem::ResourceClass::Handle,
                                                                 use.name)) {
                    resource = use.name;
                    write    = sem::writes(use.mode);
                    break;
                }
            }
        }
        if (resource.empty()) {
            for (const sem::AnyUse &use : measured.anyOf) {
                if (!sem::onlyAllowsAccess(promised, sem::writes(use.mode), use.cls, {})) {
                    resource = std::format("any {}", sem::resourceClassName(use.cls));
                    break;
                }
            }
        }
        if (resource.empty() && measured.anyResource.has_value() &&
            !sem::onlyAllowsAccess(
                promised,
                sem::writes(*measured.anyResource),
                sem::ResourceClass::Unknown,
                {})) {
            // `*` is every resource: a `uses only` list that does not leave every resource in
            // (a writable `*` for a write or a read-modify-write, a plain `*` for a read) refuses
            // the body that reaches past it.
            resource = "*";
            write    = sem::writes(*measured.anyResource);
        }
        DiagnosticBuilder builder = diags_->of(SemanticDiag::UsesOnlyViolated);
        if (const auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
            const auto origin = graphOriginOf(graph);
            if (origin != camel::source::kInvalidOriginId) {
                builder.atOrigin(origin);
            }
        }
        if (noteOrigin != 0) {
            builder.relatedOrigin(
                noteOrigin,
                "the body reaches past the `uses only` list from here on: this is the first use "
                "the selectors do not cover");
        }
        // The report names a function slot the way its type spells it (`uses f`), through the one
        // signature printer the type text also uses.
        std::vector<std::string_view> names;
        if (type != nullptr) {
            names.reserve(type->argNamesCount());
            for (size_t i = 0; i < type->argNamesCount(); ++i) {
                names.push_back(type->argNameAt(i));
            }
        }
        camel::core::sem::SignatureText text;
        text.argNames = names;
        builder.commit(
            write ? "a write to" : "a read of",
            resource.empty() ? std::string("a resource") : resource,
            sem::toString(promised, text));
        return;
    }
    // A `pure` clause promises no write (design principles 3.3), so what broke it is a write and
    // only a write: a body that reads a handle's box or an external resource keeps the promise and
    // is not reported at all (`covers`), and where a write is reported beside those reads the
    // reads are not named -- the writer has nothing to fix in them.
    const bool purePromise = promised.pure();
    std::vector<std::string> unnamed;
    // A promise that names `any` at its target has already said it may reach anything: nothing the
    // body reaches is left out of it. So has a `*` that writes every resource, which leaves in
    // every class a promise cannot name. A resource promised with a mode leaves out another mode:
    // `uses var c` does not cover a read of `c` (design principles 3.3).
    const bool anyPromised =
        std::any_of(
            promised.anyOf.begin(),
            promised.anyOf.end(),
            [](const sem::AnyUse &use) {
                return use.cls == sem::ResourceClass::Unknown &&
                       sem::coversAccess(use.mode, sem::AccessMode::ReadModifyWrite);
            }) ||
        (promised.anyResource.has_value() &&
         sem::coversAccess(*promised.anyResource, sem::AccessMode::ReadModifyWrite));
    for (const auto &use : measured.ambient) {
        if (purePromise && !sem::writes(use.mode)) {
            continue;
        }
        const std::string name = use.name;
        const bool promisedUse =
            std::any_of(
                promised.ambient.begin(),
                promised.ambient.end(),
                [&](const auto &other) {
                    return other.name == name && sem::coversAccess(other.mode, use.mode);
                }) ||
            (promised.anyResource.has_value() &&
             sem::coversAccess(*promised.anyResource, use.mode));
        if (!promisedUse && !anyPromised) {
            unnamed.push_back(sem::resourceDisplayName(name));
        }
    }
    for ([[maybe_unused]] uint8_t capture : measured.captures) {
        if (!anyPromised) {
            // A capture is a variable of the function around this one: it lives longer than this
            // call, so writing it is an effect of this one too (design principles 3.3).
            unnamed.push_back("a variable it captured from the function around it");
        }
    }
    for (const sem::AnyUse &use : measured.anyOf) {
        if (purePromise && !sem::writes(use.mode)) {
            continue;
        }
        const bool covered = anyPromised ||
                             (promised.anyResource.has_value() &&
                              sem::coversAccess(*promised.anyResource, use.mode)) ||
                             std::any_of(
                                 promised.anyOf.begin(),
                                 promised.anyOf.end(),
                                 [&](const sem::AnyUse &promisedUse) {
                                     return (promisedUse.cls == use.cls ||
                                             promisedUse.cls == sem::ResourceClass::Unknown) &&
                                            sem::coversAccess(promisedUse.mode, use.mode);
                                 });
        if (!covered) {
            // A class the clause has no name for, or a cell of this function's own making that
            // outlives the call because a closure holding it was handed out.
            unnamed.push_back(std::format("any {}", sem::resourceClassName(use.cls)));
        }
    }
    if (measured.anyResource.has_value() &&
        !(promised.anyResource.has_value() &&
          sem::coversAccess(*promised.anyResource, *measured.anyResource))) {
        // `*` is every resource: a body that reaches every resource is not covered by a clause
        // that names some of them, and a read of every resource is not covered by a promise that
        // writes every one. The resource is named the way the walks name it -- an effect outside
        // the program -- since it has no name a clause could write.
        if (!purePromise || sem::writes(*measured.anyResource)) {
            unnamed.push_back("an effect outside the program");
        }
    }
    for (const auto &use : measured.params) {
        if (purePromise && !sem::writes(use.mode)) {
            continue;
        }
        const bool promisedUse =
            std::any_of(
                promised.params.begin(),
                promised.params.end(),
                [&](const auto &other) {
                    // The promise is the resource, not the parameter: one parameter can carry more
                    // than one (`var r` names the place it was handed and the box the place holds),
                    // so a use is promised only by an entry of its own class and name -- and only
                    // for the access it names (`uses var c` does not cover reading `c`).
                    return other.index == use.index && other.cls == use.cls &&
                           other.name == use.name && sem::coversAccess(other.mode, use.mode);
                }) ||
            (promised.anyResource.has_value() && use.cls != sem::ResourceClass::Variable &&
             sem::coversAccess(*promised.anyResource, use.mode));
        if (!promisedUse && !use.name.empty()) {
            unnamed.push_back(use.name);
        }
    }
    if (measured.external && !promised.external) {
        // A `pure` promise is broken by a write, and a read of an ambient resource carries
        // `external` with it: where the write is one of the named ambient resources, blaming the
        // reach outside would name the read instead of the write.
        if (!purePromise || measured.ambient.empty()) {
            unnamed.push_back("an effect outside the program");
        }
    }
    // One builder, mutated in place and committed once: `of` hands out a value, and assigning a
    // builder from the chain of another would copy state that is not meant to be copied.
    DiagnosticBuilder builder = diags_->of(SemanticDiag::UsesPromiseViolated);
    if (const auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
        const auto origin = graphOriginOf(graph);
        if (origin != camel::source::kInvalidOriginId) {
            builder.atOrigin(origin);
        }
    }
    if (noteOrigin != 0) {
        builder.relatedOrigin(
            noteOrigin,
            "the body reaches past the promise from here on: this is the first use the signature "
            "does not name");
    }
    std::sort(unnamed.begin(), unnamed.end());
    unnamed.erase(std::unique(unnamed.begin(), unnamed.end()), unnamed.end());
    builder.commit(
        graph->funcType()->toString(),
        unnamed.empty()
            ? std::string("an effect outside the program")
            : strutil::join(unnamed, ", ", [](const std::string &name) { return name; }));
}

void Builder::reportSpellingNotDeclared(const compile_graph_ptr_t &graph) {
    // The capability half of the same promise the resource check makes (design principles 10.4).
    // Anchored at the declaration, like the resource report, and with a note at the first node
    // whose own reach reads the spelling: that is the place the writer has to look at.
    camel::source::origin_id_t firstRead = 0;
    for (draft_node_ref_t id = 0; id < graph->view().nodeSlotCount(); ++id) {
        if (!graph->view().alive(id)) {
            continue;
        }
        const node_handle_t node = graph->view().ref(id);
        const auto reach         = nodeReachOf(graph.get(), id);
        if (!reach.has_value() || !reach->spelling) {
            continue;
        }
        firstRead = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
        break;
    }
    DiagnosticBuilder builder = diags_->of(SemanticDiag::SpellingNotDeclared);
    const auto sourceContext  = context_ ? context_->sourceContext() : nullptr;
    if (sourceContext != nullptr) {
        const auto origin = graphOriginOf(graph);
        if (origin != camel::source::kInvalidOriginId) {
            builder.atOrigin(origin);
        }
    }
    if (firstRead != 0) {
        builder.relatedOrigin(
            firstRead,
            "the first reading of the spelling in this body: it is what the type would have to "
            "declare");
    }
    // No type text: by the time this runs, a body that wrote no clause has its settled set written
    // to its type, so quoting the type here would show the very `spelling` the message says is
    // missing. The position is the declaration and the note is the read.
    builder.commit();
}

void Builder::reportResourceConflict(
    const ResourceConflict &conflict, DraftGraphBuilder *leftOwner, DraftGraphBuilder *rightOwner) {
    // Anchored at the declaration that wrote no clause when the two met: the position cannot repair
    // the one that already says what it writes, and a clause is the repair this asks for. Both are
    // named, because what the position needs is for the two to agree.
    DraftGraphBuilder *leftUnwritten  = conflict.leftUnwritten ? leftOwner : nullptr;
    DraftGraphBuilder *rightUnwritten = conflict.rightUnwritten ? rightOwner : nullptr;
    DraftGraphBuilder *anchor         = leftUnwritten != nullptr ? leftUnwritten : rightUnwritten;
    if (anchor == nullptr) {
        anchor = leftOwner != nullptr ? leftOwner : rightOwner;
    }
    if (anchor == nullptr) {
        return;
    }
    const auto nameOf = [](DraftGraphBuilder *graph, const camel::core::type::Type *type) {
        return graph != nullptr ? graph->name() : camel::core::type::typeToString(type);
    };
    DiagnosticBuilder builder = diags_->of(SemanticDiag::ResourceInferenceConflict);
    const auto sourceContext  = context_ ? context_->sourceContext() : nullptr;
    const auto originOf       = [&](DraftGraphBuilder *graph) {
        return sourceContext != nullptr && graph != nullptr ? graphOriginOf(graph)
                                                            : camel::source::kInvalidOriginId;
    };
    const auto origin = originOf(anchor);
    if (origin != camel::source::kInvalidOriginId) {
        builder.atOrigin(origin);
    }
    DraftGraphBuilder *other = anchor == leftOwner ? rightOwner : leftOwner;
    const auto otherOrigin   = originOf(other);
    if (otherOrigin != camel::source::kInvalidOriginId) {
        builder.relatedOrigin(
            otherOrigin,
            "the other value this position is given: the two have to write the same resources");
    }
    builder.commit(
        nameOf(leftOwner, conflict.left),
        nameOf(rightOwner, conflict.right),
        camel::core::type::typeToString(conflict.left),
        camel::core::type::typeToString(conflict.right));
}

void Builder::reportDroppedEffectsOfBodies() {
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (isDeclarationCheckGraph(graph)) {
            continue;
        }
        reportDroppedEffects(graph);
    }
    currentUnit()->builtBodies.clear();
    // Every body of this unit has been reported: what a `fail` left behind is answered, and the
    // entries of a graph nothing reports (a body of a library that was not built here) are not
    // this unit's to keep.
    statementsAfterFail_.clear();
}

void Builder::reportDroppedEffects(const compile_graph_ptr_t &graph) {
    auto &draft = graph->transaction().edit();
    // What the exit depends on, through data, control and sync edges, is a settled fact of the
    // effect analysis; this report reads it rather than walking the graph again. An empty set means
    // the body did not build (an error was reported).
    const auto &needed = effects().neededNodesOf(graph.get());
    if (needed.empty()) {
        return;
    }
    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    // A write to a variable whose value nothing reads (design principles 3.1 and 3.5:
    // assigning to a `var` is not an effect). What such a write drops is a value, and a
    // dropped value is what this says: the same thing one rule says about any value nobody uses
    // (UnusedPureResult, UnusedFallibleValue), and never a word about an effect. A write is not an
    // effect, and whether the statement it stands in runs is a fact about that statement, not about
    // this value (design principles 3.1 and 3.3: a write of a handle is
    // used by the region it is written into, by the same rule as an outside write).
    //
    // What makes such a write's value dead is that no read takes it, and the walk above does not
    // answer that: it answers whether a read goes *through the write's own node*. There are two
    // ways a read takes the value and leaves that node with no user of its own.
    //
    // The first is the fold (Builder::collapseNonEscapingVariableReads): a read of a `var` the
    // builder could keep out of a cell takes the value the write stores and not the write -- the
    // read is handed the write's second operand -- so the write's node ends up with no consumer
    // while the value it stored is read by everything after it. Asking the walk alone reported
    // exactly those writes (`t = t + 1` followed by a read of `t`, the ordinary way a counter is
    // written), which made the warning contradict its own text and `-Werror` refuse a legal
    // program.
    //
    // The second is a `sync` body, which chains every statement into the next one's CTRL and SYNC
    // inputs: the walk `needed` stands for holds a store whose result nobody reads.
    //
    // So the value is read when any of these holds: the node computing the stored value has a user
    // other than the write; the write has a user that takes its result as a value; or the stored
    // value is a root the walk started from (the result of a body is a node and not an edge to one
    // -- `setGraphReturnFromResult` names `returnNode` as the value itself -- so a returned value
    // has no user to be found). A compound assignment (`+=`, `-=`, ...) computes the value it
    // stores itself, so it has no operand to ask about and the walk is its whole answer.
    const auto storedValueIsRead = [&](draft_node_ref_t writeId, GCT::AssignmentForm form) {
        if (form != GCT::AssignmentForm::Plain) {
            return false;
        }
        const auto operands = draft.normInputsOf(writeId);
        if (operands.size() < 2) {
            return false;
        }
        // The stored value itself, taken by anything that is not this write.
        for (auto users : {draft.normUsersOf(operands[1]), draft.withUsersOf(operands[1])}) {
            for (draft_node_ref_t user : users) {
                if (user != writeId && draft.alive(user)) {
                    return true;
                }
            }
        }
        // The write's result, taken as a value: every read standing after it. Another store of the
        // same variable is not a read -- `t = 1; t = 2` hands the cell's state on and reads neither
        // value -- so a store is skipped.
        for (auto users : {draft.normUsersOf(writeId), draft.withUsersOf(writeId)}) {
            for (draft_node_ref_t user : users) {
                if (!draft.alive(user)) {
                    continue;
                }
                node_handle_t userNode = draft.ref(user);
                if (nodeKindOf(userNode) != runtime::GCNodeKind::Oper) {
                    return true;
                }
                if (!writeNodes_.contains(userNode)) {
                    return true;
                }
            }
        }
        // The stored value as a root of the walk, asked only of a write the walk does not hold: a
        // write it does hold hands its own operand into the set, and that says nothing about a
        // read.
        return !needed.contains(writeId) && needed.contains(operands[1]);
    };
    // Whether this graph is the whole story of the cell a write stores into: a cell of this graph,
    // not a `var` parameter (a `Port`, whose value the caller reads after the call: `func swap(var
    // x: int, v: int)` stores `v` for its caller and nothing in its own body reads it), and used by
    // no one but the writes of this body. Any other user -- a read of the cell, a closure that
    // captured it, a call it was handed to as a `var` argument -- is a way for the value to be read
    // that this graph cannot see, and then nothing here can say the value is read by nobody.
    const auto cellIsThisGraphsAlone = [&](draft_node_ref_t writeId) {
        const auto operands = draft.normInputsOf(writeId);
        if (operands.empty()) {
            return false;
        }
        const draft_node_ref_t cell = operands[0];
        if (!draft.isNamedBy(draft.ref(cell)) || !draft.alive(cell)) {
            return false;
        }
        if (nodeKindOf(draft.ref(cell)) == runtime::GCNodeKind::Port) {
            return false;
        }
        for (auto users : {draft.normUsersOf(cell), draft.withUsersOf(cell)}) {
            for (draft_node_ref_t user : users) {
                if (!draft.alive(user)) {
                    continue;
                }
                node_handle_t userNode = draft.ref(user);
                if (nodeKindOf(userNode) != runtime::GCNodeKind::Oper) {
                    return false;
                }
                if (!writeNodes_.contains(userNode)) {
                    return false;
                }
            }
        }
        return true;
    };
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        if (graph == programAssembly().root &&
            !(id < programAssembly().rootNodeOwners.size() &&
              programAssembly().rootNodeOwners[id] == currentUnit())) {
            continue; // another module's top-level write, reported by that module's own pass
        }
        node_handle_t node = draft.ref(id);
        if (nodeKindOf(node) != runtime::GCNodeKind::Oper) {
            continue;
        }
        const oper_idx_ptr_t *target = graph->operTarget(node);
        // Which node's declaration this walk would look the write up in. A statement a pass wrote
        // by URI alone records none here, and the walk has nothing to ask about it: it is not one
        // of the stores this builder made, which the lookup just below already says of every
        // node it did not write.
        if (target == nullptr) {
            continue;
        }
        // The stores this builder made: a node of another kind, an ordinary call, or a store of
        // another body is not one of them.
        const auto write = writeNodes_.find(node);
        if (write == writeNodes_.end()) {
            continue;
        }
        if (storedValueIsRead(id, write->second)) {
            continue;
        }
        // A write that does not run cannot have a reader: nothing it would store is ever there, so
        // the report stands wherever the cell lives. A write that runs is another matter. Then,
        // when its cell leaves this graph -- a `var` parameter a caller reads after the call, a
        // module-level `var` another body reads -- some read this graph cannot see may take the
        // value, and nothing here can say it is read by nobody. A `sync` block is where a write
        // whose value nobody reads still runs, because it is a statement of the chain; that is why
        // this is asked of the write that runs and not of the walk above, which holds it there.
        if (needed.contains(id) && !cellIsThisGraphsAlone(id)) {
            continue;
        }
        camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
        if (origin == camel::source::kInvalidOriginId && sourceContext) {
            origin = graphOriginOf(graph);
        }
        diags_->of(SemanticDiag::UnusedAssignedValue).atOrigin(origin).commit();
    }
    // A write to a `var` built as a value stores nothing: the
    // name is rebound to the value, so the value nobody reads is a value node with no user, and
    // that is the same fact the check above reads off a store that the graph no longer has. A
    // value the region goes on to hand on -- the body's result, a statement of a sync chain -- is
    // seeded into `needed` and is read; a value nothing takes at all is the dropped one. What is
    // reported, and where, is what the store's own report said: the assignment as written.
    for (const auto &[value, origin] : ssa_.writes()) {
        if (value == nullptr || nodeGraphOf(value) != graph.get() ||
            needed.contains(nodeIdOf(value))) {
            continue;
        }
        bool read = false;
        for (auto users :
             {draft.normUsersOf(nodeIdOf(value)), draft.withUsersOf(nodeIdOf(value))}) {
            for (draft_node_ref_t user : users) {
                if (draft.alive(user)) {
                    read = true;
                    break;
                }
            }
            if (read) {
                break;
            }
        }
        if (read) {
            continue;
        }
        diags_->of(SemanticDiag::UnusedAssignedValue).atOrigin(origin).commit();
    }
    // A `fail` written as a statement whose value nothing takes (design principles 3.6).
    // It gives no value and is no
    // effect of its own, so where its value is not wanted nothing runs it and the fault is never
    // raised -- which is what the writer has to be told, because the program was meant to stop
    // there. Inside a `sync` block the statement is on the chain and runs; on the path the data
    // takes its value is wanted. The warning is its own so that a `fail` is not read as a call
    // with an effect.
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id) || needed.contains(id)) {
            continue;
        }
        if (graph == programAssembly().root &&
            !(id < programAssembly().rootNodeOwners.size() &&
              programAssembly().rootNodeOwners[id] == currentUnit())) {
            continue; // another module's top-level `fail`, reported by that module's own pass
        }
        node_handle_t node = draft.ref(id);
        if (!isFailCall(node)) {
            continue;
        }
        camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
        if (origin == camel::source::kInvalidOriginId && sourceContext) {
            origin = graphOriginOf(graph);
        }
        diags_->of(SemanticDiag::FailNotExecuted)
            .atOrigin(origin)
            .commit("nothing needs it and it is not in a sync block");
    }
    // The statements a `fail` of this block leaves behind (design principles 3.6):
    // they are reached only if the `fail` is not run at all, which the walk
    // over `needed` above has just answered -- a `fail` nothing needs does not run, and then these
    // statements do run (FailNotExecuted tells the writer why). Where the `fail` is needed, it
    // raises its fault first and nothing after it is reached, whatever the statements are.
    for (const StatementsAfterFail &after : statementsAfterFail_) {
        if (after.fail == nullptr || after.statements.empty() || after.graph != graph) {
            continue;
        }
        if (!needed.contains(nodeIdOf(after.fail))) {
            continue;
        }
        for (camel::source::origin_id_t origin : after.statements) {
            diags_->of(SemanticDiag::StatementAfterFail).atOrigin(origin).commit();
        }
    }
    // A stream whose type writes a resource is a recipe: each consumer runs it and writes again.
    // A loop read by its state name after the loop has one consumer in the loop's stream and one in
    // that read, and an explicit consumer beside it has one more. The warning stands at the stream
    // the consumers read and points at two of them; one consumer, or a stream whose type writes
    // nothing, is not this fact.
    {
        struct StreamConsumer {
            std::string what;
            camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        };
        const auto writesThrough = [](const Type *type) {
            bool writes = false;
            forEachStreamInSpace(const_cast<Type *>(type), [&](const StreamType *stream) {
                writes = writes || sem::writesForTheRegion(stream->resources());
            });
            return writes;
        };
        const auto peelGates = [&](node_handle_t node) {
            while (nodeIsKind(node, runtime::GCNodeKind::Gate)) {
                const auto inputs = normInputsOf(node);
                if (inputs.empty()) {
                    break;
                }
                node = nodeDraftOf(node)->ref(inputs.front());
            }
            return node;
        };
        // A local repetition's stream is open until a function returns it
        // (`resolveOpenReturnStream` fills the return), so its type alone does not name the
        // resources its rounds touch. Measure the producer the way that pass does, with the regions
        // the repetition owns, so a write stream is recognized at the place it is written.
        const auto streamNodeWrites = [&](node_handle_t node) {
            node       = peelGates(node);
            Type *type = nodeTypeOf(node);
            if (type == nullptr) {
                return false;
            }
            if (writesThrough(type)) {
                return true;
            }
            const runtime::GCNodeKind kind = nodeKindOf(node);
            if (kind != runtime::GCNodeKind::Loop && kind != runtime::GCNodeKind::Each) {
                return false;
            }
            const auto measured = nodeReachOf(graph.get(), nodeIdOf(node), nullptr, nodeIdOf(node));
            return measured.has_value() && sem::writesForTheRegion(*measured);
        };
        const auto iteratesASpace = [&](node_handle_t node) {
            const runtime::GCNodeKind kind = nodeKindOf(node);
            if (kind == runtime::GCNodeKind::Each) {
                return true;
            }
            if (kind != runtime::GCNodeKind::Loop) {
                return false;
            }
            const auto payload = nodeDraftOf(node)->payloadOf(nodeIdOf(node));
            if (payload.size() < sizeof(runtime::GCLoopBody)) {
                return false;
            }
            const auto *body = reinterpret_cast<const runtime::GCLoopBody *>(payload.data());
            return camel::core::loopHasIterable(body->kind);
        };
        std::unordered_map<draft_node_ref_t, std::vector<StreamConsumer>> consumers;
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            node_handle_t node             = draft.ref(id);
            const runtime::GCNodeKind kind = nodeKindOf(node);
            draft_node_ref_t space         = runtime::kInvalidNodeRef;
            std::string what;
            if (kind == runtime::GCNodeKind::Loop || kind == runtime::GCNodeKind::Each) {
                if (!iteratesASpace(node)) {
                    continue;
                }
                // A repetition whose own value is a stream is a recipe until a consumer needs it;
                // only then does it read the stream its space names.
                const Type *valueType = valueTypeOf(nodeTypeOf(node));
                if (valueType != nullptr && valueType->code() == TypeCode::Stream &&
                    !needed.contains(id)) {
                    continue;
                }
                const auto inputs = draft.normInputsOf(id);
                if (inputs.empty()) {
                    continue;
                }
                space = inputs.front();
                if (!streamNodeWrites(draft.ref(space))) {
                    continue;
                }
                what = kind == runtime::GCNodeKind::Loop ? "a loop" : "an each";
            } else if (kind == runtime::GCNodeKind::Oper) {
                const oper_idx_ptr_t *target = graph->operTarget(node);
                if (target == nullptr || *target == nullptr) {
                    continue;
                }
                const camel::core::SequenceUse use =
                    camel::core::OperatorTable::instance().sequenceUseOf((*target)->oper());
                if (use != camel::core::SequenceUse::Last &&
                    use != camel::core::SequenceUse::LastOr &&
                    use != camel::core::SequenceUse::Count) {
                    continue;
                }
                // A read of a sequence's terminal consumes the stream only when its value is
                // needed: a state name the program binds and never reads leaves the ending node
                // with no reader of its value, while a read written for its value needs it.
                if (!needed.contains(id)) {
                    continue;
                }
                const auto inputs = draft.normInputsOf(id);
                if (inputs.empty()) {
                    continue;
                }
                space = inputs.front();
                if (!streamNodeWrites(draft.ref(space))) {
                    continue;
                }
                what = "the read of a loop's state after the loop";
            } else {
                continue;
            }
            camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(graph);
            }
            consumers[nodeIdOf(peelGates(draft.ref(space)))].push_back({std::move(what), origin});
        }
        for (const auto &[space, uses] : consumers) {
            if (uses.size() < 2) {
                continue;
            }
            node_handle_t producer = draft.ref(space);
            camel::source::origin_id_t origin =
                nodeDraftOf(producer)->nodeOrigin(nodeIdOf(producer));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(graph);
            }
            auto report = diags_->of(SemanticDiag::StreamConsumedTwice).atOrigin(origin);
            report.relatedOrigin(uses[0].origin, "the first consumer of the stream is here");
            report.relatedOrigin(uses[1].origin, "the second consumer of the stream is here");
            report.commit(uses[0].what, uses[1].what);
        }
        // What the exit reads as a value, ignoring sync edges: a stream loop that is only ordered
        // before the next statement is still a recipe nothing runs. A value read by any node, or
        // handed on by the graph, is a consumer's stream and not this report.
        std::unordered_set<draft_node_ref_t> valueNeeded;
        {
            std::vector<draft_node_ref_t> valueWork;
            for (draft_node_ref_t root :
                 {draft.outputNode(), draft.exitNode(), draft.returnNode()}) {
                if (root != runtime::kInvalidNodeRef && valueNeeded.insert(root).second) {
                    valueWork.push_back(root);
                }
            }
            while (!valueWork.empty()) {
                const draft_node_ref_t id = valueWork.back();
                valueWork.pop_back();
                for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
                    for (draft_node_ref_t input : inputs) {
                        if (valueNeeded.insert(input).second) {
                            valueWork.push_back(input);
                        }
                    }
                }
            }
        }
        // A data reader that nothing needs is not a consumer: a bound name, or a value the
        // program drops, does not run the stream. Only readers that themselves run count. A JOIN
        // segment runs as part of its JOIN, so its readers count even though the JOIN's data walk
        // does not reach into the segment.
        std::unordered_set<draft_node_ref_t> dataUsers;
        auto withinJoin = [&](draft_node_ref_t id) {
            for (uint32_t region = draft.nodeRegion(id); region != 0;
                 region          = draft.region(region).parent) {
                const draft_node_ref_t owner = draft.region(region).owner;
                if (owner != runtime::kInvalidNodeRef && draft.alive(owner) &&
                    nodeKindOf(draft.ref(owner)) == runtime::GCNodeKind::Join) {
                    return true;
                }
            }
            return false;
        };
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id) ||
                (!needed.contains(id) && !valueNeeded.contains(id) && !withinJoin(id))) {
                continue;
            }
            for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
                for (draft_node_ref_t input : inputs) {
                    dataUsers.insert(input);
                }
            }
        }
        // The other side of the same fact: a write stream no consumer reads and the graph does not
        // hand on is a recipe nothing runs. A stream a consumer or the graph's exit reaches is not
        // this report; valueNeeded and dataUsers carry through the consumers and the exit.
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id) || valueNeeded.contains(id) || dataUsers.contains(id)) {
                continue;
            }
            // A stream that is a JOIN segment's value is consumed by that JOIN: `needed` follows
            // data edges, and a JOIN's segments are regions rather than data inputs, so the walk
            // above does not reach them. The JOIN's own result is what carries the reads.
            if (withinJoin(id)) {
                continue;
            }
            node_handle_t node = draft.ref(id);
            if (nodeIsKind(node, runtime::GCNodeKind::Gate)) {
                continue;
            }
            const Type *type = valueTypeOf(nodeTypeOf(node));
            if (type == nullptr || type->code() != TypeCode::Stream) {
                continue;
            }
            if (!streamNodeWrites(node) || consumers.contains(nodeIdOf(peelGates(node)))) {
                continue;
            }
            camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(graph);
            }
            diags_->of(SemanticDiag::StreamWritesUnread).atOrigin(origin).commit();
        }
    }
}

std::vector<RuleCondition> Builder::ruleConditionsIn(
    const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
    bool ownedByUnit) const {
    std::vector<RuleCondition> conditions;
    if (graph == nullptr || !visited.insert(graph.get()).second) {
        return conditions;
    }
    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    const auto &draft  = graph->transaction().graph();
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        if (ownedByUnit && id < programAssembly().rootNodeOwners.size() &&
            programAssembly().rootNodeOwners[id] != currentUnit()) {
            // Another module's top-level value: its own pass over the root graph reports it.
            continue;
        }
        const node_handle_t node = draft.ref(id);
        if (nodeIsKind(node, runtime::GCNodeKind::Func)) {
            // A rule written inside a function: its maker call is in that function's graph.
            std::vector<RuleCondition> inner =
                ruleConditionsIn(graph->funcTarget(node), visited, false);
            for (RuleCondition &found : inner) {
                conditions.push_back(std::move(found));
            }
            continue;
        }
        if (!nodeIsKind(node, runtime::GCNodeKind::Oper)) {
            continue;
        }
        const oper_idx_ptr_t *op = graph->operTarget(node);
        // A maker call a pass wrote by URI alone records no declaration here; this walk names the
        // rules it can see declared, and there is no declaration to see for that one.
        if (op == nullptr) {
            continue;
        }
        const camel::core::ConstructedOperators &constructed = camel::core::constructedOperators();
        const camel::core::OperId maker                      = (*op)->oper();
        const bool conditional                               = maker == constructed.ruleWhenMaker;
        // A rule with no condition: its maker is `rewrite:rule`. A rule whose right side is an
        // action block (`=> edit { … }`) has a block whose effect type is checked here, the same
        // way a condition's is; the plain maker is therefore read too.
        const bool plain = maker == constructed.ruleMaker;
        // `__rule_generic(name, two_way, needs, consts, <the key of its module>)`: a rule whose
        // head declares type parameters has no condition function to look at here, because what
        // its sides are is decided per type tuple. Its template's body is scanned instead, and the
        // instance it was asked for is checked where it is made.
        const bool generic = maker == constructed.ruleGenericMaker;
        if (!conditional && !plain && !generic) {
            continue;
        }
        // Where the rule is written: the maker call is the declaration (`rule ...`), so its
        // position is the one an editor jumps to from the effect.
        camel::source::origin_id_t where = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
        if (where == camel::source::kInvalidOriginId && sourceContext) {
            where = graphOriginOf(graph);
        }
        if (generic) {
            const auto arguments = draft.normInputsOf(id);
            const std::optional<slot_t> id =
                arguments.empty() ? std::nullopt : staticValueOf(draft.ref(arguments.back()));
            const GenericRuleEntry *entry =
                id.has_value() && context_ != nullptr
                    ? genericRuleEntry(*context_, static_cast<uint64_t>(*id))
                    : nullptr;
            if (entry != nullptr) {
                conditions.push_back(RuleCondition{nullptr, where, entry});
            }
            continue;
        }
        // The maker's arguments: name, two_way, needs, consts, lhs, rhs[, when][, action]. An
        // action rule carries one more argument, a `true` bool that says the right side is a block
        // the engine runs over the draft rather than a pattern it builds.
        const auto arguments = draft.normInputsOf(id);
        bool action          = false;
        if ((conditional && arguments.size() == 8) || (plain && arguments.size() == 7)) {
            const std::optional<slot_t> flag = staticValueOf(draft.ref(arguments.back()));
            action = flag.has_value() &&
                     camel::core::rtdata::fromSlot<camel::core::rtdata::Bool>(*flag) != 0;
        }
        // The rule's name is the maker's first argument.
        std::string ruleName;
        if (!arguments.empty()) {
            const std::optional<slot_t> value = staticValueOf(draft.ref(arguments.front()));
            if (value.has_value()) {
                if (const auto *text = camel::core::rtdata::fromSlot<const ::String *>(*value)) {
                    ruleName = std::string(text->view());
                }
            }
        }
        // The condition and the action block are the arguments that are the rule's functions. The
        // rule declaration marked them in the syntax tree, and the mark travelled to their graphs;
        // a function the program wrote is not one of them whatever its name ends with. A rule value
        // is a constant, so its sides are static function values (a direct call of the side, or
        // the value the call passes).
        const auto conditionOf = [&](node_handle_t argument) -> compile_graph_ptr_t {
            Type *type = nodeTypeOf(argument);
            if (type == nullptr || type->code() != TypeCode::Function) {
                return nullptr;
            }
            if (nodeIsKind(argument, runtime::GCNodeKind::Bind) ||
                nodeIsKind(argument, runtime::GCNodeKind::Func)) {
                return graph->funcTarget(argument);
            }
            const std::optional<slot_t> value = staticValueOf(argument);
            if (!value.has_value()) {
                return nullptr;
            }
            // A transform's value names a graph of its own program, not one of this program's
            // (StaticProgramFunction, static_function.h).
            auto *held = camel::core::rtdata::fromSlot<camel::core::rtdata::Object *>(*value);
            if (!isStaticFunction(held)) {
                return nullptr;
            }
            auto *function = camel::core::rtdata::fromSlot<StaticFunction *>(*value);
            return function != nullptr ? function->graph() : nullptr;
        };
        for (draft_node_ref_t ref : draft.normInputsOf(id)) {
            const compile_graph_ptr_t condition = conditionOf(draft.ref(ref));
            if (condition == nullptr) {
                continue;
            }
            const std::string name = ruleName.empty() ? condition->name() : ruleName;
            if (condition->view().ruleSide() == camel::runtime::GraphRuleSide::Condition) {
                conditions.push_back(RuleCondition{condition, where, nullptr, nullptr, name});
            } else if (
                action && condition->view().ruleSide() == camel::runtime::GraphRuleSide::Right) {
                // An action rule's right side is the block: its effect type is checked the way the
                // condition's is, with the draft it edits let through.
                conditions.push_back(RuleCondition{nullptr, where, nullptr, condition, name});
            }
        }
    }
    return conditions;
}

std::string Builder::describeEffect(
    const compile_graph_ptr_t &inside, node_handle_t effect, bool insideACall) const {
    std::string subject;
    const runtime::GCNodeKind kind = nodeKindOf(effect);
    if (kind == runtime::GCNodeKind::Oper) {
        // The name a declaration gives the call. A call a pass wrote by URI alone records no
        // declaration here, so the report names it the way it names a node of a kind it has no name
        // for -- the position the effect is reported at is the same either way.
        if (const oper_idx_ptr_t *op = inside->operTarget(effect); op != nullptr) {
            subject = std::format("The call of '{}'", (*op)->name());
        } else {
            subject = "The effect";
        }
    } else if (kind == runtime::GCNodeKind::Func) {
        subject = std::format("The call of '{}'", inside->funcTarget(effect)->name());
    } else if (kind == runtime::GCNodeKind::Pick || kind == runtime::GCNodeKind::Loop) {
        // The two structural nouns the report names by their kind word, read from the table
        // (`node_kind.h`, `displayName`): a call is named by its target instead, and what is left
        // keeps the effect fallback.
        subject = std::format("The {}", runtime::kindFactsOf(kind).displayName);
    } else {
        subject = "The effect";
    }
    if (insideACall) {
        // Inside a function the condition calls: the position of the effect is in that
        // function, and the report says which one so that the condition is still found.
        subject = std::format("{} in the function '{}'", subject, inside->name());
    }
    return subject;
}

bool Builder::calleeIsGeneric(const std::string &name) const {
    return !name.empty() && genericAt(name).has_value();
}

bool Builder::operatorGroupWrites(const std::string &name) const {
    const auto &table = camel::core::OperatorTable::instance();
    for (const std::string &uri : table.groupOperators(name)) {
        // A read of an ambient resource or a handle is a dependency, not a write: the same
        // question the region and top-level checks ask (`sem::writesForTheRegion`). An operator
        // whose own declaration writes nothing but whose function operand decides what it reaches
        // has no value here to ask, so the template answers conservatively.
        if (table.writesForTheRegion(uri)) {
            return true;
        }
        if (const auto id = table.lookup(uri); id.has_value()) {
            if (const auto *facts = table.semantics(*id);
                facts != nullptr && facts->resources && !facts->resources->functionSlots.empty()) {
                return true;
            }
        }
    }
    return false;
}

TemplateEffect Builder::effectOfConditionTemplate(const GenericRuleEntry &entry) {
    TemplateEffect effect;
    const auto tmpl = std::static_pointer_cast<GenericTemplate>(entry.when);
    if (tmpl == nullptr || tmpl->func == nullptr || tmpl->func->size() < 2) {
        return effect;
    }
    // The condition of a rule whose head declares type parameters is a template: its body is
    // built once per type tuple, and where the rule is written only the tree the declaration
    // wrote exists. Reading that tree is what finds the writes the rule itself commits: a call of
    // a function that is not generic is followed into the graph of that function (the same
    // question `effectOfGraph` asks of a built body), and a call of a generic function is left to
    // the instance, where the type arguments decide which candidate it takes. A read of the
    // program is not a write.
    std::unordered_set<const void *> visited;
    std::function<bool(const GCT::node_ptr_t &)> walk = [&](const GCT::node_ptr_t &node) {
        if (node == nullptr) {
            return false;
        }
        if (node->type() == GCT::NodeKind::LINK) {
            const std::string callee = writtenCallName(node);
            if (!callee.empty() && !calleeIsGeneric(callee)) {
                if (operatorGroupWrites(callee)) {
                    effect.found   = true;
                    effect.subject = std::format("The call of '{}'", callee);
                    effect.origin  = node->origin();
                    return true;
                }
                if (const auto graphs = graphsAt(callee); graphs.has_value()) {
                    bool promisesWrite = false;
                    for (const compile_graph_ptr_t &graph : *graphs.value()) {
                        compile_graph_ptr_t inside;
                        const node_handle_t found = effectOfGraph(graph, visited, inside);
                        if (found == nullptr) {
                            const FunctionType *type =
                                graph != nullptr ? graph->funcType() : nullptr;
                            const auto &declared =
                                type != nullptr ? type->resources() : sem::ResourceSignature{};
                            promisesWrite =
                                promisesWrite ||
                                declared.mode != sem::ResourceSignature::Mode::Concrete ||
                                sem::writesForTheRegion(declared);
                            continue;
                        }
                        effect.found   = true;
                        effect.subject = describeEffect(inside, found, true);
                        effect.origin  = nodeDraftOf(found)->nodeOrigin(nodeIdOf(found));
                        if (effect.origin == camel::source::kInvalidOriginId) {
                            effect.origin = node->origin();
                        }
                        return true;
                    }
                    if (promisesWrite) {
                        effect.found   = true;
                        effect.subject = std::format("The call of '{}'", callee);
                        effect.origin  = node->origin();
                        return true;
                    }
                }
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (walk(node->at(i))) {
                return true;
            }
        }
        return false;
    };
    walk(tmpl->func->at(1));
    return effect;
}

node_handle_t Builder::effectOfGraph(
    const compile_graph_ptr_t &graph, std::unordered_set<const void *> &visited,
    compile_graph_ptr_t &inside) {
    if (graph == nullptr || !visited.insert(graph.get()).second) {
        return nullptr;
    }
    const auto &draft = graph->transaction().graph();
    // A node's own write: the region and top-level question `writesOutsideAtLoad` asks of the
    // node's declaration or inferred signature. A read of the graph or of a fact is a dependency,
    // not a write, so it is not an effect of the condition. A branch and a loop own regions whose
    // writes are nodes of their own in the same draft, and are found by the walk below: the
    // branch itself is not a write.
    struct PendingCall {
        node_handle_t node;
        compile_graph_ptr_t callee;
    };
    std::vector<PendingCall> calls;
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const node_handle_t node = draft.ref(id);
        const runtime::GCNodeKind kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Func) {
            compile_graph_ptr_t callee = graph->funcTarget(node);
            if (callee != nullptr && callee->isCachedPlaceholder()) {
                // The unit the cache served has no body here: the write this call runs is in the
                // function the record's body holds, whose nodes are not in this program yet. The
                // function's declaration in its source says what the body does and where, and a
                // body the record's owner read is the same text the cold compile built, so the
                // report reads the write and its position the way the cold compile does. A body
                // that cannot be read leaves the call node as the write.
                if (const compile_graph_ptr_t body = conditionCalleeBody(callee); body != nullptr) {
                    callee = body;
                }
            }
            if (callee != nullptr) {
                calls.push_back(PendingCall{node, callee});
            }
            continue;
        }
        if (kind == runtime::GCNodeKind::Pick || kind == runtime::GCNodeKind::Loop) {
            continue;
        }
        if (writesOutsideAtLoad(graph.get(), node)) {
            inside = graph;
            return node;
        }
    }
    // The write a call runs is in the function it calls, and that node is what the report points
    // at. A signature that promises a write and a body the walk cannot show one in (a declared
    // write, or a signature the builder could not write down) is the write at the call itself.
    for (const PendingCall &call : calls) {
        if (const node_handle_t node = effectOfGraph(call.callee, visited, inside);
            node != nullptr) {
            return node;
        }
    }
    for (const PendingCall &call : calls) {
        if (writesOutsideAtLoad(graph.get(), call.node)) {
            inside = graph;
            return call.node;
        }
    }
    return nullptr;
}

namespace {
/// Whether a function type's resources say that it writes something outside the draft an action
/// rule's block edits (graph-editing README 16.4). The block may write its own draft -- a
/// Handle-class use of `graph::draft`, the draft its node handles name -- and an `observed`
/// resource, the debug channel; everything else that writes (a resource the program does not own,
/// a cell the block captured, a value it was handed that the program owns, an unnamed or
/// conservative signature) is an effect an application could not take back.
bool actionWritesOutsideDraft(const sem::ResourceSignature &signature) {
    using sem::ResourceClass;
    if (signature.external && signature.params.empty() && signature.ambient.empty() &&
        signature.anyOf.empty()) {
        return true;
    }
    for (const sem::ResourceSignature::ParamUse &use : signature.params) {
        if (!sem::writes(use.mode)) {
            continue;
        }
        if (use.cls == ResourceClass::Handle && use.name == sem::kGraphDraftResourceName) {
            continue;
        }
        if (use.cls == ResourceClass::Handle || use.cls == ResourceClass::Variable ||
            use.cls == ResourceClass::Object || use.cls == ResourceClass::Foreign ||
            sem::reachesOutside(use.cls)) {
            return true;
        }
    }
    for (const sem::ResourceSignature::AmbientUse &use : signature.ambient) {
        if (sem::writes(use.mode) && !use.modifiers.observed) {
            return true;
        }
    }
    for (const sem::AnyUse &use : signature.anyOf) {
        if (sem::writes(use.mode) &&
            (use.cls == ResourceClass::Handle || sem::reachesOutside(use.cls))) {
            return true;
        }
    }
    // `*` writes every resource, the draft and the resources outside it alike: an action can not
    // take that write back either (`uses var *`, `process::exit`).
    if (signature.anyResource.has_value() && sem::writes(*signature.anyResource)) {
        return true;
    }
    return false;
}

/// The write an action block has outside its draft, named as the report's subject.
std::string describeActionEffect(const sem::ResourceSignature &signature) {
    using sem::ResourceClass;
    for (const sem::ResourceSignature::AmbientUse &use : signature.ambient) {
        if (sem::writes(use.mode) && !use.modifiers.observed) {
            return std::format("it writes '{}'", use.name);
        }
    }
    for (const sem::ResourceSignature::ParamUse &use : signature.params) {
        if (!sem::writes(use.mode) ||
            (use.cls == ResourceClass::Handle && use.name == sem::kGraphDraftResourceName)) {
            continue;
        }
        return "it writes a value it was handed that the draft does not own";
    }
    return "it calls something whose effects reach outside the draft";
}
} // namespace

void Builder::reportEffectfulConditions() {
    // A rule of a module's top level is a value of the root graph, and one written inside a
    // function is in that function's graph; the bodies of the module are still here (the dropped
    // effects of the same step clear them). The root graph holds the top levels of every module,
    // so a rule reported from it is the one `currentUnit()` wrote
    // (`programAssembly().rootNodeOwners`).
    std::vector<compile_graph_ptr_t> roots = currentUnit()->builtBodies;
    std::erase_if(roots, [&](const compile_graph_ptr_t &graph) {
        return isDeclarationCheckGraph(graph);
    });
    roots.push_back(programAssembly().root);
    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    std::unordered_set<const void *> searched;
    const auto report = [&](const std::string &subject,
                            const std::string &rule,
                            camel::source::origin_id_t origin,
                            camel::source::origin_id_t where) {
        auto diagnostic = diags_->of(SemanticDiag::EffectInRuleCondition).atOrigin(origin);
        if (where != camel::source::kInvalidOriginId) {
            // Where the rule is written: the effect is what the report is about, and the rule is
            // what makes it one, so an editor offers both places.
            diagnostic.relatedOrigin(where, std::format("the rule '{}' is declared here", rule));
        }
        diagnostic.commit(subject, rule);
    };
    // An action block's write outside the draft: the rule is where the report goes, because the
    // block has no one node of this program to point at -- its signature is what says it.
    const auto reportAction =
        [&](const std::string &subject, const std::string &rule, camel::source::origin_id_t where) {
            diags_->of(SemanticDiag::EffectInRuleAction).atOrigin(where).commit(rule, subject);
        };
    for (const compile_graph_ptr_t &graph : roots) {
        std::vector<RuleCondition> conditions =
            ruleConditionsIn(graph, searched, graph == programAssembly().root);
        for (const RuleCondition &condition : conditions) {
            if (condition.entry != nullptr) {
                // A rule whose head declares type parameters: what its condition writes where the
                // rule is written is read from its template. What only the type arguments reveal
                // is asked of the instance (
                // `reportEffectInRuleInstance`).
                const GenericRuleEntry &entry = *condition.entry;
                if (templateConditionsReported_.contains(entry.when.get())) {
                    continue;
                }
                const TemplateEffect effect = effectOfConditionTemplate(entry);
                if (!effect.found) {
                    continue;
                }
                templateConditionsReported_.insert(entry.when.get());
                report(effect.subject, entry.name, effect.origin, condition.where);
                continue;
            }
            if (const compile_graph_ptr_t &actionGraph = condition.action) {
                // The block of an action rule: its own effect type is the check, because the block
                // is not called by the rule engine through any one call site the report could show.
                if (!conditionsReported_.insert(actionGraph.get()).second) {
                    continue;
                }
                const FunctionType *type = actionGraph->funcType();
                const sem::ResourceSignature *resources =
                    type != nullptr ? &type->resources() : nullptr;
                if (resources == nullptr ||
                    resources->mode != sem::ResourceSignature::Mode::Concrete ||
                    actionWritesOutsideDraft(*resources)) {
                    reportAction(
                        resources != nullptr
                            ? describeActionEffect(*resources)
                            : "it calls something whose effects reach outside the draft",
                        condition.ruleName.empty() ? actionGraph->name() : condition.ruleName,
                        condition.where);
                }
                continue;
            }
            const compile_graph_ptr_t &conditionGraph = condition.graph;
            if (conditionGraph == nullptr ||
                !conditionsReported_.insert(conditionGraph.get()).second) {
                continue;
            }
            std::unordered_set<const void *> walked;
            compile_graph_ptr_t inside;
            const node_handle_t effect = effectOfGraph(conditionGraph, walked, inside);
            if (effect == nullptr) {
                continue;
            }
            camel::source::origin_id_t origin = nodeDraftOf(effect)->nodeOrigin(nodeIdOf(effect));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(inside);
            }
            report(
                describeEffect(inside, effect, inside != conditionGraph),
                condition.ruleName.empty() ? conditionGraph->name() : condition.ruleName,
                origin,
                condition.where);
        }
    }
}

void Builder::reportEffectInRuleInstance(
    const GenericRuleEntry &entry, const camel::core::module::module_ptr_t &module,
    const compile_graph_ptr_t &condition) {
    if (condition == nullptr) {
        return;
    }
    // A rule whose condition writes an effect the type arguments revealed: which candidate a call
    // takes is decided by the tuple, so only the instance can see it. The report is about the
    // rule, not about the attempt at one tuple: it goes to the sink the user reads, whatever a
    // speculative scope is holding, and it is made once for the rule (`why_not` and the engine
    // keep reading the attempt as one that did not come about).
    if (templateConditionsReported_.contains(entry.when.get())) {
        return;
    }
    std::unordered_set<const void *> walked;
    compile_graph_ptr_t inside;
    const node_handle_t effect = effectOfGraph(condition, walked, inside);
    if (effect == nullptr) {
        return;
    }
    auto sourceContext                = context_ ? context_->sourceContext() : nullptr;
    camel::source::origin_id_t origin = nodeDraftOf(effect)->nodeOrigin(nodeIdOf(effect));
    if (origin == camel::source::kInvalidOriginId && sourceContext) {
        origin = graphOriginOf(inside);
    }
    templateConditionsReported_.insert(entry.when.get());
    camel::core::error::Diagnostics *sink = userSink();
    if (sink == nullptr) {
        // Nothing holds reports for this declaration: a rule is written in a module, and a module
        // holds its own, so this is a declaration no user wrote and no user reads a verdict about.
        return;
    }
    auto diagnostic = sink->of(SemanticDiag::EffectInRuleCondition).atOrigin(origin);
    if (entry.where != camel::source::kInvalidOriginId) {
        diagnostic.relatedOrigin(
            entry.where,
            std::format("the rule '{}' is declared here", entry.name));
    }
    Diagnostic reported =
        diagnostic.commit(describeEffect(inside, effect, inside != condition), entry.name);
    if (module != nullptr) {
        // A report made where the build is over goes to the run's channel, which is created
        // without a module: name the module that declares the rule here, as the run does for a
        // verdict about its own configuration.
        reported.moduleName = module->name();
        reported.modulePath = module->path();
    }
}

camel::core::error::Diagnostics *Builder::userSink() {
    if (speculative() != nullptr) {
        if (camel::core::error::Diagnostics *held = speculative()->sinkForTheProgram();
            held != nullptr) {
            return held;
        }
    }
    if (diags_ != nullptr) {
        return diags_.get();
    }
    // The build that wrote the module is over and keeps no sink of its own. What the module said
    // is the module's, and it stays there: a library that does not compile is read by whoever
    // asked for it, and its errors are not the run's. A rule is instantiated later than that --
    // the engine makes instances while the program runs -- so a verdict about the rule is one the
    // run reached, and it goes to the channel the run reports through.
    return context_ != nullptr ? context_->rtmDiags().get() : nullptr;
}

void Builder::reportUnusedFallibleValues() {
    // Design principles 3.6: a `T!` that is evaluated and that nothing takes is a warning,
    // because the error it may hold is lost without a trace. `evaluated` is the statement the value
    // is: in a sync block the statements run, and outside one a statement whose value nothing takes
    // does not run (design principles 3.1) -- and the error it would have given is lost either way,
    // which is what this warning is about. Nothing else reports that statement: a statement whose
    // value nobody takes is one diagnostic, this one.
    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    const auto warn =
        [&](const compile_graph_ptr_t &graph, node_handle_t node, Type *type, const char *remark) {
            camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(graph);
            }
            diags_->of(SemanticDiag::UnusedFallibleValue)
                .atOrigin(origin)
                .commit(type->toString(), remark);
        };
    // The `T!` a node gives, if it gives one. A call was typed when it was built, which for
    // a callee whose return type is taken from its body may be before that body was
    // complete (a recursive callee): the callee is asked.
    const auto fallibleTypeOf = [](const compile_graph_ptr_t &graph, node_handle_t node) {
        Type *type = nodeTypeOf(node);
        if (nodeIsKind(node, runtime::GCNodeKind::Func)) {
            if (const auto callee = graph->funcTarget(node)) {
                type = callee->funcType()->exitType();
            }
        }
        if (valueTypeOf(type) != type) {
            // A cell keeps the value it was given: a `T!` stored in one is not a `T!` that
            // nothing takes, and the statement that makes or fills the cell does not lose it.
            return static_cast<TupleType *>(nullptr);
        }
        return asFallible(valueTypeOf(type));
    };
    // The entry function, when it declares no return type: what its body ends with is not
    // the result of the program (design principles 10.6), so nothing takes that either.
    DraftGraphBuilder *undeclaredMain = nullptr;
    if (context_ && module_ && context_->mainModule() == module_) {
        if (auto mains = graphsAt("main");
            mains.has_value() && !mains.value()->empty() &&
            inferredExitGraphs().contains(unitGraphKeyOf(mains.value()->front()))) {
            undeclaredMain = mains.value()->front().get();
        }
    }

    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (isDeclarationCheckGraph(graph)) {
            continue;
        }
        auto &draft = graph->transaction().edit();
        if (draft.exitNode() == runtime::kInvalidNodeRef) {
            continue; // the body did not build (an error was reported)
        }
        const auto isExit = [&](draft_node_ref_t id) {
            return id == draft.exitNode() || id == draft.outputNode() || id == draft.returnNode();
        };
        if (graph.get() == undeclaredMain && draft.returnNode() != runtime::kInvalidNodeRef) {
            node_handle_t value = draft.ref(draft.returnNode());
            if (TupleType *type = fallibleTypeOf(graph, value);
                type != nullptr && !discardedValues_.contains(value)) {
                warn(
                    graph,
                    value,
                    type,
                    " ('main' declares no return type, so what its body ends with is not the "
                    "result of the program)");
            }
        }
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            node_handle_t node = draft.ref(id);
            // The kinds that give one result: a call, direct or through a value, an operator and
            // a branch's chosen arm (node_kind.h, `producesOneEvaluationResult`). A loop, an each
            // and a join give a sequence or stream instead, and the fallible nodes inside them
            // are their own nodes, which this walk visits one by one.
            if (!runtime::kindFactsOf(nodeKindOf(node)).producesOneEvaluationResult) {
                continue;
            }
            // "Ordered" here means a statement of a `sync` block: the edge that says so is a
            // sync edge.
            const bool ordered = !draft.syncUsersOf(id).empty();
            // The arms of a merge that joins nothing that actually give a value: the written arm
            // of an `if` without `else` and the `null` the empty arm hands over are two WITH
            // inputs, so the number of inputs says nothing -- the `null` placeholder is a void
            // value no arm could have written and no error can be lost in it.
            const auto givesAValue = [&](draft_node_ref_t armId) {
                node_handle_t armValue = draft.ref(armId);
                if (nodeIsKind(armValue, runtime::GCNodeKind::Gate) &&
                    !normInputsOf(armValue).empty()) {
                    armValue = draft.ref(normInputsOf(armValue).front());
                }
                return !isVoidGraphExitType(nodeTypeOf(armValue));
            };
            // The arms' values follow the selector in a branch's normal inputs.
            const auto branchInputs = draft.normInputsOf(id);
            const auto armValues    = branchInputs.empty() ? branchInputs : branchInputs.subspan(1);
            if (nodeIsKind(node, runtime::GCNodeKind::Pick) &&
                isVoidGraphExitType(nodeTypeOf(node)) && (ordered || isExit(id)) &&
                std::ranges::count_if(armValues, givesAValue) == 1) {
                // An `if` without `else`: the join takes nothing, so what an arm gives is
                // dropped where the arm ends. A branch with two arms is answered where its arms
                // end instead (`ExitInUnusedBranch`, `unused_arm_exit`): both arms hand a value to
                // a merge that joins nothing, and the merge is a statement of the region when a
                // write reaches the exit, so `ordered` alone does not tell the two shapes apart.
                for (draft_node_ref_t armId : armValues) {
                    node_handle_t value = draft.ref(armId);
                    if (nodeIsKind(value, runtime::GCNodeKind::Gate) &&
                        !normInputsOf(value).empty()) {
                        value = draft.ref(normInputsOf(value).front());
                    }
                    if (TupleType *type = fallibleTypeOf(graph, value);
                        type != nullptr && !discardedValues_.contains(value)) {
                        warn(graph, value, type, "");
                    }
                }
                continue;
            }
            if (isExit(id) || !draft.normUsersOf(id).empty() || !draft.withUsersOf(id).empty() ||
                discardedValues_.contains(node) ||
                (!ordered && nodeIsKind(node, runtime::GCNodeKind::Pick))) {
                // A branch whose value nothing takes is answered where its arms end -- their
                // exits are reported, and an `if` without `else` is answered above -- so what is
                // reported here is the result of an evaluation: a call, an operator.
                continue;
            }
            if (TupleType *type = fallibleTypeOf(graph, node)) {
                // A statement something is ordered after runs, in a sync block as anywhere else;
                // one nothing depends on does not, and then the warning says both that the value
                // is lost and that the statement that would have given it never runs.
                warn(
                    graph,
                    node,
                    type,
                    ordered ? "" : " (nothing depends on it, so it does not run)");
            }
        }
    }
}

void Builder::reportUnusedWaits() {
    // Design principles 3.3 and the timing section of the execution model
    // (docs/reference/evaluation.cn.md 10.2): a wait is used by the moment it gives -- a value
    // reads it -- or by standing in a `sync` block, whose statements run after it. A wait that is
    // neither is not executed, and this report is the compiler's warning about it.
    //
    // The primitive a wait is written with is an operator whose record says its result arrives
    // later (`sem::OperatorSemantics::arrivesLater`): `time:until` is it today, and the `time`
    // functions a program waits with (`sleep`, `ticks`, `with_timeout`) are library functions
    // written on top of it, so a call of one of those is a use of the wait its body holds and
    // nothing here names them. The fact is asked of the operator's record, not of its name: an
    // operator nobody declared keeps `arrivesLater` false, the conservative reading.
    auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    // The entry function, when it declares no return type: what its body ends with is not the
    // result of the program (design principles 10.6), so nothing takes that either -- the same
    // reading reportUnusedFallibleValues makes of the same body.
    DraftGraphBuilder *undeclaredMain = nullptr;
    if (context_ && module_ && context_->mainModule() == module_) {
        if (auto mains = graphsAt("main");
            mains.has_value() && !mains.value()->empty() &&
            inferredExitGraphs().contains(unitGraphKeyOf(mains.value()->front()))) {
            undeclaredMain = mains.value()->front().get();
        }
    }
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (isDeclarationCheckGraph(graph)) {
            continue;
        }
        auto &draft = graph->transaction().edit();
        if (draft.exitNode() == runtime::kInvalidNodeRef) {
            continue; // the body did not build (an error was reported)
        }
        const auto isExit = [&](draft_node_ref_t id) {
            return id == draft.exitNode() || id == draft.outputNode() || id == draft.returnNode();
        };
        // Whether what a body ends with is the function's result: a value the caller reads is a use
        // of the wait that gives it, and a body that gives `void` -- or `main`, whose body's value
        // is not the program's result -- hands nothing on.
        const bool bodyGivesAValue = graph.get() != undeclaredMain &&
                                     graph->funcType() != nullptr &&
                                     !isVoidGraphExitType(graph->funcType()->exitType());
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            node_handle_t node = draft.ref(id);
            if (!nodeIsKind(node, runtime::GCNodeKind::Oper)) {
                continue; // not an operator, and a wait is one
            }
            const oper_idx_ptr_t *op = graph->operTarget(node);
            if (op == nullptr ||
                !camel::core::OperatorTable::instance().arrivesLater((*op)->uri())) {
                continue;
            }
            if (isExit(id) && bodyGivesAValue) {
                continue; // the moment is the body's result, and the caller reads it
            }
            if (!draft.normUsersOf(id).empty() || !draft.withUsersOf(id).empty()) {
                continue; // a value reads the moment
            }
            // "Ordered" here means a statement of a `sync` block: the edge that says so is a sync
            // edge (reportUnusedFallibleValues reads the same edge).
            if (!draft.syncUsersOf(id).empty()) {
                continue;
            }
            camel::source::origin_id_t origin = nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
            if (origin == camel::source::kInvalidOriginId && sourceContext) {
                origin = graphOriginOf(graph);
            }
            diags_->of(SemanticDiag::UnusedWait).atOrigin(origin).commit();
            // A wait that nothing uses is not executed (design principles 3.3): it must not stay a
            // node the back ends run, or a virtual clock would still move to its deadline. Drop
            // it; `eraseNode` closes the chain and the order edges over it, so the effects around
            // it keep their relative order. When the wait is the graph's own exit (an inferred
            // body, such as `main` without a return type, whose value is not the program's), hand
            // that exit the deadline it was given instead: for `time.until` that value has the
            // wait's type, the exit stays well formed, and nothing reads the moment the wait would
            // have given. An `arrivesLater` operator with no same-typed input has no such
            // replacement, so its wait stays; today `time.until` always has one.
            if (isExit(id)) {
                const Type *waitType         = nodeTypeOf(node);
                draft_node_ref_t replacement = runtime::kInvalidNodeRef;
                for (const draft_node_ref_t input : draft.normInputsOf(id)) {
                    const Type *inputType = nodeTypeOf(draft.ref(input));
                    if (waitType != nullptr && inputType != nullptr &&
                        camel::core::type::typeEquals(waitType, inputType)) {
                        replacement = input;
                        break;
                    }
                }
                if (replacement == runtime::kInvalidNodeRef) {
                    continue;
                }
                const bool wasExit   = id == draft.exitNode();
                const bool wasOutput = id == draft.outputNode();
                const bool wasReturn = id == draft.returnNode();
                const auto returnKind =
                    wasReturn ? draft.returnKind() : runtime::GCReturnKind::None;
                if (wasExit) {
                    draft.setExitNode(replacement);
                }
                if (wasOutput) {
                    draft.setOutputNode(replacement);
                }
                if (wasReturn) {
                    draft.setReturnNode(replacement, returnKind);
                }
                draft.eraseNode(id);
            } else {
                draft.eraseNode(id);
            }
        }
    }
}

void Builder::rejectNameWithoutValue(
    node_handle_t node, const std::string &name, const GCT::node_ptr_t &origin) {
    if (!isDrefNode(node)) {
        return;
    }
    rejectUnappliedBinding(node, origin);
    if (genericDrefs_.contains(node)) {
        (void)genericValueFor(node, nullptr, origin); // nothing here fixes its types
    }
    const auto &target = nodeGraphOf(node)->drefTarget(node);
    std::string what   = "an operator with several signatures";
    if (std::holds_alternative<graph_vec_ptr_t>(target)) {
        auto graphs = asCompileGraphVec(target);
        what        = std::format("{} functions of that name", graphs ? graphs->size() : 0);
        if (graphs && !graphs->empty()) {
            what += " [" +
                    strutil::join(
                        *graphs,
                        "; ",
                        [](const graph_ptr_t &g) { return g->funcType()->toString(); }) +
                    "]";
        }
    } else if (std::holds_alternative<oper_group_ptr_t>(target)) {
        // The candidates, so that the reader can write the wrapper the message asks for.
        const auto &ops        = std::get<oper_group_ptr_t>(target);
        const std::string sigs = strutil::join(
            ops->resolvers(),
            "; ",
            [](const std::pair<std::string, resolver_ptr_t> &p) { return p.second->signature(); });
        if (ops->resolvers().size() == 1) {
            const bool fixed = ops->resolvers().front().second->fixedSignature() != nullptr;
            what = fixed ? std::format("an operator that changes its argument in place [{}]", sigs)
                         : std::format(
                               "an operator whose signature depends on its arguments [{}]",
                               sigs);
        } else {
            what =
                std::format("an operator with {} signatures [{}]", ops->resolvers().size(), sigs);
        }
    }
    diags_->of(SemanticDiag::FunctionNameAsValue).atOrigin(origin->origin()).commit(name, what);
    throw BuildAbortException();
}

void Builder::rejectDiscardedValue(BodyKey body) {
    if (auto it = bodyValueStatement_.find(body); it != bodyValueStatement_.end()) {
        rejectUnusedPureResult(it->second.first, it->second.second);
    }
}

Builder::BodyKey Builder::bodyKeyOf(const DraftGraphBuilder *graph) const {
    if (graph == nullptr) {
        return BodyKey{};
    }
    // The unit is part of the body's name for the reason `UnitGraphKey` is: a compile per unit
    // names each unit's graphs from that unit's own counter, so a body's id alone does not say
    // whose it is.
    const ModuleUnit *owner = ownerUnitOfGraph(graph);
    return BodyKey{
        false,
        owner != nullptr ? owner : currentUnit(),
        camel::runtime::toValue(graph->graphId())};
}

Builder::BodyKey Builder::currentBodyKey() const {
    // The arm that is being built is the body; a body of no arm is the graph of the function it
    // is written in.
    const ArmBuild *arm = activeArm();
    return arm != nullptr ? BodyKey{true, nullptr, arm->bodyId} : bodyKeyOf(currGraph_.get());
}

void Builder::rejectUnusedPureResult(const GCT::node_ptr_t &stmt, node_handle_t node) {
    if (node == nullptr || !nodeIsKind(node, runtime::GCNodeKind::Oper) ||
        discardedValues_.contains(node)) {
        return; // not an operator, or dropped on purpose (`let _`), or reported already
    }
    if (valueTypeOf(nodeTypeOf(node))->code() == TypeCode::Never) {
        // A statement of the bottom type `never` is not a value somebody forgot to bind (design
        // principles 3.6, a `fail` written as a statement of
        // its own): it gives no value at all, so there is nothing to use and no "it changes
        // nothing" to say either. Whether it is executed at all is the effect rule's question,
        // and a `fail` nobody needs has a warning of its own (FailNotExecuted).
        return;
    }
    const oper_idx_ptr_t *op = nodeGraphOf(node)->operTarget(node);
    // The record's answer (`sem::Effect`): the empty stated clause is what makes the operator a
    // computation with no effect for the warning to be about. A call a pass wrote by URI alone
    // records no declaration here, and it states no clause: nothing is said about it.
    if (op == nullptr ||
        camel::core::OperatorTable::instance().effectOf((*op)->uri()) !=
            camel::core::sem::Effect::Pure) {
        return;
    }
    // A passive observation is a statement on purpose: its result is the observed value and the
    // write is the debug channel, which the semantic layer reads as nothing (design
    // principles 3.1; docs/design/evaluation/resources.cn.md 3). There is no variable to bind and
    // no computation to use, so the unused-result advice would be wrong. The observation still runs
    // where the program stands when its inputs are already computed.
    if (camel::core::OperatorTable::instance().isPassiveObservation((*op)->uri())) {
        return;
    }
    GCT::node_ptr_t call = stmt;
    if (call->type() != GCT::NodeKind::LINK || call->size() < 1) {
        return;
    }
    // The name the program wrote: the operator's symbol, or the function's name.
    GCT::node_ptr_t callee = call->at(0);
    while (callee->type() == GCT::NodeKind::WITH && callee->size() > 0) {
        callee = callee->at(0);
    }
    std::string written = callee->type() == GCT::NodeKind::DREF ? callee->name() : (*op)->name();
    if (const char *symbol = operatorSymbolOf(written)) {
        written = symbol;
    }
    // When the operation is applied to a variable, the program most likely meant to change
    // it, as `xs->append<5>` did before 11.3: the fix is to bind the variable to the result.
    std::string fix;
    const std::string text = sourceTextOf(call);
    // The name a closure captured is a PORT and not a variable once the capture is by value
    // (design principles 3.5), but it is still the name of a variable of the body the closure
    // stands in: the sentence below is about what the program meant to do, and the capture rule is
    // the one that answers whether the write is allowed. Asking only for a variable made the report
    // fall back to the generic sentence, which names nothing the reader can act on.
    node_handle_t target = nullptr;
    if (call->size() >= 2 && call->at(1)->type() == GCT::NodeKind::DREF &&
        nodeAt(call->at(1)->name()).has_value()) {
        target = resolveNodeByRef(call->at(1)->name());
    }
    // A name built as a value is assignable just as the cell was, so the advice to
    // write the result to it still holds: the same reading, with the name standing for its value.
    if (target != nullptr && nameIsSsa(call->at(1)->name())) {
        const std::string variable = call->at(1)->name();
        fix = text.empty() ? std::format(
                                 "; to change the variable '{0}', bind it to the result: "
                                 "'{0} = ...'",
                                 variable)
                           : std::format(
                                 "; to change the variable '{0}', bind it to the result: "
                                 "'{0} = {1}'",
                                 variable,
                                 text);
    } else {
        fix = "; use the result ('let ys = ...') or drop it on purpose with 'let _ = ...'";
    }
    diags_->of(SemanticDiag::UnusedPureResult).atOrigin(stmt->origin()).commit(written, fix);
    // Reported here; it is not also an unused `T!` (reportUnusedFallibleValues).
    discardedValues_.insert(node);
}

void Builder::rejectAmbiguousCall(
    const std::string &name, const std::string &argumentTypes,
    const std::vector<std::string> &candidates, const GCT::node_ptr_t &origin) {
    rejectAmbiguousCallAt(name, argumentTypes, candidates, origin->origin());
}

void Builder::rejectAmbiguousCallAt(
    const std::string &name, const std::string &argumentTypes,
    const std::vector<std::string> &candidates, camel::source::origin_id_t origin) {
    // The one report for several candidates in the pass a call is making (design principles
    //  7.1): an ordinary call, an operator call and a partial application used as a
    // value all come here. Listing the candidates in declaration order lets a reader see
    // both the one written here and the one that makes the choice ambiguous; the help says
    // how to choose (annotate the literal, add a cast).
    GUARD(!candidates.empty(), "An ambiguity has candidates.");
    diags_->of(SemanticDiag::AmbiguousCall)
        .atOrigin(origin)
        .commit(name, argumentTypes, strutil::join(candidates, "; ", [](const std::string &s) {
                    return s;
                }));
    throw BuildAbortException();
}

void Builder::rejectAmbiguousCall(
    const std::string &name, const std::string &argumentTypes,
    const std::vector<FunctionType *> &candidates, const GCT::node_ptr_t &origin) {
    std::vector<std::string> signatures;
    signatures.reserve(candidates.size());
    for (FunctionType *candidate : candidates) {
        GUARD(candidate != nullptr, "An ambiguity lists function types.");
        signatures.push_back(candidate->toString());
    }
    rejectAmbiguousCall(name, argumentTypes, signatures, origin);
}

void Builder::rejectUnappliedBinding(node_handle_t node, const GCT::node_ptr_t &origin) {
    const auto boundIt = boundWithArgs_.find(node);
    if (boundIt == boundWithArgs_.end()) {
        return;
    }
    const std::string given = strutil::join(boundIt->second, ", ", [&](const Argument &arg) {
        return valueTypeOf(nodeTypeOf(arg.node))->toString();
    });
    std::string name        = "the function";
    if (const auto callee = boundWithCallee_.find(node);
        callee != boundWithCallee_.end() && callee->second->type() == GCT::NodeKind::DREF) {
        name = callee->second->name();
    }
    // Where the whole binding is: the `f<w>` expression (boundWithOrigin_), otherwise the position
    // the caller gives. The expression is the union of the node's own span with its operands
    // (design principles 7.1), as for a call; the destructive pass below runs after it is made.
    const auto originIt         = boundWithOrigin_.find(node);
    const GCT::node_ptr_t where = originIt != boundWithOrigin_.end() ? originIt->second : origin;
    const auto exprSpan         = callExpressionSpan(context_, where);
    const auto exprOrigin       = deriveGirOrigin(
        context_,
        where,
        camel::source::OriginKind::GirNode,
        "gir.with.expr",
        {},
        exprSpan);
    const camel::source::origin_id_t at =
        exprOrigin != camel::source::kInvalidOriginId ? exprOrigin : where->origin();
    // The record's ambiguity, in the wording the checker wrote for it: the same report an
    // ordinary call makes. No position chose one, which is why the binding is being refused now.
    if (const GCT::TypedTree::TypedNode *typed = typedRecordOf(where);
        typed != nullptr && typed->resolution != nullptr &&
        typed->resolution->status == GCT::TypedTree::ResolutionRecord::Status::Ambiguous) {
        boundWithArgs_.erase(node);
        boundWithCallee_.erase(node);
        rejectAmbiguousCallAt(name, given, typed->resolution->ambiguity, at);
    }
    std::string why;
    if (genericDrefs_.contains(node)) {
        why = "it is a generic function, whose type variables are fixed by a call";
    } else if (isDrefNode(node)) {
        const auto &target = nodeGraphOf(node)->drefTarget(node);
        if (std::holds_alternative<graph_vec_ptr_t>(target)) {
            auto graphs = asCompileGraphVec(target);
            why         = std::format(
                "{} function(s) of that name, and not exactly one takes them [{}]; where "
                "several do, a declared type or a parameter must say which is meant",
                graphs ? graphs->size() : 0,
                graphs ? strutil::join(
                             *graphs,
                             "; ",
                             [](const graph_ptr_t &g) { return g->funcType()->toString(); })
                       : std::string());
        } else if (std::holds_alternative<oper_group_ptr_t>(target)) {
            const auto &ops = std::get<oper_group_ptr_t>(target);
            why             = std::format(
                "it is an operator whose signature depends on its arguments [{}], so it has "
                "no parameter types before it is called; write the call in a function, e.g. "
                "'(x: int) => {}<...>(x)'",
                strutil::join(
                    ops->resolvers(),
                    "; ",
                    [](const std::pair<std::string, resolver_ptr_t> &p) {
                        return p.second->signature();
                    }),
                name);
        } else {
            why = "it is a decorated function";
        }
    } else {
        why = "its type is '" + valueTypeOf(nodeTypeOf(node))->toString() + "'";
    }
    boundWithArgs_.erase(node);
    boundWithCallee_.erase(node);
    boundWithOrigin_.erase(node);
    diags_->of(SemanticDiag::PartialApplicationRefused).atOrigin(at).commit(given, name, why);
    throw BuildAbortException();
}

std::string Builder::describeTypeForReport(
    const Type *type, const GCT::Tree *written,
    const std::map<std::string, camel::core::type::TypeValue> &values,
    std::string *bindingNote) const {
    if (type == nullptr) {
        return {};
    }
    // The instance's values, written into the applications that wait for them: a report made while
    // a call is checked names the type that call made (`Out2<int, const true>`), not the one the
    // declaration wrote, because the reader is looking at this instance. The application is left
    // standing (`compute` false): computing it would answer the arm it selects and the reader would
    // no longer see the type they wrote.
    std::vector<std::pair<std::string, camel::core::type::TypeValue>> settled;
    const auto *concrete = camel::core::type::substituteTypeValues(
        const_cast<Type *>(type),
        values,
        false,
        &settled,
        context_.get());
    const std::string text = camel::core::type::describeTypeWithValues(concrete);
    if (bindingNote != nullptr) {
        bindingNote->clear();
        for (size_t i = 0; i < settled.size(); ++i) {
            *bindingNote +=
                (i > 0 ? ", " : "") + settled[i].first + " = " + settled[i].second.toString();
        }
    }
    const std::string mark = "typeof#";
    std::string described;
    described.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text.compare(i, mark.size(), mark) != 0) {
            described += text[i++];
            continue;
        }
        size_t end = i + mark.size();
        while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) {
            ++end;
        }
        if (end == i + mark.size()) {
            described += text[i++];
            continue;
        }
        const std::string digits = text.substr(i + mark.size(), end - (i + mark.size()));
        const GCT::node_ptr_t expression =
            written != nullptr ? written->typeOfOperandOf(mark + digits) : nullptr;
        if (expression == nullptr) {
            described += "typeof(#" + digits + ")";
        } else {
            described += "typeof(" + sourceTextOf(expression) + ")";
        }
        i = end;
    }
    return described;
}

std::string Builder::sourceTextOf(const GCT::node_ptr_t &expr) const {
    const auto *sourceContext = context_ ? context_->sourceContext().get() : nullptr;
    return GCT::sourceTextOf(sourceContext, expr);
}

camel::source::origin_id_t Builder::expressionPositionOf(const GCT::node_ptr_t &expr) const {
    if (expr == nullptr) {
        return camel::source::kInvalidOriginId;
    }
    // A folded expression's own origin covers only its last operand: the position of a value it
    // computes to is the whole expression (design principles 7.1).
    const camel::source::span_id_t span = expressionSpan(context_, expr);
    if (span != camel::source::kInvalidSpanId) {
        const camel::source::origin_id_t where = deriveGirOrigin(
            context_,
            expr,
            camel::source::OriginKind::GirNode,
            "gir.expr.span",
            {},
            span);
        if (where != camel::source::kInvalidOriginId) {
            return where;
        }
    }
    return expr->origin();
}

namespace {

bool isIntegerType(Type *type) {
    return type != nullptr && type->isPrimitive() &&
           camel::core::type::isIntegerScalar(type->code());
}

/// The source text the origin covers (`1e40`), when it is short and on one line; empty
/// otherwise. An element of a composite literal is quoted as it was written, not as the value
/// it was lowered to (design principles 7.1).
std::string textAtOrigin(
    const camel::source::source_context_ptr_t &sourceContext, camel::source::origin_id_t origin) {
    const auto *record = sourceContext != nullptr && origin != camel::source::kInvalidOriginId
                             ? sourceContext->origin(origin)
                             : nullptr;
    const auto *span   = record != nullptr ? sourceContext->span(record->primarySpan) : nullptr;
    const auto *file =
        span != nullptr && span->valid() ? sourceContext->sourceFile(span->fileId) : nullptr;
    if (file == nullptr || span->endOffset < span->startOffset ||
        span->endOffset > file->content.size()) {
        return {};
    }
    std::string text = file->content.substr(span->startOffset, span->endOffset - span->startOffset);
    if (text.empty() || text.size() > 60 || text.find('\n') != std::string::npos ||
        text.find('\r') != std::string::npos) {
        return {};
    }
    return text;
}

/// Whether a numeric literal datum is a whole number (`1.0` is, `1.9` is not): put into an
/// integer type it either fits or is out of range; a fraction would be truncated.
bool isWholeNumber(const data_ptr_t &data) {
    if (data != nullptr && data->type() != nullptr &&
        camel::core::type::isIntegerScalar(data->type()->code())) {
        return true;
    }
    double value = 0.0;
    if (const auto real = std::dynamic_pointer_cast<DoubleData>(data); real != nullptr) {
        value = real->data();
    } else if (const auto real32 = std::dynamic_pointer_cast<FloatData>(data); real32 != nullptr) {
        value = static_cast<double>(real32->data());
    } else {
        return false;
    }
    return std::isfinite(value) && std::trunc(value) == value;
}

} // namespace

void Builder::rejectLiteralValue(
    const literal::Value &value, Type *type, const GCT::node_ptr_t &expr) {
    const bool folded   = expr != nullptr && expr->type() != GCT::NodeKind::DATA;
    std::string written = sourceTextOf(expr);
    if (written.empty()) {
        written = value.toString();
    }
    const std::string range = literal::rangeText(type);
    std::string reason;
    if (value.underflows(type)) {
        // A nonzero value whose nearest value of the type is zero: not a range above its
        // largest, and not rounded away.
        reason = folded ? "the value " + value.toString() +
                              " is too small to be represented (the nearest value is zero)"
                        : "too small to be represented (the nearest value is zero)";
    } else if (!literal::kindEnters(value, type)) {
        // A value of a kind the type has no form of: a fractional value in an integer type, an
        // imaginary part in a real one. Said before the range, which would answer a question the
        // value does not raise (`0.5` is not outside the range of an integer, it is not an
        // integer). The words match the ones a decimal literal in an integer type already gets
        // (rejectLiteralData, `int(1.9)`).
        reason = isIntegerType(type) ? "the value would be truncated"
                                     : "the value cannot become that type";
    } else if (!range.empty()) {
        // A folded expression is quoted as written, so the value it came to is also said.
        reason = folded ? "the value " + value.toString() + " is out of range (" + range + ")"
                        : "out of range (" + range + ")";
    } else {
        reason = "the value does not fit the type";
    }
    std::string bindingNote;
    const std::string target =
        describeTypeForReport(type, tree_, constasValueBindings(constasBindings_), &bindingNote);
    if (!bindingNote.empty()) {
        reason += " (" + bindingNote + " in this instance)";
    }
    diags_->of(SemanticDiag::LiteralNotRepresentable)
        .atOrigin(expressionPositionOf(expr))
        .commit(written, target, reason);
    throw BuildAbortException();
}

namespace {

/// Why an array literal cannot be an array type that states one dimension: the length it writes.
/// This decides nothing -- `arrayLiteralFitsShape` already decided, and the elements are each
/// reported by whoever builds the value -- it says which side is what, because a rank-one length
/// that does not match would otherwise get the fallback sentence "the value cannot become that
/// type", which names neither the length nor the side that wrote it, for a literal whose elements
/// all fit.
std::string arrayLengthReason(const data_ptr_t &data, Type *type) {
    // A type that is not an array states no length: this question is only ever about the array
    // case, and the caller reads an empty answer as "not this case" and asks its next question.
    if (type == nullptr || type->code() != TypeCode::Array) {
        return {};
    }
    const auto *stated = tt::as_ptr<ArrayType>(type);
    const auto written = data != nullptr ? std::dynamic_pointer_cast<ArrayData>(data) : nullptr;
    if (stated == nullptr || written == nullptr) {
        return {};
    }
    const std::span<const ExtentForm> extents = stated->extents();
    if (extents.size() != 1 || !extents.front().isConstant()) {
        return {};
    }
    const int64_t count = static_cast<int64_t>(written->raw().size());
    if (count == extents.front().constant()) {
        return {};
    }
    return "the literal writes " + std::to_string(count) + " element(s) and the type states " +
           std::to_string(extents.front().constant());
}

} // namespace

void Builder::rejectLiteralData(
    const data_ptr_t &data, Type *type, camel::source::origin_id_t where,
    const GCT::node_ptr_t &written, camel::source::origin_id_t writtenAt,
    const std::string &reasonGiven) {
    std::string reason;
    if (!reasonGiven.empty()) {
        // A refusal the conversion already explained (`int('99999999999999999999')` is out of
        // range, not text that is not a number).
        reason = reasonGiven;
    } else if (const std::string notFit = literalNotFitReason(data, type); !notFit.empty()) {
        reason = notFit;
    } else if (
        const std::string lengthMismatch = arrayLengthReason(data, type); !lengthMismatch.empty()) {
        reason = lengthMismatch;
    } else if (data->type()->isPrimitive() && isIntegerType(type)) {
        // A decimal literal in an integer type: `int(1.9)` loses the fraction, `int(1.0e30)`
        // is out of the range.
        reason = isWholeNumber(data) ? "out of range (" + literal::rangeText(type) + ")"
                                     : "the value would be truncated";
    } else if (data->type()->code() == TypeCode::String || type->code() == TypeCode::String) {
        // A text where another type is expected, or another type where a text is expected, is
        // a type mismatch, not a text that is not a number: there is no implicit conversion
        // between a value and a text either way (design principles 7.1), and `int(s)` /
        // `parse_int(s)` / `string(n)` are the explicit ones. The same position reports a
        // variable of type `string` with this diagnostic.
        diags_->of(SemanticDiag::DeclaredTypeMismatch)
            .atOrigin(where)
            .commit(data->type()->toString(), type->toString());
        throw BuildAbortException();
    } else {
        reason = "the value cannot become that type";
    }
    // The literal as it is written, when the expression it came from is at hand; an element
    // of a composite literal is quoted from its own position.
    std::string text = sourceTextOf(written);
    if (text.empty() && writtenAt != camel::source::kInvalidOriginId) {
        text = textAtOrigin(context_ != nullptr ? context_->sourceContext() : nullptr, writtenAt);
    }
    if (text.empty()) {
        text = literalValueText(data);
    }
    diags_->of(SemanticDiag::LiteralNotRepresentable)
        .atOrigin(where)
        .commit(
            text,
            describeTypeForReport(type, tree_, constasValueBindings(constasBindings_)),
            reason);
    throw BuildAbortException();
}

std::string Builder::sourceLocationOf(uint64_t origin) const {
    const auto *sourceContext = context_ ? context_->sourceContext().get() : nullptr;
    const auto *record        = sourceContext ? sourceContext->origin(origin) : nullptr;
    const auto *span          = record ? sourceContext->span(record->primarySpan) : nullptr;
    const auto *file = span && span->valid() ? sourceContext->sourceFile(span->fileId) : nullptr;
    if (file == nullptr || span->startOffset > file->content.size()) {
        return {};
    }
    size_t line = 1, lineStart = 0;
    for (size_t i = 0; i < span->startOffset; ++i) {
        if (file->content[i] == '\n') {
            ++line;
            lineStart = i + 1;
        }
    }
    // The file name only: an error value must not differ with where the program is stored.
    const size_t slash = file->path.find_last_of("/\\");
    return std::format(
        "{}:{}:{}",
        slash == std::string::npos ? file->path : file->path.substr(slash + 1),
        line,
        span->startOffset - lineStart + 1);
}

void Builder::reportConversionGaps(
    const std::vector<std::pair<std::string, FunctionType *>> &candidates,
    const std::vector<Argument> &withInputs, const std::vector<Argument> &normInputs,
    const type_vec_t &withTypes, const type_vec_t &normTypes, const GCT::node_ptr_t &call) {
    // Reported only when exactly one overload is a conversion away: with several, which one
    // the program means is not the compiler's to choose.
    const std::pair<std::string, FunctionType *> *target = nullptr;
    std::string what, fixes;
    for (const auto &candidate : candidates) {
        FunctionType *funcType = candidate.second;
        if (funcType->withTypesCount() != withTypes.size() ||
            funcType->normTypesCount() != normTypes.size()) {
            continue;
        }
        bool fits = true;
        std::string graphWhat, graphFixes;
        const auto check = [&](const std::vector<Argument> &inputs,
                               const type_vec_t &types,
                               bool isWith) {
            for (size_t i = 0; i < types.size() && fits; ++i) {
                Type *want       = isWith ? funcType->withTypeAt(i) : funcType->normTypeAt(i);
                const bool isVar = isWith ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i);
                std::vector<ConversionGap> gaps;
                if (!collectConversionGaps(want, valueTypeOf(types[i]), "", gaps)) {
                    fits = false;
                    return;
                }
                if (gaps.empty()) {
                    continue;
                }
                const size_t nameIndex = (isWith ? 0 : funcType->withTypesCount()) + i;
                const std::string name = nameIndex < funcType->argNamesCount()
                                             ? std::string(funcType->argNameAt(nameIndex))
                                             : std::string();
                const std::string text = sourceTextOf(inputs[i].expr);
                std::string subject =
                    std::string(isWith ? "with-argument " : "argument ") + std::to_string(i + 1);
                if (!text.empty() || !name.empty()) {
                    subject += " (" + (text.empty() ? "" : "'" + text + "'") +
                               (text.empty() || name.empty() ? "" : ", ") +
                               (name.empty() ? "" : "for parameter '" + name + "'") + ")";
                }
                graphWhat += (graphWhat.empty() ? "" : "; ") + describeGaps(subject, gaps);
                if (isVar) {
                    // A conversion yields a value; a var parameter takes the variable itself.
                    graphFixes += std::string(graphFixes.empty() ? "" : " ") +
                                  "No conversion applies to argument " + std::to_string(i + 1) +
                                  ": a var parameter takes the variable itself, and a variable " +
                                  "has the widened type of its first value. Pass the value to a " +
                                  "parameter that is not var, or declare the var parameter with " +
                                  "the variable's type and convert the value where it is read.";
                    continue;
                }
                std::string conversions;
                for (const ConversionGap &gap : gaps) {
                    conversions += (conversions.empty() ? "" : ", ") +
                                   conversionTextOf(text.empty() ? "<argument>" : text, gap);
                }
                graphFixes +=
                    std::string(graphFixes.empty() ? "" : " ") +
                    "Where the value is known to fit, write the conversion: " + conversions + ".";
            }
        };
        check(withInputs, withTypes, true);
        check(normInputs, normTypes, false);
        if (!fits || graphWhat.empty()) {
            continue;
        }
        if (target) {
            return;
        }
        target = &candidate;
        what   = std::move(graphWhat);
        fixes  = std::move(graphFixes);
    }
    if (!target) {
        return;
    }
    diags_->of(SemanticDiag::ArgumentNeedsConversion)
        .atOrigin(call->origin())
        .commit(
            (target->first.empty() ? "" : target->first + ": ") + target->second->toString(),
            what,
            fixes);
    throw BuildAbortException();
}

void Builder::checkDeclaredReturn(
    const compile_graph_ptr_t &graph, Type *resultType, uint64_t origin,
    const GCT::node_ptr_t &value) {
    // Only a DECLARED type is checked: an undeclared one is set from the first value returned,
    // after which hasExitType() is true as well, so the check runs before that happens.
    if (graph == nullptr || graph->view().exitNode() != runtime::kInvalidNodeRef) {
        return;
    }
    FunctionType *funcType = graph->funcType();
    if (funcType == nullptr || !funcType->hasExitType() || resultType == nullptr) {
        return;
    }
    Type *declared = funcType->exitType();
    // Not judged here: types that are not resolved yet (`nullptr`), and a `ref` on either side.
    if (declared == nullptr || declared == resultType || declared->code() == TypeCode::Ref ||
        resultType->code() == TypeCode::Ref) {
        return;
    }
    // A body that gives nothing, where the function declares a value: the graph would be one a
    // caller cannot take a value out of -- of the three answers a graph gives about the value it
    // hands back, the node that holds it has nothing to name (src/kernel/runtime/draft_outline.cpp)
    // -- so no back end may be handed it, and `std::fvm` used to be the one that said so. The
    // requirement is the program's, so it is reported here, once, for every back end.
    // `Type::Void()` reaches this as the result type only from `setBodyResult`, when the body gave
    // nothing; a type that is merely unknown is `nullptr` and is not judged.
    if (resultType->code() == TypeCode::Void && declared->code() != TypeCode::Void) {
        auto diag = diags_->of(SemanticDiag::BodyGivesNoValue);
        if (origin != 0) {
            diag.atOrigin(origin);
        } else if (auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
            diag.atOrigin(graphOriginOf(graph));
        }
        diag.commit(funcType->toString(), declared->toString());
        throw BuildAbortException();
    }
    if (acceptsAsResult(declared, resultType)) {
        return;
    }
    std::vector<ConversionGap> gaps;
    const bool convertible = collectConversionGaps(declared, resultType, "", gaps) && !gaps.empty();
    auto diag              = diags_->of(
        convertible ? SemanticDiag::ReturnNeedsConversion : SemanticDiag::ReturnTypeMismatch);
    if (origin != 0) {
        diag.atOrigin(origin);
    } else if (auto sourceContext = context_ ? context_->sourceContext() : nullptr) {
        diag.atOrigin(graphOriginOf(graph));
    }
    if (convertible) {
        const std::string text = sourceTextOf(value);
        std::string fixes;
        for (const ConversionGap &gap : gaps) {
            fixes += (fixes.empty() ? "" : ", ") +
                     conversionTextOf(text.empty() ? "<returned expression>" : text, gap);
        }
        diag.commit(
            declared->toString(),
            describeGaps(text.empty() ? "the value" : "the value ('" + text + "')", gaps),
            fixes,
            funcType->toString());
        throw BuildAbortException();
    }
    diag.commit(resultType->toString(), declared->toString(), funcType->toString());
    throw BuildAbortException();
}

// ---- A body that does not compile for the types it was tried with ----

Builder::SpeculativeInstantiation::SpeculativeInstantiation(Builder &builder)
    : self_(builder), previous_(builder.speculative()), outer_(builder.diags_) {
    // The sink of the bodies answers for the module the search happens in: the same name and the
    // same file, so a diagnostic kept from it reads as one the builder would have made. The sink is
    // not swapped in here: only a body build writes to it (`BodyDiagnostics`), so a verdict the
    // attempt makes on its way to the body is reported where it always was.
    //
    // It is made without the outer sink's configuration, and so without its limit. A limit says how
    // much the user is shown before the compiler gives up on them; a diagnostic kept here is shown
    // to nobody -- it is the reason one attempt at one type tuple did not come about, read by
    // `reason` and otherwise dropped -- so a limit on it reports nothing about what the user may
    // see and everything about the pass: a body that says why the law is not written for these
    // types would end the whole pass instead, and a program with no error in it would fail.
    //
    // Nothing grows without bound for the missing limit. The sink lives exactly as long as one
    // attempt at one type tuple, and a body build records at most one error per statement of the
    // body it is building (a statement that fails is skipped so the rest is still checked), so what
    // it holds is bounded by the body, not by the program the rule is applied to; the only reader
    // takes the first error and looks no further.
    inner_ = std::make_shared<Diagnostics>(
        outer_->moduleName(),
        outer_->modulePath(),
        outer_->sourceContext());
    inner_->setModuleIdentity(outer_->moduleIdentity());
    self_.speculativeSlot() = this;
}

Builder::SpeculativeInstantiation::~SpeculativeInstantiation() {
    settled_ = true;
    if (self_.speculative() == this) {
        self_.speculativeSlot() = previous_;
    }
    if (self_.diags_ == inner_) {
        // A body that is still open when the scope ends: nothing kept it, so nothing is reported.
        self_.diags_ = outer_;
    }
}

void Builder::SpeculativeInstantiation::close() {
    settled_ = true;
    if (self_.speculative() == this) {
        self_.speculativeSlot() = previous_;
    }
    if (self_.diags_ == inner_) {
        self_.diags_ = outer_;
    }
}

std::string Builder::SpeculativeInstantiation::reason() const {
    // The bodies hold their errors in the order they made them, and the first one is the verdict
    // the attempt died of: a body that does not compile stops there, so nothing after it is about
    // this attempt. A body that said nothing leaves the caller its own reason.
    for (const Diagnostic *error : inner_->errors()) {
        if (error != nullptr && !error->message.empty()) {
            return error->message;
        }
    }
    // The body was tried at these types before and failed; its failure memo has the reason this
    // build does not repeat.
    return memoFailure_;
}

void Builder::SpeculativeInstantiation::noteFailedMemo(const std::string &why) {
    if (memoFailure_.empty()) {
        memoFailure_ = why;
    }
}

camel::core::error::Diagnostics *Builder::SpeculativeInstantiation::sinkForTheProgram() const {
    camel::core::error::Diagnostics *sink = outer_.get();
    for (const SpeculativeInstantiation *scope = previous_; scope != nullptr;
         scope                                 = scope->previous_) {
        if (scope->outer_ != nullptr) {
            sink = scope->outer_.get();
        }
    }
    return sink;
}

void Builder::SpeculativeInstantiation::attach() {
    if (settled_) {
        return;
    }
    // The errors carry what the body said about them (the instance and the call that asked for it,
    // from addRelatedToErrorsFrom); they are added to the sink in place, in order, and then the
    // scope ends, so the refusal the caller makes next is reported with them.
    for (const Diagnostic *error : inner_->errors()) {
        outer_->add(Diagnostic(*error));
    }
    close();
}

Builder::BodyDiagnostics::BodyDiagnostics(Builder &builder)
    : self_(builder), scope_(builder.speculative()) {
    if (scope_ != nullptr) {
        outer_       = self_.diags_;
        self_.diags_ = scope_->inner_;
    }
}

Builder::BodyDiagnostics::~BodyDiagnostics() {
    if (scope_ != nullptr && self_.diags_ == scope_->inner_) {
        self_.diags_ = outer_;
    }
}

Builder::SpeculativeInstantiation *&Builder::speculativeSlot() { return unitState_->speculative; }

} // namespace camel::compile::gir
