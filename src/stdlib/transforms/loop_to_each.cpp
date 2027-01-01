// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The judgment and the rewrite of a loop into a repetition (`loop_to_each.h`).
 *
 * The judgment is the one `vmap` always read: the facts of the rounds (`core.commute`,
 * `core.terminates`, `core.effects`: the loop's footprint read once) and the shape of the loop
 * (one space, one condition for the batch, a round whose value is one expression of no branch or
 * repetition of its own). It is written here, once, and its refusal names the loop and the
 * condition of the repetition that failed.
 *
 * The rewrite is a copy of the function (`cloneRuntimeGraphWhole`) with each loop the judgment
 * takes standing as an EACH: the round's value is the body's value, the space is the loop's space
 * (a range for an interval, the constant array for an array), and the state the loop carried, the
 * append that grew it, the pick that kept a round and the read of the collected array have no
 * node. The EACH's condition (when the loop kept a value) is its own region over the same
 * element, copied as written -- constants, primitives, calls and the element -- so that the lift
 * reads one condition for the batch. Nothing of the loop's own regions is left: the nodes of a
 * round that answer nothing are dropped, and a loop whose body holds anything else is refused by
 * name rather than half copied.
 */

#include "loop_to_each.h"

#include "camel/core/context/context.h"
#include "camel/core/mm.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/node_operator_view.h"
#include "camel/runtime/program.h"

#include "node_order.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

namespace {

namespace rt = camel::runtime;
namespace mm = camel::core::mm;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::toSlot;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::runtime::gc_node_ref_t;

/// What a loop's round count is computed from, as far as a batch can tell.
enum class LoopCount {
    /// The condition reads neither the example nor a value the loop carries: every row runs the
    /// same number of rounds.
    Constant,
    /// The condition reads the value the batch is spread over: each row would run its own number
    /// of rounds.
    TheExample,
    /// The condition reads a value a round carries. Whether every row's state keeps the count
    /// equal is not something a reading of the body settles.
    TheCarried,
};

/// A channel of a loop whose value is several places: one array a repetition collects. The
/// round's value is what one round contributes to it; a state channel's value is the value the
/// append that grows the carried array was handed.
struct LoopChannel {
    gc_node_ref_t stateRead  = rt::kInvalidNodeRef;
    gc_node_ref_t append     = rt::kInvalidNodeRef;
    gc_node_ref_t roundValue = rt::kInvalidNodeRef;
    Type *arrayType          = nullptr;
    bool fromState           = false;
};

/// A place of the loop's value tuple: the state the rounds carry, or a slot they fill. `channels`
/// are the channels that make the place's value, in member order: one array for a place whose
/// value is an array, one per leaf array for a tuple of them.
struct LoopPlace {
    Type *type = nullptr;
    bool state = false;
    std::vector<size_t> channels;
    std::vector<gc_node_ref_t> readers;
};

/// A loop of the body that the rewrite turns into an EACH: what the judgment read of it, and the
/// nodes of the source the repetition replaces or reads differently.
struct LoopPlan {
    gc_node_ref_t loop        = rt::kInvalidNodeRef;
    uint32_t bodyRegion       = 0;
    uint32_t thenArm          = 0;
    uint32_t elseArm          = 0;
    gc_node_ref_t elementPort = rt::kInvalidNodeRef;
    gc_node_ref_t statePort   = rt::kInvalidNodeRef;
    gc_node_ref_t roundPort   = rt::kInvalidNodeRef;
    gc_node_ref_t append      = rt::kInvalidNodeRef;
    gc_node_ref_t roundValue  = rt::kInvalidNodeRef;
    gc_node_ref_t pick        = rt::kInvalidNodeRef;
    gc_node_ref_t condition   = rt::kInvalidNodeRef;
    gc_node_ref_t space       = rt::kInvalidNodeRef;
    // A collecting LOOP's own value is the tuple of the state it grew and the slot it collected
    // into: the array the program reads is the state, the component the `access` beside the loop
    // reads (`valueAccess`), and the tuple the round hands the state on in is the fill the loop
    // reads as its body's answer (`bodyResult`).
    gc_node_ref_t valueAccess = rt::kInvalidNodeRef;
    gc_node_ref_t bodyResult  = rt::kInvalidNodeRef;
    // The `to_range` call an interval was written as: the LOOP walks the pair of its bounds, not
    // the range value, so the call is read by nothing.
    std::vector<gc_node_ref_t> deadNodes;
    Type *spaceType   = nullptr; // the source space value's type
    Type *portType    = nullptr; // the round's element port's type
    Type *valueType   = nullptr; // the arrays the rounds collect
    bool interval     = false;
    bool keep         = false;
    int64_t fromValue = 0;
    int64_t toValue   = 0;
    // A loop whose value is a tuple of places (a pair `jvp` keeps, a pair and its histories): one
    // repetition per array channel it grows, and the places it hands on rebuilt from them.
    bool general           = false;
    size_t statePlaceCount = 0;
    std::vector<gc_node_ref_t> statePorts;
    std::vector<LoopChannel> channels;
    std::vector<LoopPlace> places;
};

/// The params of a region with one port: the round's element.
FunctionType *portParams(Type *type) {
    camel::core::type::param_vec_t params;
    params.push_back({type, false});
    return FunctionType::create(camel::core::type::param_vec_t{}, params, Type::Void());
}

/// The dependency cone of `root`: the node and everything its ordinary and `with` inputs reach.
void coneOf(const rt::GCGraph &g, gc_node_ref_t root, std::vector<gc_node_ref_t> &out) {
    std::vector<gc_node_ref_t> work{root};
    std::vector<char> seen(g.nodeCount(), 0);
    while (!work.empty()) {
        const gc_node_ref_t x = work.back();
        work.pop_back();
        if (x >= g.nodeCount() || seen[x] != 0 || g.node(x) == nullptr) {
            continue;
        }
        seen[x] = 1;
        out.push_back(x);
        for (const gc_node_ref_t input : g.normInputsOf(x)) {
            work.push_back(input);
        }
        for (const gc_node_ref_t input : g.withInputsOf(x)) {
            work.push_back(input);
        }
    }
}

/// What the condition of `loop` is computed from: the dependency cone of the condition region's
/// result, followed backwards to the ports it ends at.
///
/// A loop is a region of the graph and not a value: its condition and its body are control regions
/// of the same graph, and the value a round carries is a port of those regions
/// (`camel/runtime/graph.h#GCRegion`). A port the condition reaches is therefore either a parameter
/// of the function -- the batch -- or a port of the loop's own regions -- a value the round
/// carries.
LoopCount loopCountSourceOf(const rt::GCGraph &function, gc_node_ref_t loop) {
    const std::vector<gc_node_ref_t> parameters =
        function.view().ports(camel::graph::PortGroup::Normal);
    const auto isParameter = [&parameters](gc_node_ref_t ref) {
        return std::find(parameters.begin(), parameters.end(), ref) != parameters.end();
    };
    gc_node_ref_t condition = rt::kInvalidNodeRef;
    for (uint32_t r = 1; r < function.regionCount(); ++r) {
        const rt::GCRegion *region = function.region(r);
        if (region != nullptr && region->kind == rt::GCRegionKind::LoopCond &&
            region->owner == loop) {
            condition = region->result;
            break;
        }
    }
    if (condition == rt::kInvalidNodeRef || condition >= function.nodeCount()) {
        return LoopCount::Constant;
    }
    std::vector<char> visited(function.nodeCount(), 0);
    std::vector<gc_node_ref_t> pending{condition};
    // Both answers are looked for before either is given: a condition can read the example *and* a
    // value a round carries (`while i < int(x)`), and the cone's order is not the graph's order, so
    // the answer must not depend on which input happened to be taken first.
    bool readsTheExample = false;
    bool readsCarried    = false;
    while (!pending.empty()) {
        const gc_node_ref_t ref = pending.back();
        pending.pop_back();
        if (ref >= function.nodeCount() || visited[ref] != 0) {
            continue;
        }
        visited[ref]           = 1;
        const rt::GCNode *node = function.node(ref);
        if (node == nullptr) {
            continue;
        }
        if (node->kind == rt::GCNodeKind::Port) {
            if (isParameter(ref)) {
                readsTheExample = true;
                continue;
            }
            const uint32_t portRegion = function.nodeRegion(ref);
            const rt::GCRegion *region =
                portRegion < function.regionCount() ? function.region(portRegion) : nullptr;
            if (region != nullptr && (region->kind == rt::GCRegionKind::LoopCond ||
                                      region->kind == rt::GCRegionKind::LoopBody)) {
                readsCarried = true;
            }
            // A capture or a `with` port reads the same at every row.
            continue;
        }
        for (const gc_node_ref_t input : function.normInputsOf(ref)) {
            pending.push_back(input);
        }
    }
    if (readsTheExample) {
        return LoopCount::TheExample;
    }
    return readsCarried ? LoopCount::TheCarried : LoopCount::Constant;
}

/// The nodes a value of the function can still read: what the function answers, what every region
/// answers, and every node that may have an effect or that runs other nodes (a call, a closure, a
/// loop, a repetition, a gate, a join). A value none of those reads computes nothing the answer or
/// the effect of the function depends on, and a reader that reads only such values is dropped
/// before a loop is written as a repetition.
std::vector<char> liveValuesOf(const rt::GCGraph &g) {
    const auto &view = g.view();
    std::vector<char> seen(g.nodeCount(), 0);
    std::vector<gc_node_ref_t> work;
    const auto add = [&](gc_node_ref_t x) {
        if (x >= seen.size() || x == rt::kInvalidNodeRef || seen[x] != 0 || g.node(x) == nullptr) {
            return;
        }
        seen[x] = 1;
        work.push_back(x);
    };
    add(g.exitNodeRef());
    for (uint32_t r = 0; r < g.regionCount(); ++r) {
        const rt::GCRegion *part = g.region(r);
        if (part != nullptr) {
            add(part->result);
        }
    }
    for (gc_node_ref_t x = 0; x < g.nodeCount(); ++x) {
        if (g.node(x) == nullptr) {
            continue;
        }
        switch (view.kindOf(x)) {
        case camel::graph::NodeKind::Func:
        case camel::graph::NodeKind::Call:
        case camel::graph::NodeKind::Bind:
        case camel::graph::NodeKind::Loop:
        case camel::graph::NodeKind::Each:
        case camel::graph::NodeKind::Gate:
        case camel::graph::NodeKind::Join:
            add(x);
            break;
        case camel::graph::NodeKind::Oper:
            if (camel::core::OperatorTable::instance().effectOf(view.operatorOf(x)) !=
                camel::core::sem::Effect::Pure) {
                add(x);
            }
            break;
        default:
            break;
        }
    }
    while (!work.empty()) {
        const gc_node_ref_t x = work.back();
        work.pop_back();
        for (const gc_node_ref_t in : g.normInputsOf(x)) {
            add(in);
        }
        for (const gc_node_ref_t in : g.withInputsOf(x)) {
            add(in);
        }
    }
    return seen;
}

/// The state read and the value a round contributes that an append hands the state on with. An
/// append the builder wrote is `:struct/append_arr`; a tangent append is the call of a ruleset
/// function whose body is one append of its arguments (`rulesets.jvp#append_tangent`), and its
/// operands are mapped back through the call to the round.
bool appendOperandsOf(
    const rt::GCGraph &g, const rt::Program *program, gc_node_ref_t node, gc_node_ref_t &stateRead,
    gc_node_ref_t &value, int depth = 0) {
    if (depth > 6 || g.node(node) == nullptr) {
        return false;
    }
    const auto &view = g.view();
    if (view.kindOf(node) == camel::graph::NodeKind::Oper &&
        view.operatorOf(node) == camel::core::oper::Append) {
        const auto norm = g.normInputsOf(node);
        const auto with = g.withInputsOf(node);
        if (norm.size() != 1 || with.size() != 1) {
            return false;
        }
        stateRead = norm.front();
        value     = with.front();
        return true;
    }
    if (view.kindOf(node) != camel::graph::NodeKind::Func || program == nullptr) {
        return false;
    }
    const rt::GCGraph *const callee = program->calleeOf(program->enclosingTable(g), g, node);
    if (callee == nullptr || callee->exitNodeRef() == rt::kInvalidNodeRef) {
        return false;
    }
    gc_node_ref_t innerState = rt::kInvalidNodeRef;
    gc_node_ref_t innerValue = rt::kInvalidNodeRef;
    if (!appendOperandsOf(
            *callee,
            program,
            callee->exitNodeRef(),
            innerState,
            innerValue,
            depth + 1)) {
        return false;
    }
    const auto normalPorts  = callee->view().ports(camel::graph::PortGroup::Normal);
    const auto contextPorts = callee->view().ports(camel::graph::PortGroup::Context);
    const auto callerNorm   = g.normInputsOf(node);
    const auto callerWith   = g.withInputsOf(node);
    const auto mapBack      = [&](gc_node_ref_t in, gc_node_ref_t &out) {
        for (size_t i = 0; i < normalPorts.size(); ++i) {
            if (normalPorts[i] == in) {
                if (i >= callerNorm.size()) {
                    return false;
                }
                out = callerNorm[i];
                return true;
            }
        }
        for (size_t i = 0; i < contextPorts.size(); ++i) {
            if (contextPorts[i] == in) {
                if (i >= callerWith.size()) {
                    return false;
                }
                out = callerWith[i];
                return true;
            }
        }
        return false;
    };
    return mapBack(innerState, stateRead) && mapBack(innerValue, value);
}

/// The node that reads the state a state place carries at `path`: the port itself for an array, the
/// member reads of it one per member of the path for a tuple of arrays.
gc_node_ref_t
stateReadAt(const rt::GCGraph &g, gc_node_ref_t port, const std::vector<uint32_t> &path) {
    const auto &view      = g.view();
    gc_node_ref_t current = port;
    for (const uint32_t index : path) {
        gc_node_ref_t found = rt::kInvalidNodeRef;
        for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
            const auto read = memberReadOf(view, r);
            if (read.has_value() && read->kind == rt::MemberKind::TupleIndex &&
                read->value == current && read->place == index) {
                found = r;
                break;
            }
        }
        if (found == rt::kInvalidNodeRef) {
            return rt::kInvalidNodeRef;
        }
        current = found;
    }
    return current;
}

/// Whether a state's type is arrays, and the paths that reach them: `T[]` is one leaf at the empty
/// path, a tuple of them is one leaf per member, in member order.
bool arrayLeavesOf(
    Type *type, std::vector<uint32_t> &path,
    std::vector<std::pair<std::vector<uint32_t>, Type *>> &out) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::Array) {
        out.emplace_back(path, type);
        return true;
    }
    if (type->code() != TypeCode::Tuple) {
        return false;
    }
    auto *const tuple = dynamic_cast<TupleType *>(type);
    if (tuple == nullptr) {
        return false;
    }
    for (size_t i = 0; i < tuple->size(); ++i) {
        path.push_back(static_cast<uint32_t>(i));
        const bool ok = arrayLeavesOf(tuple->typeAt(i), path, out);
        path.pop_back();
        if (!ok) {
            return false;
        }
    }
    return true;
}

/// Judges a loop whose value is a tuple of places: the state the rounds carry (one array, or a
/// tuple of arrays, one per leaf) and the slots they fill. Each place a live reader reads has to be
/// a channel a repetition can collect: an array whose rounds append one value per round, computed
/// from nothing the loop carries. A place no live value reads is dropped with the nodes that read
/// it: the whole tuple is the thread the program reads its arrays through, not a value a round
/// answers. `applied` says whether the loop has this shape at all; false means the one-array
/// judgment below reads it.
bool judgeLoopPlaces(
    const rt::GCGraph &g, const rt::Program *program, gc_node_ref_t loop, uint32_t body,
    gc_node_ref_t answer, const rt::FillPayload &answerFill, const std::vector<char> &live,
    LoopPlan &plan, std::string &construct, std::string &why, bool &applied) {
    applied           = false;
    const auto refuse = [&](std::string made, std::string reason) {
        construct = std::move(made);
        why       = std::move(reason);
        return false;
    };
    const auto &view      = g.view();
    auto *const valueType = dynamic_cast<TupleType *>(g.node(loop)->dataType());
    const auto ports      = g.regionPorts(body);
    if (valueType == nullptr || ports.size() < 2 || valueType->size() < 2) {
        return true;
    }
    const size_t placeCount = valueType->size();
    const size_t stateCount = ports.size() - 1;
    if (stateCount > placeCount) {
        return true;
    }
    applied              = true;
    plan.general         = true;
    plan.statePlaceCount = stateCount;
    plan.elementPort     = ports[0];
    plan.portType        = g.node(ports[0]) != nullptr ? g.node(ports[0])->dataType() : nullptr;
    plan.statePorts.assign(ports.begin() + 1, ports.end());
    plan.bodyResult     = answer;
    const auto loopWith = g.withInputsOf(loop);
    plan.roundPort      = loopWith.empty() ? rt::kInvalidNodeRef : loopWith.back();
    // The value the body answers: one value per place, in place order.
    std::vector<gc_node_ref_t> member(placeCount, rt::kInvalidNodeRef);
    for (size_t k = 0; k < answerFill.values.size(); ++k) {
        const auto place = answerFill.slotOf(k);
        if (place >= placeCount || member[place] != rt::kInvalidNodeRef) {
            return refuse(
                "a loop",
                "the loop's body answers a tuple whose components are not the loop's places: a "
                "repetition of its rounds cannot write the place each round answers");
        }
        member[place] = answerFill.values[k];
    }
    for (size_t p = 0; p < placeCount; ++p) {
        if (member[p] == rt::kInvalidNodeRef) {
            return refuse(
                "a loop",
                "the loop's body answers no value for one of the places its value has: a "
                "repetition of its rounds cannot write it");
        }
    }
    // The places: the state the body's ports carry first, then the slots the rounds fill. The
    // readers of a place are the member reads of the loop that a live value reads; a reader no
    // value reads is dropped before the loop is written.
    plan.places.assign(placeCount, LoopPlace{});
    std::vector<std::vector<gc_node_ref_t>> readers(placeCount);
    for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
        if (g.node(r) == nullptr || live[r] == 0) {
            continue;
        }
        const auto read = memberReadOf(view, r);
        if (read.has_value() && read->kind == rt::MemberKind::TupleIndex && read->value == loop &&
            read->place < placeCount) {
            readers[read->place].push_back(r);
        }
    }
    for (size_t p = 0; p < stateCount; ++p) {
        Type *const carried =
            g.node(ports[1 + p]) != nullptr ? g.node(ports[1 + p])->dataType() : nullptr;
        if (carried == nullptr || !camel::core::type::typeEquals(carried, valueType->typeAt(p))) {
            return refuse(
                "a loop",
                "the loop's body hands the state on in a value its port does not carry: the state "
                "the repetition would thread is not the loop's place");
        }
    }
    // The appends that grow the state's arrays, scanned once over the body.
    struct AppendNode {
        gc_node_ref_t node      = rt::kInvalidNodeRef;
        gc_node_ref_t stateRead = rt::kInvalidNodeRef;
        gc_node_ref_t value     = rt::kInvalidNodeRef;
    };
    std::vector<AppendNode> appends;
    for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
        if (g.node(r) == nullptr || g.nodeRegion(r) != body) {
            continue;
        }
        gc_node_ref_t sr = rt::kInvalidNodeRef;
        gc_node_ref_t v  = rt::kInvalidNodeRef;
        if (appendOperandsOf(g, program, r, sr, v)) {
            appends.push_back({r, sr, v});
        }
    }
    // What a round's value may read: nothing the loop carries (the state's ports, the appends that
    // grow it, the loop itself), no branch or repetition of its own, nothing from another region.
    const auto checkRound = [&](gc_node_ref_t roundValue) -> bool {
        std::vector<gc_node_ref_t> cone;
        coneOf(g, roundValue, cone);
        for (const gc_node_ref_t x : cone) {
            if (g.node(x) == nullptr || x == plan.elementPort) {
                continue;
            }
            const bool statePort = std::find(plan.statePorts.begin(), plan.statePorts.end(), x) !=
                                   plan.statePorts.end();
            bool append          = false;
            for (const auto &a : appends) {
                append = append || a.node == x;
            }
            if (x == loop || statePort || append) {
                return refuse(
                    "a loop whose round reads the state it carries",
                    "the value a round answers is computed from the state the loop carries: the "
                    "rounds would depend on one another, and a repetition of them has no state");
            }
            if (view.kindOf(x) == camel::graph::NodeKind::Pick ||
                view.kindOf(x) == camel::graph::NodeKind::Loop ||
                view.kindOf(x) == camel::graph::NodeKind::Each) {
                return refuse(
                    "a loop whose round holds a branch or a repetition of its own",
                    "the value a round answers is computed through a branch or a repetition inside "
                    "the round: the lifted round is one lifted expression, and a branch or a "
                    "repetition in it is not written");
            }
            const uint32_t r = g.nodeRegion(x);
            if (r != 0 && r != plan.bodyRegion) {
                return refuse(
                    "a loop whose round holds a branch or a repetition of its own",
                    "the value a round answers is computed inside another region of the body: only "
                    "the round's own region is lifted");
            }
        }
        return true;
    };
    for (size_t p = 0; p < placeCount; ++p) {
        LoopPlace &place = plan.places[p];
        place.type       = valueType->typeAt(p);
        place.state      = p < stateCount;
        place.readers    = readers[p];
        if (place.readers.empty()) {
            continue;
        }
        if (place.state) {
            std::vector<std::pair<std::vector<uint32_t>, Type *>> leaves;
            std::vector<uint32_t> path;
            if (!arrayLeavesOf(place.type, path, leaves)) {
                return refuse(
                    "a loop",
                    "the state the loop carries is not an array or a tuple of arrays: a repetition "
                    "of its rounds collects arrays");
            }
            for (const auto &leaf : leaves) {
                const gc_node_ref_t stateRead = stateReadAt(g, plan.statePorts[p], leaf.first);
                if (stateRead == rt::kInvalidNodeRef) {
                    return refuse(
                        "a loop",
                        "the state the loop carries is read in a shape the round does not write: a "
                        "repetition of its rounds cannot thread it");
                }
                const AppendNode *found = nullptr;
                for (const auto &a : appends) {
                    if (a.stateRead == stateRead) {
                        if (found != nullptr) {
                            found = nullptr;
                            break;
                        }
                        found = &a;
                    }
                }
                if (found == nullptr) {
                    return refuse(
                        "a loop",
                        "the loop's round does not append one value to the array it collects: the "
                        "state is not the array the rounds grew");
                }
                auto *const arrayType = dynamic_cast<ArrayType *>(leaf.second);
                if (arrayType == nullptr || g.node(found->value) == nullptr ||
                    !camel::core::type::typeEquals(
                        g.node(found->value)->dataType(),
                        arrayType->firstDimensionElement())) {
                    return refuse(
                        "a loop",
                        "the append that grows a state's array appends a value of another type: a "
                        "repetition of its rounds collects the array's elements");
                }
                LoopChannel channel;
                channel.stateRead  = stateRead;
                channel.append     = found->node;
                channel.roundValue = found->value;
                channel.arrayType  = leaf.second;
                channel.fromState  = true;
                plan.channels.push_back(channel);
                place.channels.push_back(plan.channels.size() - 1);
            }
            for (const size_t ch : place.channels) {
                if (!checkRound(plan.channels[ch].roundValue)) {
                    return false;
                }
            }
        } else {
            auto *const arrayType = dynamic_cast<ArrayType *>(place.type);
            if (arrayType == nullptr || g.node(member[p]) == nullptr ||
                !camel::core::type::typeEquals(
                    g.node(member[p])->dataType(),
                    arrayType->firstDimensionElement())) {
                return refuse(
                    "a loop",
                    "the value a round fills a slot with is not an element of the array the slot "
                    "collects: a repetition of its rounds collects the array's elements");
            }
            LoopChannel channel;
            channel.roundValue = member[p];
            channel.arrayType  = place.type;
            channel.fromState  = false;
            plan.channels.push_back(channel);
            place.channels.push_back(plan.channels.size() - 1);
            if (!checkRound(member[p])) {
                return false;
            }
        }
    }
    return true;
}

/// The one judgment of a loop: whether its rounds can run as a repetition, and which condition of
/// that repetition failed when they cannot. Every failed condition is named.
bool judgeLoop(
    const rt::GCGraph &g, const rt::Program *program, gc_node_ref_t loop,
    camel::facts::Store &facts, LoopPlan &plan, std::string &construct, std::string &why) {
    const auto refuse = [&](std::string made, std::string reason) {
        construct = std::move(made);
        why       = std::move(reason);
        return false;
    };
    const auto &view = g.view();
    plan.loop        = loop;
    // 1. The round count. The two counts a batch cannot run in step keep their readings: a round
    // count that depends on the example, and one computed from the values the loop carries.
    switch (loopCountSourceOf(g, loop)) {
    case LoopCount::TheExample:
        return refuse(
            "a loop whose round count depends on the example",
            "the loop's condition reads a value the batch is spread over, so the rows do not all "
            "run the same number of rounds: a repetition of its rounds needs the masked loop (run "
            "to the slowest row, the rows that finished keep their state), and that is not built "
            "yet");
    case LoopCount::TheCarried:
        return refuse(
            "a loop whose round count is computed from the values it carries",
            "the loop's condition reads a value a round carries, so whether every row runs the "
            "same number of rounds cannot be read off the body alone: the form of a loop that "
            "carries a batch is not built yet");
    case LoopCount::Constant:
        break;
    }
    // 2. The loop's regions: one body region. A condition or filter the loop owns as a region of
    // its own is not the branch its body keeps, and no region of its own can be a repetition's.
    uint32_t body = 0;
    for (uint32_t r = 1; r < g.regionCount(); ++r) {
        const rt::GCRegion *part = g.region(r);
        if (part == nullptr || part->owner != loop) {
            continue;
        }
        if (part->kind != rt::GCRegionKind::LoopBody || body != 0) {
            return refuse(
                "a loop",
                "the loop's rounds have a condition or a filter of their own: such a loop does not "
                "collect the array its rounds answer, and a repetition of its rounds is not "
                "written");
        }
        body = r;
    }
    if (body == 0) {
        return refuse("a loop", "the loop has no body region: its rounds answer nothing to repeat");
    }
    plan.bodyRegion = body;
    // 3. What the rounds collect. A loop whose value is a tuple of places -- the state it carries
    // and the slots its rounds fill, as `jvp` writes a collection's pair and its histories -- is
    // judged place by place, one repetition per array channel it grows. A loop whose value is one
    // array (or the tuple of one array and its thread) is judged below, as one array.
    if (const Type *const loopValueType =
            g.node(loop) != nullptr ? g.node(loop)->dataType() : nullptr;
        loopValueType != nullptr && loopValueType->code() == TypeCode::Tuple) {
        const rt::GCRegion *const part = g.region(body);
        const gc_node_ref_t answer     = part != nullptr ? part->result : rt::kInvalidNodeRef;
        const auto answerFill =
            answer != rt::kInvalidNodeRef ? fillPayloadOf(g, answer) : std::nullopt;
        if (answerFill.has_value() && answerFill->fillKind == rt::GCFillKind::Tuple) {
            const std::vector<char> live = liveValuesOf(g);
            bool applied                 = false;
            if (!judgeLoopPlaces(
                    g,
                    program,
                    loop,
                    body,
                    answer,
                    answerFill.value(),
                    live,
                    plan,
                    construct,
                    why,
                    applied)) {
                return false;
            }
        }
    }
    if (!plan.general) {
        // 3. What the rounds collect: an array, grown from a state by appending each round's value
        // (a kept value appends it in one arm of the branch the round ends with).
        //
        // A comprehension that collects writes its array through a state the builder keeps as one
        // component of a tuple: the LOOP's own value is `(the state, the slots collected into)` and
        // the array the program reads is the state, which the `access` beside the loop reads out
        // (the builder hands the loop's visible value over that read). The array is the array the
        // rounds grew, read once; the tuple is the loop's thread of it and not a value a round
        // answers. A loop whose value is an array collects it as its own value (a value the
        // condition keeps), and that is the same array read one way further on.
        Type *valueType           = g.node(loop) != nullptr ? g.node(loop)->dataType() : nullptr;
        gc_node_ref_t valueAccess = rt::kInvalidNodeRef;
        if (valueType != nullptr && valueType->code() == TypeCode::Tuple) {
            for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
                // The read beside the loop that hands the collected array over reads place 0 of the
                // loop's value by place: the member read the operator's declaration states, as
                // `memberReadOf` answers it.
                const std::optional<MemberRead> member = memberReadOf(view, r);
                if (!member.has_value() || member->kind != rt::MemberKind::TupleIndex ||
                    member->value != loop || member->place != 0) {
                    continue;
                }
                const rt::GCNode *const read = g.node(r);
                Type *const readType         = read != nullptr ? read->dataType() : nullptr;
                if (readType == nullptr || readType->code() != TypeCode::Array) {
                    continue;
                }
                valueAccess = r;
                valueType   = readType;
                break;
            }
        }
        if (valueType == nullptr || valueType->code() != TypeCode::Array) {
            return refuse(
                "a loop",
                "the loop does not collect the array its rounds answer: its value is not the array "
                "they "
                "grew, so there is no one value to give the batch's rows");
        }
        plan.valueAccess                           = valueAccess;
        plan.valueType                             = valueType;
        const std::span<const gc_node_ref_t> ports = g.regionPorts(body);
        if (ports.size() != 2 || g.node(ports[0]) == nullptr || g.node(ports[1]) == nullptr ||
            g.node(ports[1])->dataType() != valueType) {
            return refuse(
                "a loop",
                "the loop's body does not give its round one element and carry one array: the "
                "state it "
                "carries is not the array its rounds collect");
        }
        plan.elementPort = ports[0];
        plan.statePort   = ports[1];
        plan.portType    = g.node(ports[0])->dataType();
        // The slot the loop counts its rounds in is the port the node keeps last among its `with`
        // inputs (loop.h `LoopView::roundPort`); the repetition keeps the same slot on its own
        // port.
        const auto loopWith = g.withInputsOf(loop);
        plan.roundPort      = loopWith.empty() ? rt::kInvalidNodeRef : loopWith.back();
        const rt::GCRegion *const bodyPart = g.region(body);
        const gc_node_ref_t result = bodyPart != nullptr ? bodyPart->result : rt::kInvalidNodeRef;
        if (result == rt::kInvalidNodeRef || g.node(result) == nullptr) {
            return refuse(
                "a loop",
                "the loop's body yields no node: its rounds answer nothing to repeat");
        }
        if (view.kindOf(result) == camel::graph::NodeKind::Pick) {
            // A value the condition keeps: `if c then append(out, v) else out`.
            plan.pick       = result;
            plan.keep       = true;
            const auto norm = g.normInputsOf(result);
            if (norm.empty() || g.node(norm.front()) == nullptr) {
                return refuse(
                    "a loop",
                    "the branch that keeps a round has no condition: the rounds cannot be told "
                    "apart");
            }
            plan.condition   = norm.front();
            uint32_t arms[2] = {0, 0};
            for (uint32_t r = 1; r < g.regionCount(); ++r) {
                const rt::GCRegion *part = g.region(r);
                if (part == nullptr || part->kind != rt::GCRegionKind::Arm ||
                    part->owner != result) {
                    continue;
                }
                if (part->index < 2) {
                    arms[part->index] = r;
                }
            }
            if (arms[0] == 0 || arms[1] == 0) {
                return refuse(
                    "a loop",
                    "the branch that keeps a round does not have the two arms a kept value "
                    "has");
            }
            plan.thenArm                       = arms[0];
            plan.elseArm                       = arms[1];
            const rt::GCRegion *const thenPart = g.region(plan.thenArm);
            const rt::GCRegion *const elsePart = g.region(plan.elseArm);
            if (thenPart == nullptr || thenPart->result == rt::kInvalidNodeRef) {
                return refuse("a loop", "the arm that appends a round yields no node");
            }
            if (elsePart == nullptr || elsePart->result != plan.statePort) {
                return refuse(
                    "a loop",
                    "the branch that keeps a round does not hand the state on unchanged when the "
                    "round "
                    "is dropped: the loop is not one array grown by appending each kept value");
            }
            plan.append = thenPart->result;
        } else if (
            const auto fill = fillPayloadOf(g, result); valueAccess != rt::kInvalidNodeRef &&
                                                        fill.has_value() &&
                                                        fill->fillKind == rt::GCFillKind::Tuple) {
            // The round hands the state it grew on as one component of a tuple (the value the loop
            // itself has): the append that grows the state is the component the state's next value
            // fills. The other component is the slot collected into, the same append read as the
            // round's answer, and the tuple itself stands for the loop's thread and not for a
            // value.
            plan.bodyResult = result;
            plan.append     = rt::kInvalidNodeRef;
            for (size_t k = 0; k < fill->size(); ++k) {
                if (fill->slotOf(k) == 0) {
                    plan.append = fill->values[k];
                    break;
                }
            }
        } else {
            plan.append = result;
        }
        if (view.kindOf(plan.append) != camel::graph::NodeKind::Oper ||
            view.operatorOf(plan.append) != camel::core::oper::Append) {
            return refuse(
                "a loop",
                "the loop's round does not append one value to the array it collects: the state is "
                "not "
                "the array the rounds grew");
        }
        const auto appendNorm = g.normInputsOf(plan.append);
        const auto appendWith = g.withInputsOf(plan.append);
        if (appendNorm.size() != 1 || appendNorm.front() != plan.statePort ||
            appendWith.size() != 1 || g.node(appendWith.front()) == nullptr) {
            return refuse(
                "a loop",
                "the append that grows the loop's array does not read the state and the round's "
                "value");
        }
        plan.roundValue = appendWith.front();
        // 4. The value a round answers: nothing of the state the loop carries, and nothing through
        // a branch or a repetition of its own. A round that read the state would make the rounds
        // depend on one another, and a branch or a repetition inside the round is not a shape this
        // rewrite writes.
        {
            std::vector<gc_node_ref_t> cone;
            coneOf(g, plan.roundValue, cone);
            for (const gc_node_ref_t x : cone) {
                if (x == plan.statePort || x == plan.append ||
                    (plan.pick != rt::kInvalidNodeRef && x == plan.pick)) {
                    return refuse(
                        "a loop whose round reads the state it carries",
                        "the value a round answers is computed from the state the loop carries: "
                        "the "
                        "rounds would depend on one another, and a repetition of them has no "
                        "state");
                }
                if (plan.keep && x == plan.elementPort) {
                    return refuse(
                        "a loop whose round reads the element its condition reads",
                        "the value a round answers is computed from the round's element, and the "
                        "element a kept round reads is the condition's: the round is written "
                        "without "
                        "the element");
                }
                if (view.kindOf(x) == camel::graph::NodeKind::Pick ||
                    view.kindOf(x) == camel::graph::NodeKind::Loop ||
                    view.kindOf(x) == camel::graph::NodeKind::Each) {
                    return refuse(
                        "a loop whose round holds a branch or a repetition of its own",
                        "the value a round answers is computed through a branch or a repetition "
                        "inside "
                        "the round: the lifted round is one lifted expression, and a branch or a "
                        "repetition in it is not written");
                }
                const uint32_t r = g.nodeRegion(x);
                if (r != 0 && r != plan.bodyRegion && (!plan.keep || r != plan.thenArm)) {
                    return refuse(
                        "a loop whose round holds a branch or a repetition of its own",
                        "the value a round answers is computed inside another region of the body: "
                        "only "
                        "the round's own region and the arm that appends its value are lifted");
                }
            }
        }
        // 5. A value the condition keeps is kept for the whole batch or for none of its rows: the
        // condition reads nothing the batch is spread over and nothing a round carries.
        if (plan.keep) {
            std::vector<gc_node_ref_t> cone;
            coneOf(g, plan.condition, cone);
            for (const gc_node_ref_t x : cone) {
                if (view.kindOf(x) == camel::graph::NodeKind::Pick ||
                    view.kindOf(x) == camel::graph::NodeKind::Loop ||
                    view.kindOf(x) == camel::graph::NodeKind::Each) {
                    return refuse(
                        "a loop whose condition holds a branch or a repetition of its own",
                        "the condition is computed through a branch or a repetition inside the "
                        "round: "
                        "an EACH's condition is one condition for the whole batch");
                }
                const uint32_t r = g.nodeRegion(x);
                if (r != 0 && r != plan.bodyRegion) {
                    return refuse(
                        "a loop whose condition varies with the row",
                        "the condition is computed from a region other than the round's own: an "
                        "EACH's condition is one condition for the whole batch");
                }
                if (view.kindOf(x) == camel::graph::NodeKind::Port && x != plan.elementPort) {
                    return refuse(
                        "a loop whose condition varies with the row",
                        "the condition reads a value the batch is spread over, a value a round "
                        "carries, "
                        "or a constant the batch lifts: an EACH's condition is one condition for "
                        "the "
                        "whole batch, not a row's");
                }
            }
        }
    } // !plan.general
    // 6. The facts of the rounds, read once: what a round reaches outside the program, whether two
    // rounds conflict, what a round writes, may fault and whether it is known to end. A round's
    // effects are its body region's (the condition of a kept value stands in that region).
    const rt::fact::RegionEffects effects = rt::fact::regionEffectsOf(facts, g, loop);
    const bool external                   = effects.body.external || effects.cond.external;
    const bool writes          = effects.body.writesVariables || effects.cond.writesVariables;
    const bool mayFault        = effects.body.mayFault || effects.cond.mayFault;
    const bool mayNotTerminate = effects.body.mayNotTerminate || effects.cond.mayNotTerminate;
    // A round that reaches outside the program is refused before the footprint is asked: such a
    // round does not commute with itself either (two rounds reach the same resource in the end),
    // and the effect is the reason it does not: an EACH's body and condition run once per round
    // with no order between rounds, so reaching outside is what has to be named.
    if (external) {
        return refuse(
            "a loop whose body or condition has an effect",
            "an EACH's body and condition run once per round with no order between rounds, so they "
            "have to be pure: this one reaches outside the program");
    }
    if (!rt::fact::nodeCommutesWithItself(facts, g, loop)) {
        return refuse(
            "a loop whose rounds do not commute",
            "two rounds of the loop access the same resource in conflicting ways: an EACH has no "
            "order between its rounds, so the rounds have to be independent and a round's "
            "footprint "
            "conflicts with itself");
    }
    if (writes && (mayFault || mayNotTerminate)) {
        return refuse(
            "a loop whose rounds write and may fault or may not end",
            "a round writes a variable and may fault or may not end: an EACH has no order between "
            "its rounds, so a round that fails or does not end could not be ordered against the "
            "writes of the others");
    }
    if (writes) {
        return refuse(
            "a loop whose body or condition has an effect",
            "an EACH's body and condition run once per round with no order between rounds, so they "
            "have to be pure: this one writes a variable");
    }
    // 7. The space: one space for the whole batch, read once (not batched). A range is a pair of
    // constant bounds; an array is one constant array. A space read from the batch, or one computed
    // for each row, is not one space a repetition walks.
    const auto loopNormal = g.normInputsOf(loop);
    if (loopNormal.size() < 2 || g.node(loopNormal.front()) == nullptr) {
        return refuse("a loop", "the loop does not read one space and one state");
    }
    plan.space     = loopNormal.front();
    plan.spaceType = g.node(plan.space)->dataType();
    plan.interval  = view.loopFormOf(loop).iterableForm == camel::core::LoopIterableForm::Interval;
    if (plan.spaceType == nullptr) {
        return refuse(
            "a loop",
            "the loop's space has no type: no repetition of its rounds is written");
    }
    if (plan.interval) {
        auto *pairType = dynamic_cast<camel::core::type::TupleType *>(plan.spaceType);
        if (pairType == nullptr || pairType->size() != 2 || pairType->typeAt(0) == nullptr ||
            pairType->typeAt(0)->code() != TypeCode::Int64 || pairType->typeAt(1) == nullptr ||
            pairType->typeAt(1)->code() != TypeCode::Int64) {
            return refuse(
                "a loop",
                "the loop's range is not a pair of integers: no repetition of its "
                "rounds is written");
        }
        if (const auto pair = g.intervalPairValuesOf(plan.space); pair.has_value()) {
            plan.fromValue = pair->first;
            plan.toValue   = pair->second;
        } else if (const auto bounds = g.intervalBoundsOf(plan.space); bounds.has_value()) {
            const std::optional<slot_t> from = view.constantOf(bounds->first);
            const std::optional<slot_t> to   = view.constantOf(bounds->second);
            if (!from.has_value() || !to.has_value()) {
                return refuse(
                    "a loop whose iteration space varies with the row",
                    "one of the loop's bounds is not a constant the lifted graph reads once: a "
                    "bound that a value of the batch or a round computes gives the rows a space of "
                    "their own, and the lifted EACH walks one space for the whole batch");
            }
            plan.fromValue = fromSlot<int64_t>(*from);
            plan.toValue   = fromSlot<int64_t>(*to);
        } else {
            return refuse(
                "a loop whose iteration space varies with the row",
                "the loop's range is not a pair of constants the lifted graph reads once: the "
                "lifted EACH walks one space for the whole batch");
        }
        // An interval written `a..b` is the pair of bounds the LOOP walks and a `to_range` call
        // the builder made as well. The call is read by nothing once the loop is read as the pair,
        // and the repetition this writes states its space as the range itself: the calls nothing
        // reads are given up here.
        std::vector<char> read(g.nodeCount(), 0);
        for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
            for (const gc_node_ref_t in : g.normInputsOf(r)) {
                if (in < read.size()) {
                    read[in] = 1;
                }
            }
            for (const gc_node_ref_t in : g.withInputsOf(r)) {
                if (in < read.size()) {
                    read[in] = 1;
                }
            }
        }
        for (gc_node_ref_t r = 0; r < g.nodeCount(); ++r) {
            // Only an operator node carries a body: a value node's record is not one to read an
            // operator's URI out of.
            if (view.kindOf(r) != camel::graph::NodeKind::Oper) {
                continue;
            }
            const auto *oper = g.nodeBodyAs<rt::GCOperBody>(r);
            if (oper != nullptr && read[r] == 0 && oper->uri() == camel::core::uri::ToRange) {
                plan.deadNodes.push_back(r);
            }
        }
    } else {
        if (plan.spaceType->code() != TypeCode::Array) {
            return refuse(
                "a loop whose iteration space is not one array or range",
                "the loop walks several sequences at once: the lifted EACH walks one space, and "
                "several sequences are not lifted");
        }
        if (!view.constantOf(plan.space).has_value()) {
            return refuse(
                "a loop whose iteration space varies with the row",
                "the array the loop walks is not a constant the lifted graph reads once: an array "
                "of the batch, or one computed for each row, is not the one space the lifted EACH "
                "walks");
        }
    }
    return true;
}

/// Writes `plan` in `draft`, the copy `cloned` of `source`: the EACH, its regions and the nodes
/// that stand for the loop's space, and the uses of what it replaces re-pointed at it. Every
/// question that could refuse is asked before the first change; `why` answers a node the copy
/// cannot write.
bool rewriteLoop(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &source, rt::GraphTransaction &transaction,
    const rt::DraftGraphCloneResult &cloned, const LoopPlan &plan, std::string &why) {
    auto &draft      = transaction.edit();
    const auto &view = source.view();
    const auto c     = [&](gc_node_ref_t x) -> gc_node_ref_t {
        return x < cloned.sourceToCloned.size() ? cloned.sourceToCloned[x] : rt::kInvalidNodeRef;
    };
    const auto inVec = [](const std::vector<gc_node_ref_t> &v, gc_node_ref_t x) {
        return std::find(v.begin(), v.end(), x) != v.end();
    };

    // 1. What the round and the condition read, and the nodes of the loop's regions: every node of
    // those regions has to be the round's, the condition's, or one of the nodes the loop loses.
    std::vector<gc_node_ref_t> roundCone;
    coneOf(source, plan.roundValue, roundCone);
    std::vector<gc_node_ref_t> condCone;
    if (plan.keep) {
        coneOf(source, plan.condition, condCone);
    }
    std::vector<gc_node_ref_t> regionNodes;
    for (gc_node_ref_t r = 0; r < source.nodeCount(); ++r) {
        if (source.node(r) == nullptr) {
            continue;
        }
        const uint32_t region = source.nodeRegion(r);
        if (region == plan.bodyRegion ||
            (plan.keep && (region == plan.thenArm || region == plan.elseArm))) {
            regionNodes.push_back(r);
        }
    }
    // The condition's nodes are copied as a closed region: constants, primitives, direct calls
    // and the round's element.
    std::vector<gc_node_ref_t> condOrder;
    if (plan.keep) {
        std::vector<char> seen(source.nodeCount(), 0);
        for (const gc_node_ref_t r : dependencyOrderOf(source)) {
            if (r >= seen.size() || !inVec(condCone, r)) {
                continue;
            }
            seen[r] = 1;
            condOrder.push_back(r);
        }
        for (const gc_node_ref_t r : condCone) {
            if (r >= seen.size() || seen[r] == 0) {
                why = "the condition is read in an order the rewrite does not know";
                return false;
            }
        }
        for (const gc_node_ref_t x : condOrder) {
            if (x == plan.elementPort) {
                continue;
            }
            const rt::GCNode *const node = source.node(x);
            switch (node->kind) {
            case rt::GCNodeKind::Data:
                if (!view.constantOf(x).has_value()) {
                    why = "the condition reads a value that is not the constant it is taken for";
                    return false;
                }
                break;
            case rt::GCNodeKind::Oper:
                if (source.nodeBodyAs<rt::GCOperBody>(x) == nullptr) {
                    why = "the condition reads an operator node with no operator";
                    return false;
                }
                break;
            case rt::GCNodeKind::Func:
                if (program == nullptr ||
                    program->calleeOf(program->enclosingTable(source), source, x) == nullptr) {
                    why = "the condition calls a function the rewrite cannot name";
                    return false;
                }
                break;
            default:
                why = "the condition reads a node kind the rewrite does not copy: a repetition's "
                      "condition is written from constants, primitives, calls and the round's "
                      "element";
                return false;
            }
        }
    }
    // Every node of the loop's regions that the round does not answer and the condition does not
    // read has no place in the repetition: a body that computes anything else is refused by name.
    for (const gc_node_ref_t x : regionNodes) {
        if (inVec(roundCone, x) || inVec(condCone, x)) {
            continue;
        }
        if (x == plan.elementPort || x == plan.statePort || x == plan.append ||
            x == plan.bodyResult || x == plan.pick ||
            (plan.pick != rt::kInvalidNodeRef && x == plan.pick)) {
            continue;
        }
        why = "the loop's body computes more than the value a round answers: the repetition of "
              "its rounds is written from that value alone";
        return false;
    }
    // A port of the loop's regions that the round or the condition reads and the repetition has
    // no reader for.
    for (const gc_node_ref_t x : roundCone) {
        const rt::GCNode *const node = source.node(x);
        if (node == nullptr || node->kind != rt::GCNodeKind::Port) {
            continue;
        }
        if (x == plan.elementPort || x == plan.roundPort || x == plan.elementPort) {
            continue;
        }
        if (source.nodeRegion(x) == 0) {
            continue; // a parameter of the function, or a captured value
        }
        why = "the round reads a port the repetition has no node for";
        return false;
    }

    // 2. The EACH and its regions, before any node of the body is moved: the round's element is a
    // port of each region, typed by the element itself -- the element and the round number carry
    // no batch.
    rt::GCEachBody eachBody{};
    eachBody.join        = plan.keep ? rt::EachJoin::Keep : rt::EachJoin::Collect;
    eachBody.spaceForm   = plan.interval ? 1 : 0;
    Type *const eachType = plan.valueType;
    draft.setInsertRegion(0);
    const gc_node_ref_t each = draft.addEachNode(eachBody, eachType);
    if (each == rt::kInvalidNodeRef) {
        why = "the repetition was not written";
        return false;
    }
    draft.setNodeOrigin(each, source.nodeOrigin(plan.loop));
    draft.setNodePermissions(each, source.nodePermissions(plan.loop));
    draft.setNodeAttrs(each, source.nodeAttrs(plan.loop));
    draft.setNodeRuntimeFlags(each, source.node(plan.loop)->flags);
    const uint32_t eachRegionBody = draft.addRegion(rt::GCRegionKind::EachBody, 0, each, 1);
    const uint32_t eachRegionCond =
        plan.keep ? draft.addRegion(rt::GCRegionKind::EachCond, 0, each, 0) : 0;

    const gc_node_ref_t bodyPort = [&]() {
        draft.setInsertRegion(eachRegionBody);
        return draft.addPortNode(plan.portType, draft.allocateRuntimeSlot(plan.portType));
    }();
    const gc_node_ref_t bodyPorts[] = {bodyPort};
    draft.setRegionPorts(eachRegionBody, bodyPorts);
    draft.setRegionParams(eachRegionBody, portParams(plan.portType));
    gc_node_ref_t condPort = rt::kInvalidNodeRef;
    if (plan.keep) {
        draft.setInsertRegion(eachRegionCond);
        condPort = draft.addPortNode(plan.portType, draft.allocateRuntimeSlot(plan.portType));
        const gc_node_ref_t condPorts[] = {condPort};
        draft.setRegionPorts(eachRegionCond, condPorts);
        draft.setRegionParams(eachRegionCond, portParams(plan.portType));
    }
    // The slot the rounds are counted in: a port the EACH owns beside its regions.
    draft.setInsertRegion(0);
    const gc_node_ref_t roundCounter =
        draft.addPortNode(Type::Int64(), draft.allocateRuntimeSlot(Type::Int64()));
    draft.setNodeOrigin(roundCounter, source.nodeOrigin(plan.loop));

    // 3. The space: the range itself for an interval (its two bounds after it), the constant
    // array for an array.
    std::vector<gc_node_ref_t> normInputs;
    if (plan.interval) {
        Type *rangeType = nullptr;
        const gc_node_ref_t oldRange =
            plan.deadNodes.empty() ? rt::kInvalidNodeRef : c(plan.deadNodes.front());
        const rt::GCNode *const oldRangeNode =
            oldRange != rt::kInvalidNodeRef ? source.node(plan.deadNodes.front()) : nullptr;
        const auto *oldRangeBody = plan.deadNodes.empty()
                                       ? nullptr
                                       : source.nodeBodyAs<rt::GCOperBody>(plan.deadNodes.front());
        if (context != nullptr) {
            const auto resolver = context->resolverOf(std::string(camel::core::uri::ToRange));
            if (resolver != nullptr) {
                const auto resolved =
                    resolver->resolve({}, {Type::Int64(), Type::Int64(), Type::Int64()});
                if (resolved.has_value()) {
                    rangeType = (*resolved)->exitType();
                }
            }
        }
        if (rangeType == nullptr && oldRangeNode != nullptr) {
            rangeType = oldRangeNode->dataType();
        }
        if (rangeType == nullptr || rangeType->code() != TypeCode::Struct) {
            why = "the interval the loop walks has no range type the rewrite can write";
            return false;
        }
        const gc_node_ref_t from =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(plan.fromValue), Type::Int64());
        const gc_node_ref_t to =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(plan.toValue), Type::Int64());
        const gc_node_ref_t step =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(int64_t{1}), Type::Int64());
        const gc_node_ref_t range = draft.addOperNode(
            rangeType,
            nullptr,
            oldRangeBody != nullptr ? oldRangeBody->uri() : camel::core::uri::ToRange,
            0,
            oldRangeBody != nullptr ? oldRangeBody->signature : camel::core::type::kNoTypeId);
        if (oldRangeNode != nullptr) {
            draft.setNodeOrigin(range, source.nodeOrigin(plan.deadNodes.front()));
            draft.setNodePermissions(range, source.nodePermissions(plan.deadNodes.front()));
            draft.setNodeAttrs(range, source.nodeAttrs(plan.deadNodes.front()));
        } else {
            draft.setNodeOrigin(range, source.nodeOrigin(plan.loop));
        }
        const gc_node_ref_t rangeInputs[] = {from, to, step};
        draft.setNormInputs(range, rangeInputs);
        const gc_node_ref_t fromTo[] = {from, to};
        normInputs                   = {range, from, to};
        (void)fromTo;
    } else {
        if (c(plan.space) == rt::kInvalidNodeRef) {
            why = "the array the loop walks has no node in the copy";
            return false;
        }
        normInputs = {c(plan.space)};
    }

    // 4. The condition's own region: constants, primitives and calls copied as written, the
    // round's element read through the region's port.
    std::vector<gc_node_ref_t> condCopy(source.nodeCount(), rt::kInvalidNodeRef);
    gc_node_ref_t condResult = rt::kInvalidNodeRef;
    if (plan.keep) {
        draft.setInsertRegion(eachRegionCond);
        const auto mapped = [&](gc_node_ref_t r) -> gc_node_ref_t {
            if (r == plan.elementPort) {
                return condPort;
            }
            return r < condCopy.size() ? condCopy[r] : rt::kInvalidNodeRef;
        };
        for (const gc_node_ref_t x : condOrder) {
            const rt::GCNode *const node = source.node(x);
            const gc_node_ref_t made     = [&]() -> gc_node_ref_t {
                if (x == plan.elementPort) {
                    return condPort;
                }
                if (node->kind == rt::GCNodeKind::Data) {
                    return draft.materializeBorrowedStaticValue(
                        *view.constantOf(x),
                        const_cast<Type *>(node->dataType()));
                }
                if (node->kind == rt::GCNodeKind::Oper) {
                    const auto *body = source.nodeBodyAs<rt::GCOperBody>(x);
                    return draft.addOperNode(
                        const_cast<Type *>(node->dataType()),
                        nullptr,
                        body->uri(),
                        0,
                        body->signature);
                }
                // A call of a function of the program: the same callee, on the values the
                // condition reads.
                const rt::GCGraph *const named =
                    program != nullptr
                        ? program->calleeOf(program->enclosingTable(source), source, x)
                        : nullptr;
                return draft.addFuncNode(
                    named != nullptr ? named->id() : rt::GraphId::Invalid,
                    const_cast<Type *>(node->dataType()));
            }();
            if (made == rt::kInvalidNodeRef) {
                why = "a node of the condition was not copied";
                return false;
            }
            if (x != plan.elementPort) {
                std::vector<gc_node_ref_t> norm;
                std::vector<gc_node_ref_t> with;
                bool every = true;
                for (const gc_node_ref_t in : source.normInputsOf(x)) {
                    const gc_node_ref_t image = mapped(in);
                    every                     = every && image != rt::kInvalidNodeRef;
                    norm.push_back(image);
                }
                for (const gc_node_ref_t in : source.withInputsOf(x)) {
                    const gc_node_ref_t image = mapped(in);
                    every                     = every && image != rt::kInvalidNodeRef;
                    with.push_back(image);
                }
                if (!every) {
                    why = "a node of the condition reads a value the condition's copy has no node "
                          "for";
                    return false;
                }
                if (!norm.empty()) {
                    draft.setNormInputs(made, norm);
                }
                if (!with.empty()) {
                    draft.setWithInputs(made, with);
                }
                draft.setNodeOrigin(made, source.nodeOrigin(x));
                draft.setNodePermissions(made, source.nodePermissions(x));
                draft.setNodeAttrs(made, source.nodeAttrs(x));
                draft.setNodeRuntimeFlags(made, node->flags);
            }
            condCopy[x] = made;
        }
        condResult = mapped(plan.condition);
        if (condResult == rt::kInvalidNodeRef) {
            why = "the condition was not copied";
            return false;
        }
    }

    // 5. The round's value: its nodes are the EACH's body, the element and the round number read
    // through the EACH's own ports.
    for (const gc_node_ref_t x : roundCone) {
        const gc_node_ref_t node = c(x);
        if (node == rt::kInvalidNodeRef) {
            why = "a node of the round has no copy";
            return false;
        }
        const uint32_t region = source.nodeRegion(x);
        if (region != 0) {
            draft.setNodeRegion(node, eachRegionBody);
        }
        if (plan.elementPort != rt::kInvalidNodeRef) {
            draft.replaceInput(rt::DraftEdgeKind::Data, node, c(plan.elementPort), bodyPort);
            draft.replaceInput(
                rt::DraftEdgeKind::Data,
                node,
                c(plan.elementPort),
                bodyPort,
                rt::PortRole::Context);
        }
        if (plan.roundPort != rt::kInvalidNodeRef && x != plan.roundPort) {
            draft.replaceInput(rt::DraftEdgeKind::Data, node, c(plan.roundPort), roundCounter);
            draft.replaceInput(
                rt::DraftEdgeKind::Data,
                node,
                c(plan.roundPort),
                roundCounter,
                rt::PortRole::Context);
        }
    }
    draft.setRegionResult(eachRegionBody, c(plan.roundValue));
    if (plan.keep) {
        draft.setRegionResult(eachRegionCond, condResult);
    }
    std::vector<gc_node_ref_t> withInputs;
    withInputs.push_back(c(plan.roundValue));
    if (plan.keep) {
        withInputs.push_back(condResult);
    }
    withInputs.push_back(roundCounter);
    draft.setNormInputs(each, normInputs);
    draft.setWithInputs(each, withInputs);

    // 6. What the program reads out of the loop is what the repetition answers.
    const gc_node_ref_t oldLoop = c(plan.loop);
    const gc_node_ref_t oldPick =
        plan.pick != rt::kInvalidNodeRef ? c(plan.pick) : rt::kInvalidNodeRef;
    const gc_node_ref_t oldAccess =
        plan.valueAccess != rt::kInvalidNodeRef ? c(plan.valueAccess) : rt::kInvalidNodeRef;
    draft.takeStatementPlace(oldLoop, each);
    if (oldAccess != rt::kInvalidNodeRef) {
        draft.takeStatementPlace(oldAccess, each);
    }
    draft.replaceAllValueUses(oldLoop, each);
    if (oldAccess != rt::kInvalidNodeRef) {
        draft.replaceAllValueUses(oldAccess, each);
    }
    draft.replaceCompletionRefs(oldLoop, each);
    if (oldAccess != rt::kInvalidNodeRef) {
        draft.replaceCompletionRefs(oldAccess, each);
    }

    // 7. The nodes the repetition has none for: the loop, the pick, the append, the tuple it
    // handed the state on in, the state and element ports, the read of the collected array, the
    // condition the copy replaces, and whatever the loop read of its own space.
    std::vector<gc_node_ref_t> drop;
    const auto addDrop = [&](gc_node_ref_t x) {
        if (x != rt::kInvalidNodeRef) {
            drop.push_back(x);
        }
    };
    addDrop(oldLoop);
    addDrop(oldPick);
    addDrop(c(plan.append));
    addDrop(c(plan.bodyResult));
    addDrop(oldAccess);
    addDrop(c(plan.statePort));
    addDrop(c(plan.elementPort));
    addDrop(c(plan.roundPort));
    for (const gc_node_ref_t x : plan.deadNodes) {
        addDrop(c(x));
    }
    for (const gc_node_ref_t x : regionNodes) {
        if (!inVec(roundCone, x) && !inVec(condCone, x)) {
            addDrop(c(x));
        }
    }
    // The condition's nodes the copy replaces are dropped unless the round also reads them; and
    // the nodes the loop read for its space become dead with it.
    std::vector<gc_node_ref_t> dead;
    dead.insert(dead.end(), drop.begin(), drop.end());
    for (const gc_node_ref_t x : condCone) {
        if (x != plan.elementPort && source.nodeRegion(x) != 0 && !inVec(roundCone, x)) {
            dead.push_back(c(x));
        }
    }
    for (const gc_node_ref_t x : source.normInputsOf(plan.loop)) {
        dead.push_back(c(x));
    }
    for (const gc_node_ref_t x : condCone) {
        if (x != plan.elementPort && x != plan.condition && source.nodeRegion(x) == 0) {
            dead.push_back(c(x));
        }
    }
    // The loop and the pick first: their regions end with them and what stands in them is in the
    // region around them, where the erasure below reaches it.
    draft.eraseNode(oldLoop);
    if (oldPick != rt::kInvalidNodeRef) {
        draft.eraseNode(oldPick);
    }
    // Whatever of the set nothing reads any more goes; a node still read, or named, stays.
    for (int pass = 0; pass < 8; ++pass) {
        bool any = false;
        for (const gc_node_ref_t x : dead) {
            if (x == rt::kInvalidNodeRef || !draft.alive(x)) {
                continue;
            }
            const gc_node_ref_t one[] = {x};
            if (draft.eraseUnreadNodes(one)) {
                any = true;
            }
        }
        if (!any) {
            break;
        }
    }
    draft.setInsertRegion(0);
    return true;
}

/// Writes `plan` for a loop whose value is a tuple of places in `draft`, the copy `cloned` of
/// `source`: one EACH per array channel a live value reads, the places rebuilt from the
/// repetitions, and the reads of the loop re-pointed at them. Values nothing the function answers
/// or may do reads are dropped first, so that a reader no value reads does not make a place read.
/// `why` answers a node the copy cannot write.
bool rewriteLoopPlaces(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &source, rt::GraphTransaction &transaction,
    const rt::DraftGraphCloneResult &cloned, const LoopPlan &plan, std::string &why) {
    auto &draft      = transaction.edit();
    const auto &view = source.view();
    const auto c     = [&](gc_node_ref_t x) -> gc_node_ref_t {
        return x < cloned.sourceToCloned.size() ? cloned.sourceToCloned[x] : rt::kInvalidNodeRef;
    };
    const auto inVec = [](const std::vector<gc_node_ref_t> &v, gc_node_ref_t x) {
        return std::find(v.begin(), v.end(), x) != v.end();
    };
    const gc_node_ref_t oldLoop  = c(plan.loop);
    const std::vector<char> live = liveValuesOf(source);

    // 1. The questions first. Every node of the body has to be the answer's cone or a port; a live
    // value that reads the loop itself (not a place of it) reads the tuple of places as one value,
    // which no repetition answers; and a place a live value reads has the channels that make it.
    std::vector<gc_node_ref_t> answerCone;
    coneOf(source, plan.bodyResult, answerCone);
    std::vector<gc_node_ref_t> bodyNodes;
    for (gc_node_ref_t r = 0; r < source.nodeCount(); ++r) {
        if (source.node(r) != nullptr && source.nodeRegion(r) == plan.bodyRegion) {
            bodyNodes.push_back(r);
        }
    }
    for (const gc_node_ref_t x : bodyNodes) {
        if (!inVec(answerCone, x) && x != plan.elementPort && x != plan.roundPort &&
            !inVec(plan.statePorts, x)) {
            why = "the loop's body computes more than the value a round answers: the repetition of "
                  "its rounds is written from that value alone";
            return false;
        }
    }
    for (gc_node_ref_t r = 0; r < source.nodeCount(); ++r) {
        if (source.node(r) == nullptr || live[r] == 0 || r == plan.loop) {
            continue;
        }
        const auto read = memberReadOf(view, r);
        if (read.has_value() && read->kind == rt::MemberKind::TupleIndex &&
            read->value == plan.loop) {
            continue;
        }
        bool readsLoop = false;
        for (const gc_node_ref_t in : source.normInputsOf(r)) {
            readsLoop = readsLoop || in == plan.loop;
        }
        for (const gc_node_ref_t in : source.withInputsOf(r)) {
            readsLoop = readsLoop || in == plan.loop;
        }
        if (readsLoop) {
            why = "the loop's value is read as a whole: a repetition of its rounds answers one "
                  "array per place, and a value that reads the tuple reads none of them";
            return false;
        }
    }
    if (source.exitNodeRef() == plan.loop) {
        why =
            "the function answers the loop's value as a whole: a repetition of its rounds answers "
            "one array per place, and a value that reads the tuple reads none of them";
        return false;
    }
    for (uint32_t r = 0; r < source.regionCount(); ++r) {
        const rt::GCRegion *part = source.region(r);
        if (part != nullptr && part->result == plan.loop) {
            why =
                "a region answers the loop's value as a whole: a repetition of its rounds answers "
                "one array per place, and a value that reads the tuple reads none of them";
            return false;
        }
    }
    std::vector<char> channelNeeded(plan.channels.size(), 0);
    for (const LoopPlace &place : plan.places) {
        if (place.readers.empty()) {
            continue;
        }
        if (place.channels.empty()) {
            why = "a place the program reads has no channel a repetition can collect";
            return false;
        }
        for (const size_t ch : place.channels) {
            channelNeeded[ch] = 1;
        }
    }

    // 2. The dead values go: a reader only a dead value reads is dropped before the loop is
    // written, so a place that only that reader read is left with no reader.
    {
        std::vector<gc_node_ref_t> deadValues;
        for (gc_node_ref_t r = 0; r < source.nodeCount(); ++r) {
            if (source.node(r) != nullptr && live[r] == 0) {
                deadValues.push_back(c(r));
            }
        }
        for (int pass = 0; pass < 8; ++pass) {
            bool any = false;
            for (const gc_node_ref_t x : deadValues) {
                if (x == rt::kInvalidNodeRef || !draft.alive(x)) {
                    continue;
                }
                const gc_node_ref_t one[] = {x};
                if (draft.eraseUnreadNodes(one)) {
                    any = true;
                }
            }
            if (!any) {
                break;
            }
        }
    }

    // 3. The space: the range itself for an interval (its two bounds after it), the constant array
    // for an array.
    draft.setInsertRegion(0);
    std::vector<gc_node_ref_t> spaceInputs;
    if (plan.interval) {
        Type *rangeType = nullptr;
        const rt::GCNode *const oldRangeNode =
            plan.deadNodes.empty() ? nullptr : source.node(plan.deadNodes.front());
        const auto *oldRangeBody = plan.deadNodes.empty()
                                       ? nullptr
                                       : source.nodeBodyAs<rt::GCOperBody>(plan.deadNodes.front());
        if (context != nullptr) {
            const auto resolver = context->resolverOf(std::string(camel::core::uri::ToRange));
            if (resolver != nullptr) {
                const auto resolved =
                    resolver->resolve({}, {Type::Int64(), Type::Int64(), Type::Int64()});
                if (resolved.has_value()) {
                    rangeType = (*resolved)->exitType();
                }
            }
        }
        if (rangeType == nullptr && oldRangeNode != nullptr) {
            rangeType = oldRangeNode->dataType();
        }
        if (rangeType == nullptr || rangeType->code() != TypeCode::Struct) {
            why = "the interval the loop walks has no range type the rewrite can write";
            return false;
        }
        const gc_node_ref_t from =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(plan.fromValue), Type::Int64());
        const gc_node_ref_t to =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(plan.toValue), Type::Int64());
        const gc_node_ref_t step =
            draft.materializeBorrowedStaticValue(toSlot<int64_t>(int64_t{1}), Type::Int64());
        const gc_node_ref_t range = draft.addOperNode(
            rangeType,
            nullptr,
            oldRangeBody != nullptr ? oldRangeBody->uri() : camel::core::uri::ToRange,
            0,
            oldRangeBody != nullptr ? oldRangeBody->signature : camel::core::type::kNoTypeId);
        if (oldRangeNode != nullptr) {
            draft.setNodeOrigin(range, source.nodeOrigin(plan.deadNodes.front()));
            draft.setNodePermissions(range, source.nodePermissions(plan.deadNodes.front()));
            draft.setNodeAttrs(range, source.nodeAttrs(plan.deadNodes.front()));
        } else {
            draft.setNodeOrigin(range, source.nodeOrigin(plan.loop));
        }
        const gc_node_ref_t rangeInputs[] = {from, to, step};
        draft.setNormInputs(range, rangeInputs);
        spaceInputs = {range, from, to};
    } else {
        if (c(plan.space) == rt::kInvalidNodeRef) {
            why = "the array the loop walks has no node in the copy";
            return false;
        }
        spaceInputs = {c(plan.space)};
    }

    // 4. One EACH per channel a place the program reads is made of. The round's value is copied
    // into the repetition's body: the nodes the round computed inside its own body are written
    // again, the element and the round number read through the repetition's ports, and the values
    // the round read from outside the loop are read where they stand.
    std::vector<gc_node_ref_t> eachOf(plan.channels.size(), rt::kInvalidNodeRef);
    gc_node_ref_t firstEach = rt::kInvalidNodeRef;
    for (size_t ch = 0; ch < plan.channels.size(); ++ch) {
        if (channelNeeded[ch] == 0) {
            continue;
        }
        const LoopChannel &channel = plan.channels[ch];
        rt::GCEachBody eachBody{};
        eachBody.join      = rt::EachJoin::Collect;
        eachBody.spaceForm = plan.interval ? 1 : 0;
        // The round's value is written in the repetition's body: the element and the round number
        // read through the repetition's ports, the nodes the round computed written again, and the
        // values the round read from outside the loop read where they stand.
        const auto bodyOf = [&](const rt::EachRound &round) -> gc_node_ref_t {
            const gc_node_ref_t bodyPort     = round.elements.front();
            const gc_node_ref_t roundCounter = round.count;
            std::vector<gc_node_ref_t> cone;
            coneOf(source, channel.roundValue, cone);
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> image;
            const auto mapped = [&](gc_node_ref_t r) -> gc_node_ref_t {
                if (r == plan.elementPort) {
                    return bodyPort;
                }
                if (r == plan.roundPort) {
                    return roundCounter;
                }
                const auto it = image.find(r);
                return it != image.end() ? it->second : rt::kInvalidNodeRef;
            };
            for (const gc_node_ref_t x : dependencyOrderOf(source)) {
                if (!inVec(cone, x) || x == plan.elementPort || x == plan.roundPort) {
                    continue;
                }
                if (source.nodeRegion(x) == 0) {
                    image[x] = c(x);
                    continue;
                }
                const rt::GCNode *const node = source.node(x);
                gc_node_ref_t made           = rt::kInvalidNodeRef;
                draft.setInsertRegion(round.at.region);
                switch (node->kind) {
                case rt::GCNodeKind::Data:
                    if (!view.constantOf(x).has_value()) {
                        why = "the round reads a value that is not the constant it is taken for";
                        return rt::kInvalidNodeRef;
                    }
                    made = draft.materializeBorrowedStaticValue(
                        *view.constantOf(x),
                        const_cast<Type *>(node->dataType()));
                    break;
                case rt::GCNodeKind::Oper: {
                    const auto *const body = source.nodeBodyAs<rt::GCOperBody>(x);
                    if (body == nullptr) {
                        why = "the round reads an operator node with no operator";
                        return rt::kInvalidNodeRef;
                    }
                    made = transaction.oper(
                        rt::At{.region = round.at.region, .origin = 0},
                        rt::GraphTransaction::OperInstance{
                            .op        = nullptr,
                            .uri       = body->uri(),
                            .oper      = camel::core::kNoOper,
                            .signature = body->signature},
                        {},
                        {},
                        const_cast<Type *>(node->dataType()));
                    break;
                }
                case rt::GCNodeKind::Func: {
                    const rt::GCGraph *const named =
                        program != nullptr
                            ? program->calleeOf(program->enclosingTable(source), source, x)
                            : nullptr;
                    if (named == nullptr) {
                        why = "the round calls a function the rewrite cannot name";
                        return rt::kInvalidNodeRef;
                    }
                    made = draft.addFuncNode(named->id(), const_cast<Type *>(node->dataType()));
                    break;
                }
                default:
                    why = "the round reads a node kind the rewrite does not copy: a repetition's "
                          "round is written from constants, primitives and calls";
                    return rt::kInvalidNodeRef;
                }
                if (made == rt::kInvalidNodeRef) {
                    why = "a node of the round was not copied";
                    return rt::kInvalidNodeRef;
                }
                image[x] = made;
            }
            for (const gc_node_ref_t x : dependencyOrderOf(source)) {
                if (!inVec(cone, x) || x == plan.elementPort || x == plan.roundPort ||
                    source.nodeRegion(x) == 0) {
                    continue;
                }
                const auto it = image.find(x);
                if (it == image.end() || it->second == rt::kInvalidNodeRef) {
                    continue;
                }
                const rt::GCNode *const node = source.node(x);
                const gc_node_ref_t made     = it->second;
                std::vector<gc_node_ref_t> norm;
                std::vector<gc_node_ref_t> with;
                bool every = true;
                for (const gc_node_ref_t in : source.normInputsOf(x)) {
                    const gc_node_ref_t m = mapped(in);
                    every                 = every && m != rt::kInvalidNodeRef;
                    norm.push_back(m);
                }
                for (const gc_node_ref_t in : source.withInputsOf(x)) {
                    const gc_node_ref_t m = mapped(in);
                    every                 = every && m != rt::kInvalidNodeRef;
                    with.push_back(m);
                }
                if (!every) {
                    why = "a node of the round reads a value the round's copy has no node for";
                    return rt::kInvalidNodeRef;
                }
                if (!norm.empty()) {
                    draft.setNormInputs(made, norm);
                }
                if (!with.empty()) {
                    draft.setWithInputs(made, with);
                }
                draft.setNodeOrigin(made, source.nodeOrigin(x));
                draft.setNodePermissions(made, source.nodePermissions(x));
                draft.setNodeAttrs(made, source.nodeAttrs(x));
                draft.setNodeRuntimeFlags(made, node->flags);
            }
            const gc_node_ref_t roundResult = mapped(channel.roundValue);
            if (roundResult == rt::kInvalidNodeRef) {
                why = "the round's value is read in an order the rewrite does not know";
            }
            return roundResult;
        };
        const gc_node_ref_t each = transaction.each(
            rt::At{.region = 0, .origin = source.nodeOrigin(plan.loop)},
            eachBody,
            spaceInputs,
            std::span<Type *const>(&plan.portType, 1),
            bodyOf,
            channel.arrayType);
        if (each == rt::kInvalidNodeRef) {
            if (why.empty()) {
                why = "the repetition was not written";
            }
            return false;
        }
        draft.setNodePermissions(each, source.nodePermissions(plan.loop));
        draft.setNodeAttrs(each, source.nodeAttrs(plan.loop));
        draft.setNodeRuntimeFlags(each, source.node(plan.loop)->flags);
        eachOf[ch] = each;
        if (firstEach == rt::kInvalidNodeRef) {
            firstEach = each;
        }
    }
    if (firstEach != rt::kInvalidNodeRef) {
        draft.takeStatementPlace(oldLoop, firstEach);
    }

    // 5. The place values: an array place is its channel's repetition; a tuple of arrays is the
    // tuple of its leaves' repetitions, written as a construction.
    std::vector<gc_node_ref_t> placeValue(plan.places.size(), rt::kInvalidNodeRef);
    for (size_t p = 0; p < plan.places.size(); ++p) {
        const LoopPlace &place = plan.places[p];
        if (place.readers.empty()) {
            continue;
        }
        if (!place.state) {
            placeValue[p] = eachOf[place.channels[0]];
            continue;
        }
        size_t next                                = 0;
        std::function<gc_node_ref_t(Type *)> build = [&](Type *type) -> gc_node_ref_t {
            if (type == nullptr) {
                return rt::kInvalidNodeRef;
            }
            if (type->code() == TypeCode::Array) {
                return next < place.channels.size() ? eachOf[place.channels[next++]]
                                                    : rt::kInvalidNodeRef;
            }
            auto *const tuple = dynamic_cast<TupleType *>(type);
            if (tuple == nullptr) {
                return rt::kInvalidNodeRef;
            }
            std::vector<gc_node_ref_t> members;
            for (size_t i = 0; i < tuple->size(); ++i) {
                const gc_node_ref_t m = build(tuple->typeAt(i));
                if (m == rt::kInvalidNodeRef) {
                    return m;
                }
                members.push_back(m);
            }
            draft.setInsertRegion(0);
            const slot_t templateSlot = toSlot<camel::core::rtdata::Object *>(
                ::Tuple::create(tuple->size(), mm::autoSpace()));
            const gc_node_ref_t tmpl = draft.materializeStaticValue(templateSlot, type);
            const gc_node_ref_t fill = draft.addConstruction(type, tmpl, members);
            if (fill != rt::kInvalidNodeRef) {
                draft.setNodeOrigin(fill, source.nodeOrigin(plan.loop));
                draft.setNodePermissions(fill, source.nodePermissions(plan.loop));
                draft.setNodeAttrs(fill, source.nodeAttrs(plan.loop));
                draft.setNodeRuntimeFlags(fill, source.node(plan.loop)->flags);
            }
            return fill;
        };
        placeValue[p] = build(place.type);
        if (placeValue[p] == rt::kInvalidNodeRef) {
            why = "the place's value was not written as a repetition";
            return false;
        }
    }

    // 6. What the program reads of a place is what the place's value answers.
    std::vector<gc_node_ref_t> replacedReaders;
    for (size_t p = 0; p < plan.places.size(); ++p) {
        if (placeValue[p] == rt::kInvalidNodeRef) {
            continue;
        }
        for (const gc_node_ref_t r : plan.places[p].readers) {
            const gc_node_ref_t oldReader = c(r);
            if (oldReader == rt::kInvalidNodeRef || !draft.alive(oldReader)) {
                continue;
            }
            draft.takeStatementPlace(oldReader, placeValue[p]);
            draft.replaceAllValueUses(oldReader, placeValue[p]);
            draft.replaceCompletionRefs(oldReader, placeValue[p]);
            replacedReaders.push_back(oldReader);
        }
    }

    // 7. The nodes the repetitions have none for: the loop, the body's answer and everything in
    // the body, the reads of the loop, the values only dead values read, and whatever the loop
    // read for its space and its state.
    std::vector<gc_node_ref_t> dead;
    const auto addDead = [&](gc_node_ref_t x) {
        if (x != rt::kInvalidNodeRef) {
            dead.push_back(x);
        }
    };
    addDead(oldLoop);
    for (const gc_node_ref_t x : bodyNodes) {
        addDead(c(x));
    }
    addDead(c(plan.bodyResult));
    addDead(c(plan.roundPort));
    addDead(c(plan.elementPort));
    for (const gc_node_ref_t p : plan.statePorts) {
        addDead(c(p));
    }
    for (const gc_node_ref_t r : replacedReaders) {
        addDead(r);
    }
    for (const gc_node_ref_t x : plan.deadNodes) {
        addDead(c(x));
    }
    for (const gc_node_ref_t x : source.normInputsOf(plan.loop)) {
        addDead(c(x));
    }
    for (const gc_node_ref_t x : source.withInputsOf(plan.loop)) {
        addDead(c(x));
    }
    for (gc_node_ref_t r = 0; r < source.nodeCount(); ++r) {
        if (source.node(r) != nullptr && live[r] == 0) {
            addDead(c(r));
        }
    }
    draft.eraseNode(oldLoop);
    for (int pass = 0; pass < 8; ++pass) {
        bool any = false;
        for (const gc_node_ref_t x : dead) {
            if (x == rt::kInvalidNodeRef || !draft.alive(x)) {
                continue;
            }
            const gc_node_ref_t one[] = {x};
            if (draft.eraseUnreadNodes(one)) {
                any = true;
            }
        }
        if (!any) {
            break;
        }
    }
    draft.setInsertRegion(0);
    return true;
}

} // namespace

LoopToEach loopToEachOf(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &function) {
    LoopToEach made;
    if (program == nullptr || function.funcType() == nullptr) {
        return made;
    }
    // The loops, judged once each in the order the graph depends on them.
    std::vector<LoopPlan> plans;
    for (const gc_node_ref_t ref : dependencyOrderOf(function)) {
        const rt::GCNode *const node = function.node(ref);
        if (node == nullptr || node->kind != rt::GCNodeKind::Loop) {
            continue;
        }
        LoopPlan plan;
        std::string construct;
        std::string why;
        if (!judgeLoop(function, program, ref, context->factsStore(), plan, construct, why)) {
            made.refusedLoop = ref;
            made.construct   = std::move(construct);
            made.why         = std::move(why);
            break;
        }
        plans.push_back(std::move(plan));
    }
    // The copy, always: the loops the judgment took are written as repetitions and the rest stay
    // LOOPs, which the caller refuses by name.
    rt::GraphDraftGroup group(context, program);
    const std::string mangled = "loop_to_each_of_" + std::string(function.name());
    const rt::GraphId member =
        group.reserve(mangled, std::string(function.name()), function.nameComesFromSource());
    rt::GraphTransaction &transaction      = group.transaction(member);
    const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &function);
    auto &draft                            = transaction.edit();
    draft.setFuncType(const_cast<FunctionType *>(function.funcType()));
    draft.setDeclarationFacts(function.declarationFacts());
    for (const LoopPlan &plan : plans) {
        std::string why;
        const bool written =
            plan.general
                ? rewriteLoopPlaces(context, program, function, transaction, cloned, plan, why)
                : rewriteLoop(context, program, function, transaction, cloned, plan, why);
        if (!written) {
            // A loop the copy cannot write keeps its LOOP and is refused by name.
            made.refusedLoop = plan.loop;
            made.construct   = "a loop whose rounds cannot be written as a repetition";
            made.why         = why;
            break;
        }
    }
    group.encode();
    made.graph   = const_cast<rt::GCGraph *>(group.encoded(member));
    made.program = rt::ProgramHold(*context, group.program());
    return made;
}

} // namespace camel::transforms
