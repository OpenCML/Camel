// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources a built body touches: the measurement each body publishes and the check that
 * holds a declaration to the clause it wrote. Nothing here is read from the running program: a
 * node publishes its own signature -- an operator's from the operator table, a callee's from its
 * own measurement, a call's from the value it goes through -- and what those signatures mean is
 * camel/core/resource_semantics.h. What a violation sounds like is builder_diagnostics.cpp's.
 */

#include "builder.h"
#include "builder_helpers.h"

#include "camel/compile/gir/resource_transition.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/runtime/resources.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace std;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

namespace {

using sem::AccessMode;
using sem::ResourceClass;
using sem::ResourceSignature;

// The bottom of a measurement: a body recorded as reaching nothing. Every body starts here, and no
// body is ever below it. What a call answers about its result stays the conservative one: the walk
// says which resources a body reaches, not what its result aliases.
ResourceSignature emptyReach() {
    ResourceSignature reach;
    reach.mode   = ResourceSignature::Mode::Concrete;
    reach.result = sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    return reach;
}

// What a body reaches when the walk cannot place one of its nodes. Reaching *something* unknown is
// the honest reading (a class the clause has no name for, an ambient resource that could be any),
// and recording it is what lets the clause a declaration wrote still be judged: skipping the body
// would leave the promise unchecked and unsaid (design principles 3.3).
ResourceSignature unplaceableReach() {
    ResourceSignature reach = emptyReach();
    for (ResourceClass cls :
         {ResourceClass::Variable,
          ResourceClass::Object,
          ResourceClass::Foreign,
          ResourceClass::Ambient,
          ResourceClass::Handle}) {
        reach.anyOf.push_back(cls);
    }
    reach.external = true;
    return reach;
}

// What two readings of one body amount to: a resource either of them reaches is reached. The mode
// widens the same way, and the parameter and ambient uses keep the wider access.
ResourceSignature uniteReach(const ResourceSignature &a, const ResourceSignature &b) {
    ResourceSignature united = a;
    for (const auto &use : b.params) {
        const auto found =
            std::find_if(united.params.begin(), united.params.end(), [&](const auto &other) {
                return other.index == use.index && other.cls == use.cls && other.name == use.name;
            });
        if (found == united.params.end()) {
            united.params.push_back(use);
            continue;
        }
        // Two readings of one resource of one parameter are one use, with the wider mode; a use of
        // another class or another resource is another entry (one parameter can carry more than
        // one resource: the place, and what a `var` cell holds).
        found->mode = sem::uniteAccess(found->mode, use.mode);
    }
    for (const auto &use : b.ambient) {
        const auto found =
            std::find_if(united.ambient.begin(), united.ambient.end(), [&](const auto &other) {
                return other.name == use.name;
            });
        if (found == united.ambient.end()) {
            united.ambient.push_back(use);
            continue;
        }
        found->mode      = sem::uniteAccess(found->mode, use.mode);
        found->modifiers = sem::uniteModifiers(found->modifiers, use.modifiers);
    }
    united.captures.insert(united.captures.end(), b.captures.begin(), b.captures.end());
    united.anyOf.insert(united.anyOf.end(), b.anyOf.begin(), b.anyOf.end());
    united.result = b.result;
    if (!united.allocates && b.allocates.has_value()) {
        united.allocates = b.allocates;
    }
    united.external = united.external || b.external;
    // The capability is united the way `external` is: a reading of the body that reaches the
    // spelling makes the whole body reach it, whichever round found it (design principles 9.5).
    united.spelling = united.spelling || b.spelling;
    std::sort(united.params.begin(), united.params.end(), [](const auto &left, const auto &right) {
        if (left.index != right.index) {
            return left.index < right.index;
        }
        if (left.cls != right.cls) {
            return static_cast<int>(left.cls) < static_cast<int>(right.cls);
        }
        return left.name < right.name;
    });
    std::sort(
        united.ambient.begin(),
        united.ambient.end(),
        [](const auto &left, const auto &right) { return left.name < right.name; });
    std::sort(united.captures.begin(), united.captures.end());
    united.captures.erase(
        std::unique(united.captures.begin(), united.captures.end()),
        united.captures.end());
    std::sort(united.anyOf.begin(), united.anyOf.end());
    united.anyOf.erase(std::unique(united.anyOf.begin(), united.anyOf.end()), united.anyOf.end());
    return united;
}

/// Whether a value of this type can hold a function value: `typeCarriesFunction` in
/// builder_helpers.h, which the state rule (`Builder::reportCellEscapes`) reads the same way -- a
/// body whose result can hold a function can hand a closure it made to its caller, and that is what
/// makes the cell the closure captured outlive the call.

/// The ordering key of an access through a handle the body received (design principles 3.3, handle
/// types): the handle's type when the type is a handle type, and the name the
/// body gave the value otherwise. A handle is a run-time value, so two names may be one handle, and
/// nothing in the body tells two same-typed names apart -- the accesses through them are one
/// resource's and keep the order they are written in. Two handle kinds are two handles, a
/// difference the compiler can prove, so they keep no order. A handle the body made itself is keyed
/// by its node instead (Builder::handleKeyOf): two `ref` calls are two boxes, which is another
/// difference the compiler can prove.
///
/// The key is the handle's *kind*, not its whole type. A type argument is a fact about the value a
/// handle names, not a second box: `Node<T>` and `Node` name one node, and `Draft<F>` and `Graph`
/// name one draft -- a draft "is the `Graph` handle -- the same kind, so every query and edit
/// kernel takes it as it takes a graph" (src/stdlib/graph/handle.h, `ofDraft`). Keying by the
/// mangled type told those apart, and the two accesses then kept no order: an edit block's body
/// reads the draft through `Graph` (`nodes(d)`) while the commit's signature names `Draft<F>`, so
/// the read and the commit met under two keys. Design principles 3.3 asks one resource to keep the
/// order it is written in; this is the key that makes the draft one resource.
std::string handleOrderKeyOf(const Type *type, std::string otherwise) {
    if (!sem::isHandleType(type)) {
        return otherwise;
    }
    std::string key = camel::core::type::typeMangle(type);
    // `HandleType::mangle` writes `graph.Draft_<argument>` for a draft and `graph.<Kind>` for
    // every other handle (`handle.cpp#HandleType::mangle`). A draft is the `Graph` handle it is
    // (handle.h, `ofDraft`), so its accesses and a graph's are one resource's. Nothing else is
    // folded: a `Node<T>` and a `Node` are one node for the same reason, but no rule here needs
    // them together, and merging them ordered accesses nothing asked to be ordered.
    if (key.starts_with("graph.Draft")) {
        key = "graph.Graph";
    }
    return "H" + key;
}

} // namespace

// The name the graph module gives the resource of an edit (`src/stdlib/graph/module.cpp`,
// `kDraft`): the resource a read or a write on a handle taken from a draft is an access to
//, which is why such an access is keyed by the draft rather than by the handle's value
// (draftKeyOf).
constexpr const char *kDraftResourceName = "graph::draft";

void Builder::numberBodyPorts(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    const FunctionType &type) const {
    const auto &draft = transaction.graph();
    // Which parameter a port is, in the numbering a call uses: `with` parameters first, then the
    // ordinary ones (a `constas` parameter is not a runtime value and has no port).
    const size_t withCount = type.withTypesCount();
    const auto withPorts   = draft.withPorts();
    const auto normPorts   = draft.normPorts();
    size_t index = 0, withAt = 0, normAt = 0;
    for (size_t i = 0; i < withCount + type.normTypesCount(); ++i) {
        const bool isWith = i < withCount;
        if (isWith) {
            if (type.withIsConstasAt(i)) {
                continue; // not a runtime parameter
            }
            if (withAt < withPorts.size()) {
                walk.ports.emplace(withPorts[withAt++], index);
            }
        } else {
            if (type.normIsConstasAt(i - withCount)) {
                continue; // not a runtime parameter
            }
            if (normAt < normPorts.size()) {
                walk.ports.emplace(normPorts[normAt++], index);
            }
        }
        ++index;
    }
    // A `with` port the type does not count is a value the function captured from the one around
    // it; so is a closure node. A use through one is not a use of a parameter of this function: it
    // is that function's resource, or a cell of this body's own frame (placeCapturedUse). The
    // position is how this body's own signature names it, so that a caller holding its value can
    // read the capture back.
    for (; withAt < withPorts.size(); ++withAt) {
        walk.captured.insert(withPorts[withAt]);
        if (const auto position = capturePositionOf(graph, draft.ref(withPorts[withAt]));
            position.has_value()) {
            walk.capturePositions.emplace(withPorts[withAt], *position);
        }
    }
    for (draft_node_ref_t node : draft.closureNodes()) {
        walk.captured.insert(node);
        if (const auto position = capturePositionOf(graph, draft.ref(node)); position.has_value()) {
            walk.capturePositions.emplace(node, *position);
        }
    }
}

void Builder::addParamUse(
    BodyReach &walk, size_t index, sem::ResourceClass cls, const std::string &name,
    sem::AccessMode mode) const {
    if (index > 0xFF) {
        // A signature numbers its parameters in one byte, so a use through the 256th parameter has
        // no way to be written down. Dropping it would measure the body as reaching less than it
        // does, and a `pure` body would pass on a use nobody recorded. Nothing here is measured
        // instead.
        walk.unplaceable = true;
        return;
    }
    ResourceSignature &out = walk.reach;
    const auto found = std::find_if(out.params.begin(), out.params.end(), [&](const auto &use) {
        return use.index == static_cast<uint8_t>(index) && use.cls == cls && use.name == name;
    });
    if (found == out.params.end()) {
        out.params.push_back(
            ResourceSignature::ParamUse{
                .index = static_cast<uint8_t>(index),
                .cls   = cls,
                .name  = name,
                .mode  = mode});
        return;
    }
    // One parameter can carry more than one resource: the value handed to it is one place, and a
    // `var` parameter is read both as the cell it names and as what the cell holds (a `var` handle
    // parameter handed to a callee that declares its cell, then used as a handle). Two uses of the
    // same resource are one use, and the wider mode is the promise; a use of another class or
    // another resource is another entry, which the signature numbers by the same parameter.
    found->mode = sem::uniteAccess(found->mode, mode);
}

std::optional<std::string> Builder::moduleVariableOf(
    const runtime::GraphTransaction &transaction, draft_node_ref_t port) const {
    // A capture port stands for the node it captured, which may itself be a capture port of the
    // function around: follow the chain to the cell, and ask whether it is a module's variable.
    node_handle_t at = transaction.graph().ref(port);
    for (size_t hops = 0; hops < 64; ++hops) {
        if (const auto cell = moduleVariableResources_.find(at);
            cell != moduleVariableResources_.end()) {
            return cell->second;
        }
        const auto origin = captureOriginOf_.find(at);
        if (origin == captureOriginOf_.end()) {
            return std::nullopt;
        }
        at = origin->second;
    }
    return std::nullopt;
}

void Builder::addAmbientUse(
    BodyReach &walk, const std::string &name, sem::AccessMode mode,
    const sem::ResourceModifiers &modifiers) const {
    walk.touches.push_back(
        BodyReach::Touch{
            .cls       = sem::ResourceClass::Ambient,
            .name      = name,
            .mode      = mode,
            .modifiers = modifiers,
            .ambient   = true,
            .node      = walk.current});
    ResourceSignature &out = walk.reach;
    const auto found = std::find_if(out.ambient.begin(), out.ambient.end(), [&](const auto &use) {
        return use.name == name;
    });
    if (found == out.ambient.end()) {
        out.ambient.push_back(
            ResourceSignature::AmbientUse{.name = name, .mode = mode, .modifiers = modifiers});
        return;
    }
    found->mode      = sem::uniteAccess(found->mode, mode);
    found->modifiers = sem::uniteModifiers(found->modifiers, modifiers);
}

bool Builder::placeCapturedUse(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t captured, sem::AccessMode mode) const {
    // Design principles 3.3, effect masking: a function promises none of its caller's resources,
    // and a value the function makes itself is not one of them. What the resource is, in order:
    //   * a variable of a module's top level: the caller reads the same cell, so it is ambient;
    //   * a capture of this body: the value comes from the graph around it, and this body's own
    //     signature names it by position, so the function holding this value can read it back;
    //   * a value of this body: nothing the caller can reach, so nothing to record.
    if (const auto variable = moduleVariableOf(transaction, captured); variable.has_value()) {
        addAmbientUse(walk, *variable, mode);
        return true;
    }
    if (const auto position = walk.capturePositions.find(captured);
        position != walk.capturePositions.end()) {
        walk.reach.captures.push_back(position->second);
        return true;
    }
    if (nodeGraphOf(transaction.graph().ref(captured)) != graph) {
        return false; // not a node of this body: which resource it is cannot be read from here
    }
    return true; // a value this body computed is no resource: nothing here can outlive the call
}

bool Builder::placeCalleeCapture(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    const compile_graph_ptr_t &callee, size_t position, draft_node_ref_t value) const {
    // One capture of a callee, as this body sees it. A direct call hands its callee's captures in
    // after the declared `with` arguments (addCaptureSite links them, linkCaptureSites places them
    // there), so the caller's node is known; a call through a value does not list them among its
    // inputs, and the value was made in the graph that captured them, so the origin is read from
    // there. The origin then answers the same question a direct use of a capture answers
    // (placeCapturedUse), except that a cell of an enclosing graph is this body's capture of it.
    const auto classify = [&](node_handle_t at, std::string_view name) -> bool {
        if (at == nullptr) {
            return false;
        }
        // A capture that holds a handle is a box this body reads through, whichever way the callee
        // got it: the read crosses the closure boundary as a key, the way a use of the same handle
        // written in this body would (the `ResourceClass::Handle` branch of `reachOfOper` below). A
        // signature names a capture by position and says nothing about what it holds, so the class
        // is read off the origin value itself.
        if (sem::isHandleType(nodeTypeOf(at))) {
            handleAccessKey(walk, graph, transaction, nodeIdOf(at), name);
        }
        if (const auto cell = moduleVariableResources_.find(at);
            cell != moduleVariableResources_.end()) {
            addAmbientUse(walk, cell->second, sem::AccessMode::ReadModifyWrite);
            return true;
        }
        if (const auto port = capturePositionOf(graph, at); port.has_value()) {
            walk.reach.captures.push_back(*port);
            return true;
        }
        if (nodeGraphOf(at) == graph) {
            return placeCapturedUse(
                walk,
                graph,
                transaction,
                nodeIdOf(at),
                sem::AccessMode::ReadModifyWrite);
        }
        // A value of a graph around this one: this body holds it in a capture port of its own.
        const node_handle_t port = capturedCellIn(graph, at);
        if (port == nullptr) {
            return false;
        }
        const auto position = capturePositionOf(graph, port);
        if (!position.has_value()) {
            return false;
        }
        walk.reach.captures.push_back(*position);
        return true;
    };
    if (value != 0 && transaction.graph().alive(value)) {
        return classify(transaction.graph().ref(value), {});
    }
    const auto table = capturedValues_.find(callee.get());
    if (table == capturedValues_.end() || position >= table->second.size()) {
        return false;
    }
    return classify(table->second[position].origin, table->second[position].name);
}

bool Builder::readCalleeSignature(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    const ResourceSignature &sig, size_t calleeWithCount, bool isCall, size_t withArgBase,
    draft_node_ref_t id, const compile_graph_ptr_t &calleeGraph) const {
    // What one node's signature amounts to for this body: its own parameters, in the numbering the
    // callee uses (with parameters first, then ordinary ones -- the same mapping as
    // runtime/resources.cpp fromSignature), read back onto the parameters of this body where the
    // operand is one of them. False when the signature says nothing (Generic), or says something
    // this measurement cannot place: the body is then not measured at all, rather than measured as
    // pure because the walk gave up.
    if (sig.mode != ResourceSignature::Mode::Concrete) {
        return false;
    }
    const auto &draft = transaction.graph();
    const auto norm   = draft.normInputsOf(id);
    const auto with   = draft.withInputsOf(id);
    for (const auto &use : sig.params) {
        draft_node_ref_t operand = 0;
        if (use.index < calleeWithCount) {
            // Where the callee's `with` parameters land among this node's `with` inputs: the shared
            // `withArgBase` (`core::functionValueWithBase`), which is 1 past the value itself when
            // the value is the node's callee and 0 when the node is the callee.
            const size_t at = size_t(use.index) + withArgBase;
            if (at >= with.size()) {
                return false;
            }
            operand = with[at];
        } else {
            const size_t at = size_t(use.index) - calleeWithCount;
            if (at >= norm.size()) {
                return false;
            }
            operand = norm[at];
        }
        // A value handed back for a `var` argument is the argument's own place (a `var` parameter
        // is a value handed in and handed back), so a use through it is a use of the parameter the
        // body was handed, not of a value the body made: read it as that place.
        if (draft_node_ref_t place = 0; placeOfHandedBack(transaction, operand, place)) {
            operand = place;
        }
        if (use.cls == sem::ResourceClass::Handle) {
            handleAccessKey(walk, graph, transaction, operand, use.name, use.mode);
        }
        noteValueTouch(walk, use.cls, use.name, use.mode, operand);
        if (walk.captured.contains(operand)) {
            if (!placeCapturedUse(walk, graph, transaction, operand, use.mode)) {
                return false;
            }
            continue;
        }
        const auto port = walk.ports.find(operand);
        if (port == walk.ports.end()) {
            // The operand is a value the body computed, not one of its caller's: a use through it
            // is not a use of a resource the caller still holds -- except a draft, which a handle
            // computed from a parameter belongs to (see `addDraftUseThroughHandles`).
            if (use.cls == sem::ResourceClass::Handle && use.name == kDraftResourceName) {
                addDraftUseThroughHandles(walk, transaction, use.mode);
            }
            continue;
        }
        addParamUse(walk, port->second, use.cls, use.name, use.mode);
    }
    // What the callee captured. A closure that wrote no clause carries the captures its body was
    // measured to reach, and a call of it through its value is a use of those (design principles
    // 3.3): each is read onto this body, which may find it is a cell of its own -- in which case
    // nothing is reached, and the callee's write stays inside this call.
    for (uint8_t capture : sig.captures) {
        draft_node_ref_t value = 0;
        if (!isCall) {
            // A direct call hands the captures in after the declared `with` arguments.
            const size_t at = calleeWithCount + size_t(capture);
            if (at >= with.size()) {
                return false;
            }
            value = with[at];
        }
        if (!placeCalleeCapture(walk, graph, transaction, calleeGraph, size_t(capture), value)) {
            return false;
        }
    }
    for (const auto &use : sig.ambient) {
        addAmbientUse(walk, use.name, use.mode, use.modifiers);
    }
    for (sem::ResourceClass cls : sig.anyOf) {
        walk.reach.anyOf.push_back(cls);
    }
    if (!sig.anyOf.empty()) {
        walk.unknown.push_back(
            {.node = id, .what = "a call that reaches resources it cannot name"});
    }
    if (sig.allocates) {
        walk.reach.allocates = sig.allocates;
    }
    walk.reach.external = walk.reach.external || sig.external;
    // A call reads the spelling exactly when the callee may: the capability is the signature's, and
    // a caller that does not write it is refused (design principles 9.5).
    walk.reach.spelling = walk.reach.spelling || sig.spelling;
    return true;
}

std::optional<Builder::FunctionValueAt> Builder::functionValueAt(
    const runtime::GraphTransaction &transaction, draft_node_ref_t node,
    const sem::ResourceBinding &where) const {
    // The function value standing at one of a node's operands, found where the graph stores it: the
    // operand the declaration names (a call's callee is the node's first `with`, `With` 0), and the
    // type that operand carries. This is the builder's half of `runtime::clauseOfOperand` /
    // `clauseOfCall`, and it asks the same `core::functionValueClauseAt` for the clause, the base
    // its `with` parameters land at and how many there are -- so the ordering, the effect summary
    // and the footprint cannot come to different answers about one type.
    if (where.kind != sem::ResourceBinding::Kind::Norm &&
        where.kind != sem::ResourceBinding::Kind::With) {
        return std::nullopt;
    }
    const auto &draft  = transaction.graph();
    const auto inputs  = where.kind == sem::ResourceBinding::Kind::Norm
                             ? draft.normInputsOf(node)
                             : draft.withInputsOf(node);
    if (size_t(where.index) >= inputs.size()) {
        return std::nullopt;
    }
    const draft_node_ref_t operand = inputs[size_t(where.index)];
    Type *type                     = nodeTypeOf(draft.ref(operand));
    if (type == nullptr || type->code() != TypeCode::Function) {
        return std::nullopt;
    }
    FunctionValueAt out;
    out.site = camel::core::functionValueClauseAt(
        tt::as_ptr<FunctionType>(type), where.kind, size_t(where.index));
    // The body behind the value, when the program names one statically: what a call through it
    // reaches is measured from there when the type wrote no clause of its own.
    out.body = functionValueGraphOf(draft.ref(operand));
    return out;
}

Builder::OperandReach Builder::readFunctionOperandReach(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t id, const sem::ResourceBinding &where) const {
    if (where.kind != sem::ResourceBinding::Kind::With) {
        // An operator that takes the function as an ordinary operand (`:mark/isolate`) puts its
        // other operands after it, so the callback's parameters do not line up with the node's
        // operands here. What can still be read is the clause itself: one
        // that names nothing (`pure`) has no parameter to place, so the value carries no use and
        // the reading is the empty one -- it is placed, and it placed nothing. A clause that names
        // something keeps the conservative answer, because a use this walk cannot place is not a
        // use that is not there.
        const auto at = functionValueAt(transaction, id, where);
        if (at.has_value() && at->site.clause.has_value() && at->site.clause->pure()) {
            return OperandReach::Placed;
        }
        // A function the program writes where the operator takes it: its body is in hand, so what
        // the operator runs is what that body reaches, and the reach is measured rather than
        // guessed -- the signature a body publishes is the one its own statements were measured to
        // reach (`footprintOf`). Reading it here is what keeps a set a set: without this the value
        // an `edit`/`view` block's fault boundary holds reads as reaching every resource, because
        // the marked call inside it takes the block's closure as an ordinary operand and no clause
        // of the operator says what that closure reaches.
        //
        // The boundary is the closure's own parameters, and it is the scope of this round rather
        // than the shape of the rule: a closure with no parameters is measured as its body reaches,
        // and one that takes any keeps the conservative answer because its footprint is said by the
        // arguments at each call site and this walk has no operand to place them on. Reading that
        // instantiation is a later item; the rule -- a call of a known closure reaches what the
        // closure reaches -- is not narrowed to closures without parameters.
        // Its captures are not placed either -- this path merges a reach, it does not put the
        // closure's resources at anyone's position -- so a closure that captures keeps its capture
        // slots out of the merged set, which is what a reach is.
        if (at.has_value() && at->body != nullptr && at->body->funcType() != nullptr &&
            at->body->funcType()->normTypesCount() == 0 &&
            at->body->funcType()->withTypesCount() == 0) {
            std::vector<std::string> bodyKeys;
            if (const auto measured = footprintOf(at->body.get(), std::nullopt, &bodyKeys);
                measured.has_value()) {
                mergeKnownClosureReach(walk, *measured, bodyKeys);
                return OperandReach::Placed;
            }
        }
        return OperandReach::CannotPlace;
    }
    // The value at the operand the declaration names, read the one way the builder reads one
    // (`functionValueAt`: behind the gates, at the `Norm`/`With` index, through the shared
    // `core::functionValueClauseAt`) -- the same lookup `reachOfCall` makes for a call's callee.
    const auto at = functionValueAt(transaction, id, where);
    if (!at.has_value()) {
        // No value at the operand, or one that is not a function.
        return OperandReach::Unreadable;
    }
    if (!at->site.clause.has_value()) {
        // A parameter of function type that writes no clause promises nothing (`Generic`).
        return OperandReach::Unreadable;
    }
    // The value stands where a call's callee stands and the operator's ordinary operands are the
    // call's arguments (`ElementCalls`, operator_semantics.h): this is `reachOfCall`'s reading.
    if (!readCalleeSignature(
            walk,
            graph,
            transaction,
            *at->site.clause,
            at->site.withCount,
            true,
            at->site.withArgBase,
            id,
            at->body)) {
        return OperandReach::Unreadable;
    }
    return OperandReach::Placed;
}

void Builder::mergeKnownClosureReach(
    BodyReach &walk, const camel::core::sem::ResourceSignature &measured,
    const std::vector<std::string> &handleKeys) const {
    // The closure's own body was measured, so these are the resources it reaches: merged, not
    // placed. Its parameters and captures stay out -- a closure with parameters is not read here
    // (its footprint is said by the arguments at its call site), and a capture is a slot of the
    // closure's own body rather than a position among this node's operands.
    //
    // The boxes the body reaches through a handle go on over the boundary (design principles 158:
    // "握着什么，类型就提到什么 ... 握着句柄在闭包的类型里记为读 ... 经闭包夹带句柄也逃不过足迹").
    // A call of the closure is a read of the box the closure holds, so it has to be ordered with
    // the writes to that box made before it -- which is what a key in this walk is for. Only keys
    // travel: `measured` carries the named resources, and a name reached inside a body is that
    // body's, while a handle is a box the program made and both sides can name (the walk records
    // no key for anything else, `keyed` in `footprintOf`).
    for (const std::string &key : handleKeys) {
        if (!key.empty()) {
            walk.valueKeys.push_back(key);
            walk.valueModes.push_back(sem::AccessMode::ReadModifyWrite);
        }
    }
    for (const auto &use : measured.ambient) {
        addAmbientUse(walk, use.name, use.mode, use.modifiers);
    }
    for (sem::ResourceClass cls : measured.anyOf) {
        walk.reach.anyOf.push_back(cls);
    }
    if (measured.allocates) {
        walk.reach.allocates = measured.allocates;
    }
    walk.reach.external = walk.reach.external || measured.external;
    walk.reach.spelling = walk.reach.spelling || measured.spelling;
}

void Builder::readUnknownValue(BodyReach &walk) const {
    // A signature that says nothing promises nothing, and what a call through it reaches is the
    // instantiation's: any instantiation may write a cell or print. Read conservatively
    // (resource_semantics.h, `Generic`) rather than as touching nothing -- a body is never measured
    // as pure because the walk found a signature it could not read. What has such a signature is a
    // parameter of function type that writes no clause of its own (resource-generic, design
    // principles 3.3): a function that wrote a clause carries the clause, and a function that wrote
    // none carries the set its own body was measured to reach, so those two are read above.
    walk.unknown.push_back(
        {.node = walk.current, .what = "a call through a value that names no clause"});
    for (sem::ResourceClass cls :
         {sem::ResourceClass::Variable,
          sem::ResourceClass::Object,
          sem::ResourceClass::Foreign,
          sem::ResourceClass::Ambient,
          sem::ResourceClass::Handle}) {
        walk.reach.anyOf.push_back(cls);
    }
    walk.reach.external = true;
    // The spelling is *not* read conservatively here, unlike the resources above. What a signature
    // nobody wrote may reach is unbounded, so a body has to be measured as reaching everything;
    // the spelling is not like that: the guarantee 9.5 makes is about the body's own text, and
    // `covers` refuses a value that may read spelling where a signature does not promise it -- so a
    // function handed in is caught where it is handed in, and not again here for every body that
    // calls it through a parameter.
}

std::optional<sem::ResultAlias> Builder::resultAliasOf(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t id) const {
    // How a node's result relates to its operands, read from what the node names: an operator's
    // declaration, a callee's signature (the clause it wrote, or what its body was measured to
    // reach), or the signature of the function value a call goes through. `nullopt` for a node
    // that runs nothing -- a port, a gate, a constant -- whose value is simply its own.
    const auto &draft = transaction.graph();
    const auto kind   = nodeKindOf(draft.ref(id));
    if (kind == runtime::GCNodeKind::Oper) {
        const oper_idx_ptr_t *op = graph->operTarget(draft.ref(id));
        // A call a pass wrote by URI alone records no declaration here: no operator answers for it,
        // so the value is read as its own, the answer a node that runs nothing gets just below.
        if (op == nullptr) {
            return std::nullopt;
        }
        const auto &table = camel::core::OperatorTable::instance();
        if (const auto found = table.lookup(std::string((*op)->uri())); found.has_value()) {
            if (const auto *facts = table.semantics(*found); facts != nullptr && facts->resources) {
                return facts->resources->result;
            }
        }
        // An operator that declares nothing may answer anything one of its operands holds.
        return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    }
    if (kind == runtime::GCNodeKind::Func) {
        const compile_graph_ptr_t callee = graph->funcTarget(draft.ref(id));
        if (callee == nullptr || callee->funcType() == nullptr) {
            return std::nullopt;
        }
        if (inferredSignatures_.contains(callee.get())) {
            const auto inferred = inferredResources_.find(callee.get());
            if (inferred != inferredResources_.end()) {
                return inferred->second.result;
            }
        }
        const ResourceSignature &sig = callee->funcType()->resources();
        if (sig.mode != ResourceSignature::Mode::Concrete) {
            return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
        }
        return sig.result;
    }
    if (kind == runtime::GCNodeKind::Call) {
        // The result a call through a value names, read off the same value the builder's one operand
        // lookup finds (`functionValueAt`), so this answer and the clause answer come from one place.
        const auto at = functionValueAt(
            transaction, id,
            camel::core::sem::ResourceBinding{.kind = sem::ResourceBinding::Kind::With});
        if (!at.has_value()) {
            return std::nullopt;
        }
        if (!at->site.clause.has_value()) {
            return sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
        }
        return at->site.clause->result;
    }
    return std::nullopt;
}

void Builder::addDraftUseThroughHandles(
    BodyReach &walk, const runtime::GraphTransaction &transaction, sem::AccessMode mode) const {
    // A handle taken from a draft is an access to the draft (`draftKeyOf`), and a body that
    // edits through a handle it computed from one of its parameters (`nodes(g)[i]` of a `g` it was
    // handed) edits the draft that parameter came from. The use is written on the parameters that
    // can hold a handle, by type, as a call that takes a handle is ordered by type
    // (`reachOfFunc`): without it the body measures as pure and a call of it whose result nothing
    // reads is dropped with its edits.
    const auto &draft = transaction.graph();
    for (const auto &[port, index] : walk.ports) {
        if (!draft.alive(port)) {
            continue;
        }
        if (mentionsGraphHandle(valueTypeOf(nodeTypeOf(draft.ref(port))))) {
            addParamUse(walk, index, sem::ResourceClass::Handle, kDraftResourceName, mode);
        }
    }
}

void Builder::noteValueTouch(
    BodyReach &walk, sem::ResourceClass cls, const std::string &name, sem::AccessMode mode,
    draft_node_ref_t value) const {
    // Only a resource that is a value with an identity can be locked by that value: a handle and
    // a foreign resource. A variable or an object is a cell of the frame, and an ambient resource
    // is noted where its name is added (addAmbientUse).
    if (cls != sem::ResourceClass::Handle && cls != sem::ResourceClass::Foreign) {
        return;
    }
    walk.touches.push_back(
        BodyReach::Touch{
            .cls   = cls,
            .name  = name,
            .mode  = mode,
            .value = value,
            .node  = walk.current});
}

void Builder::handleAccessKey(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t value, std::string_view resourceName,
    camel::core::sem::AccessMode mode) const {
    // A handle access names a value, not a parameter of this body (design effects plan 3.2): the
    // key is the container that value belongs to, read off it (handleKeyOf), and it is read before
    // any port test, because a handle this body made itself is no port of the caller and still has
    // to meet the other operations on the one box it names. A value the walk cannot pin to one
    // handle pushes an empty key, which the record reads as reaching any resource of its class
    // (design principles 3.3) rather than as reaching nothing.
    //
    // a handle taken from a draft is an access to the draft, not to its value, so the
    // draft's one key stands here instead of the handle's (draftKeyOf). `erase(n)` inside a
    // callback and `commit(d)` beside it then name one resource and are ordered by it.
    std::string key;
    const bool keyed = resourceName == kDraftResourceName
                           ? draftKeyOf(walk, graph, transaction, value, key)
                           : handleKeyOf(walk, graph, transaction, value, key);
    walk.valueKeys.push_back(keyed ? std::move(key) : std::string());
    walk.valueModes.push_back(mode);
}

bool Builder::placeOfHandedBack(
    const runtime::GraphTransaction &transaction, draft_node_ref_t value,
    draft_node_ref_t &place) const {
    // A `var` parameter is a value handed in and handed back (design principles 3.5): what a call
    // hands back for one of its `var` arguments is the caller's own place, not a value the callee
    // made. The builder knows the place -- it is the node the call received for that argument --
    // and records it when the call is built (handedBackPlaces_), because nothing in the returned
    // value says which argument it came from: it is a part of the call's pack, and a pack part of a
    // `var` argument reads as a value made here unless it is read back as the place it is.
    //
    // Followed to the end of the chain: `g(r)` then `h(r)` hands the same place back twice, and a
    // body that reads it after either call reads the parameter.
    const auto &draft = transaction.graph();
    draft_node_ref_t at = value;
    bool followed         = false;
    for (size_t hops = 0; hops < 64 && draft.alive(at); ++hops) {
        const auto found = handedBackPlaces_.find(draft.ref(at));
        if (found == handedBackPlaces_.end()) {
            break;
        }
        at       = nodeIdOf(found->second);
        followed = true;
    }
    place = at;
    return followed;
}

bool Builder::handleKeyOf(
    BodyReach &walk, DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction,
    draft_node_ref_t value, std::string &key, draft_node_ref_t *root) const {
    // The resource a handle value names (design effects plan 3.2: the key is the handle's value).
    // The value is followed through the nodes that only name the same handle again -- a gate, a
    // copy, and a result the operator says is the operand it was handed -- until it lands on a
    // parameter of this body, on one of its captures, or on a node that made the handle itself.
    // Two uses with one key reach one box; two uses with two keys are two references, whose
    // operations keep no order between them. A key a body received is the handle's type rather
    // than its position (handleOrderKeyOf): two same-typed names may name one box, and the body
    // cannot prove they do not.
    const auto &draft = transaction.graph();
    std::unordered_set<draft_node_ref_t> seen;
    while (draft.alive(value) && seen.insert(value).second) {
        if (const auto port = walk.ports.find(value); port != walk.ports.end()) {
            key = handleOrderKeyOf(nodeTypeOf(draft.ref(value)), std::format("p{}", port->second));
            if (root != nullptr) {
                *root = value;
            }
            return true;
        }
        if (walk.captured.contains(value)) {
            const auto at = walk.capturePositions.find(value);
            if (at == walk.capturePositions.end()) {
                return false;
            }
            key = handleOrderKeyOf(
                nodeTypeOf(draft.ref(value)),
                std::format("c{}", static_cast<unsigned>(at->second)));
            if (root != nullptr) {
                *root = value;
            }
            return true;
        }
        const node_handle_t node = draft.ref(value);
        if (nodeGraphOf(node) != graph) {
            // A value of a graph around this one: this body holds it in a capture port of its own.
            const node_handle_t port = capturedCellIn(graph, node);
            const auto at =
                port == nullptr ? std::optional<uint8_t>() : capturePositionOf(graph, port);
            if (!at.has_value()) {
                return false;
            }
            key =
                handleOrderKeyOf(nodeTypeOf(port), std::format("c{}", static_cast<unsigned>(*at)));
            if (root != nullptr) {
                *root = nodeIdOf(port);
            }
            return true;
        }
        const auto kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Gate || isCopyNode(node)) {
            const auto in = draft.normInputsOf(value);
            if (in.empty()) {
                return false;
            }
            value = in[0];
            continue;
        }
        // A value handed back for a `var` argument is the argument's place (a `var` parameter is a
        // value handed in and handed back): the box it names is the caller's, so the key is the
        // parameter's, not a key of a box the body made (placeOfHandedBack).
        if (draft_node_ref_t place = 0; placeOfHandedBack(transaction, value, place)) {
            value = place;
            continue;
        }
        const auto alias = resultAliasOf(graph, transaction, value);
        if (alias.has_value()) {
            if (alias->kind == sem::ResultAlias::Kind::Same ||
                alias->kind == sem::ResultAlias::Kind::View) {
                const auto in = draft.normInputsOf(value);
                if (alias->operand >= in.size()) {
                    return false;
                }
                value = in[alias->operand];
                continue;
            }
            if (alias->kind != sem::ResultAlias::Kind::Fresh) {
                // The result may be a value one of its operands holds, so this cannot say which
                // one handle it names.
                return false;
            }
        }
        key = std::format("h{}", static_cast<unsigned>(value));
        if (root != nullptr) {
            *root = value;
        }
        return true;
    }
    return false;
}

bool Builder::draftKeyOf(
    BodyReach &, DraftGraphBuilder *, const runtime::GraphTransaction &, draft_node_ref_t,
    std::string &key) const {
    // "a read or a write on a handle taken from a draft is an access to the draft" --
    // so the resource is the draft, and one body has one draft it speaks of. Keying the access by
    // the handle's value instead (the `h<value>` `handleKeyOf` gives) made `erase(n)` inside a
    // callback and `commit(d)` beside it two resources: the draft was committed before the
    // callback's edit ran, and `graph.erase` answered "the draft was committed or aborted already"
    // that way. The handle a statement took from the draft
    // is a node handle, and which draft it came from cannot be proved once it has been through a
    // callback parameter, so the one key stands for the draft of this body. Two drafts open in one
    // body are then read as one: that is the conservative side (an order edge added, never one
    // dropped), the side an undeclared operator already takes.
    key = "d";
    return true;
}

bool Builder::reachOfOper(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
    draft_node_ref_t id) const {
    const auto &draft      = transaction.graph();
    const oper_idx_ptr_t *op = graph->operTarget(draft.ref(id));
    // An operator's resources are in the operator table, not on its type
    // (runtime/resources.cpp oper reads them the same way): what the table declares, and otherwise
    // the conservative reading of the effect its record states.
    const auto &table = camel::core::OperatorTable::instance();
    // A call written by the operator's identity alone (a construction or a member read the front
    // end writes without resolving a declaration) records no declaration here, but its payload
    // names the operator, and the table answers for that operator all the same.
    std::string uri;
    if (op != nullptr) {
        uri = std::string((*op)->uri());
    } else {
        const auto payload = draft.payloadOf(id);
        if (payload.size() < sizeof(runtime::GCOperBody)) {
            return false;
        }
        const camel::core::OperId named =
            reinterpret_cast<const runtime::GCOperBody *>(payload.data())->oper;
        if (named == camel::core::kNoOper) {
            return false;
        }
        uri = std::string(table.uri(named));
    }
    sem::ResourceSpec spec;
    bool declared = false;
    if (const auto found = table.lookup(uri); found.has_value()) {
        if (const auto *facts = table.semantics(*found); facts != nullptr && facts->resources) {
            spec     = *facts->resources;
            declared = true;
        }
    }
    if (!declared) {
        // The word is read back as the record states it: `pure` is the empty access list, and
        // `Effectful` (or a clause nobody stated) is the one that reaches outside the program
        // (design principles 3.3). A draft node is not something a fact can be anchored on.
        const sem::Effect effect = table.effectOf(uri);
        if (effect == sem::Effect::Undeclared) {
            walk.unknown.push_back(
                {.node = id, .what = "the operator '" + uri + "' has no effect record"});
        }
        spec = sem::conservativeResources(
            draft.normInputsOf(id).size(),
            draft.withInputsOf(id).size(),
            effect == sem::Effect::Pure,
            effect == sem::Effect::Effectful || effect == sem::Effect::Undeclared);
    }
    if (spec.functionOperand) {
        // The accesses are the function operand's (design principles 3.3), so
        // they are read off that value's type -- the same reading `reachOfCall` makes for a call
        // through a value, with the value standing where the call's value does. A value that is
        // not there, is not a function, or whose type writes no clause promises nothing and is
        // read conservatively.
        //
        // The operator's own accesses are read below as well: a node's effect is the union of the
        // two statements, and an operator that touches a driver itself *and* runs the function it
        // is handed reaches both (design principles 3.3).
        switch (readFunctionOperandReach(walk, graph, transaction, id, *spec.functionOperand)) {
        case OperandReach::Placed:
            break;
        case OperandReach::Unreadable:
            readUnknownValue(walk);
            break;
        case OperandReach::CannotPlace:
            // A use this walk cannot place is not a use that is not there: the runtime records the
            // operand it cannot read as "some resource" (`Resolver::fromFunctionOperand` does the
            // same), so the builder records the same value rather than measuring the body as if the
            // callback touched nothing.
            readUnknownValue(walk);
            break;
        }
    }
    for (const sem::ResourceAccess &access : spec.accesses) {
        if (access.binding.kind == sem::ResourceBinding::Kind::Ambient) {
            addAmbientUse(walk, access.resource.name, access.mode, access.modifiers);
            continue;
        }
        if (access.binding.kind == sem::ResourceBinding::Kind::Capture) {
            // Which capture of this graph an operator's own footprint names is a position in that
            // footprint, not the position of one of this graph's capture ports: the two do not
            // correspond, so the use cannot be placed from here.
            return false;
        }
        const bool isWith = access.binding.kind == sem::ResourceBinding::Kind::With;
        const auto inputs = isWith ? draft.withInputsOf(id) : draft.normInputsOf(id);
        // A call through a value keeps the value itself as its first `with` input, so its `with`
        // operands start after it. An operator node has no callee among its inputs -- what it calls
        // is the operator the table holds -- and its `with` operands are the call's `with`
        // arguments as written. Reading the node's kind is what runtime/resources.cpp does for the
        // same mapping; counting the callee on an operator node costs the whole body its
        // measurement (the operand lands past the last `with` input and the walk gives up).
        const bool isCall = nodeKindOf(draft.ref(id)) == runtime::GCNodeKind::Call;
        const size_t at   = size_t(access.binding.index) + (isWith && isCall ? 1 : 0);
        if (at >= inputs.size()) {
            return false;
        }
        // A value handed back for a `var` argument is the argument's own place (a `var` parameter
        // is a value handed in and handed back), so an access through it is an access through the
        // parameter it was handed, not through a value this body made (placeOfHandedBack).
        draft_node_ref_t operand = inputs[at];
        if (draft_node_ref_t place = 0; placeOfHandedBack(transaction, operand, place)) {
            operand = place;
        }
        if (access.resource.cls == sem::ResourceClass::Handle) {
            handleAccessKey(
                walk,
                graph,
                transaction,
                operand,
                access.resource.name,
                access.mode);
        }
        // A cell this body made itself (`var v = ...` written here) is a resource of the body's
        // own, and one that is neither a port of its caller nor one of its captures: the two tests
        // below place an access on a parameter or on a capture, so this one fell through them and
        // reached nothing at all. It is the box the body holds, and the ordering is the only reader
        // of `valueKeys` (`footprintOf`: "They are not part of the signature ... and only the
        // ordering of the effects on one resource reads them"), so the access is written there,
        // keyed the one way a handle is keyed (`handleKeyOf`: one key per box) and not into
        // `walk.reach`: a cell of its own is no effect of the body and no clause of its type is
        // widened by reading it. Two accesses on one cell then carry one key and the statements
        // between them can be ordered; two cells stay two keys and keep no order, as they keep none
        // today.
        if (access.resource.cls == sem::ResourceClass::Variable) {
            const node_handle_t cell = draft.ref(operand);
            // A `var` cell is a port of the body that made it, which is what the draft keeps it as
            // (a `let` binds a value and stays a Data node, so it is no cell of anybody), and the
            // two exclusions after that test are the ones the tests below make: a cell this body
            // was handed as a parameter or took as a capture is placed by them.
            const bool localCell = nodeGraphOf(cell) == graph &&
                                   nodeKindOf(cell) == runtime::GCNodeKind::Port &&
                                   walk.ports.find(operand) == walk.ports.end() &&
                                   !walk.captured.contains(operand);
            if (localCell) {
                std::string key;
                const bool keyed = handleKeyOf(walk, graph, transaction, operand, key);
                walk.valueKeys.push_back(keyed ? std::move(key) : std::string());
                continue;
            }
        }
        noteValueTouch(walk, access.resource.cls, access.resource.name, access.mode, operand);
        if (walk.captured.contains(operand)) {
            if (!placeCapturedUse(walk, graph, transaction, operand, access.mode)) {
                return false;
            }
            continue;
        }
        const auto port = walk.ports.find(operand);
        if (port == walk.ports.end()) {
            // a value the body computed, not one of its caller's; a draft is the exception
            if (access.resource.cls == sem::ResourceClass::Handle &&
                access.resource.name == kDraftResourceName) {
                addDraftUseThroughHandles(walk, transaction, access.mode);
            }
            continue;
        }
        addParamUse(walk, port->second, access.resource.cls, access.resource.name, access.mode);
    }
    walk.reach.external = walk.reach.external || spec.externalEffect;
    // What the operator says about the spelling of the program is declared once, in its spec, the
    // way its accesses are (design principles 9.5): a body that calls one of these reads it.
    walk.reach.spelling = walk.reach.spelling || spec.spelling;
    return true;
}

bool Builder::reachOfFunc(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
    draft_node_ref_t id) const {
    const auto &draft                = transaction.graph();
    const compile_graph_ptr_t callee = graph->funcTarget(draft.ref(id));
    if (callee == nullptr) {
        return false;
    }
    const FunctionType *calleeType = callee->funcType();
    if (calleeType == nullptr) {
        return false;
    }
    // A call to a body that is still being written is a call inside the cycle that body closes: the
    // reach it should read is the least fixed point's current value, which starts at the empty set
    // and grows with what the body itself writes, not the unknown a call with no measurement reads
    // (design principles 3.3: the reach of the bodies of one strongly connected component is the
    // least fixed point of the component's walk). Reading it as unknown made a pure recursive
    // function's footprint unnameable -- `anyOf` -- and that is a fact about the cycle, not about a
    // resource.
    if (const auto inProgress = inProgressReach_.find(callee.get());
        inProgress != inProgressReach_.end()) {
        measuredThroughOpenCallee_ = true;
        return readCalleeSignature(
            walk,
            graph,
            transaction,
            inProgress->second,
            calleeType->withTypesCount(),
            false,
            /*withArgBase=*/0,
            id,
            callee);
    }
    if (const auto state = bodyStates_.find(callee.get());
        state != bodyStates_.end() && state->second == BodyState::Open) {
        // The first call of the cycle: the fixed point starts at bottom, so the body contributes
        // nothing yet. The entry stays for the rest of this build, which is what a later caller in
        // the same component -- and this body's own settled walk -- reads; the settle replaces it
        // with the value the whole component converges to.
        measuredThroughOpenCallee_ = true;
        const auto seeded          = inProgressReach_.try_emplace(callee.get(), emptyReach());
        return readCalleeSignature(
            walk,
            graph,
            transaction,
            seeded.first->second,
            calleeType->withTypesCount(),
            false,
            /*withArgBase=*/0,
            id,
            callee);
    }
    // A call reads the signature of the function it calls -- the clause it wrote, or, when it wrote
    // none, the set its body was measured to reach (design principles 3.3). A call through a value
    // reads the same signature below, so a function's resources have one reading and both paths
    // take it. A function that wrote no clause keeps its measurement in the fixpoint while that is
    // still running, which is what a caller has to read then; a signature that says nothing at all
    // is the one a function-type parameter has, and what the call reaches is the instantiation's,
    // so it is read conservatively rather than as reaching nothing.
    const auto inferred = inferredSignatures_.contains(callee.get())
                              ? inferredResources_.find(callee.get())
                              : inferredResources_.end();
    if (inferred != inferredResources_.end()) {
        return readCalleeSignature(
            walk,
            graph,
            transaction,
            inferred->second,
            calleeType->withTypesCount(),
            false,
            /*withArgBase=*/0,
            id,
            callee);
    }
    if (calleeType->resources().mode != ResourceSignature::Mode::Concrete) {
        // A signature that promises nothing about its resources still says whether it reads the
        // spelling: a declaration that writes the capability and nothing else (`f! spelling`) is
        // Generic and carries it, and a caller has to know (design principles 9.5).
        walk.reach.spelling = walk.reach.spelling || calleeType->resources().spelling;
        readUnknownValue(walk);
        return true;
    }
    return readCalleeSignature(
        walk,
        graph,
        transaction,
        calleeType->resources(),
        calleeType->withTypesCount(),
        false,
        /*withArgBase=*/0,
        id,
        callee);
}

bool Builder::reachOfCall(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
    draft_node_ref_t id) const {
    // A call through a function value: what it runs is the value's signature, which is the first
    // `with` input of the call (isEffectNode reads it the same way, through `functionValueAt`). A
    // value of a function that wrote no clause carries the set its body was measured to reach; the
    // only function type that says nothing is a parameter of function type, whose clause the callee
    // writes at each instantiation -- so this is read conservatively.
    const auto at = functionValueAt(
        transaction, id, camel::core::sem::ResourceBinding{.kind = sem::ResourceBinding::Kind::With});
    if (!at.has_value()) {
        return false;
    }
    if (!at->site.clause.has_value()) {
        // A value whose body is in hand is measured from that body, the same rule an operator's
        // function operand takes in `readFunctionOperandReach`: what a call of a closure the
        // program writes here reaches is what the closure's own statements reach. It is the
        // general rule about a known closure (a body measured, not a signature guessed), and the
        // two places read it because a closure reaches a call by both roads -- as a call's callee
        // and as a higher-order operator's operand.
        if (at->body != nullptr && at->body->funcType() != nullptr &&
            at->body->funcType()->normTypesCount() == 0 &&
            at->body->funcType()->withTypesCount() == 0) {
            std::vector<std::string> bodyKeys;
            if (const auto measured = footprintOf(at->body.get(), std::nullopt, &bodyKeys);
                measured.has_value()) {
                mergeKnownClosureReach(walk, *measured, bodyKeys);
                return true;
            }
        }
        readUnknownValue(walk);
        return true;
    }
    return readCalleeSignature(
        walk,
        graph,
        transaction,
        *at->site.clause,
        at->site.withCount,
        true,
        at->site.withArgBase,
        id,
        at->body);
}

bool Builder::reachOfIterable(
    DraftGraphBuilder *graph, const runtime::GraphTransaction &transaction, BodyReach &walk,
    draft_node_ref_t id) const {
    (void)graph;
    const auto &draft              = transaction.graph();
    const runtime::GCNodeKind kind = nodeKindOf(draft.ref(id));
    bool iterates                  = kind == runtime::GCNodeKind::Each;
    if (kind == runtime::GCNodeKind::Loop) {
        const std::span<const std::byte> payload = draft.payloadOf(id);
        if (payload.size() < sizeof(runtime::GCLoopBody)) {
            return true;
        }
        iterates = camel::core::loopHasIterable(
            reinterpret_cast<const runtime::GCLoopBody *>(payload.data())->kind);
    }
    if (!iterates) {
        return true;
    }
    const auto inputs = draft.normInputsOf(id);
    if (inputs.empty()) {
        return true;
    }
    Type *spaceType = nodeTypeOf(draft.ref(inputs.front()));
    // The touches this node records name the consumer itself: a pull is one access of the whole
    // segment, and an access recorded without its node would lose the ordering's anchor.
    const draft_node_ref_t previous = walk.current;
    walk.current                    = id;
    forEachStreamInSpace(spaceType, [&](const StreamType *stream) {
        const sem::ResourceSignature &sig = stream->resources();
        if (sig.mode == sem::ResourceSignature::Mode::Generic || !sig.params.empty() ||
            !sig.captures.empty()) {
            // A stream that writes no clause is open about what its pull reaches: what it reaches
            // may be any resource, exactly as a call through a function value that names no clause.
            walk.unknown.push_back({.node = id, .what = "a stream whose type names no resources"});
            for (sem::ResourceClass cls :
                 {sem::ResourceClass::Variable,
                  sem::ResourceClass::Object,
                  sem::ResourceClass::Foreign,
                  sem::ResourceClass::Ambient,
                  sem::ResourceClass::Handle}) {
                walk.reach.anyOf.push_back(cls);
            }
            walk.reach.external = true;
            return;
        }
        for (const auto &use : sig.ambient) {
            addAmbientUse(walk, use.name, use.mode, use.modifiers);
        }
        for (sem::ResourceClass cls : sig.anyOf) {
            walk.reach.anyOf.push_back(cls);
        }
        if (sig.allocates) {
            walk.reach.allocates = sig.allocates;
        }
        walk.reach.external = walk.reach.external || sig.external;
        walk.reach.spelling = walk.reach.spelling || sig.spelling;
    });
    walk.current = previous;
    return true;
}

std::optional<camel::core::sem::ResourceSignature> Builder::footprintOf(
    DraftGraphBuilder *graph, std::optional<draft_node_ref_t> only,
    std::vector<std::string> *valueKeys, std::vector<camel::core::sem::AccessMode> *valueModes,
    std::optional<draft_node_ref_t> regionOwner) const {
    // A body whose reach is being measured already: the call that asked for it again stands inside
    // the very measurement it would start, so measuring it would measure the same statements until
    // the stack ends -- a recursion, direct (`func f() { f() }`) or through a function value
    // another body calls (`via(step, n)` reaching `step` again through its parameter). What
    // re-entering contributes is what the body's own statements already contribute, so the re-entry
    // answers "nothing" and the outer measurement stands as the whole of it: the least fixpoint,
    // which is the same reading the fixpoint over a body's effects takes (`settleEffectfulGraphs`).
    if (std::ranges::find(measuringReach_, graph) != measuringReach_.end()) {
        if (valueKeys != nullptr) {
            valueKeys->clear();
        }
        if (valueModes != nullptr) {
            valueModes->clear();
        }
        camel::core::sem::ResourceSignature nothing;
        nothing.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
        return nothing;
    }
    measuringReach_.push_back(graph);
    const struct PopMeasured {
        std::vector<DraftGraphBuilder *> &stack;
        ~PopMeasured() { stack.pop_back(); }
    } popMeasured{measuringReach_};
    FunctionType *type = graph->funcType();
    if (type == nullptr) {
        return std::nullopt; // the body did not build (an error was reported)
    }
    const runtime::GraphTransaction &transaction = graph->transaction();
    const auto &draft                            = transaction.graph();
    BodyReach walk;
    walk.reach.mode = ResourceSignature::Mode::Concrete;
    // The result part is the conservative answer, not the default a `Fresh` result would claim: the
    // runtime reads this on the type once the measurement is published there, and a body that
    // returns the caller's cell is not a body whose result nothing else refers to.
    walk.reach.result = sem::ResultAlias{.kind = sem::ResultAlias::Kind::Unknown};
    numberBodyPorts(walk, graph, transaction, *type);
    // One node's own reach, asked for by the report of a violation or by the ordering of the
    // effects on one resource, is one node's walk: nothing else of the body is looked at.
    const auto walkNode = [&](draft_node_ref_t id) {
        switch (nodeKindOf(draft.ref(id))) {
        case runtime::GCNodeKind::Oper:
            return reachOfOper(graph, transaction, walk, id);
        case runtime::GCNodeKind::Func:
            return reachOfFunc(graph, transaction, walk, id);
        case runtime::GCNodeKind::Call:
            return reachOfCall(graph, transaction, walk, id);
        case runtime::GCNodeKind::Loop:
        case runtime::GCNodeKind::Each:
            return reachOfIterable(graph, transaction, walk, id);
        default:
            return true;
        }
    };
    if (only.has_value()) {
        if (!draft.alive(*only) || !walkNode(*only)) {
            return std::nullopt;
        }
    }
    if (regionOwner.has_value()) {
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            // A region's nodes are the operations it runs; its owner node is the operation that
            // starts it and is walked above (or by the whole-body loop below), not a member.
            for (uint32_t region = draft.nodeRegion(id); region != 0;
                 region          = draft.region(region).parent) {
                if (draft.region(region).owner == *regionOwner) {
                    if (!walkNode(id)) {
                        return std::nullopt;
                    }
                    break;
                }
            }
        }
    }
    if (!only.has_value() && !regionOwner.has_value()) {
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (draft.alive(id) && !walkNode(id)) {
                return std::nullopt;
            }
        }
    }
    if (walk.unplaceable) {
        return std::nullopt; // see addParamUse: nothing here is measured, rather than too little
    }
    if (valueKeys != nullptr) {
        // The resources this walk named by value (design effects plan 3.2). They are not part of
        // the signature -- a signature names its resources by parameter -- and only the ordering of
        // the effects on one resource reads them.
        *valueKeys = std::move(walk.valueKeys);
    }
    if (valueModes != nullptr) {
        *valueModes = std::move(walk.valueModes);
    }
    std::sort(walk.reach.params.begin(), walk.reach.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        return a.name < b.name;
    });
    std::sort(
        walk.reach.ambient.begin(),
        walk.reach.ambient.end(),
        [](const auto &a, const auto &b) { return a.name < b.name; });
    std::sort(walk.reach.anyOf.begin(), walk.reach.anyOf.end());
    walk.reach.anyOf.erase(
        std::unique(walk.reach.anyOf.begin(), walk.reach.anyOf.end()),
        walk.reach.anyOf.end());
    std::sort(walk.reach.captures.begin(), walk.reach.captures.end());
    walk.reach.captures.erase(
        std::unique(walk.reach.captures.begin(), walk.reach.captures.end()),
        walk.reach.captures.end());
    return walk.reach;
}

void Builder::resolvePureStreamProducers(const compile_graph_ptr_t &graph) {
    // A repetition over a stream runs its body and condition on every pull, and pulling the stream
    // it delivers consumes its space. Where the body and condition reach nothing, what those pulls
    // reach is exactly what the space's pulls reach. Filling the delivered stream from the space
    // lets a JOIN that follows it be measured as one producer; an open repetition inside the JOIN
    // otherwise reads as reaching anything, and the function's open return stays unresolved.
    //
    // The body and condition are measured here, after the bodies they call are built, so a pure
    // repetition is not missed because one of its callees had not settled when it was written. A
    // body that reaches anything at all keeps the open signature: a stream type cannot name a
    // parameter or a captured value, and leaving it open is the conservative reading.
    if (graph == nullptr) {
        return;
    }
    const auto &draft = graph->transaction().graph();
    bool changed      = true;
    while (changed) {
        changed = false;
        for (runtime::gc_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            node_handle_t node = graph->view().ref(id);
            if (node == nullptr) {
                continue;
            }
            Type *type = nodeTypeOf(node);
            if (type == nullptr || type->code() != TypeCode::Stream) {
                continue;
            }
            auto *out = tt::as_ptr<StreamType>(type);
            if (out->resources().mode != sem::ResourceSignature::Mode::Generic) {
                continue;
            }
            const runtime::GCNodeKind kind = nodeKindOf(node);
            if (kind != runtime::GCNodeKind::Loop && kind != runtime::GCNodeKind::Each &&
                kind != runtime::GCNodeKind::Join) {
                continue;
            }
            sem::ResourceSignature resources;
            if (kind == runtime::GCNodeKind::Join) {
                // A JOIN runs both segments. Measuring it after the producers inside its segments
                // settled reads the receiver's pull and the function's answer together.
                const auto measured = footprintOf(graph.get(), std::nullopt, nullptr, nullptr, id);
                if (!measured || measured->mode != sem::ResourceSignature::Mode::Concrete ||
                    !measured->params.empty() || !measured->captures.empty() ||
                    !measured->ambient.empty() || !measured->anyOf.empty() ||
                    measured->allocates.has_value() || measured->external || measured->spelling) {
                    continue;
                }
                resources = *measured;
            } else {
                const auto inputs = draft.normInputsOf(id);
                if (inputs.empty()) {
                    continue;
                }
                Type *spaceType = nodeTypeOf(graph->view().ref(inputs.front()));
                if (spaceType == nullptr) {
                    continue;
                }
                if (spaceType->code() == TypeCode::Stream) {
                    const auto *space = tt::as_ptr<StreamType>(spaceType);
                    if (space->resources().mode != sem::ResourceSignature::Mode::Concrete ||
                        !space->resources().params.empty() ||
                        !space->resources().captures.empty()) {
                        continue;
                    }
                    resources = space->resources();
                } else {
                    // A counted or `while` space has no stream input: what its pulls reach is what
                    // its body and condition reach, which this walk does not read yet.
                    continue;
                }
                const auto measured = footprintOf(graph.get(), std::nullopt, nullptr, nullptr, id);
                if (!measured || measured->mode != sem::ResourceSignature::Mode::Concrete ||
                    !measured->params.empty() || !measured->captures.empty() ||
                    !measured->ambient.empty() || !measured->anyOf.empty() ||
                    measured->allocates.has_value() || measured->external || measured->spelling) {
                    continue;
                }
            }
            Type *filled = StreamType::create(out->elemType(), resources, out->terminalType());
            setNodeType(node, filled);
            changed = true;
        }
    }
}

void Builder::resolveOpenReturnStream(const compile_graph_ptr_t &graph) {
    if (graph == nullptr || graph->funcType() == nullptr) {
        return;
    }
    Type *exitType = graph->funcType()->exitType();
    if (exitType == nullptr || exitType->code() != TypeCode::Stream) {
        return;
    }
    const auto *open = tt::as_ptr<StreamType>(exitType);
    // An open stream is the one that wrote no resource clause at all. A stream that names a
    // capability while leaving its resources open is not a resource variable to fill from a body.
    const sem::ResourceSignature &declared = open->resources();
    if (declared.mode != sem::ResourceSignature::Mode::Generic || !declared.params.empty() ||
        !declared.captures.empty() || !declared.ambient.empty() || !declared.anyOf.empty() ||
        declared.allocates.has_value() || declared.external || declared.spelling ||
        containsTypeVar(open->elemType())) {
        return;
    }
    resolvePureStreamProducers(graph);
    const auto &view                      = graph->view();
    const runtime::gc_node_ref_t returned = view.returnNode();
    if (returned == runtime::kInvalidNodeRef) {
        return;
    }
    node_handle_t value = behindSyncGate(view.ref(returned));
    if (value == nullptr) {
        return;
    }
    // The resources of the stream a value produces: a concrete stream already names them. A
    // repetition's stream reaches what pulling it runs -- the node and the regions it owns. A
    // branch's stream joins what every arm produces, whichever arm the selector takes, and a
    // nested branch is read the same way. A value whose producer cannot be measured keeps the open
    // signature.
    const auto &draft = graph->transaction().graph();
    const auto resourcesOfStream =
        [&](auto &&self, node_handle_t node) -> std::optional<sem::ResourceSignature> {
        if (node == nullptr) {
            return std::nullopt;
        }
        node       = behindSyncGate(node);
        Type *type = nodeTypeOf(node);
        if (type == nullptr || type->code() != TypeCode::Stream) {
            return std::nullopt;
        }
        const auto *stream = tt::as_ptr<StreamType>(type);
        if (stream->resources().mode == sem::ResourceSignature::Mode::Concrete) {
            // The value already names the resources its pull reaches: a stream parameter the call
            // adopted, or the result of a call whose own exit was resolved.
            return stream->resources();
        }
        const runtime::GCNodeKind kind = nodeKindOf(node);
        if (kind == runtime::GCNodeKind::Each || kind == runtime::GCNodeKind::Loop ||
            kind == runtime::GCNodeKind::Join) {
            // Pulling a returned repetition runs the regions it owns, so its stream reaches what
            // its input pull reaches (the node itself) and what those regions do. A JOIN's stream
            // reaches what both of its segments run, and those segments are the regions the JOIN
            // owns: measuring the node walks them and the function the second segment calls.
            // Other statements of the function are outside this producer and are not part of the
            // stream.
            const bool outer           = measuredThroughOpenCallee_;
            measuredThroughOpenCallee_ = false;
            const auto measured =
                footprintOf(graph.get(), nodeIdOf(node), nullptr, nullptr, nodeIdOf(node));
            const bool throughOpenCallee = measuredThroughOpenCallee_;
            measuredThroughOpenCallee_   = outer;
            if (throughOpenCallee || !measured.has_value() || !measured->params.empty() ||
                !measured->captures.empty() || !measured->anyOf.empty() ||
                measured->allocates.has_value()) {
                return std::nullopt;
            }
            sem::ResourceSignature resources;
            resources.mode     = sem::ResourceSignature::Mode::Concrete;
            resources.ambient  = measured->ambient;
            resources.external = measured->external;
            resources.spelling = measured->spelling;
            sem::ambientCarriesExternal(resources);
            return resources;
        }
        if (kind == runtime::GCNodeKind::Pick) {
            const auto inputs   = draft.normInputsOf(nodeIdOf(node));
            const auto armCount = draft.armCountOf(nodeIdOf(node));
            if (armCount == 0 || inputs.size() < armCount) {
                return std::nullopt;
            }
            std::optional<sem::ResourceSignature> united;
            for (size_t i = inputs.size() - armCount; i < inputs.size(); ++i) {
                auto arm = self(self, view.ref(inputs[i]));
                if (!arm) {
                    return std::nullopt;
                }
                if (united) {
                    *united = sem::both(*united, *arm);
                } else {
                    united = *arm;
                }
            }
            return united;
        }
        return std::nullopt;
    };
    auto resolved = resourcesOfStream(resourcesOfStream, value);
    if (!resolved) {
        return;
    }
    const sem::ResourceSignature resources = *resolved;
    StreamType *filled = StreamType::create(open->elemType(), resources, open->terminalType());
    graph->setExitType(filled);
    const auto retypeOpenStream = [&](runtime::gc_node_ref_t id) {
        if (id == runtime::kInvalidNodeRef) {
            return;
        }
        node_handle_t node = view.ref(id);
        if (node == nullptr) {
            return;
        }
        Type *type = nodeTypeOf(node);
        if (type == nullptr || type->code() != TypeCode::Stream) {
            return;
        }
        const auto *stream = tt::as_ptr<StreamType>(type);
        if (stream->resources().mode != sem::ResourceSignature::Mode::Generic) {
            return;
        }
        // Only the resources are filled here. The terminal is the value's own: a `T..` written
        // on the function's return narrows how callers read the answer, and is not a type the
        // producer carries. A delivering LOOP keeps the state its stream ends with.
        setNodeType(node, StreamType::create(open->elemType(), resources, stream->terminalType()));
    };
    // The output and exit nodes carry the returned stream too; a sync-block GATE is not the
    // producer, and leaving its type open would keep the old reading in the body's own graph.
    retypeOpenStream(view.outputNode());
    retypeOpenStream(view.exitNode());
    retypeOpenStream(returned);
    retypeOpenStream(nodeIdOf(value));
}

namespace {

// The resources a type publishes, when the type is one function's signature: the two sides of a
// conflict are function types, recorded where two values had to have the same resources
// (resource_conflict.h).
const camel::core::sem::ResourceSignature *signatureOf(const camel::core::type::Type *type) {
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    return &static_cast<const camel::core::type::FunctionType *>(type)->resources();
}

} // namespace

bool Builder::recordResourceConflict(
    const camel::core::type::Type &left, const camel::core::type::Type &right) {
    if (!declaredFuncTypes_.contains(&left) && !declaredFuncTypes_.contains(&right)) {
        // Neither side is a declaration of this build: no body here decides their resources, so
        // there is nothing that settles -- the type layer keeps the reading it had.
        return false;
    }
    for (const ResourceConflict &recorded : resourceConflicts_) {
        const bool sameOrder = recorded.left == &left && recorded.right == &right;
        const bool swapped   = recorded.left == &right && recorded.right == &left;
        if (sameOrder || swapped) {
            return true;
        }
    }
    const camel::core::sem::ResourceSignature *leftSignature  = signatureOf(&left);
    const camel::core::sem::ResourceSignature *rightSignature = signatureOf(&right);
    ResourceConflict conflict;
    conflict.left  = &left;
    conflict.right = &right;
    // Which side wrote no clause is read here, before the measurement is written onto both: after
    // that a settled set and a written clause print the same, and the repair is the side that wrote
    // none.
    conflict.leftUnwritten =
        leftSignature != nullptr &&
        leftSignature->mode == camel::core::sem::ResourceSignature::Mode::Generic;
    conflict.rightUnwritten =
        rightSignature != nullptr &&
        rightSignature->mode == camel::core::sem::ResourceSignature::Mode::Generic;
    resourceConflicts_.push_back(conflict);
    return true;
}

void Builder::measureInferredResources() {
    // What a body touches depends on its callees, which may be written after their caller and in
    // another module, so the measurements settle against each other first -- and a body may call
    // itself, so they settle from the bottom: every body is recorded as reaching nothing, and each
    // round recomputes every body from what its callees currently reach, taking the union with what
    // that body reached before. A recursive function therefore reads its own reach from the round
    // before, and the answer it settles at is the least one its body satisfies. The sets only grow,
    // so the rounds end.
    std::vector<compile_graph_ptr_t> bodies;
    // TEST-ONLY, the R3 transition: a GraphId belongs to one program, and a later compile in this
    // process may give the same id to another body, so this compile's measurements replace the
    // earlier ones (resource_transition.h).
    clearMeasuredReaches();
    // The provisional values a build read from a body that was still open are replaced by this
    // settle's own reading of every body: from here on a call reads `inferredResources_`, which
    // starts at bottom for every body and grows to the least fixed point.
    inProgressReach_.clear();
    measuredThroughOpenCallee_ = false;
    for (const ModuleUnit *unit : program_->unitOrder_) {
        for (const compile_graph_ptr_t &graph : unit->builtBodies) {
            bodies.push_back(graph);
            inferredResources_[graph.get()] = emptyReach();
        }
    }
    // The bodies whose walk reads another body's signature: a direct call or a call through a
    // function value. Everything else is settled by its first walk, so only these are walked again.
    std::vector<DraftGraphBuilder *> unsettled;
    for (const auto &graph : bodies) {
        bool readsAnother = false;
        for (draft_node_ref_t id = 0; id < graph->view().nodeSlotCount() && !readsAnother; ++id) {
            if (!graph->view().alive(id)) {
                continue;
            }
            const auto kind = nodeKindOf(graph->view().ref(id));
            readsAnother = kind == runtime::GCNodeKind::Func || kind == runtime::GCNodeKind::Call;
        }
        if (readsAnother) {
            unsettled.push_back(graph.get());
        }
    }
    const auto walk = [&](DraftGraphBuilder *body) {
        const auto measured = footprintOf(body);
        // A body the walk cannot place reaches something unknown rather than nothing, so a clause
        // it wrote is still judged against it instead of passing unchecked.
        const auto settled = measured.has_value() ? uniteReach(inferredResources_[body], *measured)
                                                  : unplaceableReach();
        const bool grew    = !(settled == inferredResources_[body]);
        inferredResources_[body] = settled;
        return grew;
    };
    for (const auto &graph : bodies) {
        walk(graph.get());
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (DraftGraphBuilder *body : unsettled) {
            changed = walk(body) || changed;
        }
    }
    // The settled measurement is published on the signature of the bodies that carry an inferred
    // set rather than a clause, which keeps the signature the one place a function's resources are
    // read from: a caller that calls it directly reads the same thing a caller taking one of its
    // values reads (design principles 3.3, effects plan 5). A function that wrote a clause keeps
    // the clause: that is its contract with its callers. A set that cannot be written as a clause
    // (`anyOf`: a class the clause has no name for) leaves the signature as it is rather than
    // promising too little; a call through it is read conservatively.
    for (const auto &graph : bodies) {
        const auto &settled = inferredResources_[graph.get()];
        // TEST-ONLY, the R3 transition: the settled reach of every body, including a set the clause
        // language cannot carry and a body whose type keeps the clause it wrote. A type is the
        // place a caller reads a function's resources from; it is not the whole of what this walk
        // measured, and the case that asks both copies of the masking rule the same question reads
        // the measurement here (resource_transition.h).
        publishMeasuredReach(graph->graphId(), settled);
        if (!inferredSignatures_.contains(graph.get())) {
            continue;
        }
        if (settled.anyOf.empty()) {
            // The capability is not published: it is not one of the resources a caller has to be
            // told about -- a caller reads it from this measurement (see `readCalleeSignature`)
            // or from the clause the declaration wrote -- and a signature that showed `spelling`
            // for a body that wrote no clause would be a type claiming a promise its source never
            // made (design principles 9.5). It stays in `inferredResources_`, which is what a
            // caller and the check read.
            ResourceSignature published = settled;
            published.spelling          = false;
            graph->setResources(published);
        }
    }
}

namespace {

// One resource a node reaches, named the way the body it is written in names it: a parameter of
// the body, or an ambient resource (`console`, `fs`) by the name the declaration gave it. Two
// effects reach the same resource exactly when their keys are equal (design principles 3.3);
// a node whose reach the walk cannot place is `unnamed` and stands for every resource at once.
// Whether two accesses to one resource need an order edge is the resource declaration's answer,
// asked through `sem::commute` (design principles 3.3, the resource effect system): this walk says
// what a node touches, and the four equalities are computed in one place.
struct ResourceKey {
    std::string key;
    sem::AccessMode mode = sem::AccessMode::ReadModifyWrite;
    sem::ResourceModifiers modifiers;
};

struct ResourceKeys {
    std::vector<ResourceKey> keys;
    bool unnamed = false;
};

// What the positions of a `sync` block's chain would ask -- one statement follows the other -- is
// not repeated here: this only says which effects touch one resource, and the chain keeps its own
// statement order. An effect whose reach cannot be placed is ordered against everything, the way
// an undeclared operator is read as touching "全局" (design principles 3.3).
ResourceKeys resourceKeysOf(const camel::core::sem::ResourceSignature &reach) {
    ResourceKeys out;
    for (const auto &use : reach.params) {
        // One key names one resource, the same `(index, class, name)` this file's `uniteReach` and
        // `addParamUse` keep the identity of: a `var` parameter carries the cell it names and the
        // handle that cell holds as two entries (`sem::ResourceSignature::ParamUse`), and they are
        // two resources. A key on the number alone made them one, and ordered an effect on the cell
        // against an effect on the box as if they were one thing.
        //
        // The entry's mode and modifiers stay off the key: they are not what the walk reads it for.
        // A cell is ordered by its value (a data edge), and a handle names a box the access itself
        // places -- `handleOrderKeyOf` is that key, and it is not this one.
        out.keys.push_back(
            ResourceKey{
                .key = std::format(
                    "p{}:{}:{}",
                    static_cast<int>(use.index),
                    static_cast<int>(use.cls),
                    use.name)});
    }
    for (const auto &use : reach.ambient) {
        out.keys.push_back(
            ResourceKey{
                .key       = std::format("a{}", use.name),
                .mode      = use.mode,
                .modifiers = use.modifiers});
    }
    out.unnamed = !reach.anyOf.empty();
    return out;
}

// An access an effect left on a resource, kept until something that must follow it is written. The
// accesses kept for one key are the ones the declaration lets be ordered either way, so they carry
// no edge between them; an access that commutes with them joins the group, and one that does not is
// ordered after every member (a read must see every write before it, and `unordered` lets a write
// swap with a write only -- `sem::commute`).
struct OpenAccess {
    draft_node_ref_t node = 0;
    sem::AccessMode mode  = sem::AccessMode::Read;
    sem::ResourceModifiers modifiers;
};

// The accesses still free to run in either order on each resource of one block, and the last effect
// whose resources could not be named (it stands for all of them).
struct BlockEffectOrder {
    std::map<std::string, std::vector<OpenAccess>> open;
    draft_node_ref_t lastUnnamed = 0;
};

} // namespace

void Builder::orderEffectsOnOneResource() {
    // Design principles 3.3: "同一资源自动有序" -- within one function body, effects that really
    // run and reach one resource run in the order they are written, and the compiler writes an
    // order edge between them. Without it, `let x = println(9); let y = println(0)` is left to the
    // schedule, and the node VM prints `0` before `9`.
    //
    // The edge is an order edge, not a version of the resource: the console is ambient state
    // (design principles 3.3), so there is no value that one write hands to the next one, and a
    // data edge would carry "used" with it -- it would make the earlier effect run merely because
    // a later one does, which is exactly what 3.1 refuses ("顺序不决定是否执行"). A `var` cell
    // does have a version: its writes and reads are data edges already (recordWrite,
    // collapseNonEscapingVariableReads), so a cell write or read reaching this walk is a pair that
    // is ordered by its value, and no edge is added beside it.
    //
    // It runs after measureInferredResources: a call's resources are the ones its callee settled
    // at, so the pairs can only be read once every body is built and the measurements agree.
    for (const ModuleUnit *unit : program_->unitOrder_) {
        for (const compile_graph_ptr_t &graph : unit->builtBodies) {
            orderEffectsOnOneResourceIn(graph.get());
            // The set is filled while bodies are lowered and read only by the pass above, so it is
            // emptied as soon as the graph is ordered: the next graph's nodes are not this one's
            // blocks, and no key of a finished block may be read a second time.
            blockTailEffects_.clear();
        }
    }
}

void Builder::orderEffectsOnOneResourceIn(DraftGraphBuilder *graph) {
    if (graph == nullptr || graph->funcType() == nullptr) {
        return;
    }
    const auto &draft = graph->transaction().graph();
    // The block an effect is written in decides which effects it is ordered with: an arm and a
    // part of a loop separate blocks, and the regions that only annotate where a node came from
    // are looked through (the notion the seal check and the layout use).
    std::map<uint32_t, BlockEffectOrder> blocks;
    // An effect is written in one block, and it also stands in every block further out, on the node
    // that owns the region between them: an owner runs as a whole with what is under it
    // (docs/design/effects/edges.cn.md 4.6, `nodeStandsForItsRegion`), and the owner is the node
    // the commit's order check pairs a neighbour with (`runtime::orderIncomplete`: "an owner node
    // answers for what is under it, and it is the owner that stands in the region around it").
    // Recording an arm's effect in the arm's block alone therefore left a statement written before
    // (or after) the branch and an effect inside it reaching one resource with no edge between
    // them -- the shape the front end published, and the shape an inline splice copies verbatim
    // (edges.cn.md 4.2, 5.7), so the first commit that saw the copy refused it (design principles
    // 3.3: effects on one resource run in the order they are written).
    // `orderedAlready` is asked only where the node standing for a region meets its own block: the
    // block may already order the two -- a statement of a `sync` block is chained, and the chain
    // says every statement runs after the one before it -- and a second edge beside that path would
    // say the same thing twice. The effect's own level keeps the edges it always wrote.
    //
    // The walk follows every kind of edge the check itself follows (`runtime::orderIncomplete`:
    // data, sync and order); a data path is the same question the caller asked above, and asking it
    // here as well is what keeps an effect inside a loop body from hanging an edge on the `LOOP`
    // when the loop's carried state already ties it to what was written before.
    const auto orderedAlready = [&](draft_node_ref_t from, draft_node_ref_t to) {
        std::vector<draft_node_ref_t> pending{to};
        std::unordered_set<draft_node_ref_t> seen{to};
        const auto push = [&](std::span<const runtime::gc_node_ref_t> inputs) {
            for (const runtime::gc_node_ref_t input : inputs) {
                if (seen.insert(input).second) {
                    pending.push_back(input);
                }
            }
        };
        while (!pending.empty()) {
            const draft_node_ref_t here = pending.back();
            pending.pop_back();
            if (here == from) {
                return true;
            }
            push(draft.normInputsOf(here));
            push(draft.withInputsOf(here));
            push(draft.syncInputsOf(here));
            push(draft.orderInputsOf(here));
        }
        return false;
    };
    // A call that reaches a handle through what it is given is an access to it even when its type
    // writes no clause, so it takes an order edge though the node is freely arrangeable by its kind.
    std::unordered_set<node_handle_t> handleCalls;
    const auto takesAnOrder = [&](node_handle_t node) {
        return handleCalls.contains(node) || nodeTakesAnOrder(node);
    };
    const auto record = [&](uint32_t blockRegion,
                            draft_node_ref_t stands,
                            const ResourceKeys &named,
                            bool orderedAtItsRegion) {
        BlockEffectOrder &block = blocks[blockRegion];
        std::vector<draft_node_ref_t> before;
        const auto addBefore = [&](draft_node_ref_t from) {
            if (from != 0 && from != stands && std::ranges::find(before, from) == before.end()) {
                before.push_back(from);
            }
        };
        if (named.unnamed) {
            // Everything written before it in the block is before it, whatever it touched.
            for (const auto &entry : block.open) {
                for (const OpenAccess &access : entry.second) {
                    addBefore(access.node);
                }
            }
            addBefore(block.lastUnnamed);
        } else {
            for (const ResourceKey &key : named.keys) {
                const auto found = block.open.find(key.key);
                if (found == block.open.end()) {
                    // The first effect on this resource in the block: it has nothing to be ordered
                    // after, and it is the access that stands for the resource until something that
                    // must follow it is written. Leaving it out would let the next effect on the
                    // resource find no predecessor and take no edge to it.
                    block.open.emplace(
                        key.key,
                        std::vector<OpenAccess>{OpenAccess{
                            .node      = stands,
                            .mode      = key.mode,
                            .modifiers = key.modifiers}});
                    continue;
                }
                std::vector<OpenAccess> keep;
                for (const OpenAccess &previous : found->second) {
                    // An edge joins the two unless the resource declares they may be ordered either
                    // way: the pair rule, asked once (`sem::accessesConflict`), so the two
                    // statements cannot be read in an order that leaves the pair free.
                    if (!sem::accessesConflict(
                            previous.modifiers,
                            previous.mode,
                            key.modifiers,
                            key.mode)) {
                        keep.push_back(previous);
                        continue;
                    }
                    addBefore(previous.node);
                }
                // The accesses that stay unordered stand for the resource now, together with this
                // one: an edge to the newest alone would let the older ones run after something
                // that must follow all of them.
                keep.push_back(
                    OpenAccess{.node = stands, .mode = key.mode, .modifiers = key.modifiers});
                found->second = std::move(keep);
            }
            addBefore(block.lastUnnamed);
        }
        const node_handle_t target = draft.ref(stands);
        for (draft_node_ref_t from : before) {
            const node_handle_t source = draft.ref(from);
            // The block's last effect runs after everything else the block wrote, whatever order
            // the two nodes were recorded in: the direction here is the block boundary's, and the
            // node ids are not a second answer to it. Only the block the tail belongs to asks
            // this, so an arm's last statement is not reordered against the block around it.
            const auto tailOfBlock = blockTailEffects_.find(from);
            if (tailOfBlock != blockTailEffects_.end() && tailOfBlock->second == blockRegion) {
                // A data path between the two says the order already, and one in either
                // direction means an edge added here would be a cycle.
                if (hasDirectDataDependency(target, source) || dataPathReaches(target, source) ||
                    dataPathReaches(source, target)) {
                    continue;
                }
                // One edge per pair: an edge between them in either direction is the order this
                // would write, and two of them would make both ends look first.
                const auto targetPreds = draft.orderInputsOf(nodeIdOf(target));
                const auto sourcePreds = draft.orderInputsOf(nodeIdOf(source));
                if (std::ranges::find(targetPreds, nodeIdOf(source)) != targetPreds.end() ||
                    std::ranges::find(sourcePreds, nodeIdOf(target)) != sourcePreds.end()) {
                    continue;
                }
                if (takesAnOrder(target) && takesAnOrder(source) &&
                    linkCheek(target, source)) {
                    linkNodes(LinkType::Order, target, source);
                }
                continue;
            }
            if (!takesAnOrder(source) || !linkCheek(source, target)) {
                continue;
            }
            // An edge the data path already carries says nothing, and one against it would be
            // a cycle (design principles 2.1: the read and the write of `x = x + 1` are
            // ordered by the value, not by a second edge).
            if (hasDirectDataDependency(source, target) || dataPathReaches(source, target) ||
                dataPathReaches(target, source)) {
                continue;
            }
            // A path from that node to this one already exists: the graph says the order
            // twice over, and the commit's check asks for a path, not for an edge.
            if (orderedAtItsRegion && orderedAlready(from, stands)) {
                continue;
            }
            linkNodes(LinkType::Order, source, target);
        }
        if (named.unnamed) {
            // What it was ordered after is ordered after this one now: keeping both would say
            // the same thing twice, and this node stands for every resource.
            block.open.clear();
            block.lastUnnamed = stands;
        }
        // Otherwise the group of accesses on each resource already carries this one (the loop
        // above put it where the ones that stay unordered are kept).
    };
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const node_handle_t node = draft.ref(id);
        // An effect carries the ordering ("两端都是效应节点或可能出故障的节点", 4.6), and so does a
        // node that declares an access to a resource: a pure query of a draft writes nothing, so
        // `isEffectNode` answered no and the read was free to run after the `commit` that ends the
        // draft. an edge sits on effects, on nodes that may fault, or on nodes that
        // access a resource a write reaches; `nodeTakesAnOrder` is the one answer to the last two.
        // A call of a function whose signature names a handle among the resources it reaches by
        // parameter (it reads or writes the draft its argument names) is the same: the call is an
        // access to that handle, and keeps its written order with the other accesses to it. Its
        // signature is the summary of its body, so the access the body makes through the parameter
        // is the access the call makes through the argument.
        bool callTakesHandleByType = false;
        const bool callReachesAHandle = [&] {
            if (nodeKindOf(node) != runtime::GCNodeKind::Func) {
                return false;
            }
            // A handle handed in, directly or inside a container (a list of nodes, a list of
            // graphs), is what the callee may edit or read: the call is ordered with every access
            // before it, since what it does through the container is not in its footprint.
            for (const draft_node_ref_t input : draft.normInputsOf(id)) {
                if (mentionsGraphHandle(valueTypeOf(nodeTypeOf(draft.ref(input))))) {
                    callTakesHandleByType = true;
                }
            }
            if (callTakesHandleByType) {
                return true;
            }
            std::vector<std::string> keys;
            const auto reach = footprintOf(graph, id, &keys);
            if (!reach.has_value()) {
                return false;
            }
            return std::ranges::any_of(
                       keys,
                       [](const std::string &key) { return key.starts_with("H"); }) ||
                   std::ranges::find(reach->anyOf, sem::ResourceClass::Handle) !=
                       reach->anyOf.end();
        }();
        const bool declaresAccesses =
            callReachesAHandle ||
            (nodeKindOf(node) == runtime::GCNodeKind::Oper &&
             operIdOf(node) != camel::core::kNoOper &&
             camel::core::OperatorTable::instance().declaresAccesses(operIdOf(node)));
        if (callReachesAHandle) {
            handleCalls.insert(node);
        }
        if ((!isEffectNode(graph, node) && !declaresAccesses) || !takesAnOrder(node)) {
            continue;
        }
        std::vector<std::string> valueKeys;
        const auto reach = footprintOf(graph, id, &valueKeys);
        ResourceKeys named;
        if (reach.has_value()) {
            named = resourceKeysOf(*reach);
            for (std::string &key : valueKeys) {
                if (key.empty()) {
                    // A handle access the walk cannot pin to one box reaches any resource of its
                    // class, the way an undeclared operator does (design principles 3.3).
                    named.unnamed = true;
                    continue;
                }
                // A handle names a box, not a declaration: nothing says the accesses to it may be
                // ordered either way, so the record is empty and `sem::commute` orders the pair.
                named.keys.push_back(ResourceKey{.key = std::move(key)});
            }
            // One key per resource, however many of a node's accesses name it. The first one wins:
            // a handle's key and a declaration's key on one name say the same resource, and the
            // declaration's record is the one that answers for the order.
            std::stable_sort(
                named.keys.begin(),
                named.keys.end(),
                [](const ResourceKey &left, const ResourceKey &right) {
                    return left.key < right.key;
                });
            named.keys.erase(
                std::unique(
                    named.keys.begin(),
                    named.keys.end(),
                    [](const ResourceKey &left, const ResourceKey &right) {
                        return left.key == right.key;
                    }),
                named.keys.end());
        } else {
            named.unnamed = true;
        }
        if (callTakesHandleByType) {
            named.unnamed = true;
        }
        if (!named.unnamed && named.keys.empty()) {
            // An effect the walk places on no resource orders with nothing.
            continue;
        }
        // The effect is written in one block, and it stands in every block around that one too:
        // here, and then on the node owning each region it lies in, in the block that region sits
        // in (the same two depths `runtime::orderIncomplete` pairs).
        uint32_t block = runtime::controlRegionOf(draft, id);
        record(block, id, named, false);
        for (size_t steps = 0; block != 0 && steps <= draft.regionCount(); ++steps) {
            const auto &region = draft.region(block);
            if (region.owner == 0) {
                break; // a region that only annotates: `controlRegionOf` already looked through it
            }
            const uint32_t outer = runtime::controlRegionOf(draft, region.owner);
            if (outer == block) {
                break;
            }
            record(outer, region.owner, named, true);
            block = outer;
        }
    }
}

camel::source::origin_id_t Builder::firstUnpromisedEffectOrigin(
    const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised) const {
    // The first use the clause does not name is what the writer has to look at: the declaration
    // says what a caller may assume, and this is where the body stopped matching it. A use the
    // clause does name is not that place, so it is skipped rather than reported.
    for (draft_node_ref_t id = 0; id < graph->view().nodeSlotCount(); ++id) {
        if (!graph->view().alive(id)) {
            continue;
        }
        const node_handle_t node = graph->view().ref(id);
        if (!isEffectNode(graph.get(), node)) {
            continue;
        }
        const auto reach = footprintOf(graph.get(), id);
        if (!reach.has_value() || sem::covers(promised, *reach)) {
            continue; // promised, or not placeable: not what the clause left out
        }
        return nodeDraftOf(node)->nodeOrigin(nodeIdOf(node));
    }
    return 0;
}

void Builder::checkInferredResources() {
    using sem::ResourceSignature;
    // A lambda written in place has no clause of its own to write: its signature is the one the
    // position it stands in expects (design principles 5.9), so the capability it reads is the
    // enclosing body's, and that body is the one this check asks -- a lambda's reach joins it
    // through the argument it is handed as. The bodies written in place are the values
    // `lambdaGraphs_` holds (they are the ones the program wrote `(x) => ...` for).
    std::unordered_set<const DraftGraphBuilder *> writtenInPlace;
    writtenInPlace.reserve(lambdaGraphs_.size());
    for (const auto &[node, body] : lambdaGraphs_) {
        (void)node;
        if (body != nullptr) {
            writtenInPlace.insert(body);
        }
    }
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        const auto measured = inferredResources_.find(graph.get());
        if (measured == inferredResources_.end()) {
            continue;
        }
        FunctionType *type = graph->funcType();
        if (type == nullptr) {
            continue;
        }
        const ResourceSignature &promised = type->resources();
        // The spelling is checked whatever the clause says, and before the clause's mode is read: a
        // declaration that writes no clause promises nothing about resources, but it does promise
        // its body reads no spelling -- that is the guarantee design principles 9.5 makes. A body
        // that reaches the spelling is refused here whether or not it also overruns its resource
        // promise.
        //
        // What is read is the clause, and only the clause: the published signature of a body that
        // wrote none deliberately carries no `spelling` (see measureInferredResources), so this
        // asks the declaration the writer made and not the body's own reach.
        const bool writtenHere = writtenInPlace.contains(graph.get());
        if (measured->second.spelling && !writtenHere && !promised.spelling) {
            reportSpellingNotDeclared(graph);
            continue;
        }
        if (promised.mode != ResourceSignature::Mode::Concrete) {
            continue; // the declaration wrote no clause: it promised nothing to break
        }
        if (sem::covers(promised, measured->second)) {
            continue;
        }
        reportResourceViolation(
            graph,
            promised,
            measured->second,
            firstUnpromisedEffectOrigin(graph, promised));
    }
    // A place where one type variable was asked for two function types that write different
    // resources (recordResourceConflict). Every body has settled by now, so the question has one
    // answer, whichever order the two bodies were built in -- and it is not the place that decides:
    // the two sets are what the two bodies were measured to reach, and a position that asks for one
    // type does not take one of them for the other's.
    const auto ownerOf = [&](const camel::core::type::Type *type) -> DraftGraphBuilder * {
        const auto found = declaredFuncTypes_.find(type);
        return found == declaredFuncTypes_.end() ? nullptr : found->second;
    };
    const auto isHere = [&](DraftGraphBuilder *graph) {
        return graph != nullptr &&
               std::any_of(
                   currentUnit()->builtBodies.begin(),
                   currentUnit()->builtBodies.end(),
                   [&](const compile_graph_ptr_t &body) { return body.get() == graph; });
    };
    for (size_t index = 0; index < resourceConflicts_.size(); ++index) {
        if (reportedResourceConflicts_.contains(index)) {
            continue;
        }
        const ResourceConflict &conflict = resourceConflicts_[index];
        DraftGraphBuilder *leftOwner     = ownerOf(conflict.left);
        DraftGraphBuilder *rightOwner    = ownerOf(conflict.right);
        if (!isHere(leftOwner) && !isHere(rightOwner)) {
            continue; // reported with the module of the declaration it is about
        }
        reportedResourceConflicts_.insert(index);
        const auto *leftSignature  = signatureOf(conflict.left);
        const auto *rightSignature = signatureOf(conflict.right);
        if (leftSignature == nullptr || rightSignature == nullptr) {
            continue;
        }
        // A set that could not be written as a clause (`anyOf`), and a declaration whose body was
        // never built, are not this build's to judge: a call through them is read conservatively.
        if (leftSignature->mode != ResourceSignature::Mode::Concrete ||
            rightSignature->mode != ResourceSignature::Mode::Concrete) {
            continue;
        }
        if (*leftSignature == *rightSignature) {
            continue; // the two agree: the variable is one type after all
        }
        reportResourceConflict(conflict, leftOwner, rightOwner);
    }
}

// ---- The transition bridge (TEST-ONLY; see resource_transition.h) -------------------------------

namespace {

// The reach of every body of the compile in hand, by the GraphId the frozen graph keeps. One table
// for the process: a compile replaces its entries (measureInferredResources clears them first), and
// the test that reads them does so in the process that wrote them.
std::unordered_map<runtime::GraphId, ResourceSignature> &measuredReaches() {
    static std::unordered_map<runtime::GraphId, ResourceSignature> table;
    return table;
}

} // namespace

void publishMeasuredReach(runtime::GraphId graph, const ResourceSignature &reach) {
    measuredReaches().insert_or_assign(graph, reach);
}

const ResourceSignature *measuredReachOf(runtime::GraphId graph) {
    const auto &table = measuredReaches();
    const auto found  = table.find(graph);
    return found == table.end() ? nullptr : &found->second;
}

void clearMeasuredReaches() { measuredReaches().clear(); }

} // namespace camel::compile::gir
