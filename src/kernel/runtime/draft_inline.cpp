// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime draft inline helpers.
 *
 * The current implementation intentionally mirrors only the runtime-native core
 * splice:
 * - clone callee nodes into the owner draft
 * - bind callee ports to the FUNC node's actual arguments
 * - redirect value and control users of the FUNC node
 * - erase the original FUNC node
 *
 * This
 * is the minimum reusable primitive needed before the large inline pass
 * fully consolidates
 * around the runtime-native draft/session pipeline.
 */

#include "camel/runtime/draft_inline.h"
#include "camel/core/context/context.h"
#include "camel/facts/arrangeable.h"
#include "camel/facts/chain_place.h"
#include "camel/runtime/control.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/node_operator.h"

#include "camel/core/operator_table.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_types.h"
#include "camel/runtime/draft_writes.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/program.h"
#include "camel/runtime/resources.h"
#include "camel/utils/log.h"

#include "draft_node_map.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace camel::runtime {

namespace sem = camel::core::sem;

namespace {

enum class FormalKind : uint8_t {
    Norm,
    With,
    Closure,
};

struct DraftStaticValue {
    slot_t value                  = NullSlot;
    camel::core::type::Type *type = nullptr;
    uint8_t runtimeFlags          = 0;
    gc_node_ref_t sourceNodeId    = kInvalidNodeRef;
    bool valid() const { return type != nullptr; }
};

struct DraftFormalBinding {
    FormalKind kind            = FormalKind::Norm;
    size_t index               = 0;
    gc_node_ref_t formalNodeId = kInvalidNodeRef;
    DraftStaticValue staticValue{};
    // Without a static value: the formal keeps its port, with this more precise type (the actual
    // argument's), and the specialization re-infers its types from it.
    camel::core::type::Type *refinedType = nullptr;

    bool bindsValue() const { return staticValue.valid(); }
};

/// Marks a binding key as a type refinement (its value is unused).
constexpr uint8_t kTypeBindingFlag = 0xFF;

/// True when `actual` says strictly more than `formal` about the same values (e.g. a tensor type
/// with a static shape against the plain tensor type).
bool refinesType(camel::core::type::Type *actual, camel::core::type::Type *formal) {
    return actual && formal && actual != formal && formal->assignableFrom(actual) &&
           !actual->assignableFrom(formal);
}

/// The parameter type an instance of a declaration gets from one argument, as design principles
/// 7.5 states it: the declaration with its type variables substituted, and with every extent the
/// declaration leaves undetermined kept as declared. An extent that is not a constant asks
/// nothing at a call (5.4), so an argument's exact length is a property of the value and never
/// part of the instance — which is what lets a recursion that writes `int[]`, `T[?]` or a
/// `Tensor` reach a fixed point instead of taking a new copy at every level.
///
/// A dimension name the declaration writes (`T[n]`) is bound from the argument. `relaxNames`
/// widens it to an unknown extent instead of binding it, which is how a recursion that carries
/// one name to a different value at every level (polymorphic recursion) stops making new
/// instances.
///
/// A non-array type is returned as `actual`: what a declaration says about a tuple, a struct or
/// a scalar is not a dimension, and refining those is what this helper must not change.
camel::core::type::Type *instanceParameterType(
    camel::core::type::Type *formal, camel::core::type::Type *actual, bool relaxNames) {
    using namespace camel::core::type;
    const auto *formalArray = asArrayType(formal);
    if (formalArray == nullptr || actual == nullptr) {
        return actual;
    }
    const auto *actualArray = asArrayType(actual);

    // The element position is where a declaration's type variable sits, and where the element
    // nobody wrote sits too (`[]`, whose element is `Void`).
    // The shape is not a type variable, whatever the argument's own shape is.
    Type *element = formalArray->elemType();
    if (!relaxNames &&
        (element == nullptr || containsTypeVar(element) || element->code() == TypeCode::Void)) {
        if (actualArray != nullptr && actualArray->elemType() != nullptr &&
            actualArray->elemType()->code() != TypeCode::Void) {
            element = actualArray->elemType();
        }
    }

    std::vector<ExtentForm> extents(formalArray->extents().begin(), formalArray->extents().end());
    for (size_t i = 0; i < extents.size(); ++i) {
        if (!extents[i].hasNames()) {
            continue; // a constant, or an extent the declaration leaves open: not the instance's
        }
        if (relaxNames || actualArray == nullptr || i >= actualArray->extents().size() ||
            !actualArray->extents()[i].isConstant()) {
            // Nothing binds the name: the argument leaves that dimension open too, or this is a
            // lap past the first one and the name is widened instead of being bound.
            if (relaxNames) {
                extents[i] = ExtentForm::unknown();
            }
            continue;
        }
        extents[i] = actualArray->extents()[i];
    }

    bool anyRank   = formalArray->anyRank();
    bool packBound = false;
    if (anyRank && !relaxNames && !formalArray->packName().empty() && actualArray != nullptr &&
        !actualArray->anyRank() && actualArray->extents().size() >= formalArray->extents().size()) {
        // `T[n, ..rest]`: the pack is a dimension name the declaration writes, and the argument
        // fixes it to the dimensions it had after the prefix. An open rank with no name (`T[..]`,
        // `Tensor`) states no dimension to bind: the argument's rank is a property of its value.
        extents.insert(
            extents.end(),
            actualArray->extents().begin() +
                static_cast<std::ptrdiff_t>(formalArray->extents().size()),
            actualArray->extents().end());
        anyRank   = false;
        packBound = true;
    }

    if (!packBound && element == formalArray->elemType() &&
        extents.size() == formalArray->extents().size() &&
        std::equal(extents.begin(), extents.end(), formalArray->extents().begin())) {
        return formal;
    }
    if (anyRank) {
        return ArrayType::openRank(element, extents);
    }
    if (extents.empty()) {
        return element;
    }
    return ArrayType::create(element, extents);
}

std::vector<gc_node_ref_t>
appendUniqueRefs(std::span<const gc_node_ref_t> lhs, std::span<const gc_node_ref_t> rhs) {
    std::vector<gc_node_ref_t> merged(lhs.begin(), lhs.end());
    for (gc_node_ref_t ref : rhs) {
        if (std::find(merged.begin(), merged.end(), ref) == merged.end()) {
            merged.push_back(ref);
        }
    }
    return merged;
}

/// Kinds an entry root of an inlined body may have: every node that is not a value carrier.
/// A GATE counts. A callee that was itself inlined into (earlier in the same session, or by an
/// earlier pass) starts with the entry its splice wrote, which is the first statement of the
/// body's code: its first operators wait on the predecessors the splice handed them, so they have
/// a non-constant input and are not roots themselves. Leaving them out made such a body have no
/// root at all. The control predecessors of the call (the PICK whose arm the call is, the
/// statement before it) were then attached to the callee's recorded entry node only, and the code
/// behind that entry ran whether the arm was taken or not, and before the statements it was
/// written after.

/// Whether `input` is a value the node itself produces: a result of one of the control regions it
/// owns (a loop's state, a branch's arm value, an each's body value) or a port of such a region.
/// The node runs its regions, so such an input is not a statement before it.
bool inputProducedByOwnRegion(
    const ControlRegions &control, gc_node_ref_t node, gc_node_ref_t input) {
    for (uint32_t region = control.controlOf(input); region != 0;
         region          = control.parentControl(region)) {
        if (control.graph().region(region).owner == node) {
            return true;
        }
    }
    return false;
}

std::vector<gc_node_ref_t> collectExecutableEntryRoots(
    const GCGraph *sourceGraph, const std::vector<gc_node_ref_t> &sourceToCloned) {
    ASSERT(sourceGraph != nullptr, "Runtime inline entry-root discovery requires a source graph.");

    std::unordered_set<gc_node_ref_t> reachable;
    std::vector<gc_node_ref_t> stack{sourceGraph->exitNodeRef()};
    while (!stack.empty()) {
        const gc_node_ref_t curr = stack.back();
        stack.pop_back();
        if (curr == kInvalidNodeRef || !reachable.insert(curr).second) {
            continue;
        }
        for (gc_node_ref_t in : sourceGraph->normInputsOf(curr)) {
            stack.push_back(in);
        }
        for (gc_node_ref_t in : sourceGraph->withInputsOf(curr)) {
            stack.push_back(in);
        }
        for (const gc_node_ref_t pred :
             sourceGraph->view().predecessors(curr, camel::graph::EdgeKind::Sync)) {
            stack.push_back(pred);
        }
    }

    std::vector<gc_node_ref_t> roots;
    const ControlRegions control(*sourceGraph);
    for (auto it = sourceGraph->nodes().begin(); it != sourceGraph->nodes().end(); ++it) {
        const gc_node_ref_t sourceRef = it.ref();
        const GCNode *node            = *it;
        if (!node || !reachable.contains(sourceRef) || !kindFactsOf(node->kind).isExecutableEntry) {
            continue;
        }
        // A node inside a control region runs with the node that owns the region: it is not a
        // place the body's own order is written. Attaching the spliced call's predecessors to
        // it would put an order edge into the region (docs/design/graph-model/model.cn.md 5.2).
        if (control.controlOf(sourceRef) != 0) {
            continue;
        }

        bool hasNonDataPortInput = false;
        auto scanInputs          = [&](std::span<const gc_node_ref_t> inputs) {
            for (gc_node_ref_t in : inputs) {
                if (inputProducedByOwnRegion(control, sourceRef, in)) {
                    continue;
                }
                const GCNode *inputNode = sourceGraph->node(in);
                if (!inputNode) {
                    continue;
                }
                if (inputNode->kind != GCNodeKind::Data && inputNode->kind != GCNodeKind::Port) {
                    hasNonDataPortInput = true;
                    break;
                }
            }
        };
        scanInputs(sourceGraph->normInputsOf(sourceRef));
        if (!hasNonDataPortInput) {
            scanInputs(sourceGraph->withInputsOf(sourceRef));
        }
        if (!hasNonDataPortInput) {
            for (const gc_node_ref_t pred :
                 sourceGraph->view().predecessors(sourceRef, camel::graph::EdgeKind::Sync)) {
                const GCNode *inputNode = sourceGraph->node(pred);
                if (inputNode && inputNode->kind != GCNodeKind::Data &&
                    inputNode->kind != GCNodeKind::Port) {
                    hasNonDataPortInput = true;
                    break;
                }
            }
        }
        if (hasNonDataPortInput) {
            continue;
        }

        roots.push_back(remapNodeRef(sourceRef, sourceToCloned));
    }
    return roots;
}

std::vector<gc_node_ref_t> collectExecutableEntryRoots(
    const GraphTransaction &transaction, const std::vector<gc_node_ref_t> &sourceToCloned) {
    const auto &sourceDraft = transaction.graph();
    std::unordered_set<gc_node_ref_t> reachable;
    std::vector<gc_node_ref_t> stack{sourceDraft.exitNode()};
    while (!stack.empty()) {
        const gc_node_ref_t curr = stack.back();
        stack.pop_back();
        if (curr == kInvalidNodeRef || !reachable.insert(curr).second) {
            continue;
        }
        for (gc_node_ref_t in : sourceDraft.normInputsOf(curr)) {
            stack.push_back(in);
        }
        for (gc_node_ref_t in : sourceDraft.withInputsOf(curr)) {
            stack.push_back(in);
        }
        for (gc_node_ref_t in : sourceDraft.waitInputsOf(curr)) {
            stack.push_back(in);
        }
    }

    std::vector<gc_node_ref_t> roots;
    const ControlRegions control(sourceDraft);
    for (gc_node_ref_t sourceRef = 0; sourceRef < sourceDraft.nodeSlotCount(); ++sourceRef) {
        const DraftNodeHeader *node = sourceDraft.header(sourceRef);
        if (!node || !reachable.contains(sourceRef) || !kindFactsOf(node->kind).isExecutableEntry) {
            continue;
        }
        // A node inside a control region runs with the node that owns the region: it is not a
        // place the body's own order is written. Attaching the spliced call's predecessors to
        // it would put an order edge into the region (docs/design/graph-model/model.cn.md 5.2).
        if (control.controlOf(sourceRef) != 0) {
            continue;
        }

        bool hasNonDataPortInput = false;
        auto scanInputs          = [&](std::span<const gc_node_ref_t> inputs) {
            for (gc_node_ref_t in : inputs) {
                if (inputProducedByOwnRegion(control, sourceRef, in)) {
                    continue;
                }
                const DraftNodeHeader *inputNode = sourceDraft.header(in);
                if (!inputNode) {
                    continue;
                }
                if (inputNode->kind != GCNodeKind::Data && inputNode->kind != GCNodeKind::Port) {
                    hasNonDataPortInput = true;
                    break;
                }
            }
        };
        scanInputs(sourceDraft.normInputsOf(sourceRef));
        if (!hasNonDataPortInput) {
            scanInputs(sourceDraft.withInputsOf(sourceRef));
        }
        if (!hasNonDataPortInput) {
            scanInputs(sourceDraft.view().predecessors(sourceRef, camel::graph::EdgeKind::Sync));
        }
        if (hasNonDataPortInput) {
            continue;
        }

        roots.push_back(remapNodeRef(sourceRef, sourceToCloned));
    }
    return roots;
}

std::vector<gc_node_ref_t>
orderedFuncActualInputs(const GraphTransaction &transaction, gc_node_ref_t funcNodeId) {
    const auto &draft = transaction.graph();
    std::vector<gc_node_ref_t> inputs;
    const auto normInputs = draft.normInputsOf(funcNodeId);
    const auto withInputs = draft.withInputsOf(funcNodeId);
    inputs.reserve(normInputs.size() + withInputs.size());
    inputs.insert(inputs.end(), normInputs.begin(), normInputs.end());
    inputs.insert(inputs.end(), withInputs.begin(), withInputs.end());
    return inputs;
}

/// The order and sync runs are given, not read here: they come from the view
/// (`draft.view().predecessors(...)`, which answers values), the caller holds those two lists for
/// as long as it holds the snapshot, and the spans the init carries point into them. That is the
/// lifetime the storage spans had -- valid until the next `rebuildNode` of this node -- now
/// written down at the call site.
DraftNodeInit snapshotNodeInit(
    const GraphDraft &draft, gc_node_ref_t nodeId, std::span<const gc_node_ref_t> orderRun,
    std::span<const gc_node_ref_t> syncRun) {
    const DraftNodeHeader *header = draft.header(nodeId);
    ASSERT(header != nullptr, "Draft node snapshot requires a live node.");
    return DraftNodeInit{
        .dataIndex    = header->dataIndex,
        .dataType     = header->dataType,
        .kind         = header->kind,
        .runtimeFlags = header->runtimeFlags,
        .attrs        = header->attrs,
        .region       = header->region,
        .name         = header->name,
        .payload      = draft.payloadOf(nodeId),
        .normInputs   = draft.normInputsOf(nodeId),
        .withInputs   = draft.withInputsOf(nodeId),
        // The order and sync runs are part of what the node is
        // (docs/design/evaluation/evaluation.cn.md 7): a rewrite that replaces it and drops them
        // loses where it stood -- the statement written before it in its block's chain, and what
        // ordered it -- and the chain it was part of dies with it (a devirtualized call would take
        // the whole `sync` block's effects down).
        .orderInputs = orderRun,
        .syncInputs  = syncRun,
        // The chain place is graph content (docs/design/graph-model/model.cn.md 5.2): a rewritten
        // call keeps the predecessor it followed.
        .chainPrev = header->chainPrev,
    };
}

RuntimeSpecializationBindingKind toRuntimeSpecializationBindingKind(FormalKind kind) {
    switch (kind) {
    case FormalKind::Norm:
        return RuntimeSpecializationBindingKind::Norm;
    case FormalKind::With:
        return RuntimeSpecializationBindingKind::With;
    case FormalKind::Closure:
        return RuntimeSpecializationBindingKind::Closure;
    }
    ASSERT(false, "Unsupported runtime specialization binding kind.");
    return RuntimeSpecializationBindingKind::Norm;
}

std::vector<std::pair<FormalKind, gc_node_ref_t>>
orderedDirectCallFormalNodes(const GCGraph *graph) {
    ASSERT(graph != nullptr, "Ordered direct-call formal collection requires a non-null graph.");
    std::vector<std::pair<FormalKind, gc_node_ref_t>> formals;
    formals.reserve(callPortCount(*graph));
    for (gc_node_ref_t ref : graph->normPorts()) {
        formals.emplace_back(FormalKind::Norm, ref);
    }
    for (gc_node_ref_t ref : graph->withPorts()) {
        formals.emplace_back(FormalKind::With, ref);
    }
    for (gc_node_ref_t ref : graph->closureNodes()) {
        formals.emplace_back(FormalKind::Closure, ref);
    }
    return formals;
}

std::vector<std::pair<FormalKind, gc_node_ref_t>>
orderedDirectCallFormalNodes(const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::vector<std::pair<FormalKind, gc_node_ref_t>> formals;
    formals.reserve(callPortCount(draft));
    for (gc_node_ref_t ref : draft.normPorts()) {
        formals.emplace_back(FormalKind::Norm, ref);
    }
    for (gc_node_ref_t ref : draft.withPorts()) {
        formals.emplace_back(FormalKind::With, ref);
    }
    for (gc_node_ref_t ref : draft.closureNodes()) {
        formals.emplace_back(FormalKind::Closure, ref);
    }
    return formals;
}

std::vector<std::pair<FormalKind, gc_node_ref_t>>
orderedClonedDirectCallFormalNodes(const DraftGraphCloneResult &cloned, const GCGraph *graph) {
    ASSERT(
        graph != nullptr,
        "Ordered cloned direct-call formal collection requires a non-null graph.");
    std::vector<std::pair<FormalKind, gc_node_ref_t>> formals;
    formals.reserve(callPortCount(*graph));

    auto appendFormal = [&](FormalKind kind, gc_node_ref_t sourceRef) {
        const gc_node_ref_t clonedRef = remapNodeRef(sourceRef, cloned.sourceToCloned);
        formals.emplace_back(kind, clonedRef);
    };

    for (gc_node_ref_t ref : graph->normPorts()) {
        appendFormal(FormalKind::Norm, ref);
    }
    for (gc_node_ref_t ref : graph->withPorts()) {
        appendFormal(FormalKind::With, ref);
    }
    for (gc_node_ref_t ref : cloned.closureNodes) {
        formals.emplace_back(FormalKind::Closure, ref);
    }
    return formals;
}

std::vector<std::pair<FormalKind, gc_node_ref_t>> orderedClonedDirectCallFormalNodes(
    const DraftGraphCloneResult &cloned, const GraphTransaction &transaction) {
    const auto &draft = transaction.graph();
    std::vector<std::pair<FormalKind, gc_node_ref_t>> formals;
    formals.reserve(callPortCount(draft));

    auto appendFormal = [&](FormalKind kind, gc_node_ref_t sourceRef) {
        const gc_node_ref_t clonedRef = remapNodeRef(sourceRef, cloned.sourceToCloned);
        formals.emplace_back(kind, clonedRef);
    };

    for (gc_node_ref_t ref : draft.normPorts()) {
        appendFormal(FormalKind::Norm, ref);
    }
    for (gc_node_ref_t ref : draft.withPorts()) {
        appendFormal(FormalKind::With, ref);
    }
    for (gc_node_ref_t ref : cloned.closureNodes) {
        formals.emplace_back(FormalKind::Closure, ref);
    }
    return formals;
}

DraftStaticValue tryResolveStaticValue(const GraphDraft &draft, gc_node_ref_t nodeId) {
    DraftStaticValue resolved{};
    gc_node_ref_t canonicalId = nodeId;
    while (canonicalId != kInvalidNodeRef) {
        const DraftNodeHeader *header = draft.header(canonicalId);
        if (!header) {
            return resolved;
        }
        // An argument passed to a `var` parameter is written by the callee (a variable's cell,
        // or an object an operator changes in place): it does not have the static value it
        // was initialized from.
        if (isWrittenInPlace(draft, canonicalId)) {
            return resolved;
        }
        if (draft.view().kindOf(canonicalId) == camel::graph::NodeKind::Gate) {
            // The value a GATE hands on is its first normal input (design principles 3.1);
            // the inputs after it are the reads of the region's
            // writes, so the canonical node behind a region's GATE is the first one.
            const auto normInputs = draft.normInputsOf(canonicalId);
            if (!normInputs.empty()) {
                canonicalId = normInputs.front();
                continue;
            }
            const auto withInputs = draft.withInputsOf(canonicalId);
            canonicalId           = withInputs.empty() ? kInvalidNodeRef : withInputs.front();
            continue;
        }
        break;
    }

    const DraftNodeHeader *header = draft.header(canonicalId);
    if (!header || header->kind != GCNodeKind::Data || header->dataIndex >= 0) {
        return resolved;
    }

    const size_t staticIndex = static_cast<size_t>(-header->dataIndex);
    const auto staticSlots   = draft.staticSlots();
    const auto staticTypes   = draft.staticSlotTypes();
    if (staticIndex >= staticSlots.size() || staticIndex >= staticTypes.size()) {
        return resolved;
    }

    resolved.value        = staticSlots[staticIndex];
    resolved.type         = staticTypes[staticIndex];
    resolved.runtimeFlags = header->runtimeFlags;
    resolved.sourceNodeId = canonicalId;
    return resolved;
}

/// The value of the function value's closure that `actual` is, when the graph holds the closure as
/// constants. A closure-bound version of the value's graph (`specializeClosureBoundGraphInDraft`)
/// bound each capture port to the value its slot held; the version's static area holds those
/// values, so an actual that resolves to the same value and type is the value the function value
/// carries -- the functor's `this`, one for every call of it -- and not an object another name
/// sees. Answers an empty value when `actual` is no such closure value.
DraftStaticValue carriedClosureValueOf(
    const GraphDraft &draft, gc_node_ref_t actual, const Tuple *tuple,
    const camel::core::type::TupleType *tupleType) {
    const DraftStaticValue resolved = tryResolveStaticValue(draft, actual);
    if (!resolved.valid()) {
        return {};
    }
    for (size_t slot = 0; slot < tuple->size() && slot < tupleType->size(); ++slot) {
        if (resolved.value == tuple->get<slot_t>(slot) &&
            camel::core::type::sameCanonicalType(resolved.type, tupleType->typeAt(slot))) {
            return DraftStaticValue{
                .value        = resolved.value,
                .type         = resolved.type,
                .runtimeFlags = 0,
            };
        }
    }
    return {};
}

/// The graph of `function`, which the session reads from now on (the function may have been
/// made in another program).
GCGraph *functionGraph(RuntimeGraphDraftSession &session, const ::Function *function) {
    auto *graph = function ? function->graph() : nullptr;
    if (graph != nullptr) {
        session.adoptFunction(*function);
    }
    return graph;
}

/// True when `graph` can call itself again through direct calls (it lies on a call cycle).
bool onCallCycle(const Program &program, const GCGraph *graph) {
    std::unordered_set<const GCGraph *> seen;
    std::vector<const GCGraph *> work{graph};
    while (!work.empty()) {
        const auto *g = work.back();
        work.pop_back();
        const EnvTable *table = program.enclosingTable(*g);
        for (auto it = g->nodes().begin(); it != g->nodes().end(); ++it) {
            const auto *callee = program.calleeOf(table, *g, it.ref());
            if (!callee) {
                continue;
            }
            if (callee == graph) {
                return true;
            }
            if (seen.insert(callee).second) {
                work.push_back(callee);
            }
        }
    }
    return false;
}

/// True when node `id` runs inside an arm of a branch of the draft (between a PICK and its merge).
/// True when node `id` runs inside an arm of a branch of the draft (between a PICK and its merge).
///
/// Asked of the regions, which is where an arm says what is in it
/// (docs/design/graph-model/model.cn.md 6). This is not a reachability walk from every PICK through
/// the nodes its edges reach, stopped at the merge -- the only way into an arm such a walk has is
/// the ctrl edge the builder draws from the PICK to the arm's first node. That edge is a position
/// the regions already carry, and the answer here decides something else: whether binding constants
/// into a call may unroll a recursion (collectDirectFuncSpecializations). Reading it off the edge
/// would mean that deleting the edge lets a guarded recursion unroll one level per rewriting round.
bool insideBranchArm(const GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft = transaction.graph();
    if (!draft.alive(id)) {
        return false;
    }
    uint32_t region = camel::runtime::controlRegionOf(draft, id);
    while (region != 0) {
        const GCRegion &holder = draft.region(region);
        if (holder.kind == GCRegionKind::Arm) {
            return true;
        }
        region = holder.parent;
    }
    return false;
}

std::vector<DraftFormalBinding> collectDirectFuncSpecializations(
    const GraphTransaction &transaction, gc_node_ref_t funcNodeId, const GCGraph *calleeGraph,
    bool functionValuesOnly) {
    const auto &draft = transaction.graph();
    std::vector<DraftFormalBinding> bindings;
    if (!calleeGraph) {
        return bindings;
    }

    const std::vector<gc_node_ref_t> actualInputs =
        orderedFuncActualInputs(transaction, funcNodeId);
    const auto formals = orderedDirectCallFormalNodes(calleeGraph);
    CAMEL_LOG_INFO_S(
        "DraftOpt",
        "Specialize probe FUNC node {} callee='{}' actuals={} formals={}.",
        funcNodeId,
        calleeGraph->name(),
        actualInputs.size(),
        formals.size());
    if (actualInputs.size() != formals.size()) {
        return bindings;
    }

    // A call of a function that is already one of this function's type instances is the second
    // lap of a recursion: a dimension name it states binds no further value from there on.
    // The lap that unrolls a recursion is the recursive call *inside* an instance: it names the
    // function itself again with arguments of the instance's own types, and a new instance made
    // from there is one level of that recursion per rewriting pass. Both laps count as
    // past the first.
    const GraphId calleeRoot = calleeGraph->typeSpecializationRoot();
    const GraphId callerRoot = draft.typeSpecializationRoot();
    // Either lap is past the first: the callee is itself an instance of this declaration, or the
    // call is written inside one (the caller's graph is an instance). Both bind no further
    // dimension value, which is what keeps the total number of instances bounded.
    const bool relaxNames = isValid(calleeRoot) || isValid(callerRoot);

    for (size_t i = 0; i < formals.size(); ++i) {
        DraftStaticValue staticValue = tryResolveStaticValue(draft, actualInputs[i]);
        if (functionValuesOnly) {
            // The copy is this same function with one parameter already known, so the one binding
            // that is made is the function value a function-typed parameter holds. Nothing else is
            // bound, not a constant (that unrolls a recursion, a rewrite with a budget of its own)
            // and not a refined parameter type (that re-infers the copy's types). A function value
            // is not an object in the language's sense: it has no identity (design principles
            // 7.2), so nothing observable can tell the copy from the call.
            if (staticValue.valid() && staticValue.type->isGCTraced() &&
                staticValue.type->code() == camel::core::type::TypeCode::Function) {
                bindings.push_back(
                    DraftFormalBinding{
                        .kind         = formals[i].first,
                        .index        = i,
                        .formalNodeId = formals[i].second,
                        .staticValue  = staticValue,
                    });
            }
            continue;
        }
        // An argument whose value is not bound (dynamic, or an object, see below) may still have a
        // type more precise than the parameter's (a tensor whose type carries its shape): then the
        // callee's types are specialized to it.
        const auto bindType = [&] {
            const auto *actualHeader = draft.header(actualInputs[i]);
            const auto *formalNode   = calleeGraph->node(formals[i].second);
            if (!actualHeader || !formalNode) {
                return;
            }
            // What the instance's parameter states, not what the argument's value happens to be:
            // the extents the declaration leaves open stay open (see instanceParameterType).
            camel::core::type::Type *instantiated =
                instanceParameterType(formalNode->dataType(), actualHeader->dataType, relaxNames);
            if (refinesType(instantiated, formalNode->dataType())) {
                bindings.push_back(
                    DraftFormalBinding{
                        .kind         = formals[i].first,
                        .index        = i,
                        .formalNodeId = formals[i].second,
                        .staticValue  = {},
                        .refinedType  = instantiated,
                    });
            }
        };
        if (!staticValue.valid()) {
            bindType();
            continue;
        }
        if (staticValue.type->isGCTraced()) {
            bindType();
            // Direct-call specialization bakes the bound value into the callee
            // as a new static carrier. That is correct for immutable primitive
            // values, but it breaks runtime object identity for GC values. A
            // common failure mode is `COPY(static [])`: the caller intentionally
            // materializes a fresh mutable array, while specialization would
            // incorrectly capture the original static template object and
            // disconnect later mutations from the caller-visible runtime copy.
            //
            // Closure-bound Function specialization remains handled by the
            // dedicated closure path below. Here we conservatively keep all
            // GC-traced actuals dynamic.
            continue;
        }
        bindings.push_back(
            DraftFormalBinding{
                .kind         = formals[i].first,
                .index        = i,
                .formalNodeId = formals[i].second,
                .staticValue  = staticValue,
            });
    }

    // Binding constants into a call of a recursive function unrolls one level. That only ends
    // when the recursion's stop condition becomes constant, and then folding has already removed
    // the branch guarding the call. A call still guarded by a branch whose condition is not
    // constant would unroll forever: it gets type refinements only.
    //
    // A bound function value is not a constant the recursion can count down to: the call the copy
    // makes is the same call, one function further along, and the specialization table answers the
    // second lap with the copy of the first. So a function value may be bound here, and a call in
    // a loop body or an arm keeps the one binding that turns its dispatch into a direct call.
    const bool bindsValues =
        std::ranges::any_of(bindings, [](const DraftFormalBinding &b) { return b.bindsValue(); });
    if (bindsValues && insideBranchArm(transaction, funcNodeId) &&
        onCallCycle(*draft.program(), calleeGraph)) {
        // Only a constant (or an object) bound here unrolls, so only a call that binds one loses
        // its value bindings.
        const bool bindsOtherValues =
            std::ranges::any_of(bindings, [](const DraftFormalBinding &b) {
                return b.bindsValue() && b.staticValue.type != nullptr &&
                       b.staticValue.type->code() != camel::core::type::TypeCode::Function;
            });
        if (bindsOtherValues) {
            std::erase_if(bindings, [](const DraftFormalBinding &b) { return b.bindsValue(); });
        }
    }
    return bindings;
}

void eraseFormalFromDraft(GraphDraft &draft, FormalKind kind, gc_node_ref_t formalNodeId) {
    switch (kind) {
    case FormalKind::Norm:
        draft.removeNormPort(formalNodeId);
        break;
    case FormalKind::With:
        draft.removeWithPort(formalNodeId);
        break;
    case FormalKind::Closure:
        draft.removeClosureNode(formalNodeId);
        break;
    }
    draft.eraseNode(formalNodeId);
}

GCGraph *encodeSpecializedGraph(
    RuntimeGraphDraftSession &session, GraphDraft &draft, const GCGraph *baseGraph,
    std::string_view tag, size_t nonce) {
    ASSERT(baseGraph != nullptr, "Specialized graph encoding requires a base graph.");
    const std::string suffix      = std::format("${}{}", tag, nonce);
    const std::string mangledName = std::string(baseGraph->mangledName()) + suffix;
    const std::string name        = std::string(baseGraph->name()) + suffix;
    draft.setId(session.context()->graphIds().allocate());
    // A type-only specialization derives from the first function of the chain that is not one;
    // what derives from a specialization keeps what the specialization has.
    if (tag == kTypeSpecializationTag && !isValid(draft.typeSpecializationRoot())) {
        draft.setTypeSpecializationRoot(baseGraph->id());
    }
    // The name is the base graph's with a suffix, so it answers about its name the way the base
    // does: a specialization of a named function is named, one of a compiler-named graph is not.
    draft.setNameComesFromSource(baseGraph->nameComesFromSource());
    auto *encoded = draft.encode(mangledName, name);
    session.adoptGraph(encoded, baseGraph);
    return encoded;
}

/// The order two bindings are placed in, whichever graph formed them: a binding is named by the
/// position it erases, and a type refinement by its type's canonical id -- never by the address of
/// whichever object states it, or one instance would be two keys.
bool bindingKeyOrder(
    const RuntimeSpecializationBindingKey &lhs, const RuntimeSpecializationBindingKey &rhs) {
    const auto orderOf = [](const RuntimeSpecializationBindingKey &binding) {
        return std::tuple{
            binding.kind,
            binding.index,
            camel::core::type::TypeTable::instance().canonicalId(binding.type),
            binding.value,
            binding.runtimeFlags};
    };
    return orderOf(lhs) < orderOf(rhs);
}

RuntimeSpecializationKey makeRuntimeSpecializationKey(
    const GCGraph *baseGraph, std::span<const DraftFormalBinding> bindings) {
    RuntimeSpecializationKey key{
        .baseGraph = const_cast<GCGraph *>(baseGraph),
        .bindings  = {},
    };
    key.bindings.reserve(bindings.size());
    for (const DraftFormalBinding &binding : bindings) {
        key.bindings.push_back(
            binding.bindsValue()
                ? RuntimeSpecializationBindingKey{
                      .kind         = toRuntimeSpecializationBindingKind(binding.kind),
                      .index        = binding.index,
                      .value        = binding.staticValue.value,
                      .type         = binding.staticValue.type,
                      .runtimeFlags = binding.staticValue.runtimeFlags,
                  }
                : RuntimeSpecializationBindingKey{
                      .kind         = toRuntimeSpecializationBindingKind(binding.kind),
                      .index        = binding.index,
                      .value        = NullSlot,
                      .type         = binding.refinedType,
                      .runtimeFlags = kTypeBindingFlag,
                  });
    }
    // The order is part of the key, so both sides must place two bindings of one type the same
    // way: a type is ordered by its canonical id (specializations.h) and not by the address of
    // whichever object states it, or one instance would be two keys.
    std::sort(key.bindings.begin(), key.bindings.end(), bindingKeyOrder);
    return key;
}

/// The formal a binding key names, in the graph its key roots at: a binding the program's table
/// remembers is re-applied to the root, and the root is the graph whose formals the key's
/// positions count (the copy that carried it as well was made from that root).
gc_node_ref_t formalNodeOfGraph(const GCGraph &graph, FormalKind kind, size_t index) {
    switch (kind) {
    case FormalKind::Norm:
        return index < graph.normPorts().size() ? graph.normPorts()[index] : kInvalidNodeRef;
    case FormalKind::With: {
        // The key's positions count the ordinary ports first and the `with` ports after them
        // (orderedDirectCallFormalNodes), so a `with` position is one past the ordinary ones.
        const size_t normCount = graph.normPorts().size();
        if (index < normCount) {
            return kInvalidNodeRef;
        }
        const size_t withIndex = index - normCount;
        return withIndex < graph.withPorts().size() ? graph.withPorts()[withIndex]
                                                    : kInvalidNodeRef;
    }
    case FormalKind::Closure: {
        // The key's positions count the ordinary ports, then the `with` ports, then the capture
        // ports (`callPortCount`), so a capture position follows both earlier groups.
        const size_t firstClosure = graph.normPorts().size() + graph.withPorts().size();
        if (index < firstClosure) {
            return kInvalidNodeRef;
        }
        const size_t closureIndex = index - firstClosure;
        return closureIndex < graph.closureNodes().size() ? graph.closureNodes()[closureIndex]
                                                          : kInvalidNodeRef;
    }
    }
    return kInvalidNodeRef;
}

FormalKind toFormalKind(RuntimeSpecializationBindingKind kind) {
    switch (kind) {
    case RuntimeSpecializationBindingKind::Norm:
        return FormalKind::Norm;
    case RuntimeSpecializationBindingKind::With:
        return FormalKind::With;
    case RuntimeSpecializationBindingKind::Closure:
    case RuntimeSpecializationBindingKind::Lift:
        return FormalKind::Closure;
    }
    return FormalKind::Norm;
}

/// Where `node` sits among the formals of its kind, or nothing when the graph does not state it.
/// A copy keeps the nodes of the root it was made from, so a position in the copy finds the root's
/// position of the same node -- which is what a key, whose positions count the root's formals,
/// needs when a binding was collected against a copy.
std::optional<size_t>
formalIndexInGraph(const GCGraph &graph, FormalKind kind, gc_node_ref_t node) {
    const auto positionOf = [node](const auto &ports) -> std::optional<size_t> {
        const auto found = std::find(ports.begin(), ports.end(), node);
        if (found == ports.end()) {
            return std::nullopt;
        }
        return static_cast<size_t>(std::distance(ports.begin(), found));
    };
    switch (kind) {
    case FormalKind::Norm:
        return positionOf(graph.normPorts());
    case FormalKind::With: {
        // The key's positions count the ordinary ports first and the `with` ports after them
        // (orderedDirectCallFormalNodes), so a `with` position is one past the ordinary ones.
        const auto withIndex = positionOf(graph.withPorts());
        if (!withIndex.has_value()) {
            return std::nullopt;
        }
        return graph.normPorts().size() + *withIndex;
    }
    case FormalKind::Closure: {
        // The key's positions count the ordinary ports, then the `with` ports, then the capture
        // ports (`callPortCount`), so a capture position follows both earlier groups.
        const auto closureIndex = positionOf(graph.closureNodes());
        if (!closureIndex.has_value()) {
            return std::nullopt;
        }
        return graph.normPorts().size() + graph.withPorts().size() + *closureIndex;
    }
    }
    return std::nullopt;
}

/// The bindings a copy already carries and the ones a call adds, as one key. A position the copy
/// already erased cannot be named by the call (the copy's signature has no port for it), so a
/// position both sides list is the same binding; every other position is added.
std::vector<RuntimeSpecializationBindingKey> mergeBindingKeys(
    std::vector<RuntimeSpecializationBindingKey> accumulated,
    std::vector<RuntimeSpecializationBindingKey> incoming) {
    for (RuntimeSpecializationBindingKey &binding : incoming) {
        const auto same = std::find_if(
            accumulated.begin(),
            accumulated.end(),
            [&binding](const RuntimeSpecializationBindingKey &other) {
                return other.kind == binding.kind && other.index == binding.index;
            });
        if (same == accumulated.end()) {
            accumulated.push_back(std::move(binding));
        } else {
            *same = std::move(binding);
        }
    }
    std::sort(accumulated.begin(), accumulated.end(), bindingKeyOrder);
    return accumulated;
}

/// The `uses` clause of a graph that lost formals, renumbered.
///
/// A clause names a parameter by its position in the signature (`sem::ResourceSignature::ParamUse`:
/// `with` parameters first, ordinary ones after them -- core/resource_semantics.h) and a capture by
/// its place in the closure. Binding a value into a call erases the formal it was given to
/// (`eraseFormalFromDraft`), so every position after it moves down one. A clause copied from the
/// base graph would keep the old numbers and name a parameter the specialized graph no longer has:
/// the call site would declare a use on parameter 1 of a graph that takes one, and the containment
/// check (docs/design/evaluation/effect-facts.cn.md 4) would read the specialized graph's own body
/// as reaching past that declaration -- which is what specializing a defunctionalized function
/// through its captured handle did.
///
/// A use on the erased formal itself is not dropped silently: the argument is a constant the graph
/// holds now, so a handle use becomes an access to that handle by name -- the name the use already
/// carries -- which is what the footprint of the constant reads. A use whose class is not a handle
/// (a `var` cell) has no name to move and is left out; the check names no cell (analysis 5.1,
/// `beyondCoverage`).
sem::ResourceSignature renumberClauseAfterBindings(
    const sem::ResourceSignature &clause, size_t withCount, size_t normCount, size_t closureCount,
    std::span<const DraftFormalBinding> bindings) {
    if (clause.mode != sem::ResourceSignature::Mode::Concrete) {
        return clause;
    }
    std::vector<bool> withGone(withCount, false);
    std::vector<bool> normGone(normCount, false);
    std::vector<bool> closureGone(closureCount, false);
    for (const DraftFormalBinding &binding : bindings) {
        if (!binding.bindsValue()) {
            continue; // a type refinement keeps the port
        }
        // The binding's position counts the ordinary ports first, then the `with` ports, then the
        // capture ports (`callPortCount`); each clause list is numbered from its own first port.
        switch (binding.kind) {
        case FormalKind::Norm:
            if (binding.index < normGone.size()) {
                normGone[binding.index] = true;
            }
            break;
        case FormalKind::With:
            if (binding.index >= normCount && binding.index - normCount < withGone.size()) {
                withGone[binding.index - normCount] = true;
            }
            break;
        case FormalKind::Closure:
            if (binding.index >= normCount + withCount &&
                binding.index - normCount - withCount < closureGone.size()) {
                closureGone[binding.index - normCount - withCount] = true;
            }
            break;
        }
    }
    const auto survivingBefore = [](const std::vector<bool> &gone, size_t position) {
        size_t kept = 0;
        for (size_t i = 0; i < position && i < gone.size(); ++i) {
            kept += gone[i] ? 0 : 1;
        }
        return kept;
    };
    size_t survivingWith = 0;
    for (bool gone : withGone) {
        survivingWith += gone ? 0 : 1;
    }

    sem::ResourceSignature out = clause;
    out.params.clear();
    out.captures.clear();
    const auto keepByName = [&out](const sem::ResourceSignature::ParamUse &use) {
        if ((use.cls != sem::ResourceClass::Handle && use.cls != sem::ResourceClass::Foreign) ||
            use.name.empty()) {
            return;
        }
        const auto same = std::find_if(
            out.ambient.begin(),
            out.ambient.end(),
            [&](const sem::ResourceSignature::AmbientUse &other) {
                return other.name == use.name;
            });
        if (same == out.ambient.end()) {
            out.ambient.push_back(
                sem::ResourceSignature::AmbientUse{.name = use.name, .mode = use.mode});
            return;
        }
        same->mode = sem::uniteAccess(same->mode, use.mode);
    };
    for (const sem::ResourceSignature::ParamUse &use : clause.params) {
        const size_t index = use.index;
        if (index < withCount) {
            if (withGone[index]) {
                keepByName(use);
                continue;
            }
            sem::ResourceSignature::ParamUse moved = use;
            moved.index = static_cast<uint8_t>(survivingBefore(withGone, index));
            out.params.push_back(moved);
            continue;
        }
        const size_t norm = index - withCount;
        if (norm >= normCount) {
            out.params.push_back(use); // an index past the signature: not this one to renumber
            continue;
        }
        if (normGone[norm]) {
            keepByName(use);
            continue;
        }
        sem::ResourceSignature::ParamUse moved = use;
        moved.index = static_cast<uint8_t>(survivingWith + survivingBefore(normGone, norm));
        out.params.push_back(moved);
    }
    for (uint8_t capture : clause.captures) {
        if (capture < closureGone.size() && closureGone[capture]) {
            continue; // the captured value is a constant of the specialized graph now
        }
        out.captures.push_back(
            capture < closureGone.size()
                ? static_cast<uint8_t>(survivingBefore(closureGone, capture))
                : capture);
    }
    // The clause is compared memberwise and its mangled form reads the entries in order, so the
    // order a parameter's entries take is part of what the clause is: the one order is the one
    // `ResourceSignature::params` documents -- index, then class, then name. A parameter that
    // carries a place and what the place holds sits here with two entries of one index.
    std::sort(out.params.begin(), out.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    std::sort(out.ambient.begin(), out.ambient.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    std::sort(out.captures.begin(), out.captures.end());
    out.captures.erase(std::unique(out.captures.begin(), out.captures.end()), out.captures.end());
    return out;
}

/// The same declaration with that clause: one interned signature, the parameters the base graph
/// stated and nothing else changed. The parameter list is copied as it stands rather than rebuilt
/// from the ports: what a binding erases here is the shape the caller matches arguments against,
/// which is another question than the promise this rewrites.
void setRenumberedClause(GraphDraft &draft, const sem::ResourceSignature &clause) {
    const auto *type = draft.funcType();
    if (type == nullptr || clause == type->resources()) {
        return;
    }
    camel::core::type::FunctionTypeFactory factory;
    const bool named = type->hasArgNames();
    factory.setHasCompileInfo(named);
    factory.setResources(clause);
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        const std::string name = named ? std::string(type->argNameAt(i)) : std::string();
        if (type->hasWithRest() && i + 1 == type->withTypesCount()) {
            factory.addWithRest(name, type->withRestType());
        } else if (type->withIsConstasAt(i)) {
            factory.addWithConstasArg(name, type->withTypeAt(i));
        } else {
            factory.addWithArg(
                name,
                type->withTypeAt(i),
                type->withIsVarAt(i),
                type->withNeedsCompileTimeAt(i));
        }
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        const std::string name =
            named ? std::string(type->argNameAt(type->withTypesCount() + i)) : std::string();
        if (type->hasRest() && i + 1 == type->normTypesCount()) {
            factory.addRestArg(name, type->restPack());
        } else if (type->normIsConstasAt(i)) {
            factory.addConstasArg(name, type->normTypeAt(i));
        } else {
            factory.addNormArg(name, type->normTypeAt(i), type->normIsVarAt(i));
        }
    }
    factory.setExitType(type->hasExitType() ? type->exitType() : camel::core::type::Type::Void());
    draft.setFuncType(factory.build());
}

GCGraph *specializeGraphWithBindings(
    RuntimeGraphDraftSession &session, const GCGraph *baseGraph,
    std::span<const DraftFormalBinding> bindings, std::string_view tag, size_t nonce) {
    if (!baseGraph || bindings.empty()) {
        return const_cast<GCGraph *>(baseGraph);
    }

    // A call written against a copy is answered on the root the copy stands for. The copy's
    // bindings and the call's are merged, and the root with that merged set is the key the table is
    // asked, and the graph a miss is made from: a copy is the root with a set of formals erased,
    // whichever call made it, so the copy of a copy is the same graph under another name -- one
    // graph per round over one request instead of the reuse the table promises
    // (design principles 7.11: an instance the ring already has is reused).
    const GCGraph *root = baseGraph;
    std::vector<RuntimeSpecializationBindingKey> accumulated{};
    bool onCopy = false;
    if (const ProgramSpecializationKey *origin = session.specializationOriginOf(baseGraph->id())) {
        const GCGraph *rootGraph = session.work().graph(origin->baseGraph);
        // A lift is not a formal the root states: it turns a capture into a port, so a copy whose
        // entry names one was not made by erasing formals from the root, and the root cannot be
        // rebuilt from that entry. Such a copy is specialized from itself, the way it always was.
        const bool erasuresOnly = std::ranges::none_of(
            origin->bindings,
            [](const RuntimeSpecializationBindingKey &binding) {
                return binding.kind == RuntimeSpecializationBindingKind::Lift;
            });
        // The root states the formals the entry's positions count. An entry whose root no longer
        // states one of them names a graph this session cannot rebuild from, and the call is
        // specialized the way it was before there was an entry at all.
        const bool reachable = erasuresOnly && rootGraph != nullptr &&
                               std::ranges::all_of(
                                   origin->bindings,
                                   [rootGraph](const RuntimeSpecializationBindingKey &binding) {
                                       return formalNodeOfGraph(
                                                  *rootGraph,
                                                  toFormalKind(binding.kind),
                                                  binding.index) != kInvalidNodeRef;
                                   });
        if (reachable) {
            root        = rootGraph;
            accumulated = origin->bindings;
            onCopy      = true;
        }
    }
    // A binding collected at a call names a position among the callee's own formals, and the callee
    // here is the copy: the same node is the root's formal at a position the copy's erasures moved.
    // The key counts the root's formals, so each position is translated to the root's.
    std::vector<RuntimeSpecializationBindingKey> incoming =
        makeRuntimeSpecializationKey(baseGraph, bindings).bindings;
    if (onCopy) {
        for (RuntimeSpecializationBindingKey &binding : incoming) {
            const FormalKind kind    = toFormalKind(binding.kind);
            const gc_node_ref_t node = formalNodeOfGraph(*baseGraph, kind, binding.index);
            const std::optional<size_t> rootIndex =
                node == kInvalidNodeRef ? std::nullopt : formalIndexInGraph(*root, kind, node);
            if (!rootIndex.has_value()) {
                // The copy and the root it is supposed to derive from do not state the same node:
                // the entry names a graph this session cannot rebuild from, so the call is
                // specialized from the graph it names, as it was before there was an entry.
                root        = baseGraph;
                accumulated = {};
                onCopy      = false;
                break;
            }
            binding.index = *rootIndex;
        }
    }
    std::vector<RuntimeSpecializationBindingKey> merged =
        mergeBindingKeys(accumulated, std::move(incoming));
    // The copy has to state the formals this call still passes, one for one: the call drops an
    // argument for every formal its own bindings erase, and gets back the callee's ports minus
    // exactly those. Rebuilding from the root is only the same copy when the entry it is rebuilt
    // from erases the formals the callee it names does: an entry one erasure short states another
    // signature than the call was written against, and the call would be handed the copy's next
    // formals' arguments (a string where the copy's first parameter expects an int, which the
    // commit reads as a broken graph). Such a call is specialized from the graph it names, as it
    // was before there was an entry at all.
    if (onCopy) {
        const auto callGone = [&bindings](FormalKind kind) {
            return std::ranges::count_if(bindings, [kind](const DraftFormalBinding &binding) {
                return binding.bindsValue() && binding.kind == kind;
            });
        };
        const auto keyGone = [&merged](RuntimeSpecializationBindingKind kind) {
            return std::ranges::count_if(
                merged,
                [kind](const RuntimeSpecializationBindingKey &binding) {
                    return binding.kind == kind && binding.value != NullSlot;
                });
        };
        const bool sameNorm =
            root->normPorts().size() - keyGone(RuntimeSpecializationBindingKind::Norm) ==
            baseGraph->normPorts().size() - callGone(FormalKind::Norm);
        const bool sameWith =
            root->withPorts().size() - keyGone(RuntimeSpecializationBindingKind::With) ==
            baseGraph->withPorts().size() - callGone(FormalKind::With);
        const bool sameClosure = root->closureNodes().size() -
                                     keyGone(RuntimeSpecializationBindingKind::Closure) -
                                     keyGone(RuntimeSpecializationBindingKind::Lift) ==
                                 baseGraph->closureNodes().size() - callGone(FormalKind::Closure);
        if (!sameNorm || !sameWith || !sameClosure) {
            root        = baseGraph;
            accumulated = {};
            onCopy      = false;
            merged      = makeRuntimeSpecializationKey(baseGraph, bindings).bindings;
        }
    }
    if (onCopy && merged == accumulated) {
        // The call names no formal the copy does not already carry: the copy is that binding set.
        return const_cast<GCGraph *>(baseGraph);
    }

    RuntimeSpecializationKey cacheKey{
        .baseGraph = const_cast<GCGraph *>(root),
        .bindings  = merged,
    };
    if (GCGraph *cached = session.findSpecialization(cacheKey)) {
        return cached;
    }

    // The bindings as the copy states them: a value the table remembers is a slot and a type, and
    // the formal it erases is the root's port at the position the key names. Positions past a
    // binding the same call erased together are the root's own, so they are read off the root and
    // not off a graph the bindings already changed.
    std::vector<DraftFormalBinding> applied;
    applied.reserve(merged.size());
    for (const RuntimeSpecializationBindingKey &binding : merged) {
        DraftFormalBinding formal{
            .kind         = toFormalKind(binding.kind),
            .index        = binding.index,
            .formalNodeId = formalNodeOfGraph(*root, toFormalKind(binding.kind), binding.index),
        };
        ASSERT(
            formal.formalNodeId != kInvalidNodeRef,
            "A specialization key names a formal its root does not state.");
        if (binding.value == NullSlot && binding.runtimeFlags == kTypeBindingFlag) {
            formal.refinedType = binding.type;
        } else {
            formal.staticValue = DraftStaticValue{
                .value        = binding.value,
                .type         = binding.type,
                .runtimeFlags = binding.runtimeFlags,
            };
        }
        applied.push_back(formal);
    }

    auto draft        = GraphDraft::decode(session.work(), root);
    bool refinesTypes = false;
    for (const DraftFormalBinding &binding : applied) {
        const gc_node_ref_t formalDraftId = draft->draftIdOfSourceRef(binding.formalNodeId);
        ASSERT(
            formalDraftId != kInvalidNodeRef,
            "Specialization lost the formal-node mapping while decoding the callee graph.");
        if (!binding.bindsValue()) {
            draft->setNodeDataType(formalDraftId, binding.refinedType);
            refinesTypes = true;
            continue;
        }
        // The binding names a value the caller's static slot holds: the copy takes a count of
        // its own.
        const gc_node_ref_t staticNodeId = draft->materializeBorrowedStaticValue(
            binding.staticValue.value,
            binding.staticValue.type,
            binding.staticValue.runtimeFlags);
        draft->replaceAllValueUses(formalDraftId, staticNodeId);
        eraseFormalFromDraft(*draft, binding.kind, formalDraftId);
    }
    if (refinesTypes) {
        (void)reinferDraftTypes(*draft);
    }
    // The declaration the copy publishes has to be the one the copy can keep: the formals the
    // bindings erased are gone, so every position the clause numbers after one of them moves down
    // (`renumberClauseAfterBindings`). It goes after the re-inference above because that keeps the
    // clause it finds and rewrites the parameter types; the clause set here is the one the copy
    // encodes.
    if (const auto *baseType = root->funcType(); baseType != nullptr) {
        setRenumberedClause(
            *draft,
            renumberClauseAfterBindings(
                baseType->resources(),
                baseType->withTypesCount(),
                baseType->normTypesCount(),
                root->closureNodes().size(),
                applied));
    }
    auto *specialized = encodeSpecializedGraph(session, *draft, root, tag, nonce);
    session.rememberSpecialization(std::move(cacheKey), specialized);
    return specialized;
}

} // namespace

void bindFunctionCall(
    GraphTransaction &transaction, const Function *function,
    std::span<camel::core::type::Type *const> normTypes,
    std::span<camel::core::type::Type *const> closureTypes, bool closureAlreadyBound) {
    // The graph is the transaction's: this helper edits it through the one handle.
    auto &draft = transaction.edit();
    ASSERT(function != nullptr, "bindFunctionCall requires a function.");
    if (const Tuple *closure = function->tuple()) {
        const auto *tupleType = function->tupleType();
        const std::vector<gc_node_ref_t> nodes(
            draft.closureNodes().begin(),
            draft.closureNodes().end());
        ASSERT(
            closureAlreadyBound ? nodes.empty()
                                : (tupleType != nullptr && tupleType->size() == nodes.size()),
            "Function closure size does not match its graph's closure layout.");
        if (!closureAlreadyBound) {
            for (size_t i = 0; i < nodes.size(); ++i) {
                // The function value keeps its closure's count; the copy's slot takes its own.
                const gc_node_ref_t value = draft.materializeBorrowedStaticValue(
                    closure->get<slot_t>(i),
                    i < closureTypes.size() && closureTypes[i] ? closureTypes[i]
                                                               : tupleType->typeAt(i),
                    0);
                draft.replaceAllValueUses(nodes[i], value);
                eraseFormalFromDraft(draft, FormalKind::Closure, nodes[i]);
            }
        }
    }
    const std::vector<gc_node_ref_t> ports(draft.normPorts().begin(), draft.normPorts().end());
    ASSERT(ports.size() == normTypes.size(), "bindFunctionCall received the wrong argument count.");
    for (size_t i = 0; i < ports.size(); ++i) {
        if (normTypes[i]) {
            draft.setNodeDataType(ports[i], normTypes[i]);
        }
    }
    (void)reinferDraftTypes(draft);
}

namespace {

GCGraph *specializeClosureBoundGraph(
    RuntimeGraphDraftSession &session, const Function *function, size_t nonce) {
    auto *targetGraph = functionGraph(session, function);
    if (targetGraph == nullptr) {
        return nullptr;
    }
    const Tuple *closure = function->tuple();
    if (!closure) {
        return targetGraph;
    }

    const auto *tupleType = function->tupleType();
    ASSERT(tupleType != nullptr, "Runtime Function closure specialization requires a tuple type.");
    ASSERT(
        tupleType->size() == targetGraph->closureNodes().size(),
        "Runtime Function closure size does not match the callee graph closure layout.");
    if (tupleType->size() == 0) {
        return targetGraph;
    }

    std::vector<DraftFormalBinding> bindings;
    bindings.reserve(tupleType->size());
    const size_t firstClosure = targetGraph->normPorts().size() + targetGraph->withPorts().size();
    for (size_t i = 0; i < tupleType->size(); ++i) {
        bindings.push_back(
            DraftFormalBinding{
                .kind         = FormalKind::Closure,
                .index        = firstClosure + i,
                .formalNodeId = targetGraph->closureNodes()[i],
                .staticValue =
                    DraftStaticValue{
                        .value        = closure->get<slot_t>(i),
                        .type         = tupleType->typeAt(i),
                        .runtimeFlags = 0,
                    },
            });
    }
    return specializeGraphWithBindings(session, targetGraph, bindings, "closure", nonce);
}

void bindPortValueUses(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t portNodeId,
    gc_node_ref_t actualInputId) {
    auto &draft = transaction.edit();
    if (portNodeId == kInvalidNodeRef || actualInputId == kInvalidNodeRef) {
        return;
    }
    // Ports are parameter placeholders. After cloning into the owner draft,
    // all observable value uses must flow from the real caller operand instead.
    draft.replaceAllValueUses(portNodeId, actualInputId);
    // So must the waits. A node of the body may wait on a parameter without reading it, and
    // erasing the port would drop that edge, and with it the only thing that ordered such a node
    // after the argument.
    const std::vector<gc_node_ref_t> waiting(
        draft.syncUsersOf(portNodeId).begin(),
        draft.syncUsersOf(portNodeId).end());
    for (gc_node_ref_t user : waiting) {
        appendWait(transaction, actualInputId, user);
    }
}

gc_node_ref_t remapFormalNodeToActual(
    gc_node_ref_t nodeId, const DraftGraphCloneResult &cloned, const GCGraph *calleeGraph,
    const GraphTransaction *calleeTransaction, std::span<const gc_node_ref_t> boundActualInputs) {
    const auto formalNodes = calleeTransaction
                                 ? orderedClonedDirectCallFormalNodes(cloned, *calleeTransaction)
                                 : orderedClonedDirectCallFormalNodes(cloned, calleeGraph);
    for (size_t actualIndex = 0; actualIndex < formalNodes.size(); ++actualIndex) {
        if (formalNodes[actualIndex].second == nodeId) {
            ASSERT(
                actualIndex < boundActualInputs.size(),
                "Runtime inline formal-node remap overflow.");
            return boundActualInputs[actualIndex];
        }
    }
    return nodeId;
}

gc_node_ref_t resolveValueCandidate(
    const GraphTransaction &transaction, gc_node_ref_t candidate,
    std::span<const gc_node_ref_t> boundActualInputs) {
    const auto &draft = transaction.graph();
    if (candidate == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }

    const auto *header = draft.header(candidate);
    if (!header) {
        return kInvalidNodeRef;
    }

    if (draft.view().kindOf(candidate) == camel::graph::NodeKind::Gate &&
        std::find(boundActualInputs.begin(), boundActualInputs.end(), candidate) !=
            boundActualInputs.end()) {
        return header->dataIndex != 0 ? candidate : kInvalidNodeRef;
    }

    const gc_node_ref_t resolved = draft.resolveForwardedValueRef(candidate);
    if (resolved == kInvalidNodeRef) {
        return kInvalidNodeRef;
    }

    const auto *resolvedHeader = draft.header(resolved);
    if (!resolvedHeader || resolvedHeader->dataIndex == 0) {
        return kInvalidNodeRef;
    }
    return resolved;
}

/// The same question as `resolveValueCandidate`, asked through the callee's formals.
///
/// A body that executes nothing -- a lift of a captured value, a function that hands its parameter
/// back -- answers through a GATE whose input is one of the callee's formals. The splice binds a
/// formal to its argument and then erases the formal node (`bindPortValueUses` rewrote every use,
/// and this gate is the only reader left), so by the time the answer is read the node the gate
/// forwards from is gone: `resolveForwardedValueRef` stops at a dead id and the splice returns as
/// if the call had never been examined: such calls are named by nothing. What the
/// gate forwarded is the argument the formal was bound to, so the dead id is mapped back through
/// the formal list and the walk goes on from there.
gc_node_ref_t resolveValueCandidateThroughFormals(
    const GraphTransaction &transaction, gc_node_ref_t candidate,
    const DraftGraphCloneResult &cloned, const GCGraph *calleeGraph,
    const GraphTransaction *calleeTransaction, std::span<const gc_node_ref_t> boundActualInputs) {
    const auto &draft     = transaction.graph();
    gc_node_ref_t current = candidate;
    // A gate chain is as long as the draft's nodes and a formal is erased once, so the bound is a
    // guard against a draft that names itself rather than a limit a program reaches.
    for (size_t step = 0; step < 32; ++step) {
        if (current == kInvalidNodeRef) {
            return kInvalidNodeRef;
        }
        const DraftNodeHeader *header = draft.header(current);
        if (header == nullptr) {
            // A node the splice erased: it is a formal, and its value is the argument.
            current = remapFormalNodeToActual(
                current,
                cloned,
                calleeGraph,
                calleeTransaction,
                boundActualInputs);
            continue;
        }
        if (header->kind == GCNodeKind::Gate && !draft.hasWaits(current)) {
            const auto inputs = draft.normInputsOf(current);
            if (inputs.empty()) {
                return header->dataIndex != 0 ? current : kInvalidNodeRef;
            }
            current = inputs.front();
            continue;
        }
        if (candidate == current) {
            // Not a forwarded value: the ordinary reading has already answered this one.
            return kInvalidNodeRef;
        }
        return header->dataIndex != 0 ? current : kInvalidNodeRef;
    }
    return kInvalidNodeRef;
}

/// The value a nested control region hands to the region around it: the region's owner -- the EACH,
/// LOOP or PICK node, which runs there and reads its own parts' results (`branch_arms.cpp`, the
/// exemption that lets a control region's owner read what it owns). A callee whose answer is
/// computed inside a repetition answers that repetition's value; handing the node inside it to a
/// reader in the region around it would make code that runs only while the repetition does look
/// like something the caller always has, and the commit refuses the graph by that name.
///
/// A value in the region the call is in, or in a region around it, already runs whenever the caller
/// does and is returned unchanged: a body's value read inside an arm is not below the arm. The two
/// ways the walk can stop are different facts and are answered differently: an answer in the body
/// is one this cannot place from a call deeper in an arm (the call keeps its shape), while a
/// control region whose owner is gone is a region table the draft's own rules do not build
/// (`retireRegion` and `dissolveRegionsOf` clear the owner and mark the region Dead, and
/// `controlRegionOf` never answers a Dead one), so it is reported instead of being read as "cannot
/// inline".
struct RegionExit {
    /// The node the caller may read, or `kInvalidNodeRef` when the answer is not one this can
    /// place.
    gc_node_ref_t node = kInvalidNodeRef;
    /// The control region that stopped the walk when the table is broken, `0` when it is sound: a
    /// region id is never 0 for a control region (0 is the body).
    uint32_t broken = 0;
    /// The owner that region records, for the report: `kInvalidNodeRef` when the chain was longer
    /// than the table instead (a region cannot own a chain of regions longer than the table).
    gc_node_ref_t brokenOwner = kInvalidNodeRef;
};

RegionExit exitThroughNestedControlRegions(
    const GraphDraft &draft, gc_node_ref_t value, uint32_t intoControl) {
    gc_node_ref_t current = value;
    // The walk climbs one control region per step and each one names the node it belongs to, so the
    // chain is at most as long as the draft's region table. The bound is that length and not a
    // number of hops a program may exceed: a program nests as deep as the parser allows
    // (`parser_impl.h`, `kMaxDepth`), and a cap below that would answer "this call cannot be
    // inlined" for a program whose answer is simply deep.
    const size_t bound = draft.regionCount();
    for (size_t steps = 0; current != kInvalidNodeRef; ++steps) {
        const uint32_t here = controlRegionOf(draft, current);
        if (here == intoControl || draft.regionWithin(here, intoControl)) {
            return RegionExit{current, 0, kInvalidNodeRef};
        }
        if (here == 0) {
            // The answer is in the body and the call is not: nothing of the callee's runs inside
            // the region the caller reads it in, so the call keeps its shape.
            return RegionExit{};
        }
        if (steps >= bound) {
            // Longer than the table it climbs: the owner chain names a region twice over.
            return RegionExit{kInvalidNodeRef, here, kInvalidNodeRef};
        }
        const GCRegion &region = draft.region(here);
        if (!isControlRegionKind(region.kind) || region.owner == kInvalidNodeRef) {
            return RegionExit{kInvalidNodeRef, here, region.owner};
        }
        current = region.owner;
    }
    return RegionExit{};
}

RegionExit resolveInlineValueExit(
    const GraphTransaction &transaction, const DraftGraphCloneResult &cloned,
    const GCGraph *calleeGraph, const GraphTransaction *calleeTransaction,
    std::span<const gc_node_ref_t> boundActualInputs, uint32_t intoControl,
    bool bodyExecutesNothing) {
    std::array<gc_node_ref_t, 3> candidates{
        cloned.returnNode,
        cloned.outputNode,
        cloned.exitNode,
    };
    for (gc_node_ref_t current : candidates) {
        if (current == kInvalidNodeRef) {
            continue;
        }
        current = remapFormalNodeToActual(
            current,
            cloned,
            calleeGraph,
            calleeTransaction,
            boundActualInputs);
        if (gc_node_ref_t resolved = resolveValueCandidate(transaction, current, boundActualInputs);
            resolved != kInvalidNodeRef) {
            // The answer is the caller's, so it is read where the caller is: a value the callee
            // computed inside a repetition leaves through that repetition's owner. A broken region
            // table stops the whole answer here rather than moving on to the next candidate: the
            // three candidates are the same body's answer, and a table that cannot place one cannot
            // place the others.
            const RegionExit exit =
                exitThroughNestedControlRegions(transaction.graph(), resolved, intoControl);
            if (exit.broken != 0) {
                return exit;
            }
            if (exit.node != kInvalidNodeRef) {
                return exit;
            }
        } else if (bodyExecutesNothing) {
            // A body that executes nothing hands its answer back through a GATE whose input is a
            // formal the splice has already bound and erased: read it through the formals, or the
            // call is left as a call with nothing said about why.
            if (gc_node_ref_t resolved = resolveValueCandidateThroughFormals(
                    transaction,
                    current,
                    cloned,
                    calleeGraph,
                    calleeTransaction,
                    boundActualInputs);
                resolved != kInvalidNodeRef) {
                const RegionExit exit =
                    exitThroughNestedControlRegions(transaction.graph(), resolved, intoControl);
                if (exit.broken != 0) {
                    return exit;
                }
                if (exit.node != kInvalidNodeRef) {
                    return exit;
                }
            }
        }
    }
    return RegionExit{};
}

RegionExit resolveInlineCtrlExit(
    const GraphTransaction &transaction, const DraftGraphCloneResult &cloned,
    const GCGraph *calleeGraph, const GraphTransaction *calleeTransaction,
    std::span<const gc_node_ref_t> boundActualInputs, uint32_t intoControl) {
    const auto &draft     = transaction.graph();
    gc_node_ref_t current = cloned.exitNode != kInvalidNodeRef     ? cloned.exitNode
                            : cloned.returnNode != kInvalidNodeRef ? cloned.returnNode
                                                                   : cloned.outputNode;
    while (current != kInvalidNodeRef) {
        current = remapFormalNodeToActual(
            current,
            cloned,
            calleeGraph,
            calleeTransaction,
            boundActualInputs);
        if (!draft.alive(current)) {
            return RegionExit{};
        }
        // The completion the caller waits on is the caller's as well: a body that finishes inside a
        // repetition finishes when that repetition does, and the node the region around it waits on
        // is the repetition's owner.
        return exitThroughNestedControlRegions(draft, current, intoControl);
    }
    return RegionExit{};
}

} // namespace

namespace {

/// The one call-specialization path (the public entries below are its two shapes). `preBound` states
/// values the caller already knows for formals the collection leaves dynamic -- a value a *bound
/// function value* carries -- and every other formal is collected from the call itself.
bool specializeFuncCallInDraft(
    RuntimeGraphDraftSession &session, GraphTransaction &transaction, gc_node_ref_t funcNodeId,
    bool functionValuesOnly, std::span<const DraftFormalBinding> preBound) {
    auto &draft                       = transaction.edit();
    const DraftNodeHeader *funcHeader = draft.header(funcNodeId);
    if (!funcHeader || funcHeader->kind != GCNodeKind::Func) {
        return false;
    }
    GCGraph *const calleeGraph = draft.calleeGraphOf(funcNodeId);
    if (!calleeGraph) {
        return false;
    }

    std::vector<DraftFormalBinding> bindings =
        collectDirectFuncSpecializations(transaction, funcNodeId, calleeGraph, functionValuesOnly);
    // The values the caller states for a formal the collection left dynamic: a bound function value
    // carries them as its closure, and the callee reads them through its capture ports. The
    // collection keeps every GC-traced actual dynamic because a *shared* call's argument may be an
    // object another name also sees; a value the function value itself carries is not shared that
    // way -- it is the functor's `this`, one for every call of it, which is the closure binding's
    // own case. The copy writes the carrier the value already is (`materializeStaticValue` keeps
    // the same object), so nothing is copied and no identity is broken. One binding per formal; the
    // collected one wins where both name a position.
    for (const DraftFormalBinding &bound : preBound) {
        if (!bound.bindsValue()) {
            continue;
        }
        const bool stated = std::ranges::any_of(bindings, [&bound](const DraftFormalBinding &b) {
            return b.kind == bound.kind && b.index == bound.index;
        });
        if (!stated) {
            bindings.push_back(bound);
        }
    }
    CAMEL_LOG_INFO_S(
        "DraftOpt",
        "Specialize FUNC node {} callee='{}' bindings={}.",
        funcNodeId,
        calleeGraph->name(),
        bindings.size());
    if (bindings.empty()) {
        return false;
    }

    // The recursive call inside a type instance of the function it names asks for an instance
    // whose parameters are the ones that instance already states: the one it is in. Nothing is
    // bound by the copy, so the types the instance states have to accept the arguments;
    // when they do not, the call still specializes.
    const GraphId instanceRoot = draft.typeSpecializationRoot();
    if (std::ranges::none_of(
            bindings,
            [](const DraftFormalBinding &b) { return b.bindsValue(); }) &&
        isValid(instanceRoot) && instanceRoot == calleeGraph->id()) {
        std::vector<gc_node_ref_t> ports(draft.normPorts().begin(), draft.normPorts().end());
        const auto withPorts = draft.withPorts();
        ports.insert(ports.end(), withPorts.begin(), withPorts.end());
        const auto closurePorts = draft.closureNodes();
        ports.insert(ports.end(), closurePorts.begin(), closurePorts.end());
        const std::vector<gc_node_ref_t> actuals = orderedFuncActualInputs(transaction, funcNodeId);
        bool accepts                             = ports.size() == actuals.size();
        for (size_t i = 0; accepts && i < ports.size(); ++i) {
            const DraftNodeHeader *port   = draft.header(ports[i]);
            const DraftNodeHeader *actual = draft.header(actuals[i]);
            accepts                       = port && actual && port->dataType && actual->dataType &&
                                            port->dataType->assignableFrom(actual->dataType);
        }
        if (accepts) {
            draft.setCalleeGraph(funcNodeId, draft.id());
            return true;
        }
    }

    // Type-only specialization on a call cycle has no shape bound. A call inside an
    // instance of the function it names reuses that instance (above), and a call whose key
    // differs is the polymorphic case, which widens to `?`; what is left here is a runaway
    // guard, and passing it means the specialization did not reach a fixed point. That is a
    // compiler error naming the function: a fixed eight-copy count would keep the
    // current callee instead, which silently truncates the shape.
    const bool boundedTypeSpecialization =
        std::ranges::none_of(
            bindings,
            [](const DraftFormalBinding &b) { return b.bindsValue(); }) &&
        onCallCycle(*draft.program(), calleeGraph);
    if (boundedTypeSpecialization &&
        !session.findSpecialization(makeRuntimeSpecializationKey(calleeGraph, bindings))) {
        const GraphId root = isValid(calleeGraph->typeSpecializationRoot())
                                 ? calleeGraph->typeSpecializationRoot()
                                 : calleeGraph->id();
        if (session.typeSpecializationCount(root) >= kTypeSpecializationFixedPointGuard) {
            CAMEL_LOG_INFO_S(
                "DraftOpt",
                "FUNC node {} cannot specialize '{}': '{}' has {} type specializations.",
                funcNodeId,
                calleeGraph->name(),
                toText(root),
                kTypeSpecializationFixedPointGuard);
            throw std::runtime_error(
                std::format(
                    "the type specialization of '{}' did not reach a fixed point: {} instances, "
                    "each "
                    "with a key the one before it did not have",
                    calleeGraph->name(),
                    kTypeSpecializationFixedPointGuard));
        }
        session.noteTypeSpecialization(root);
    }

    auto *specializedGraph = specializeGraphWithBindings(
        session,
        calleeGraph,
        bindings,
        boundedTypeSpecialization ? kTypeSpecializationTag : std::string_view("spec"),
        session.nextSpecializationNonce());
    ASSERT(specializedGraph != nullptr, "Direct FUNC specialization produced a null graph.");

    const auto orderRun = draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Order);
    const auto syncRun  = draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Sync);
    DraftNodeInit init  = snapshotNodeInit(draft, funcNodeId, orderRun, syncRun);
    std::vector<gc_node_ref_t> normInputs(
        draft.normInputsOf(funcNodeId).begin(),
        draft.normInputsOf(funcNodeId).end());
    std::vector<gc_node_ref_t> withInputs(
        draft.withInputsOf(funcNodeId).begin(),
        draft.withInputsOf(funcNodeId).end());

    const size_t normCount = calleeGraph->normPorts().size();
    std::vector<gc_node_ref_t> boundActuals; // arguments the call no longer passes
    for (auto it = bindings.rbegin(); it != bindings.rend(); ++it) {
        if (!it->bindsValue()) {
            continue; // the argument is still passed, to a parameter of a more precise type
        }
        if (it->kind == FormalKind::Norm) {
            boundActuals.push_back(normInputs[it->index]);
            normInputs.erase(normInputs.begin() + static_cast<std::ptrdiff_t>(it->index));
            continue;
        }
        const size_t withIndex = it->index - normCount;
        if (withIndex < withInputs.size()) {
            boundActuals.push_back(withInputs[withIndex]);
            withInputs.erase(withInputs.begin() + static_cast<std::ptrdiff_t>(withIndex));
        }
    }

    GCFuncRef newBody{.ref = draft.payloadGraphIndexOf(specializedGraph->id())};
    std::array<std::byte, sizeof(GCFuncRef)> newPayload{};
    std::memcpy(newPayload.data(), &newBody, sizeof(newBody));
    init.payload     = std::span<const std::byte>(newPayload.data(), newPayload.size());
    init.normInputs  = normInputs;
    init.withInputs  = withInputs;
    const auto *type = specializedGraph->funcType();
    if (type != nullptr) {
        camel::core::type::Type *value = type->hasExitType() ? type->loweredExitType() : nullptr;
        if (value != nullptr) {
            init.dataType = value;
        }
    }
    draft.rewriteNode(funcNodeId, init);

    // A bound argument may have been a constant seen through a GATE that waits (the result of an
    // inlined sync call: its value is static, but reading it ordered this call after the
    // callee's effects). The call no longer reads it, so it waits on that GATE instead;
    // otherwise everything the GATE waited on would no longer reach the exit and never run.
    for (gc_node_ref_t actual : boundActuals) {
        for (gc_node_ref_t current = actual; current != kInvalidNodeRef;) {
            const DraftNodeHeader *header = draft.header(current);
            if (!header) {
                break;
            }
            if (!draft.waitInputsOf(current).empty()) {
                appendWait(transaction, current, funcNodeId);
                break;
            }
            if (draft.view().kindOf(current) != camel::graph::NodeKind::Gate) {
                break;
            }
            // A gate answers through the kernel.
            current = forwardedInputOf(draft, current);
        }
    }
    return true;
}

} // namespace

GCGraph *specializeClosureBoundGraphInDraft(
    RuntimeGraphDraftSession &session, const Function *function, size_t nonce) {
    GCGraph *graph = function != nullptr ? function->graph() : nullptr;
    if (graph == nullptr) {
        return nullptr;
    }
    const Tuple *closure = function->tuple();
    // A value carries captures when it holds a closure tuple; one that does not is rewritten in
    // the graph it names, its version moving with the same signature. A value that carries them is
    // rewritten as a new graph: `specializeClosureBoundGraph` binds each capture port to the
    // value its slot holds and asserts the graph states one port per slot
    // (`GraphDraft::closureType`).
    if (closure == nullptr || closure->size() == 0) {
        return graph;
    }
    return specializeClosureBoundGraph(session, function, nonce);
}

bool specializeDirectFuncInDraft(
    RuntimeGraphDraftSession &session, GraphTransaction &transaction, gc_node_ref_t funcNodeId,
    bool functionValuesOnly) {
    return specializeFuncCallInDraft(session, transaction, funcNodeId, functionValuesOnly, {});
}

bool specializeBoundFuncCallInDraft(
    RuntimeGraphDraftSession &session, GraphTransaction &transaction, gc_node_ref_t funcNodeId,
    const Function *function) {
    // Only a value the function value carries makes a call specializable this way: the closure it
    // holds, which the callee reads through a declared `with` parameter (`f<w>`) or a capture port.
    // The argument has to be one of this graph's captured values (`GraphDraft::closureNodes`), read
    // through any gate -- or, in the version of the graph a rewrite edits, the constant that value
    // was bound to (`carriedClosureValueOf`): the version holds the closure as constants, and a
    // call that hands one on is still the functor's `this`, not an object another name sees.
    if (function == nullptr || function->tuple() == nullptr || function->tupleType() == nullptr) {
        return false;
    }
    auto &draft                       = transaction.edit();
    const DraftNodeHeader *funcHeader = draft.header(funcNodeId);
    if (!funcHeader || funcHeader->kind != GCNodeKind::Func) {
        return false;
    }
    GCGraph *const calleeGraph = draft.calleeGraphOf(funcNodeId);
    if (calleeGraph == nullptr) {
        return false;
    }
    const std::span<const gc_node_ref_t> closure = draft.closureNodes();
    const std::vector<gc_node_ref_t> actuals = orderedFuncActualInputs(transaction, funcNodeId);
    const auto formals                       = orderedDirectCallFormalNodes(calleeGraph);
    if (actuals.size() != formals.size()) {
        return false;
    }
    const Tuple *tuple                          = function->tuple();
    const auto *tupleType                       = function->tupleType();
    std::vector<DraftFormalBinding> binder;
    for (size_t i = 0; i < formals.size(); ++i) {
        if (formals[i].first != FormalKind::With && formals[i].first != FormalKind::Closure) {
            continue;
        }
        const gc_node_ref_t actual = ungated(draft, actuals[i]);
        const auto found           = std::ranges::find(closure, actual);
        if (found != closure.end()) {
            const size_t slot = static_cast<size_t>(found - closure.begin());
            if (slot >= tuple->size() || slot >= tupleType->size()) {
                continue;
            }
            binder.push_back(
                DraftFormalBinding{
                    .kind         = formals[i].first,
                    .index        = i,
                    .formalNodeId = formals[i].second,
                    .staticValue =
                        DraftStaticValue{
                            .value        = tuple->get<slot_t>(slot),
                            .type         = tupleType->typeAt(slot),
                            .runtimeFlags = 0,
                        },
                });
            continue;
        }
        if (!closure.empty()) {
            continue;
        }
        const DraftStaticValue carried = carriedClosureValueOf(draft, actual, tuple, tupleType);
        if (!carried.valid()) {
            continue;
        }
        binder.push_back(
            DraftFormalBinding{
                .kind         = formals[i].first,
                .index        = i,
                .formalNodeId = formals[i].second,
                .staticValue  = carried,
            });
    }
    if (binder.empty()) {
        return false;
    }
    return specializeFuncCallInDraft(session, transaction, funcNodeId, false, binder);
}

gc_node_ref_t resolveTupleProjection(const GraphDraft &draft, gc_node_ref_t id) {
    while (true) {
        const auto read = camel::runtime::memberReadOf(draft, id);
        if (!read || read->kind != MemberKind::TupleIndex) {
            return id;
        }
        const auto fill = camel::runtime::fillPayloadOf(draft, read->value);
        if (!fill || fill->fillKind != GCFillKind::Tuple) {
            return id;
        }
        if (isWrittenInPlace(draft, read->value)) {
            // The tuple is passed to a `var` parameter: what the projection reads is up to
            // the callee, not what was filled here.
            return id;
        }
        const auto it = std::find(
            fill->slots.begin(),
            fill->slots.end(),
            static_cast<gc_slot_idx_t>(read->place));
        if (it == fill->slots.end() ||
            static_cast<size_t>(it - fill->slots.begin()) >= fill->values.size()) {
            return id; // the element comes from the template
        }
        id = fill->values[static_cast<size_t>(it - fill->slots.begin())];
    }
}

/// A CALL rewritten into a direct FUNC no longer reads its callee value. When that value carried
/// ordering (in sync code the callee is gated after the previous statement), the FUNC keeps it
/// as a wait, so the statements before still run first. A callee that waits on nothing (a
/// constant, a closure built from values) carries no ordering.
///
/// The test is `waitInputsOf` (the node's sync predecessors, `GraphDraft::waitInputsOf`), so it
/// answers "this value has something to wait for". A sync predecessor makes the value a chain
/// statement: a sync edge may only end on one (`graph_edges.cpp`, `canEndSyncEdge` asks
/// `graph::is_chain_statement` first, and the failure it guards is "ends on a node that is not a
/// statement"). A statement with no predecessor is not caught, deliberately: a chain head has
/// nothing before it to wait for, and a call or a closure is a statement by its kind
/// (`is_chain_statement`, `graph.cpp`). What such a node stood in is moved to the FUNC with
/// `snapshotNodeInit` (`draft_inline.cpp`), which carries the order and sync inputs across because
/// a rewrite that drops them loses where the node stood -- the comment on that function is the
/// place that says so.
///
/// So this is not a hand-written copy of a predicate a pass asks (`may_be_rearranged`,
/// `isValueOnly`, `is_chain_statement`), and it is deliberately not replaced by
/// `is_chain_statement`: that question also answers for a call or a closure that is a statement by
/// its kind and has no predecessor, which must not keep ordering for ordering's sake; this keeps
/// only a wait the callee actually carries.
///
/// Unmeasured: a callee whose value comes from a call that itself waits on nothing. Such a call is
/// a statement by its kind, the test above answers "no order to keep", and whether that call's
/// running still has to be kept has not been read -- it is not claimed here either way. The
/// instruments that would read it: a pass order that devirtualizes a call without inlining the
/// FUNC away; a program whose callee value is neither erased nor gated; or a probe on the test
/// that prints whether `waitInputsOf(callee)` is empty and what kind the callee is.
void keepCalleeOrdering(
    camel::runtime::GraphTransaction &transaction, gc_node_ref_t funcNodeId, gc_node_ref_t callee) {
    auto &draft                   = transaction.edit();
    const DraftNodeHeader *header = draft.header(callee);
    if (!header || draft.waitInputsOf(callee).empty()) {
        return;
    }
    appendWait(transaction, callee, funcNodeId);
}

namespace {

/// `base` with its closure nodes turned into trailing norm ports, in closure order (lambda
/// lifting): calling it with the captures as extra arguments equals calling the closure.
GCGraph *liftClosureGraph(RuntimeGraphDraftSession &session, GCGraph *base, size_t nonce) {
    RuntimeSpecializationKey key{
        .baseGraph = base,
        .bindings  = {RuntimeSpecializationBindingKey{
            .kind = RuntimeSpecializationBindingKind::Lift}},
    };
    if (GCGraph *cached = session.findSpecialization(key)) {
        return cached;
    }
    auto draft                            = GraphDraft::decode(session.work(), base);
    camel::core::type::FunctionType *type = draft->funcType();
    if (!type) {
        return nullptr;
    }
    camel::core::type::param_vec_t withTypes, normTypes;
    for (size_t i = 0; i < type->withTypesCount(); ++i) {
        withTypes.emplace_back(type->withTypeAt(i), type->withIsVarAt(i));
    }
    for (size_t i = 0; i < type->normTypesCount(); ++i) {
        normTypes.emplace_back(type->normTypeAt(i), type->normIsVarAt(i));
    }
    const std::vector<gc_node_ref_t> captures(
        draft->closureNodes().begin(),
        draft->closureNodes().end());
    for (gc_node_ref_t capture : captures) {
        draft->removeClosureNode(capture);
        draft->appendNormPort(capture);
        normTypes.emplace_back(draft->header(capture)->dataType, false);
    }
    draft->setFuncType(
        camel::core::type::FunctionType::create(withTypes, normTypes, type->exitType()));
    auto *lifted = encodeSpecializedGraph(session, *draft, base, "lift", nonce);
    session.rememberSpecialization(std::move(key), lifted);
    return lifted;
}

} // namespace

namespace {

/// A CALL of a closure built by BIND in this graph becomes a direct FUNC of the lifted graph.
bool devirtualizeClosureCallInDraft(
    RuntimeGraphDraftSession &session, camel::runtime::GraphTransaction &transaction,
    gc_node_ref_t callNodeId, gc_node_ref_t bindNodeId) {
    auto &draft   = transaction.edit();
    GCGraph *base = draft.calleeGraphOf(bindNodeId);
    if (!base) {
        return false;
    }
    // Every capture must be bound here, in the order of the target's closure tuple.
    const auto values = draft.withInputsOf(bindNodeId);
    const size_t n    = base->closureNodes().size();
    if (values.size() != n) {
        return false;
    }
    std::vector<gc_node_ref_t> captures(values.begin(), values.end());
    const auto withInputs = draft.withInputsOf(callNodeId);
    if (base->withPorts().size() != withInputs.size() - 1) {
        return false;
    }
    auto *lifted = liftClosureGraph(session, base, session.nextLiftNonce());
    if (!lifted) {
        return false;
    }

    const auto orderRun = draft.view().predecessors(callNodeId, camel::graph::EdgeKind::Order);
    const auto syncRun  = draft.view().predecessors(callNodeId, camel::graph::EdgeKind::Sync);
    DraftNodeInit init  = snapshotNodeInit(draft, callNodeId, orderRun, syncRun);
    std::vector<gc_node_ref_t> normInputs(
        draft.normInputsOf(callNodeId).begin(),
        draft.normInputsOf(callNodeId).end());
    normInputs.insert(normInputs.end(), captures.begin(), captures.end());
    const std::vector<gc_node_ref_t> directWith(withInputs.begin() + 1, withInputs.end());
    GCFuncRef funcBody{.ref = draft.payloadGraphIndexOf(lifted->id())};
    std::array<std::byte, sizeof(GCFuncRef)> payload{};
    std::memcpy(payload.data(), &funcBody, sizeof(funcBody));
    init.kind                       = GCNodeKind::Func;
    init.payload                    = std::span<const std::byte>(payload.data(), payload.size());
    init.normInputs                 = normInputs;
    init.withInputs                 = directWith;
    const gc_node_ref_t calleeInput = withInputs.front();
    draft.rewriteNode(callNodeId, init);
    keepCalleeOrdering(transaction, callNodeId, calleeInput);
    CAMEL_LOG_INFO_S(
        "DraftOpt",
        "Devirtualized closure CALL node {} to direct FUNC '{}'.",
        callNodeId,
        lifted->name());
    return true;
}

/// True when `from` runs after `target`, over every kind of edge the cycle check follows (value,
/// `with`, control, sync and order alike: docs/design/graph-model/model.cn.md, 5.2
/// rule 1). Names the statement a call is written after among the arguments it reads.
bool waitsOnAnyEdge(const GraphDraft &draft, gc_node_ref_t from, gc_node_ref_t target) {
    return draft.waitsOn(from, target);
}

/// A region owner has no computation of its own to order. An incoming wait is written on the owner;
/// the code in its arms or parts is reached through its control region, not by an edge into it.
/// An `Each` is one of these (`draft_regions.cpp` reads a node's regions for `Loop` and `Each`
/// alike): a spliced EACH keeps the wait itself, and an EACH treated as an ordinary node of the
/// body took an order edge the region owner must not take -- the comprehension inside an inlined
/// function then reached the runtime unplanned (`loop_frame.h` refused the iteration space). Which
/// kinds own regions is the kind table's answer, read through `ownsControlRegions` (`graph.h`).

/// Whether the draft declares `id` a port: one of the graph's own parameters (`normPorts`,
/// `withPorts`), one of the values it captures (`closureNodes`), or a form port of a region
/// (`regionPortsOf`). A `PORT` the draft declares none of is a carrier of nothing -- no descent
/// gives it a value, and no reader of it can be given one.
bool declaredPort(const GraphDraft &draft, gc_node_ref_t id) {
    const auto names = [id](std::span<const gc_node_ref_t> ports) {
        return std::find(ports.begin(), ports.end(), id) != ports.end();
    };
    if (names(draft.normPorts()) || names(draft.withPorts()) || names(draft.closureNodes())) {
        return true;
    }
    for (uint32_t r = 0; r < draft.regionCount(); ++r) {
        if (names(draft.regionPortsOf(r))) {
            return true;
        }
    }
    return false;
}

/// The nodes a spliced body's order edges have to cover (docs/design/evaluation/evaluation.cn.md
/// 4): the effect and may-fault nodes of the body, i.e. exactly the ones the model does not let a
/// pass arrange freely (design principles 3.4). The same predicate is what an order edge may sit on
/// at all, so the seal check cannot refuse an edge this writes (4.6).
bool splicedBodyNeedsOrder(const GraphTransaction &transaction, gc_node_ref_t id) {
    const auto &draft             = transaction.graph();
    const DraftNodeHeader *header = draft.header(id);
    if (header == nullptr || header->kind == GCNodeKind::Dead || ownsControlRegions(header->kind)) {
        return false;
    }
    return !camel::facts::nodeIsFreelyArrangeable(draft, id);
}

/// The node that takes the call's place in the chain of its block
/// (docs/design/evaluation/evaluation.cn.md 4): the body's result, when the splice made it and
/// nothing has written it into a chain yet. A node the caller brought in (a forwarded argument, a
/// constant) is not the splice's to make one statement of the caller's block, and a node the body's
/// own chain already ends in keeps that place -- an order edge or a sync edge moved onto it would
/// fork the chain. Either way the GATE over the value carries the place instead, and it is the
/// splice's own node.
gc_node_ref_t spliceChainAnchor(
    GraphTransaction &transaction, size_t slotsBefore, gc_node_ref_t value, uint32_t region,
    camel::core::type::Type *callValueType) {
    auto &draft = transaction.edit();
    // A value that holds no place yet stands for the block's value as it is, when it can hold one:
    // a GATE the splice wrote for the value (the bridge gate of a body that carries nothing)
    // already waits for what the call waited for, and a statement the body's own chain ends in
    // keeps its place. A pure value node is not one: the splice's own reach waits may give it a
    // sync predecessor, and a node that is not a statement can start a sync edge only while it has
    // none (`canStartSyncEdge`, src/kernel/runtime/graph_edges.cpp). The GATE over the value
    // carries the place instead.
    const DraftNodeHeader *valueHeader = draft.header(value);
    const bool holdsPlace   = valueHeader != nullptr && (valueHeader->kind == GCNodeKind::Gate ||
                                                         isChainStatement(draft, value));
    const bool holdsNoPlace = draft.syncUsersOf(value).empty() &&
                              (!draft.hasWaits(value) ||
                               (valueHeader != nullptr && valueHeader->kind == GCNodeKind::Gate));
    if (holdsPlace && value >= static_cast<gc_node_ref_t>(slotsBefore) && draft.alive(value) &&
        holdsNoPlace) {
        return value;
    }
    // The gate stands for the call's value where the block reads it, so it carries the type the
    // call declared; a value the body returns in a form of its own (a stream value handed back as
    // the closure it is) keeps the declaration's type at the position that reads it. The body's
    // node type is only what stands in when the declaration states none.
    const DraftNodeInit gateInit{
        .dataIndex  = valueHeader ? valueHeader->dataIndex : static_cast<gc_slot_idx_t>(0),
        .dataType   = callValueType != nullptr ? callValueType
                                               : (valueHeader ? valueHeader->dataType : nullptr),
        .kind       = GCNodeKind::Gate,
        .region     = region,
        .normInputs = std::span<const gc_node_ref_t>(&value, 1),
    };
    return draft.addNode(gateInit);
}

/// 5.7's extra constraint, written beside the splice: the chain the call stood in runs
/// `before -> body -> after`, and *beside* that the body's effect and may-fault nodes are ordered
/// after the statements written before the call and before the ones written after it. `before`
/// carries the predecessors the call waited for and the ones that fed it with a value -- an access
/// among the latter is ordered too, because once the call is gone its data edge is what said it
/// came first (`orderPreds` at the call site says why). An order edge only orders -- it makes
/// nothing run, and it crosses a function boundary without claiming the body's statements are
/// statements of the caller's block -- which is why the splice needs it for a body that carries no
/// chain of its own, and keeps it for one that does.
///
/// The statement the call waited on is more than ordered: the body's effects wait on it
/// (evaluation 4). Walking back along sync edges from each effect, may-fault node and
/// region-owning node of the body's own level must reach the statement before the call; only a
/// node whose walk reaches nothing is waited on directly. `addSpliceChainReach` writes that wait,
/// once the chain the body brought stands in the block: the chain carries its statements at its
/// head, a read through the write it waits on, and a chain-place GATE -- where a named value
/// stands in the block's chain -- takes the wait when nothing waits for it. What is inside a
/// region of its own -- an arm, a loop part, or a block written as a statement -- is left to that
/// region's rules: the PICK or LOOP takes the incoming wait itself, a block's chain is its own,
/// and no sync edge reaches into such a region from outside (5.2, the Pick/Loop layout, and
/// `graph_edges.cpp`'s "joins two blocks"); an ordering crosses a block, as the builder's own
/// ordering does (4.6). The "own level" of a node is its statement block
/// (`statementRegionOf`/`sameSyncBlock`), not the control region around it: a `Block` region
/// lies inside one control region and is still a sync block of its own.
void addSpliceOrderEdges(
    GraphTransaction &transaction, size_t slotsBefore, gc_node_ref_t callNode,
    const std::vector<gc_node_ref_t> &waitedOn, const std::vector<gc_node_ref_t> &before,
    const std::vector<gc_node_ref_t> &after) {
    auto &draft = transaction.edit();
    if (before.empty() && after.empty()) {
        return;
    }
    const uint32_t blockRegion = controlRegionOf(draft, callNode);
    const auto isBodyLevel = [&](gc_node_ref_t id) {
        return id >= static_cast<gc_node_ref_t>(slotsBefore) && draft.alive(id) &&
               controlRegionOf(draft, id) == blockRegion;
    };
    // The nodes of the body's own level whose sync waits have to reach the statement the call
    // waited on: the effects, the may-fault nodes and the region-owning nodes (a PICK or LOOP
    // takes the incoming wait itself), and a chain-place GATE, which is where a named value stands
    // in the block's chain. A node of an arm or a loop part is not one of them: its region's rules
    // place it.
    std::vector<gc_node_ref_t> waiting;
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || !isBodyLevel(id)) {
            continue;
        }
        // The same question `ownsControlRegions` answers, asked of a live node: one list, so that a
        // kind that gains a region (EACH did) cannot be in one copy and missing from the other.
        if (ownsControlRegions(header->kind) || splicedBodyNeedsOrder(transaction, id) ||
            (header->kind == GCNodeKind::Gate && occupiesChainPlace(draft, id))) {
            waiting.push_back(id);
        }
    }
    // The statement the call waited on in its `sync` block: the chain's previous statement. A call
    // is a statement, so it waits on one other statement at most; the first of the frontier that
    // stands in the call's own statement block is that one. The wait itself is written by
    // `addSpliceChainReach` once the chain the body brought stands in the block; here the statement
    // is only left out of the order edges below, which the wait makes beside it.
    gc_node_ref_t chainPred = kInvalidNodeRef;
    for (gc_node_ref_t pred : waitedOn) {
        if (pred != kInvalidNodeRef && draft.alive(pred) && sameSyncBlock(draft, pred, callNode)) {
            chainPred = pred;
            break;
        }
    }
    for (gc_node_ref_t id : waiting) {
        const DraftNodeHeader *header = draft.header(id);
        const bool ownsRegion         = ownsControlRegions(header->kind);
        if (!ownsRegion && !splicedBodyNeedsOrder(transaction, id)) {
            continue; // a chain-place GATE stands where its value is named, and nowhere else
        }
        for (gc_node_ref_t pred : before) {
            if (pred == id || pred == chainPred || !draft.alive(pred) ||
                controlRegionOf(draft, pred) != blockRegion) {
                continue;
            }
            draft.appendOrderDependency(id, pred);
        }
        for (gc_node_ref_t user : after) {
            const gc_node_ref_t exit = id;
            if (exit != user && draft.alive(exit) && draft.alive(user) &&
                splicedBodyNeedsOrder(transaction, user) &&
                controlRegionOf(draft, user) == blockRegion) {
                draft.appendOrderDependency(user, exit);
            }
        }
    }
}

/// The wait the splice owes the body's own level (evaluation 4, the sentence above): every
/// effect, may-fault node and region-owning node of that level, and a chain-place GATE, reaches
/// the statement before the call walking back along sync edges; one that does not is waited on
/// directly. The body's own level is the call's *statement block* (`sameSyncBlock`), not the
/// control region around it: a `Block` region -- a block written as a statement -- lies inside
/// one control region, and its chain is its own (graph_edges.cpp, `controlBlockOf`). A node
/// inside one belongs to that block's rules, and a sync edge written into it from the caller's
/// chain would join two blocks. Asked once the chain the body brought stands in the block
/// (`appendChainStatement` over the body's head, or the chain anchor taking the call's place),
/// because that chain is what carries the body's statements to the statement before the call:
/// asked any earlier, a statement of the chain would look reached by nothing and one with a
/// predecessor of its own could take no wait at all (docs/design/graph-model/model.cn.md 5.3, a
/// statement waits on one other). A node that already waits on something and still does not reach
/// the chain takes no second wait: it keeps the wait it has, and an order edge beside the chain
/// says what it no longer waits for.
void addSpliceChainReach(
    GraphTransaction &transaction, size_t slotsBefore, gc_node_ref_t callNode,
    const std::vector<gc_node_ref_t> &waitedOn, gc_node_ref_t bodyHead) {
    auto &draft             = transaction.edit();
    gc_node_ref_t chainPred = kInvalidNodeRef;
    for (gc_node_ref_t pred : waitedOn) {
        if (pred != kInvalidNodeRef && draft.alive(pred) && sameSyncBlock(draft, pred, callNode)) {
            chainPred = pred;
            break;
        }
    }
    if (chainPred == kInvalidNodeRef) {
        return;
    }
    std::vector<gc_node_ref_t> waiting;
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || !draft.alive(id) || !sameSyncBlock(draft, id, callNode)) {
            continue;
        }
        if (ownsControlRegions(header->kind) || splicedBodyNeedsOrder(transaction, id) ||
            (header->kind == GCNodeKind::Gate && occupiesChainPlace(draft, id))) {
            waiting.push_back(id);
        }
    }
    std::unordered_set<gc_node_ref_t> reached{chainPred};
    const auto reachesChain = [&](gc_node_ref_t id) {
        const std::vector<gc_node_ref_t> row =
            draft.view().predecessors(id, camel::graph::EdgeKind::Sync);
        std::vector<gc_node_ref_t> work(row.begin(), row.end());
        std::unordered_set<gc_node_ref_t> seen;
        while (!work.empty()) {
            const gc_node_ref_t at = work.back();
            work.pop_back();
            if (reached.contains(at)) {
                return true;
            }
            if (!draft.alive(at) || !seen.insert(at).second) {
                continue;
            }
            for (gc_node_ref_t pred : draft.view().predecessors(at, camel::graph::EdgeKind::Sync)) {
                work.push_back(pred);
            }
        }
        return false;
    };
    // A walk may end on a node of `waiting` that waits on nothing yet and is waited on below; a
    // round that resolved it makes the walk of what waits on it reach too, so the rounds repeat
    // until none is gained. A node this round connects is done: the wait it took is its reach.
    bool grew = true;
    gc_node_ref_t soleContinuation = kInvalidNodeRef;
    size_t continuationRoots       = 0;
    bool headContinues             = false;
    const bool headHoldsPlace =
        bodyHead != kInvalidNodeRef && draft.alive(bodyHead) &&
        (draft.header(bodyHead) == nullptr || draft.header(bodyHead)->kind == GCNodeKind::Gate ||
         draft.chainPrevOf(bodyHead) != kInvalidNodeRef);
    while (grew) {
        grew = false;
        for (gc_node_ref_t id : waiting) {
            if (reached.contains(id) || reachesChain(id)) {
                if (reached.insert(id).second) {
                    grew = true;
                }
                continue;
            }
            const DraftNodeHeader *header = draft.header(id);
            if (header == nullptr || !draft.alive(id)) {
                continue;
            }
            if (header->kind == GCNodeKind::Gate) {
                draft.appendInput(DraftEdgeKind::Sync, id, chainPred);
                reached.insert(id);
                grew = true;
            } else if (draft.view().predecessors(id, camel::graph::EdgeKind::Sync).empty()) {
                // The inlined body's effects may each wait on the statement before the call: that
                // edge is a wait, not a place, and several of them may follow one statement
                // (docs/design/graph-model/model.cn.md 5.2). Their places are the body's own chain.
                draft.appendInput(DraftEdgeKind::Sync, id, chainPred);
                // The body's chain head takes the statement before the call as its place when its
                // chain goes on from it; the body's other effects keep only the wait. When the
                // head is not among these roots, a single root that continues the body's chain
                // takes the place instead; two of them would make one statement followed by two,
                // which is no chain. The recorded place is what carries the head through a fold
                // that removes the node it was chained after: reading only the sync edge there
                // lost the head's place and left the body's effects unordered with the caller's
                // next statement.
                const DraftNodeHeader *rootHeader = draft.header(id);
                bool continuesChain               = false;
                if (rootHeader != nullptr && rootHeader->kind != GCNodeKind::Gate &&
                    isChainStatement(draft, id) && draft.chainPrevOf(id) == kInvalidNodeRef) {
                    for (gc_node_ref_t user : draft.syncUsersOf(id)) {
                        const DraftNodeHeader *userHeader = draft.header(user);
                        if (userHeader == nullptr || !draft.alive(user)) {
                            continue;
                        }
                        if (userHeader->kind == GCNodeKind::Gate ||
                            draft.isChainFollowerOf(id, user) ||
                            syncWaitOf(draft, id, user) == SyncWaitKind::None) {
                            continuesChain = true;
                            break;
                        }
                    }
                }
                if (continuesChain) {
                    if (id == bodyHead) {
                        headContinues = true;
                    } else {
                        ++continuationRoots;
                        if (continuationRoots == 1) {
                            soleContinuation = id;
                        }
                    }
                }
                reached.insert(id);
                grew = true;
            }
        }
    }
    if (headContinues) {
        draft.setChainPrev(bodyHead, chainPred);
    } else if (
        !headHoldsPlace && continuationRoots == 1 && soleContinuation != kInvalidNodeRef &&
        draft.alive(soleContinuation) && draft.chainPrevOf(soleContinuation) == kInvalidNodeRef) {
        draft.setChainPrev(soleContinuation, chainPred);
    }
    // What is left waits on something else and could take no second wait: the wait it has stays,
    // and the order edge says it stands after the statement before the call as well. A GATE waits
    // through sync edges only, so it is not ordered.
    for (gc_node_ref_t id : waiting) {
        if (reached.contains(id) || reachesChain(id)) {
            continue;
        }
        const DraftNodeHeader *header = draft.header(id);
        if (header != nullptr && draft.alive(id) && header->kind != GCNodeKind::Gate) {
            draft.appendOrderDependency(id, chainPred);
        }
    }
}

} // namespace

bool devirtualizeStaticCallInDraft(
    RuntimeGraphDraftSession &session, GraphTransaction &transaction, gc_node_ref_t callNodeId,
    bool unwrapGatedCallee) {
    auto &draft                       = transaction.edit();
    const DraftNodeHeader *callHeader = draft.header(callNodeId);
    if (!callHeader || callHeader->kind != GCNodeKind::Call) {
        return false;
    }

    const auto withInputs = draft.withInputsOf(callNodeId);
    if (withInputs.empty()) {
        CAMEL_LOG_INFO_S(
            "DraftOpt",
            "Devirtualize CALL node {} skipped: no callee input.",
            callNodeId);
        return false;
    }

    gc_node_ref_t calleeRef = withInputs.front();
    if (unwrapGatedCallee) {
        // A gate orders the callee value without changing it (sync code gates a callee after
        // the previous statement); look through it. keepCalleeOrdering keeps a wait for the gate
        // on the rewritten FUNC, so statement ordering is preserved.
        // The step is camel::runtime::forwardedInputOf (camel/runtime/graph.h): a gate carries
        // its first ordinary input, then its first context input, not
        // ack() -- the last wait. Nothing to follow keeps the gate where it is.
        while (true) {
            const DraftNodeHeader *gateHeader = draft.header(calleeRef);
            if (!gateHeader || gateHeader->kind != GCNodeKind::Gate) {
                break;
            }
            const gc_node_ref_t forwarded = forwardedInputOf(draft, calleeRef);
            if (forwarded == kInvalidNodeRef) {
                break;
            }
            calleeRef = forwarded;
        }
    }

    const gc_node_ref_t callee = resolveTupleProjection(draft, calleeRef);
    if (const auto *calleeHeader = draft.header(callee);
        calleeHeader && calleeHeader->kind == GCNodeKind::Bind) {
        return devirtualizeClosureCallInDraft(session, transaction, callNodeId, callee);
    }

    DraftStaticValue calleeStatic = tryResolveStaticValue(draft, calleeRef);
    if (!calleeStatic.valid() || !calleeStatic.type ||
        calleeStatic.type->code() != camel::core::type::TypeCode::Function) {
        CAMEL_LOG_INFO_S(
            "DraftOpt",
            "Devirtualize CALL node {} skipped: callee is not a static Function.",
            callNodeId);
        return false;
    }

    ::Function *function = camel::core::rtdata::fromSlot<::Function *>(calleeStatic.value);
    if (!function || !function->graph()) {
        CAMEL_LOG_INFO_S(
            "DraftOpt",
            "Devirtualize CALL node {} skipped: Function carrier has no runtime graph.",
            callNodeId);
        return false;
    }

    auto *targetGraph =
        specializeClosureBoundGraph(session, function, session.nextSpecializationNonce());
    if (!targetGraph) {
        return false;
    }

    const size_t directWithCount = withInputs.size() - 1;
    if (targetGraph->withPorts().size() != directWithCount) {
        CAMEL_LOG_INFO_S(
            "DraftOpt",
            "Devirtualize CALL node {} skipped: target with-arity {} != call with-arity {}.",
            callNodeId,
            targetGraph->withPorts().size(),
            directWithCount);
        return false;
    }
    if (!targetGraph->closureNodes().empty()) {
        CAMEL_LOG_INFO_S(
            "DraftOpt",
            "Devirtualize CALL node {} skipped: specialized target still has {} closure nodes.",
            callNodeId,
            targetGraph->closureNodes().size());
        return false;
    }

    const auto orderRun = draft.view().predecessors(callNodeId, camel::graph::EdgeKind::Order);
    const auto syncRun  = draft.view().predecessors(callNodeId, camel::graph::EdgeKind::Sync);
    DraftNodeInit init  = snapshotNodeInit(draft, callNodeId, orderRun, syncRun);
    GCFuncRef funcBody{.ref = draft.payloadGraphIndexOf(targetGraph->id())};
    std::array<std::byte, sizeof(GCFuncRef)> newPayload{};
    std::memcpy(newPayload.data(), &funcBody, sizeof(funcBody));
    init.kind    = GCNodeKind::Func;
    init.payload = std::span<const std::byte>(newPayload.data(), newPayload.size());
    const std::vector<gc_node_ref_t> directWith(withInputs.begin() + 1, withInputs.end());
    const gc_node_ref_t calleeInput = withInputs.front();
    init.withInputs                 = directWith;
    draft.rewriteNode(callNodeId, init);
    keepCalleeOrdering(transaction, callNodeId, calleeInput);
    CAMEL_LOG_INFO_S(
        "DraftOpt",
        "Devirtualized CALL node {} to direct FUNC '{}'.",
        callNodeId,
        targetGraph->name());
    return true;
}

/// A statement of a block follows one other statement of it at most, and is followed by one: a
/// block's statements are one chain (docs/design/graph-model/model.cn.md 5.3). A chain that forks
/// is therefore not a chain, yet a splice can leave one: it reads the end of the body's chain while
/// the body's own calls are still to be spliced, so the statement written after the call is written
/// after a statement that gains a follower later, when the code the call stands for is spliced in
/// turn. The place is resolved again here, after the code is in -- reading which statement ends the
/// chain that grows from the one it was written after, rather than the snapshot the splice took.
void resolvePlaceForks(GraphDraft &draft) {
    const auto isStatement = [&](gc_node_ref_t n) { return occupiesChainPlace(draft, n); };
    const auto inBlock     = [&](gc_node_ref_t a, gc_node_ref_t b) {
        return sameSyncBlock(draft, a, b);
    };
    // A GATE waits for any number of nodes, so the gates that wait behind a statement are not
    // statements that follow it: only a node that takes the place after it is a follower.
    const auto isFollower = [&](gc_node_ref_t n) {
        const DraftNodeHeader *h = draft.header(n);
        return occupiesChainPlace(draft, n) && h != nullptr && h->kind != GCNodeKind::Gate;
    };
    // Does `from` wait on `target`, directly or through any edge kind? The place is moved only
    // where the answer is no: a statement's place may not be one that waits on the statement itself
    // (the graph would lie on a cycle of inputs). The answer is exact (`GraphDraft::waitsOn`).
    //
    // Every kind of input is walked, the order ones included. An order edge is as real an ordering
    // as a sync one (docs/design/evaluation/evaluation.cn.md 2), and the check the frozen graph
    // gets walks it beside them (graph_edges.cpp, `findCycle`: "every edge kind takes part, the
    // sync and order ones included"). Walking four of the five kinds is not a narrowing that stays
    // safe: a chain end whose only way back to the statement runs along an order edge -- the edge a
    // write to a `var` leaves on the read before it, the edge a spliced body leaves on the
    // statement after the call -- looked free when it was not. A case in the tree is the program
    // that showed it: the move closed a cycle through the chain end's order input, and the seal
    // then reported a cycle of inputs -- the wrong defect, at the wrong node -- where the truth was
    // that the statement has no place in that chain, and refusing the move leaves a graph the pass
    // runs.
    const auto waitsOn = [&](gc_node_ref_t from, gc_node_ref_t target) {
        return draft.waitsOn(from, target);
    };
    for (gc_node_ref_t gate = 0; gate < draft.nodeSlotCount(); ++gate) {
        const DraftNodeHeader *header = draft.header(gate);
        if (header == nullptr || draft.view().kindOf(gate) != camel::graph::NodeKind::Gate ||
            draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).size() != 1 ||
            !draft.syncUsersOf(gate).empty() || !draft.chainReachesBlockValue(gate)) {
            continue;
        }
        const gc_node_ref_t pred =
            draft.view().predecessors(gate, camel::graph::EdgeKind::Sync).front();
        std::vector<gc_node_ref_t> statements;
        for (gc_node_ref_t user : draft.syncUsersOf(pred)) {
            // The statement that follows `pred` is the chain link. A read that waits on its write
            // (resources.cn.md 7) and an effect of an inlined body waiting on the statement before
            // the call (docs/design/evaluation/evaluation.cn.md 4) are not followers and do not
            // make the chain fork: one reading says so, `readsWaitOnWrite`, and the chain place the
            // node already has is asked beside it for the edge that is both a place and a wait.
            if (user != gate && isStatement(user) && inBlock(user, pred) &&
                draft.isChainFollowerOf(pred, user)) {
                statements.push_back(user);
            }
        }
        if (statements.size() != 1) {
            continue;
        }
        if (waitsOn(statements.front(), gate)) {
            // The one that follows reads what the gate hands on, so it stands after the gate: the
            // gate keeps the place it holds and it follows the gate, which keeps it in the chain
            // without writing a place that waits on itself. A gate that follows is a join and keeps
            // the other statements it waits for.
            const DraftNodeHeader *followerHeader = draft.header(statements.front());
            if (followerHeader != nullptr && followerHeader->kind == GCNodeKind::Gate) {
                const auto gateWaits =
                    draft.view().predecessors(statements.front(), camel::graph::EdgeKind::Sync);
                if (std::ranges::find(gateWaits, gate) == gateWaits.end()) {
                    draft.appendInput(DraftEdgeKind::Sync, statements.front(), gate);
                }
            } else {
                const gc_node_ref_t after[1] = {gate};
                draft.setChainInputs(statements.front(), after);
            }
            continue;
        }
        const gc_node_ref_t only[1] = {statements.front()};
        draft.setSyncInputs(gate, only);
    }
    // Every statement of a block that follows a statement a second statement of the block follows.
    std::vector<gc_node_ref_t> forked;
    for (gc_node_ref_t n = 0; n < draft.nodeSlotCount(); ++n) {
        if (!isStatement(n)) {
            continue;
        }
        // Every statement of a block follows one statement: its chain link. A sync predecessor
        // beside that one is a wait on a write, not a place the chain could fork from.
        const std::vector<gc_node_ref_t> place = draft.chainPredecessorsOf(n);
        if (place.size() != 1) {
            continue;
        }
        const gc_node_ref_t pred = place.front();
        if (pred == n || !isStatement(pred) || !inBlock(n, pred)) {
            continue;
        }
        size_t followers = 0;
        for (gc_node_ref_t user : draft.syncUsersOf(pred)) {
            if (user != n && isFollower(user) && inBlock(user, pred) &&
                draft.isChainFollowerOf(pred, user)) {
                ++followers;
            }
        }
        if (followers != 0) {
            forked.push_back(n);
        }
    }
    for (gc_node_ref_t n : forked) {
        const std::vector<gc_node_ref_t> place = draft.chainPredecessorsOf(n);
        if (place.size() != 1 || !draft.alive(n)) {
            continue;
        }
        const gc_node_ref_t pred = place.front();
        // The chain end that grows from `pred`, walked among the statements of its block and never
        // through `n` itself: the place moves to where the chain that the statement belonged to has
        // grown, which is where this statement's place is once the code is in.
        gc_node_ref_t tail = pred;
        std::unordered_set<gc_node_ref_t> seen{pred};
        bool moved = true;
        while (moved) {
            moved              = false;
            gc_node_ref_t next = kInvalidNodeRef;
            size_t count       = 0;
            for (gc_node_ref_t user : draft.syncUsersOf(tail)) {
                if (user == n || !isFollower(user) || !inBlock(user, pred) ||
                    !draft.isChainFollowerOf(tail, user)) {
                    continue;
                }
                ++count;
                next = user;
            }
            if (count != 1 || !seen.insert(next).second) {
                break;
            }
            tail  = next;
            moved = true;
        }
        if (tail == pred || tail == n || waitsOn(tail, n)) {
            continue;
        }
        const gc_node_ref_t only[1] = {tail};
        draft.setChainInputs(n, only);
    }
}

DraftInlineResult inlineCallableInDraft(
    GraphTransaction &transaction, gc_node_ref_t funcNodeId, const GraphTransaction *calleeDraft,
    bool asArm) {
    auto &draft = transaction.edit();
    DraftInlineResult result{.callNode = funcNodeId};
    CAMEL_LOG_INFO_S("DraftInline", "Inline splice begin for draft node {}.", funcNodeId);
    const DraftNodeHeader *funcHeader = draft.header(funcNodeId);
    // A call's value has the type its declaration states, whatever the body's own node for that
    // value says: a body that returns a stream value hands back the closure the value is, while the
    // call declared a stream. The nodes the splice writes for the call's value carry this type; a
    // stream's terminal is the body value's own, since a written `T..` narrows how the result is
    // read and does not remove the end the stream delivers.
    auto *const callValueType = funcHeader != nullptr ? funcHeader->dataType : nullptr;
    const auto callTypeOf = [&](camel::core::type::Type *valueType) -> camel::core::type::Type * {
        if (callValueType == nullptr) {
            return valueType;
        }
        auto *declared = camel::core::type::asStreamType(callValueType);
        auto *value    = camel::core::type::asStreamType(valueType);
        if (declared != nullptr && value != nullptr) {
            return camel::core::type::narrowStreamByDeclaration(declared, value);
        }
        return callValueType;
    };
    if (!funcHeader || funcHeader->kind != GCNodeKind::Func) {
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} rejected: node is missing or not FUNC.",
            funcNodeId);
        return result;
    }

    GCGraph *const calleeGraph = draft.calleeGraphOf(funcNodeId);
    if (!calleeGraph) {
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} rejected: null callee graph.",
            funcNodeId);
        return result;
    }

    // A body whose exit behavior turns faults into errors answers at its own exit, and that answer
    // belongs to the activation of that graph. Splicing the body here would leave no activation of
    // the callee: a failure raised inside it would reach this call's caller and be handled at the
    // caller's exit instead. Keeping a boundary of its own would mean building a graph for it
    // again, which is what a derived graph does; the splice is refused, and a caller that wants
    // the fault as a value writes `try` around the call.
    if (calleeGraph->exitBehavior() == GraphExitBehavior::FaultsBecomeErrors) {
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} rejected: the callee's exit turns faults into errors.",
            funcNodeId);
        return DraftInlineResult{};
    }

    const GraphTransaction *calleeTransaction = calleeDraft;
    const std::vector<gc_node_ref_t> actualInputs =
        orderedFuncActualInputs(transaction, funcNodeId);
    const auto formalNodes = calleeTransaction ? orderedDirectCallFormalNodes(*calleeTransaction)
                                               : orderedDirectCallFormalNodes(calleeGraph);
    if (actualInputs.size() != formalNodes.size()) {
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} rejected: actual/formal mismatch ({} vs {}).",
            funcNodeId,
            actualInputs.size(),
            formalNodes.size());
        return DraftInlineResult{};
    }
    const gc_node_ref_t calleeEntry =
        calleeTransaction ? calleeTransaction->graph().entryNode() : calleeGraph->entryNodeRef();
    const gc_node_ref_t calleeOutput =
        calleeTransaction ? calleeTransaction->graph().outputNode() : calleeGraph->outputNodeRef();
    if (calleeEntry == kInvalidNodeRef || calleeOutput == kInvalidNodeRef) {
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} rejected: callee entry/output is incomplete (entry={}, "
            "output={}).",
            funcNodeId,
            calleeEntry,
            calleeOutput);
        return DraftInlineResult{};
    }
    CAMEL_LOG_INFO_S(
        "DraftInline",
        "Inline splice node {} validated callee graph {:p}.",
        funcNodeId,
        static_cast<void *>(calleeGraph));

    // What the body has to wait on: the control predecessors of the call, and the statement the
    // call was written after in its `sync` block (the chain is an ordering of its own,
    // docs/design/evaluation/evaluation.cn.md 2). The bodies of the statements in it are a chain of
    // another block, so the order crosses to them as control, exactly as it does for the other
    // ordering the call carried.
    std::vector<gc_node_ref_t> ctrlPreds =
        draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Sync);
    ctrlPreds = waitFrontier(transaction, ctrlPreds);
    // What this splice asks about the call's place: the predecessors are the wait the call carries
    // today, and whether the call sat on a block's chain is a fact of its own. A structural
    // reading, written where it is read -- `EffectLivenessFacts` carries no wait field
    // (camel/runtime/effect_liveness.h says why). Read once, so that a later change moves the
    // decision below without moving the reading. Note that the wait here is the *frontier* of the
    // predecessors, not the raw control inputs: a splice waits on what is left after the frontier,
    // which is a different reading from the one the gate's bypass test takes.
    const bool callCarriesWait = !ctrlPreds.empty();
    const bool callOnAChain    = draft.hasWaits(funcNodeId);
    // The body waits where the call waited: a wait of its own, or a place on a block's chain. The
    // chain is what carries the order into the body (docs/design/graph-model/model.cn.md 5.3), so
    // it is asked as a fact of its own and not only as part of the predecessors read above.
    const bool hasExternalCtrl = callCarriesWait || callOnAChain;
    // The statement(s) written after the call in its block: the call is replaced by the body's
    // result and the chain goes on from there, so 5.7's order edges have to reach exactly the nodes
    // that followed the call. Read now, because replacing the call's uses below is what makes them
    // the body's successors.
    std::vector<gc_node_ref_t> callFollowers(
        draft.syncUsersOf(funcNodeId).begin(),
        draft.syncUsersOf(funcNodeId).end());

    // The order edges the call stood in: a read written before it is ordered before the body's
    // writes, and the reads written after it after them, as they were before the call (5.7).
    const std::vector<gc_node_ref_t> callOrderInputs =
        draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Order);
    const std::vector<gc_node_ref_t> callOrderUsers(
        draft.orderUsersOf(funcNodeId).begin(),
        draft.orderUsersOf(funcNodeId).end());
    // The values the call reads, beside the edges it stands in. A predecessor that feeds the call
    // is one the body has to wait for, because the call did -- and for an *access* among them that
    // is not only an input, it is an order: in a `sync` block the chain link is left out where the
    // statement reads the link's node as a value, and the data edge is then the only thing that
    // says the read came first (docs/design/evaluation/evaluation.cn.md 4). Read here, with the
    // other edges, because replacing the call's uses below is what makes them the body's
    // predecessors too.
    const std::vector<gc_node_ref_t> callValuePreds(
        draft.normInputsOf(funcNodeId).begin(),
        draft.normInputsOf(funcNodeId).end());

    // The body goes in a region of its own, inside the region of the call: where the code
    // came from stays recorded after the call is gone. The body of an arm of a branch is the
    // Arm region of that arm.
    const bool intoArm = asArm;
    ASSERT(
        !intoArm || (draft.nodeRegion(funcNodeId) != 0 &&
                     draft.region(draft.nodeRegion(funcNodeId)).kind == GCRegionKind::Arm),
        "The call of an arm is the node of the region of its arm.");
    const size_t slotsBefore = draft.nodeSlotCount();
    // The block the call is a statement of: 5.7's order edges reach only what the body does in it.
    // Read before the splice, because the call itself is the statement being replaced.
    const uint32_t callBlockRegion = controlRegionOf(draft, funcNodeId);
    // The call is the whole of its arm, which already has its region: the body goes into it.
    // The region records the function this code is a copy of, which is what the inline history
    // asks it (GraphDraft::inlinedCopyOf). A type specialization is that function with a
    // more precise type, and the program the next round sees makes it again, under a new id, when
    // its copy of the specialization is gone: recording the specialization's id would leave a
    // record nothing resolves, the history would not recognize the call, and a recursion would
    // be unrolled a level per round without bound. Recording the function it derives from keeps
    // the record resolvable for as long as the function is.
    const GraphId inlineSource = isValid(calleeGraph->typeSpecializationRoot())
                                     ? calleeGraph->typeSpecializationRoot()
                                     : calleeGraph->id();
    const uint32_t inlineRegion =
        intoArm
            ? draft.nodeRegion(funcNodeId)
            : draft.addInlineRegion(draft.nodeRegion(funcNodeId), inlineSource, kInvalidNodeRef);
    draft.setRegionOrigin(inlineRegion, static_cast<uint32_t>(draft.nodeOrigin(funcNodeId)));
    if (intoArm) {
        draft.setRegionInline(inlineRegion, kInvalidGraphId, kInvalidNodeRef);
    }
    DraftGraphCloneResult cloned =
        calleeTransaction ? cloneDraftGraphIntoDraft(transaction, *calleeTransaction, inlineRegion)
                          : cloneRuntimeGraphIntoDraft(transaction, calleeGraph, inlineRegion);
    if (cloned.returnNode != kInvalidNodeRef) {
        draft.setRegionResult(inlineRegion, cloned.returnNode);
    }
    // The splice is the edit that copies the body, so the corresponding old and new nodes are its
    // to record (provenance design 2, "who writes"): a value the caller now has is the value of the
    // node it was copied from. A node copied in is named by the callee's id in the record and the
    // region it lies in names the callee (`GCRegion::inlineOf`, `GCRegion::inlineName`), so the
    // pair itself needs no graph of its own. The record is the copy's, not the pass's: every caller
    // of this splice gets it, and a copy made anywhere else is that operation's to record.
    for (gc_node_ref_t sourceRef = 0; sourceRef < cloned.sourceToCloned.size(); ++sourceRef) {
        const gc_node_ref_t copied = cloned.sourceToCloned[sourceRef];
        if (copied != kInvalidNodeRef) {
            draft.noteValueMoved(sourceRef, copied);
        }
    }
    // The first id the splice itself made: everything below it is the callee's body, cloned into
    // the regions its own regions became.
    const size_t slotsAfterClone = draft.nodeSlotCount();
    CAMEL_LOG_INFO_S(
        "DraftInline",
        "Inline splice node {} cloned {} nodes from callee.",
        funcNodeId,
        cloned.clonedNodes.size());
    const std::vector<gc_node_ref_t> entryRoots =
        calleeTransaction ? collectExecutableEntryRoots(*calleeTransaction, cloned.sourceToCloned)
                          : collectExecutableEntryRoots(calleeGraph, cloned.sourceToCloned);
    CAMEL_LOG_INFO_S(
        "DraftInline",
        "Inline splice node {} collected {} executable entry roots.",
        funcNodeId,
        entryRoots.size());

    const auto clonedFormalNodes =
        calleeTransaction ? orderedClonedDirectCallFormalNodes(cloned, *calleeTransaction)
                          : orderedClonedDirectCallFormalNodes(cloned, calleeGraph);
    ASSERT(
        clonedFormalNodes.size() == formalNodes.size(),
        "Runtime inline formal-node planning diverged between source and cloned graphs.");

    // An argument the body never reads still runs. The call is where the argument is evaluated, and
    // it takes its effects with it (design principles 3.4): `h(5, println(9))` prints `9` although
    // `h` ignores its second parameter. Binding no use to the port left the actual reached by
    // nothing once the call was gone, and the effect stopped running with it (9.7). The body waits
    // on the argument instead -- on the same nodes the call's own predecessors are waited for on --
    // so the effect runs where the call stood and before the body does.
    std::vector<gc_node_ref_t> unreadArgumentEffects;
    for (size_t i = 0; i < clonedFormalNodes.size() && i < actualInputs.size(); ++i) {
        const gc_node_ref_t port = clonedFormalNodes[i].second;
        if (port == kInvalidNodeRef || !draft.normUsersOf(port).empty() ||
            !draft.withUsersOf(port).empty() || !draft.syncUsersOf(port).empty()) {
            continue;
        }
        const gc_node_ref_t actual = actualInputs[i];
        if (!draft.alive(actual) || actual == funcNodeId || !carriesOrdering(draft, actual)) {
            continue;
        }
        // Only the argument whose call was its last reader is lost: one another node reads keeps
        // running where that node is, and does not have to be pulled here as well.
        bool readOnlyHere = true;
        for (auto group :
             {draft.normUsersOf(actual), draft.withUsersOf(actual), draft.syncUsersOf(actual)}) {
            for (gc_node_ref_t user : group) {
                readOnlyHere = readOnlyHere && user == funcNodeId;
            }
        }
        if (readOnlyHere &&
            std::ranges::find(unreadArgumentEffects, actual) == unreadArgumentEffects.end()) {
            unreadArgumentEffects.push_back(actual);
        }
    }
    // What the body waits for: the call's predecessors, and the effects of arguments it never
    // read.
    std::vector<gc_node_ref_t> waitPreds = ctrlPreds;
    for (gc_node_ref_t effect : unreadArgumentEffects) {
        if (std::ranges::find(waitPreds, effect) == waitPreds.end()) {
            waitPreds.push_back(effect);
        }
    }
    const bool bodyWaits = callCarriesWait || !unreadArgumentEffects.empty();

    // With control predecessors, the body reads each argument through a GATE that waits on
    // them. The gates order nothing the entry roots below do not order already (every
    // executable node of the body runs after a root); they are kept because consumers that
    // read the graph as a value DAG (the ONNX exporter) take a gated constant for "this value
    // exists only once the branch or the statement before it has run".
    std::vector<gc_node_ref_t> boundActualInputs = actualInputs;
    std::vector<gc_node_ref_t> parameterGates;
    if (hasExternalCtrl) {
        parameterGates.reserve(actualInputs.size());
        for (size_t i = 0; i < actualInputs.size(); ++i) {
            const DraftNodeHeader *actualHeader = draft.header(actualInputs[i]);
            DraftNodeInit gateInit{
                .dataIndex = actualHeader ? actualHeader->dataIndex : static_cast<gc_slot_idx_t>(0),
                .dataType  = actualHeader ? actualHeader->dataType : nullptr,
                .kind      = GCNodeKind::Gate,
                .runtimeFlags = 0,
                .normInputs   = std::span<const gc_node_ref_t>(&actualInputs[i], 1),
            };
            const gc_node_ref_t gateId = draft.addNode(gateInit);
            parameterGates.push_back(gateId);
            boundActualInputs[i] = gateId;
        }
    }

    size_t actualIndex = 0;
    for (const auto &[kind, portId] : clonedFormalNodes) {
        (void)kind;
        const gc_node_ref_t actual = boundActualInputs[actualIndex++];
        bindPortValueUses(transaction, portId, actual);
        // An atomic block of the body that locks the parameter locks the argument now: the lock set
        // names the value to lock as one of the region's ports, so it follows the parameter as any
        // other reader does.
        for (uint32_t region = 1; region < draft.regionCount(); ++region) {
            if (draft.region(region).kind != GCRegionKind::Atomic) {
                continue;
            }
            std::vector<gc_node_ref_t> ports(
                draft.regionPortsOf(region).begin(),
                draft.regionPortsOf(region).end());
            if (std::ranges::find(ports, portId) != ports.end()) {
                std::ranges::replace(ports, portId, actual);
                draft.setRegionPorts(region, ports);
            }
        }
    }
    CAMEL_LOG_INFO_S(
        "DraftInline",
        "Inline splice node {} rebound {} formal inputs.",
        funcNodeId,
        actualIndex);

    // Callee ports are now pure placeholders. They should disappear before the
    // owner graph is re-encoded so later passes never observe cloned parameter
    // carriers as real executable nodes.
    std::unordered_set<gc_node_ref_t> erasedFormals;
    for (const auto &[kind, formalId] : clonedFormalNodes) {
        (void)kind;
        if (erasedFormals.insert(formalId).second && draft.alive(formalId)) {
            draft.eraseNode(formalId);
        }
    }
    // A port of nothing is such a placeholder too, and the formal list is not the whole of them: a
    // callee carries a port whose region a rewrite had already ended in the callee's own session --
    // the port then stands in the region around that one, in no port table at all -- and the clone
    // copies it into the region the body came into. Nothing assigns it there either, so left in the
    // caller it is a port with no value, which a translation pass can only refuse (`std::cpp`: "a
    // port of ... has no value"). A port something reads is not a placeholder: it is kept, and the
    // commit refuses the graph by name rather than handing on a value nothing writes.
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        const DraftNodeHeader *header = draft.header(id);
        if (header == nullptr || !draft.alive(id) ||
            draft.view().kindOf(id) != camel::graph::NodeKind::Port ||
            draft.nodeRegion(id) != inlineRegion) {
            continue;
        }
        if (!draft.normUsersOf(id).empty() || !draft.withUsersOf(id).empty() ||
            declaredPort(draft, id)) {
            continue;
        }
        draft.eraseNode(id);
    }

    // The entry roots take over the call's predecessors: each of them waits on the predecessors
    // itself. The roots are all there is to order: the parameter gates and the callee's recorded
    // entry node are not entry points. (Nothing of a body with no root reads them, so
    // the predecessors would end at nodes nothing follows.) A body with
    // several roots gets no SYNC node standing for the predecessors, which the model
    // deletes (docs/design/graph-model/model.cn.md 5.3): the wait is written on the roots
    // themselves.
    bool calleeHasSyncChain = false;
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        calleeHasSyncChain =
            calleeHasSyncChain ||
            (draft.alive(id) && (draft.hasWaits(id) || !draft.syncUsersOf(id).empty()));
    }
    if (!entryRoots.empty()) {
        result.ctrlEntry = entryRoots.front();
        for (gc_node_ref_t targetId : entryRoots) {
            for (gc_node_ref_t pred : waitPreds) {
                if (calleeHasSyncChain && draft.alive(pred) && draft.alive(targetId) &&
                    isChainStatement(draft, targetId) && sameSyncBlock(draft, targetId, pred) &&
                    !draft.hasWaits(targetId) &&
                    std::ranges::all_of(draft.syncUsersOf(pred), [&](gc_node_ref_t user) {
                        const DraftNodeHeader *userHeader = draft.header(user);
                        return userHeader != nullptr && userHeader->kind == GCNodeKind::Gate;
                    })) {
                    (void)draft.appendChainStatement(targetId, pred);
                } else if (splicedBodyNeedsOrder(transaction, targetId)) {
                    if (controlRegionOf(draft, targetId) == controlRegionOf(draft, pred)) {
                        (void)draft.appendOrderDependency(targetId, pred);
                    } else {
                        (void)appendWait(transaction, pred, targetId);
                    }
                }
            }
        }
    }
    // A gate waits on the predecessors themselves; never on an entry root, which may read the gate.
    for (gc_node_ref_t gateId : parameterGates) {
        for (gc_node_ref_t pred : waitPreds) {
            (void)appendWait(transaction, pred, gateId);
        }
    }

    const RegionExit valueExit = resolveInlineValueExit(
        transaction,
        cloned,
        calleeGraph,
        calleeTransaction,
        boundActualInputs,
        callBlockRegion,
        entryRoots.empty());
    GUARD(
        valueExit.broken == 0,
        std::format(
            "Runtime inline cannot leave the region table of the caller while inlining callee "
            "'{}': "
            "region {} is a control region whose owner is {}. A draft never keeps a control region "
            "whose owner is gone.",
            calleeGraph ? calleeGraph->name() : "<null>",
            valueExit.broken,
            valueExit.brokenOwner));
    result.valueExit = valueExit.node;
    if (result.valueExit == kInvalidNodeRef) {
        // The splice copied the body and found no answer to hand back: the call is left as a call,
        // and the engine is told which call and why, so a program holding many such calls still
        // reaches a report.
        result.gaveUpOnValueExit = true;
        CAMEL_LOG_INFO_S(
            "DraftInline",
            "Inline splice node {} gave up: callee '{}' cloned {} nodes, collected {} executable "
            "entry roots, and its answer is not one the caller holds.",
            funcNodeId,
            calleeGraph ? calleeGraph->name() : "<null>",
            draft.nodeSlotCount() - slotsBefore,
            entryRoots.size());
        return result;
    }
    {
        ASSERT(
            draft.header(result.valueExit) != nullptr &&
                draft.header(result.valueExit)->dataIndex != 0,
            std::format(
                "Runtime inline resolved value exit {} with slot {} in caller '{}' while "
                "inlining callee '{}'.",
                result.valueExit,
                draft.header(result.valueExit) ? draft.header(result.valueExit)->dataIndex : 0,
                "<draft>",
                calleeGraph ? calleeGraph->name() : "<null>"));
    }
    const RegionExit ctrlExit = resolveInlineCtrlExit(
        transaction,
        cloned,
        calleeGraph,
        calleeTransaction,
        boundActualInputs,
        callBlockRegion);
    GUARD(
        ctrlExit.broken == 0,
        std::format(
            "Runtime inline cannot leave the region table of the caller while inlining callee "
            "'{}': "
            "region {} is a control region whose owner is {}. A draft never keeps a control region "
            "whose owner is gone.",
            calleeGraph ? calleeGraph->name() : "<null>",
            ctrlExit.broken,
            ctrlExit.brokenOwner));
    result.ctrlExit = ctrlExit.node;
    if (result.ctrlExit == kInvalidNodeRef) {
        result.ctrlExit = result.valueExit;
    }
    // A call declared `void` gives no value even when its body gives one (`acceptsAsResult`,
    // type/composite/func.h): the value is dropped at the call. The body's own value node keeps
    // its type; retyping it to `void` would say a node computes no value while it still computes
    // one -- a multiplication typed `void` -- and a reader such as the constant folder, taking
    // the graph as written, would meet a scalar where a `void` slot takes none. The call's value
    // is an empty `void` constant instead, its completion is the body's `ctrlExit` (or the gate
    // that carries the call's own wait when the body executes nothing), and a bridge gate that
    // forwards the value forwards the empty constant with its waits unchanged.
    const DraftNodeHeader *const bodyValueHeader = draft.header(result.valueExit);
    const camel::core::type::Type *const bodyValueType =
        bodyValueHeader != nullptr ? bodyValueHeader->dataType : nullptr;
    const bool callDropsBodyValue =
        callValueType != nullptr && callValueType->code() == camel::core::type::TypeCode::Void &&
        (bodyValueType == nullptr || bodyValueType->code() != camel::core::type::TypeCode::Void);
    gc_node_ref_t droppedValue  = kInvalidNodeRef;
    const auto droppedValueNode = [&]() -> gc_node_ref_t {
        if (droppedValue == kInvalidNodeRef) {
            droppedValue = draft.materializeStaticValue(NullSlot, camel::core::type::Type::Void());
            draft.setNodeRegion(droppedValue, callBlockRegion);
        }
        return droppedValue;
    };
    bool bodyValueBridged = false;
    const bool resultIsGatedArgument =
        std::find(parameterGates.begin(), parameterGates.end(), result.valueExit) !=
            parameterGates.end() &&
        result.ctrlExit == result.valueExit;
    if (bodyWaits && entryRoots.empty() && resultIsGatedArgument) {
        // The body forwards an argument: its gate already waits on the predecessors.
        result.ctrlEntry = result.valueExit;
    } else if (bodyWaits && entryRoots.empty()) {
        // The body executes nothing: its result is a constant or one of the arguments. The
        // call still ran after its predecessors, and what waited on the call, or read its
        // value, ran after them too. A GATE on the result carries that. Without it the result
        // waits on nothing: where the call was the tail of a branch arm (placed in the arm by
        // the PICK, or by an argument computed there), the tail becomes a value outside the
        // branch, the arm is taken to have no code, and what the call's arguments run in the
        // arm belongs to no arm. The same gate carries an argument's effect when the
        // body reads none of it: the call ran it, so the value the call became waits for it.
        const gc_node_ref_t forwardedValue =
            callDropsBodyValue ? droppedValueNode() : result.valueExit;
        const DraftNodeHeader *valueHeader        = draft.header(forwardedValue);
        std::vector<gc_node_ref_t> gateWaits      = waitPreds;
        if (result.ctrlExit != result.valueExit) {
            gateWaits = appendUniqueRefs(
                std::span<const gc_node_ref_t>(gateWaits.data(), gateWaits.size()),
                std::span<const gc_node_ref_t>(&result.ctrlExit, 1));
        }
        DraftNodeInit gateInit{
            .dataIndex    = valueHeader ? valueHeader->dataIndex : static_cast<gc_slot_idx_t>(0),
            .dataType     = callTypeOf(valueHeader ? valueHeader->dataType : nullptr),
            .kind         = GCNodeKind::Gate,
            .runtimeFlags = 0,
            .normInputs   = std::span<const gc_node_ref_t>(&forwardedValue, 1),
        };
        const gc_node_ref_t bridgeGate = draft.addNode(gateInit);
        draft.setNodeRegion(bridgeGate, callBlockRegion);
        for (gc_node_ref_t wait : gateWaits) {
            (void)appendWait(transaction, wait, bridgeGate);
        }
        result.ctrlEntry               = bridgeGate;
        result.ctrlExit                = bridgeGate;
        result.valueExit               = bridgeGate;
        bodyValueBridged               = true;
    } else if (result.ctrlExit != result.valueExit && callDropsBodyValue) {
        // A bridge gate over the body's value would forward the scalar into the call's `void`
        // result. The value gate forwards the empty constant instead; it still waits for the
        // body's completion, and the completion the call hands on remains the body's `ctrlExit`.
        const gc_node_ref_t forwardedValue = droppedValueNode();
        const DraftNodeHeader *valueHeader = draft.header(forwardedValue);
        DraftNodeInit gateInit{
            .dataIndex    = valueHeader ? valueHeader->dataIndex : static_cast<gc_slot_idx_t>(0),
            .dataType     = callTypeOf(valueHeader ? valueHeader->dataType : nullptr),
            .kind         = GCNodeKind::Gate,
            .runtimeFlags = 0,
            .normInputs   = std::span<const gc_node_ref_t>(&forwardedValue, 1),
        };
        const gc_node_ref_t bridgeGate = draft.addNode(gateInit);
        draft.setNodeRegion(bridgeGate, callBlockRegion);
        (void)appendWait(transaction, result.ctrlExit, bridgeGate);
        result.valueExit = bridgeGate;
        bodyValueBridged = true;
    } else if (result.ctrlExit != result.valueExit) {
        const auto *ctrlHeader = draft.header(result.ctrlExit);
        const auto ctrlValue   = draft.normInputsOf(result.ctrlExit);
        if (ctrlHeader && ctrlHeader->kind == GCNodeKind::Gate && ctrlValue.size() == 1 &&
            ctrlValue.front() == result.valueExit) {
            // The callee's completion gate already forwards the return value after all of
            // its effects. Reuse it instead of building GATE(value, ctrl=GATE(value, ...)).
            // Do not fold gates forwarding a different value, or the empty-body case above:
            // that case still has to attach the caller's control predecessors.
            result.valueExit = result.ctrlExit;
        } else {
            const DraftNodeHeader *valueHeader = draft.header(result.valueExit);
            DraftNodeInit gateInit{
                .dataIndex = valueHeader ? valueHeader->dataIndex : static_cast<gc_slot_idx_t>(0),
                .dataType  = callTypeOf(valueHeader ? valueHeader->dataType : nullptr),
                .kind      = GCNodeKind::Gate,
                .runtimeFlags = 0,
                .normInputs   = std::span<const gc_node_ref_t>(&result.valueExit, 1),
            };
            const gc_node_ref_t bridgeGate = draft.addNode(gateInit);
            draft.setNodeRegion(bridgeGate, callBlockRegion);
            (void)appendWait(transaction, result.ctrlExit, bridgeGate);
            result.valueExit               = bridgeGate;
            result.ctrlExit                = bridgeGate;
        }
    }
    if (result.ctrlEntry == kInvalidNodeRef) {
        result.ctrlEntry = result.ctrlExit;
    }
    // A body that ends in its own value leaves that value node itself as the call's result, and no
    // bridge gate is made to carry the declaration's type. A `void` call instead drops the value
    // the body gives: its result is the empty `void` constant (the bridge gate, where there is
    // one, already forwards it), and the body's value node is left with its own type.
    if (callDropsBodyValue) {
        if (!bodyValueBridged) {
            result.valueExit = droppedValueNode();
        }
    } else if (
        callValueType != nullptr && result.valueExit >= static_cast<gc_node_ref_t>(slotsBefore) &&
        draft.alive(result.valueExit)) {
        // Only a node this splice made for the body is the call's result to retype. A body that
        // answers with one of its arguments -- or with a value a formal stands for, which
        // `resolveInlineValueExit` remaps to the operand -- hands back a node of the caller's, and
        // that node speaks for the caller's own type at every other reader it has: the
        // declaration's type passes through it, it is not written onto it. Another call of the
        // same function, typed differently, reads its own argument and keeps that argument's
        // type. A stream's declaration narrows how the result is read; the terminal the body
        // value carries stays on it.
        const DraftNodeHeader *valueHeader = draft.header(result.valueExit);
        camel::core::type::Type *type = callTypeOf(valueHeader ? valueHeader->dataType : nullptr);
        if (type != nullptr) {
            draft.setNodeDataType(result.valueExit, type);
        }
    }
    // What the splice added around the body (the gates of the arguments, the bridge gate of the
    // result) is where the body is: in the arm, or where the call was. A gate made beside a value
    // that came out of a repetition is the caller's -- the value it reads left through the
    // repetition's owner, so the gate stands in the region around it, where a reader finds both
    // whenever it runs. The nodes the clone made are left where `adoptRegions` put them: a part of
    // a repetition stays in the part.
    const uint32_t spliceRegion = intoArm ? inlineRegion : draft.nodeRegion(funcNodeId);
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        if (spliceRegion != 0 && !draft.regionWithin(draft.nodeRegion(id), spliceRegion)) {
            draft.setNodeRegion(id, spliceRegion);
            continue;
        }
        if (id >= static_cast<gc_node_ref_t>(slotsAfterClone)) {
            const uint32_t here = controlRegionOf(draft, id);
            if (here != callBlockRegion && draft.regionWithin(callBlockRegion, here)) {
                draft.setNodeRegion(id, callBlockRegion);
            }
        }
    }
    draft.setRegionResult(inlineRegion, result.valueExit);

    // Whether the caller reads the call's value: a call written as a statement drops it. The
    // dropped value is what lets the body's effect chain take the call's place in the block's
    // chain; a call whose value is read keeps the value gate as the carrier of its completion, and
    // its body's statements stay reached through that gate.
    const bool callValueDropped =
        draft.normUsersOf(funcNodeId).empty() && draft.withUsersOf(funcNodeId).empty();
    // Value users and control users observing the call result now observe the
    // inlined output/completion anchor instead.
    draft.replaceAllValueUses(funcNodeId, result.valueExit);
    draft.replaceCompletionRefs(funcNodeId, result.ctrlExit);
    // 5.7: the body's result replaces the call and keeps the call's own place in the chain of the
    // block -- its incoming and outgoing sync edges, and the order edges it stood in.
    // `takeStatementPlace` writes that place (and the control edge naming the same pairs beside it,
    // for as long as the chain of a block is written as control edges) when the replacer is a
    // statement of the block the call was written in. It runs here, before `eraseNode` closes the
    // chain over the call: the call has to be alive for its place to be read.
    //
    // A body that carries a chain of its own stands where the call stood as the statement the call
    // was: its head is written after the statement the call was written after, and the statements
    // written after the call are written after its tail. That is handed over below, once the body's
    // statements are laid out and the data edges of the reads it holds are final -- the chain then
    // finds a read where its nearest write left it instead of moving the read
    // (docs/design/evaluation/evaluation.cn.md 1). A body that carries no chain of its own keeps
    // the value gate `spliceChainAnchor` builds: the gate is what the block's value reads and what
    // the chain runs through.
    const bool callHasChainPlace =
        draft.hasWaits(funcNodeId) || !draft.syncUsersOf(funcNodeId).empty() ||
        !draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Order).empty();
    const bool callHasSyncPlace =
        draft.hasWaits(funcNodeId) || !draft.syncUsersOf(funcNodeId).empty();
    // The body's own level is the call's block. A function whose body is written as one block of
    // its own is spliced into the call's block, so its statements are the call's body even though
    // the block it came from is a region of its own; a `Block` region written as a statement
    // inside the body is a chain of its own and is kept out by the joins below, which read
    // `sameSyncBlock` for the link they write.
    const auto inCallBlock = [&](gc_node_ref_t id) {
        return id >= static_cast<gc_node_ref_t>(slotsBefore) && draft.alive(id) &&
               controlRegionOf(draft, id) == controlRegionOf(draft, funcNodeId);
    };
    // A statement of the body is one that is a chain statement and stands in a chain place. A
    // GATE the body's chain goes on through belongs to it: a block written as a statement inside
    // the body hands its effects on through such a GATE, and the statements around it are one
    // chain only across it. A GATE that only hands a value on stands in a place too (the sync edge
    // that reaches it, `occupiesChainPlace`), but no statement follows it: counting it as a chain
    // end beside the last statement gave the body two tails and kept the splice from handing the
    // call's place to its chain.
    const auto isBodyStatement = [&](gc_node_ref_t id) {
        if (id == funcNodeId || !inCallBlock(id) || !occupiesChainPlace(draft, id) ||
            !isChainStatement(draft, id) || draft.header(id) == nullptr) {
            return false;
        }
        if (draft.header(id)->kind != GCNodeKind::Gate) {
            return true;
        }
        for (gc_node_ref_t user : draft.syncUsersOf(id)) {
            if (user != funcNodeId && inCallBlock(user) && draft.header(user) != nullptr &&
                draft.header(user)->kind != GCNodeKind::Gate && draft.chainPrevOf(user) == id) {
                return true;
            }
        }
        return false;
    };
    struct BodyChain {
        gc_node_ref_t head = kInvalidNodeRef;
        gc_node_ref_t tail = kInvalidNodeRef;
        size_t heads       = 0;
        size_t tails       = 0;
    };
    // The ends of the body's chain as the block's chain sees it: a statement nothing in the block
    // follows heads a chain, and one nothing in the block is written after ends it.
    const auto scanBodyChain = [&]() {
        BodyChain chain;
        for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
             ++id) {
            if (!isBodyStatement(id)) {
                continue;
            }
            bool bodyFollows = false;
            for (gc_node_ref_t user : draft.syncUsersOf(id)) {
                if (isBodyStatement(user)) {
                    bodyFollows = true;
                    break;
                }
            }
            if (!draft.hasWaits(id)) {
                chain.head = id;
                ++chain.heads;
            }
            if (!bodyFollows) {
                chain.tail = id;
                ++chain.tails;
            }
        }
        return chain;
    };
    BodyChain bodyChain = scanBodyChain();
    // The chain the call stood in has to run through the body once the body is spliced in: its
    // statements are statements of the caller's block (docs/design/evaluation/evaluation.cn.md 4),
    // and a block's statements are one chain (5.3). The builder writes that chain statement by
    // statement, and it leaves one link of it out where the statement reads, as a value, the node
    // the link would run from: the data edge already orders the two, so `chainLinkSaysSomething`
    // (src/compile/src/gir/builder_helpers.h) writes no chain link there. A body compiled on its
    // own is entered from the call's predecessors, so the missing link costs it nothing; spliced
    // in, the pieces of its chain are on nothing at all, and a statement on no chain is a statement
    // that never runs (3.1). So the pieces are joined here, where both ends are known: a statement
    // that follows nothing in the block is written after the nearest statement it reads through a
    // chain of values -- the order the body's data edges already give it -- and the body's chain
    // becomes the one chain a block has.
    const bool joinBodyPieces = bodyChain.heads > 1;
    if (joinBodyPieces) {
        for (gc_node_ref_t head = static_cast<gc_node_ref_t>(slotsBefore);
             head < draft.nodeSlotCount();
             ++head) {
            if (!isBodyStatement(head) || draft.hasWaits(head)) {
                continue;
            }
            // The nearest statement this one reads: walking back over the value ports only, so the
            // link written below is one the body's data edges already order.
            std::vector<gc_node_ref_t> todo(
                draft.normInputsOf(head).begin(),
                draft.normInputsOf(head).end());
            todo.insert(
                todo.end(),
                draft.withInputsOf(head).begin(),
                draft.withInputsOf(head).end());
            std::unordered_set<gc_node_ref_t> seen{head};
            gc_node_ref_t pred = kInvalidNodeRef;
            while (!todo.empty() && pred == kInvalidNodeRef) {
                const gc_node_ref_t current = todo.back();
                todo.pop_back();
                if (current < static_cast<gc_node_ref_t>(slotsBefore) || !draft.alive(current) ||
                    !seen.insert(current).second) {
                    continue;
                }
                const DraftNodeHeader *currentHeader = draft.header(current);
                if (currentHeader != nullptr && currentHeader->kind != GCNodeKind::Gate &&
                    isBodyStatement(current) &&
                    camel::runtime::sameSyncBlock(draft, head, current) &&
                    std::ranges::all_of(draft.syncUsersOf(current), [&](gc_node_ref_t user) {
                        const DraftNodeHeader *userHeader = draft.header(user);
                        return userHeader != nullptr && userHeader->kind == GCNodeKind::Gate;
                    })) {
                    pred = current;
                    break;
                }
                todo.insert(
                    todo.end(),
                    draft.normInputsOf(current).begin(),
                    draft.normInputsOf(current).end());
                todo.insert(
                    todo.end(),
                    draft.withInputsOf(current).begin(),
                    draft.withInputsOf(current).end());
            }
            if (pred == kInvalidNodeRef || pred == head) {
                continue;
            }
            (void)draft.appendChainStatement(head, pred);
        }
        bodyChain = scanBodyChain();
    }
    gc_node_ref_t bodyHead = bodyChain.head;
    gc_node_ref_t bodyTail = bodyChain.tail;
    const size_t bodyHeads = bodyChain.heads;
    const size_t bodyTails = bodyChain.tails;
    // One head and one tail, or the body's chain is not one statement of the block -- a chain that
    // forks or breaks keeps the gate carrying the place rather than half of it moving.
    const bool bodyHasChain = bodyHeads == 1 && bodyTails == 1;
    if (!bodyHasChain) {
        bodyHead = kInvalidNodeRef;
        bodyTail = kInvalidNodeRef;
    } else {
        // The chain goes on past the last statement through the nodes that stand on it without
        // being statements -- the GATE that hands the body's value on is where it ends, and it is
        // that end the call's followers have to follow. Only the chain link and a GATE's wait are
        // the chain going on: a read waiting on a write and an inlined body's effect waiting on
        // the statement before its call are waits beside the chain, and taking one for the chain's
        // end made the body's tail a node the chain does not end in. A GATE the chain ends at may
        // stand in the block around a block written as a statement: the GATE that catches a tag
        // block's effects reads the block's last statement from outside it, and the caller's next
        // statement follows that GATE, not the statement inside the block.
        for (int guard = 0; guard < 4096; ++guard) {
            gc_node_ref_t next = kInvalidNodeRef;
            for (gc_node_ref_t user : draft.syncUsersOf(bodyTail)) {
                if (user < static_cast<gc_node_ref_t>(slotsBefore) || !draft.alive(user) ||
                    user == funcNodeId) {
                    continue;
                }
                const DraftNodeHeader *userHeader = draft.header(user);
                if (userHeader == nullptr) {
                    continue;
                }
                const bool gate = userHeader->kind == GCNodeKind::Gate;
                if (!gate && !camel::runtime::sameSyncBlock(draft, bodyTail, user)) {
                    continue;
                }
                if (gate || syncWaitOf(draft, bodyTail, user) == SyncWaitKind::None) {
                    next = user;
                    break;
                }
            }
            if (next == kInvalidNodeRef) {
                break;
            }
            bodyTail = next;
        }
    }
    const std::vector<gc_node_ref_t> callSyncInputs =
        draft.view().predecessors(funcNodeId, camel::graph::EdgeKind::Sync);
    const std::vector<gc_node_ref_t> callSyncUsers(
        draft.syncUsersOf(funcNodeId).begin(),
        draft.syncUsersOf(funcNodeId).end());
    // The reads that wait on the call's write, read before anything is handed over: they keep
    // their own place in the chain and their wait is carried to the body's writes
    // (`redirectWaitsOver`), so they are never place users, whatever the splice has written by
    // the time the place is handed over.
    std::vector<gc_node_ref_t> callWaiters;
    for (const gc_node_ref_t user : callSyncUsers) {
        const DraftNodeHeader *userHeader = draft.header(user);
        if (userHeader != nullptr && draft.alive(user) && userHeader->kind != GCNodeKind::Gate &&
            syncWaitOf(draft, funcNodeId, user) == SyncWaitKind::ReadOnWrite) {
            callWaiters.push_back(user);
        }
    }
    // The statements the body stands for in the block: what was cloned for this splice at the
    // call's own level -- its effects, calls, control regions and may-fault statements (a
    // region's own statements cannot be waited on from outside it; its PICK or LOOP is what the
    // block sees). A reader of the call's write waits on every one of them that is a wait for it:
    // the body may write the resource in more than one place, with no order between the writes. A
    // GATE is no statement of the block's chain: it forwards a value or a region's effect and is
    // no write of the body's own, so it is no exit.
    std::vector<gc_node_ref_t> bodyExits;
    for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
         ++id) {
        if (id == funcNodeId || !inCallBlock(id)) {
            continue;
        }
        const DraftNodeHeader *exitHeader = draft.header(id);
        if (exitHeader == nullptr || exitHeader->kind == GCNodeKind::Gate ||
            !isChainStatement(draft, id)) {
            continue;
        }
        bodyExits.push_back(id);
    }
    if (callHasChainPlace && !bodyHasChain) {
        // A call whose value the caller drops -- declared `void`, or written as a statement --
        // stands in its block's chain for the body's effect chain, not for a value. Anchoring the
        // call's place on the dropped constant left the body's writes ordered beside the chain
        // instead of on it: a reader after the call followed the constant and did not wait for the
        // write, and a write with no follower at all hung with no edge out of it. The body's
        // statements take the place -- each structural statement one station
        // (docs/design/evaluation/evaluation.cn.md 4) -- the chain before the call reaches the
        // first and what followed the call follows the last. A call whose value is read keeps the
        // value gate `spliceChainAnchor` builds: its body's effects are reached through the value
        // it produces.
        // The effects of the body's own block stand on the block's chain; a statement inside a
        // region the body holds (an arm, a loop part, a `sync` block of its own) is reached through
        // that region's owner, which is the station the chain names. A value the body computes (a
        // tag read, a field projection, an arithmetic result) is no station: the body's values
        // order it where it is read, and a block's chain names what is done, not what is computed.
        std::vector<gc_node_ref_t> blockExits;
        if (callValueDropped) {
            const Program *const effectProgram = draft.program();
            const ResourceOwner effectOwner =
                effectProgram != nullptr ? camel::runtime::frozenResourceOwner(*effectProgram)
                                         : ResourceOwner{};
            for (gc_node_ref_t effect : bodyExits) {
                const DraftNodeHeader *effectHeader = draft.header(effect);
                if (effectHeader == nullptr || !sameSyncBlock(draft, effect, funcNodeId)) {
                    continue;
                }
                const bool station =
                    effectProgram == nullptr || effectHeader->kind == GCNodeKind::Func ||
                    effectHeader->kind == GCNodeKind::Call ||
                    ownsControlRegions(effectHeader->kind) ||
                    footprintOfNodes(effectOwner, draft, std::span<const gc_node_ref_t>(&effect, 1))
                        .writes;
                if (station) {
                    blockExits.push_back(effect);
                }
            }
        }
        if (!blockExits.empty()) {
            draft.handEffectChainOver(funcNodeId, blockExits);
        } else {
            // A body with no statement of its own to stand in the block's chain keeps the value
            // gate `spliceChainAnchor` builds: what the call stands for in its block's chain is the
            // body's completion. Anchoring the call's place on the dropped constant left the body's
            // write ordered beside the chain instead of on it, so a reader after the call followed
            // the constant and did not wait for the write. The completion takes the place.
            const gc_node_ref_t anchorValue =
                callDropsBodyValue && result.ctrlExit != kInvalidNodeRef ? result.ctrlExit
                                                                         : result.valueExit;
            const gc_node_ref_t chainAnchor = spliceChainAnchor(
                transaction,
                slotsBefore,
                anchorValue,
                draft.nodeRegion(funcNodeId),
                callValueType);
            // The anchor may be the bridge gate the splice wrote: it waits for what the call waited
            // for and for the effects of arguments the body never read. It takes the call's place
            // like any node that holds none, so its waits are set aside while the place is written
            // and joined to the place's predecessors after, which keeps every one of them waited
            // for.
            std::vector<gc_node_ref_t> anchorWaits;
            if (draft.header(chainAnchor)->kind == GCNodeKind::Gate) {
                anchorWaits = draft.view().predecessors(chainAnchor, camel::graph::EdgeKind::Sync);
                if (!anchorWaits.empty()) {
                    draft.setSyncInputs(chainAnchor, {});
                }
            }
            // The reads that wait on the call's write are moved to the body's exits once the body
            // stands in the block (`redirectWaitsOver` at the end of the splice); the place
            // handover here moves the call's waiters to what takes its place, so the anchor is not
            // bypassed.
            draft.takeStatementPlace(funcNodeId, chainAnchor);
            if (!anchorWaits.empty()) {
                std::vector<gc_node_ref_t> waits =
                    draft.view().predecessors(chainAnchor, camel::graph::EdgeKind::Sync);
                for (gc_node_ref_t wait : anchorWaits) {
                    if (wait != chainAnchor && draft.alive(wait) &&
                        std::ranges::find(waits, wait) == waits.end()) {
                        waits.push_back(wait);
                    }
                }
                if (waits.size() !=
                    draft.view().predecessors(chainAnchor, camel::graph::EdgeKind::Sync).size()) {
                    draft.setSyncInputs(chainAnchor, waits);
                }
            }
            // 5.7: the caller's chain reaches the body's result by a sync edge. The body's
            // statements are reached from the graph's result through that chain (2), so the place
            // the call had is handed to the tail of the body's chain -- the statement the body's
            // value reads, or the last statement that stands in the body's chain -- rather than
            // closed over the call. Closing it over the call steps over the body, and a body whose
            // value nothing reads (a call whose result is unused) then keeps its statements reached
            // by nothing.
            const auto inBody  = [&](gc_node_ref_t n) { return n >= slotsBefore; };
            const auto related = [&](gc_node_ref_t n) {
                return draft.regionWithin(draft.nodeRegion(n), draft.nodeRegion(funcNodeId)) ||
                       draft.regionWithin(draft.nodeRegion(funcNodeId), draft.nodeRegion(n));
            };
            // The body's result reads the tail of the body's chain: with the value standing in a
            // chain of its own, the caller's chain reaches the value itself and the body's tail
            // stays on it (docs/design/graph-model/model.cn.md 5.3). A value that carries no chain
            // (a constant) leaves the chain ending at the body's last statement, so that statement
            // takes the place instead.
            gc_node_ref_t bodyTail = kInvalidNodeRef;
            bool valueInChain      = false;
            for (gc_node_ref_t pred : draft.waitInputsOf(result.valueExit)) {
                if (inBody(pred) && related(pred)) {
                    valueInChain = true;
                    break;
                }
            }
            if (valueInChain) {
                bodyTail = result.valueExit;
            }
            for (gc_node_ref_t n = static_cast<gc_node_ref_t>(slotsBefore);
                 bodyTail == kInvalidNodeRef && n < draft.nodeSlotCount();
                 ++n) {
                if (!draft.alive(n) || !related(n) || !occupiesChainPlace(draft, n)) {
                    continue;
                }
                bool followed = false;
                for (gc_node_ref_t user : draft.syncUsersOf(n)) {
                    if (inBody(user)) {
                        followed = true;
                        break;
                    }
                }
                if (!followed) {
                    bodyTail = n;
                }
            }
            if (bodyTail != kInvalidNodeRef) {
                draft.handChainPlaceTo(funcNodeId, bodyTail);
            }
        }
    }
    // The statements written directly after the call keep their place in the chain of the block
    // they are written in: the call is gone, so they follow what the call followed. They do not
    // follow the body's anchor instead -- that anchor is a node of the region the body was given,
    // and a sync edge never leaves the region of its block. `closeChainOver` writes that place, and
    // the control edge that names the same pair beside it; it runs here rather than inside
    // eraseNode below because the users have to be known before the call's own edges go.
    //
    // What the body ordered before those statements is not carried as one order edge into the
    // body's anchor: an order edge only orders something that has
    // an order, and the following statement is a plain statement of the block, not an effect
    // (docs/design/evaluation/evaluation.cn.md 2). The ordering it named is what the body's region
    // carries once it stands on the chain as one statement of the block.
    draft.closeChainOver(funcNodeId);
    // The call has left the chain: what stood before it and after it is joined above, and the
    // body's chain is handed its place below, which needs the statement before the call to be
    // free of the call as a follower.
    draft.setSyncInputs(funcNodeId, {});
    // 5.7's extra constraint: the body's effect and may-fault nodes are ordered after the statement
    // the call was written after and before the one written after it. The chain above carries the
    // same order for a body whose statements it reaches; this edge is what orders a body that
    // carries no chain of its own, and it is what survives when the chain's edges change kind.
    std::vector<gc_node_ref_t> orderPreds = ctrlPreds;
    // A predecessor that feeds the call with an ordinary value orders the body too. Without it, a
    // read the body's write has to follow keeps no edge against that write once the call is gone,
    // and the commit refuses a program that was legal before the splice: the check asks for a path
    // between two accesses to one resource of one region (camel/runtime/resources.cpp,
    // `orderIncomplete`), and the data edge the read stood in was the path. Only the predecessors
    // that hold an access or an effect are taken -- `splicedBodyNeedsOrder` is the predicate an
    // order edge may sit on at all (4.6), so a constant or a computed value in front of the call
    // orders nothing by being named here.
    for (gc_node_ref_t pred : callValuePreds) {
        if (std::ranges::find(orderPreds, pred) == orderPreds.end() &&
            splicedBodyNeedsOrder(transaction, pred)) {
            orderPreds.push_back(pred);
        }
    }
    for (gc_node_ref_t pred : callOrderInputs) {
        if (std::ranges::find(orderPreds, pred) == orderPreds.end()) {
            orderPreds.push_back(pred);
        }
    }
    std::vector<gc_node_ref_t> orderFollowers = callFollowers;
    for (gc_node_ref_t user : callOrderUsers) {
        if (std::ranges::find(orderFollowers, user) == orderFollowers.end()) {
            orderFollowers.push_back(user);
        }
    }
    addSpliceOrderEdges(
        transaction,
        slotsBefore,
        funcNodeId,
        ctrlPreds,
        orderPreds,
        orderFollowers);
    // 5.7: the chain the body brought with it stands where the call stood. Written here, after the
    // body's statements are laid out and the data edges of the reads it holds are final: a read of
    // a captured `var` keeps the place its nearest write gave it, and the chain is joined around it
    // rather than taking the read with it (docs/design/evaluation/evaluation.cn.md 1).
    //
    // The place the call stood in is its `sync` predecessor, or -- while a block's chain is still
    // carried as control edges beside the sync ones -- the control predecessor that names the same
    // pair. A call written inside an arm has the entry the builder writes from the PICK on its own
    // side of the region, and the chain it stands in is the one the branch's place entered: without
    // reading that place the body would be handed nothing to enter its chain from.
    std::vector<gc_node_ref_t> placePreds = callSyncInputs;
    if (placePreds.empty()) {
        // A block's chain link is left out where the statement reads, as a value, the node the link
        // would run from (docs/design/evaluation/evaluation.cn.md 4;
        // src/compile/src/gir/builder_helpers.h, `chainLinkSaysSomething`): the data edge orders
        // the two already. The statement the call is written after is then the argument the call
        // reads, not that argument's own predecessor. Handing the body the control frontier instead
        // writes the body's head *beside* the argument, and the block's chain forks -- two
        // statements follow the same one. The fork resolution below (`resolvePlaceForks`) then
        // moves the argument's place onto the body's tail, so the argument is written after the
        // code that reads it, and the commit refuses the graph on a cycle of inputs (4.2 rule 1). A
        // body that reads the argument through a parameter GATE is where this shows: the splice
        // itself made the body wait on that GATE.
        std::vector<gc_node_ref_t> argumentPlace;
        for (gc_node_ref_t argument : draft.normInputsOf(funcNodeId)) {
            if (argument == funcNodeId || !draft.alive(argument) || !draft.hasWaits(argument) ||
                controlRegionOf(draft, argument) != callBlockRegion) {
                continue;
            }
            argumentPlace.push_back(argument);
        }
        // The nearest one when several are read: an argument another argument waits on is written
        // before it, and the call follows the last of them.
        gc_node_ref_t nearest = kInvalidNodeRef;
        for (gc_node_ref_t candidate : argumentPlace) {
            if (nearest == kInvalidNodeRef || (!waitsOnAnyEdge(draft, nearest, candidate) &&
                                               waitsOnAnyEdge(draft, candidate, nearest))) {
                nearest = candidate;
            }
        }
        if (nearest != kInvalidNodeRef) {
            placePreds.push_back(nearest);
        }
    }
    if (placePreds.empty()) {
        placePreds = ctrlPreds;
    }
    // The statement written after the call is the one its sync edge names, and only that one: a
    // sync edge is what says one statement is written directly after another of its block
    // (docs/design/evaluation/evaluation.cn.md 2), and a block's statements are one chain (5.3).
    // The call can have more nodes waiting on it than that -- a read of a `var` it writes, a gate
    // carrying the block's value, the tuple a `let` takes apart -- and those wait on it as an
    // order, not as the block's next statement: the order edges the splice wrote above already give
    // each of them the body's completion to wait on, so they keep their place and are not written
    // into the chain. Taking them from the control side as well hands the body's tail several sync
    // followers, and a statement with two followers is a chain that forks, which is no chain. The
    // control side is what names the successors only for a call that has no sync edge either way,
    // where there is nothing else to read them from.
    std::vector<gc_node_ref_t> placeUsers;
    for (gc_node_ref_t user : callSyncUsers) {
        const DraftNodeHeader *userHeader = draft.header(user);
        if (userHeader == nullptr || !draft.alive(user)) {
            continue;
        }
        // A read that waits on the call's write is not the statement written after the call: it
        // keeps its own place in its block's chain and its wait is carried to the body's writes
        // below (resources.cn.md 7). Only a read's wait keeps it out: the regions' wait of an
        // inlined body on the statement before its call is not a read of the call's write. The
        // reads are the ones the splice began with (`callWaiters`): by now their wait has been
        // moved to the body's writes, so the edge to the call says nothing about it.
        if (std::ranges::find(callWaiters, user) != callWaiters.end()) {
            continue;
        }
        if (userHeader->kind == GCNodeKind::Gate || draft.isChainFollowerOf(funcNodeId, user) ||
            syncWaitOf(draft, funcNodeId, user) != SyncWaitKind::ReadOnWrite) {
            placeUsers.push_back(user);
        }
    }
    if (placePreds.empty() && placeUsers.empty()) {
        placeUsers = callFollowers;
    }
    if (callHasSyncPlace && bodyHasChain && draft.alive(bodyHead) && draft.alive(bodyTail)) {
        gc_node_ref_t afterBody = bodyTail;
        for (gc_node_ref_t user : placeUsers) {
            if (user == funcNodeId || !draft.alive(user) || user == bodyHead || user == bodyTail ||
                !sameSyncBlock(draft, user, afterBody)) {
                continue;
            }
            if (result.ctrlExit == result.valueExit &&
                draft.header(user)->kind == GCNodeKind::Gate &&
                draft.header(result.valueExit)->kind == GCNodeKind::Gate &&
                draft.view().predecessors(user, camel::graph::EdgeKind::Sync).size() == 1 &&
                draft.view().predecessors(user, camel::graph::EdgeKind::Sync).front() ==
                    funcNodeId &&
                draft.hasWaits(result.valueExit) && sameSyncBlock(draft, user, result.valueExit)) {
                const std::vector<gc_node_ref_t> successors(
                    draft.syncUsersOf(user).begin(),
                    draft.syncUsersOf(user).end());
                draft.replaceAllValueUses(user, result.valueExit);
                draft.replaceCompletionRefs(user, result.valueExit);
                draft.setSyncInputs(user, {});
                draft.eraseNode(user);
                for (gc_node_ref_t successor : successors) {
                    if (successor == funcNodeId || !draft.alive(successor) ||
                        !sameSyncBlock(draft, successor, result.valueExit)) {
                        continue;
                    }
                    draft.setChainInputs(successor, {});
                    (void)draft.appendChainStatement(successor, result.valueExit);
                }
                afterBody = result.valueExit;
                continue;
            }
            // A GATE waits for any number of statements, and a statement of the block can be one of
            // them beside the call (`println(f(call))` waits on the print and on the call that
            // compiled the value the print shows). Keeping the place means putting the body's chain
            // where the call stood and not where the gate's other waits stood: the other waits are
            // set aside while the chain is written -- `appendChainStatement` writes the one
            // predecessor a statement has -- and put back beside the body's completion.
            std::vector<gc_node_ref_t> besideWaits;
            if (draft.header(user)->kind == GCNodeKind::Gate) {
                for (gc_node_ref_t wait :
                     draft.view().predecessors(user, camel::graph::EdgeKind::Sync)) {
                    if (wait != funcNodeId && wait != afterBody && wait != user &&
                        draft.alive(wait)) {
                        besideWaits.push_back(wait);
                    }
                }
            }
            // The user's waits on writes are its own reads and stay beside the place that is
            // written for it: only its place in the chain is given up here (resources.cn.md 7).
            draft.setChainInputs(user, {});
            afterBody = draft.appendChainStatement(user, afterBody);
            if (afterBody == kInvalidNodeRef) {
                break;
            }
            if (!besideWaits.empty()) {
                std::vector<gc_node_ref_t> waits =
                    draft.view().predecessors(user, camel::graph::EdgeKind::Sync);
                for (gc_node_ref_t wait : besideWaits) {
                    if (wait != afterBody && std::ranges::find(waits, wait) == waits.end()) {
                        waits.push_back(wait);
                    }
                }
                draft.setSyncInputs(user, waits);
            }
        }
        if (!placePreds.empty()) {
            const gc_node_ref_t callPred = placePreds.front();
            if (callPred != bodyHead && callPred != bodyTail && draft.alive(callPred) &&
                sameSyncBlock(draft, bodyHead, callPred)) {
                (void)draft.appendChainStatement(bodyHead, callPred);
            }
        }
    }
    if (!callHasSyncPlace && bodyHasChain && draft.alive(bodyHead) && draft.alive(bodyTail)) {
        // A call that stands in no sync chain is ordered only by its order edges. The body's chain
        // is still written where the call was, so the statement ordered before the call has to be
        // ordered before the body's head; a head GATE takes it among its waits, and a statement
        // head takes it as its chain predecessor. Without that, the effect before the call and an
        // effect inside the body were left with no path between them.
        for (gc_node_ref_t pred : callOrderInputs) {
            if (pred == funcNodeId || pred == bodyHead || !draft.alive(pred) ||
                !sameSyncBlock(draft, bodyHead, pred)) {
                continue;
            }
            if (draft.header(bodyHead)->kind == GCNodeKind::Gate) {
                const std::span<const gc_node_ref_t> before = draft.syncInputsOf(bodyHead);
                std::vector<gc_node_ref_t> waits(before.begin(), before.end());
                if (std::ranges::find(waits, pred) == waits.end()) {
                    waits.push_back(pred);
                    draft.setSyncInputs(bodyHead, waits);
                }
            } else if (draft.chainPrevOf(bodyHead) == kInvalidNodeRef) {
                (void)draft.appendChainStatement(bodyHead, pred);
            }
            break;
        }
    }
    // The body's chain stands where the call stood; now the wait the statement before the call
    // owes the body's effects is written (evaluation 4, `addSpliceChainReach`).
    addSpliceChainReach(transaction, slotsBefore, funcNodeId, ctrlPreds, bodyHead);

    // The reads that wait on the call's write wait on the body's writes: the code that took the
    // call's place is the body's statements, and a read waits on every one of them that writes
    // what it reads -- for a body whose writes are not ordered among themselves, not only on the
    // last.
    draft.redirectWaitsOver(funcNodeId, bodyExits);
    draft.eraseNode(funcNodeId);
    resolvePlaceForks(draft);
    (void)draft.eraseOrphanedChainGates();
    resolvePlaceForks(draft);
    CAMEL_LOG_INFO_S("DraftInline", "Inline splice finished for draft node {}.", funcNodeId);
    return result;
}

DraftInlineResult inlineCallableInDraft(
    RuntimeGraphDraftSession &session, GraphTransaction &transaction, gc_node_ref_t funcNodeId,
    bool asArm) {
    const GCGraph *calleeGraph = transaction.graph().calleeGraphOf(funcNodeId);
    const GraphTransaction *calleeDraft =
        calleeGraph != nullptr ? std::as_const(session).tryDraft(calleeGraph) : nullptr;
    return inlineCallableInDraft(transaction, funcNodeId, calleeDraft, asArm);
}
} // namespace camel::runtime
