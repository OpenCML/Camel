// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The two reuse readings of a run, printed: every update node with what the plan decided about it
 * (`camel inspect --copies`, camel/runtime/storage_reuse.h), and every operator node with how many
 * places read its value and after which position it is never read again (`camel inspect --reuse`,
 * camel/runtime/operator_reuse.h). Neither decides anything and neither allocates for the program:
 * they read the plan the compiler already built and the counters the profile already keeps. Both
 * start a row with `placeOf`, so a row of one reading is found in the other by its first field.
 */

#include "camel/runtime/storage_reuse.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/error/diagnostics/range.h"
#include "camel/core/operator_table.h"
#include "camel/core/source/ids.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/profile/profile.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/operator_reuse.h"
#include "camel/runtime/program.h"

namespace camel::runtime {

namespace {

/// The plan's decision as the reading's word, for the decisions a plan can actually write. The
/// words themselves and the enum are public (camel/runtime/storage_reuse.h, `UpdateVerdict`): a
/// back end that has to name the same answer in its own output reads them there, so this file is
/// the writer of the classification and not its only holder.
UpdateVerdict verdictOfDecision(StorageReuse decision) {
    switch (decision) {
    case StorageReuse::Input:
        return UpdateVerdict::InPlace;
    case StorageReuse::ByArrayCount:
        return UpdateVerdict::ByCount;
    case StorageReuse::Copy:
        break;
    case StorageReuse::None:
        // The plan holds the node and decided nothing: `None` is the safe answer, not a decision to
        // copy, and printing it as `copied` made the two indistinguishable.
        return UpdateVerdict::Undecided;
    }
    return UpdateVerdict::Copied;
}

/// Whether the node is the loop-state append: `xs->append<v>` on a loop state the plan proved no
/// one else can see (`runtime::planLoopStateReuse`). Read by the id the operator table fixes for
/// it (`camel::core::oper::AppendOwned`, operator_table.h), not by its URI's spelling -- the same
/// test the builder makes when it resolves the operator (builder_control.cpp).
///
/// It is not an in-place form and the plan decided nothing about it, because there is no cell to
/// the array from: the operator asks the array itself whether its storage can be written
/// (Array::writableInPlace) and copies when it cannot, which is the `by-count` reading.
bool isLoopStateAppend(camel::core::OperId oper) noexcept {
    return oper == camel::core::oper::AppendOwned;
}

/// `file:line:column` of the node (1-based, the way a diagnostic writes a place), or
/// `<graph>@<node>` when the node has no source position. The file is the last component of the
/// path, so a reading does not depend on where the tree is checked out. Both reuse readings print
/// it first, so a row of one is found in the other by it.
std::string
placeOf(const GCGraph &graph, gc_node_ref_t ref, const camel::source::SourceContext *sources) {
    const uint64_t origin = graph.nodeOrigin(ref);
    if (sources != nullptr && origin != 0) {
        const camel::source::OriginRecord *record = sources->origin(origin);
        if (record != nullptr && record->primarySpan != camel::source::kInvalidSpanId) {
            const camel::core::error::CharRange range = sources->resolveOrigin(origin);
            std::string path                          = sources->pathForOrigin(origin);
            const size_t separator                    = path.find_last_of("/\\");
            if (separator != std::string::npos) {
                path.erase(0, separator + 1);
            }
            return path + ":" + std::to_string(range.start.line + 1) + ":" +
                   std::to_string(range.start.character + 1);
        }
    }
    return graph.name() + "@" + std::to_string(ref);
}

} // namespace

const char *updateVerdictWord(UpdateVerdict verdict) {
    switch (verdict) {
    case UpdateVerdict::InPlace:
        return "in-place";
    case UpdateVerdict::ByCount:
        return "by-count";
    case UpdateVerdict::Declared:
        return "declared";
    case UpdateVerdict::Copied:
        return "copied";
    case UpdateVerdict::Undecided:
        return "undecided";
    }
    return "copied";
}

std::optional<UpdateVerdict> updateVerdictOf(const ExecPlan &plan, gc_node_ref_t ref) {
    const GCGraph *const graph = plan.graph;
    if (graph == nullptr) {
        return std::nullopt;
    }
    const GCNode *const node = graph->node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Oper) {
        return std::nullopt;
    }
    const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
    if (body == nullptr) {
        return std::nullopt;
    }
    const auto &table                           = camel::core::OperatorTable::instance();
    const std::string_view uri                  = body->uri();
    const std::optional<std::string_view> plain = table.plainForm(uri);
    // The shapes an update node has. The in-place form of an operator: it asks the array at run
    // time. The loop-state append: no decision, recognized by the id the table fixes for it and not
    // by its URI's spelling. And the *copying* form of an operator that has an in-place form --
    // `v = v->append(x)` on an array the compiler did not hand over, or one it could not prove
    // unshared -- which allocates the new storage and hands it back. All three are the update the
    // program wrote; leaving the third one out would be the silence this reading exists to remove,
    // and `copied` is the answer it must be able to give. An operator that has neither form and
    // declares nothing returns a new value and never had the option of reusing its input's
    // storage; that is not an update.
    const bool loopStateAppend = isLoopStateAppend(body->oper);
    const bool copyingForm =
        !plain.has_value() && !loopStateAppend && table.inPlaceForm(uri).has_value();
    // The fourth shape: an operator that declares it reuses an operand
    // (`OperatorTable::declareReusesOperand`). `nn:sgd` is one: `sgd(params, g, lr)` answers a
    // parameter tree whose storage is the one it was handed, and `nn:adam` answers the tree and the
    // state it was handed the same way -- and no in-place form can say it: the value is a *tree*
    // the operator walks leaf by leaf, not the one array `setInPlaceForm` names. The declaration is
    // the operator's own promise that the write asks the array's count at the leaf (design
    // principles 10.5), so the node is an update; without it the node was left out and a training
    // step read `updates 0` -- silence about the one update such a program makes.
    const bool declaredReuse = table.reusesOperand(uri);
    // Only a node whose only claim is the declaration reads `declared`. An in-place form that also
    // declares reuse (the sorts, `:op/set_index_in_place`) keeps the answer its form and the plan
    // give it: that answer was measured, and a measured answer outranks a claimed one.
    const bool declaredOnly =
        declaredReuse && !plain.has_value() && !loopStateAppend && !copyingForm;
    if (!plain.has_value() && !loopStateAppend && !copyingForm && !declaredReuse) {
        return std::nullopt;
    }
    const StorageReuse decided = plan.storageReuseOf(ref).value_or(StorageReuse::None);
    // An in-place form the plan decided nothing about: the back end still runs the in-place form
    // the node names, and that form asks the array at run time (Array::canWriteInPlace), which is
    // the `by-count` reading. The loop-state append asks the array by construction, and so does an
    // operator that declared it reuses an operand: the plan has no cell to read a decision for a
    // tree it never sees as one value, so `decided` is `None` for both. The copying form is the
    // plan's decision too: `None` is `undecided` (the plan decided nothing, so the copying form
    // allocates), `Copy` is `copied` (the plan proved a reader and the node runs the copying
    // form), `Input` is `in-place` (the plan handed the value over and `ExecPlan::operatorUriFor`
    // runs the in-place form), and `ByArrayCount` is `by-count`. `declared` is the fourth answer
    // and it is not the third: `by-count` is measured (the leaf's count answered), `declared` is
    // only claimed (the operator says it reuses, and whether this run allocated cannot be told
    // from here). Printing one word for both would put a promise and a measurement in the same
    // column, and the column is the one the plan's decisions are read with.
    UpdateVerdict read = verdictOfDecision(decided);
    if (copyingForm) {
        read = verdictOfDecision(decided);
    } else if (!plain.has_value() || decided == StorageReuse::None) {
        // An in-place form the plan decided nothing about, the loop-state append, and an operator
        // that only declared reuse: the form asks the array at run time.
        read = UpdateVerdict::ByCount;
    }
    if (declaredOnly) {
        read = UpdateVerdict::Declared;
    }
    return read;
}

void dumpStorageReuse(
    const Program &program, std::ostream &os, const camel::source::SourceContext *sources) {
    const auto &table = camel::core::OperatorTable::instance();
    for (auto *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        // A graph with several writings per value has no plan until they are extracted
        // (GCGraph::execPlan throws), and a graph with no body has nothing to plan. Neither is
        // silence: the graph is named and says it has nothing to read.
        if (!graph->hasNodePayload() || !graph->executable()) {
            os << "COPIES " << graph->name() << " no-plan\n";
            continue;
        }
        const auto heldPlan  = graph->execPlan();
        const ExecPlan &plan = *heldPlan;
        size_t inPlace       = 0;
        size_t byCount       = 0;
        size_t declared      = 0;
        size_t copied        = 0;
        size_t undecided     = 0;
        for (size_t index = 0; index < plan.topo.size(); ++index) {
            const gc_node_ref_t ref = plan.topo[index];
            const std::optional<UpdateVerdict> read = updateVerdictOf(plan, ref);
            if (!read.has_value()) {
                continue;
            }
            const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
            if (body == nullptr) {
                continue;
            }
            switch (*read) {
            case UpdateVerdict::InPlace:
                ++inPlace;
                break;
            case UpdateVerdict::ByCount:
                ++byCount;
                break;
            case UpdateVerdict::Declared:
                ++declared;
                break;
            case UpdateVerdict::Copied:
                ++copied;
                break;
            case UpdateVerdict::Undecided:
                ++undecided;
                break;
            }
            // Every shape answers its own name from the table: the loop-state form has a call shape
            // of its own now (`declareCallForm("std:struct/append_arr_owned", ...)` beside the two
            // forms in src/kernel/builtin/executors/builtin.cpp), so there is no shape left
            // whose name has to be spelled out, and no URI constant in this reading.
            const std::string name = table.writtenName(body->uri());
            os << "COPIES " << placeOf(*graph, ref, sources) << " " << name << " "
               << updateVerdictWord(*read) << "\n";
        }
        os << "COPIES " << graph->name() << " updates "
           << (inPlace + byCount + declared + copied + undecided) << " in-place " << inPlace
           << " by-count " << byCount << " declared " << declared << " copied " << copied
           << " undecided " << undecided << "\n";
    }
}

void dumpOperatorReuse(
    const Program &program, std::ostream &os, const camel::source::SourceContext *sources) {
    const auto &table = camel::core::OperatorTable::instance();
    for (auto *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        // The two shapes with nothing to read: a graph with no body, and one whose values have
        // several writings and so no plan yet. Neither is silence (--copies says the same of
        // itself, in its own words).
        if (!graph->hasNodePayload() || !graph->executable()) {
            os << "REUSE " << graph->name() << " no-plan\n";
            continue;
        }
        const auto heldPlan     = graph->execPlan();
        const ExecPlan &plan    = *heldPlan;
        const GCUseIndex &users = graph->uses();
        size_t operators        = 0;
        for (size_t index = 0; index < plan.topo.size(); ++index) {
            const gc_node_ref_t ref = plan.topo[index];
            const GCNode *node      = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *body = graph->nodeBodyAs<GCOperBody>(ref);
            if (body == nullptr) {
                continue;
            }
            // What reads the value: the reverse of the input table. A sync or an order edge names
            // statements that have to run after this node, not values read from it, so neither is
            // a use; the three port groups are.
            const size_t uses      = users.norm(ref).size() + users.with(ref).size();
            const uint32_t lastUse = plan.lastUseOf(ref);
            ++operators;
            os << "REUSE " << placeOf(*graph, ref, sources) << " " << table.writtenName(body->uri())
               << " uses=" << uses << " last-use=";
            if (lastUse == ExecPlan::kNoLastUse) {
                os << "-";
            } else {
                os << lastUse;
            }
            // The third column is the run's answer and not the compiler's: whether another live
            // value shares the bytes behind this one is the number of holders of a block, which
            // only the array can be asked (Array::canWriteInPlace). A compile-time reading says
            // `unknown`; `REUSE observed` below is what the run recorded.
            os << " alias=unknown\n";
        }
        os << "REUSE " << graph->name() << " operators " << operators << "\n";
    }
    dumpObservedReuse(os);
}

void dumpObservedReuse(std::ostream &os) {
    const camel::profile::UpdateReuseCounters counters = camel::profile::updateReuseCounters();
    os << "REUSE observed plans " << counters.plans << " reuse-input " << counters.reuseInput
       << " by-array-count " << counters.byArrayCount << " copy " << counters.copy
       << " counts in-place " << counters.inPlace << " copied " << counters.copied << "\n";
}

namespace {

/// One answer about one value of a loop's state: the round reuses the storage of the array it is
/// handed (`InPlace`) or it does not (`Copy`).
/// `Unknown` is the third answer, and it is never counted as either of the two.
enum class StateAnswer : uint8_t {
    InPlace,
    Copy,
    Unknown,
};

/// The word a row prints for an answer.
const char *answerWord(StateAnswer answer) {
    switch (answer) {
    case StateAnswer::InPlace:
        return "in-place";
    case StateAnswer::Copy:
        return "copying";
    case StateAnswer::Unknown:
        break;
    }
    return "unknown";
}

/// One state's two answers, the two facts about its first value, and the reason the reading could
/// not ask (nullptr when it could).
struct StateRead {
    StateAnswer plan = StateAnswer::Unknown;
    /// The form the back end runs the chain's updates with, read back from the plan's decision the
    /// way a back end reads it (`ExecPlan::operatorUriFor`): `InPlace` when the decision names the
    /// in-place form, `Copy` when it names the plain one, `Unknown` when a node on the chain has no
    /// decision or its decision names a form the operator it runs does not answer back with.
    StateAnswer form    = StateAnswer::Unknown;
    bool initialCopied  = false;
    bool initialNeeded  = false;
    const char *why     = nullptr;
    /// The condition of the rule that answered "not in place" for an array state (nullptr where the
    /// plan answers in place, and for a state whose value is not an array): the words are `chain`,
    /// `form`, `held`, `beside` and `rounds`, one per condition of `writesInPlace`. Printed only
    /// when the reading asks for it (`dumpLoopStateReuse`'s `withWhy`), because a row is a shape
    /// other readings pin.
    const char *copyWhy = nullptr;
    /// Whether the round hands the state back as its own value: the next value is the state's
    /// port (through forwarders, or a copy of it) and no update sits on the chain. The round then
    /// gives the state's own reference to its result instead of giving the result a reference of
    /// its own, which the run time reads (`loopStatesReturningOwnValue`).
    bool handedBack = false;
    /// The state's value is not an array: there is no storage of the state for the rule to decide
    /// about and no chain to walk. The reading prints a word of its own for it (`no-array`), so a
    /// reader does not take the state for a value the round copies.
    bool noArray = false;
    /// The updates the round writes this state through, from its next value back to the state's
    /// port: the nodes the plan writes a storage decision at (`planLoopStateReuse`).
    std::vector<gc_node_ref_t> chain;
};

/// The value the round hands this state, read off the body's result: a loop that carries several
/// values or collects ends its body in a FILL
/// whose components are the state values first, and `fillNodeOf` links the template as the first
/// Norm input and the values after it, so the j-th state sits at `1 + j`. A loop with one value and
/// nothing beside it hands that value itself. `LoopView::nextState` is the body's result with the
/// forwarders the body's statements left over it looked through -- the node the decision is written
/// at.
std::optional<gc_node_ref_t> stateValueOf(
    const camel::graph::GraphView &view, const LoopView &loop, size_t j, const char *&why) {
    gc_node_ref_t value = loop.nextState();
    if (!loop.valueIsTuple()) {
        return value;
    }
    // A call that makes the tuple -- possibly through a copy of its result -- is a hop this
    // reading can take: both the tuple and the state's value are made inside the callee's graph,
    // so nothing in this graph writes the state in place. A call to a named function is a FUNC
    // node and a call through a function value a CALL node; both are the same hop. The walk stops
    // at the call and both answers are copying, which is the agreement a state whose update is in
    // another graph has.
    for (int hop = 0; hop < 8; ++hop) {
        if (view.shapeOf(value) == camel::ops::OperShape::Construction) {
            break;
        }
        if (view.kindOf(value) == camel::graph::NodeKind::Call ||
            view.kindOf(value) == camel::graph::NodeKind::Func) {
            return value;
        }
        if (view.kindOf(value) == camel::graph::NodeKind::Oper &&
            view.shapeOf(value) == camel::ops::OperShape::Clone) {
            const std::span<const gc_node_ref_t> copied =
                view.inputs(value, camel::graph::PortGroup::Normal);
            if (copied.size() == 1) {
                value = copied.front();
                continue;
            }
        }
        why = "the round's result is not a construction of the state's values";
        return std::nullopt;
    }
    if (view.shapeOf(value) != camel::ops::OperShape::Construction) {
        why = "the round's result is not a construction of the state's values";
        return std::nullopt;
    }
    const std::span<const gc_node_ref_t> parts =
        view.inputs(value, camel::graph::PortGroup::Normal);
    const size_t at = 1 + loop.layout().bodyStateResultIndex(j);
    if (at >= parts.size()) {
        why = "the round's tuple leaves this state to its template: it hands on a constant";
        return std::nullopt;
    }
    return parts[at];
}

/// The plan's own computation of the decision it writes at a loop state's chain, for one value of
/// one loop's state (docs/design/arrays-memory/README.cn.md 4.3.1). Everything it reads is the
/// frozen graph the plan is built on; nothing it reads is the decision `planLoopStateReuse` wrote,
/// which is the answer it is compared against. The rule:
///
///   - the state's round value is one chain of updates -- an operator that has an in-place form --
///     whose last link is the state's next value and whose first is the state's port;
///   - every value on the chain has one reader besides the loop node's handback of the state's
///     next value: the loop node's handback is the loop's own name for it, not a reader that keeps
///     it, so no earlier value of the state is held anywhere else in the round;
///   - the port feeds nothing but that chain. A round that reads the state beside its update
///     answers "not in place": the update would write an array that read still sees, so the round
///     does not own it. That is a decision, not a refusal to answer, and it is the conservative
///     one;
///   - no reader of the loop's value reads the rounds as a sequence: the loop's value is the
///     sequence of its states, so a round that wrote in place would put the same array in every
///     position. A member read of the loop's value answers for one component of it -- for a state,
///     the value it ended with, which is handed out after the rounds and is not a reader of them,
///     and neither is what reads that value; for a collecting slot, the rounds, and then what reads
///     that component decides: a length or the last element of it looks
///     no further back, a position that is not the last one reads the rounds as a sequence, and a
///     construction that puts the value into the arguments of a call is walked on to that call --
///     which is handed the rounds and decides what it reads of them on its own graph;
///   - the chain can be written in place at all: every update on it has an in-place form.
///
/// "Not in place" is an answer, not the absence of one: a state whose value is not an array, whose
/// round leaves it unchanged, whose chain has no in-place form, or whose chain passes through a hop
/// this graph does not write at (a call's result, a projection) is a state both sides answer "not
/// in place" for, and that agreement is the reading. Only the hop that hands the state its value
/// and cannot be read at all leaves the reading with nothing to compare, and that is
/// `not-compared`.
StateRead readLoopState(
    const GCGraph &graph, gc_node_ref_t loopRef, size_t j, const camel::core::OperatorTable &table,
    const ExecPlan *plan) {
    StateRead read;
    const camel::graph::GraphView &view = graph.view();
    const LoopView loop(graph, loopRef);
    const camel::core::type::Type *type = loop.stateType(j);
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
        // No array, no storage to reuse and no bytes to write over: nothing on the state's chain is
        // an update and the plan asks for nothing. Both answers are "not in place", and they agree;
        // the reading names the reason (`no-array`) instead of printing `copying`, which would say
        // the round copies a state it makes.
        read.plan    = StateAnswer::Copy;
        read.form    = StateAnswer::Copy;
        read.noArray = true;
        return read;
    }
    const gc_node_ref_t port = loop.bodyStateParam(j);
    gc_node_ref_t value      = kInvalidNodeRef;
    {
        const std::optional<gc_node_ref_t> next = stateValueOf(view, loop, j, read.why);
        if (!next.has_value()) {
            return read;
        }
        value = *next;
    }
    // Whether every update on the chain can be written in place at all -- a fact about the operator
    // table, not about a choice anyone made: a plain update that has an in-place form can be, and a
    // node already named by its in-place form decides at run time from the array's own count. A
    // call on the chain is neither, so no side can write that state in place.
    bool everyUpdateHasInPlaceForm = true;
    // The updates the round writes the state through. Kept in the answer because the plan writes
    // its decision at each of them (`planLoopStateReuse`): the chain is the only place that says
    // which nodes a state's storage question is about.
    std::vector<gc_node_ref_t> &chain = read.chain;
    size_t hops = 0;
    while (value != port) {
        if (value == kInvalidNodeRef || !view.contains(value)) {
            read.why = "the state's next value does not reach its port";
            return read;
        }
        const GCNode *node = graph.node(value);
        if (node == nullptr) {
            read.why = "the state's next value is not a node of this graph";
            return read;
        }
        if (++hops > 64) {
            read.why = "the state's chain is longer than this reading walks";
            return read;
        }
        // A member read of a construction takes one of the values it writes. A loop that collects
        // hands the round's state back inside such a construction -- the state first, the collected
        // values after it -- so the chain leaves the body through a read of one of those values.
        // The walk goes on from the value the read takes: the construction's template is a constant
        // and belongs to no round, and walking into it would end the chain before any update it
        // wrote.
        if (const std::optional<MemberRead> member = memberReadOf(graph, value);
            member.has_value() && member->kind == MemberKind::TupleIndex) {
            const std::vector<gc_node_ref_t> written =
                camel::transforms::constructionValuesOf(view, member->value);
            if (member->place < written.size()) {
                value = written[member->place];
                continue;
            }
        }
        if (node->kind != GCNodeKind::Oper) {
            // A hop that is not an operator. Two of them hand a value on and are walked past: a
            // GATE forwards it, a PICK takes one component out (the projection of a round's tuple).
            // Any other -- the result of a call, a function value, a constant -- is a point past
            // which nothing of this graph writes the state in place, because what it hands back was
            // made inside another graph. The reading stops the walk there and answers from what it
            // has: "not in place" on both sides when no update was reached, and the graph's own
            // forms when one was. Reporting it instead would say "the reading cannot follow this
            // node kind" and print that limit as if it were a fact about the graph.
            if (node->kind != GCNodeKind::Gate && node->kind != GCNodeKind::Pick) {
                everyUpdateHasInPlaceForm = false;
                break;
            }
        } else {
            const GCOperBody *body = graph.nodeBodyAs<GCOperBody>(value);
            if (body == nullptr) {
                read.why = "the state's chain passes through a node with no operator";
                return read;
            }
            // An update is an operator the table gives a form to, either side of the pair: the node
            // a program writes names the plain form, and a node already carried over names the
            // in-place one. Asking for the plain form's in-place form alone would miss the second
            // kind.
            const bool isUpdate       = table.inPlaceForm(body->uri()).has_value() ||
                                        table.plainForm(body->uri()).has_value();
            everyUpdateHasInPlaceForm = everyUpdateHasInPlaceForm && isUpdate;
            if (isUpdate) {
                chain.push_back(value);
            }
        }
        const std::span<const gc_node_ref_t> inputs =
            view.inputs(value, camel::graph::PortGroup::Normal);
        if (inputs.empty()) {
            read.why = "a node on the state's chain consumes no value";
            return read;
        }
        value = inputs.front();
    }
    if (chain.empty()) {
        // The round hands the state back as the port itself, or through nodes that have no form to
        // write in place with (a call's result, say): nothing here writes the state, on either
        // side. When the walk did reach the port the round's next value is the state's own value,
        // which `loopStatesReturningOwnValue` reads as a round the state keeps its own reference
        // for.
        read.plan       = StateAnswer::Copy;
        read.form       = StateAnswer::Copy;
        read.copyWhy    = "chain";
        read.handedBack = value == port;
        return read;
    }
    const GCUseIndex &users = graph.uses();
    // Whether some reader of a value on the chain keeps it -- the rule's question, asked upwards
    // from the value the update hands back. A reader that assembles the state's value (the
    // construction of a round with several values, a GATE that forwards it, a member read that
    // takes one out) is walked past, and a read that cannot keep what it reads (a length, the
    // emptiness, the last element) is not a reader of the value. Anything else is a holder, and a
    // holder is what makes the write a copy (design principles 10.5, 11.3).
    const auto assemblesTheValue = [&](gc_node_ref_t node) {
        const GCNode *held = graph.node(node);
        if (held == nullptr) {
            return false;
        }
        if (held->kind == GCNodeKind::Gate || held->kind == GCNodeKind::Pick) {
            return true;
        }
        return view.shapeOf(node) == camel::ops::OperShape::Construction ||
               view.shapeOf(node) == camel::ops::OperShape::Access;
    };
    // Whether the loop's first value is not its own: it is not this graph's own update, or that
    // value has another reader. The same fact is recorded for the reading's `initial=...` word and
    // decides how the entry starts the state; the loop node's handback of the state's next value is
    // the loop's own name for it either way, not a holder.
    const gc_node_ref_t handed = loop.initialState(j);
    const GCNode *handedNode   = graph.node(handed);
    if (handedNode != nullptr && handedNode->kind == GCNodeKind::Oper) {
        const GCOperBody *body = graph.nodeBodyAs<GCOperBody>(handed);
        read.initialCopied     = body != nullptr && body->oper == camel::core::oper::CopyArray;
    }
    gc_node_ref_t first = handed;
    if (read.initialCopied) {
        const std::span<const gc_node_ref_t> copiedFrom =
            view.inputs(handed, camel::graph::PortGroup::Normal);
        if (copiedFrom.empty()) {
            read.why = "the copy in front of the loop reads no value";
            return read;
        }
        first = copiedFrom.front();
    }
    const GCNode *firstNode = graph.node(first);
    bool firstIsUpdate      = false;
    if (firstNode != nullptr && firstNode->kind == GCNodeKind::Oper) {
        const GCOperBody *body = graph.nodeBodyAs<GCOperBody>(first);
        firstIsUpdate          = body != nullptr && (table.inPlaceForm(body->uri()).has_value() ||
                                                     table.plainForm(body->uri()).has_value());
    }
    size_t otherReaders = 0;
    for (const gc_node_ref_t reader : graph.uses().norm(first)) {
        if (reader != loopRef && reader != handed) {
            ++otherReaders;
        }
    }
    for (const gc_node_ref_t reader : graph.uses().with(first)) {
        if (reader != loopRef && reader != handed) {
            ++otherReaders;
        }
    }
    read.initialNeeded         = !firstIsUpdate || otherReaders != 0;
    const gc_node_ref_t result = loop.valueIsTuple() ? loop.bodyResult() : kInvalidNodeRef;
    const auto keepsIt         = [&](gc_node_ref_t from) {
        std::vector<gc_node_ref_t> work{from};
        std::vector<gc_node_ref_t> examined;
        while (!work.empty()) {
            const gc_node_ref_t at = work.back();
            work.pop_back();
            for (const gc_node_ref_t reader : users.norm(at)) {
                // The round's own result, the loop node handing the state's next value back, or a
                // reader already answered for. The handback is the loop's own name for the next
                // round, not another holder; a first value the loop does not own is kept by its
                // owner and by the entry's copy, not by this handback.
                if (reader == result || reader == loopRef ||
                    std::ranges::find(examined, reader) != examined.end()) {
                    continue;
                }
                examined.push_back(reader);
                if (assemblesTheValue(reader)) {
                    work.push_back(reader);
                    continue;
                }
                if (!camel::runtime::fact::readsOnlyTheEndOf(graph, reader)) {
                    return true;
                }
            }
            for (const gc_node_ref_t reader : users.with(at)) {
                if (reader == result || reader == loopRef ||
                    std::ranges::find(examined, reader) != examined.end()) {
                    continue;
                }
                examined.push_back(reader);
                if (assemblesTheValue(reader)) {
                    work.push_back(reader);
                    continue;
                }
                if (!camel::runtime::fact::readsOnlyTheEndOf(graph, reader)) {
                    return true;
                }
            }
        }
        return false;
    };
    bool held = false;
    for (size_t i = 0; i < chain.size(); ++i) {
        const std::span<const gc_node_ref_t> readers = users.norm(chain[i]);
        if (i + 1 < chain.size()) {
            // The next update on the chain is the one reader the round writes for; anything else
            // has to be a read that cannot keep the value.
            for (const gc_node_ref_t reader : readers) {
                const bool keeps = reader != chain[i + 1] &&
                                   !camel::runtime::fact::readsOnlyTheEndOf(graph, reader);
                if (keeps) {
                    held = held || keepsIt(chain[i]);
                }
            }
            continue;
        }
        held = held || keepsIt(chain[i]);
    }
    // A round that reads the state beside its update: the plan answers "not in place" (the
    // comment on the rule above says why), and the reading keeps walking so the form the plan's
    // decision names can be read off the chain. Both groups count. A reader of
    // the Normal group works on the value; a reader of the With group takes the array as a
    // parameter it keeps -- the value an append appends (`std:struct/append_arr` takes the array
    // in Normal and the appended value in With), the element a construction is filled with. A
    // round that wrote the state in place would change what such a reader kept. A reader that only
    // takes the end of the array is not one of them: a length or the last element reads the array
    // and keeps nothing of it, which is the same reader the walk over a value's readers skips.
    bool readsStateBesideItsUpdate = false;
    for (const gc_node_ref_t reader : users.norm(port)) {
        if (reader != chain.front()) {
            readsStateBesideItsUpdate = true;
        }
    }
    for (const gc_node_ref_t reader : users.with(port)) {
        if (reader == chain.front()) {
            continue;
        }
        if (camel::runtime::fact::readsOnlyTheEndOf(graph, reader)) {
            continue;
        }
        readsStateBesideItsUpdate = true;
    }
    // What the plan decided, read back the way a back end reads it: the graph holds the operators
    // the program wrote -- the plan no longer retargets a node -- so the only answer the run has is
    // the plan's decision, turned into a form by `operatorUriFor`, the one place that does that
    // turning. A decision that hands the storage over, or leaves it to the array's own count, must
    // name the in-place form; a decision to copy must name the plain one. A node with no decision
    // at all, and a decision its form does not answer back, are `Unknown`: the plan and the run
    // would not be saying the same thing, and the reading reports that instead of counting it as an
    // answer.
    if (plan != nullptr) {
        bool everyHandsOver = true;
        bool everyCopies    = true;
        bool answered       = true;
        for (const gc_node_ref_t update : chain) {
            const std::optional<StorageReuse> inPlan = plan->storageReuseOf(update);
            if (!inPlan.has_value() || *inPlan == StorageReuse::None) {
                answered = false;
                break;
            }
            const StorageReuse decision = *inPlan;
            const bool inPlaceForm = table.plainForm(plan->operatorUriFor(update)).has_value();
            const bool handsOver   = decision != StorageReuse::Copy;
            if (inPlaceForm != handsOver) {
                // The decision names the form the run does not answer with: the plan says one thing
                // and the operator the back end calls says another, which is no answer at all.
                answered = false;
                break;
            }
            if (handsOver) {
                everyCopies = false;
            } else {
                everyHandsOver = false;
            }
        }
        read.form = !answered        ? StateAnswer::Unknown
                    : everyHandsOver ? StateAnswer::InPlace
                    : everyCopies    ? StateAnswer::Copy
                                     : StateAnswer::Unknown;
    }
    // The rule's own answer is computed below in either case: `planLoopStateReuse` asks this
    // function for it with no plan to read back, and that answer is what the plan writes.
    // The loop's value is the sequence of the states its rounds leave only when it wraps its state
    // (several states or a collection) or delivers a stream: a reader that needs the rounds as a
    // sequence sees the same array in every position of a state written in place. A loop with one
    // state and no collection whose value is not a stream hands out that state itself; its readers
    // read the state, not the rounds.
    const camel::core::type::Type *loopValueType = view.typeOf(loopRef);
    const bool valueHoldsRounds =
        loop.valueIsTuple() ||
        (loopValueType != nullptr && loopValueType->code() == camel::core::type::TypeCode::Stream);
    bool readsRounds = false;
    const std::span<const gc_node_ref_t> loopValueReaders =
        valueHoldsRounds ? graph.uses().norm(loopRef) : std::span<const gc_node_ref_t>{};
    for (const gc_node_ref_t reader : loopValueReaders) {
        // A member read of the loop's value answers for one component of it -- for a state, the
        // value it ended with, for a collecting slot, the rounds. A state's own component is handed
        // out after all the rounds and nothing writes it after the loop, so that read, and whatever
        // reads what it hands out, are not readers of the rounds. A collecting slot's component
        // holds the rounds themselves: a length or the last element looks no further back, a
        // position that is not the last one reads the rounds as a sequence, and a construction that
        // puts the value into the arguments of a call is walked on to that call.
        if (view.shapeOf(reader) == camel::ops::OperShape::Access) {
            if (const auto member = memberReadOf(graph, reader);
                member.has_value() && member->kind == MemberKind::TupleIndex &&
                member->value == loopRef && member->place < loop.stateCount()) {
                continue;
            }
            bool looksBack = false;
            std::vector<gc_node_ref_t> work(
                graph.uses().norm(reader).begin(),
                graph.uses().norm(reader).end());
            for (const gc_node_ref_t beyond : graph.uses().with(reader)) {
                work.push_back(beyond);
            }
            std::vector<gc_node_ref_t> examined;
            while (!work.empty() && !looksBack) {
                const gc_node_ref_t at = work.back();
                work.pop_back();
                if (at == kInvalidNodeRef || !view.contains(at) ||
                    std::ranges::find(examined, at) != examined.end()) {
                    continue;
                }
                examined.push_back(at);
                const GCNode *n = graph.node(at);
                if (n == nullptr) {
                    continue;
                }
                // A call is handed the rounds and its own graph decides what it reads of them: the
                // node that names a callee, and a function value the graph invokes, whose exits
                // carry what the callee answered. The build reads both the way it reads any other
                // reader of a value.
                if (n->kind == GCNodeKind::Call || n->kind == GCNodeKind::Func) {
                    continue;
                }
                // A construction puts the value into what it is made for -- the arguments of the
                // call that reads it -- so the walk goes on to what that construction serves.
                if (view.shapeOf(at) == camel::ops::OperShape::Construction) {
                    for (const gc_node_ref_t beyond : graph.uses().norm(at)) {
                        work.push_back(beyond);
                    }
                    for (const gc_node_ref_t beyond : graph.uses().with(at)) {
                        work.push_back(beyond);
                    }
                    continue;
                }
                if (!camel::runtime::fact::readsOnlyTheEndOf(graph, at)) {
                    looksBack = true;
                }
            }
            if (looksBack) {
                readsRounds = true;
            }
            continue;
        }
        if (!camel::runtime::fact::readsOnlyTheEndOf(graph, reader)) {
            readsRounds = true;
        }
    }
    // Whether a reader of the rounds reads one array in every position or a prefix per position. A
    // collection slot holds each round's array as a prefix view of the array the rounds grow
    // (`camel::execute::detail::tapeEntryOf`) whenever the value it holds is an array whose
    // elements are pure data -- the question `Array::isCompact` answers at run time, asked of the
    // type here. A view reads the bytes that were there when it was made and an append writes past
    // them, so every entry keeps the prefix its round ended with and no position holds the storage
    // the round writes: a reader of the rounds reads prefixes and is no reason to copy. A slot
    // holding anything else keeps the value the round produced, and a reader of the rounds is a
    // reason to copy.
    bool roundsAreReadThroughViews = false;
    for (size_t c = 0; c < loop.collectionCount(); ++c) {
        const camel::core::type::Type *element = loop.collectionElemType(c);
        if (element != nullptr && element->code() == camel::core::type::TypeCode::Array &&
            camel::core::type::arrayStorageFor(
                static_cast<const camel::core::type::ArrayType *>(element)->elemType()) ==
                camel::core::type::ArrayStorage::Compact) {
            roundsAreReadThroughViews = true;
            break;
        }
    }
    // The plan's answer: the round writes in place only where the chain can be written in place, no
    // earlier value of the state is kept, the round reads nothing else off the state, and no reader
    // of the loop's value reads the rounds as one array in every position. The first value's copy
    // is a different fact -- an array another name holds is copied once, at the entry or by the
    // first update that would write it -- so it is compared on its own by the caller and never
    // turns this answer.
    const bool writesInPlace = everyUpdateHasInPlaceForm && !held && !readsStateBesideItsUpdate &&
                               (!readsRounds || roundsAreReadThroughViews);
    read.plan = writesInPlace ? StateAnswer::InPlace : StateAnswer::Copy;
    // Which of the conditions answered "not in place", in the order they are asked: the name is
    // what
    // `--loop-state-why` prints, and the one printed is the one that decided the row.
    if (!writesInPlace) {
        read.copyWhy = !everyUpdateHasInPlaceForm  ? "form"
                       : held                      ? "held"
                       : readsStateBesideItsUpdate ? "beside"
                                                   : "rounds";
    }
    return read;
}

} // namespace

void planLoopStateReuse(const GCGraph &graph, ExecPlan &plan) {
    // The writer of a loop state's storage decision. The reading above states the rule; this is the
    // same rule applied to the graph the plan was built from, and its answer is written where every
    // back end reads it: the column of the update nodes the round writes the state through. A state
    // the rule cannot read at all is left to the array's own count (`StorageReuse::ByArrayCount`),
    // which is in place when the array is the only holder -- the safe answer, and never a third
    // one. A chain node the plan has no position for is skipped: no decision reaches the back end
    // there, and the reading says so (`Unknown`) instead of guessing.
    const auto &table = camel::core::OperatorTable::instance();
    for (size_t index = 0; index < plan.topo.size(); ++index) {
        const gc_node_ref_t ref = plan.topo[index];
        const GCNode *node      = graph.node(ref);
        if (node == nullptr || node->kind != GCNodeKind::Loop) {
            continue;
        }
        const LoopView loop(graph, ref);
        for (size_t j = 0; j < loop.stateCount(); ++j) {
            const StateRead read       = readLoopState(graph, ref, j, table, nullptr);
            const StorageReuse written = read.plan == StateAnswer::InPlace ? StorageReuse::Input
                                         : read.plan == StateAnswer::Copy
                                             ? StorageReuse::Copy
                                             : StorageReuse::ByArrayCount;
            for (const gc_node_ref_t update : read.chain) {
                const size_t at = update < plan.topoIndexByRef.size() ? plan.topoIndexByRef[update]
                                                                      : ExecPlan::kNotInPlan;
                if (at == ExecPlan::kNotInPlan || at >= plan.storageReuseAt.size()) {
#ifndef NDEBUG
                    // The rule gave an answer for a chain node the plan holds no slot for. A
                    // release build drops it, which is the safe answer and the one the reading
                    // cannot see; a debug build says so, with the graph, the node and the answer
                    // that was about to be dropped.
                    throw std::logic_error(
                        std::format(
                            "loop-state reuse: graph '{}' node {} is on a loop state's chain and "
                            "the plan holds no slot for it, so the answer {} the rule gave would "
                            "be dropped silently",
                            graph.name(),
                            update,
                            static_cast<int>(written)));
#else
                    continue;
#endif
                }
                plan.storageReuseAt[at] = written;
            }
        }
    }
}

uint32_t loopStatesHandingOverTheirFirstValue(const GCGraph &graph, gc_node_ref_t loopRef) {
    // The reading's own `initial=<reused>` answer, for the run time: a state the plan answers in
    // place whose first value is the one this graph's update made, with no other reader, is a value
    // the loop can take over -- the first round writes it in place and no copy is made at the entry
    // for a name nothing reads again.
    const auto &table = camel::core::OperatorTable::instance();
    const LoopView loop(graph, loopRef);
    uint32_t handed = 0;
    for (size_t j = 0; j < loop.stateCount() && j < 32; ++j) {
        const StateRead read = readLoopState(graph, loopRef, j, table, nullptr);
        if (read.plan == StateAnswer::InPlace && !read.initialNeeded) {
            handed |= static_cast<uint32_t>(1u) << j;
        }
    }
    return handed;
}

uint32_t loopStatesNeedingEntryCopy(const GCGraph &graph, gc_node_ref_t loopRef) {
    // The plan's row itself, for the run time: the entry copies an array only for a state the plan
    // answers `InPlace`, whose first value the loop does not take over, and which the graph does
    // not already copy in front of the loop. A state the plan replaces each round, or one the plan
    // already has a copy of, starts as a name and is never copied at the entry just because it is
    // an array.
    const auto &table = camel::core::OperatorTable::instance();
    const LoopView loop(graph, loopRef);
    uint32_t copies = 0;
    for (size_t j = 0; j < loop.stateCount() && j < 32; ++j) {
        const StateRead read = readLoopState(graph, loopRef, j, table, nullptr);
        if (read.plan == StateAnswer::InPlace && read.initialNeeded && !read.initialCopied) {
            copies |= static_cast<uint32_t>(1u) << j;
        }
    }
    return copies;
}

uint32_t loopStatesReturningOwnValue(const GCGraph &graph, gc_node_ref_t loopRef) {
    // For the run time: a state's round may hand the state's own object back as the round's result
    // instead of giving the result a reference of its own. That is the case when the plan answers
    // the state `InPlace` (the update chain returns the state's own array) and when the round hands
    // the state's value back unchanged as the state's own port (the state's next value is the port,
    // nothing on the chain writes it); a state the reading cannot answer is kept here too, and the
    // round then keeps the reference it does today. The state's value is the result's value only as
    // an array: a state that is not an array carries no storage the round can write or hand back,
    // and the result holds its own reference to it (the counted fold returns its box through the
    // round's tuple and must not keep a second one per round).
    const auto &table = camel::core::OperatorTable::instance();
    const LoopView loop(graph, loopRef);
    uint32_t rounds = 0;
    for (size_t j = 0; j < loop.stateCount() && j < 32; ++j) {
        const camel::core::type::Type *type = loop.stateType(j);
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
            continue;
        }
        const StateRead read = readLoopState(graph, loopRef, j, table, nullptr);
        if (read.plan != StateAnswer::Copy || read.handedBack) {
            rounds |= static_cast<uint32_t>(1u) << j;
        }
    }
    return rounds;
}

void dumpLoopStateReuse(
    const Program &program, std::ostream &os, const camel::source::SourceContext *sources,
    bool withWhy) {
    const auto &table  = camel::core::OperatorTable::instance();
    size_t plans       = 0;
    size_t states      = 0;
    size_t agree       = 0;
    size_t disagree    = 0;
    size_t notCompared = 0;
    size_t enumerated  = 0;
    for (auto *graph : program.graphs()) {
        if (graph == nullptr || !graph->hasNodePayload() || !graph->executable()) {
            continue;
        }
        const auto heldPlan  = graph->execPlan();
        const ExecPlan &plan = *heldPlan;
        for (size_t index = 0; index < plan.topo.size(); ++index) {
            const gc_node_ref_t ref = plan.topo[index];
            const GCNode *node      = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Loop) {
                continue;
            }
            ++plans;
            const LoopView loop(*graph, ref);
            for (size_t j = 0; j < loop.stateCount(); ++j) {
                const StateRead read = readLoopState(*graph, ref, j, table, &plan);
                ++enumerated;
                os << "LOOPSTATE " << placeOf(*graph, ref, sources) << " state " << j;
                if (read.why != nullptr) {
                    ++notCompared;
                    os << " not-compared: " << read.why << "\n";
                    continue;
                }
                // Two answers agree when they say the same thing about the storage. "Not in place"
                // is one of the two answers, so a state both sides leave copying agrees. The
                // comparison is the rule against what the plan wrote -- not against a form the
                // build chose: the writer and the rule are one mechanism now, and what the reading
                // checks is that the writer's decisions reach the operators the back ends run.
                const bool agrees = read.plan == read.form;
                if (agrees) {
                    ++agree;
                } else {
                    ++disagree;
                }
                // Two of the "not in place" states get a word of their own, because `copying` would
                // say the round copies an array where nothing is copied: `unchanged` when the
                // round hands the state back as its own value (the chain has no update, and the
                // round keeps the state's own reference -- `loopStatesReturningOwnValue`), and
                // `no-array` when the state's value is not an array (there is no storage of the
                // state to write, the round makes its own value). Both are the reading's words, as
                // `declared` is the `--copies` reading's: the rule's answer stays "not in place"
                // and the decision the plan writes is the same one. A state whose chain has an
                // update, or passes a hop where nothing is written in place, stays `copying`:
                // there the round's value is not the array it was handed.
                const bool unchanged = read.handedBack && read.chain.empty();
                const char *planWord = read.noArray ? "no-array"
                                       : unchanged  ? "unchanged"
                                                    : answerWord(read.plan);
                const char *formWord = read.noArray ? "no-array"
                                       : unchanged  ? "unchanged"
                                                    : answerWord(read.form);
                os << " plan=" << planWord << " form=" << formWord
                   << " initial=" << (read.initialCopied ? "copied" : "reused")
                   << " agree=" << (agrees ? "yes" : "no");
                if (withWhy && read.plan == StateAnswer::Copy && read.copyWhy != nullptr) {
                    os << " why=" << read.copyWhy;
                }
                os << "\n";
            }
        }
    }
    os << "LOOPSTATE observed plans " << plans << " states " << enumerated << " agree " << agree
       << " disagree " << disagree << " not-compared " << notCompared << "\n";
}

} // namespace camel::runtime
