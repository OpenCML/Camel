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
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "camel/core/error/diagnostics/range.h"
#include "camel/core/operator_table.h"
#include "camel/core/source/ids.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/base.h"
#include "camel/profile/profile.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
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
    case StorageReuse::None:
        break;
    }
    return UpdateVerdict::Copied;
}

/// Whether the node is the loop-state append: `xs->append<v>` on a loop state the compiler proved
/// no one else can see (Builder::markLoopStateInPlace). Read by the id the operator table fixes for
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
    const StorageReuse decided = plan.storageReuseOf(ref);
    // An in-place form the plan decided nothing about: the back end still runs the in-place form
    // the node names, and that form asks the array at run time (Array::canWriteInPlace), which is
    // the `by-count` reading. The loop-state append asks the array by construction, and so does an
    // operator that declared it reuses an operand: the plan has no cell to read a decision for a
    // tree it never sees as one value, so `decided` is `None` for both. The copying form allocates
    // by construction, which is `copied` -- unless the plan handed it the value it was given (
    // nothing else reads that value, so the node runs the in-place form the operator declares,
    // `ExecPlan::operatorUriFor`), and then the answer is the plan's own decision and this row is
    // where it is read. `declared` is the fourth answer and it is not the third: `by-count` is
    // measured (the leaf's count answered), `declared` is only claimed (the operator says it
    // reuses, and whether this run allocated cannot be told from here). Printing one word for both
    // would put a promise and a measurement in the same column, and the column is the one the
    // plan's decisions are read with.
    UpdateVerdict read = verdictOfDecision(decided);
    if (copyingForm) {
        read = decided == StorageReuse::Input || decided == StorageReuse::ByArrayCount
                   ? verdictOfDecision(decided)
                   : UpdateVerdict::Copied;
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
        const ExecPlan &plan = graph->execPlan();
        size_t inPlace       = 0;
        size_t byCount       = 0;
        size_t declared      = 0;
        size_t copied        = 0;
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
            }
            // Every shape answers its own name from the table: the loop-state form has a call shape
            // of its own now (`declareCallForm("std:struct/append_arr_owned", ...)` beside the two
            // forms in src/stdlib/std/builtin/executors/builtin.cpp), so there is no shape left
            // whose name has to be spelled out, and no URI constant in this reading.
            const std::string name = table.writtenName(body->uri());
            os << "COPIES " << placeOf(*graph, ref, sources) << " " << name << " "
               << updateVerdictWord(*read) << "\n";
        }
        os << "COPIES " << graph->name() << " updates " << (inPlace + byCount + declared + copied)
           << " in-place " << inPlace << " by-count " << byCount << " declared " << declared
           << " copied " << copied << "\n";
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
        const ExecPlan &plan    = graph->execPlan();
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

/// The answer the plan's computation and the build's rule give one value of a loop's state: the
/// round reuses the storage of the array it is handed (`InPlace`) or it does not (`Copy`).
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
    StateAnswer plan    = StateAnswer::Unknown;
    StateAnswer builder = StateAnswer::Unknown;
    bool initialCopied  = false;
    bool initialNeeded  = false;
    const char *why     = nullptr;
};

/// The value the round hands this state, read off the body's result the way the build reads it
/// (`markLoopStateInPlace`): a loop that carries several values or collects ends its body in a FILL
/// whose components are the state values first, and `fillNodeOf` links the template as the first
/// Norm input and the values after it, so the j-th state sits at `1 + j`. A loop with one value and
/// nothing beside it hands that value itself. `LoopView::nextState` is the body's result with the
/// forwarders the body's statements left over it looked through, which is the node the build marks.
std::optional<gc_node_ref_t> stateValueOf(
    const camel::graph::GraphView &view, const LoopView &loop, size_t j, const char *&why) {
    const gc_node_ref_t value = loop.nextState();
    if (!loop.valueIsTuple()) {
        return value;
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

/// The plan's own computation of the decision the build writes into the graph, for one value of one
/// loop's state (docs/design/arrays-memory/README.cn.md 4.3.1). Everything it reads is the frozen
/// graph the plan is built on; nothing it reads is the operator the build chose, which is the
/// answer it is compared against. The rule, in the build's own terms:
///
///   - the state's round value is one chain of updates -- an operator that has an in-place form --
///     whose last link is the state's next value and whose first is the state's port;
///   - every value on the chain has one reader, so no earlier value of the state is held anywhere
///     else in the round;
///   - the port feeds nothing but that chain. A round that reads the state beside its update is a
///     round the build lets through only where it orders that read before the write; the plan does
///     not have that order rule, so it answers "not in place" for such a state. That is a decision,
///     not a refusal to answer, and it is the conservative one;
///   - no reader of the loop's value reads the rounds as a sequence: the loop's value is the
///     sequence of its states, so a round that wrote in place would put the same array in every
///     position. A member read of a state's value answers for the last round only and is not such a
///     reader;
///   - the chain can be written in place at all: every update on it has an in-place form.
///
/// "Not in place" is an answer, not the absence of one: a state whose value is not an array, whose
/// round leaves it unchanged, whose chain has no in-place form, or whose chain passes through a hop
/// this graph does not write at (a call's result, a projection) is a state both sides answer "not
/// in place" for, and that agreement is the reading. Only the hop that hands the state its value
/// and cannot be read at all leaves the reading with nothing to compare, and that is
/// `not-compared`.
StateRead readLoopState(
    const GCGraph &graph, gc_node_ref_t loopRef, size_t j,
    const camel::core::OperatorTable &table) {
    StateRead read;
    const camel::graph::GraphView &view = graph.view();
    const LoopView loop(graph, loopRef);
    const camel::core::type::Type *type = loop.stateType(j);
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
        // No array, no storage to reuse and no bytes to write over: the build retargets nothing and
        // the plan asks for nothing. Both sides answer "not in place", and they agree.
        read.plan    = StateAnswer::Copy;
        read.builder = StateAnswer::Copy;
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
    // table, not about the build's choice: a plain update that has an in-place form can be, and an
    // update the build already retargeted is the in-place form itself. A call on the chain is
    // neither, so no side can write that state in place.
    bool everyUpdateHasInPlaceForm = true;
    std::vector<gc_node_ref_t> chain;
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
            // The build's own test for an update (`markLoopStateInPlaceOne`'s `isUpdateOperator`):
            // an operator the table gives a form to, either side of the pair. The graph holds the
            // build's answer, so a node the build retargeted is already the in-place form -- asking
            // for the plain form's in-place form alone would call the build's own answer "not an
            // update".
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
        // side.
        read.plan    = StateAnswer::Copy;
        read.builder = StateAnswer::Copy;
        return read;
    }
    const GCUseIndex &users = graph.uses();
    // Whether some reader of a value on the chain keeps it -- the build's question, asked upwards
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
    const gc_node_ref_t result = loop.valueIsTuple() ? loop.bodyResult() : kInvalidNodeRef;
    const auto keepsIt         = [&](gc_node_ref_t from) {
        std::vector<gc_node_ref_t> work{from};
        std::vector<gc_node_ref_t> examined;
        while (!work.empty()) {
            const gc_node_ref_t at = work.back();
            work.pop_back();
            for (const gc_node_ref_t reader : users.norm(at)) {
                if (reader == result || std::ranges::find(examined, reader) != examined.end()) {
                    continue; // the round's own result, or a reader already answered for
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
                if (reader == result || std::ranges::find(examined, reader) != examined.end()) {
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
    // comment on the rule above says why), and the reading keeps walking so the build's own
    // answer -- what the graph holds -- can be read off the chain.
    bool readsStateBesideItsUpdate = false;
    for (const gc_node_ref_t reader : users.norm(port)) {
        if (reader != chain.front()) {
            readsStateBesideItsUpdate = true;
        }
    }
    // What the build wrote, read off the graph alone: every update on the chain in its
    // in-place form (it proved the round owns the array) or not (it did not, or a reader of
    // the loop's value needed every round kept). The two queries name the two sides
    // (`operator_table.h`): `plainForm(uri)` answers for an in-place form -- it names the operator
    // that form stands for, and nullopt when `uri` is not one -- and `inPlaceForm(uri)` for a plain
    // operator that has a form. Reading them the other way round calls every in-place node copying.
    bool everyInPlace = true;
    for (const gc_node_ref_t update : chain) {
        const std::string_view uri = graph.nodeBodyAs<GCOperBody>(update)->uri();
        everyInPlace               = everyInPlace && table.plainForm(uri).has_value();
    }
    read.builder = everyInPlace ? StateAnswer::InPlace : StateAnswer::Copy;
    // The first value: the build hands the loop a private array. A value an update of this graph
    // produced that nothing else reads or holds a name of is already the loop's own; every other
    // first value -- a literal, a parameter, a call's result, a projection of a struct -- is copied
    // once, in front of the loop, and the rounds then write that copy in place
    // (`markLoopStateInPlaceOne`). The plan reads the two facts off the graph: whether a copy node
    // stands between the first value and the loop, and whether the value the loop would otherwise
    // hold is such an update.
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
    read.initialNeeded = !firstIsUpdate || otherReaders != 0;
    // The loop's value is the sequence of the states its rounds leave: a reader that needs the
    // rounds as a sequence sees the same array in every position of a state written in place.
    bool readsRounds = false;
    for (const gc_node_ref_t reader : graph.uses().norm(loopRef)) {
        // A member read of the loop's value reads one value -- the last round's state -- and cannot
        // see an earlier round's, so it is not a reader of the sequence.
        if (view.shapeOf(reader) == camel::ops::OperShape::Access) {
            continue;
        }
        if (!camel::runtime::fact::readsOnlyTheEndOf(graph, reader)) {
            readsRounds = true;
        }
    }
    // The plan's answer: the round writes in place only where the chain can be written in place, no
    // earlier value of the state is kept, the round reads nothing else off the state, and no reader
    // of the loop's value asks for the rounds as a sequence. The first value's copy is a different
    // fact -- the build copies a value the loop does not own even when the rounds then write in
    // place -- so it is compared on its own by the caller and never turns this answer.
    const bool writesInPlace =
        everyUpdateHasInPlaceForm && !held && !readsStateBesideItsUpdate && !readsRounds;
    read.plan = writesInPlace ? StateAnswer::InPlace : StateAnswer::Copy;
    return read;
}

} // namespace

void dumpLoopStateReuse(
    const Program &program, std::ostream &os, const camel::source::SourceContext *sources) {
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
        const ExecPlan &plan = graph->execPlan();
        for (size_t index = 0; index < plan.topo.size(); ++index) {
            const gc_node_ref_t ref = plan.topo[index];
            const GCNode *node      = graph->node(ref);
            if (node == nullptr || node->kind != GCNodeKind::Loop) {
                continue;
            }
            ++plans;
            const LoopView loop(*graph, ref);
            for (size_t j = 0; j < loop.stateCount(); ++j) {
                const StateRead read = readLoopState(*graph, ref, j, table);
                ++enumerated;
                os << "LOOPSTATE " << placeOf(*graph, ref, sources) << " state " << j;
                if (read.why != nullptr) {
                    ++notCompared;
                    os << " not-compared: " << read.why << "\n";
                    continue;
                }
                // Two answers agree when they say the same thing about the storage. "Not in place"
                // is one of the two answers, so a state both sides leave copying agrees. The two
                // facts about the first value are compared only where a copy could stand in
                // front of the loop at all: a state the rounds copy needs no private first value.
                const bool agrees =
                    read.plan == read.builder &&
                    (read.plan == StateAnswer::Copy || read.initialCopied == read.initialNeeded);
                if (agrees) {
                    ++agree;
                } else {
                    ++disagree;
                }
                os << " plan=" << answerWord(read.plan) << " builder=" << answerWord(read.builder)
                   << " initial=" << (read.initialCopied ? "copied" : "reused")
                   << " agree=" << (agrees ? "yes" : "no") << "\n";
            }
        }
    }
    os << "LOOPSTATE observed plans " << plans << " states " << enumerated << " agree " << agree
       << " disagree " << disagree << " not-compared " << notCompared << "\n";
}

} // namespace camel::runtime
