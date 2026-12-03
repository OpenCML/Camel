// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Screens of the generic optimization passes (see rewrite.h): conditions read from a frozen graph
 * that every rewrite of the pass needs, so that a graph without them is not opened as a draft.
 * Each one must stay at least as permissive as the pass it screens for: when a pass learns a new
 * rewrite, its screen has to admit the graphs that rewrite applies to. A screen is therefore a
 * superset of the facts its pass reads, never an approximation of them -- a necessary condition
 * that is merely nearby is a screen that skips a graph the pass would rewrite, which
 * `check_screens` reports as an internal error. Where two passes read the same fact, one screen
 * asks the other's question rather than keeping a second copy of it (`mayFold` asks `mayMerge`).
 */

#include "rewrite.h"

#include "camel/core/operator_table.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/tags.h"
#include "camel/core/type/intern.h"
#include "camel/execute/shaped_operators.h"
#include "camel/runtime/graph.h"
#include "graph/graph_view.h"

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace camel::passes::generic {

using camel::runtime::GCGraph;
using camel::runtime::GCNodeKind;
using camel::runtime::GCOperBody;

namespace {

using camel::core::OperatorTable;
using camel::runtime::GCNode;
namespace type = camel::core::type;

/// What a frozen graph says of the value of node `ref` when a pass would take it for a constant:
/// the bits and type of a static DATA seen through GATEs (as the passes' staticValueOf does), or
/// `maybe` for what they read through a merge, which is not worked out here.
struct ConstantValue {
    bool known             = false;
    bool maybe             = false;
    slot_t slot            = 0;
    const type::Type *type = nullptr;
};

ConstantValue constantValue(const GCGraph &graph, gc_node_ref_t ref) {
    for (size_t budget = 128; budget; --budget) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr) {
            return {};
        }
        if (node->kind == GCNodeKind::Gate && graph.normInputsOf(ref).size() == 1) {
            ref = graph.normInputsOf(ref).front();
            continue;
        }
        if (graph.view().isBranchValue(ref)) {
            return {.maybe = true};
        }
        if (node->kind != GCNodeKind::Data || node->dataIndex >= 0) {
            return {};
        }
        const auto index = static_cast<size_t>(-node->dataIndex);
        if (index >= graph.staticSlots().size()) {
            return {};
        }
        const auto *layout = graph.staticDataType();
        const type::Type *ty =
            layout && index < layout->size() ? layout->typeAt(index) : node->dataType();
        return {.known = true, .slot = graph.staticSlots()[index], .type = ty};
    }
    return {};
}

bool isConstantLike(const GCGraph &graph, gc_node_ref_t ref) {
    const ConstantValue value = constantValue(graph, ref);
    return value.known || value.maybe;
}

/// Whether a call of the operator is a value the pass may fold or drop. An operator that must run
/// where the program writes it is not one, whatever its effect.
bool isPureOperNode(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    return node && node->kind == GCNodeKind::Oper && node->hasPayload() &&
           OperatorTable::instance().mayBeRecomputed(graph.nodeBodyAs<GCOperBody>(ref)->oper);
}

/// The shape a node is asked by: for a call, the construction or member read its operator states.
camel::execute::OperShape shapeAsked(const GCGraph &graph, gc_node_ref_t ref) {
    const GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return camel::execute::OperShape::None;
    }
    if (node->kind == GCNodeKind::Oper) {
        const auto byOperator = camel::execute::shapeOfOperation(graph, ref);
        if (byOperator == camel::execute::OperShape::Construction ||
            byOperator == camel::execute::OperShape::Access) {
            return byOperator;
        }
    }
    return camel::execute::OperShape::None;
}

} // namespace

bool mayFold(const GCGraph &graph) {
    if (!graph.hasNodePayload()) {
        return true;
    }
    // A fold also merges: two nodes with the same pure operator over the same inputs are one value
    // after it (`MergeSeen` in `foldDraft`), so a graph holding such a pair is a graph the fold
    // rewrites with no constant in it at all. That is the fact `mayMerge` reads, and the two
    // screens are not allowed to be written apart -- this one asks the same question rather than
    // keeping a second copy of it (a fold that merges two equal expressions over parameters failed
    // the `check_screens` gate until it did).
    if (mayMerge(graph)) {
        return true;
    }
    const auto &table = OperatorTable::instance();
    // The fold stage merges an equal earlier expression into this one before folding it
    // (`mergeIntoEarlier`, generic.cpp): the merge keeps the gate's place and the wait it carried,
    // and the merge stage does not repeat it for a computation that carries a wait. A graph
    // holding two expressions of one key is therefore one this pass writes even when nothing
    // folds, and the screen has to admit it (the contract this file opens with). The key is the
    // merge's own (`mergeKeyOf`, rewrite.h), so the pass and this screen cannot drift apart. The
    // region is left out of the key here: two expressions under different arms are admitted too,
    // which only costs this pass a draft it then leaves alone.
    std::map<MergeKey, gc_node_ref_t> expressions;
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const auto norm         = graph.normInputsOf(ref);
        const auto with         = graph.withInputsOf(ref);
        if (const GCNode *face = graph.node(ref);
            face != nullptr && face->kind == GCNodeKind::Oper) {
            if (!expressions
                     .emplace(
                         mergeKeyOf(graph, ref, {}, camel::core::tag::permissionsOf(graph, ref)),
                         ref)
                     .second) {
                return true; // two expressions of one key: the fold stage merges them
            }
        }
        // A conversion, a copy, a construction and a member read are asked by their shape, not by
        // the node kind that still spells them: the shape is the question the operator record
        // answers, and asking it here is what lets the four kinds go.
        const camel::execute::OperShape shape = shapeAsked(graph, ref);
        if (shape != camel::execute::OperShape::None) {
            switch (shape) {
            case camel::execute::OperShape::Access:
                if (norm.size() == 1 &&
                    (shapeAsked(graph, norm[0]) == camel::execute::OperShape::Construction ||
                     isConstantLike(graph, norm[0]))) {
                    return true; // a projection of a tuple built here, or of a constant
                }
                break;
            case camel::execute::OperShape::Construction:
                if (!norm.empty() &&
                    std::ranges::all_of(
                        norm,
                        [&](gc_node_ref_t in) { return isConstantLike(graph, in); }) &&
                    std::ranges::all_of(with, [&](gc_node_ref_t in) {
                        return isConstantLike(graph, in);
                    })) {
                    return true; // built from constants
                }
                break;
            case camel::execute::OperShape::Conversion:
                if (norm.size() == 1 && with.empty() && isConstantLike(graph, norm[0])) {
                    return true; // a conversion of a constant
                }
                break;
            // No node kind stands for an entering or a refinement: both are OPER nodes, and this
            // switch reads kinds. The labels are here so the enum is named in full.
            case camel::execute::OperShape::Entering:
            case camel::execute::OperShape::Refining:
            case camel::execute::OperShape::Clone:
            case camel::execute::OperShape::None:
                break;
            }
            continue;
        }
        switch ((*it)->kind) {
        case GCNodeKind::Brch:
            if (norm.size() == 1 && isConstantLike(graph, norm[0])) {
                return true; // a static condition: the branch is replaced by its arm
            }
            break;
        case GCNodeKind::Oper: {
            if (!isPureOperNode(graph, ref)) {
                break;
            }
            const auto isConstant = [&](gc_node_ref_t in) { return isConstantLike(graph, in); };
            if (std::ranges::all_of(with, isConstant) && std::ranges::all_of(norm, isConstant)) {
                return true; // all arguments are constants
            }
            if ((with.empty() || table.withAfterNorm(graph.nodeBodyAs<GCOperBody>(ref)->uri())) &&
                table.typeFolder(graph.nodeBodyAs<GCOperBody>(ref)->oper)) {
                return true; // the argument types may fix the result
            }
            break;
        }
        default:
            break;
        }
    }
    return false;
}

bool mayMerge(const GCGraph &graph) {
    if (!graph.hasNodePayload()) {
        return true;
    }
    // Constants of equal type and bits are one value: a node with a known one is in the class of
    // (type, bits). The type enters as its canonical id, so two constants whose types are one type
    // under `equals` are one class even when a rewrite built the two objects. Expressions are
    // compared by the classes of their inputs, because merging the constants is what makes
    // expressions over separately written literals identical.
    constexpr uint64_t kClass = uint64_t{1} << 40;
    std::map<std::pair<type::TypeId, slot_t>, uint64_t> classes;
    std::set<std::pair<type::TypeId, std::string>> texts;
    std::vector<uint64_t> classOf(graph.nodeCount(), 0);
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        if (graph.view().isBranchValue(ref)) {
            continue;
        }
        const ConstantValue value = constantValue(graph, ref);
        if (value.maybe) {
            return true;
        }
        // Two strings, or two arrays of scalars, with the same content are one value too (the
        // CSE merges them): the name a member read carries is one.
        if (value.known && value.type) {
            if (const auto key = immutableConstantKey(value.type, value.slot)) {
                if (!texts.insert({type::TypeTable::instance().canonicalId(value.type), *key})
                         .second) {
                    return true; // two nodes with the same string or array of scalars
                }
                continue;
            }
        }
        if (!value.known || !value.type || type::isGCTraced(value.type->code())) {
            continue;
        }
        const auto [at, inserted] = classes.try_emplace(
            {type::TypeTable::instance().canonicalId(value.type), value.slot},
            kClass + classes.size());
        if (!inserted) {
            return true; // two nodes with the same constant
        }
        classOf[ref] = at->second;
    }
    std::set<std::vector<uint64_t>> seen;
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        if (!isPureOperNode(graph, ref)) {
            continue;
        }
        std::vector<uint64_t> key{
            graph.nodeBodyAs<GCOperBody>(ref)->oper,
            camel::core::type::TypeTable::instance().canonicalIdOf((*it)->typeId),
            camel::core::tag::permissionsOf(graph, ref)};
        for (auto inputs : {graph.normInputsOf(ref), graph.withInputsOf(ref)}) {
            key.push_back(~uint64_t{0});
            for (gc_node_ref_t in : inputs) {
                key.push_back(classOf[in] ? classOf[in] : in);
            }
        }
        if (!seen.insert(std::move(key)).second) {
            return true; // two identical expressions
        }
    }
    return false;
}

bool mayRemoveDead(const GCGraph &graph) {
    if (!graph.hasNodePayload()) {
        return true;
    }
    const size_t count = graph.nodeCount();
    // Per node: the value users (norm and with), whether one of them is a merge or a BRCH, and
    // whether the node anchors the graph.
    std::vector<uint32_t> valueUsers(count, 0);
    std::vector<bool> joinOrBrchUser(count, false), anchor(count, false);
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const bool joinOrBrch   = graph.view().kindOf(ref) == camel::graph::NodeKind::Brch;
        for (auto inputs : {graph.normInputsOf(ref), graph.withInputsOf(ref)}) {
            for (gc_node_ref_t in : inputs) {
                ++valueUsers[in];
                joinOrBrchUser[in] = joinOrBrchUser[in] || joinOrBrch;
            }
        }
    }
    for (gc_node_ref_t end : {graph.exitNodeRef(), graph.outputNodeRef(), graph.returnNodeRef()}) {
        if (end < count) {
            anchor[end] = true;
        }
    }
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        const GCNode *node      = *it;
        if (anchor[ref]) {
            continue;
        }
        // A gate that waits and forwards its value hands its waits to its consumers. The wait is
        // read in either kind: a gate the block's chain runs through waits through the sync edge.
        if (node->kind == GCNodeKind::Gate && graph.normInputsOf(ref).size() == 1 &&
            graph.withInputsOf(ref).empty() &&
            (!graph.ctrlInputsOf(ref).empty() || !graph.syncPredsOf(ref).empty()) &&
            valueUsers[ref] > 0 && !joinOrBrchUser[ref]) {
            return true;
        }

        // What nothing reads: a GATE or a value computed for nothing.
        if (valueUsers[ref] != 0) {
            continue;
        }
        // A value nothing reads is what the sweep may take when it is a gate or one of the four
        // operators, and the four are asked by their shape.
        if (shapeAsked(graph, ref) != camel::execute::OperShape::None) {
            return true;
        }
        switch (node->kind) {
        case GCNodeKind::Gate:
            return true;
        case GCNodeKind::Data:
            if (node->dataIndex < 0) {
                return true;
            }
            break;
        case GCNodeKind::Oper:
            if (isPureOperNode(graph, ref)) {
                return true;
            }
            break;
        case GCNodeKind::Func:
        case GCNodeKind::Bind:
            // A closure definition nothing can call: the sweep takes it too, so a graph whose only
            // dead thing is one must not be screened out (a screen says "there is something here").
            if (camel::runtime::isUnreadClosure(graph, ref)) {
                return true;
            }
            break;
        default:
            break;
        }
    }
    return false;
}

bool mayReduceOrder(const GCGraph &graph) {
    if (!graph.hasNodePayload()) {
        return true;
    }
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t ref = it.ref();
        // Several order edges meeting in one node: one of them may be implied by a path of order
        // and sync edges (docs/design/effects/edges.cn.md 5.4). The pass reads the same condition.
        if (graph.orderPredsOf(ref).size() >= 2) {
            return true;
        }
        const size_t ctrl = graph.ctrlInputsOf(ref).size();
        // Redundant control inputs: several, or one that a value input makes unnecessary. The
        // control-edge kind is still in the graph, so the pass still reduces it.
        if (ctrl >= 2 ||
            (ctrl == 1 && (!graph.normInputsOf(ref).empty() || !graph.withInputsOf(ref).empty()))) {
            return true;
        }
    }
    return false;
}

} // namespace camel::passes::generic
