// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Control flow: branches, the arms of a match, loops, and the exit each of them gives.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "ssa_lowering.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/type/composite/stream.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"

#include <atomic>
#include <cctype>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

node_handle_t
Builder::castNodeTo(node_handle_t value, Type *target, const GCT::node_ptr_t &origin) {
    // 装入不是转换 (design principles 5.1): the step the compiler
    // inserts to make two types meet always succeeds. It is not a conversion -- it asks no safety
    // table and it is not `:op/cast` -- and it never fails at run time. Two things follow, and both
    // are stated here:
    //
    //   * the step is `:op/enter`, written by `enterNodeOf` below, so a conversion the program
    //     wrote (`x as T`, `T(x)`, `cast::<T, U>(x)`) and one the compiler wrote are different
    //     operators, and a reader of the graph can tell which it is looking at;
    //   * a step that could fail is not inserted. Where the only way from the value's type to the
    //     target is a conversion that may fail, the program is refused here, at compile time, with
    //     the two types named -- the conversion that checks a value is the program's to write.
    //
    // Which steps those are is the type layer's answer (`Type::castEntersFrom`), not this
    // function's: the compiler never decides on its own that a pair is close enough.
    Type *source = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (source == nullptr || target == nullptr || !target->castEntersFrom(source)) {
        diags_->of(SemanticDiag::ConversionNeededWhereTheCompilerWouldInsertOne)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                source != nullptr ? source->toString() : std::string("void"),
                target != nullptr ? target->toString() : std::string("void"));
        throw BuildAbortException();
    }
    return enterNodeOf(value, target, origin);
}

node_handle_t Builder::enterNodeOf(
    node_handle_t value, Type *target, const GCT::node_ptr_t &origin, Type *sourceType) {
    // An entering is a call of `enter::<T, U>` like a conversion is a call of `cast::<T, U>`: the
    // source is the type of the value it reads, the target is the call's result type, and both are
    // known here. The group is the built-in one for the reason `conversionNodeOf` gives -- a
    // program that binds the name `enter` cannot decide what the compiler's own step calls -- and
    // the operator's record states `mayFault = false`, which is the same fact `castEntersFrom`
    // states about the pair.
    //
    // `sourceType` is for the caller that knows what enters better than the node's value type does:
    // a **cell** is not a value, and a node of a `var` passed to a `var` port enters as the cell it
    // is, not as the value it holds, so that caller names the cell type (design principles 3.5).
    Type *source = sourceType != nullptr
                       ? sourceType
                       : (nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr);
    if (sourceType != nullptr && target != nullptr) {
        // A cell is not a value, and a declaration's type arguments are values: a cell does not
        // stand in one, so the call is not resolved against the declaration -- it is written by the
        // operator's id instead, with no written type arguments and the target type as the result,
        // the way `refineExtentNodeOf` writes the shape check. The kernel reads the pair off the
        // node (its result type and its operand's type), so nothing is missing; and two cell types
        // whose contents accept each other are one box, which the kernel hands on unchanged
        // (type/composite/tuple: "the conversion of a cell into another cell type moves nothing").
        const node_handle_t node =
            currGraph_->addOperNode(target, camel::core::constructedOperators().enter);
        stampPermissions(node);
        linkNodes(LinkType::Norm, value, node);
        registerNodeOrigin(context_, node, origin, "gir.enter");
        return node;
    }
    if (source != nullptr && target != nullptr) {
        const oper_group_ptr_t group = builtinOperatorGroupNamed("enter");
        if (group != nullptr) {
            const std::vector<StaticArg> statics(1);
            const auto op = group->resolveForCall({source, target}, target, {}, {source}, statics);
            if (op.has_value()) {
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::Norm, value, node);
                registerNodeOrigin(context_, node, origin, "gir.enter");
                return node;
            }
        }
    }
    // The same three failures `conversionNodeOf` tells apart, and they are three different things
    // (design principles 3.3, "one statement per fact"): no declaration to name (a prelude missing
    // its `#op` line, which is a defect of the build), a type not known yet (neither the holder's
    // nor the program's), and a pair the operator's own rule refuses -- which the relation above
    // has already refused, so reaching it here means the declaration and the relation disagree and
    // that is the compiler's defect, not the program's.
    const oper_group_ptr_t group = builtinOperatorGroupNamed("enter");
    if (group == nullptr) {
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                "the built-in operator 'enter' has no group: the prelude's #op declaration of "
                "':op/enter' did not load");
        throw BuildAbortException();
    }
    if (source == nullptr || target == nullptr) {
        diags_->of(SemanticDiag::OperatorSignatureUnresolved)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                ":op/enter",
                source == nullptr ? std::string("the type of the value it enters")
                                  : std::string("the type it enters"));
        throw BuildAbortException();
    }
    diags_->of(InternalDiag::UnknownInternalError)
        .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
        .commit(
            "the built-in operator 'enter' refused '" + source->toString() + "' entering '" +
            target->toString() +
            "', which Type::castEntersFrom says is a step that cannot fail: the declaration and "
            "the relation disagree");
    throw BuildAbortException();
}

node_handle_t
Builder::conversionNodeOf(node_handle_t value, Type *target, const GCT::node_ptr_t &origin) {
    // `cast::<T, U>` says a conversion is about a pair of types: the source is the type of the
    // value it reads and the target is the call's result type. Both are known here, which is why
    // the call is resolved with them as the written type arguments and the expected result.
    //
    // The group is the built-in one, not the one the name `cast` stands for here: the conversion
    // is the language's own call, so a binding, a parameter or an import of the program cannot
    // decide what it calls. Asked by name, a program that binds `cast` made the resolution fail
    // and left the call with no operator to point at -- a conversion whose identity depends on
    // what the program named.
    Type *source = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (source != nullptr && target != nullptr) {
        const oper_group_ptr_t group = builtinOperatorGroupNamed("cast");
        if (group != nullptr) {
            const std::vector<StaticArg> statics(1);
            const auto op = group->resolveForCall({source, target}, target, {}, {source}, statics);
            if (op.has_value()) {
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::Norm, value, node);
                registerNodeOrigin(context_, node, origin, "gir.cast");
                return node;
            }
        }
    }
    // No declaration answered -- a program that shadows the name `cast`, say -- and the call is
    // still the conversion the language means: the node names the operator by its URI, which no
    // name in scope can shadow, and it is the one `lib/std/prelude.cml` declares.
    //
    // Three failures reach this line and they are three different things, so each says its own
    // (design principles 3.3, "one statement per fact"): the built-in group is not there at all,
    // which only a prelude missing its `#op` declaration produces and is a defect of the build;
    // the group is there and no rule takes the pair, which is a conversion the language does not
    // have and is the program's to write differently; and the types are not known yet, which is
    // neither -- the call cannot name an operator because the signature it would point at does
    // not exist yet. A node is written for none of the three: a call with no operator to point at
    // is a node whose identity no reader can ask for.
    const oper_group_ptr_t group = builtinOperatorGroupNamed("cast");
    if (group == nullptr) {
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                "the built-in operator 'cast' has no group: the prelude's #op declaration of "
                "':op/cast' did not load");
        throw BuildAbortException();
    }
    if (source == nullptr || target == nullptr) {
        diags_->of(SemanticDiag::OperatorSignatureUnresolved)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                ":op/cast",
                source == nullptr ? std::string("the type of the value it reads")
                                  : std::string("the type it produces"));
        throw BuildAbortException();
    }
    diags_->of(SemanticDiag::DynamicCastForbidden)
        .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
        .commit(source->toString(), target->toString());
    throw BuildAbortException();
}

node_handle_t
Builder::refineExtentNodeOf(node_handle_t value, Type *target, const GCT::node_ptr_t &origin) {
    // The check the compiler makes where a shape is not in the type (design principles 5.4). A
    // parameter's type may write its extent over the names the call bound (`f32[n - w + 1]`) or
    // leave one open (`?`); the argument's own type says what the compiler knows and no more, so
    // where the two do not meet as types the check that the value really has that shape is made
    // when the value exists. `T[..]` read as `T` is the same check in the other direction: the
    // element of the open rank *is* the value only when it has no dimension, and the rank is the
    // value's (`Builder::coerceTo` is where that step is inserted).
    // That is the same check `as` makes -- and it is **not** `as`:
    //
    //   - it is not a conversion the program wrote. `:op/cast` is the conversion a program writes
    //     (`T(x)`, `x as T`), and a program may bind or shadow the name it is written with; the
    //     check here is the language's, is written by the compiler, and no name in scope decides
    //     it. A graph that holds `:op/refine_extent` says which of the two the compiler meant,
    //     and a reader that looks a conversion up (a lowering, an exporter, a rule about
    //     conversions) is not sent to the wrong one.
    //   - it is not a conversion at all. What it does is check a shape and hand the value on: the
    //     two types are the same type once the extents are read, and the value is the same value.
    //
    // So the operator is its own, and the operator's record says what a reader needs to hear: it
    // states `panic` (`src/stdlib/std/builtin/executors/builtin_semantics.cpp`), so a pass that
    // moves, drops or recomputes a node reads that running the check can stop the program. A
    // conversion of a pair whose types are `Safe` states the same thing only after asking the two
    // types; this one states it outright, because it exists only where they are not `Safe`.
    //
    // The node is named by the operator's id: no declaration answers the call
    // (`kRefineExtentOperatorUri` says why nothing declares it), so there is no rule to resolve and
    // no written type arguments, and the id is the whole of its identity. Its result type is the
    // refined one, and the kernel is the conversion's own -- the check is one statement of what a
    // shape is, shared with `as` -- so a type layer that changes what a shape check does changes
    // both.
    if (value == nullptr || target == nullptr) {
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                "the shape check of a call site got " +
                std::string(target == nullptr ? "no target type" : "no value to check"));
        throw BuildAbortException();
    }
    const node_handle_t node =
        currGraph_->addOperNode(target, camel::core::constructedOperators().refineExtent);
    stampPermissions(node);
    linkNodes(LinkType::Norm, value, node);
    registerNodeOrigin(context_, node, origin, "gir.refine_extent");
    return node;
}


node_handle_t
Builder::fillNodeOf(node_handle_t tmpl, Type *type, const std::vector<node_handle_t> &values) {
    // `fill::<T, ...F>(template: T, ...fields: ...F): T` says a construction is about the type it
    // makes and the values it is made of: the template comes first as an ordinary operand and the
    // values follow it in the order the target lays its components out, which is the order the call
    // is built with. Nothing here configures the call -- `with` is what says which function this
    // is -- so the whole call is ordinary parameters, and the two facts of the payload are carried
    // by the call: the type (the result and the first type argument) and the order (the operand
    // order). The values' types are the written `...F`, so the call is resolved with the list it is
    // linked with.
    if (type != nullptr) {
        std::vector<Type *> types;
        types.reserve(values.size() + 1);
        types.push_back(type);
        bool complete = true;
        for (node_handle_t value : values) {
            Type *valueType =
                nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
            complete = complete && valueType != nullptr;
            types.push_back(valueType);
        }
        const oper_group_ptr_t group = importedOperatorGroupNamed("fill");
        if (group != nullptr && complete) {
            const std::vector<StaticArg> statics(types.size());
            const auto op = group->resolveForCall(types, type, {}, types, statics);
            if (op.has_value()) {
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::Norm, tmpl, node);
                for (node_handle_t value : values) {
                    linkNodes(LinkType::Norm, value, node);
                }
                registerNodeOrigin(context_, node, nullptr, "gir.fill");
                return node;
            }
        }
    }
    // No declaration answered: the FILL node is what the graph gets, and it is the same
    // construction. Its payload is also where the order is stated, so a construction that fills
    // components in another order than the target lays them out is one no call of `fill` names,
    // and it stays a FILL until the operator can say that order.
    std::vector<size_t> slots(values.size());
    std::iota(slots.begin(), slots.end(), size_t{0});
    node_handle_t fillNode =
        currGraph_->addFillNode(type, runtime::makeFillPayload(fillKindForType(type), slots));
    linkNodes(LinkType::Norm, tmpl, fillNode);
    for (node_handle_t value : values) {
        linkNodes(LinkType::With, value, fillNode);
    }
    registerNodeOrigin(context_, fillNode, nullptr, "gir.fill");
    return fillNode;
}

node_handle_t Builder::memberReadNodeOf(
    node_handle_t value, Type *target, uint32_t at, const GCT::node_ptr_t &origin) {
    // `access::<T, U><at>(x: T): U` reads a member by place: the aggregate's type is the value's
    // and the member's type is the result, which are the call's two written type arguments, and
    // the place -- a constant the program wrote -- is the operator's compile-time parameter, so it
    // goes into the call's `with` list and the value is the call's one ordinary operand.
    Type *aggregate = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (aggregate != nullptr && target != nullptr) {
        const oper_group_ptr_t group = importedOperatorGroupNamed("access");
        if (group != nullptr) {
            const std::vector<StaticArg> statics(2);
            const auto op = group->resolveForCall(
                {aggregate, target},
                target,
                {Type::Int64()},
                {aggregate},
                statics);
            if (op.has_value()) {
                const data_ptr_t place =
                    tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(at));
                node_handle_t placeNode = currGraph_->addStaticDataNode(place);
                rememberConstant(placeNode, place);
                registerNodeOrigin(context_, placeNode, origin, "gir.data");
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::With, placeNode, node);
                linkNodes(LinkType::Norm, value, node);
                // A member read's operands are what its declaration says: one value as the
                // ordinary operand and the member as the `with` argument. A node that says
                // `:op/access` and carries another count is refused here, where the node is
                // built, rather than at execution.
                const auto *signature = (*op)->funcType();
                GUARD(
                    signature != nullptr &&
                        normInputsOf(node).size() == signature->normTypesCount() &&
                        withInputsOf(node).size() == signature->withTypesCount(),
                    std::format(
                        "a '{}' member read takes one value and its member as a with argument, "
                        "as its declaration says",
                        (*op)->uri()));
                return node;
            }
        }
    }
    // No declaration answered: the ACCS node is what the graph gets, and it is the same read.
    node_handle_t accsNode = currGraph_->addAccsNode(target, at);
    linkNodes(LinkType::Norm, value, accsNode);
    return accsNode;
}

node_handle_t Builder::memberReadNodeOf(
    node_handle_t value, Type *target, const std::string &key, const GCT::node_ptr_t &origin) {
    // `access_key::<T, U><key>(x: T): U` reads the same member by name. The name is a constant of
    // the program for the same reason the place is, it is the operator's compile-time parameter,
    // and it is a different operator rather than a second rule of `access` because a graph that
    // holds the URI has said which of the two reads it is (prelude.cml says why).
    Type *aggregate = nodeTypeOf(value) != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
    if (aggregate != nullptr && target != nullptr) {
        const oper_group_ptr_t group = importedOperatorGroupNamed("access_key");
        if (group != nullptr) {
            const std::vector<StaticArg> statics(2);
            const auto op = group->resolveForCall(
                {aggregate, target},
                target,
                {Type::String()},
                {aggregate},
                statics);
            if (op.has_value()) {
                const data_ptr_t name = tt::as_shared<Data>(std::make_shared<StringData>(key));
                node_handle_t keyNode = currGraph_->addStaticDataNode(name);
                rememberConstant(keyNode, name);
                registerNodeOrigin(context_, keyNode, origin, "gir.data");
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::With, keyNode, node);
                linkNodes(LinkType::Norm, value, node);
                // See the by-place builder above: the operand count is checked where the node is
                // built, against the declaration that answered the call.
                const auto *signature = (*op)->funcType();
                GUARD(
                    signature != nullptr &&
                        normInputsOf(node).size() == signature->normTypesCount() &&
                        withInputsOf(node).size() == signature->withTypesCount(),
                    std::format(
                        "a '{}' member read takes one value and its member as a with argument, "
                        "as its declaration says",
                        (*op)->uri()));
                return node;
            }
        }
    }
    node_handle_t accsNode = currGraph_->addAccsNode(target, key);
    linkNodes(LinkType::Norm, value, accsNode);
    return accsNode;
}

namespace {

/// The value a body hands on, read on the graph rather than by how the source spelled it.
///
/// A name is not a computation: `let r = (xs->append<7>, n + 1)` followed by `r` leaves the
/// tuple's own FILL as the body's value, exactly as writing the tuple in place does, so a name
/// needs no case of its own here. What a block can add around the value is an anchor: a GATE
/// that orders the value after the block's effects forwards it unchanged (`sync { …; r }` ends
/// in one), and the criterion is the value behind it. A CALL is not looked through: what a call
/// returns is computed in another graph (a function's), whose state
/// this is not — a loop state is only written in place when the graph that returns it also
/// builds it.
node_handle_t loopStateValueOf(node_handle_t node, bool preserveWaits = true) {
    // A gate that carries a wait is the block's execution anchor, not only a value forwarder:
    // keep it so the effects behind the state remain reachable. Only a forwarder with no wait is
    // looked through. A gate chain is at most the number of blocks the value passed through.
    for (size_t depth = 0; node != nullptr && depth < 16; ++depth) {
        if (!nodeIsKind(node, runtime::GCNodeKind::Gate)) {
            return node;
        }
        if (preserveWaits && (!syncInputsOf(node).empty() || !ctrlInputsOf(node).empty())) {
            return node;
        }
        const auto inputs = normInputsOf(node);
        if (inputs.size() != 1) {
            return node; // a gate that waits on nothing has no value to forward
        }
        node = nodeDraftOf(node)->ref(inputs.front());
    }
    return node;
}

/// The results of the arms a loop body ends in: the value itself, or, behind a JOIN (an `if` or a
/// `match`), the result of each arm, looking through the JOINs of an `else if` chain.
std::vector<node_handle_t> loopArmResultsOf(node_handle_t node) {
    node = loopStateValueOf(node, false);
    if (node == nullptr || !nodeIsKind(node, runtime::GCNodeKind::Join)) {
        return {node};
    }
    std::vector<node_handle_t> arms;
    for (runtime::gc_node_ref_t input : withInputsOf(node)) {
        const std::vector<node_handle_t> inner = loopArmResultsOf(nodeDraftOf(node)->ref(input));
        arms.insert(arms.end(), inner.begin(), inner.end());
    }
    return arms;
}

/// Whether a node that reads a value can keep it after its own run: a call, a branch, a closure, a
/// capture, and every operator that stores what it is given (an append into another array, a
/// field, a collection slot). Only a pure computation whose result holds no reference is not such
/// a holder, which is the answer `Builder::markNonRetainingReads` uses as its condition 3 for the
/// reads that may keep a value. An operator of unknown purity is a holder: the safe direction.
bool nodeKeepsItsInput(node_handle_t node) {
    if (!nodeIsKind(node, runtime::GCNodeKind::Oper)) {
        return true;
    }
    const oper_idx_ptr_t *op = nodeGraphOf(node)->operTarget(node);
    // The record's own answer (`sem::Effect`): a pure operator is one whose stated clause is the
    // empty access list, and an operator nobody declared a clause for is not one (design
    // principles 3.3). This is a node of a draft, so there is no fact to read it at -- and a call a
    // pass wrote by URI alone records no declaration here, which is the same answer: a holder.
    if (op == nullptr || camel::core::OperatorTable::instance().effectOf((*op)->uri()) !=
                             camel::core::sem::Effect::Pure) {
        return true;
    }
    const Type *result = valueTypeOf(nodeTypeOf(node));
    // A string is not an array: a computation that makes one cannot hand out what it read.
    return result == nullptr || (result->code() != TypeCode::String && isGCTraced(result->code()));
}

/// The values a round hands on as the next state, on the graph: the results of the arms the body
/// can end in and the GATEs that forward one of them to the body's value (the walk
/// `loopStateValueOf` makes, here collected). A state's next value is such a value or a part of
/// one, and nothing else in the round may keep it.
std::vector<node_handle_t>
loopStateValues(node_handle_t bodyValue, const std::vector<node_handle_t> &arms) {
    std::vector<node_handle_t> values = arms;
    node_handle_t at                  = bodyValue;
    for (size_t depth = 0; at != nullptr && depth < 16; ++depth) {
        values.push_back(at);
        if (!nodeIsKind(at, runtime::GCNodeKind::Gate)) {
            break;
        }
        const auto inputs = normInputsOf(at);
        if (inputs.size() != 1) {
            break;
        }
        at = nodeDraftOf(at)->ref(inputs.front());
    }
    return values;
}

/// Gives `node` a new value type, moving it to a slot of that type. Used when the element type
/// of an empty-array loop state is learned from the body's append after the graph was built.
void retypeValueNode(DraftGraphBuilder *graph, node_handle_t node, Type *type) {
    if (graph == nullptr || node == nullptr || type == nullptr) {
        return;
    }
    auto &draft   = graph->transaction().edit();
    const auto id = nodeIdOf(node);
    draft.setNodeDataType(id, type);
    if (nodeIsKind(node, runtime::GCNodeKind::Data)) {
        return; // a static slot, not a frame slot
    }
    draft.setNodeDataIndex(id, graph->addRuntimeSlot(type));
}

/// A state initialised by the empty array literal and nothing else: the only shape whose
/// element type the loop may still have to learn from the body.
bool isEmptyArrayLiteral(node_handle_t node) {
    if (!nodeIsKind(node, runtime::GCNodeKind::Fill) &&
        !nodeIsKind(node, runtime::GCNodeKind::Data)) {
        return false;
    }
    const Type *type = valueTypeOf(nodeTypeOf(node));
    if (type == nullptr || type->code() != TypeCode::Array) {
        return false;
    }
    if (isUntypedArrayType(type)) {
        return true; // the untyped `[]`: it has no elements by construction
    }
    if (nodeIsKind(node, runtime::GCNodeKind::Data)) {
        // A typed `[]` is a static array: its length says whether the literal was empty.
        const auto &draft       = *nodeDraftOf(node);
        const int32_t dataIndex = draft.node(nodeIdOf(node))->header.dataIndex;
        if (dataIndex < 0 && static_cast<size_t>(-dataIndex) < draft.staticSlots().size()) {
            const auto *array = camel::core::rtdata::fromSlot<::Array *>(
                draft.staticSlots()[static_cast<size_t>(-dataIndex)]);
            return array == nullptr || array->size() == 0;
        }
        return false;
    }
    return withInputsOf(node).empty();
}

/// Whether a value of this type is a struct or tuple whose parts can be the components of a
/// loop state. A cell and the tagged forms are representations, not collections of values:
/// their parts are not independent values of the programme.
bool isSplittableAggregate(const Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::Struct) {
        const auto *strct = tt::as_ptr<const StructType>(type);
        return strct->resolved() && strct->size() > 0;
    }
    if (type->code() == TypeCode::Tuple) {
        const auto *tuple = tt::as_ptr<const TupleType>(type);
        return tuple->resolved() && tuple->size() > 0 && !tuple->isCell() && !tuple->isTagged();
    }
    return false;
}

size_t aggregatePartCount(const Type *type) {
    if (type->code() == TypeCode::Struct) {
        return tt::as_ptr<const StructType>(type)->size();
    }
    return tt::as_ptr<const TupleType>(type)->size();
}

Type *aggregatePartType(const Type *type, size_t index) {
    if (type->code() == TypeCode::Struct) {
        return tt::as_ptr<const StructType>(type)->typeAt(index);
    }
    return tt::as_ptr<const TupleType>(type)->typeAt(index);
}

std::string aggregatePartName(const Type *type, size_t index) {
    if (type->code() == TypeCode::Struct) {
        return std::string(tt::as_ptr<const StructType>(type)->fieldName(index));
    }
    return std::to_string(index);
}

/// The next value of the part `step` of `value` (`value` is a struct or tuple FILL, or any value
/// of that type). A FILL's parts are its With inputs, which is what lets an `append` among them
/// keep growing the state's array in place; a part the FILL does not write is read from it.
node_handle_t projectPart(node_handle_t value, const Type *type, size_t step) {
    if (value == nullptr || type == nullptr) {
        return nullptr;
    }
    node_handle_t source = value;
    // A gate forwards its value unchanged; an identity CAST between two spellings of the same
    // struct layout does not move a field (design principles 5.2). Both are looked through, so
    // that a struct written in a `sync` body or under a named type still gives its parts.
    for (size_t depth = 0; depth < 16; ++depth) {
        if (nodeIsKind(source, runtime::GCNodeKind::Gate)) {
            const auto inputs = normInputsOf(source);
            if (inputs.size() != 1) {
                break;
            }
            source = nodeDraftOf(source)->ref(inputs.front());
            continue;
        }
        const camel::core::OperId oper = operIdOf(source);
        if (oper == camel::core::constructedOperators().cast ||
            oper == camel::core::constructedOperators().enter) {
            const auto inputs = normInputsOf(source);
            Type *from = inputs.empty()
                             ? nullptr
                             : valueTypeOf(nodeTypeOf(nodeDraftOf(source)->ref(inputs.front())));
            Type *to   = valueTypeOf(nodeTypeOf(source));
            if (inputs.size() == 1 && from != nullptr && to != nullptr &&
                from->code() == TypeCode::Struct && to->code() == TypeCode::Struct &&
                to->castSafetyFrom(from) == CastSafety::Safe) {
                source = nodeDraftOf(source)->ref(inputs.front());
                continue;
            }
        }
        break;
    }
    if (const auto kind = constructionKindOf(source, type); kind.has_value()) {
        const bool structFill =
            *kind == runtime::GCFillKind::Struct && type->code() == TypeCode::Struct;
        const bool tupleFill =
            *kind == runtime::GCFillKind::Tuple && type->code() == TypeCode::Tuple;
        if (structFill || tupleFill) {
            for (const auto &[component, componentValue] : constructionValuesOf(source)) {
                if (component == step) {
                    return componentValue;
                }
            }
        }
    }
    return nullptr;
}

} // namespace

// A reader of a member read that sits outside this file asks it too (`builder_refs.cpp`), so it
// is defined after the helpers it stands on rather than beside them.
/// The part of `type` a member read reads, when it reads one: `s.x` of a struct, `t.0` of a
/// tuple, of exactly the part's type.
///
/// A member read is an operator now (`:op/access_key` by name, `:op/access` by place): the member
/// is the operator's compile-time parameter and the call's `with` argument, a constant the builder
/// wrote there, and the value it reads is the call's one ordinary operand -- the shape the
/// declaration states (`__access_value__`, `builtin/operators/struct.cpp`: `norm.size() == 1`,
/// `with.size() == 1`). The node-kind spelling says the same thing from its payload, with the value
/// as its one ordinary input -- a graph built before the read was an operator still reads that way,
/// and the two faces read here (the frozen graph and the draft) both carry such graphs. Both
/// spellings answer the same question, and the value operand is the ordinary one either way, which
/// is what tells the caller the read is of the value it asked about.
std::optional<size_t> accessedPartOf(node_handle_t node, const Type *type) {
    if (type == nullptr || node == nullptr) {
        return std::nullopt;
    }
    const bool structType = type->code() == TypeCode::Struct;
    const bool tupleType  = type->code() == TypeCode::Tuple;
    if (!structType && !tupleType) {
        return std::nullopt;
    }
    size_t index = 0;
    if (nodeIsKind(node, runtime::GCNodeKind::Accs)) {
        const auto payload = nodeDraftOf(node)->payloadOf(nodeIdOf(node));
        if (payload.size() < sizeof(runtime::GCAccsBody) || normInputsOf(node).size() != 1) {
            return std::nullopt;
        }
        const auto *body  = reinterpret_cast<const runtime::GCAccsBody *>(payload.data());
        const bool byName = body->accsKind == runtime::GCAccsKind::StructKey;
        if (byName != structType) {
            return std::nullopt;
        }
        if (byName) {
            const std::string_view key = body->key();
            const auto field = tt::as_ptr<const StructType>(type)->findField(std::string(key));
            if (!field.has_value()) {
                return std::nullopt;
            }
            index = *field;
        } else {
            index = body->value;
            if (static_cast<uint64_t>(index) >= tt::as_ptr<const TupleType>(type)->size()) {
                return std::nullopt;
            }
        }
    } else if (nodeIsKind(node, runtime::GCNodeKind::Oper)) {
        const oper_idx_ptr_t *op = nodeGraphOf(node)->operTarget(node);
        // A call a pass wrote by URI alone records no declaration; this helper names no access for
        // it, which is the answer a node of any other kind gets.
        if (op == nullptr) {
            return std::nullopt;
        }
        // A member read is the operator's shape (`OperShape::Access`, camel/runtime/oper_shape.h),
        // and which of the two reads it is says itself: the member argument is a string when the
        // field is named and a number when the place is. `:op/access_key` and `:op/access` differ
        // in that parameter's type and in nothing a reader would have to ask their URIs about, so
        // the two things the question needs -- "is this a read", "by name or by place" -- are the
        // record's answer and the argument's.
        if (camel::runtime::shapeOfOperator((*op)->oper()) != camel::ops::OperShape::Access) {
            return std::nullopt;
        }
        const auto norm = normInputsOf(node);
        const auto with = withInputsOf(node);
        if (norm.size() != 1 || with.size() != 1) {
            return std::nullopt;
        }
        const Type *memberType = nodeTypeOf(nodeDraftOf(node)->ref(with.front()));
        const bool byName      = memberType != nullptr && memberType->code() == TypeCode::String;
        // The aggregate and the member argument are two statements of one read: a struct's members
        // are named, a tuple's are placed. A pair that disagrees is no read this helper can name.
        if (byName != structType) {
            return std::nullopt;
        }
        const std::optional<slot_t> member = staticValueOf(nodeDraftOf(node)->ref(with.front()));
        if (!member.has_value()) {
            return std::nullopt;
        }
        if (byName) {
            const auto *key = camel::core::rtdata::fromSlot<String *>(*member);
            if (key == nullptr) {
                return std::nullopt;
            }
            const auto field =
                tt::as_ptr<const StructType>(type)->findField(std::string(key->view()));
            if (!field.has_value()) {
                return std::nullopt;
            }
            index = *field;
        } else {
            const int64_t at = camel::core::rtdata::fromSlot<int64_t>(*member);
            if (at < 0 || static_cast<uint64_t>(at) >= tt::as_ptr<const TupleType>(type)->size()) {
                return std::nullopt;
            }
            index = static_cast<size_t>(at);
        }
    } else {
        return std::nullopt;
    }
    Type *part = aggregatePartType(type, index);
    Type *read = valueTypeOf(nodeTypeOf(node));
    if (part == nullptr || read == nullptr || (read != part && !read->equals(part))) {
        return std::nullopt;
    }
    return index;
}

void Builder::coerceArmExit(const arm_ptr_t &arm, Type *target, const GCT::node_ptr_t &origin) {
    Type *exitType = arm->exitType();
    if (exitType != nullptr && target->assignableFrom(exitType)) {
        return;
    }
    // The nodes are added to the arm's own region; no name is looked up, so the scopes of the
    // position the branch stands at do no harm.
    auto &draft                = arm->graph->transaction().edit();
    const uint32_t outerRegion = draft.insertRegion();
    draft.setInsertRegion(arm->region);
    node_handle_t output  = arm->output;
    node_handle_t coerced = coerceTo(output, target, origin);
    if (coerced == nullptr) {
        // The caller asks with `entersImplicitly`, which is the check `coerceTo` makes last, so
        // this is a compiler defect and not an error in the program: the assertion below is the
        // debug build's, and a release build reports it at the branch instead of handing a null
        // node to `normInputsOf` and the join (that was a segmentation fault).
        GUARD(coerced != nullptr, "A branch arm is joined only with a type its value enters.");
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(origin != nullptr ? origin->origin() : arm->origin)
            .commit(
                "the value of a branch arm is not joined: the arm gives '" +
                (exitType != nullptr ? exitType->toString() : std::string("?")) +
                "' and the join takes '" +
                (target != nullptr ? target->toString() : std::string("?")) +
                "', which the value does not enter");
        throw BuildAbortException();
    }
    if (normInputsOf(coerced).empty() && !ctrlInputsOf(output).empty()) {
        // A literal took the place of the output (`[]`): what the output waited for (the
        // statements of a sync arm) is still waited for.
        node_handle_t gate = currGraph_->addGateNode(target);
        linkNodes(LinkType::Norm, coerced, gate);
        linkNodes(LinkType::Sync, output, gate);
        coerced = gate;
    }
    draft.setInsertRegion(outerRegion);
    arm->output = coerced;
    arm->value  = coerced;
    arm->type   = target;
}

node_handle_t Builder::branchArmTuple(
    const arm_ptr_t &arm, Type *tupleType, const std::vector<node_handle_t> &components,
    const GCT::node_ptr_t &origin) {
    // The arm hands the join one value: the tuple of the declarations the branch carries, in the
    // join's order. It is made in the arm's own region, because it is the arm's result; the values
    // it fills come from the arm itself or from before the branch, and neither is outside it.
    // The parts of one tuple in order are that tuple: what the arm hands on is the node itself.
    if (const node_handle_t whole = wholeOfParts(tupleType, components); whole != nullptr) {
        return whole;
    }
    auto &draft                = currGraph_->transaction().edit();
    const uint32_t outerRegion = draft.insertRegion();
    draft.setInsertRegion(arm->region);
    const size_t count = components.size();
    std::vector<size_t> slots(count);
    std::iota(slots.begin(), slots.end(), size_t{0});
    const slot_t empty =
        camel::core::rtdata::toSlot(::Tuple::create(count, camel::core::mm::autoSpace()));
    node_handle_t source = draft.ref(draft.materializeStaticValue(empty, tupleType));
    node_handle_t filled = fillNodeOf(source, tupleType, components);
    draft.setInsertRegion(outerRegion);
    registerNodeOrigin(context_, filled, origin, "gir.brch.case");
    return filled;
}

bool Builder::branchTakesNoValue(const GCT::node_ptr_t &gct) const {
    // A `return` in a function declared `: void`, and the tail of such a body, stand in a
    // position whose type is `void`: nothing takes what the branch gives there (design
    // principles 3.7).
    if (expectedValueType_ != nullptr && expectedValueType_->code() == TypeCode::Void) {
        return true;
    }
    // A branch written as a statement is the statement whose value the block drops
    // (visitExecNode): the same position.
    return gct != nullptr && unusedStatement_ == gct;
}

void Builder::readArmCellValue(const arm_ptr_t &arm) {
    Type *type = arm->type;
    if (type == nullptr || valueTypeOf(type) == type) {
        return;
    }
    // A cell is not a value: an arm that gives one gives the value the cell holds, and the
    // cell's type never reaches the join. The
    // read takes the data edge every read has -- the version the last write made, or the cell
    // itself before any write (`valueVersionOf`), and the cell itself for a write that gives
    // the cell it wrote into (`__assn__`) -- and nothing else: it stands in the arm's region,
    // behind the GATE an arm with statements hands its value on through, so the arm's own chain
    // carries the order and the block's chain is not moved by a read that belongs to the arm
    // (readVariable would make this read the block's last node).
    node_handle_t cell = arm->output;
    node_handle_t version{};
    if (isVariable(cell)) {
        version = valueVersionOf(cell);
    }
    auto &draft                = arm->graph->transaction().edit();
    const uint32_t outerRegion = draft.insertRegion();
    draft.setInsertRegion(arm->region);
    node_handle_t read =
        variableOperator(camel::core::oper::VarGet, version != nullptr ? version : cell);
    if (version == nullptr) {
        // The write gave no version of the cell, so the cell is the read's data port and the
        // write that must execute first is what a control input stands for (readVariableThrough,
        // orderAfterLastWriter; design principles 3.5, F3).
        if (auto modifier = modifierOf(cell); modifier.has_value()) {
            if (sameGraph(*modifier, currGraph_) && linkCheek(*modifier, read)) {
                writeControlLink(*modifier, read);
            }
        }
    }
    draft.setInsertRegion(outerRegion);
    arm->output = read;
    arm->value  = read;
    arm->type   = valueTypeOf(type);
}

Type *Builder::declaredExitTypeHere() const {
    if (activeRestBody_ != nullptr && activeStaticBody_ == nullptr) {
        // The body of a rest function declares its own result type, whichever graph it is
        // expanded into.
        return activeRestBody_->exitType;
    }
    FunctionType *funcType = currGraph_ != nullptr ? currGraph_->funcType() : nullptr;
    // An undeclared return type is set from the first value returned (see
    // checkDeclaredReturn): before that, a type that is present was declared.
    if (funcType == nullptr || !funcType->hasExitType() ||
        currGraph_->view().exitNode() != runtime::kInvalidNodeRef) {
        return nullptr;
    }
    return declaredResultOf(funcType);
}

Type *Builder::ownDeclaredExitType() const {
    if (activeArm() != nullptr) {
        return nullptr; // an arm declares no type of its own
    }
    FunctionType *funcType = currGraph_ != nullptr ? currGraph_->funcType() : nullptr;
    if (funcType == nullptr || !funcType->hasExitType() ||
        currGraph_->view().exitNode() != runtime::kInvalidNodeRef) {
        return nullptr;
    }
    return declaredResultOf(funcType);
}

Type *Builder::tailPositionType() const {
    // A function's last expression is the value it returns; a lambda's is its own. An arm's
    // body has no declared type of its own: the branch's position is what the arm stands at.
    Type *declared = ownDeclaredExitType();
    return declared != nullptr ? declared : expectedValueType_;
}

Type *Builder::expectedExitTypeHere() const {
    if (activeArm() != nullptr || activeStaticBody_ != nullptr || currentBlock_ != functionBody_) {
        // Inside a branch arm, the selected body of a `match type`, or a block written inside a
        // body, the value of a `return` is that construct's value, so its position is the one the
        // construct stands at; the function's declared return type has nothing to do with it
        // (design principles 5.1, language reference 7.3).
        return expectedValueType_;
    }
    return declaredExitTypeHere();
}

node_handle_t Builder::adaptExitValue(const GCT::node_ptr_t &gct, node_handle_t value) {
    Type *declared  = declaredExitTypeHere();
    Type *valueType = valueTypeOf(nodeTypeOf(value));
    if (valueType != nullptr && valueType->equals(errorType())) {
        // An error value handed out by a function that declares a `T!` is that type's failed
        // arm (design principles 3.9): `return error('DivByZero', '...')` fails with that
        // error. This holds wherever the exit stands, an arm of a branch included -- there the
        // arm's own position may be nothing at all (the branch is a statement whose value
        // nothing uses), and the function's declaration is what the error value is read
        // against. OPER __throw__ makes the failed value and the CAST gives it the declared
        // type; both are the same object. A function that declares no `T!` leaves the value as
        // it is, and the diagnostic for an exit that does not fit its position is the one the
        // position gives.
        if (TupleType *fallible = asFallible(declared); fallible != nullptr) {
            node_handle_t failed =
                applyTagOperator(camel::core::oper::TagThrow, bindTemporary(value), gct->at(0));
            return fallible->equals(nodeTypeOf(failed)) ? failed
                                                        : castNodeTo(failed, fallible, gct->at(0));
        }
    }
    // `return v` under a declared `T?` / `T!` puts `v` into that form (design principles 3.8;
    // coerceTo): it is the position a value enters by itself, and an error value written there
    // becomes the failed arm of that `T!`. The declared type is also the name the value is used
    // as: an unnamed
    // struct value in a declared named type is given that type here (a CAST that moves
    // nothing, or a copy when the fields are written in another order; design principles
    // 5.1, 5.2), so a named type is never erased to its shape. Applying the position's type
    // unless the value already has it is the same rule checkValue applies everywhere else;
    // a value that fits neither way is left alone for checkDeclaredReturn to report. In a
    // branch arm the position is the arm's (design principles 5.1: a `return` there is not the
    // function's return).
    Type *position = expectedExitTypeHere();
    if (position != nullptr && !position->equals(valueType)) {
        if (node_handle_t entered = coerceTo(value, position, gct->at(0))) {
            return entered;
        }
    }
    return value;
}

void Builder::enterBlockScope() {
    nodeScope_      = nodeScope_->enter("");
    graphScope_     = graphScope_->enter("");
    decoratedScope_ = decoratedScope_->enter("");
    templateScope_  = templateScope_->enter("");
}

void Builder::leaveBlockScope() {
    nodeScope_      = nodeScope_->leave();
    graphScope_     = graphScope_->leave();
    decoratedScope_ = decoratedScope_->leave();
    templateScope_  = templateScope_->leave();
}

void Builder::noteVariable(node_handle_t variable) {
    ArmBuild *arm = activeArm();
    if (arm == nullptr || nodeGraphOf(variable) != arm->graph) {
        return;
    }
    const auto [at, fresh] = arm->touched.try_emplace(variable);
    if (!fresh) {
        return;
    }
    arm->touchedOrder.push_back(variable);
    if (auto writer = modifierOf(variable); writer.has_value()) {
        at->second.writerBefore = nodeIdOf(*writer);
    }
    if (auto uses = pendingUses_.find(variable); uses != pendingUses_.end()) {
        at->second.usesBefore = uses->second;
    }
}

Builder::arm_ptr_t Builder::buildArm(
    const GCT::node_ptr_t &exec, const std::function<node_handle_t()> &body,
    runtime::GCRegionKind kind, const std::function<void(ArmBuild &)> &declare) {
    auto arm                   = std::make_shared<ArmBuild>();
    auto &draft                = currGraph_->transaction().edit();
    const uint32_t outerRegion = draft.insertRegion();
    arm->bodyId                = nextBodyId_++;
    arm->graph                 = currGraph_.get();
    arm->region                = draft.addRegion(kind, outerRegion);
    arm->kind                  = kind;
    arm->origin                = exec != nullptr ? exec->origin() : camel::source::kInvalidOriginId;
    arm->firstNode             = static_cast<draft_node_ref_t>(draft.nodeSlotCount());
    if (context_ && context_->sourceContext()) {
        const auto origin = deriveGirOrigin(
            context_,
            exec,
            camel::source::OriginKind::Graph,
            kind == runtime::GCRegionKind::Arm ? "gir.brch.case.graph" : "gir.loop.graph",
            {});
        if (origin != camel::source::kInvalidOriginId) {
            draft.setRegionOrigin(arm->region, static_cast<uint32_t>(origin));
        }
    }
    enterBlockScope();
    draft.setInsertRegion(arm->region);
    armStack_.push_back(arm.get());
    // An arm of a branch is a scope of its own for the `var`s it writes: what it binds a name to
    // is only the arm's, and the next arm starts from the value the branch was entered with.
    if (kind == runtime::GCRegionKind::Arm) {
        ssa_.beginArm(&arm->writes, nodeScope_);
    }
    // ① first cut: an arm's body is not the context that declared a name outside it. A read or a
    // write of such a name here makes the cell the declaration would have made.
    ++contextEpoch_;
    // A body given by the caller is a body of its own like any other (see visitBodyNode).
    const bool outerSynced        = synced_;
    const node_handle_t outerLast = lastSyncedNode_;
    const auto finish             = [&] {
        for (node_handle_t variable : arm->touchedOrder) {
            ArmBuild::Touched &touched = arm->touched[variable];
            if (auto writer = modifierOf(variable);
                writer.has_value() &&
                (!touched.writerBefore.has_value() || *touched.writerBefore != nodeIdOf(*writer))) {
                touched.writerAfter = *writer;
            }
            if (auto uses = pendingUses_.find(variable); uses != pendingUses_.end()) {
                touched.usesAfter = uses->second;
            }
            auto &modifiers = nodeModifierMaps_[nodeGraphOf(variable)];
            if (touched.writerBefore.has_value()) {
                modifiers[nodeIdOf(variable)] = *touched.writerBefore;
            } else {
                modifiers.erase(nodeIdOf(variable));
            }
            if (touched.usesBefore.empty()) {
                pendingUses_.erase(variable);
            } else {
                pendingUses_[variable] = touched.usesBefore;
            }
        }
        synced_         = outerSynced;
        lastSyncedNode_ = outerLast;
        if (kind == runtime::GCRegionKind::Arm) {
            ssa_.endArm();
        }
        armStack_.pop_back();
        draft.setInsertRegion(outerRegion);
        leaveBlockScope();
    };
    try {
        if (declare) {
            declare(*arm);
        }
        if (body) {
            synced_         = false;
            lastSyncedNode_ = {};
            setArmResult(*arm, body());
        } else {
            setArmResult(*arm, visitBodyNode(exec));
        }
    } catch (...) {
        finish();
        throw;
    }
    finish();
    return arm;
}

node_handle_t Builder::behindSyncGate(node_handle_t value) {
    if (!nodeIsKind(value, runtime::GCNodeKind::Gate) || normInputsOf(value).empty()) {
        return value;
    }
    return nodeDraftOf(value)->ref(normInputsOf(value).front());
}

void Builder::setArmResult(ArmBuild &arm, node_handle_t result) {
    if (arm.returned) {
        return;
    }
    if (result == nullptr) {
        result     = currGraph_->addStaticDataNode(Data::null());
        arm.output = result;
        arm.value  = result;
        arm.type   = Type::Void();
        return;
    }
    // The arm gives the GATE a sync block ends with; its value is what the GATE forwards.
    node_handle_t value = behindSyncGate(result);
    arm.output          = result;
    arm.value           = value;
    arm.type            = nodeTypeOf(value);
}

node_handle_t Builder::visitTaggedBrchNode(const GCT::node_ptr_t &gct) {
    using Kind         = GCT::BranchKind;
    const Kind kind    = gct->branchKind();
    const bool onNull  = kind == Kind::NullThen;
    const char *symbol = onNull ? "??" : "!!";

    // The left side is a `T?` (`T!`) as the name it is, and the right side is a `T` or the
    // same `T?` (design principles 3.8): neither is in the position the whole expression
    // stands at, so neither takes that position's type. The position's type applies to the
    // branch's value once, where the branch stands (`checkValue`); leaking it down here gave
    // the subject's arms a `float?` and the right side the form of the whole result.
    node_handle_t subject = nullptr;
    {
        ExpectedValueScope subjectScope(expectedValueType_, nullptr);
        subject = valueNodeOf(visit(gct->at(0)));
    }
    // `a ?? d` where `a` cannot be null is allowed, with a warning (design principles 3.8): a
    // plain value has no null case at all, and a name an `if` around it already narrowed to a
    // `T` is that same case one step later, so both are put back into `T?` and built as an
    // ordinary `??`. A `void` left side is not a value and a `T!` carries the other mark:
    // both keep the refusal below.
    Type *unopened    = valueTypeOf(nodeTypeOf(subject));
    const bool noTag  = asTagged(unopened) == nullptr;
    const bool valued = unopened != nullptr && unopened->code() != TypeCode::Void;
    if (onNull && noTag && valued) {
        subject = reopenKnownNotNull(gct->at(0), subject, gct, "??");
    }
    Type *subjectType = valueTypeOf(nodeTypeOf(subject));
    TupleType *tagged = asTagged(subjectType);
    if (tagged == nullptr || tagged->isNullable() != onNull) {
        diags_->of(SemanticDiag::TaggedOperandMismatch)
            .atOrigin(gct->origin())
            .commit(
                symbol,
                "its left side has type '" + subjectType->toString() + "', which is not a '" +
                    (onNull ? "T?" : "T!") + "'");
        throw BuildAbortException();
    }
    Type *payload          = tagged->payloadType();
    const std::string name = bindTemporary(subject);
    node_handle_t tagNode  = applyTagOperator(
        onNull ? camel::core::oper::TagIsNull : camel::core::oper::TagIsError,
        name,
        gct);
    const camel::core::OperId valueOp =
        onNull ? camel::core::oper::TagNullValue : camel::core::oper::TagErrorValue;
    const GCT::node_ptr_t exec = gct->at(1)->at(0);
    std::vector<arm_ptr_t> arms(2);

    // Arm 0 is the right-hand side, a subgraph of its own: it is entered, and so
    // evaluated, only when the tag selects it. Arm 1 takes the value out. The right
    // side's position is the payload type: a plain `T` is what it is, and a `T?` is what
    // the chained form hands on (a value of another form is left as it is, and the test
    // below names it).
    {
        ExpectedValueScope fallbackScope(expectedValueType_, payload);
        arms[0] = buildArm(exec);
    }
    // Design principles 3.8: the right-hand side is a `T`, and the result is a `T`; or
    // it is itself a `T?` (`T!` for `!!`), and the result is that: `a ?? b ?? 9` tries
    // `a`, then `b`, then gives the default. Arm 1 then hands on `a` as it is instead of
    // taking the value out. Either way it is one branch.
    Type *fallback   = arms[0]->exitType();
    const bool plain = fallback != nullptr &&
                       (payload->unify(fallback) != nullptr || entersImplicitly(payload, fallback));
    const bool chained = !plain && fallback != nullptr && entersImplicitly(subjectType, fallback);
    if (plain) {
        if (payload->unify(fallback) == nullptr) {
            coerceArmExit(arms[0], payload, gct);
        }
        arms[1] = buildArm(exec, [&] { return applyTagOperator(valueOp, name, gct); });
    } else if (chained) {
        coerceArmExit(arms[0], subjectType, gct);
        arms[1] = buildArm(exec, [&] {
            const GCT::node_ptr_t dref = tree_->makeDRef(name);
            dref->setOrigin(gct->origin());
            return valueNodeOf(visitDRefNode(dref));
        });
    } else {
        diags_->of(SemanticDiag::TaggedOperandMismatch)
            .atOrigin(gct->origin())
            .commit(
                symbol,
                "its right side has type '" +
                    (fallback ? fallback->toString() : std::string("void")) +
                    "', but the left side holds a '" + payload->toString() + "'");
        throw BuildAbortException();
    }
    return buildBranch(gct, tagNode, &arms);
}

// `x!` (design principles 3.9): the value out of `x`, and the failure it carries becomes a fault.
// It is the same structure as `x !! fail(...)`: a branch on the tag of `x`, whose arm taken when
// the value is null (has failed) raises the fault, and whose other arm is the value taken out. The
// mark does not say which tag it takes apart -- the type of `x` does -- so both arms are made here:
// a `T?` whose `null` becomes the fault `NullValue`, a `T!` whose error becomes a fault with that
// error's own kind and message. The report is located at the `!`, where the program said the take
// has to succeed.
node_handle_t Builder::visitUnwrapBrchNode(const GCT::node_ptr_t &gct) {
    node_handle_t subject = nullptr;
    {
        ExpectedValueScope subjectScope(expectedValueType_, nullptr);
        subject = valueNodeOf(visit(gct->at(0)));
    }
    Type *subjectType = valueTypeOf(nodeTypeOf(subject));
    TupleType *tagged = asTagged(subjectType);
    if (tagged == nullptr) {
        diags_->of(SemanticDiag::TaggedOperandMismatch)
            .atOrigin(gct->origin())
            .commit(
                "!",
                "its operand has type '" +
                    (subjectType != nullptr ? subjectType->toString() : std::string("void")) +
                    "', and a take reads a 'T?' or a 'T!'");
        throw BuildAbortException();
    }
    const bool onNull      = tagged->isNullable();
    const std::string name = bindTemporary(subject);
    node_handle_t tagNode  = applyTagOperator(
        onNull ? camel::core::oper::TagIsNull : camel::core::oper::TagIsError,
        name,
        gct);
    std::vector<arm_ptr_t> arms(2);
    // The arm the tag selects: there is no value to take out, so the take raises the fault.
    arms[0] = buildArm(gct, [&] {
        if (onNull) {
            // `null` becomes the fault `NullValue` (design principles 3.9). The kind says what
            // happened, and the value gives no message of its own.
            const auto textNode = [&](const char *text) {
                const data_ptr_t data =
                    tt::as_shared<Data>(std::make_shared<StringData>(std::string(text)));
                node_handle_t node = currGraph_->addStaticDataNode(data);
                rememberConstant(node, data);
                registerNodeOrigin(context_, node, gct, "gir.data");
                return node;
            };
            // A null carries no error, so there is no position of an error to say beside the `!`.
            return faultNodeOf(textNode("NullValue"), nullptr, nullptr, gct);
        }
        // The error out of the value, and its own kind, message and position out of the error: the
        // position is the one the error value records as text, and the report says it beside the
        // `!` it stands at (design principles 3.9).
        node_handle_t info   = applyTagOperator(camel::core::oper::TagErrorInfo, name, gct);
        node_handle_t kind   = memberReadNodeOf(info, Type::String(), "kind", gct);
        node_handle_t notice = memberReadNodeOf(info, Type::String(), "message", gct);
        node_handle_t madeAt = memberReadNodeOf(info, Type::String(), "location", gct);
        return faultNodeOf(kind, notice, madeAt, gct);
    });
    // The arm the tag does not select: the value taken out, which is the take's value.
    arms[1] = buildArm(gct, [&] {
        return applyTagOperator(
            onNull ? camel::core::oper::TagNullValue : camel::core::oper::TagErrorValue,
            name,
            gct);
    });
    return buildBranch(gct, tagNode, &arms);
}

// The fault of a value taken out by `!`: the call `fail(<kind>, <message>)` the program would
// write, built from the operands the branch already holds. A built node is handed to a call built
// from a synthesized GCT by binding it to a name first, which is how a call takes an operand that
// is not a GCT node of the program's own (applyTagOperatorCall takes the same route for its one
// operand). The kind and the message are ordinary arguments, so `fail` reports the fault where the
// call stands -- the `!` -- and carries what the error said.
node_handle_t Builder::faultNodeOf(
    node_handle_t kind, node_handle_t message, node_handle_t location,
    const GCT::node_ptr_t &origin) {
    const auto make = [&](GCT::node_ptr_t node) {
        node->setOrigin(origin->origin());
        return node;
    };
    // A fault with no message is the one-argument `fail(<kind>)`: the kind says what happened and
    // there is nothing to add, which is the same report the program gets from `fail('Kind')`.
    const bool withMessage  = message != nullptr;
    const bool withLocation = location != nullptr;
    size_t operands         = 1;
    if (withMessage) {
        ++operands;
    }
    if (withLocation) {
        ++operands;
    }
    GCT::node_ptr_t call = make(tree_->makeLink(operands));
    *call << make(internalOperatorDref(camel::core::constructedOperators().fail))
          << make(tree_->makeDRef(bindTemporary(kind)));
    if (withMessage) {
        *call << make(tree_->makeDRef(bindTemporary(message)));
    }
    if (withLocation) {
        // The position the error value records, which the `!` passes on so that the report can say
        // where the error was made beside the `!` it stands at (design principles 3.9).
        *call << make(tree_->makeDRef(bindTemporary(location)));
    }
    return visitLinkNode(call);
}

// `x -> f` where `x` is a `T?` or a `T!` and no overload of `f` takes it as it is (design
// principles 3.9): a branch on the tag of `x`. The arm taken when `x` is null (has failed) hands it
// on as the result; the other arm calls `f` with the value taken out, and gives a `U?` (`U!`; a
// `U` that is already of that form is kept). The value taken out may itself be tagged (`T?!`), in
// which case the call there takes it apart again.
node_handle_t Builder::peelPipeReceiver(const GCT::node_ptr_t &call, node_handle_t receiver) {
    Type *subjectType = valueTypeOf(nodeTypeOf(receiver));
    TupleType *tagged = asTagged(subjectType);
    GUARD(tagged != nullptr, "A pipe takes a receiver apart only when it is tagged.");
    const bool onNull      = tagged->isNullable();
    const std::string name = bindTemporary(receiver);
    node_handle_t tagNode  = applyTagOperator(
        onNull ? camel::core::oper::TagIsNull : camel::core::oper::TagIsError,
        name,
        call);
    const camel::core::OperId valueOp =
        onNull ? camel::core::oper::TagNullValue : camel::core::oper::TagErrorValue;
    GCT::node_ptr_t passed = tree_->makeDRef(GCT::kPassedValueName);
    passed->setOrigin(call->at(1)->origin());

    std::vector<arm_ptr_t> arms(2);
    Type *resultType = nullptr;
    arms[1]          = buildArm(call, [&] {
        insertNode(GCT::kPassedValueName, applyTagOperator(valueOp, name, call));
        ExpectedValueScope noPosition(expectedValueType_, nullptr);
        node_handle_t result = behindSyncGate(visitPipeLink(call, passed));
        Type *type           = valueTypeOf(nodeTypeOf(result));
        if (onNull) {
            resultType = type->code() == TypeCode::Void || asNullable(type) != nullptr
                             ? type
                             : TupleType::nullable(type);
        } else {
            resultType = asFallible(type) != nullptr ? type : TupleType::fallible(type);
        }
        return resultType == type ? result : castNodeTo(result, resultType, call);
    });
    arms[0]          = buildArm(call, [&] {
        if (onNull) {
            node_handle_t none = currGraph_->addStaticDataNode(Data::null());
            registerNodeOrigin(context_, none, call, "gir.data");
            return resultType->code() == TypeCode::Void ? none : castNodeTo(none, resultType, call);
        }
        const GCT::node_ptr_t dref = tree_->makeDRef(name);
        dref->setOrigin(call->origin());
        node_handle_t failed = valueNodeOf(visitDRefNode(dref));
        return resultType->equals(subjectType) ? failed : castNodeTo(failed, resultType, call);
    });
    return buildBranch(call, tagNode, &arms);
}

node_handle_t
Builder::visitTaggedMatch(const GCT::node_ptr_t &gct, node_handle_t scrutinee, TupleType *type) {
    using CaseType       = GCT::CaseType;
    const auto malformed = [&](const std::string &why) {
        diags_->of(SemanticDiag::TaggedMatchCases)
            .atOrigin(gct->origin())
            .commit(type->toString(), why);
        throw BuildAbortException();
    };
    // DESIGN-QUESTION(nullable-error) Q4: exactly the tagged case and one other.
    // A case with a guard is taken only where its guard holds, so it is not the case that
    // opens the value: each side needs one case without a guard, and the cases written before
    // it may carry guards.
    std::vector<GCT::node_ptr_t> taggedSide, restSide;
    for (size_t i = 1; i < gct->size(); ++i) {
        const auto &caseNode = gct->at(i);
        const auto caseType  = caseNode->caseType();
        const bool isNull    = caseType == CaseType::Value &&
                               caseNode->at(0)->type() == GCT::NodeKind::DATA &&
                               caseNode->at(0)->data()->type()->code() == TypeCode::Void;
        if (isNull || caseType == CaseType::Error) {
            if (isNull != type->isNullable()) {
                malformed(
                    isNull ? "'case null' needs a value that may be null"
                           : "'case error' needs a value that may have failed");
            }
            taggedSide.push_back(caseNode);
        } else if (caseType == CaseType::Bind || caseType == CaseType::Else) {
            restSide.push_back(caseNode);
        } else {
            malformed("a literal case cannot be compared with a value that is not opened yet");
        }
    }
    const bool anyGuard = hasGuardedCase(gct, 1);
    if (!anyGuard) {
        // Without a guard the cases of a side are one and the same case: what the old form
        // says, and what its reports name.
        if (taggedSide.size() > 1) {
            malformed(
                std::string("it has more than one '") +
                (type->isNullable() ? "case null" : "case error") + "'");
        }
        if (restSide.size() > 1) {
            malformed("it has more than one case for the value");
        }
    }
    const auto openingCase = [&](const std::vector<GCT::node_ptr_t> &side) -> GCT::node_ptr_t {
        // The case that opens the value of its side: the one without a guard. Every case
        // written after it for the same side can never be taken.
        GCT::node_ptr_t opening = nullptr;
        for (const GCT::node_ptr_t &caseNode : side) {
            const bool guarded = tree_->caseGuardOf(caseNode) != nullptr;
            if (opening != nullptr && !guarded) {
                malformed("a case of one side follows the case that takes that side");
            }
            if (!guarded && opening == nullptr) {
                opening = caseNode;
            }
        }
        return opening;
    };
    const GCT::node_ptr_t taggedCase = openingCase(taggedSide);
    const GCT::node_ptr_t restCase   = openingCase(restSide);
    if (taggedCase == nullptr) {
        malformed(type->isNullable() ? "'case null' is missing" : "'case error e' is missing");
    }
    if (restCase == nullptr) {
        malformed("the case for the value is missing ('case v' or 'case _')");
    }

    const std::string name = bindTemporary(scrutinee);
    const auto tagOf       = [&](const GCT::node_ptr_t &origin) {
        return applyTagOperator(
            type->isNullable() ? camel::core::oper::TagIsNull : camel::core::oper::TagIsError,
            name,
            origin);
    };
    if (anyGuard) {
        // The cases in written order, as one decision list: each tests the side it takes, and
        // the cases written after it are the `else` of its step, so a guard that does not hold
        // leaves the value to them.
        std::vector<CaseStep> steps;
        for (size_t i = 1; i < gct->size(); ++i) {
            const GCT::node_ptr_t &caseNode = gct->at(i);
            const auto caseType             = caseNode->caseType();
            const bool isNull   = caseType == CaseType::Value &&
                                  caseNode->at(0)->type() == GCT::NodeKind::DATA &&
                                  caseNode->at(0)->data()->type()->code() == TypeCode::Void;
            const bool onTagged = isNull || caseType == CaseType::Error;
            CaseStep caseStep;
            caseStep.guard = tree_->caseGuardOf(caseNode);
            caseStep.exec  = caseNode->at(caseNode->size() - 1);
            if (caseStep.guard != nullptr || i + 1 < gct->size()) {
                // The last case is the one the list ends at, and it needs no test: nothing
                // written after it can meet the value. Every other case says which side it
                // takes, so that the value a guard of a case before it refused reaches it.
                node_handle_t tag  = tagOf(caseNode);
                caseStep.condition = onTagged ? tag : negateCondition(tag, caseNode);
            }
            caseStep.bind = [&, caseNode, onTagged, isNull, caseType] {
                if (onTagged) {
                    if (type->isFallible()) {
                        insertNode(
                            caseNode->binding(),
                            applyTagOperator(camel::core::oper::TagErrorInfo, name, caseNode));
                    }
                } else if (caseType == CaseType::Bind) {
                    insertNode(
                        caseNode->binding(),
                        applyTagOperator(
                            type->isNullable() ? camel::core::oper::TagNullValue
                                               : camel::core::oper::TagErrorValue,
                            name,
                            caseNode));
                }
            };
            steps.push_back(std::move(caseStep));
        }
        return buildCaseChain(steps, gct);
    }

    node_handle_t tagNode            = tagOf(gct);
    const GCT::node_ptr_t taggedExec = taggedCase->at(taggedCase->size() - 1);
    const GCT::node_ptr_t restExec   = restCase->at(0);
    std::vector<arm_ptr_t> arms(2);
    arms[0] = buildArm(taggedExec, [&] {
        if (type->isFallible()) {
            insertNode(
                taggedCase->binding(),
                applyTagOperator(camel::core::oper::TagErrorInfo, name, taggedCase));
        }
        return visitBodyNode(taggedExec);
    });
    arms[1] = buildArm(restExec, [&] {
        if (restCase->caseType() == CaseType::Bind) {
            insertNode(
                restCase->binding(),
                applyTagOperator(
                    type->isNullable() ? camel::core::oper::TagNullValue
                                       : camel::core::oper::TagErrorValue,
                    name,
                    restCase));
        }
        return visitBodyNode(restExec);
    });
    return buildBranch(gct, tagNode, &arms);
}

namespace {

bool isNullLiteral(const GCT::node_ptr_t &expr) {
    return expr->type() == GCT::NodeKind::DATA && expr->data()->type()->code() == TypeCode::Void;
}

bool isLogicalBranch(const GCT::node_ptr_t &expr, GCT::BranchKind kind) {
    return expr->type() == GCT::NodeKind::BRCH && expr->branchKind() == kind;
}

/// The right side of the `&&` / `||` branch `brch` (see GCT::BranchKind for its layout).
GCT::node_ptr_t rightSideOf(const GCT::node_ptr_t &brch) {
    const bool isAnd = brch->branchKind() == GCT::BranchKind::LogicalAnd;
    return brch->at(isAnd ? 1 : 2)->at(0)->at(0);
}

/// One comparison of a name with `null` inside a condition.
struct NullTest {
    std::string name;
    GCT::node_ptr_t expr;    // the comparison
    GCT::node_ptr_t subject; // the name in it
    /// The name is not null where the condition the test is part of holds (`x != null`), as
    /// opposed to where it does not (`x == null`).
    bool nonNullWhenTrue;
    /// Not under a `!` (`!(x == null)` is not one of the forms narrowing follows).
    bool direct;
};

/// `expr` as the comparison of a name with `null`, in either order.
std::optional<NullTest> nullTestOf(const GCT::node_ptr_t &expr) {
    if (expr->type() != GCT::NodeKind::LINK || expr->size() != 3 ||
        expr->at(0)->type() != GCT::NodeKind::DREF) {
        return std::nullopt;
    }
    const std::string op = expr->at(0)->name();
    if (op != "__eq__" && op != "__neq__") {
        return std::nullopt;
    }
    const bool nullFirst     = isNullLiteral(expr->at(1));
    const auto &subject      = expr->at(nullFirst ? 2 : 1);
    const auto &comparedWith = expr->at(nullFirst ? 1 : 2);
    if (!isNullLiteral(comparedWith) || subject->type() != GCT::NodeKind::DREF) {
        return std::nullopt;
    }
    return NullTest{subject->name(), expr, subject, op == "__neq__", true};
}

/// Every comparison of a name with `null` the condition `expr` is made of, looking through
/// `&&`, `||` and `!`. This is wider than what narrowing follows (see conjunctsOf): the
/// tests found here and not followed are the ones a diagnostic explains.
void collectNullTests(const GCT::node_ptr_t &expr, bool negated, std::vector<NullTest> &tests) {
    if (auto test = nullTestOf(expr)) {
        test->nonNullWhenTrue = test->nonNullWhenTrue != negated;
        test->direct          = test->direct && !negated;
        tests.push_back(std::move(*test));
    } else if (
        expr->type() == GCT::NodeKind::LINK && expr->size() == 2 &&
        expr->at(0)->type() == GCT::NodeKind::DREF && expr->at(0)->name() == "__not__") {
        collectNullTests(expr->at(1), !negated, tests);
    } else if (
        isLogicalBranch(expr, GCT::BranchKind::LogicalAnd) ||
        isLogicalBranch(expr, GCT::BranchKind::LogicalOr)) {
        collectNullTests(expr->at(0), negated, tests);
        collectNullTests(rightSideOf(expr), negated, tests);
    }
}

/// The operands that `&&` joins in `expr` (`expr` itself when it is not an `&&`). Each of
/// them holds where `expr` does: a test against null among them narrows the then arm
/// (design principles 3.8).
void conjunctsOf(const GCT::node_ptr_t &expr, std::vector<const GCT::Node *> &conjuncts) {
    if (isLogicalBranch(expr, GCT::BranchKind::LogicalAnd)) {
        conjunctsOf(expr->at(0), conjuncts);
        conjunctsOf(rightSideOf(expr), conjuncts);
    } else {
        conjuncts.push_back(expr);
    }
}

/// Whether the name is written as a DREF anywhere in `node`. A use of another declaration of
/// the same name counts too, and a name kept in a constant (an element of an array literal)
/// is not seen: the answer only decides whether a diagnostic gets a note.
bool mentionsName(const GCT::node_ptr_t &node, const std::string &name) {
    if (node == nullptr) {
        return false;
    }
    if (node->type() == GCT::NodeKind::DREF && node->name() == name) {
        return true;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (mentionsName(node->at(i), name)) {
            return true;
        }
    }
    return false;
}

} // namespace

node_handle_t Builder::nullComparison(
    const std::string &group, const GCT::node_ptr_t &gct, const std::vector<Argument> &operands,
    const type_vec_t &types) {
    if ((group != "__eq__" && group != "__neq__") || operands.size() != 2) {
        return nullptr;
    }
    const bool nullFirst = isNullLiteral(operands[0].expr);
    if (nullFirst == isNullLiteral(operands[1].expr)) {
        return nullptr; // no `null` written, or two
    }
    // Only a `T?` has the tag asked about. Two `T?` values are not compared (no `null` is
    // written then).
    const size_t subject = nullFirst ? 1 : 0;
    Type *subjectType    = valueTypeOf(types[subject]);
    if (asNullable(subjectType) == nullptr) {
        // A value whose type is never null (`5`, an `int`, a name already narrowed to a `T`):
        // the test is allowed and its result is fixed, which is worth a warning (design
        // principles 3.8). The value itself is not needed, so nothing evaluates it. `null`
        // itself (type `void`) is left to the comparison of two `null`s, which is refused.
        if (subjectType == nullptr || subjectType->code() == TypeCode::Void) {
            return nullptr;
        }
        const bool fixed      = group == "__neq__";
        const auto &written   = operands[subject].expr;
        const std::string who = written->type() == GCT::NodeKind::DREF
                                    ? std::format("'{}'", written->name())
                                    : std::string("This value");
        diags_->of(SemanticDiag::NullTestNeverNull)
            .atOrigin(gct->origin())
            .commit(who, subjectType->toString(), fixed ? "true" : "false");
        const GCT::node_ptr_t literal =
            tree_->makeData(tt::as_shared<Data>(std::make_shared<BoolData>(fixed)));
        literal->setOrigin(gct->origin());
        return visitDataNode(literal);
    }
    node_handle_t isNull = applyTagOperator(
        camel::core::oper::TagIsNull,
        bindTemporary(valueOf(operands[subject].node)),
        gct);
    return group == "__eq__" ? isNull : applyTagOperator("__not__", bindTemporary(isNull), gct);
}

bool Builder::isNarrowedName(const GCT::node_ptr_t &expr) {
    if (expr->type() != GCT::NodeKind::DREF) {
        return false;
    }
    // The scope maps the name to the value the narrowing `if` bound in its arm, also from an
    // arm or a function nested in that arm (which reaches it through a capture).
    const auto bound = nodeScope_->get(expr->name());
    return bound.has_value() && narrowedValues_.contains(*bound);
}

node_handle_t Builder::reopenKnownNotNull(
    const GCT::node_ptr_t &expr, node_handle_t subject, const GCT::node_ptr_t &at,
    const char *construct) {
    // Design principles 3.8: the construct is still allowed on a left side that cannot be
    // null; it is applied to the value put back into `T?`, so that it is checked and built
    // exactly as on a `T?` (the right side of `??` still has to fit, the cases of the `match`
    // still have to be its fixed patterns), and only its null arm can never be taken.
    Type *type = valueTypeOf(nodeTypeOf(subject));
    // A name is named as it is written; anything else (`a + 1`, `f()`) is named by the text
    // that produced it, so the reader is told which value cannot be null.
    std::string who = expr->type() == GCT::NodeKind::DREF ? expr->name() : sourceTextOf(expr);
    if (who.empty()) {
        who = "This value";
    }
    diags_->of(SemanticDiag::KnownNotNull)
        .atOrigin(at->origin())
        .commit(who, type->toString(), construct);
    node_handle_t reopened = coerceTo(subject, TupleType::nullable(type), at);
    GUARD(reopened != nullptr, "A value always enters the nullable form of its own type.");
    return reopened;
}

node_handle_t Builder::visitConditionBrchNode(const GCT::node_ptr_t &gct) {
    using Kind         = GCT::BranchKind;
    using CaseType     = GCT::CaseType;
    const Kind kind    = gct->branchKind();
    const bool logical = kind == Kind::LogicalAnd || kind == Kind::LogicalOr;
    if (gct->size() != 3 || gct->at(1)->caseType() != CaseType::True ||
        gct->at(2)->caseType() != CaseType::Else) {
        GUARD(!logical, "'&&' and '||' are lowered with a true arm and an else arm.");
        return nullptr; // a `match`
    }
    const GCT::node_ptr_t &cond = gct->at(0);
    std::vector<NullTest> tests;
    collectNullTests(cond, false, tests);
    if (!logical && tests.empty()) {
        return nullptr; // an `if` that tests no name against null
    }

    // `&&` and `||` are branches (design principles 4.2), but their operands are not in the
    // position the whole expression stands at: the condition and both sides are `bool`
    // whatever that position wants. The position's type applies to the branch's value once,
    // where the branch stands (`checkValue`); leaking it down here made a `bool?` operand out
    // of the literal `false` in `let o: bool? = true || false`.
    Type *const operandType = logical ? Type::Bool() : expectedValueType_;
    ExpectedValueScope operandScope(expectedValueType_, operandType);

    // Narrowing (design principles 3.8). In the arm of `if x != null then A else B`
    // that excludes null, `x` is a `T`: the arm starts by taking the value out of `x`, and
    // the name `x` stands for that value inside the arm, as `v` does in
    // `match x { case null => B  case v => A }`. The value is taken out inside the arm
    // because doing so has a meaning only where the arm is selected.
    //
    // It applies to a name bound by `let` or a parameter (a `var` may be rewritten between
    // the test and the use), and to the direct forms only: `x != null` or `null != x` that
    // is the whole condition or one of the operands `&&` joins narrows the then arm
    // (`if x != null && ready then ...`); `x == null` or `null == x` that is the whole
    // condition narrows the else arm. Nothing under `!` or `||` narrows the arms of the `if`,
    // and the else arm of a conjunction learns nothing. A test that is found but not
    // followed is kept as the explanation of an error in the arm it would have narrowed.
    struct Opened {
        std::string name;
        GCT::node_ptr_t subject; // the name as the condition wrote it
        std::string temporary;   // what the arm captures (bindTemporary)
    };
    struct Refused {
        std::string name;
        std::string type;
        DiagLabel label;
    };
    struct Arm {
        GCT::node_ptr_t exec;
        std::vector<Opened> opened;
        std::vector<Refused> refused;
    };
    Arm thenArm{gct->at(1)->at(0), {}, {}}, elseArm{gct->at(2)->at(0), {}, {}};
    const std::optional<NullTest> whole = nullTestOf(cond);
    std::vector<const GCT::Node *> conjuncts;
    conjunctsOf(cond, conjuncts);
    for (const NullTest &test : tests) {
        const auto bound    = nodeAt(test.name);
        TupleType *nullable = bound.has_value() && *bound != nullptr
                                  ? asNullable(valueTypeOf(nodeTypeOf(*bound)))
                                  : nullptr;
        if (nullable == nullptr) {
            continue; // not a `T?`: nothing to narrow (and the comparison itself is an error)
        }
        Arm &arm            = test.nonNullWhenTrue ? thenArm : elseArm;
        const bool conjunct = std::ranges::find(conjuncts, test.expr) != conjuncts.end();
        const bool follows =
            test.direct && conjunct && (test.nonNullWhenTrue || conjuncts.size() == 1);
        const bool mutableName =
            isVariable(*bound) || ssa_.find(nodeScope_, test.name) != nullptr;
        // A name a closure captured is not a variable any more once the capture is by value
        // (design principles 3.5, 197): the port is the value the name had where the closure was
        // made, and every write of the name is refused from then on (197, 198), so nothing can
        // rewrite it between the test and the use. Narrowing it is therefore sound -- BENIGN on
        // purpose: the arm is kept, and the message below is the one a `var` that really can be
        // rewritten still gets. `ok_narrowing_a_captured_nullable_var` pins it.
        if (follows && !mutableName) {
            if (std::ranges::find(arm.opened, test.name, &Opened::name) == arm.opened.end()) {
                arm.opened.push_back({test.name, test.subject, {}});
            }
            continue;
        }
        const char *why =
            mutableName ? "a 'var' may be rewritten between the test and the use (bind its value "
                          "with 'let' and test that)"
            : test.direct && conjunct
                ? "where the operands of '&&' do not all hold, nothing is known about "
                  "any one of them"
                : "narrowing follows a test that is the whole condition or an operand "
                  "of '&&', not one under '||' or '!'";
        arm.refused.push_back(
            {test.name,
             nullable->toString(),
             DiagLabel{
                 SourceRange{test.subject->origin()},
                 std::format(
                     "'{}' still has the type '{}' in this arm; the test of it against null "
                     "does not narrow it: {}",
                     test.name,
                     nullable->toString(),
                     why),
                 ""}});
    }

    // The condition. One followed test that is the whole condition selects the arm by the
    // tag itself, which is the branch of the `match` above: arm 0 is the null arm. Any other
    // condition is a bool as in every `if`: arm 0 is the then arm.
    const bool byTag = whole.has_value() && thenArm.opened.size() + elseArm.opened.size() == 1;
    for (Arm *arm : {&thenArm, &elseArm}) {
        for (Opened &opened : arm->opened) {
            opened.temporary = bindTemporary(valueNodeOf(visit(opened.subject)));
        }
    }
    node_handle_t condNode =
        byTag ? applyTagOperator(
                    camel::core::oper::TagIsNull,
                    (thenArm.opened.empty() ? elseArm : thenArm).opened.front().temporary,
                    cond)
              : valueNodeOf(visit(cond));

    const char *symbol = kind == Kind::LogicalAnd ? "&&" : "||";
    // Reported at the operand that is not a bool.
    const auto requireBool = [&](Type *type, const char *side, const GCT::node_ptr_t &operand) {
        type = valueTypeOf(type);
        if (type == nullptr || type->code() != TypeCode::Bool) {
            const auto origin = operand->origin();
            diags_->of(SemanticDiag::LogicalOperandNotBool)
                .atOrigin(origin != 0 ? origin : gct->origin())
                .commit(symbol, side, type != nullptr ? type->toString() : std::string("void"));
            throw BuildAbortException();
        }
    };
    if (logical) {
        requireBool(nodeTypeOf(condNode), "left", cond);
    }

    const auto armOf = [&](const Arm &arm) {
        const size_t errorsBefore = diags_->count(Severity::Error);
        const size_t diagsBefore  = diags_->count();
        try {
            if (arm.opened.empty()) {
                return buildArm(arm.exec);
            }
            return buildArm(arm.exec, [&] {
                for (const Opened &opened : arm.opened) {
                    // Opened whether or not the arm seems to use the name: a name can be
                    // written where no DREF shows it (the elements of an array literal are
                    // names kept in the constant), and an unused node costs nothing at run
                    // time, as nothing depends on it.
                    node_handle_t value = applyTagOperator(
                        camel::core::oper::TagNullValue,
                        opened.temporary,
                        opened.subject);
                    [[maybe_unused]] const bool bound = insertNode(opened.name, value);
                    GUARD(bound, "A narrowed name is the first name of its arm.");
                    narrowedValues_.insert(value);
                }
                return visitBodyNode(arm.exec);
            });
        } catch (const BuildAbortException &) {
            // An error in an arm that uses a name the condition tested without narrowing it,
            // and that speaks of the name's type: most likely the name was used as a `T`.
            const auto errors = diags_->errors();
            const auto first =
                errors.begin() + static_cast<std::ptrdiff_t>(std::min(errorsBefore, errors.size()));
            for (const Refused &refused : arm.refused) {
                if (mentionsName(arm.exec, refused.name) &&
                    std::any_of(first, errors.end(), [&](const Diagnostic *d) {
                        return d->message.find(refused.type) != std::string::npos;
                    })) {
                    diags_->addRelatedToErrorsFrom(diagsBefore, refused.label, 3);
                }
            }
            throw;
        }
    };
    // Arm 0 is the one the condition selects first: the null arm by tag, the then arm else.
    const bool thenFirst = !byTag || thenArm.opened.empty();
    std::vector<arm_ptr_t> arms(2);
    arms[thenFirst ? 0 : 1] = armOf(thenArm);
    arms[thenFirst ? 1 : 0] = armOf(elseArm);
    if (logical) {
        // The right side is the then arm of `&&` and the else arm of `||`.
        const bool rightIsThen = kind == Kind::LogicalAnd;
        requireBool(arms[rightIsThen == thenFirst ? 0 : 1]->exitType(), "right", rightSideOf(gct));
    }
    // An `if` without `else` has no value (design principles 3.7; see buildBranch).
    const bool valueless = !logical && elseArm.exec->size() == 0;
    return buildBranch(gct, condNode, &arms, valueless);
}

node_handle_t Builder::visitBrchNode(const GCT::node_ptr_t &gct) {
    ENTER("BRCH");
    const auto kind = gct->branchKind();
    if (kind == GCT::BranchKind::NullThen || kind == GCT::BranchKind::ErrorThen) {
        node_handle_t node = visitTaggedBrchNode(gct);
        LEAVE("BRCH");
        return node;
    }
    if (kind == GCT::BranchKind::Unwrap) {
        node_handle_t node = visitUnwrapBrchNode(gct);
        LEAVE("BRCH");
        return node;
    }
    // `&&`, `||`, and an `if` whose condition compares names with `null` (design principles
    // 3.8). Any other `if`, and every `match`, is built below.
    if (node_handle_t node = visitConditionBrchNode(gct)) {
        LEAVE("BRCH");
        return node;
    }
    // The condition of an `if` is a `bool` (design principles 3.7), and the value a `match`
    // selects on is of its own type: neither is in the position the branch stands at, so the
    // position's type must not leak into what is built there. The position applies to
    // the branch's value once, where the branch stands.
    const bool ifBranch = gct->size() > 1 && gct->at(1)->caseType() == GCT::CaseType::True;
    node_handle_t condNode{};
    if (ifBranch) {
        condNode = visitInPosition(gct->at(0), Type::Bool());
    } else {
        ExpectedValueScope scrutineeScope(expectedValueType_, nullptr);
        condNode = valueNodeOf(visit(gct->at(0)));
    }
    node_handle_t node{};
    // A `match` on a value that cannot be null is left to the plain match below: only the
    // narrowed name is put back into `T?` here, so that `case null` over it is still checked
    // as it is over a `T?` (`??` treats every value that cannot be null the same way, see
    // visitTaggedBrchNode).
    if (asTagged(valueTypeOf(nodeTypeOf(condNode))) == nullptr && isNarrowedName(gct->at(0))) {
        // `match x { case null => ...  case v => ... }` where an `if` around it already
        // narrowed `x` to a `T` (design principles 3.8): allowed, with a warning. A match
        // without `case null` is an ordinary match on the `T`.
        const bool nullCase = std::any_of(gct->begin() + 1, gct->end(), [](const auto &c) {
            return c->caseType() == GCT::CaseType::Value && isNullLiteral(c->at(0));
        });
        if (nullCase) {
            condNode = reopenKnownNotNull(gct->at(0), condNode, gct, "match");
        }
    }
    if (TupleType *tagged = asTagged(valueTypeOf(nodeTypeOf(condNode)))) {
        node = visitTaggedMatch(gct, condNode, tagged);
    } else if (EnumType *enumType = asEnumType(valueTypeOf(nodeTypeOf(condNode)))) {
        node = visitEnumMatch(gct, condNode, enumType);
    } else {
        for (size_t i = 1; i < gct->size(); ++i) {
            const GCT::node_ptr_t &boundCase = gct->at(i);
            if (boundCase->caseType() == GCT::CaseType::Bind ||
                boundCase->caseType() == GCT::CaseType::Error) {
                // The two patterns that bind are the fixed forms of `T?` and `T!` (design
                // principles 3.8): over any other type there is no mark to take apart.
                const bool isError = boundCase->caseType() == GCT::CaseType::Error;
                diags_->of(SemanticDiag::IdentifierPatternNeedsNullableOrErrorType)
                    .atOrigin(boundCase->origin())
                    .commit(
                        (isError ? "error " : "") + boundCase->binding(),
                        nodeTypeOf(condNode)->toString());
                throw BuildAbortException();
            }
        }
        requireMatchDefault(gct, condNode);
        node = buildBranch(gct, condNode);
    }
    LEAVE("BRCH");
    return node;
}

void Builder::requireMatchDefault(const GCT::node_ptr_t &gct, node_handle_t scrutinee) {
    using CaseType = GCT::CaseType;
    bool hasTrue = false, hasFalse = false, anyCase = false;
    for (size_t i = 1; i < gct->size(); ++i) {
        const auto &caseNode = gct->at(i);
        const auto caseType  = caseNode->caseType();
        if (caseType == CaseType::Else) {
            if (!caseNode->guardedCase()) {
                return; // an unguarded `case _` is the default of the match
            }
            // `case _ when c`: the branch is entered only when `c` holds, so it is not a
            // default. The cases written after it are still reached (the guarded wildcard does
            // not end the match), and the match still needs one.
            continue;
        }
        if (caseType != CaseType::Value) {
            continue;
        }
        anyCase = true;
        if (caseNode->guardedCase()) {
            // A guarded case covers nothing on its own (and Rust the same): the value a false guard
            // refuses is matched by the cases written after it, so it counts for neither `case _`
            // nor a bool's values.
            continue;
        }
        if (caseNode->at(0)->type() == GCT::NodeKind::DATA) {
            const auto literal = std::dynamic_pointer_cast<BoolData>(caseNode->at(0)->data());
            if (literal) {
                (literal->data() ? hasTrue : hasFalse) = true;
            }
        }
    }
    if (!anyCase) {
        return; // an `if`
    }
    Type *type = valueTypeOf(nodeTypeOf(scrutinee));
    if (type == Type::Bool() && hasTrue && hasFalse) {
        return; // every value of the type has a case
    }
    // Design principles 3.7: a `match` must have a default case, and the compiler adds no
    // arm the program does not show. A `match` without `case _` is therefore refused here
    // (the fixed patterns over `T?` / `T!` never reach this function).
    diags_->of(SemanticDiag::MatchWithoutDefault).atOrigin(gct->origin()).commit(type->toString());
    throw BuildAbortException();
}

bool Builder::hasGuardedCase(const GCT::node_ptr_t &gct, size_t first) {
    for (size_t i = first; i < gct->size(); ++i) {
        if (tree_->caseGuardOf(gct->at(i)) != nullptr) {
            return true;
        }
    }
    return false;
}

node_handle_t Builder::staticBool(bool value, const GCT::node_ptr_t &origin) {
    node_handle_t node = currGraph_->addStaticDataNode(
        tt::as_shared<Data>(std::make_shared<PrimaryData<bool>>(value)));
    registerNodeOrigin(context_, node, origin, "gir.data");
    return node;
}

node_handle_t Builder::negateCondition(node_handle_t value, const GCT::node_ptr_t &origin) {
    // `!b` is the branch `if b then false else true`: `not` over a bool, with no new node kind.
    std::vector<arm_ptr_t> two(2);
    two[0] = buildArm(origin, [&] { return staticBool(false, origin); });
    two[1] = buildArm(origin, [&] { return staticBool(true, origin); });
    return buildBranch(origin, value, &two);
}

node_handle_t Builder::buildCaseChain(std::vector<CaseStep> &steps, const GCT::node_ptr_t &origin) {
    node_handle_t always = staticBool(true, origin);
    // The condition of a case: the test of its pattern and, when it has a guard, that guard as
    // well. The guard is read in the arm the pattern's test enters, so it sees the names the
    // pattern binds and is not evaluated at all for a value the pattern does not match
    // (design principles 4.2: `a && b` is `if a then b else false`).
    const auto conditionOf = [&](CaseStep &step) {
        const auto guardValue = [&] {
            node_handle_t guard = valueNodeOf(visitInPosition(step.guard, Type::Bool()));
            Type *guardType     = valueTypeOf(nodeTypeOf(guard));
            if (guardType == nullptr || guardType->code() != TypeCode::Bool) {
                diags_->of(SemanticDiag::ConditionNotBool)
                    .atOrigin(step.guard->origin())
                    .commit(guardType == nullptr ? "?" : guardType->toString());
                throw BuildAbortException();
            }
            return guard;
        };
        if (step.condition == nullptr) {
            // `case _ when c`: the case tests nothing itself, so the guard is its whole
            // condition. The names the pattern binds are taken out all the same.
            std::vector<arm_ptr_t> one(1);
            one[0] = buildArm(step.exec, [&] {
                step.bind();
                return guardValue();
            });
            return buildBranch(origin, always, &one);
        }
        std::vector<arm_ptr_t> held(2);
        held[0] = buildArm(step.exec, [&] {
            step.bind();
            return guardValue();
        });
        held[1] = buildArm(step.exec, [&] { return staticBool(false, origin); });
        return buildBranch(origin, step.condition, &held);
    };

    // `step(i)` is the value of the list from case i on. The cases after a case are the `else`
    // of its own step, and are built there: a guard that does not hold hands the value to them,
    // and they are reached no other way.
    std::function<node_handle_t(size_t)> step = [&](size_t i) -> node_handle_t {
        CaseStep &caseStep      = steps[i];
        node_handle_t condition = caseStep.condition;
        if (caseStep.guard != nullptr) {
            condition = conditionOf(caseStep);
        }
        if (condition == nullptr) {
            // The case that ends the list: an unguarded `case _` (the checks of the form
            // refused a `match` that can reach a value none of its cases takes). Its arm is the
            // only one, and the runtime takes it: the branch has no case value.
            std::vector<arm_ptr_t> one(1);
            one[0] = buildArm(caseStep.exec, [&] {
                caseStep.bind();
                return visitBodyNode(caseStep.exec);
            });
            return buildBranch(origin, always, &one);
        }
        std::vector<arm_ptr_t> two(2);
        two[0] = buildArm(caseStep.exec, [&] {
            caseStep.bind();
            return visitBodyNode(caseStep.exec);
        });
        two[1] = buildArm(caseStep.exec, [&] {
            if (i + 1 < steps.size()) {
                return step(i + 1);
            }
            // Nothing is written after this case: no value reaches here (the checks of the form
            // refused a `match` that can fall off its end), but the arm the test does not take
            // is still needed -- the branch offers the join one value of the arms' type. It is
            // the body of this case's own arm, as the arm an exhaustive `match` over an enum
            // adds for the value it cannot meet.
            caseStep.bind();
            return visitBodyNode(caseStep.exec);
        });
        return buildBranch(origin, condition, &two);
    };
    return step(0);
}

node_handle_t Builder::buildGuardedMatch(const GCT::node_ptr_t &gct, node_handle_t condNode) {
    // The value is read once, into a name every case is compared with: a case value is a
    // literal, and the comparison is the one `==` of that type makes, so `case 3` against an
    // `f32` compares it with 3.0 (design principles 5.1) exactly as the branch that dispatches
    // by case value does, and a case value of another type is the same report that branch gives.
    const std::string name = bindTemporary(condNode);
    Type *subjectType      = valueTypeOf(nodeTypeOf(condNode));
    std::vector<CaseStep> steps;
    for (size_t i = 1; i < gct->size(); ++i) {
        const GCT::node_ptr_t &caseNode = gct->at(i);
        CaseStep caseStep;
        caseStep.guard = tree_->caseGuardOf(caseNode);
        caseStep.bind  = [] {};
        switch (caseNode->caseType()) {
        case GCT::CaseType::Value: {
            // The comparison gets a node of its own: the CASE keeps the one it was built with,
            // and a node of this tree has one parent. The case value is a pattern constant -- a
            // literal, or a name that folds to one -- so the copy is the same value, and nothing
            // is evaluated twice by taking it.
            node_handle_t valueNode = valueNodeOf(visit(caseNode->at(0)));
            Type *caseType          = valueTypeOf(nodeTypeOf(valueNode));
            GCT::node_ptr_t operand = tree_->clone(caseNode->at(0));
            bool converted          = false;
            if (const std::optional<literal::Value> pattern = literalValueOfExpr(caseNode->at(0));
                pattern.has_value() && subjectType != nullptr && subjectType->isPrimitive() &&
                !subjectType->assignableFrom(caseType) &&
                literal::kindEnters(*pattern, subjectType)) {
                if (const auto data = pattern->toData(subjectType); data.has_value()) {
                    operand   = tree_->makeData(*data);
                    converted = true;
                }
            }
            if (!converted && (subjectType == nullptr || !subjectType->assignableFrom(caseType))) {
                diags_->of(SemanticDiag::MatchCaseTypeMismatch)
                    .atOrigin(caseNode->at(0)->origin())
                    .commit(
                        subjectType == nullptr ? std::string("?") : subjectType->toString(),
                        caseType->toString());
                throw BuildAbortException();
            }
            caseStep.condition = applyInternalOperator(
                "__eq__",
                nullptr,
                {tree_->makeDRef(name), operand},
                caseNode);
            caseStep.exec = caseNode->at(1);
            break;
        }
        case GCT::CaseType::Else:
            // `case _`, guarded or not: it tests nothing itself. A guarded one leaves the value
            // to the cases written after it when its guard does not hold.
            caseStep.exec = caseNode->at(0);
            break;
        default:
            throw std::runtime_error("A guarded match case is a value or `_`.");
        }
        steps.push_back(std::move(caseStep));
    }
    return buildCaseChain(steps, gct);
}

node_handle_t Builder::buildBranch(
    const GCT::node_ptr_t &gct, node_handle_t condNode, const std::vector<arm_ptr_t> *arms,
    bool valueless) {
    if (arms == nullptr && hasGuardedCase(gct, 1)) {
        return buildGuardedMatch(gct, condNode);
    }
    node_handle_t joinNode = currGraph_->addJoinNode(nullptr, nullptr, 0);
    node_handle_t brchNode = currGraph_->addBrchNode(Type::Int64(), joinNode, 0);
    registerNodeOrigin(context_, brchNode, gct, "gir.brch");
    registerNodeOrigin(
        context_,
        joinNode,
        gct,
        "gir.join",
        {semanticPart(
            camel::source::SemanticRole::ValueProducer,
            camel::source::kInvalidOriginId,
            -1,
            "join")},
        {});

    Type *joinType = nullptr;
    // The arm being added is the one an `if` without `else` has in its place. With arms the
    // caller built, the caller says whether the branch is such an `if` (`valueless`): the
    // join then takes nothing from any of them.
    bool absentElse = valueless;
    bool ifArmSeen  = false;
    // Whether the branch is an `if` without `else`, known before its arms are added: its arms
    // give values nothing takes (rejectDiscardedValue in addArm).
    bool dropsArmValues = valueless;
    if (arms == nullptr && gct->size() >= 3) {
        const auto &first = gct->at(1);
        const auto &last  = gct->at(gct->size() - 1);
        dropsArmValues    = first->caseType() == GCT::CaseType::True &&
                            last->caseType() == GCT::CaseType::Else && last->size() == 1 &&
                            last->at(0)->size() == 0;
    }
    // A position that takes no value joins nothing: an `if` without `else` is one (`valueless`,
    // `dropsArmValues`), and so is a branch at a `void` position or written as a statement whose
    // value the block drops. One rule (design principles 3.7):
    // the arms' effects happen, no value is joined,
    // and what the arms give is dropped. It is known before the arms are added, and an `if` that
    // does write an `else` does not undo it.
    const bool joinsNoValue = dropsArmValues || branchTakesNoValue(gct);

    linkNodes(LinkType::Norm, condNode, brchNode);
    std::vector<arm_ptr_t> armList;

    // Makes `arm` the next arm of the branch.
    const auto addArm = [&](const arm_ptr_t &arm) {
        const BodyKey key{true, arm->bodyId};
        if (dropsArmValues) {
            // The arm of an `if` without `else` gives a value nothing takes.
            rejectDiscardedValue(key);
        }
        bodyValueStatement_.erase(key);
        armList.push_back(arm);
        if (!joinsNoValue && !absentElse) {
            // A position that takes a value reads a cell out before the arms are joined: an arm
            // of `var T` joins as its `T` (design principles 3.8).
            // Nothing is read where the join takes no value.
            readArmCellValue(arm);
        }
        Type *exitType = arm->exitType();

        if (absentElse || joinsNoValue) {
            // Design principles 3.7: an `if` without `else` has no value, and neither has a
            // branch at a position that takes no value. Its arm may be of any type and what the
            // arm gives is dropped: the join takes nothing. The arm written is evaluated as any
            // arm is; the one not written is an empty arm.
            joinType = Type::Void();
            setNodeType(joinNode, joinType);
        } else if (joinType == nullptr) {
            joinType = exitType;
            setNodeType(joinNode, joinType);
        } else {
            // Arms must agree up to refinement: unify widens (for example two
            // tensors whose shapes differ in one extent) or fails. Failing that, one arm may
            // enter the form of the other (design principles 3.8): `if c then 1 else null`
            // is an `int?`, `if c then v else failed` a `T!`. The arm that is not of the
            // joined type gets the CAST at its exit once the type is known (below).
            Type *unified = joinTypes(joinType, exitType);
            if (unified != nullptr && unified != joinType) {
                joinType = unified;
                setNodeType(joinNode, joinType);
            }
            if (unified == nullptr) {
                // Two arrays whose element types do not unify have no common type either, and the
                // element type of a value is part of its type (design principles 5.1): the join
                // names the element type each arm gives, with the conversion that would make the
                // two one, rather than only reporting that the arms disagree.
                if (joinType->code() == TypeCode::Array && exitType->code() == TypeCode::Array) {
                    diags_->of(SemanticDiag::BranchElementTypeMismatch)
                        .atOrigin(gct->origin())
                        .commit(
                            tt::as_ptr<ArrayType>(joinType)->elemType()->toString(),
                            tt::as_ptr<ArrayType>(exitType)->elemType()->toString());
                    throw BuildAbortException();
                }
                diags_->of(SemanticDiag::BranchReturnTypeMismatch)
                    .atOrigin(gct->origin())
                    .commit(
                        currGraph_->name() + ": " + currGraph_->funcType()->toString(),
                        joinType->toString(),
                        exitType->toString());
                throw BuildAbortException();
            }
        }
    };
    const size_t armEnd = arms != nullptr ? arms->size() + 1 : gct->size();
    // The value a name had before this branch, as this branch found it. A branch built *inside* an
    // arm registers its own join as the name's version while that arm is being built, and that join
    // is not the value the name had before this branch: the arm that hands the branch nothing would
    // then join the nested join, which is only defined inside the other arm (a `var` written inside
    // a nested `if` came back as 0, and the C++ writer left the branch's temporary unassigned).
    const std::unordered_map<node_handle_t, node_handle_t> carriedVersionsBefore = carriedVersions_;
    for (size_t i = 1; i < armEnd; i++) {
        arm_ptr_t subGraph;
        if (arms != nullptr) {
            // Arms the caller built (the tagged forms): a boolean condition and two arms.
            subGraph = (*arms)[i - 1];
        } else {
            const auto &caseNode         = gct->at(i);
            GCT::node_ptr_t caseExecNode = nullptr;

            switch (caseNode->caseType()) {
            case GCT::CaseType::True: {
                GUARD(caseNode->size() == 1, "True case should have only one child.");
                // An `if`: the condition is a bool (language reference 6.8.1: no truth-value
                // conversion). Anything else was compared bit for bit with `true`.
                Type *condType = valueTypeOf(nodeTypeOf(condNode));
                if (condType->code() != TypeCode::Bool) {
                    diags_->of(SemanticDiag::ConditionNotBool)
                        .atOrigin(gct->at(0)->origin())
                        .commit(condType->toString());
                    throw BuildAbortException();
                }
                caseExecNode = caseNode->at(0);
                ifArmSeen    = true;
                break;
            }
            case GCT::CaseType::Else:
                GUARD(i == gct->size() - 1, "Else case should be the last case.");
                GUARD(caseNode->size() == 1, "Else case should have only one child.");
                caseExecNode = caseNode->at(0);
                absentElse   = ifArmSeen && caseExecNode->size() == 0;
                break;
            case GCT::CaseType::Value: {
                GUARD(caseNode->size() == 2, "Value case should have two children.");
                node_handle_t valueNode = valueNodeOf(visit(caseNode->at(0)));
                // A case is compared with the value matched, by the comparison of that type:
                // a case of another type was compared bit for bit (`case 1` on a string read
                // the integer as a string, and crashed).
                Type *subjectType = valueTypeOf(nodeTypeOf(condNode));
                // A pattern literal takes the type of the value it is matched against (design
                // principles 5.1): `match x { case 3 => ... }` with `x: f32` compares the f32
                // with 3.0, not with a pattern of another numeric type.
                if (const std::optional<literal::Value> pattern =
                        literalValueOfExpr(caseNode->at(0));
                    pattern.has_value() && subjectType != nullptr && subjectType->isPrimitive() &&
                    !subjectType->assignableFrom(valueTypeOf(nodeTypeOf(valueNode))) &&
                    literal::kindEnters(*pattern, subjectType)) {
                    valueNode = literalInType(*pattern, subjectType, caseNode->at(0), true);
                }
                Type *caseType = valueTypeOf(nodeTypeOf(valueNode));
                if (!subjectType->assignableFrom(caseType)) {
                    diags_->of(SemanticDiag::MatchCaseTypeMismatch)
                        .atOrigin(caseNode->at(0)->origin())
                        .commit(subjectType->toString(), caseType->toString());
                    throw BuildAbortException();
                }
                linkNodes(LinkType::With, valueNode, brchNode);
                caseExecNode = caseNode->at(1);
                break;
            }
            default:
                throw std::runtime_error("Unknown case type in BRCH node.");
            }

            subGraph = buildArm(caseExecNode);
        }
        addArm(subGraph);
    }
    // A node belongs to the arm whose region it was built in, and runs only while that arm is
    // taken; an arm that reads it reads a value the other arm built, so the node would run only
    // when the other arm is taken while this one reads it whenever it runs. That graph breaks the
    // branch-arm invariant (branch_arms.cpp), and the shape is one a program can write: both arms
    // write one `var`, and the second writes back the value it read, which is the node the first
    // arm left. The refusal names the shape here, at the branch's own place, before the graph is
    // written.
    if (lowering_ == LoweringMode::Ssa && armList.size() > 1) {
        auto &draft                = currGraph_->transaction().edit();
        const draft_node_ref_t end = static_cast<draft_node_ref_t>(draft.nodeSlotCount());
        for (const arm_ptr_t &arm : armList) {
            for (draft_node_ref_t id = arm->firstNode; id < end; ++id) {
                if (!draft.alive(id) || draft.nodeRegion(id) != arm->region) {
                    continue;
                }
                for (auto inputs :
                     {draft.normInputsOf(id), draft.withInputsOf(id), draft.ctrlInputsOf(id)}) {
                    for (draft_node_ref_t input : inputs) {
                        if (!draft.alive(input)) {
                            continue;
                        }
                        const uint32_t region  = draft.nodeRegion(input);
                        const arm_ptr_t *owner = nullptr;
                        for (const arm_ptr_t &other : armList) {
                            if (draft.regionWithin(region, other->region)) {
                                owner = &other;
                                break;
                            }
                        }
                        if (owner == nullptr || *owner == arm) {
                            continue;
                        }
                        diags_->of(SemanticDiag::LoweringNotImplemented)
                            .atOrigin(gct->origin())
                            .commit(
                                loweringClassName(LoweringClass::ArmCrossingValue),
                                "the `if` written here");
                        throw BuildAbortException();
                    }
                }
            }
        }
    }
    // A `var` an arm writes as a value is carried by the branch's JOIN. The join carries one value
    // slot: what the branch brings out is one thing -- its own value when one is used, followed by
    // every declaration its arms wrote, in declaration order (the design page's rule 1) -- several
    // things are a tuple of them, the way a loop with several states hands its round on. An arm
    // that writes nothing hands out the value the declaration had before the branch, which is why
    // the pre-branch value is taken while the arms are built (SsaEnv::rebind). What the arms wrote
    // is theirs; the question the join asks of it is the environment's.
    std::vector<std::string> ssaCarried;
    std::vector<Type *> ssaCarriedTypes;
    bool ssaBranchValue = false;
    Type *ssaBranchType = nullptr;
    {
        std::vector<const SsaEnv::ArmWrites *> writes;
        writes.reserve(armList.size());
        for (const arm_ptr_t &arm : armList) {
            writes.push_back(&arm->writes);
        }
        const auto typeOf = [this](node_handle_t value) {
            return value != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
        };
        const auto carry = ssa_.branchCarry(writes, nodeScope_, typeOf);
        if (carry.has_value() && !carry->complete) {
            // The arms wrote a `var` the join has no one slot type for. Dropping the write would
            // leave a read after the branch on the value the name entered with, so the shape is
            // refused by name.
            diags_->of(SemanticDiag::LoweringNotImplemented)
                .atOrigin(gct->origin())
                .commit(loweringClassName(LoweringClass::ArmValueType), "the `if` written here");
            throw BuildAbortException();
        }
        if (carry.has_value()) {
            // The branch's value is the tuple's first member when the branch has one: the arms of a
            // branch whose value is used carry under the same rule as a statement branch's, and the
            // value they produce travels with the names instead of taking the join's slot for
            // itself.
            const std::vector<Type *> &carried = carry->types;
            const bool branchValue = joinType != nullptr && !absentElse && !joinsNoValue;
            std::vector<Type *> members;
            members.reserve(carried.size() + (branchValue ? 1 : 0));
            if (branchValue) {
                members.push_back(joinType);
            }
            members.insert(members.end(), carried.begin(), carried.end());
            Type *carriedType = members.size() == 1
                                    ? members.front()
                                    : static_cast<Type *>(TupleType::create(members));
            ssaBranchValue    = branchValue;
            ssaBranchType     = branchValue ? joinType : nullptr;
            auto &carryDraft  = currGraph_->transaction().edit();
            for (size_t a = 0; a < armList.size(); ++a) {
                // Every arm hands the join the same shape (rule 2): what it produced, then one
                // value per carried declaration -- the one it wrote, or the one the name entered
                // with.
                std::vector<node_handle_t> components;
                if (branchValue) {
                    // The branch's own value enters the type the join states (`int` into `int?`)
                    // before it is a member of the tuple the arm hands on.
                    Type *exitType = armList[a]->exitType();
                    if (exitType != nullptr && !joinType->assignableFrom(exitType) &&
                        entersImplicitly(joinType, exitType)) {
                        coerceArmExit(armList[a], joinType, gct);
                    }
                    components.push_back(armList[a]->output);
                }
                components.insert(
                    components.end(),
                    carry->values[a].begin(),
                    carry->values[a].end());
                node_handle_t result = components.front();
                if (members.size() > 1) {
                    result = branchArmTuple(armList[a], carriedType, components, gct);
                }
                // What the arm hands the join is the carried value, whatever its own last
                // statement was worth.
                armList[a]->output = result;
                armList[a]->value  = result;
                armList[a]->type   = carriedType;
                carryDraft.setRegionResult(armList[a]->region, nodeIdOf(result));
            }
            joinType        = carriedType;
            ssaCarried      = carry->names;
            ssaCarriedTypes = carried;
        }
    }
    if (joinType != nullptr && !absentElse && !joinsNoValue) {
        for (const arm_ptr_t &arm : armList) {
            Type *exitType = arm->exitType();
            if (exitType != nullptr && !joinType->assignableFrom(exitType) &&
                entersImplicitly(joinType, exitType)) {
                coerceArmExit(arm, joinType, gct);
            }
        }
    }
    // The SSA lowering hands each arm's value to the JOIN's single slot, and the graph it builds
    // carries the type the slot declares: an arm whose value does not fit that type builds a graph
    // that breaks its own edge invariants, which is a defect of the compiler and not a report a
    // reader can act on. The shape is a program a reader can write -- the default lowering builds
    // it -- so it is refused by name before the graph is written, at the branch's own place.
    // The JOIN's type is settled from the arms, and every arm's value has to fit it: an arm that
    // hands the slot a value of another type builds a graph that breaks its own edge invariants,
    // which is a defect of the compiler and not a report a reader can act on. The shape is one a
    // program can write -- a statement-position `if` whose arms hand the JOIN values of different
    // types, where the slot is declared from the arm that writes a `var` and the other arm hands
    // it a value of another type -- so it is refused by name before the graph is written.
    if (lowering_ == LoweringMode::Ssa && joinType != nullptr && !absentElse &&
        joinType->code() != TypeCode::Void) {
        for (const arm_ptr_t &arm : armList) {
            Type *exitType = arm->exitType();
            if (exitType == nullptr || exitType->code() == TypeCode::Void ||
                joinType->assignableFrom(exitType)) {
                continue;
            }
            diags_->of(SemanticDiag::LoweringNotImplemented)
                .atOrigin(gct->origin())
                .commit(loweringClassName(LoweringClass::ArmValueType), "the `if` written here");
            throw BuildAbortException();
        }
    }
    // The JOIN takes what each arm gives; each arm is the region it was built in, which the
    // BRCH owns now that it is there.
    auto &draft = currGraph_->transaction().edit();
    for (size_t i = 0; i < armList.size(); ++i) {
        linkNodes(LinkType::With, armList[i]->output, joinNode);
        draft.setRegionOwner(armList[i]->region, nodeIdOf(brchNode), static_cast<uint32_t>(i));
        draft.setRegionResult(armList[i]->region, nodeIdOf(armList[i]->output));
    }
    const size_t armCount = armList.size();
    runtime::DraftBrchPayload payload{
        .join     = nodeIdOf(joinNode),
        .armCount = static_cast<runtime::gc_cnt_t>(armCount)};
    std::vector<std::byte> brchBytes(sizeof(runtime::DraftBrchPayload));
    std::memcpy(brchBytes.data(), &payload, sizeof(payload));
    std::vector<draft_node_ref_t> brchNormInputs(
        normInputsOf(brchNode).begin(),
        normInputsOf(brchNode).end());
    std::vector<draft_node_ref_t> brchWithInputs(
        withInputsOf(brchNode).begin(),
        withInputsOf(brchNode).end());
    std::vector<draft_node_ref_t> brchCtrlInputs(
        ctrlInputsOf(brchNode).begin(),
        ctrlInputsOf(brchNode).end());
    const auto *brchHeader   = nodeHeaderOf(brchNode);
    const auto brchDataIndex = brchHeader->dataIndex != 0
                                   ? brchHeader->dataIndex
                                   : currGraph_->addRuntimeSlot(Type::Int64());
    currGraph_->edit().rewriteNode(
        nodeIdOf(brchNode),
        runtime::DraftNodeInit{
            .dataIndex    = brchDataIndex,
            .dataType     = Type::Int64(),
            .runtimeFlags = brchHeader->runtimeFlags,
            .kind         = runtime::GCNodeKind::Brch,
            .payload      = std::span<const std::byte>(brchBytes.data(), brchBytes.size()),
            .normInputs   = brchNormInputs,
            .withInputs   = brchWithInputs,
            .ctrlInputs   = brchCtrlInputs});
    runtime::GCJoinBody joinBody{
        .brch     = nodeIdOf(brchNode),
        .armCount = static_cast<runtime::gc_cnt_t>(armCount)};
    std::vector<draft_node_ref_t> joinNormInputs(
        normInputsOf(joinNode).begin(),
        normInputsOf(joinNode).end());
    std::vector<draft_node_ref_t> joinWithInputs(
        withInputsOf(joinNode).begin(),
        withInputsOf(joinNode).end());
    // A `var` is a name for values, so a write inside a branch is the branch's result. A statement
    // branch joins no value, but the arms' writes are still that branch's value: each arm gives
    // what it wrote, which already stands in the join's WITH slot, and an arm that did not write
    // (`if c then { x = 1 }`) gives the value the `var` had before the branch. That is the shape
    // the rule names: `if c then { x = 1 }` is `x = if c then 1 else x`, and
    // `if c then { x = 1 } else { x = 2 }` is `x = if c then 1 else 2` (design principles 3.5,
    //  `var` is lowered to SSA, a branch assignment is a result of the
    // branch).
    //
    // The carry is one variable per branch, because the WITH slots are one per arm and not one per
    // variable: a branch whose arms write two or more `var`s has no slot to merge them in and keeps
    // its cells. A `var` that escapes through a closure or a `var` argument keeps its cell too, and
    // so does a `var` parameter. A write inside a loop is carried state, the third of the places
    // the rule names: this path sees a JOIN, never a LOOP.
    node_handle_t mergeVariable{};
    if (joinsNoValue && joinWithInputs.size() == armList.size() && !armList.empty()) {
        // For each distinct `var` the arms wrote: one entry per arm, holding the value that arm's
        // last write stored. The arm's own block value is not it -- `sync { x = 5; println(..) }`
        // writes `5` and gives the print's value -- and what the branch carries is the write.
        struct CarriedArm {
            bool wrote = false;
            std::optional<draft_node_ref_t> value;
        };
        std::vector<node_handle_t> written;
        std::unordered_map<node_handle_t, std::vector<CarriedArm>> perArm;
        for (size_t a = 0; a < armList.size(); ++a) {
            std::unordered_set<node_handle_t> here;
            for (node_handle_t variable : armList[a]->touchedOrder) {
                const auto &touched = armList[a]->touched.at(variable);
                if (!touched.writerAfter.has_value() || !here.insert(variable).second) {
                    continue;
                }
                if (!perArm.contains(variable)) {
                    written.push_back(variable);
                    perArm[variable].assign(armList.size(), CarriedArm{});
                }
                CarriedArm &arm = perArm[variable][a];
                // The last write of the arm, and the value it stored. A write written here stores
                // its value in the operator's second operand; a JOIN stores nothing and hands out
                // its arms' value, so the JOIN is the value itself. A branch built inside the arm
                // is that second shape -- its JOIN has the BRCH as its only norm input -- and
                // reading the stored value as `operands[1]` found nothing, so the arm was taken for
                // one that wrote nothing: the branch handed out the value the name had before it
                // and the inner JOIN's value reached no reader (an arm written inside an arm
                // answered `0 -1 -1` where the program says `0 1 2`; design principles 3.5, a write
                // inside a branch is the branch's result).
                //
                // A LOOP is not one of these, even though a loop's body writing an outer `var` does
                // reach this point: the loop's value is the state its head carries -- every state
                // of it, the head's own included -- and not the value the body wrote. Handing the
                // LOOP in for the write gave `3` where the program says `2` on the shape that has a
                // branch inside the loop's body, an answer the SSA lowering gives too and which the
                // program's own text refuses; the loop's carried value is a defect of its own, and
                // until it is recorded where this scan can read it, this arm stays one that wrote
                // nothing.
                const node_handle_t writer            = *touched.writerAfter;
                const camel::runtime::GCNodeKind kind = nodeKindOf(writer);
                // A version whose type is the `var`'s value type carries the value itself and not a
                // cell of it -- a loop's carried state is handed out that way -- so it stands for
                // the value the arm wrote, as the JOIN does.
                Type *writerType = nodeTypeOf(writer);
                const bool writerIsTheValue =
                    kind == camel::runtime::GCNodeKind::Join ||
                    (kind != camel::runtime::GCNodeKind::Loop && writerType != nullptr &&
                     valueTypeOf(writerType) == writerType);
                if (writerIsTheValue) {
                    arm.wrote = true;
                    arm.value = nodeIdOf(writer);
                } else {
                    std::vector<draft_node_ref_t> operands(
                        normInputsOf(writer).begin(),
                        normInputsOf(writer).end());
                    if (operands.size() >= 2) {
                        arm.wrote = true;
                        arm.value = operands[1];
                    }
                }
            }
        }
        if (written.size() == 1 && !escapingVariables_.contains(written.front()) &&
            nodeKindOf(written.front()) != camel::runtime::GCNodeKind::Port) {
            const node_handle_t variable  = written.front();
            Type *valueType               = valueTypeOf(nodeTypeOf(variable));
            std::vector<CarriedArm> &arms = perArm[variable];
            size_t wroteArms              = 0;
            for (const CarriedArm &arm : arms) {
                if (arm.wrote) {
                    ++wroteArms;
                }
            }
            // The value the `var` has before the branch: the one its last write wrote, or the one
            // the cell was made with when nothing had written it yet. Only an arm that did not
            // write needs it.
            std::optional<draft_node_ref_t> beforeValue;
            if (wroteArms != armList.size()) {
                node_handle_t version = nullptr;
                {
                    // The versions the names had before this branch, not the ones a branch built
                    // inside an arm registered while that arm was being built.
                    auto live        = std::move(carriedVersions_);
                    carriedVersions_ = carriedVersionsBefore;
                    version          = valueVersionOf(variable);
                    carriedVersions_ = std::move(live);
                }
                if (version != nullptr) {
                    // A version that carries the value itself -- a write, or a branch that carried
                    // an earlier write -- is the value from before this branch; one that carries
                    // the cell is a write, and what a read wants is the value it stored.
                    Type *versionType = nodeTypeOf(version);
                    if (versionType != nullptr && valueTypeOf(versionType) == versionType) {
                        beforeValue = nodeIdOf(version);
                    } else {
                        std::vector<draft_node_ref_t> operands(
                            normInputsOf(version).begin(),
                            normInputsOf(version).end());
                        if (operands.size() >= 2) {
                            beforeValue = operands[1];
                        }
                    }
                } else {
                    std::vector<draft_node_ref_t> made(
                        normInputsOf(variable).begin(),
                        normInputsOf(variable).end());
                    if (!made.empty()) {
                        beforeValue = made[0];
                    }
                }
            }
            // Each slot of the join takes the value that arm wrote, or -- for an arm that did not
            // write (an `if` without `else`) -- the value the `var` had before the branch. Every
            // one of them must be of the variable's value type, or the join would carry two types:
            // such a shape keeps its cell.
            bool carried = valueType != nullptr;
            for (const CarriedArm &arm : arms) {
                const std::optional<draft_node_ref_t> &value = arm.wrote ? arm.value : beforeValue;
                if (!value.has_value() ||
                    nodeTypeOf(nodeDraftOf(variable)->ref(*value)) != valueType) {
                    carried = false;
                    break;
                }
            }
            if (carried) {
                auto &mergeDraft = currGraph_->transaction().edit();
                for (size_t a = 0; a < arms.size(); ++a) {
                    joinWithInputs[a] = arms[a].wrote ? *arms[a].value : *beforeValue;
                    // The arm's result is the value it wrote: an arm that hands the branch no value
                    // of its own (`sync { x = 1 }`, a statement branch, whose result is the GATE
                    // handing out the statement's value) now hands out that value, and an arm with
                    // no result takes one. An arm that already has a value of its own -- a
                    // `return`, a block whose value is the branch's value -- keeps it.
                    const node_handle_t value     = nodeDraftOf(variable)->ref(joinWithInputs[a]);
                    const draft_node_ref_t result = mergeDraft.region(armList[a]->region).result;
                    const bool holdsOnlyTheWrite  = result != 0 && arms[a].wrote && [&] {
                        // What the arm hands out, with the GATEs it hands it out through taken
                        // away: a GATE computes nothing and passes its value on, so when the
                        // arm's value unwraps to the value the write wrote, that value is the
                        // arm's result and the GATEs that only carried it are left with no
                        // reader. A branch value of the arm's own (`if c then a else b` in the
                        // arm) does not unwrap to it, and the arm keeps what it had.
                        camel::runtime::gc_node_ref_t node = result;
                        for (int steps = 0; steps < 64; ++steps) {
                            const camel::runtime::DraftNodeHeader *header = mergeDraft.header(node);
                            if (header == nullptr ||
                                header->kind != camel::runtime::GCNodeKind::Gate) {
                                break;
                            }
                            const auto inputs = mergeDraft.normInputsOf(node);
                            if (inputs.empty()) {
                                break;
                            }
                            node = inputs[0];
                        }
                        return node == nodeIdOf(nodeDraftOf(variable)->ref(*arms[a].value));
                    }();
                    if (result == 0 || holdsOnlyTheWrite) {
                        mergeDraft.setRegionResult(armList[a]->region, nodeIdOf(value));
                    }
                }
                joinType      = valueType;
                mergeVariable = variable;
                // The branch is this variable's write from here on: a read written after it takes
                // the join, so no `sync` block is needed to order such a read.
                carriedVersions_[variable] = joinNode;
            }
        }
    }
    std::vector<draft_node_ref_t> joinCtrlInputs(
        ctrlInputsOf(joinNode).begin(),
        ctrlInputsOf(joinNode).end());
    const auto *joinHeader = nodeHeaderOf(joinNode);
    const auto joinDataIndex =
        joinHeader->dataIndex != 0 ? joinHeader->dataIndex : currGraph_->addRuntimeSlot(joinType);
    currGraph_->edit().rewriteNode(
        nodeIdOf(joinNode),
        runtime::DraftNodeInit{
            .dataIndex    = joinDataIndex,
            .dataType     = joinType,
            .runtimeFlags = joinHeader->runtimeFlags,
            .kind         = runtime::GCNodeKind::Join,
            .payload      = std::as_bytes(std::span{&joinBody, 1}),
            .normInputs   = joinNormInputs,
            .withInputs   = joinWithInputs,
            .ctrlInputs   = joinCtrlInputs});

    linkNodes(LinkType::Norm, brchNode, joinNode);
    if (!ssaCarried.empty()) {
        // The join is what the branch brings out from here on: an arm that wrote a name hands that
        // value out, and the arm that wrote nothing hands out the value the name had before the
        // branch. A loop head around this branch carries the name as a value too, and the value it
        // carries is the join -- not the value of the arm that happened to be built last.
        //
        // One thing is the join itself, or the member it was placed in when the branch also brings
        // out its own value. Several arrive as a tuple in the join's one slot, so each name reads
        // its own member of it; the member reads stand where the join's readers do and are the
        // value the name is bound to from here on -- an access, which is a node like any other, so
        // the rules that fold `(a, b).0` to `a` fold these too.
        const size_t first = ssaBranchValue ? 1 : 0;
        for (size_t i = 0; i < ssaCarried.size(); ++i) {
            node_handle_t value = joinNode;
            if (first + ssaCarried.size() > 1) {
                value = memberReadNodeOf(
                    joinNode,
                    ssaCarriedTypes[i],
                    static_cast<uint32_t>(first + i),
                    gct);
                registerNodeOrigin(context_, value, gct, "gir.brch.join");
            }
            ssa_.rebind(nodeScope_, ssaCarried[i], value);
            noteLoopStateWrite(ssaCarried[i], value);
        }
    }
    linkArmEntries(armList, brchNode);
    // The arms of this branch exclude each other (design principles 5.4): the check on the built
    // graph reads which arm a read stands in from the region of the BRCH node, so nothing is
    // recorded here.

    // The branch is the user of the variables its arms used, and the writer of those they wrote;
    // it begins at BRCH and is complete at JOIN, and the JOIN is the version of the variable an
    // arm wrote through its own value.
    attachRegionStatement(
        joinNode,
        armList,
        gct,
        brchNode,
        joinNode,
        mergeVariable);

    if (ssaBranchValue) {
        // The branch's own value travelled as the tuple's first member: what the branch is worth to
        // whoever asked for it is that member, read through the ordinary access node -- so a branch
        // and a loop bring several values out the same way.
        node_handle_t branchValue = memberReadNodeOf(joinNode, ssaBranchType, 0, gct);
        registerNodeOrigin(context_, branchValue, gct, "gir.brch.join");
        return branchValue;
    }
    return joinNode;
}

void Builder::linkArmEntries(const std::vector<arm_ptr_t> &arms, node_handle_t brchNode) {
    // Arm entry is conditional control, not a sync edge of the enclosing block: an outer sync block
    // does not turn the arm into a sync block.
    auto &draft                = currGraph_->transaction().edit();
    const draft_node_ref_t end = static_cast<draft_node_ref_t>(draft.nodeSlotCount());
    for (const arm_ptr_t &arm : arms) {
        const auto inArm = [&](draft_node_ref_t id) {
            return draft.alive(id) && draft.regionWithin(draft.nodeRegion(id), arm->region);
        };
        for (draft_node_ref_t id = arm->firstNode; id < end; ++id) {
            if (!draft.alive(id) || draft.nodeRegion(id) != arm->region) {
                continue;
            }
            switch (draft.header(id)->kind) {
            case runtime::GCNodeKind::Data:
            case runtime::GCNodeKind::Port:
                continue;
            default:
                break;
            }
            bool computed = false;
            for (auto inputs :
                 {draft.normInputsOf(id), draft.withInputsOf(id), draft.ctrlInputsOf(id)}) {
                for (draft_node_ref_t input : inputs) {
                    computed = computed || inArm(input);
                }
            }
            node_handle_t node = draft.ref(id);
            if (!computed && linkCheek(brchNode, node)) {
                writeControlLink(brchNode, node);
            }
        }
    }
}

void Builder::mergeArmVariables(
    const std::vector<arm_ptr_t> &arms, node_handle_t joinNode,
    std::vector<node_handle_t> &written) {
    std::vector<node_handle_t> order;
    std::unordered_map<node_handle_t, bool> wrote;
    for (const arm_ptr_t &arm : arms) {
        for (node_handle_t variable : arm->touchedOrder) {
            const ArmBuild::Touched &touched = arm->touched.at(variable);
            auto known                       = wrote.find(variable);
            if (known == wrote.end()) {
                known = wrote.emplace(variable, false).first;
                order.push_back(variable);
            }
            if (touched.writerAfter.has_value()) {
                known->second = true;
                if (linkCheek(*touched.writerAfter, joinNode)) {
                    writeControlLink(*touched.writerAfter, joinNode);
                }
            }
        }
    }
    for (node_handle_t variable : order) {
        if (wrote[variable]) {
            written.push_back(variable);
            recordWrite(variable, joinNode, true);
        } else {
            pendingUsesOf(variable).push_back({joinNode, false});
        }
    }
}

void Builder::attachRegionStatement(
    node_handle_t node, const std::vector<arm_ptr_t> &parts, const GCT::node_ptr_t &gct,
    node_handle_t chainEntry, node_handle_t chainExit, node_handle_t versionOf) {
    std::vector<node_handle_t> capturedWrites;
    mergeArmVariables(parts, node, capturedWrites);
    if (versionOf != nullptr) {
        // The JOIN is this variable's version, not only the node its write was recorded through.
        // mergeArmVariables records the write through the callee path, which leaves the variable's
        // modifier alone, so a read written after the branch would still ask for the cell and take
        // the value the cell was made with (`[DBG-I] var=3 read=13 at-read-time=3` while
        // `[DBG-H] var=3 recorded=4` says the JOIN was recorded). The JOIN carries the value now,
        // so it is the version, and what the read takes is what the branch gives.
        setModifier(versionOf, node);
        // The write is what marked this variable as escaping (requireMutableArgument: the first
        // parameter of `__assn__` is a `var` parameter). Here the write is the branch's own value
        // and the cell never leaves the graph, so the mark is taken back for this one variable --
        // not for assignments in general, which is what broke a write inside a loop (carried state,
        // design principles 3.5: a write to an outer `var` in a loop body becomes the loop's
        // carried state).
        escapingVariables_.erase(versionOf);
    }
    // The name the program wrote, for a variable a closure captured: the port stands for the
    // value the name had where the closure was made, and what the report names is the variable.
    std::vector<DraftGraphBuilder *> callees;
    for (const arm_ptr_t &part : parts) {
        callees.insert(callees.end(), part->callees.begin(), part->callees.end());
    }
    if (ArmBuild *outer = activeArm()) {
        // The parts of this statement are part of the arm it is in.
        outer->callees.insert(outer->callees.end(), callees.begin(), callees.end());
    }
    if (synced_) {
        // The statement is one statement of the block: the chain enters it and continues from the
        // node it is complete at, and the control edge the kind names the same pair with goes
        // beside the sync edge (linkSyncStatement writes them as one pair).
        linkSyncStatement(lastSyncedNode_, chainEntry);
        lastSyncedNode_ = chainExit;
        chainedNodes_.insert(chainEntry);
        chainedNodes_.insert(chainExit);
    }
}

void Builder::attachLoopParts(
    node_handle_t loopNode, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
    const GCT::node_ptr_t &gct) {
    // The With inputs of the node are the results of its parts (the body's, then the
    // condition's) and the slot the rounds are counted in; the parts are its regions.
    std::vector<arm_ptr_t> parts{bodyPart};
    linkNodes(LinkType::With, bodyPart->output, loopNode);
    if (condPart) {
        parts.push_back(condPart);
        linkNodes(LinkType::With, condPart->output, loopNode);
    }
    linkNodes(LinkType::With, currGraph_->addRegionPortNode(Type::Int64(), ""), loopNode);
    auto &draft = currGraph_->transaction().edit();
    draft.setRegionOwner(bodyPart->region, nodeIdOf(loopNode), 1);
    draft.setRegionResult(bodyPart->region, nodeIdOf(bodyPart->output));
    if (condPart) {
        draft.setRegionOwner(condPart->region, nodeIdOf(loopNode), 0);
        draft.setRegionResult(condPart->region, nodeIdOf(condPart->output));
    }

    // Running the loop is like entering an arm, and the LOOP is one statement of the block.
    attachRegionStatement(loopNode, parts, gct, loopNode, loopNode);
}

node_handle_t Builder::attachVisibleLoopState(
    node_handle_t loopNode, const std::vector<Type *> &states, uint32_t firstState,
    const GCT::node_ptr_t &gct) {
    // One state is its own value; several are a tuple, and the FILL reads the components the
    // program's states are.
    const size_t count  = states.size();
    node_handle_t value = nullptr;
    if (count == 1) {
        value = memberReadNodeOf(loopNode, states.front(), firstState);
    } else {
        Type *valueType = static_cast<Type *>(TupleType::create(states));
        const slot_t empty =
            camel::core::rtdata::toSlot(::Tuple::create(count, camel::core::mm::autoSpace()));
        // Two steps, because the two halves are not the same side: writing the static value is an
        // edit, and reading the node it produced is a view.
        const auto emptyNode = currGraph_->edit().materializeStaticValue(empty, valueType);
        node_handle_t source = currGraph_->view().ref(emptyNode);
        std::vector<node_handle_t> parts;
        parts.reserve(count);
        for (size_t j = 0; j < count; ++j) {
            parts.push_back(
                memberReadNodeOf(loopNode, states[j], static_cast<uint32_t>(firstState + j)));
        }
        value = fillNodeOf(source, valueType, parts);
    }
    registerNodeOrigin(context_, value, gct, "gir.loop.value");
    return value;
}

void Builder::handCarriedStatesOut(
    node_handle_t loopNode, const std::vector<LoopCarriedState> &carried,
    const std::vector<Type *> &states, size_t firstState, uint32_t firstMember,
    const GCT::node_ptr_t &gct) {
    // A `var` the body wrote is a state of the loop, so a read written after the loop reads the
    // state the loop hands out: the component of the loop's value at the position the state has
    // among the loop's states. The value is a tuple whenever the loop has several states, so the
    // component is read out of it; the read stands in the region the loop is written in, which is
    // where a read after the loop looks for it.
    const bool tupleValue = states.size() > 1;
    for (size_t j = 0; j < carried.size(); ++j) {
        const size_t index  = firstState + j;
        node_handle_t value = loopNode;
        if (tupleValue) {
            value = memberReadNodeOf(
                loopNode,
                states[index],
                firstMember + static_cast<uint32_t>(index),
                gct);
            registerNodeOrigin(context_, value, gct, "gir.loop.value");
        }
        if (carried[j].asValue) {
            // The write the head hands out is recorded where the loop is written: on the head of a
            // loop around this one, if there is one, so this loop's write is that loop's next state
            // too. This loop's own port went back with the body it was declared in, so the name
            // here is the enclosing declaration's again -- the one whose port, if any, takes this
            // record.
            noteLoopStateWrite(carried[j].name, value);
            ssa_.rebind(nodeScope_, carried[j].name, value);
        } else {
            // The loop is the cell's version, the way a branch's JOIN is the version of what its
            // arms wrote: what a read after the loop reads is the state the head hands out, and the
            // arm the loop is written in has to record the write as that arm's. Without the record
            // the arm's gather found no write of the cell at all -- the body's write is the loop's
            // own state and was recorded against the body's port -- so the arm handed out the value
            // the cell had before it; the loop's carried value reached no reader, and a loop read
            // by nobody does not stay in the graph, so the arm held nothing where the program's
            // text says it holds the last value the body wrote.
            setModifier(carried[j].cell, value);
            carriedVersions_[carried[j].cell] = value;
        }
    }
}

Builder::EachCombiner Builder::eachJoinOf(const GCT::node_ptr_t &gct) {
    // The rounds are declared unordered by the three words a program writes, and by nothing else:
    // a comprehension is the sugar for `each` without that declaration.
    const camel::core::RepetitionForm form = gct->eachForm();
    const bool written                     = form != camel::core::RepetitionForm::Comprehension;
    EachCombiner combiner{runtime::EachJoin::Collect, written};
    switch (form) {
    case camel::core::RepetitionForm::Each:
    case camel::core::RepetitionForm::Comprehension:
        combiner.join = gct->eachKeeps() ? runtime::EachJoin::Keep : runtime::EachJoin::Collect;
        return combiner;
    case camel::core::RepetitionForm::Find:
        combiner.join = runtime::EachJoin::First;
        break;
    case camel::core::RepetitionForm::Race:
        combiner.join = runtime::EachJoin::Fastest;
        break;
    }
    return combiner;
}

node_handle_t Builder::visitEachNode(const GCT::node_ptr_t &gct) {
    ENTER("EACH");
    const EachCombiner combiner = eachJoinOf(gct);
    // The names the rounds are given. Several of them pair several spaces: the space is the array
    // of their tuples and each name is a field of the round's tuple (the front end wrote the space
    // as `zip`).
    const size_t nameCount = gct->eachNameCount();
    {
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < nameCount; ++i) {
            if (!seen.insert(gct->eachElementName(i)).second) {
                diags_->of(SemanticDiag::LoopNameRepeated)
                    .atOrigin(gct->origin())
                    .commit(gct->eachElementName(i));
                throw BuildAbortException();
            }
        }
    }
    // The port of a round is named for the one name there is; with several the port is the tuple,
    // under a name no program writes.
    const std::string portName = nameCount == 1 ? gct->eachElementName() : std::string("$round");
    std::string shownNames;
    for (size_t i = 0; i < nameCount; ++i) {
        shownNames += (i == 0 ? "" : ", ") + gct->eachElementName(i);
    }
    // The iteration space is an array, and the rounds are its elements. It is not the EACH's value,
    // so the position the EACH stands in does not reach it (design principles 5.1), exactly as for
    // a loop's sequence.
    node_handle_t sequence  = nullptr;
    node_handle_t spaceNode = nullptr;
    {
        ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
        spaceNode = valueNodeOf(visit(gct->eachSpace()));
        sequence  = valueOf(functionValueOf(spaceNode, gct->eachSpace()));
    }
    Type *spaceType = valueTypeOf(nodeTypeOf(sequence));

    // The space is an array, or a range. A range is iterated by index -- the element of a round is
    // the integer its two bounds and the round's number give, and no array of it is ever built
    // (design principles 4.2) -- so it is one form of the same node, not an array made first. The
    // type of a range is the one the prelude's `to_array(r: Range): int[]` names, read there
    // rather than spelled here (builder_literal.cpp, rangeValueType).
    // The lookup this line stands on (`rangeValueType`, builder_literal.cpp) reads a stdlib
    // declaration -- `to_array(r: Range): int[]` -- and answers nothing until that declaration is
    // read. It is retried until a read succeeds (rangeTypesRead_ is set only then), and a function
    // that answers nothing on a miss may not sit on the decision chain as if its answer were a
    // fact: a source that is not an array is refused below by name, never taken as an array. A
    // silent fall back to the array form would run the program and give it the answers of the
    // other lowering, which is the one wrong answer a test cannot see.
    const bool intervalSpace =
        spaceType != nullptr && rangeValueType() != nullptr && spaceType->equals(rangeValueType());
    if (!intervalSpace && (spaceType == nullptr || spaceType->code() != TypeCode::Array)) {
        // A source with no elements to take. A comprehension's source is refused where it is
        // analysed when it is not an array (SemanticDiag::ComprehensionSourceRefused); this is the
        // same answer for the forms that reach here.
        diags_->of(SemanticDiag::ComprehensionSourceRefused)
            .atOrigin(gct->eachSpace()->origin())
            .commit(spaceType != nullptr ? spaceType->toString() : std::string("void"));
        throw BuildAbortException();
    }
    // A round of a range is given the integer the bounds count: the element type of the array the
    // range stands for (the prelude's `to_array` gives `int[]`), so `x` in `[x for x in 0 .. 4]` is
    // an `int`, exactly as it is when the range is turned into an array.
    Type *elementType = intervalSpace
                            ? tt::as_ptr<ArrayType>(rangeArrayType())->firstDimensionElement()
                            : tt::as_ptr<ArrayType>(spaceType)->firstDimensionElement();

    // The body (and, when the rounds are told apart, the condition) is a region of this graph, and
    // the round's element is its port: the name the comprehension binds reads it, and the region
    // declares it so the graph says what the round is given.
    if (nameCount > 1 && (elementType->code() != TypeCode::Tuple ||
                          tt::as_ptr<TupleType>(elementType)->size() != nameCount)) {
        diags_->of(SemanticDiag::TupleUnpackingCountMismatch).atOrigin(gct->origin()).commit();
        throw BuildAbortException();
    }
    const auto declarePorts = [&](ArmBuild &part) {
        node_handle_t port = currGraph_->addRegionPortNode(elementType, portName);
        part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
        insertNode(portName, port);
        part.ports.push_back(port);
        if (nameCount > 1) {
            const auto *tuple = tt::as_ptr<TupleType>(elementType);
            for (size_t i = 0; i < nameCount; ++i) {
                node_handle_t access = memberReadNodeOf(port, tuple->typeAt(i), i, gct);
                registerNodeOrigin(context_, access, gct, "gir.each.element");
                insertNode(gct->eachElementName(i), access);
            }
        }
        FunctionTypeFactory params;
        params.addNormArg(portName, elementType, false);
        params.setExitType(Type::Void());
        const std::vector<runtime::gc_node_ref_t> ids{nodeIdOf(port)};
        part.graph->edit().setRegionPorts(part.region, ids);
        part.graph->edit().setRegionParams(part.region, params.build());
    };
    arm_ptr_t condPart;
    arm_ptr_t bodyPart;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        if (gct->eachCondition() != nullptr) {
            condPart = buildArm(
                gct->eachCondition(),
                {},
                runtime::GCRegionKind::EachCond,
                [&](ArmBuild &part) { declarePorts(part); });
            Type *condType = condPart->exitType();
            if (condType == nullptr || condType->code() != TypeCode::Bool) {
                // The condition is the element function a `filter` is given, whose declared return
                // type is `bool`; this is that report, for the shape a comprehension with an `if`
                // has once it is one EACH. The text and the position are the same as the ones the
                // call lowering gives, and a test plan pins both.
                diags_->of(SemanticDiag::ReturnTypeMismatch)
                    .atOrigin(gct->eachCondition()->origin())
                    .commit(
                        condType != nullptr ? condType->toString() : std::string("void"),
                        std::string("bool"),
                        std::string("filter: (") + shownNames + ": " + elementType->toString() +
                            ") => bool");
                throw BuildAbortException();
            }
        }
        bodyPart =
            buildArm(gct->eachBody(), {}, runtime::GCRegionKind::EachBody, [&](ArmBuild &part) {
                declarePorts(part);
            });
    }
    Type *resultType = bodyPart->exitType();
    if (resultType == nullptr || resultType->code() == TypeCode::Void) {
        // An `each` is a value built from what its rounds give, so a body that gives none has
        // nothing to collect. This was an invariant of the builder (`GUARD`), which stopped the
        // compiler instead of telling the programmer what to write: the report stands where the
        // body is written, and says that a walk for its effect is a `loop for ... do`, which
        // builds no value at all.
        diags_->of(SemanticDiag::EachBodyGivesNoValue).atOrigin(gct->eachBody()->origin()).commit();
        throw BuildAbortException();
    }

    // A round that writes a resource has no order against its other rounds -- the commit refuses
    // one inside an EACH body or condition whatever the repetition declared (`eachBodyWrite`,
    // runtime/resources.cpp) -- so this repetition is a sequence: the EACH draft just built is
    // given up and the rounds are lowered as a LOOP. The condition's accesses are read too -- a
    // condition that writes is as unorderable as a body that does. Nothing is reported for a round
    // that writes: the shape changes, the meaning does not, and the values are the ones the ordered
    // lowering gives, in the rounds' order. The keyword's join goes with the fallback
    // (`eachJoinOf`): a `find` or a `race` still gives one round's result and stops at the round it
    // meets first, which is the value the word names.
    //
    // A footprint that cannot be *named* is a different answer, and it is reported: the round's
    // resources are unknown, so the order the lowering gives is a choice the compiler made rather
    // than a fact about the program, and a `race` that silently became `first` is a promise the
    // reader would not otherwise see broken (EachFallbackToOrderedLoop). What the arm's reach could
    // not name is said in the reason; the shape itself is still the ordered one.
    {
        std::vector<draft_node_ref_t> made;
        const draft_node_ref_t first = condPart != nullptr
                                           ? std::min(bodyPart->firstNode, condPart->firstNode)
                                           : bodyPart->firstNode;
        std::string reason;
        if (eachRoundsConflict(currGraph_.get(), first, made, &reason)) {
            if (reason == "unnamed") {
                const char *word = "each";
                switch (gct->eachForm()) {
                case camel::core::RepetitionForm::Race:
                    word = "race";
                    break;
                case camel::core::RepetitionForm::Find:
                    word = "find";
                    break;
                default:
                    break;
                }
                diags_->of(SemanticDiag::EachFallbackToOrderedLoop)
                    .atOrigin(gct->origin())
                    .commit(std::string(word), reason);
            }
            return buildCollectedLoop(
                gct,
                combiner.join,
                sequence,
                elementType,
                resultType,
                bodyPart,
                condPart,
                made,
                reason);
        }
    }
    // The value is the rounds' results: one per round (by position), or one per round whose
    // condition holds, in the rounds' order (keep). Whether the rounds are declared unordered is
    // eachJoinOf's answer: only the words a program writes declare it, a comprehension does not.
    // The join comes from the combiner, the one place this builder decides it; nothing below names
    // a second source for the same fact.
    const runtime::EachJoin join = combiner.join;
    // A join whose value is one round's result is a `T?`, not an array of them (W8): the value is
    // the null slot when nothing was kept and an ordinary one-slot tuple otherwise
    // (docs/technical/29_nullable_and_fallible_values.md:65-81), and a reader of the graph tells
    // the two shapes apart from the node's type alone. Only `collect` and `keep` reach this builder
    // in this tree -- `find`/`race` need the front end that writes them -- so the branch is the
    // shape the rule asks for, waiting on the join that uses it.
    Type *valueType        = runtime::eachJoinStopsWhenFound(join)
                                 ? static_cast<Type *>(TupleType::nullable(resultType))
                                 : static_cast<Type *>(ArrayType::create(resultType));
    node_handle_t eachNode = currGraph_->addRegionEachNode(
        combiner.join,
        intervalSpace ? 1 : 0,
        combiner.unordered ? 1 : 0,
        valueType);
    registerNodeOrigin(context_, eachNode, gct, "gir.each");
    stampPermissions(eachNode);
    linkNodes(LinkType::Norm, sequence, eachNode);
    // A range's two bounds are the EACH's own normal inputs, after the space: the round's element
    // is computed from them and the round's number, and no array of the range is ever built
    // (design principles 4.2). They are read from the graph -- the normal inputs of the space's
    // `:range/to_range` -- rather than from the shape of the source, so the same fact has one
    // source. The order is fixed: input 0 is the space, 1 the lower bound, 2 the upper bound, and
    // an array space has only input 0 (exec_plan.cpp reads them in that order).
    if (intervalSpace) {
        for (size_t bound = 0; bound < 2; ++bound) {
            if (node_handle_t edge = currGraph_->normInputNodeOf(spaceNode, bound)) {
                linkNodes(LinkType::Norm, edge, eachNode);
            }
        }
    }
    // The With inputs are the results of the regions (the body's, then the condition's) and the
    // slot the rounds are counted in; the regions are the node's own, the condition at index 0 and
    // the body at index 1 (graph_view's regionsOwnedBy reads them in that order).
    std::vector<arm_ptr_t> parts{bodyPart};
    linkNodes(LinkType::With, bodyPart->output, eachNode);
    if (condPart) {
        parts.push_back(condPart);
        linkNodes(LinkType::With, condPart->output, eachNode);
    }
    linkNodes(LinkType::With, currGraph_->addRegionPortNode(Type::Int64(), ""), eachNode);
    auto &draft = currGraph_->transaction().edit();
    draft.setRegionOwner(bodyPart->region, nodeIdOf(eachNode), 1);
    draft.setRegionResult(bodyPart->region, nodeIdOf(bodyPart->output));
    if (condPart) {
        draft.setRegionOwner(condPart->region, nodeIdOf(eachNode), 0);
        draft.setRegionResult(condPart->region, nodeIdOf(condPart->output));
    }
    // Running the EACH is like entering an arm: it uses every variable its regions used and writes
    // those they wrote.
    attachRegionStatement(eachNode, parts, gct, eachNode, eachNode);
    LEAVE("EACH");
    return eachNode;
}

node_handle_t Builder::visitLoopNode(const GCT::node_ptr_t &gct) {
    ENTER("LOOP");
    using camel::core::LoopKind;
    const LoopKind kind    = gct->loopKind();
    const size_t k         = gct->loopStateCount();
    const bool hasIterable = camel::core::loopHasIterable(kind);

    // The names of the head are declared once, together (design principles 3.10).
    {
        std::unordered_set<std::string> names;
        for (size_t j = 0; j < k + (hasIterable ? 1 : 0); ++j) {
            const std::string &name = j < k ? gct->loopStateName(j) : gct->loopElementName();
            if (!names.insert(name).second) {
                diags_->of(SemanticDiag::LoopNameRepeated).atOrigin(gct->origin()).commit(name);
                throw BuildAbortException();
            }
        }
    }

    // Whether the first value written at `expr` is a numeric literal the position `type` holds.
    // Such a literal takes that type while it is made (visitInPosition, literalDataInType), as it
    // does in the arm of an `if`. A value that is not a literal is never given this type: the
    // loop's value is the state's type, and the position's own check reports the mismatch.
    //
    // A composite literal is not one of these, and neither is the empty array literal. A
    // composite has a shape of its own, and the loop's state keeps it: the position then converts
    // the loop's value (`loop s = {}` under `Nothing` keeps the state `{}` and a CAST names it;
    // cases/loops/zero_leaf_state.cml). The empty array literal has no element type at all, and
    // takes the position's element type below, once the body is built and the elements it appends
    // are known (inferLoopStateFromAppend).
    const auto literalEnters = [&](const GCT::node_ptr_t &expr, Type *type) -> bool {
        if (expr == nullptr || type == nullptr || asTagged(type) != nullptr) {
            return false;
        }
        const std::optional<literal::Value> exact = literalValueOfExpr(expr);
        return exact.has_value() && literal::kindEnters(*exact, type);
    };

    // The first values and the array: evaluated once, where the loop is (they do not see the
    // names of the head). The loop's value is the state's type -- the tuple of the state types
    // when there are several -- so each first value stands at the loop's own position, and a
    // numeric literal written there takes the position's type (design principles 5.1): `let n:
    // f32 = loop s = 0.0 while s < 3.0 do s + 1.0` is a loop of `f32`, and the body's and the
    // condition's literals follow from the state's type. A state written as the empty literal is
    // the other way round: it takes the element type of the position the loop's value goes to
    // (`loop losses = [] for ...` where the loop gives a `float[]`; design principles 5.1, 5.2).
    // A state whose first value is anything else keeps its own type, whatever the position says.
    std::vector<Type *> stateExpected(k, nullptr);
    std::vector<bool> literalAtPosition(k, false);
    if (expectedValueType_ != nullptr) {
        Type *position = valueTypeOf(expectedValueType_);
        for (size_t j = 0; j < k; ++j) {
            Type *state = position;
            if (k > 1) {
                // The loop's value is a tuple of the state types: one state's position is one
                // element of it, and a position that is not that tuple says nothing per state.
                if (position == nullptr || position->code() != TypeCode::Tuple ||
                    tt::as_ptr<TupleType>(position)->size() != k) {
                    continue;
                }
                state = tt::as_ptr<TupleType>(position)->typeAt(j);
            }
            if (state == nullptr) {
                continue;
            }
            if (k == 1 && state->code() == TypeCode::Array) {
                stateExpected[j] = state;
                continue;
            }
            if (literalEnters(gct->loopInitial(j), state)) {
                stateExpected[j]     = state;
                literalAtPosition[j] = true;
            }
        }
    }
    std::vector<node_handle_t> initial;
    std::vector<Type *> stateTypes;
    std::vector<bool> emptyInitial(k, false);
    bool deferredEmpty = false;
    for (size_t j = 0; j < k; ++j) {
        const auto &expr   = gct->loopInitial(j);
        Type *loopExpected = stateExpected[j];
        node_handle_t node;
        {
            ExpectedValueScope stateScope(expectedValueType_, loopExpected);
            // A literal in the position is made in the position's type; the empty literal is
            // left as it is and takes that type below.
            node_handle_t built{};
            if (literalAtPosition[j]) {
                built = visitInPosition(expr, loopExpected);
            } else {
                built = valueNodeOf(visit(expr));
            }
            node = valueOf(functionValueOf(built, expr));
        }
        if (loopExpected != nullptr && !literalAtPosition[j]) {
            // A value that is not the empty literal is converted only when its position
            // accepts it; one that does not fit stays as it is and is reported below.
            if (node_handle_t typed = checkValue(node, loopExpected, expr); typed != nullptr) {
                node = typed;
            }
        }
        Type *type = valueTypeOf(nodeTypeOf(node));
        const bool untyped =
            type == nullptr || type->code() == TypeCode::Void || isUntypedArrayType(type);
        if (untyped) {
            // `loop losses = [] for ... do losses->append<l>`: the element type is the value
            // the body appends, and it is known once the body is built (design principles 5.1,
            // 5.2). One state gives the loop's value directly; with several, the loop's value
            // is a tuple and does not say what this state's element type is, so it must be
            // written.
            if (k == 1 && isEmptyArrayLiteral(node)) {
                deferredEmpty = true;
            } else {
                diags_->of(SemanticDiag::LoopStateWithoutType)
                    .atOrigin(expr->origin())
                    .commit(gct->loopStateName(j), type ? type->toString() : std::string("void"));
                throw BuildAbortException();
            }
        }
        emptyInitial[j] = isEmptyArrayLiteral(node);
        initial.push_back(node);
        stateTypes.push_back(type);
    }
    // The `var`s the body writes are states of the loop (design principles 3.5: "a write to an
    // outer `var` in a loop body becomes the loop's carried state"). They are found here, before
    // anything of the body is built, because a state is a port of the loop's regions and the ports
    // are declared before the body's names are resolved: `x = e` in the body then writes the port.
    //
    // What is claimed is a statement of the body's own block that assigns a whole `var` of this
    // graph (`x = e`, and nothing else): a compound assignment, a path (`x.f = e`), a `var`
    // parameter of the graph (whose cell is the caller's), a cell a closure captured or a call was
    // handed, and a name the body writes anywhere deeper than its own block are left to the
    // lowering that carries a branch's or a call's write, which is what they need.
    const size_t declaredStates = k;
    // The `var`s the body writes are the loop's carried states, and the `var`s the head declares
    // are the states it hands the program.
    std::vector<LoopCarriedState> carried;
    {
        // The names assigned by a statement of the body's block, in the order they are written; the
        // names assigned below it in a region this loop can hand the value back out of -- an arm of
        // a statement branch (a JOIN) or a loop body (that head's value) -- in the order
        // they are first written there; and the names assigned in a region it cannot (a block of
        // its own, a closure's body, a static loop's), which are left to that region's own
        // lowering.
        std::vector<std::string> directWrites;
        std::vector<std::string> carriedWrites;
        std::unordered_set<std::string> seenWrites;
        std::unordered_set<std::string> seenCarriedWrites;
        std::unordered_set<std::string> nestedWrites;
        std::unordered_set<std::string> outsideWrites;
        // Names a compound assignment writes (`x += e` is `LINK(__assn_add__, x, e)`). It is a
        // write of the name exactly as `x = e` is: the body builds the same new value and hands it
        // to the name. A `var` the declaration built as a value is therefore carried by the head
        // when the body writes it this way too -- `total(node: Node)` in
        // `test/cases/compile/semantic/recursive_struct_array.cml` accumulates with `acc += ...`,
        // and a head that does not carry it leaves the read after the loop with a value from the
        // round that last ran (`450971566189` where the sum is `10`). A cell keeps the shape it
        // had: the store in the body is reachable there, so this only widens what a value carries.
        std::unordered_set<std::string> compoundWrites;
        const std::function<void(const GCT::node_ptr_t &, bool, bool, bool)> scan =
            [&](const GCT::node_ptr_t &node, bool direct, bool inCarriedRegion, bool inLoopBody) {
                if (node == nullptr) {
                    return;
                }
                // What the node is (NodeKind::ASSIGN, with its form), read off the node instead of
                // off a group's spelling: `x += e` writes the name exactly as `x = e` does. The
                // target has to be the name itself for this scan to have a name to carry -- a path
                // into a value (`v.f = e`) is the whole variable's write, which this scan is not
                // about, and the builder's own rebuilds (`Rebuilt`, `Owned`) are not the program's
                // writes.
                // The name a statement of the body writes: the target itself, or -- a path (`v[i] =
                // e`, `v.f = e`) -- the variable the path starts at. A path writes the whole
                // variable: this lowering rebuilds it as a new version of that variable
                // (`pathAssignmentOf`), so the name to carry is the root of the path, and it goes
                // into the set `x = e` goes into. A cell path (the other lowering) is a store into
                // the cell and stays out of this set, which is why the walk only runs on the SSA
                // path.
                GCT::node_ptr_t writtenName = node->type() == GCT::NodeKind::ASSIGN
                                                  ? node->assignmentTarget()
                                                  : GCT::node_ptr_t{};
                if (writtenName != nullptr && writtenName->type() != GCT::NodeKind::DREF) {
                    GCT::node_ptr_t root = writtenName;
                    while (root != nullptr && root->type() != GCT::NodeKind::DREF) {
                        const bool element = root->type() == GCT::NodeKind::LINK &&
                                             root->size() == 3 && root->at(0) != nullptr &&
                                             root->at(0)->type() == GCT::NodeKind::DREF &&
                                             root->at(0)->name() == "__idx__";
                        if (lowering_ != LoweringMode::Ssa ||
                            (root->type() != GCT::NodeKind::ACCS && !element)) {
                            root = nullptr;
                            break;
                        }
                        root = element ? root->at(1) : root->at(0);
                    }
                    writtenName = root;
                }
                const bool plainAssign =
                    (node->type() == GCT::NodeKind::ASSIGN &&
                     node->assignmentForm() == GCT::AssignmentForm::Plain &&
                     writtenName != nullptr);
                const bool compoundAssign =
                    (node->type() == GCT::NodeKind::ASSIGN &&
                     node->assignmentForm() == GCT::AssignmentForm::Compound &&
                     writtenName != nullptr);
                const bool nameWrite = plainAssign || compoundAssign;
                if (plainAssign || compoundAssign) {
                    const std::string written = moduleLevelName(writtenName->name());
                    if (compoundAssign) {
                        compoundWrites.insert(written);
                        if (seenWrites.insert(written).second) {
                            directWrites.push_back(written);
                        }
                    } else if (direct) {
                        if (seenWrites.insert(written).second) {
                            directWrites.push_back(written);
                        }
                    } else {
                        nestedWrites.insert(written);
                        if (inLoopBody || inCarriedRegion) {
                            if (seenCarriedWrites.insert(written).second) {
                                carriedWrites.push_back(written);
                            }
                        } else {
                            outsideWrites.insert(written);
                        }
                    }
                }
                // A name handed to a `var` parameter is written by the call: the function hands the
                // parameter's final value back and the name is rebound to it, which makes the name
                // a state of this loop like any name the body assigns. The callee is known here by
                // the name it is called by, as the scan of a declaration knows it.
                if (!varCells() &&
                    (node->type() == GCT::NodeKind::LINK || node->type() == GCT::NodeKind::WITH)) {
                    for (size_t argument = 1; argument < node->size(); ++argument) {
                        GCT::node_ptr_t place = node->at(argument);
                        while (place != nullptr && place->type() != GCT::NodeKind::DREF) {
                            const bool element = place->type() == GCT::NodeKind::LINK &&
                                                 place->size() == 3 && place->at(0) != nullptr &&
                                                 place->at(0)->type() == GCT::NodeKind::DREF &&
                                                 place->at(0)->name() == "__idx__";
                            if (place->type() != GCT::NodeKind::ACCS && !element) {
                                place = nullptr;
                                break;
                            }
                            place = element ? place->at(1) : place->at(0);
                        }
                        if (place == nullptr ||
                            !argumentMayWriteBack(node, argument, {})) {
                            continue;
                        }
                        const std::string written = moduleLevelName(place->name());
                        if (!inCarriedRegion && !inLoopBody) {
                            if (seenWrites.insert(written).second) {
                                directWrites.push_back(written);
                            }
                        } else {
                            nestedWrites.insert(written);
                            if (seenCarriedWrites.insert(written).second) {
                                carriedWrites.push_back(written);
                            }
                        }
                    }
                }
                for (size_t i = 0; i < node->size(); ++i) {
                    const GCT::node_ptr_t &child = node->at(i);
                    const bool childLoopBody =
                        node->type() == GCT::NodeKind::LOOP && node->loopBody() == child;
                    const bool childArm =
                        child != nullptr && (child->type() == GCT::NodeKind::CASE ||
                                             child->type() == GCT::NodeKind::TCASE);
                    scan(child, false, inCarriedRegion || childArm, inLoopBody || childLoopBody);
                }
            };
        const GCT::node_ptr_t body = gct->loopBody();
        if (body != nullptr) {
            if (body->type() == GCT::NodeKind::EXEC) {
                for (size_t i = 0; i < body->size(); ++i) {
                    scan(body->at(i), true, false, false);
                }
            } else {
                scan(body, true, false, false);
            }
        }
        // A name a region this loop cannot hand a value back out of writes keeps its cell: that is
        // the cheap direction to be wrong in.
        for (const std::string &name : carriedWrites) {
            if (outsideWrites.contains(name) || seenWrites.contains(name)) {
                continue;
            }
            directWrites.push_back(name);
        }
        // The value the loop starts a `var` from is the value under the copy its declaration made:
        // a `var` holds a value of its own, so the store the unit would have made copies the
        // initialiser, and the `let` writing puts the value itself in the same place. The copy is
        // therefore not part of what the two writings say, and the state starts from the value.
        const auto underTheCopy = [&](node_handle_t value) -> node_handle_t {
            node_handle_t start = value;
            for (size_t depth = 0; start != nullptr && depth < 16; ++depth) {
                if (!isCopyNode(start)) {
                    break;
                }
                const auto below = normInputsOf(start);
                if (below.size() != 1) {
                    break;
                }
                const node_handle_t next = nodeDraftOf(start)->ref(below.front());
                if (next == nullptr) {
                    break;
                }
                start = next;
            }
            return start;
        };
        for (const std::string &name : directWrites) {
            const auto resolved = nodeAt(name);
            if (!resolved.has_value()) {
                continue;
            }
            const node_handle_t bound = resolved.value();
            // A name the declaration built as a value is carried as a value: the
            // body's name is the port, and the head carries whatever the body wrote. Nothing of it
            // is a cell, so none of the cell questions below apply.
            const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
            const node_handle_t value  = ssa_.valueOf(entry);
            const bool asValue         = entry != nullptr && value != nullptr && !isVariable(bound);
            // A name that is still a cell is carried only when the body's block writes it and no
            // region of its own does, which is the reason a
            // write inside a block of the body is left to that block: the port is read where the
            // write stands, so a write the round may skip cannot be the state. A value has no cell
            // to fall back to, and the regions the scan lets such a name be used across (an arm,
            // whose JOIN is the value, and a loop body, whose head is) are exactly the ones this
            // scan hands over, so it is carried wherever one of them writes it.
            if (!asValue && (compoundWrites.contains(name) || !seenWrites.contains(name) ||
                             nestedWrites.contains(name))) {
                continue;
            }
            if (asValue) {
                Type *stored =
                    entry->type != nullptr ? entry->type : valueTypeOf(nodeTypeOf(value));
                if (stored == nullptr || stored->code() == TypeCode::Void) {
                    continue;
                }
                node_handle_t start = underTheCopy(value);
                if (start == nullptr) {
                    continue;
                }
                carried.push_back(LoopCarriedState{nullptr, start, name, nullptr, true});
                stateTypes.push_back(stored);
                initial.push_back(start);
                emptyInitial.push_back(false);
                continue;
            }
            if (!sameGraph(bound, currGraph_) || !isVariable(bound) ||
                nodeKindOf(bound) == runtime::GCNodeKind::Port) {
                continue; // not a cell of this graph, or a `var` parameter's (the caller's)
            }
            const node_handle_t cell = bound;
            if (escapingVariables_.contains(cell) || captureOriginOf_.contains(cell)) {
                continue; // a closure or a call holds the cell: it keeps its cell
            }
            Type *stored = valueTypeOf(nodeTypeOf(cell));
            if (stored == nullptr || stored->code() == TypeCode::Void) {
                continue;
            }
            // Where the loop starts: the value the `var` has where the loop stands, which is the
            // version its last write made, taken the way a use site takes it -- `readVariable` is
            // that read, and it is also what orders the writes written after the loop against it
            // (`recordWrite` meets every read of the cell in `pendingUses_`). `:var/get` on the
            // version a call left, and the version itself when a branch's arms carried the value,
            // are the two shapes it answers with. A `var` nothing has written keeps the value the
            // cell was made with: the one under the copy `:var/new` was built over, which is what
            // the `let` writing puts in the same place. Reading the version is what makes
            // `var v = false; v = true;` enter the loop with `true`: the state is the `var` as it
            // stands, not the value its declaration gave it
            // (test/cases/compile/var/loop_state_starts_from_the_last_write.cml).
            node_handle_t start = nullptr;
            if (valueVersionOf(cell) != nullptr) {
                start = readVariable(cell);
            } else {
                const auto ins = normInputsOf(cell);
                if (ins.size() != 1) {
                    continue;
                }
                start = underTheCopy(nodeDraftOf(cell)->ref(ins.front()));
            }
            if (start == nullptr) {
                continue;
            }
            carried.push_back(LoopCarriedState{cell, start, name, nullptr, false});
            stateTypes.push_back(stored);
            initial.push_back(start);
            emptyInitial.push_back(false);
        }
    }
    node_handle_t sequence    = nullptr;
    node_handle_t spaceDirect = nullptr;
    Type *elementType      = nullptr;
    // The element type of a sequence a loop iterates: an array gives its own elements along its
    // first dimension, and a string and a map give theirs through the `__iter__` operator their
    // type declares (design principles 3.10, 11.1, 11.3): the code points of a string as
    // one-character strings, and the (key, value) pairs of a map in key order. The operator is
    // resolved like any other, by the type of the sequence; the loop then iterates the array it
    // gives, on every back end, with one driver.
    //
    // A `for` over an array of any rank is the core's, and no module takes part in it: `t[i]`
    // takes the i-th along the first dimension (design principles 5.4), so the round of a rank-1
    // array is its element and the round of a higher-rank one is the row one dimension shorter
    // (ArrayType::firstDimensionElement). The tensor module declares no `__iter__` for a
    // numeric array (`tensor:iter`, sub-arrays along the first dimension): asking it here
    // would make the iterable position an OPER node, which would hide a constant array's row count
    // from `core.loopDomain` (runtime/core_facts.cpp, constantLength). Design principles 5.4
    // states it once, in the core, for every array (one thing, one spelling).
    //
    // `__iter__` reaches a compilation unit only if it imports the module that declares it, and
    // the standard library's own array code compiles without it.
    //
    // One `__iter__` answers in one of two shapes, and the shape the operator answers with is what
    // the loop does (design principles 5.4: `for` also takes a value that turns into a stream): an
    // array, which the loop iterates as it iterates any array, or a stream (`int..`), which it
    // walks one pull per round. A stream is a function value, so that form is written in Camel and
    // not as a kernel: the string's and the map's `__iter__` are kernel operators, and a range's is
    // the prelude function beside the type it belongs to (design principles 5.7). `streamed` is
    // that value when the operator answered with a stream, and the caller builds that loop -- a
    // `while` -- instead of the array one.
    const auto iterableElementType = [&](node_handle_t &iterable,
                                         const GCT::node_ptr_t &expr,
                                         node_handle_t &streamed) -> Type * {
        Type *type = valueTypeOf(nodeTypeOf(iterable));
        if (type == nullptr) {
            diags_->of(SemanticDiag::LoopSequenceNotIterable)
                .atOrigin(expr->origin())
                .commit(sourceTextOf(expr), std::string("void"));
            throw BuildAbortException();
        }
        if (type->code() != TypeCode::Array) {
            // A `__iter__` written in Camel, as the one call the loop makes: the overload that
            // takes this type, chosen by the type itself. Any other shape of declaration (a
            // generic one, or one whose parameter is another type) is not this type's answer.
            const auto camelIterableOf = [&](const compile_graph_ptr_t &graph) -> node_handle_t {
                FunctionType *signature = graph != nullptr ? graph->funcType() : nullptr;
                if (signature == nullptr || signature->withTypesCount() != 0 ||
                    signature->normTypesCount() != 1 || signature->normTypeAt(0) == nullptr ||
                    !signature->normTypeAt(0)->assignableFrom(type)) {
                    return nullptr;
                }
                node_handle_t call = createFuncDataNode(graph, false, true);
                registerNodeOrigin(context_, call, expr, "gir.loop.iter");
                linkNodes(LinkType::Norm, iterable, call);
                return call;
            };
            const auto camelIterableOfEntity = [&](const entity &written) -> node_handle_t {
                using camel::core::module::detail::EntityAccess;
                if (!EntityAccess::isGraphSet(written)) {
                    return nullptr;
                }
                for (const compile_graph_ptr_t &graph :
                     *asCompileGraphSet(EntityAccess::graphSet(written))) {
                    if (node_handle_t call = camelIterableOf(graph)) {
                        return call;
                    }
                }
                return nullptr;
            };
            node_handle_t elements = nullptr;
            std::optional<oper_idx_ptr_t> resolved;
            const std::vector<StaticArg> statics(1);
            // `__iter__` is the operator group a `for` calls (design principles 4.3), and the
            // operator is `for`: a program declares `func operator for(v: V): T..` and it lands in
            // this group, exactly as `func operator []` lands in `__idx__`. What it declares is
            // taken first, as the more specific overload (4.3), from the module the loop is
            // written in and from what it imports.
            for (const compile_graph_ptr_t &graph : operatorOverloadsOf("__iter__").graphs) {
                if ((elements = camelIterableOf(graph)) != nullptr) {
                    break;
                }
            }
            // The group's kernel members -- a string's characters, a map's pairs -- answer for
            // their own types: several overloads with no one OperId naming them, so the group is
            // looked up by its name.
            if (elements == nullptr) {
                if (const auto iter = importedEntity("__iter__"); iter.has_value()) {
                    if (iter->isOperGroup()) {
                        resolved = iter->operGroup()->resolve({}, {type}, statics);
                    } else {
                        elements = camelIterableOfEntity(*iter);
                    }
                }
            }
            if (resolved.has_value()) {
                node_handle_t array = currGraph_->addOperNode(*resolved, 0);
                stampPermissions(array);
                registerNodeOrigin(context_, array, expr, "gir.loop.iter");
                linkNodes(LinkType::Norm, iterable, array);
                elements = array;
            }
            if (elements == nullptr) {
                // A named type's own module says how to walk it (design principles 5.7), which is
                // where a range's stream stands: the prelude declares `Range` and its `for`
                // together, and a program that walks a range imports neither. The module is the
                // one the type's declaration records, so nothing is searched for by name.
                for (const auto &[module, typeName] : declaringModulesOf({}, {type})) {
                    for (const auto &overload :
                         exports_->exportedOperatorOverloads(*module, "__iter__")) {
                        if ((elements = camelIterableOfEntity(overload.overloads)) != nullptr) {
                            break;
                        }
                    }
                    if (elements != nullptr) {
                        break;
                    }
                }
            }
            if (elements == nullptr) {
                diags_->of(SemanticDiag::LoopSequenceNotIterable)
                    .atOrigin(expr->origin())
                    .commit(sourceTextOf(expr), type->toString());
                throw BuildAbortException();
            }
            Type *elementsType = valueTypeOf(nodeTypeOf(elements));
            if (elementsType != nullptr && elementsType->code() == TypeCode::Stream) {
                streamed = elements;
                return tt::as_ptr<StreamType>(elementsType)->elemType();
            }
            GUARD(
                elementsType != nullptr && elementsType->code() == TypeCode::Array,
                "The elements of an iterable must be an array or a stream.");
            iterable = elements;
            type     = elementsType;
        }
        return tt::as_ptr<ArrayType>(type)->firstDimensionElement();
    };
    // `for i in a..b` reads the value the interval is (design principles 4.2, 5.4): the library's
    // `Range`, which turns into a stream through its own `__iter__` -- the same road a stream
    // written by the program takes. There is no loop form of an interval: `for i in 0..n` makes no
    // array because the range's operator hands the integers out one round at a time.
    if (hasIterable) {
        const auto &expr = gct->loopSequence();
        {
            // The sequence is not the loop's value, so the position the loop stands in does not
            // reach it (design principles 5.1): its literals have the types they are written with.
            ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
            sequence = valueOf(functionValueOf(valueNodeOf(visit(expr)), expr));
        }
        Type *sequenceType = valueTypeOf(nodeTypeOf(sequence));
        // `for x in s` where `s` is a stream: the rounds are the pulls of the stream's step
        // function, and the graph already has the loop for that (the `while`, with a condition
        // and no iterable), so nothing about the driver or a back end is new.
        if (sequenceType != nullptr && sequenceType->code() == TypeCode::Stream && k > 0) {
            LEAVE("LOOP");
            return buildStreamLoop(gct, sequence, initial, stateTypes, declaredStates, carried);
        }
        node_handle_t streamed = nullptr;
        elementType            = iterableElementType(sequence, expr, streamed);
        if (streamed != nullptr) {
            // A sequence that answers with a stream is walked the same way a stream is.
            LEAVE("LOOP");
            return buildStreamLoop(gct, streamed, initial, stateTypes, declaredStates, carried);
        }
    }
    // The states the loop carries: the ones its head declares, and the `var`s its body writes.
    const size_t stateCount = stateTypes.size();
    Type *stateType =
        stateCount == 1 ? stateTypes.front() : static_cast<Type *>(TupleType::create(stateTypes));

    // The names of the state's components. They are the state's one name until splits a
    // struct state into its parts; then they are the paths of those parts (`s.inner.x`), which
    // is what the graph shows and the diagnostics name.
    std::vector<std::string> stateNames(stateCount);
    for (size_t j = 0; j < declaredStates; ++j) {
        stateNames[j] = gct->loopStateName(j);
    }
    for (size_t j = 0; j < carried.size(); ++j) {
        stateNames[declaredStates + j] = carried[j].name;
    }

    // The condition and the body are regions of the current graph, built where they are
    // written. Their ports (the element, the values of the state) are Port nodes of the graph
    // that are not its parameters; the captured values are read where they are.
    // The names and types the region declares for its ports, from the ports themselves.
    const auto refreshPorts = [&](ArmBuild &part, bool withElement) {
        FunctionTypeFactory params;
        std::vector<runtime::gc_node_ref_t> ids;
        for (size_t i = 0; i < part.ports.size(); ++i) {
            const size_t state = i - (withElement ? 1 : 0);
            const std::string &name =
                withElement && i == 0 ? gct->loopElementName() : stateNames[state];
            ids.push_back(nodeIdOf(part.ports[i]));
            params.addNormArg(name, nodeTypeOf(part.ports[i]), false);
        }
        params.setExitType(Type::Void());
        part.graph->edit().setRegionPorts(part.region, ids);
        part.graph->edit().setRegionParams(part.region, params.build());
    };
    const auto declarePorts = [&](ArmBuild &part, bool withElement, const GCT::node_ptr_t &exec) {
        const auto add = [&](const std::string &name, Type *type) -> node_handle_t {
            node_handle_t port = currGraph_->addRegionPortNode(type, name);
            // A port belongs to its region, as the nodes that read it do.
            part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
            insertNode(name, port);
            if (recorder_) {
                recordDeclaration(name, port, exec);
            }
            part.ports.push_back(port);
            return port;
        };
        if (withElement) {
            add(gct->loopElementName(), elementType);
        }
        for (size_t j = 0; j < stateCount; ++j) {
            node_handle_t port = add(stateNames[j], stateTypes[j]);
            // The value a state's port stands for: what the round starts from, which is the state's
            // initial value. A loop that carries a stream is the loop that reads it, so the port
            // and the value handed to the loop are one value (noteMachinePortOrigin).
            if (j < initial.size()) {
                noteMachinePortOrigin(port, initial[j]);
            }
        }
        refreshPorts(part, withElement);
    };
    arm_ptr_t condPart;
    arm_ptr_t bodyPart;
    // The body's own names of the `var`s it carries are ports of its region, and a write to one of
    // them is the round's next value (loopStateAssignmentOf). The two tables of that record are
    // this loop's, and are put back as they were when it is built: a loop written in a body of its
    // own has its own. Which head a name belongs to is not a table of its own -- the SSA
    // environment keeps the port on the declaration, so the innermost head is the one a write
    // inside the body finds and the enclosing one is what a write after the loop finds.
    LoopStateTables carriedScope(*this);
    // ② first cut: a loop's body is not the context that declared a name outside it.
    ++contextEpoch_;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        if (camel::core::loopHasCondition(kind)) {
            condPart = buildArm(
                gct->loopCondition(),
                {},
                runtime::GCRegionKind::LoopCond,
                [&](ArmBuild &part) { declarePorts(part, false, gct->loopCondition()); });
            Type *condType = condPart->exitType();
            if (condType == nullptr || condType->code() != TypeCode::Bool) {
                diags_->of(SemanticDiag::LoopConditionNotBool)
                    .atOrigin(gct->loopCondition()->origin())
                    .commit(condType ? condType->toString() : std::string("void"));
                throw BuildAbortException();
            }
        }
        bodyPart =
            buildArm(gct->loopBody(), {}, runtime::GCRegionKind::LoopBody, [&](ArmBuild &part) {
                declarePorts(part, hasIterable, gct->loopBody());
                // The name of a carried `var` is the port the body reads and writes. A state the
                // declaration built as a value binds the name to the port as that value:
                // a read takes the port, an assignment rebinds it, and the write is the round's
                // next state (noteLoopStateWrite). A state that is still a cell hands the name to
                // the port and the port stands for the cell (loopStateAssignmentOf).
                const size_t base = hasIterable ? 1 : 0;
                for (size_t j = 0; j < carried.size(); ++j) {
                    const size_t at = base + declaredStates + j;
                    if (at >= part.ports.size()) {
                        continue;
                    }
                    carried[j].port = part.ports[at];
                    if (carried[j].asValue) {
                        // The body's `x` is this head's port, and a write of it is the round's next
                        // state of that port. Anything still live outside this body keeps its own
                        // declaration and its own value: which port a name belongs to is not
                        // recorded by name, so this loop's port speaks for the name while its body
                        // is built and the enclosing head's speaks for it again once the body is
                        // done.
                        ssa_.declarePort(
                            nodeScope_,
                            carried[j].name,
                            carried[j].port,
                            stateTypes[declaredStates + j]);
                    } else {
                        loopStatePorts_[part.ports[at]] = carried[j].cell;
                    }
                }
            });
    }
    if (deferredEmpty) {
        node_handle_t next = loopStateValueOf(bodyPart->value);
        if (bodyPart->returned ||
            !inferLoopStateFromAppend(bodyPart, condPart, gct, initial, stateTypes, 0, next)) {
            diags_->of(SemanticDiag::LoopStateWithoutType)
                .atOrigin(gct->loopInitial(0)->origin())
                .commit(
                    gct->loopStateName(0),
                    stateTypes.front() ? stateTypes.front()->toString() : std::string("void"));
            throw BuildAbortException();
        }
        stateType = stateTypes.front();
        refreshPorts(*bodyPart, hasIterable);
        if (condPart) {
            refreshPorts(*condPart, false);
        }
    }
    // The next state the body hands on: the declared states' next values followed by the value
    // each carried `var` was written with this round (design principles 3.5). A `var` the body did
    // not write this round -- its write is the write of a block of its own, or the name was
    // declared again in the body -- goes on as the value the round started from, which is the port.
    if (!carried.empty()) {
        auto &bodyDraft = currGraph_->transaction().edit();
        std::vector<node_handle_t> components(stateCount, nullptr);
        // Whether the declared states' next values came from the body's tuple fill (below). A
        // component that fill does not name is read out of the tuple, and that read has to stand
        // where the tuple stands -- in the body's region -- or it is a node of the outer region
        // between the loop's own nodes and the LOOP that ends a round.
        bool readFromFill      = false;
        node_handle_t returned = loopStateValueOf(bodyPart->value);
        if (declaredStates == 1) {
            components[0] = returned;
        } else if (declaredStates > 1) {
            // The declared states' next values are the tuple the body gave: a construction that
            // says which component each value fills (a constant component has no value node).
            bool fromFill = false;
            if (const auto kind = constructionKindOf(returned, nodeTypeOf(returned));
                kind.has_value() && *kind == runtime::GCFillKind::Tuple) {
                fromFill = true;
                for (const auto &[slot, component] : constructionValuesOf(returned)) {
                    if (slot >= declaredStates) {
                        fromFill = false;
                        break;
                    }
                    components[slot] = component;
                }
                // A construction names a component only when that component is one of its
                // values: a component its static template already holds -- the constant of
                // `(xs, 0.25)`, as opposed to the value of `(xs, y)` -- has no value node, so its
                // table is shorter than the states. One it leaves out is read out of the tuple
                // below, which is how a body that gave no construction at all is read: the state's
                // next value is the tuple's component in both shapes, and the loop's next state is
                // not missing it. What the construction does name keeps the value it hands on, so a
                // state the body handed on in place is still that value.
                readFromFill = fromFill;
            }
            if (!fromFill) {
                // A body that gives its states as something else than a tuple written there: each
                // state's next value is read out of what it gave. The read is the body's own
                // computation, so it stands in the body's region, where what it reads is.
                const uint32_t readsOuterRegion = bodyDraft.insertRegion();
                bodyDraft.setInsertRegion(bodyPart->region);
                for (size_t j = 0; j < declaredStates; ++j) {
                    if (returned == nullptr) {
                        const size_t at = j + (camel::core::loopHasIterable(kind) ? 1 : 0);
                        components[j] = at < bodyPart->ports.size() ? bodyPart->ports[at] : nullptr;
                        continue;
                    }
                    node_handle_t part = memberReadNodeOf(
                        returned,
                        stateTypes[j],
                        static_cast<uint32_t>(j),
                        gct->loopBody());
                    registerNodeOrigin(context_, part, gct->loopBody(), "gir.loop.state");
                    components[j] = part;
                }
                bodyDraft.setInsertRegion(readsOuterRegion);
            }
        }
        for (size_t j = 0; j < carried.size(); ++j) {
            node_handle_t next = carried[j].port;
            if (const auto written = loopStateWrites_.find(carried[j].port);
                written != loopStateWrites_.end()) {
                next = written->second;
            }
            components[declaredStates + j] = next;
        }
        node_handle_t result = components.empty() ? nullptr : components.front();
        Type *nextType       = stateCount == 1 ? stateTypes.front() : nullptr;
        if (stateCount > 1) {
            nextType = TupleType::create(stateTypes);
            std::vector<size_t> slots(stateCount);
            std::iota(slots.begin(), slots.end(), size_t{0});
            const uint32_t outerRegion = bodyDraft.insertRegion();
            bodyDraft.setInsertRegion(bodyPart->region);
            // The component a tuple fill does not name is read out of the tuple, and the read is
            // the body's own computation, so it is made in the body's region: a node of the outer
            // region that the body's next-state fill reads stands between the loop's nodes and the
            // LOOP that ends a round, and the plan refuses that graph
            // (execute/exec_plan.cpp, "not one contiguous range").
            if (readFromFill && returned != nullptr) {
                for (size_t j = 0; j < declaredStates; ++j) {
                    if (components[j] != nullptr) {
                        continue;
                    }
                    node_handle_t part = memberReadNodeOf(
                        returned,
                        stateTypes[j],
                        static_cast<uint32_t>(j),
                        gct->loopBody());
                    registerNodeOrigin(context_, part, gct->loopBody(), "gir.loop.state");
                    components[j] = part;
                }
            }
            const slot_t empty = camel::core::rtdata::toSlot(
                ::Tuple::create(stateCount, camel::core::mm::autoSpace()));
            node_handle_t source = bodyDraft.ref(bodyDraft.materializeStaticValue(empty, nextType));
            for (node_handle_t &component : components) {
                GUARD(
                    component != nullptr,
                    "A loop state's next value is missing from the body's value.");
            }
            result = fillNodeOf(source, nextType, components);
            bodyDraft.setInsertRegion(outerRegion);
            registerNodeOrigin(context_, result, gct->loopBody(), "gir.loop.state");
        }
        GUARD(result != nullptr, "A loop state's next value is missing from the body's value.");
        if (bodyPart->output != nullptr && bodyPart->output != bodyPart->value) {
            // A `sync` body's effects are ordered by the gate around the old value; the state the
            // round ends with comes after them (the same reading splitStructState takes).
            writeControlLink(bodyPart->output, result);
        }
        bodyPart->output = result;
        bodyPart->value  = result;
        bodyPart->type   = nextType;
        bodyDraft.setRegionResult(bodyPart->region, nodeIdOf(result));
        stateType = nextType;
    }
    // The body gives the next state: of the state's type, or a value that enters it (an
    // `int` where the state is an `int?`, design principles 3.8).
    //
    // A head with no state (`loop for x in xs do println(x)`) has nothing to hand on: the body's
    // value is not a state, and a loop written for its effects is free to give one anyway
    // (`println` gives an `int`). It is discarded, and the round hands the loop the state it
    // already carries, which is the empty tuple. The loop's own value is void (3.10).
    if (stateCount == 0) {
        auto &draft                = currGraph_->transaction().edit();
        const uint32_t outerRegion = draft.insertRegion();
        draft.setInsertRegion(bodyPart->region);
        const slot_t empty =
            camel::core::rtdata::toSlot(::Tuple::create(0, camel::core::mm::autoSpace()));
        node_handle_t nothing = draft.ref(draft.materializeStaticValue(empty, stateType));
        registerNodeOrigin(context_, nothing, gct->loopBody(), "gir.loop.state");
        if (bodyPart->output != nullptr && bodyPart->output != bodyPart->value) {
            writeControlLink(bodyPart->output, nothing);
        }
        bodyPart->output = nothing;
        bodyPart->value  = nothing;
        bodyPart->type   = stateType;
        draft.setRegionResult(bodyPart->region, nodeIdOf(nothing));
        draft.setInsertRegion(outerRegion);
    } else {
        Type *bodyType = bodyPart->exitType();
        if (bodyType == nullptr || !stateType->assignableFrom(bodyType)) {
            if (bodyType != nullptr && entersImplicitly(stateType, bodyType)) {
                coerceArmExit(bodyPart, stateType, gct->loopBody());
            } else {
                diags_->of(SemanticDiag::LoopBodyTypeMismatch)
                    .atOrigin(gct->loopBody()->origin())
                    .commit(
                        bodyType ? bodyType->toString() : std::string("void"),
                        stateType->toString());
                throw BuildAbortException();
            }
        }
    }

    // A struct's fields are the loop state's components. When the state is one struct (or
    // one tuple) and the whole value never escapes the loop's parts -- every use of the state,
    // in the body and in the condition, is a part access -- the parts of that value become the
    // state's components, as if the loop had declared one state per part. The body hands back a
    // tuple of their next values, and the struct is rebuilt once, after the loop.
    //
    // What this buys is the in-place guarantee of design principles 10.5 for an array field: the
    // field is a state of its own, so `s.xs->append<v>` grows the loop's own array each round
    // instead of copying the struct's array. A part that never changes is still handed on, and
    // nothing observable changes: an array part is copied once when the loop is entered, and the
    // struct a user sees is the one built at the end. A body that uses the struct as a whole (a
    // call, a branch, `return s`) is left alone.
    struct SplitPart {
        Type *type = nullptr;
        std::vector<size_t> steps;
        std::string name;
        bool split = false;
        std::vector<node_handle_t> bodyNodes;
        std::vector<node_handle_t> condNodes;
        std::vector<SplitPart> children;
        size_t component = 0;
    };
    SplitPart splitRoot;
    std::vector<SplitPart *> splitComponents;
    bool splitApplied    = false;
    Type *splitValueType = nullptr;
    std::vector<bool> privateInitial;

    // A part access (`s.x`, `t.0`) of the value a node holds; added to the insert region.
    const auto addPartAccess = [&](Type *type, node_handle_t value, size_t step) -> node_handle_t {
        Type *partType = aggregatePartType(type, step);
        node_handle_t access =
            type->code() == TypeCode::Struct
                ? memberReadNodeOf(value, partType, aggregatePartName(type, step), gct)
                : memberReadNodeOf(value, partType, static_cast<uint32_t>(step), gct);
        registerNodeOrigin(context_, access, gct, "gir.loop.split");
        return access;
    };

    const auto splitStructState = [&]() -> bool {
        if (k != 1 || stateTypes.size() != 1 || bodyPart->returned || bodyPart->value == nullptr ||
            bodyPart->output == nullptr || !isSplittableAggregate(stateType)) {
            return false;
        }
        auto &draft              = currGraph_->transaction().edit();
        const size_t statePortAt = camel::core::loopHasIterable(kind) ? 1 : 0;
        if (bodyPart->ports.size() != statePortAt + 1) {
            return false;
        }
        if (condPart != nullptr && condPart->ports.size() != 1) {
            return false;
        }
        const node_handle_t bodyStatePort = bodyPart->ports[statePortAt];
        const node_handle_t condStatePort = condPart != nullptr ? condPart->ports.front() : nullptr;

        std::function<bool(
            SplitPart &,
            const std::vector<node_handle_t> &,
            const std::vector<node_handle_t> &)>
            buildPart;
        buildPart = [&](SplitPart &part,
                        const std::vector<node_handle_t> &bodyNodes,
                        const std::vector<node_handle_t> &condNodes) -> bool {
            part.bodyNodes = bodyNodes;
            part.condNodes = condNodes;
            if (!isSplittableAggregate(part.type) || (bodyNodes.empty() && condNodes.empty())) {
                return true; // a component, or a part nothing reads: kept whole
            }
            // Every use has to be a part access. One use of the whole value (as a call's
            // argument, a branch's arm, another struct) makes the parts inseparable, so this
            // part stays whole and the split stops here.
            std::map<size_t, std::vector<node_handle_t>> bodyUses;
            std::map<size_t, std::vector<node_handle_t>> condUses;
            std::vector<node_handle_t> all = bodyNodes;
            all.insert(all.end(), condNodes.begin(), condNodes.end());
            for (node_handle_t source : all) {
                for (const auto users : {normUsersOf(source), withUsersOf(source)}) {
                    for (draft_node_ref_t userRef : users) {
                        node_handle_t user = nodeDraftOf(source)->ref(userRef);
                        if (user == nullptr) {
                            return true;
                        }
                        const auto index = accessedPartOf(user, part.type);
                        const auto norms = normInputsOf(user);
                        // The value is the last ordinary operand of a member read: the only one
                        // when the read had a node kind of its own, the second when it is the
                        // operator (the member is the first).
                        if (!index.has_value() || norms.empty() ||
                            nodeDraftOf(user)->ref(norms.back()) != source) {
                            return true;
                        }
                        const uint32_t region = draft.nodeRegion(nodeIdOf(user));
                        std::map<size_t, std::vector<node_handle_t>> *uses = nullptr;
                        if (draft.regionWithin(region, bodyPart->region)) {
                            uses = &bodyUses;
                        } else if (
                            condPart != nullptr && draft.regionWithin(region, condPart->region)) {
                            uses = &condUses;
                        } else {
                            return true;
                        }
                        auto &list = (*uses)[*index];
                        if (std::find(list.begin(), list.end(), user) == list.end()) {
                            list.push_back(user);
                        }
                    }
                }
            }
            part.split         = true;
            const size_t count = aggregatePartCount(part.type);
            for (size_t i = 0; i < count; ++i) {
                SplitPart child;
                child.type  = aggregatePartType(part.type, i);
                child.steps = part.steps;
                child.steps.push_back(i);
                const std::string stepName = aggregatePartName(part.type, i);
                child.name        = part.name.empty() ? stepName : part.name + "." + stepName;
                const auto bodyIt = bodyUses.find(i);
                const auto condIt = condUses.find(i);
                const std::vector<node_handle_t> none;
                if (!buildPart(
                        child,
                        bodyIt == bodyUses.end() ? none : bodyIt->second,
                        condIt == condUses.end() ? none : condIt->second)) {
                    return false;
                }
                part.children.push_back(std::move(child));
            }
            return true;
        };

        const Type *rootStateType = stateType;
        splitRoot.type            = stateType;
        splitRoot.name            = stateNames.front();
        splitRoot.steps.clear();
        splitRoot.children.clear();
        splitRoot.split = false;
        const std::vector<node_handle_t> noCond;
        const std::vector<node_handle_t> condRoot =
            condStatePort != nullptr ? std::vector<node_handle_t>{condStatePort} : noCond;
        if (!buildPart(splitRoot, {bodyStatePort}, condRoot) || !splitRoot.split) {
            return false;
        }
        splitComponents.clear();
        std::function<void(SplitPart &)> collectParts = [&](SplitPart &part) {
            if (!part.split) {
                part.component = splitComponents.size();
                splitComponents.push_back(&part);
                return;
            }
            for (SplitPart &child : part.children) {
                collectParts(child);
            }
        };
        collectParts(splitRoot);
        if (splitComponents.empty()) {
            return false;
        }
        std::vector<Type *> leafTypes;
        for (SplitPart *component : splitComponents) {
            leafTypes.push_back(component->type);
        }
        Type *valueType = leafTypes.size() == 1 ? leafTypes.front() : TupleType::create(leafTypes);

        const uint32_t outerRegion = draft.insertRegion();

        // The body's ports: the element, then one port per component, in the same order as the
        // states. The old state port goes; nothing but the accesses of its parts read it.
        draft.setInsertRegion(bodyPart->region);
        std::vector<node_handle_t> bodyPorts(bodyPart->ports.begin(), bodyPart->ports.end());
        bodyPorts.erase(bodyPorts.begin() + static_cast<std::ptrdiff_t>(statePortAt));
        std::vector<node_handle_t> bodyComponentPorts;
        for (SplitPart *component : splitComponents) {
            node_handle_t port = currGraph_->addRegionPortNode(component->type, component->name);
            draft.setNodeRegion(nodeIdOf(port), bodyPart->region);
            bodyComponentPorts.push_back(port);
            bodyPorts.push_back(port);
        }
        bodyPart->ports = bodyPorts;
        std::vector<node_handle_t> condComponentPorts;
        if (condPart != nullptr) {
            std::vector<node_handle_t> condPorts(condPart->ports.begin(), condPart->ports.end());
            condPorts.erase(condPorts.begin());
            for (SplitPart *component : splitComponents) {
                node_handle_t port =
                    currGraph_->addRegionPortNode(component->type, component->name);
                draft.setNodeRegion(nodeIdOf(port), condPart->region);
                condComponentPorts.push_back(port);
                condPorts.push_back(port);
            }
            condPart->ports = condPorts;
        }

        // The next value of each component, worked out from the body's next struct: a part of a
        // struct FILL is the value written there (so an `append` stays the next state itself,
        // and can grow in place); a part the FILL does not write, or a struct given by another
        // value (a call, a branch), is read from it.
        std::vector<node_handle_t> nextValues(splitComponents.size(), nullptr);
        std::function<void(const SplitPart &, node_handle_t, bool)> assignNext;
        assignNext = [&](const SplitPart &part, node_handle_t value, bool unchanged) {
            if (!part.split) {
                nextValues[part.component] = unchanged ? nullptr : value;
                return;
            }
            bool same = unchanged || value == nullptr;
            for (node_handle_t node : part.bodyNodes) {
                if (node == value) {
                    same = true;
                    break;
                }
            }
            for (const SplitPart &child : part.children) {
                const size_t step        = child.steps.back();
                node_handle_t childValue = nullptr;
                if (!same) {
                    childValue = projectPart(value, part.type, step);
                    if (childValue == nullptr) {
                        childValue = addPartAccess(part.type, value, step);
                    }
                }
                assignNext(child, childValue, same);
            }
        };
        assignNext(splitRoot, bodyPart->value, false);

        std::vector<node_handle_t> resolved;
        for (size_t i = 0; i < splitComponents.size(); ++i) {
            resolved.push_back(nextValues[i] != nullptr ? nextValues[i] : bodyComponentPorts[i]);
        }
        node_handle_t result = nullptr;
        if (splitComponents.size() == 1) {
            result = resolved.front();
        } else {
            const size_t count = resolved.size();
            std::vector<size_t> slots(count);
            std::iota(slots.begin(), slots.end(), size_t{0});
            const slot_t empty =
                camel::core::rtdata::toSlot(::Tuple::create(count, camel::core::mm::autoSpace()));
            node_handle_t source = draft.ref(draft.materializeStaticValue(empty, valueType));
            result               = fillNodeOf(source, valueType, resolved);
            registerNodeOrigin(context_, result, gct->loopBody(), "gir.loop.split");
        }
        if (bodyPart->output != bodyPart->value) {
            // A `sync` body's effects are ordered by the gate around the old value; the new
            // state comes after them.
            writeControlLink(bodyPart->output, result);
        }
        bodyPart->output = result;
        bodyPart->value  = result;
        bodyPart->type   = valueType;
        draft.setRegionResult(bodyPart->region, nodeIdOf(result));

        // The loop starts from the parts of its first value. The accesses are made outside the
        // loop (the insert region is the one around it).
        draft.setInsertRegion(outerRegion);
        std::vector<node_handle_t> projections;
        projections.reserve(splitComponents.size());
        for (SplitPart *component : splitComponents) {
            node_handle_t value = initial.front();
            Type *current       = const_cast<Type *>(rootStateType);
            for (size_t step : component->steps) {
                value   = addPartAccess(current, value, step);
                current = aggregatePartType(current, step);
            }
            projections.push_back(value);
        }

        // The reads of the old state are now reads of its parts. This is done after the next
        // values are written: a next value that is a read of the state (`n: s.n`) becomes the
        // part itself, which is the value it had.
        for (size_t i = 0; i < splitComponents.size(); ++i) {
            for (node_handle_t node : splitComponents[i]->bodyNodes) {
                draft.replaceAllValueUses(nodeIdOf(node), nodeIdOf(bodyComponentPorts[i]));
            }
            for (node_handle_t node : splitComponents[i]->condNodes) {
                draft.replaceAllValueUses(nodeIdOf(node), nodeIdOf(condComponentPorts[i]));
            }
        }

        stateTypes = std::move(leafTypes);
        stateNames.clear();
        for (SplitPart *component : splitComponents) {
            stateNames.push_back(component->name);
        }
        initial = std::move(projections);
        privateInitial.assign(splitComponents.size(), false);
        for (size_t i = 0; i < splitComponents.size(); ++i) {
            privateInitial[i] = splitComponents[i]->type != nullptr &&
                                splitComponents[i]->type->code() == TypeCode::Array;
        }
        stateType      = valueType;
        splitValueType = valueType;
        splitApplied   = true;
        refreshPorts(*bodyPart, hasIterable);
        if (condPart != nullptr) {
            refreshPorts(*condPart, false);
        }
        return true;
    };
    splitStructState();
    if (splitApplied) {
        // The empty-array collection is a slot beside one state; a struct state's parts are not
        // empty literals, so there is nothing to collect once it is split.
        emptyInitial.assign(stateTypes.size(), false);
    }

    markLoopStateInPlace(bodyPart, gct, initial, privateInitial);
    // An empty-array state whose only use is `append` also becomes a collection slot: the loop
    // then hands out the appended values as one array, built by the driver in one pass, beside
    // the state the program sees (design principles 3.10; the tape autodiff and the exporter
    // read). The state stays the program's value and its gradient channel; the slot is
    // internal, and the FILL below hides it from the loop's users.
    const std::vector<Type *> collected =
        collectLoopAppends(bodyPart, gct, stateTypes, emptyInitial);
    Type *loopValueType = splitApplied ? splitValueType : stateType;
    if (!collected.empty()) {
        std::vector<Type *> components = stateTypes;
        for (Type *element : collected) {
            components.push_back(ArrayType::create(element));
        }
        loopValueType = TupleType::create(components);
    }

    node_handle_t loopNode = currGraph_->addRegionLoopNode(kind, loopValueType);
    if (!collected.empty()) {
        currGraph_->edit().setLoopCollectionCount(
            nodeIdOf(loopNode),
            static_cast<uint32_t>(collected.size()));
    }
    registerNodeOrigin(context_, loopNode, gct, "gir.loop");
    stampPermissions(loopNode);
    if (sequence != nullptr) {
        linkNodes(LinkType::Norm, sequence, loopNode);
    }
    for (node_handle_t node : initial) {
        linkNodes(LinkType::Norm, node, loopNode);
    }
    attachLoopParts(loopNode, bodyPart, condPart, gct);

    // The program sees the states its head declares: not the collection slots beside them, and not
    // the `var`s the body wrote, which are the loop's own state and no value of the program's (a
    // `loop i = 0 while …` whose body writes an outer `var` is still worth its `i`).
    //
    // A head that declares no state hands nothing out: the loop's value is void (design principles
    // 3.10), so it is written where a statement goes and there is no
    // value to bind. The node's own value is still the state the rounds hand on -- the empty tuple,
    // or the `var`s the body wrote -- which is the plan's business and not the program's.
    node_handle_t loopValue = loopNode;
    if (declaredStates == 0) {
        const auto node = currGraph_->edit().materializeStaticValue(NullSlot, Type::Void());
        loopValue       = currGraph_->view().ref(node);
        registerNodeOrigin(context_, loopValue, gct, "gir.loop.value");
    } else if (!collected.empty() || !carried.empty()) {
        const std::vector<Type *> visible(stateTypes.begin(), stateTypes.begin() + declaredStates);
        loopValue = attachVisibleLoopState(loopNode, visible, 0, gct);
    }
    // A `var` the body wrote is a state of the loop, so a read written after the loop reads the
    // state the loop hands out: the ACCS of the loop's value, which is what the `let` writing's
    // destructuring is. No `:var/get` is made, and nothing of the `var`'s unit is left to read
    // (dropCarriedVariableUnits).
    //
    // A state the declaration built as a value is the head's phi for the name: the name
    // is rebound to what the head hands out, so every read after the loop takes that value and no
    // cell is involved anywhere. The rebinding is a write of the name in the region the loop is
    // written in, so the head of a loop *around* this one takes it too (noteLoopStateWrite), and an
    // arm around it has the join carry it. The stream path hands its states out the same way
    // (buildStreamLoop): one function, so the two forms of a loop cannot come to read the value the
    // other one leaves.
    handCarriedStatesOut(loopNode, carried, stateTypes, declaredStates, 0, gct);
    if (splitApplied) {
        // The programme sees the struct, not its parts: it is rebuilt from the loop's value,
        // once, in the layout of the type the state had (nested structs included). Nothing of
        // the loop's own arrays is copied here; the parts are read out of the loop's value.
        std::vector<node_handle_t> componentValues(splitComponents.size(), nullptr);
        for (size_t j = 0; j < splitComponents.size(); ++j) {
            if (splitComponents.size() == 1) {
                componentValues[j] = loopValue;
                continue;
            }
            node_handle_t access = memberReadNodeOf(
                loopValue,
                splitComponents[j]->type,
                static_cast<uint32_t>(j),
                gct);
            registerNodeOrigin(context_, access, gct, "gir.loop.value");
            componentValues[j] = access;
        }
        std::function<node_handle_t(const SplitPart &)> rebuildPart =
            [&](const SplitPart &part) -> node_handle_t {
            if (!part.split) {
                return componentValues[part.component];
            }
            std::vector<node_handle_t> values;
            for (const SplitPart &child : part.children) {
                values.push_back(rebuildPart(child));
            }
            const size_t count = values.size();
            std::vector<size_t> slots(count);
            std::iota(slots.begin(), slots.end(), size_t{0});
            const bool isStruct = part.type->code() == TypeCode::Struct;
            const slot_t empty  = isStruct
                                      ? camel::core::rtdata::toSlot(
                                            ::Struct::create(count, camel::core::mm::autoSpace()))
                                      : camel::core::rtdata::toSlot(
                                            ::Tuple::create(count, camel::core::mm::autoSpace()));
            node_handle_t source =
                currGraph_->view().ref(currGraph_->edit().materializeStaticValue(empty, part.type));
            node_handle_t fill = fillNodeOf(source, part.type, values);
            registerNodeOrigin(context_, fill, gct, "gir.loop.split");
            return fill;
        };
        loopValue = rebuildPart(splitRoot);
    }
    LEAVE("LOOP");
    return loopValue;
}

// `for x in s` where `s` is a stream. The stream's value is its step function
// (StreamType::stepType), so a round is one pull of it, and the graph already has the loop that
// takes one step per round: the `while`, whose condition and body are regions and whose state is
// what the next round starts from. The loop is therefore written here as that `while`, with the
// state the program wrote carried beside the pull:
//
//   state (next, acc); next is the last pull, acc the program's state
//   entering:   (s(), a0)
//   condition:  next != null, and the condition the head wrote after it
//   body:       the element is next.0, the program's body gives acc', and the round ends by
//               pulling next.1() into the next next
//
// `next` is the last pull -- the element with the rest of the stream, or `null` -- and the body
// reads the element out of it and pulls the next one from the rest at its end, after the
// statements it wrote ran. `for ... while c` folds `c` into the condition, after the test that
// the pull has a value: the stream ending is the loop ending, and `c` is asked only while there
// is something to iterate. Nothing here is a new node kind, a new region kind or a new loop
// form: a back end sees the LOOP node it always did, and the driver the same.
node_handle_t Builder::buildStreamLoop(
    const GCT::node_ptr_t &gct, node_handle_t sequence, const std::vector<node_handle_t> &initial,
    const std::vector<Type *> &stateTypes, size_t declaredStates,
    std::vector<LoopCarriedState> &carried) {
    using camel::core::LoopKind;
    using camel::core::oper::TagIsNull;
    using camel::core::oper::TagNullValue;
    const LoopKind kind     = gct->loopKind();
    const size_t k          = declaredStates;
    const size_t stateCount = stateTypes.size();
    StreamType *stream     = tt::as_ptr<StreamType>(valueTypeOf(nodeTypeOf(sequence)));
    FunctionType *stepType = stream->stepType();
    Type *pullType         = stepType->exitType();
    Type *elementType      = stream->elemType();
    // A `for` over a stream is one consumer of it (design principles 5.4: a stream is read once on
    // each execution path), and the loop reads the stream through the data edge the call below
    // writes, so the check on the built graph sees this read like any other.

    // The names of the machine's parts. They are no names a program writes -- the names of the
    // head are the states and the element -- and the parts read the round through them.
    const std::string streamName = "$stream";
    const std::string doneName   = "$done";
    std::vector<std::string> stateNames(stateCount);
    for (size_t j = 0; j < k; ++j) {
        stateNames[j] = gct->loopStateName(j);
    }
    for (size_t j = 0; j < carried.size(); ++j) {
        stateNames[k + j] = carried[j].name;
    }

    // The state of the loop: the stream this round pulls from, whether that stream is over, then
    // the state the program wrote. The pull itself stands inside the round, after the condition:
    // every round judges the condition first and takes its element afterwards (design principles
    // 3.10), and a pull may have effects, so the round a condition refuses reads nothing.
    std::vector<Type *> machineTypes{stream, Type::Bool()};
    machineTypes.insert(machineTypes.end(), stateTypes.begin(), stateTypes.end());
    Type *machineType = static_cast<Type *>(TupleType::create(machineTypes));
    // The value the program's body gives is the next value of the states the head declares, and of
    // nothing else: the `var`s the body writes are the loop's own state, and the round's write
    // fills those (visitLoopNode, "The next state the body hands on").
    const std::vector<Type *> declaredTypes(stateTypes.begin(), stateTypes.begin() + k);
    Type *stateType = k == 0 ? nullptr
                             : (k == 1 ? declaredTypes.front()
                                       : static_cast<Type *>(TupleType::create(declaredTypes)));
    // The tables that say which port a carried `var`'s name is in the body, and what the round
    // wrote to it, are this loop's while its parts are built (visitLoopNode, LoopStateTables).
    LoopStateTables stateTables(*this);
    // ③ first cut: a stream loop's body is not the context that declared a name outside it.
    ++contextEpoch_;

    // One pull, where the round stands. The value of `T..` is that function value, so the call
    // reads the step signature and nothing is converted.
    const auto pullOf = [&](node_handle_t value, const GCT::node_ptr_t &at) {
        node_handle_t call = addCallSite(currGraph_, pullType);
        linkNodes(LinkType::With, value, call);
        registerNodeOrigin(context_, call, at, "gir.loop.pull");
        return call;
    };
    // A value on its way into the loop's state: one of the state's type as it is, a value that
    // enters it (an `int` where the state is an `int?`, design principles 3.8) converted, and
    // anything else the body's mismatch.
    const auto intoState = [&](node_handle_t value, Type *type) {
        if (value == nullptr || type == nullptr) {
            return value;
        }
        Type *valueType = valueTypeOf(nodeTypeOf(value));
        if (valueType != nullptr && type->assignableFrom(valueType)) {
            return value;
        }
        if (valueType != nullptr && entersImplicitly(type, valueType)) {
            if (node_handle_t coerced = coerceTo(value, type, gct->loopBody());
                coerced != nullptr) {
                return coerced;
            }
        }
        diags_->of(SemanticDiag::LoopBodyTypeMismatch)
            .atOrigin(gct->loopBody()->origin())
            .commit(valueType ? valueType->toString() : std::string("void"), type->toString());
        throw BuildAbortException();
    };
    // The state the next round starts from, in the order the loop's state holds it.
    const auto machineStateOf = [&](const std::vector<node_handle_t> &components) {
        std::vector<size_t> slots(components.size());
        std::iota(slots.begin(), slots.end(), size_t{0});
        const slot_t empty = camel::core::rtdata::toSlot(
            ::Tuple::create(components.size(), camel::core::mm::autoSpace()));
        node_handle_t source =
            currGraph_->view().ref(currGraph_->edit().materializeStaticValue(empty, machineType));
        node_handle_t fill = fillNodeOf(source, machineType, components);
        registerNodeOrigin(context_, fill, gct, "gir.loop.state");
        return fill;
    };
    const auto booleanConstant = [&](bool each) { return staticBool(each, gct); };

    // Entering the loop takes the stream as it is: the first pull waits for the first round, so a
    // loop whose condition refuses every round reads nothing at all.
    std::vector<node_handle_t> machineInitial{sequence, booleanConstant(false)};
    machineInitial.insert(machineInitial.end(), initial.begin(), initial.end());

    // The parts declare the pull and the states they read; the element is bound inside the body,
    // out of the pull, so that the body reads it as the name the program wrote.
    const auto refreshPorts = [&](ArmBuild &part) {
        FunctionTypeFactory params;
        std::vector<runtime::gc_node_ref_t> ids;
        for (size_t i = 0; i < part.ports.size(); ++i) {
            const std::string &name = i == 0 ? streamName : (i == 1 ? doneName : stateNames[i - 2]);
            params.addNormArg(name, nodeTypeOf(part.ports[i]), false);
            ids.push_back(nodeIdOf(part.ports[i]));
        }
        params.setExitType(Type::Void());
        part.graph->edit().setRegionPorts(part.region, ids);
        part.graph->edit().setRegionParams(part.region, params.build());
    };
    const auto declarePorts = [&](ArmBuild &part, const GCT::node_ptr_t &exec) {
        // The value each port stands for: the machine is handed the sequence, the flag that says it
        // is over and the states, in that order (`machineInitial`), and inside a round those values
        // are the round's ports. The port is recorded against what it stands for, so the value the
        // program wrote outside and the slot that carries it inside are one value (design
        // principles 3.7 C1, `noteMachinePortOrigin`).
        size_t handed  = 0;
        const auto add = [&](const std::string &name, Type *type) {
            node_handle_t port = currGraph_->addRegionPortNode(type, name);
            part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
            insertNode(name, port);
            if (handed < machineInitial.size()) {
                noteMachinePortOrigin(port, machineInitial[handed]);
            }
            ++handed;
            if (recorder_) {
                recordDeclaration(name, port, exec);
            }
            part.ports.push_back(port);
        };
        add(streamName, stream);
        add(doneName, Type::Bool());
        for (size_t j = 0; j < stateCount; ++j) {
            add(stateNames[j], stateTypes[j]);
        }
        refreshPorts(part);
    };

    arm_ptr_t condPart;
    arm_ptr_t bodyPart;
    // Each arm's next value for each state, taken where the machine's tuple is assembled: the
    // in-place rule below reads a state's next value out of it, and the tuple's first two
    // components are the round's own (the rest of the stream, and the flag that says it is over).
    std::vector<std::vector<node_handle_t>> armStateNexts;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        // The condition of the loop: where the stream is not over, the condition of the head --
        // and a `for` head wrote none, so there it is `true` and nothing is asked. A round whose
        // stream is over ends the loop without asking the head's condition again, so a condition
        // is asked once per round that has an element and once for the round that finds the end,
        // as the `while` of the array form is asked.
        //
        // The parts the condition is made of stand where the loop is: a `for` head wrote no
        // condition, so the body is what they take their position from.
        const GCT::node_ptr_t condExec =
            camel::core::loopHasCondition(kind) ? gct->loopCondition() : gct->loopBody();
        const auto conditionArms = [&]() -> node_handle_t {
            node_handle_t over = *nodeAt(doneName);
            std::vector<arm_ptr_t> arms(2);
            // The stream is over: the loop ends without asking the condition the head wrote.
            arms[0] = buildArm(condExec, [&] { return booleanConstant(false); });
            arms[1] = buildArm(condExec, [&] {
                return camel::core::loopHasCondition(kind) ? visitBodyNode(gct->loopCondition())
                                                           : booleanConstant(true);
            });
            return buildBranch(condExec, over, &arms);
        };
        condPart =
            buildArm(condExec, conditionArms, runtime::GCRegionKind::LoopCond, [&](ArmBuild &part) {
                declarePorts(part, condExec);
            });
        Type *condType = condPart->exitType();
        if (condType == nullptr || condType->code() != TypeCode::Bool) {
            diags_->of(SemanticDiag::LoopConditionNotBool)
                .atOrigin(condExec->origin())
                .commit(condType ? condType->toString() : std::string("void"));
            throw BuildAbortException();
        }
        // The body of the loop: the pull of this round -- the condition has already held, so this
        // is where the step function is called -- and then, where the pull answered an element,
        // the element, the program's body and the state of the next round.
        bodyPart = buildArm(
            gct->loopBody(),
            [&]() -> node_handle_t {
                node_handle_t pull         = pullOf(*nodeAt(streamName), gct->loopBody());
                const std::string pullTemp = bindTemporary(pull);
                node_handle_t isNull       = applyTagOperator(TagIsNull, pullTemp, gct->loopBody());
                std::vector<arm_ptr_t> arms(2);
                // The pull answered `null`: the stream is over. The program's body does not run,
                // the stream and the state stay as they are, and the round that begins after it
                // ends the loop without asking the condition again.
                arms[0] = buildArm(gct->loopBody(), [&] {
                    std::vector<node_handle_t> next{*nodeAt(streamName), booleanConstant(true)};
                    for (size_t j = 0; j < stateCount; ++j) {
                        next.push_back(*nodeAt(stateNames[j]));
                    }
                    armStateNexts.push_back(
                        std::vector<node_handle_t>(next.begin() + 2, next.end()));
                    return machineStateOf(next);
                });
                // The machine state the round ends with, when the body reaches its end (see the
                // `returned` reading below the arm).
                node_handle_t bodyState = nullptr;
                arms[1] = buildArm(gct->loopBody(), [&] {
                    // The element this round is about and the rest of the stream, taken out of
                    // the pull that has just answered.
                    node_handle_t pair = applyTagOperator(TagNullValue, pullTemp, gct->loopBody());
                    node_handle_t element = memberReadNodeOf(pair, elementType, 0, gct->loopBody());
                    registerNodeOrigin(context_, element, gct->loopBody(), "gir.loop.element");
                    insertNode(gct->loopElementName(), element);
                    if (recorder_) {
                        recordDeclaration(gct->loopElementName(), element, gct->loopBody());
                    }
                    node_handle_t rest = memberReadNodeOf(pair, stream, 1, gct->loopBody());
                    registerNodeOrigin(context_, rest, gct->loopBody(), "gir.loop.rest");

                    // What the program's body gives is the next value of the states its head
                    // declares: one state is that value, several are the tuple it gave (a
                    // construction that names its components) or a read of a component out of it
                    // (visitLoopNode, "The next state the body hands on"). The `var`s the body
                    // writes are the loop's own state and no value of the program's: the round's
                    // write is their next value, and one it did not write goes on as the port the
                    // round started from.
                    node_handle_t returned = loopStateValueOf(visitBodyNode(gct->loopBody()));
                    std::vector<node_handle_t> components(stateCount, nullptr);
                    if (k == 1) {
                        components[0] = intoState(returned, stateType);
                        if (components[0] == nullptr) {
                            diags_->of(SemanticDiag::LoopBodyTypeMismatch)
                                .atOrigin(gct->loopBody()->origin())
                                .commit(std::string("void"), stateType->toString());
                            throw BuildAbortException();
                        }
                    } else if (k > 1) {
                        bool fromFill = false;
                        if (returned != nullptr) {
                            const auto fillKind =
                                constructionKindOf(returned, nodeTypeOf(returned));
                            if (fillKind.has_value() && *fillKind == runtime::GCFillKind::Tuple) {
                                fromFill = true;
                                for (const auto &[slot, component] :
                                     constructionValuesOf(returned)) {
                                    if (slot >= k) {
                                        fromFill = false;
                                        break;
                                    }
                                    components[slot] = component;
                                }
                            }
                        }
                        if (!fromFill) {
                            components.assign(stateCount, nullptr);
                        }
                        for (size_t j = 0; j < k; ++j) {
                            if (components[j] == nullptr) {
                                if (returned == nullptr) {
                                    components[j] = *nodeAt(stateNames[j]);
                                } else {
                                    components[j] = memberReadNodeOf(
                                        returned,
                                        stateTypes[j],
                                        static_cast<uint32_t>(j),
                                        gct->loopBody());
                                    registerNodeOrigin(
                                        context_,
                                        components[j],
                                        gct->loopBody(),
                                        "gir.loop.state");
                                }
                            }
                            components[j] = intoState(components[j], stateTypes[j]);
                        }
                    }
                    for (size_t j = 0; j < carried.size(); ++j) {
                        node_handle_t written = carried[j].port;
                        if (const auto at = loopStateWrites_.find(carried[j].port);
                            at != loopStateWrites_.end()) {
                            written = at->second;
                        }
                        components[k + j] = written;
                    }
                    armStateNexts.push_back(components);
                    // The body runs after the pull it reads its element from: the pull is ordered
                    // before the value the body gave, which the components below read (the same
                    // pair the pull's edge made when the machine's state was the program's value).
                    if (k == 1) {
                        writeControlLink(pull, components[0]);
                    } else if (returned != nullptr) {
                        writeControlLink(pull, returned);
                    }
                    std::vector<node_handle_t> next{rest, booleanConstant(false)};
                    next.insert(next.end(), components.begin(), components.end());
                    bodyState = machineStateOf(next);
                    return bodyState;
                });
                // A `return` written in the body gives the arm's value, not the function's exit
                // (design principles 5.1): the value it gives is the state of the next round, so
                // the arm hands the machine's state on and not the value the `return` alone gave.
                // This is the reading the `while` form takes when it replaces its body's value
                // with the state the round ends with.
                if (arms[1]->returned && bodyState != nullptr) {
                    if (arms[1]->output != nullptr && arms[1]->output != arms[1]->value) {
                        // A `sync` body's effects are ordered by the gate around the value the
                        // `return` gave; the state the round ends with comes after them (the same
                        // reading the `while` form takes).
                        writeControlLink(arms[1]->output, bodyState);
                    }
                    arms[1]->output = bodyState;
                    arms[1]->value  = bodyState;
                    arms[1]->type   = nodeTypeOf(bodyState);
                }
                return buildBranch(gct->loopBody(), isNull, &arms);
            },
            runtime::GCRegionKind::LoopBody,
            [&](ArmBuild &part) {
                declarePorts(part, gct->loopBody());
                // The name of a carried `var` stands for this head's state while the body is
                // built: a write of it is the round's next value, not a store (visitLoopNode,
                // "The name of a carried `var` is the port the body reads and writes").
                for (size_t j = 0; j < carried.size(); ++j) {
                    const size_t at = 2 + k + j;
                    if (at >= part.ports.size()) {
                        continue;
                    }
                    carried[j].port = part.ports[at];
                    if (carried[j].asValue) {
                        ssa_.declarePort(
                            nodeScope_,
                            carried[j].name,
                            carried[j].port,
                            stateTypes[k + j]);
                    } else {
                        loopStatePorts_[part.ports[at]] = carried[j].cell;
                    }
                }
            });
    }

    // The one rule that produces `:struct/append_arr_owned` (markLoopStateInPlaceOne,
    // docs/design/arrays-memory/README.cn.md 4.3.1) reads a `while`-form body by its own port
    // layout; this loop is the same body behind the stream machine, whose ports sit two slots in
    // front of the states (the sequence and the flag that says it is over). The next values are the
    // state's component of each arm, taken where the machine assembles its tuple. Nothing about the
    // collection slot or the driver changes: only which `append` a state that this round alone
    // holds is written with.
    std::vector<node_handle_t> initialForRewrite(initial.begin(), initial.end());
    if (bodyPart != nullptr && k > 0 && !armStateNexts.empty() && !initialForRewrite.empty()) {
        const std::vector<node_handle_t> stateArms   = loopArmResultsOf(bodyPart->value);
        const std::vector<node_handle_t> stateValues = loopStateValues(bodyPart->value, stateArms);
        for (size_t j = 0; j < k && j < initialForRewrite.size(); ++j) {
            std::vector<node_handle_t> nexts;
            for (const std::vector<node_handle_t> &perArm : armStateNexts) {
                nexts.push_back(j < perArm.size() ? perArm[j] : nullptr);
            }
            const node_handle_t wasInitial = initialForRewrite[j];
            markLoopStateInPlaceOne(
                bodyPart,
                gct,
                initialForRewrite,
                j,
                nexts,
                false,
                stateValues,
                2);
            if (initialForRewrite[j] != wasInitial) {
                // The loop starts from the copy the rule made, and the port stands for that copy.
                machineInitial[2 + j] = initialForRewrite[j];
                noteMachinePortOrigin(bodyPart->ports[2 + j], initialForRewrite[j]);
            }
        }
    }
    node_handle_t loopNode = currGraph_->addRegionLoopNode(LoopKind::While, machineType);
    registerNodeOrigin(context_, loopNode, gct, "gir.loop");
    stampPermissions(loopNode);
    for (node_handle_t value : machineInitial) {
        linkNodes(LinkType::Norm, value, loopNode);
    }
    attachLoopParts(loopNode, bodyPart, condPart, gct);

    // The program sees the states its head declares, not the stream and the flag beside them, and
    // not the `var`s the body wrote, which are the loop's own state and no value of the program's
    // (visitLoopNode).
    node_handle_t loopValue = attachVisibleLoopState(loopNode, declaredTypes, 2, gct);
    // A `var` the body wrote is a state of the loop, so a read written after the loop reads the
    // state the loop hands out: the value of the LOOP's state, which is what the `let` writing's
    // destructuring is (visitLoopNode). The two forms of a loop hand their states out the same way,
    // so that neither can come to leave the value the other one leaves.
    handCarriedStatesOut(loopNode, carried, stateTypes, k, 2, gct);
    return loopValue;
}

node_handle_t Builder::visitAnnoNode(const GCT::node_ptr_t &gct) {
    ENTER("ANNO");
    GUARD(gct->size() == 1, "ANNO node should have exactly one child.");
    node_handle_t node = valueNodeOf(visit(gct->at(0)));
    LEAVE("ANNO");
    return node;
}

node_handle_t Builder::visitExitNode(const GCT::node_ptr_t &gct) {
    ENTER("EXIT");
    // A `yield` is a node of the construction tree: the generator body is built here, and the
    // machine splits the body into arms at the `yield` it finds -- and it can only find what the
    // tree holds. Exactly one machine claims such a node
    // (`buildGeneratorBody`, `builder_generator.cpp`); one that arrives here is a `yield` nobody
    // claimed, and the reading is:
    // "a `yield` reached the statement builder, so the generator machine did not claim it. Nothing
    // in the program is wrong: the machine missed a shape it builds". It is an internal error
    // all the same: a refusal is not a defect of the program, so the text never asks the
    // reader to send it.
    if (gct->exitType() != ExitType::Return) {
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(gct->origin())
            .commit(
                "a `yield` reached the translation, so no generator machine claimed it. Nothing in "
                "the program is wrong: the machine missed a shape it builds");
        throw BuildAbortException();
    }
    ExpectedValueScope expectedScope(expectedValueType_, expectedExitTypeHere());
    // `return f`: the function value of a function named here. The name itself is not a
    // value, and left in place it reached the end of compilation as a DREF node.
    node_handle_t resNode = functionValueOf(valueNodeOf(visit(gct->at(0))), gct);
    // The value a `return` hands back takes the declared return type: the return slot is a
    // position like a declaration, as `test/cases/compile/array_shape/rank_zero_slot_return.cml`
    // says in its own words, and a rank-zero return does take it. The position's type is already
    // in scope above (`expectedExitTypeHere`), but a literal whose elements are all written is a
    // finished constant by the time it is read here, so it is asked for the shape only where the
    // position states one and the value leaves it open (`compositeDataInType`); a value that
    // states more than the position does is left as it is, for the check below to speak about.
    if (const data_ptr_t written = constantOfNode(resNode); written != nullptr) {
        Type *declaredExit = expectedExitTypeHere();
        if (declaredExit != nullptr && declaredExit->code() == TypeCode::Array &&
            written->type()->code() == TypeCode::Array && !declaredExit->equals(written->type())) {
            if (const data_ptr_t built = compositeDataInType(written, declaredExit, gct->at(0));
                built != nullptr && declaredExit->equals(built->type())) {
                resNode = currGraph_->addStaticDataNode(built);
                rememberConstant(resNode, built);
                registerNodeOrigin(context_, resNode, gct, "gir.data");
            } else if (
                const auto *stated = tt::as_ptr<ArrayType>(declaredExit);
                stated != nullptr && stated->extents().size() == 1 &&
                stated->extents().front().isConstant()) {
                // A literal of another length is a length, reported with the extent it wrote and
                // the one the position states, rather than as a value that is merely less exact
                // than the return type.
                if (const auto array = std::dynamic_pointer_cast<ArrayData>(written);
                    array != nullptr && static_cast<int64_t>(array->raw().size()) !=
                                            stated->extents().front().constant()) {
                    rejectLiteralData(written, declaredExit, gct->origin(), gct->at(0));
                }
            }
        }
    }
    if (genericDrefs_.contains(resNode)) {
        // `return id` under a declared function type: that type is the function wanted.
        resNode = genericValueFor(resNode, expectedExitTypeHere(), gct->at(0));
    }
    if (isDrefNode(resNode)) {
        const auto &returned = gct->at(0);
        rejectNameWithoutValue(
            resNode,
            returned->type() == GCT::NodeKind::DREF ? returned->name()
                                                    : std::string("the returned name"),
            gct);
    }
    // A function that declares T? or T! returns its plain value boxed (see adaptExitValue).
    resNode = adaptExitValue(gct, resNode);
    // The function's own exit hands the final value of each `var` parameter back beside its
    // result (var_results.h). The result is judged against the declared one first, as the pack is
    // the signature's and not the program's.
    bool returnChecked = false;
    if (!varCells() && activeStaticBody_ == nullptr && activeRestBody_ == nullptr &&
        activeArm() == nullptr && currentBlock_ == functionBody_ &&
        !droppedGraphs_.contains(camel::runtime::toValue(currGraph_->graphId()))) {
        checkDeclaredReturn(currGraph_, nodeTypeOf(resNode), gct->origin(), gct->at(0));
        returnChecked = true;
        resNode       = packVarResults(currGraph_, resNode, gct);
    }
    node_handle_t outputAnchor = resNode;
    node_vec_t pendingCtrlInputs;
    if (auto modifier = modifierOf(resNode); modifier.has_value()) {
        pendingCtrlInputs.push_back(*modifier);
    }
    if (synced_ && lastSyncedNode_ != nullptr) {
        pendingCtrlInputs.push_back(lastSyncedNode_);
    }

    // The exit takes the value by a data edge, and the statement the chain ends with reaches it by
    // a sync edge: the value's own node is what the graph hands on, and only a value that does not
    // already read that statement needs the edge -- with it, a GATE to carry the order. A value
    // that came out of that statement (the `v` of `v = 2; v`) is ordered after it already, so it
    // takes no control edge and no GATE, and the tail `return v` and a body whose last statement
    // is `v` ask this once and build one graph (docs/design/effects/edges.cn.md 5.3).
    node_vec_t syncInputs;
    for (node_handle_t ctrlInput : pendingCtrlInputs) {
        if (!valueNeedsSyncEdge(resNode, ctrlInput)) {
            continue;
        }
        syncInputs.push_back(ctrlInput);
    }
    // The chain tail's sync edge may only sit on a value node this block alone owns
    // (docs/design/effects/edges.cn.md 5.3): a node some other block already reaches by a sync edge
    // -- the value of a body the call at this position expanded (5.7) -- is not this block's to
    // wait on, so the wait is carried by a GATE of this block's own. An unread GATE stays either
    // way: it is what keeps the edge, and the chain it ends, able to reach the graph's exit.
    if (!syncInputs.empty() &&
        (!nodeIsKind(resNode, runtime::GCNodeKind::Gate) || !syncInputsOf(resNode).empty())) {
        node_handle_t gatedValue = currGraph_->addGateNode(nodeTypeOf(resNode));
        linkNodes(LinkType::Norm, resNode, gatedValue);
        outputAnchor = gatedValue;
    }
    for (node_handle_t ctrlInput : syncInputs) {
        if (linkCheek(ctrlInput, outputAnchor) && !runtime::hasControlDependency(
                                                      *nodeTransactionOf(outputAnchor),
                                                      nodeIdOf(ctrlInput),
                                                      nodeIdOf(outputAnchor))) {
            if (ctrlInput == lastSyncedNode_) {
                // The chain's tail: the statement the chain ends with reaches the value the graph
                // hands on by a sync edge (docs/design/effects/edges.cn.md 5.3).
                writeSyncStatement(ctrlInput, outputAnchor);
            } else {
                // The `var` modifier of the returned value: it only orders -- the modifier is
                // reached by the data port that reads it, so nothing here carries "used" -- and an
                // edge that only orders is an order edge (docs/design/effects/edges.cn.md 1, 5.6;
                // design principles 3.1).
                linkNodes(LinkType::Order, ctrlInput, outputAnchor);
            }
        }
    }
    if (activeStaticBody_ != nullptr) {
        // The selected body of a `match type` has no region of its own: its `return` gives the
        // value of the match (visitTypeMatchNode), not of the function around it.
        activeStaticBody_->value    = outputAnchor;
        activeStaticBody_->returned = true;
    } else if (activeRestBody_ != nullptr) {
        // A rest function is expanded into the caller's graph, so its `return` is not the
        // caller's: it gives the value of the expanded body (inlineRestCall).
        activeRestBody_->value    = outputAnchor;
        activeRestBody_->returned = true;
    } else if (ArmBuild *arm = activeArm()) {
        // The value of the arm, not of the function.
        arm->output = outputAnchor;
        arm->value  = resNode;
        arm->type   = isVoidGraphExitType(nodeTypeOf(resNode)) ? Type::Void() : nodeTypeOf(resNode);
        arm->returned = true;
    } else if (currentBlock_ != functionBody_) {
        // A `return` written in a block that is itself a statement gives that block's value, not
        // the function's (design principles 7.3): the block hands it to whatever takes the block,
        // and the statement it is gives it to what takes that. The function's exit is written by
        // the `return` of its own body only, so a block's `return` never overwrites the value the
        // function hands on.
    } else {
        if (!returnChecked) {
            checkDeclaredReturn(currGraph_, nodeTypeOf(resNode), gct->origin(), gct->at(0));
        }
        if (!droppedGraphs_.contains(camel::runtime::toValue(currGraph_->graphId()))) {
            // The write the body leaves in a `var` parameter is used here, where the body leaves:
            // the cell is the caller's, and what the body last wrote into it is what the caller
            // finds there afterwards (design principles 3.1).
            outputAnchor = exitUsesVariableParameterWrites(currGraph_, outputAnchor);
            setGraphReturnFromResult(
                currGraph_,
                nodeIdOf(outputAnchor),
                nodeIdOf(resNode),
                nodeTypeOf(resNode));
        }
    }

    LEAVE("EXIT");
    return resNode;
}

node_handle_t Builder::visitBodyNode(const GCT::node_ptr_t &gct) {
    const bool outerSynced        = std::exchange(synced_, false);
    const node_handle_t outerLast = std::exchange(lastSyncedNode_, {});
    // The body of the region being built: a `var` declared in it is a candidate for SSA exactly
    // when every read and write of its name stays in this body (Builder::scanBodyForSsa).
    regionBodies_.push_back(gct);
    // The last statement of a body is the value the body hands on: a branch there (`if c then
    // … else …` as a function's whole body) stands in the position of that value, and so do
    // the `return`s written in its arms (design principles 5.1: an arm's `return` takes the type of
    // position the arm is at, never the declared type of the function around it). The position
    // is passed to visitExecNode, which builds that statement through the same expected-type
    // channel every other position uses.
    node_handle_t result{};
    try {
        result = visitExecNode(gct, tailPositionType());
        if (lastBlockStatement_.first != nullptr) {
            bodyValueStatement_[currentBodyKey()] = lastBlockStatement_;
        }
    } catch (...) {
        synced_         = outerSynced;
        lastSyncedNode_ = outerLast;
        regionBodies_.pop_back();
        throw;
    }
    synced_         = outerSynced;
    lastSyncedNode_ = outerLast;
    regionBodies_.pop_back();
    return result;
}

/// The append `append` writes: the table gives it a well-known id (`oper::Append`), so a
/// declaration is recognised by the id it holds (`OperatorIndex::oper`); the owned form has its own
/// (`oper::AppendOwned`).
camel::core::OperId appendArrayOper() {
    return camel::core::oper::Append;
}

node_handle_t Builder::buildCollectedLoop(
    const GCT::node_ptr_t &gct, runtime::EachJoin join, node_handle_t sequence, Type *elementType,
    Type *resultType, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
    std::vector<draft_node_ref_t> &made, const std::string &reason) {
    {
        // The EACH draft is given up before the LOOP is made. The nodes go first (they still name
        // the regions), then the regions end: a region's kind cannot change once it is made, so the
        // body region of the LOOP is a new one and this one is Dead -- what it held goes to the
        // region around it, which is where the EACH node would have stood.
        auto &draft = currGraph_->transaction().edit();
        for (draft_node_ref_t id : made) {
            if (draft.containsNode(id)) {
                draft.eraseNode(id);
            }
        }
        if (condPart != nullptr) {
            draft.retireRegion(condPart->region);
        }
        draft.retireRegion(bodyPart->region);
    }
    // The space is the repetition's own, and a range is walked as the array it stands for: the
    // EACH computes a round's element from the two bounds and the round's number (design
    // principles 4.2), and a LOOP has no such round -- it walks the elements, so it takes the
    // array the prelude's `to_array` gives, the way a sequence read in the rounds' order may.
    if (Type *spaceType = valueTypeOf(nodeTypeOf(sequence)); spaceType != nullptr &&
                                                             rangeValueType() != nullptr &&
                                                             spaceType->equals(rangeValueType())) {
        if (node_handle_t asArray = rangeArrayNode(sequence, gct); asArray != nullptr) {
            sequence = asArray;
        }
    }
    // The join decides the state the rounds hand on and the loop's value: `collect` and `keep`
    // append the round's value to the array of them, and `find`/`race` keep the round's result in a
    // `T?` the loop stops at. The join is the EACH's own answer (`eachJoinOf`), so the ordered
    // lowering gives the value the keyword names and nothing about the fallback changes it.
    const bool oneRound = runtime::eachJoinStopsWhenFound(join);
    Type *loopType      = oneRound ? static_cast<Type *>(TupleType::nullable(resultType))
                                   : static_cast<Type *>(ArrayType::create(resultType));
    // The state the rounds start from: nothing kept, or nothing found. Both are static values; a
    // collecting join's is written as an edit and read as a view (two steps, two sides), and a
    // `null` is never written through, so one constant node serves every round.
    node_handle_t initial = nullptr;
    if (oneRound) {
        const data_ptr_t nullValue = Data::null(loopType);
        initial                    = currGraph_->addStaticDataNode(nullValue);
        rememberConstant(initial, nullValue);
    } else {
        const slot_t empty = camel::core::rtdata::toSlot(
            ::Array::create(
                camel::core::mm::autoSpace(),
                tt::as_ptr<ArrayType>(loopType),
                size_t{0}));
        initial =
            currGraph_->view().ref(currGraph_->edit().materializeStaticValue(empty, loopType));
    }
    // The name of the state inside the body and the condition: a collecting join appends to it, a
    // one-round join hands it the round's result.
    const std::string stateName = oneRound ? "$hit" : "$out";
    // The round's next state is the state with the round's value appended, and -- when the rounds
    // are told apart -- only on the rounds whose condition holds: `if c then append(out, v) else
    // out` is a branch, so a round the condition drops evaluates nothing of the body. A `select`
    // would evaluate both sides and with them the element's effects, which is the one wrong answer
    // a value comparison cannot see. A one-round join hands the round's result on the same way, and
    // a round the condition drops hands on what it started with.
    node_handle_t statePort = nullptr;
    arm_ptr_t loopBody;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        const auto nextOf = [&](node_handle_t round, node_handle_t state) -> node_handle_t {
            if (oneRound) {
                // The round's value in the `T?` the loop's state is: the body stands in that
                // position (a `find`'s body is a value that may be `null`, and a plain `T` is
                // wrapped), and the round's result is the round's next state.
                return coerceTo(round, loopType, gct->eachBody());
            }
            node_handle_t appended = currGraph_->addOperNode(loopType, appendArrayOper());
            linkNodes(LinkType::Norm, state, appended);
            linkNodes(LinkType::With, round, appended);
            return appended;
        };
        loopBody = buildArm(
            gct->eachBody(),
            [&]() -> node_handle_t {
                if (gct->eachCondition() == nullptr) {
                    return nextOf(valueNodeOf(visit(gct->eachBody())), statePort);
                }
                // The condition is read once a round, before the branch: it may look at the round's
                // element and at what the body does not write.
                node_handle_t cond = valueNodeOf(visit(gct->eachCondition()));
                arm_ptr_t thenArm  = buildArm(
                    gct->eachBody(),
                    [&]() -> node_handle_t {
                        return nextOf(valueNodeOf(visit(gct->eachBody())), statePort);
                    },
                    runtime::GCRegionKind::Arm);
                // The arm the condition drops hands the state on unchanged: the round adds nothing,
                // and finds nothing.
                arm_ptr_t elseArm = buildArm(
                    gct->eachBody(),
                    [&]() -> node_handle_t { return statePort; },
                    runtime::GCRegionKind::Arm);
                std::vector<arm_ptr_t> arms{thenArm, elseArm};
                return buildBranch(gct, cond, &arms, false);
            },
            runtime::GCRegionKind::LoopBody,
            [&](ArmBuild &part) {
                const auto add = [&](const std::string &name, Type *type) -> node_handle_t {
                    node_handle_t port = currGraph_->addRegionPortNode(type, name);
                    part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
                    insertNode(name, port);
                    part.ports.push_back(port);
                    return port;
                };
                add(gct->eachElementName(), elementType);
                statePort = add(stateName, loopType);
                FunctionTypeFactory params;
                params.addNormArg(gct->eachElementName(), elementType, false);
                params.addNormArg(stateName, loopType, false);
                params.setExitType(Type::Void());
                std::vector<runtime::gc_node_ref_t> ids;
                for (node_handle_t port : part.ports) {
                    ids.push_back(nodeIdOf(port));
                }
                part.graph->edit().setRegionPorts(part.region, ids);
                part.graph->edit().setRegionParams(part.region, params.build());
            });
    }
    // A one-round join stops the rounds: no round begins once the state it starts from says one
    // has found its result (`find`), so the rounds after the hit are not started at all. The
    // condition reads the state alone -- the round's element is not a name the condition has.
    arm_ptr_t loopCond = nullptr;
    if (oneRound) {
        loopCond = buildArm(
            gct->eachBody(),
            [&]() -> node_handle_t {
                return applyTagOperator(camel::core::oper::TagIsNull, stateName, gct->eachBody());
            },
            runtime::GCRegionKind::LoopCond,
            [&](ArmBuild &part) {
                node_handle_t port = currGraph_->addRegionPortNode(loopType, stateName);
                part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
                insertNode(stateName, port);
                part.ports.push_back(port);
                FunctionTypeFactory params;
                params.addNormArg(stateName, loopType, false);
                params.setExitType(Type::Void());
                const std::vector<runtime::gc_node_ref_t> ids{nodeIdOf(port)};
                part.graph->edit().setRegionPorts(part.region, ids);
                part.graph->edit().setRegionParams(part.region, params.build());
            });
    }
    // The LOOP: the sequence it walks is the repetition's space, and its one state starts empty or
    // `null`. A one-round join's loop asks its condition before each round -- the `while` that
    // stops it at the hit.
    node_handle_t loopNode = currGraph_->addRegionLoopNode(
        oneRound ? camel::core::LoopKind::ForWhile : camel::core::LoopKind::For,
        loopType);
    registerNodeOrigin(context_, loopNode, gct, "gir.loop");
    stampPermissions(loopNode);
    // The shape changed and nothing reported it, so the graph says why: the LOOP carries the
    // criterion that stopped the EACH as `fallback.reason`. A symbol value, one per node, equal
    // values only when two such LOOPs are merged -- a fallback is not something to be granted to
    // code that did not have it, and two fallbacks of different criteria are two facts, not one.
    {
        const auto reasonKey = camel::core::attr::registerKey(
            "fallback.reason",
            camel::core::attr::KeySpec{
                .kind    = camel::core::attr::ValueKind::Symbol,
                .combine = camel::core::attr::rules::inner(),
                .merge   = camel::core::attr::rules::equalOnly()});
        const camel::core::attr::AttrSetId attrs = camel::core::attr::single(
            reasonKey,
            camel::core::attr::symbol(reason.empty() ? "unplaced" : reason));
        currGraph_->transaction().edit().setNodeAttrs(
            static_cast<runtime::gc_node_ref_t>(nodeIdOf(loopNode)),
            attrs);
    }
    linkNodes(LinkType::Norm, sequence, loopNode);
    linkNodes(LinkType::Norm, initial, loopNode);
    attachLoopParts(loopNode, loopBody, loopCond, gct);
    // One state is its own value, so the loop node is what the repetition evaluates to.
    LEAVE("LOOP");
    return loopNode;
}

bool Builder::inferLoopStateFromAppend(
    const arm_ptr_t &body, const arm_ptr_t &cond, const GCT::node_ptr_t &loop,
    std::vector<node_handle_t> &initial, std::vector<Type *> &stateTypes, size_t index,
    node_handle_t next) {
    if (next == nullptr || !nodeIsKind(next, runtime::GCNodeKind::Oper)) {
        return false;
    }
    const oper_idx_ptr_t *op = nodeGraphOf(next)->operTarget(next);
    if (op == nullptr || (*op)->oper() != appendArrayOper()) {
        return false;
    }
    const auto normIns = normInputsOf(next);
    if (normIns.size() != 1) {
        return false;
    }
    const size_t portAt = index + (camel::core::loopHasIterable(loop->loopKind()) ? 1 : 0);
    node_handle_t port  = nodeDraftOf(next)->ref(normIns.front());
    if (port == nullptr || portAt >= body->ports.size() || body->ports[portAt] != port) {
        return false;
    }
    const auto withIns = withInputsOf(next);
    if (withIns.size() != 1) {
        return false;
    }
    Type *element = nodeTypeOf(nodeDraftOf(next)->ref(withIns.front()));
    if (element == nullptr || element->code() == TypeCode::Void) {
        return false;
    }
    Type *newType = ArrayType::create(element);
    // The parts were built with the placeholder `void[]`: the append's operand, the ports it
    // reads and the empty literal all have to become the element array's type, and the call is
    // resolved again so its instance carries the element layout.
    DraftGraphBuilder *graph = currGraph_.get();
    retypeValueNode(graph, port, newType);
    retypeValueNode(graph, next, newType);
    retypeValueNode(nodeGraphOf(initial[index]), initial[index], newType);
    if (body->output != nullptr && body->output != next) {
        retypeValueNode(graph, body->output, newType);
    }
    body->type = newType;
    if (cond && index < cond->ports.size()) {
        retypeValueNode(graph, cond->ports[index], newType);
    }
    const auto group = importedOperatorGroupNamed("append");
    if (group != nullptr) {
        const std::vector<StaticArg> statics(1);
        const auto resolved = group->resolve({element}, {newType}, statics);
        if (resolved.has_value()) {
            graph->retargetOperNode(next, group, *resolved);
        }
    }
    stateTypes[index] = newType;
    return true;
}

std::vector<Type *> Builder::collectLoopAppends(
    const arm_ptr_t &body, const GCT::node_ptr_t &loop, const std::vector<Type *> &stateTypes,
    const std::vector<bool> &emptyInitial) {
    const size_t stateCount = stateTypes.size();
    if (stateCount == 0 || emptyInitial.size() != stateCount || body->returned) {
        return {};
    }
    auto &draft            = currGraph_->transaction().edit();
    node_handle_t returned = loopStateValueOf(body->value);
    if (returned == nullptr) {
        return {};
    }
    const size_t portBase = camel::core::loopHasIterable(loop->loopKind()) ? 1 : 0;
    std::vector<node_handle_t> next(stateCount, nullptr);
    if (stateCount == 1) {
        next[0] = returned;
    } else {
        if (!nodeIsKind(returned, runtime::GCNodeKind::Fill)) {
            return {};
        }
        const Type *returnType = valueTypeOf(nodeTypeOf(returned));
        if (returnType == nullptr || returnType->code() != TypeCode::Tuple) {
            return {};
        }
        const auto components = constructionValuesOf(returned);
        const auto kind       = constructionKindOf(returned, nodeTypeOf(returned));
        if (!kind.has_value() || *kind != runtime::GCFillKind::Tuple) {
            return {};
        }
        for (const auto &[slot, component] : components) {
            if (slot >= stateCount) {
                return {};
            }
            next[slot] = component;
        }
    }
    std::vector<Type *> collected;
    std::vector<node_handle_t> values;
    for (size_t j = 0; j < stateCount; ++j) {
        if (!emptyInitial[j] || next[j] == nullptr ||
            !nodeIsKind(next[j], runtime::GCNodeKind::Oper)) {
            continue;
        }
        const oper_idx_ptr_t *op = nodeGraphOf(next[j])->operTarget(next[j]);
        if (op == nullptr) {
            continue;
        }
        if ((*op)->oper() != appendArrayOper() && (*op)->oper() != camel::core::oper::AppendOwned) {
            continue;
        }
        const auto normIns = normInputsOf(next[j]);
        if (normIns.size() != 1) {
            continue;
        }
        node_handle_t port = nodeDraftOf(next[j])->ref(normIns.front());
        if (port == nullptr || portBase + j >= body->ports.size() ||
            body->ports[portBase + j] != port) {
            continue;
        }
        if (normUsersOf(port).size() + withUsersOf(port).size() != 1) {
            continue;
        }
        const auto withIns = withInputsOf(next[j]);
        if (withIns.size() != 1) {
            continue;
        }
        Type *element = nodeTypeOf(nodeDraftOf(next[j])->ref(withIns.front()));
        if (element == nullptr) {
            continue;
        }
        collected.push_back(element);
        values.push_back(nodeDraftOf(next[j])->ref(withIns.front()));
    }
    if (collected.empty()) {
        return {};
    }
    // The body's next state values, in state order, then one appended element per collection.
    // They are the values the body computed this round; reading them back through an ACCS of
    // the loop's own value would both lose the append (nothing would use it) and hand the
    // driver the state it started with.
    if (stateCount > 1) {
        for (size_t j = 0; j < stateCount; ++j) {
            if (next[j] == nullptr) {
                return {}; // a constant component the body does not give us as a value
            }
        }
    }
    std::vector<node_handle_t> components(next.begin(), next.end());
    components.insert(components.end(), values.begin(), values.end());
    std::vector<Type *> resultTypes = stateTypes;
    for (Type *element : collected) {
        resultTypes.push_back(element);
    }
    Type *resultType = TupleType::create(resultTypes);
    std::vector<size_t> slots(resultTypes.size());
    std::iota(slots.begin(), slots.end(), size_t{0});
    // The tuple is a node of the body.
    const uint32_t outerRegion = draft.insertRegion();
    draft.setInsertRegion(body->region);
    node_handle_t result = currGraph_->addFillNode(
        resultType,
        runtime::makeFillPayload(runtime::GCFillKind::Tuple, slots));
    const slot_t empty = camel::core::rtdata::toSlot(
        ::Tuple::create(resultTypes.size(), camel::core::mm::autoSpace()));
    node_handle_t source = draft.ref(draft.materializeStaticValue(empty, resultType));
    const std::array<runtime::gc_node_ref_t, 1> sourceInput{nodeIdOf(source)};
    draft.setNormInputs(nodeIdOf(result), sourceInput);
    std::vector<runtime::gc_node_ref_t> componentIds;
    for (node_handle_t component : components) {
        componentIds.push_back(nodeIdOf(component));
    }
    draft.setWithInputs(nodeIdOf(result), componentIds);
    draft.setInsertRegion(outerRegion);
    body->output = result;
    body->value  = result;
    body->type   = resultType;
    registerNodeOrigin(context_, result, loop->loopBody(), "gir.loop.collect");
    return collected;
}

void Builder::markLoopStateInPlace(
    const arm_ptr_t &body, const GCT::node_ptr_t &loop, std::vector<node_handle_t> &initial,
    const std::vector<bool> &privateInitial) {
    // The decision is per state, and only a state of these four properties is rewritten: the
    // state is an array, its first value is a literal (a Data or FILL node), its next value is
    // `state->append<v>`, and the body uses that state's port nowhere else. Anything else -- a
    // struct or tuple state, a first value that is a parameter or an array element, a body that
    // also reads the state -- keeps the copying `append`; the values are the
    // same either way, and only the allocation differs (10.5's in-place guarantee is about the
    // state's data block, not about a promise on the source).
    // A state that was split out of a struct is a component of the states the loop's parts
    // declare, so the count is the initial values', not the LOOP node's names; its first value
    // is a projection of the struct (a value the loop does not own) and is copied once.
    const size_t stateCount = initial.size();
    if (stateCount == 0) {
        return;
    }
    node_handle_t returned = loopStateValueOf(body->value);
    if (returned == nullptr) {
        return;
    }
    // The next value of each state, in state order, for each arm the body can end in: a body that
    // ends in an `if` or `match` has one result per arm, behind the JOIN that forwards the one
    // that ran, and only one arm runs, so a state each arm uses once is held once. One state
    // hands the append call back directly. Two or more return a tuple, a FILL whose With inputs
    // are the computed components and whose payload says which component each one fills; a
    // component written as a constant there (`(xs->append<7>, 0)`) has no value node and no
    // rewrite of its own.
    const std::vector<node_handle_t> arms        = loopArmResultsOf(returned);
    const std::vector<node_handle_t> stateValues = loopStateValues(body->value, arms);
    if (stateCount == 1) {
        markLoopStateInPlaceOne(
            body,
            loop,
            initial,
            0,
            arms,
            !privateInitial.empty() && privateInitial[0],
            stateValues,
            camel::core::loopHasIterable(loop->loopKind()) ? 1 : 0);
        return;
    }
    std::vector<std::vector<node_handle_t>> nexts(stateCount);
    for (node_handle_t arm : arms) {
        const Type *returnType = arm != nullptr ? valueTypeOf(nodeTypeOf(arm)) : nullptr;
        if (returnType == nullptr || returnType->code() != TypeCode::Tuple) {
            return;
        }
        const auto fillKind = constructionKindOf(arm, const_cast<Type *>(returnType));
        if (!fillKind.has_value() || *fillKind != runtime::GCFillKind::Tuple) {
            return;
        }
        std::vector<node_handle_t> next(stateCount, nullptr);
        for (const auto &[slot, component] : constructionValuesOf(arm)) {
            if (slot >= stateCount) {
                return;
            }
            next[slot] = component;
        }
        for (size_t j = 0; j < stateCount; ++j) {
            nexts[j].push_back(next[j]);
        }
    }
    for (size_t j = 0; j < stateCount; ++j) {
        markLoopStateInPlaceOne(
            body,
            loop,
            initial,
            j,
            nexts[j],
            !privateInitial.empty() && j < privateInitial.size() && privateInitial[j],
            stateValues,
            camel::core::loopHasIterable(loop->loopKind()) ? 1 : 0);
    }
}

void Builder::markLoopStateInPlaceOne(
    const arm_ptr_t &body, const GCT::node_ptr_t &loop, std::vector<node_handle_t> &initial,
    size_t index, const std::vector<node_handle_t> &nexts, bool initialIsPrivate,
    const std::vector<node_handle_t> &stateValues, size_t portBase) {
    if (nexts.empty()) {
        return;
    }
    // The first value has to be a literal: a name, a call or a projection can name an array
    // that something else also reads, and the loop is about to make its first value private.
    // A component split out of a struct state is such a projection, and it is copied
    // below because the struct it comes from is the program's, not the loop's.
    if (!initialIsPrivate && !nodeIsKind(initial[index], runtime::GCNodeKind::Data) &&
        !nodeIsKind(initial[index], runtime::GCNodeKind::Fill)) {
        return;
    }
    const Type *stateType = valueTypeOf(nodeTypeOf(initial[index]));
    if (stateType == nullptr || stateType->code() != TypeCode::Array) {
        return;
    }
    const size_t portAt = index + portBase;
    if (portAt >= body->ports.size()) {
        return;
    }
    node_handle_t port = body->ports[portAt];
    if (port == nullptr) {
        return;
    }
    // Each next value is the call `state->append<v>` on this state's parameter, or the parameter
    // itself (an arm that leaves the state as it was). The body uses the parameter nowhere else:
    // once the round returns, the value it was bound to is gone (the driver binds the round's own
    // state), so nothing can see it as it was. The arms are exclusive, so one use in each is one
    // holder.
    const oper_group_ptr_t group =
        context_->importModule("")->nativeOperatorGroup(camel::core::oper::AppendOwned);
    if (group == nullptr) {
        return;
    }
    const std::vector<StaticArg> statics(1);
    std::vector<std::pair<node_handle_t, oper_idx_ptr_t>> appends;
    for (node_handle_t next : nexts) {
        if (next == nullptr) {
            return;
        }
        if (next == port) {
            continue;
        }
        if (!nodeIsKind(next, runtime::GCNodeKind::Oper)) {
            return;
        }
        const oper_idx_ptr_t *op = nodeGraphOf(next)->operTarget(next);
        if (op == nullptr || (*op)->oper() != appendArrayOper()) {
            return;
        }
        const auto normIns = normInputsOf(next);
        if (normIns.size() != 1 || nodeDraftOf(next)->ref(normIns.front()) != port) {
            return;
        }
        // The appended value is the call's only With input; the owned form takes the same.
        const auto withIns = withInputsOf(next);
        if (withIns.size() != 1) {
            return;
        }
        Type *valueType = nodeTypeOf(nodeDraftOf(next)->ref(withIns.front()));
        if (valueType == nullptr) {
            return;
        }
        const auto owned = group->resolve({valueType}, {nodeTypeOf(port)}, statics);
        if (!owned.has_value()) {
            return;
        }
        appends.emplace_back(next, *owned);
    }
    // The count to compare against is the number of arms, not the number of values `stateValues`
    // names: the walk that list comes from adds the JOIN and the GATEs it passes to the arms' own
    // results, so a body that ends in an `if` compares against more values than a use per arm
    // produces. What the criterion is about is one holder per arm, which is what `arms` counts.
    const size_t armCount = loopArmResultsOf(body->value).size();
    if (appends.empty() || normUsersOf(port).size() + withUsersOf(port).size() > armCount) {
        return;
    }
    // Nothing else in the round may hold what the state appends to. The runtime decides the write
    // in place from the block's reference count (`block_->unique() && camelOwned()`), and that
    // count is necessary but not sufficient: a value stored into another container's slot is the
    // same array object, not a second name, so the count stays one while two places can observe
    // the write. The graph knows the users and the runtime cannot, so the decision belongs here,
    // the one place that produces `:struct/append_arr_owned`
    // (docs/design/arrays-memory/README.cn.md 4.3.1: one rule, one place, and the loop's collecting
    // slot among the conflicts).
    //
    // The append hands back the state's next value, so it may reach the state's own value and
    // nothing else. What it may reach is what assembles that value: a tuple of states, the struct
    // a split state came from, a GATE that forwards it -- the readers a walk towards the state's
    // value passes through, which is the direction `loopStateValues` names. It may also be read by
    // a computation that cannot keep it (`len(xs)`, a comparison), the answer
    // `Builder::markNonRetainingReads` uses as its condition 3. Any other reader keeps it:
    // `seen = seen->append<acc>` puts it in the loop's collecting slot, `f(acc)` hands it to a
    // call, `{ v: acc }` puts it in a field. Reading the value from the state's value *downwards*
    // instead would count the other states of the same round -- `seen`'s own append is part of the
    // tuple -- so this walks upwards from the appended value and stops at the state. The state
    // then keeps the copying `append`, and only the allocation differs (design principles 10.5
    // and 11.3).
    {
        std::vector<node_handle_t> examined;
        const auto heldByAnotherName = [&](node_handle_t value) {
            std::vector<node_handle_t> work{value};
            while (!work.empty()) {
                node_handle_t at = work.back();
                work.pop_back();
                if (at == nullptr) {
                    continue;
                }
                for (const auto &users : {normUsersOf(at), withUsersOf(at)}) {
                    for (runtime::gc_node_ref_t userId : users) {
                        node_handle_t user = nodeDraftOf(at)->ref(userId);
                        if (user == nullptr ||
                            std::ranges::find(stateValues, user) != stateValues.end() ||
                            std::ranges::find(examined, user) != examined.end()) {
                            continue; // the round's own state, or a reader already answered for
                        }
                        examined.push_back(user);
                        if (nodeIsKind(user, runtime::GCNodeKind::Gate) ||
                            nodeIsKind(user, runtime::GCNodeKind::Join) ||
                            nodeIsKind(user, runtime::GCNodeKind::Fill) ||
                            nodeIsKind(user, runtime::GCNodeKind::Accs)) {
                            work.push_back(user); // assembles the value: ask its own readers
                            continue;
                        }
                        if (!nodeKeepsItsInput(user)) {
                            continue;
                        }
                        return true;
                    }
                }
            }
            return false;
        };
        for (node_handle_t next : nexts) {
            if (next == nullptr || next == port) {
                continue; // an arm that leaves the state as it was; its uses are the appends
            }
            if (heldByAnotherName(next)) {
                return;
            }
        }
    }
    // The loop starts from a private copy of its first value. A literal is a constant of the
    // graph: the same array object on every evaluation of the loop's site, so appending to it
    // in place would edit the program's own literal. One copy per loop entry buys every round.
    const oper_group_ptr_t copyGroup =
        context_->importModule("")->nativeOperatorGroup(camel::core::oper::CopyArray);
    if (copyGroup == nullptr) {
        return;
    }
    const auto copyOp = copyGroup->resolve({}, {nodeTypeOf(initial[index])}, statics);
    if (!copyOp.has_value()) {
        return;
    }
    node_handle_t copy = currGraph_->addOperNode(*copyOp, 0);
    stampPermissions(copy);
    const size_t initialAt = index < loop->loopStateCount() ? index : 0;
    registerNodeOrigin(context_, copy, loop->loopInitial(initialAt), "gir.loop.copy");
    linkNodes(LinkType::Norm, initial[index], copy);
    initial[index] = copy;
    // The records in `appends` were selected out of the array-append group (the one that answers
    // `:struct/append_arr_owned`, fetched where the list is built); a write of one of them hands
    // that group back to the check, so the record and the arguments are read as one statement.
    const oper_group_ptr_t appendGroup =
        context_->importModule("")->nativeOperatorGroup(camel::core::oper::AppendOwned);
    if (appendGroup == nullptr) {
        return;
    }
    for (const auto &[next, owned] : appends) {
        nodeGraphOf(next)->retargetOperNode(next, appendGroup, owned);
    }
}

node_handle_t
Builder::exitUsesVariableParameterWrites(const compile_graph_ptr_t &graph, node_handle_t anchor) {
    const FunctionType *funcType = graph != nullptr ? graph->funcType() : nullptr;
    if (funcType == nullptr || anchor == nullptr) {
        return anchor;
    }
    // A `var` parameter is a cell the caller made: what the body leaves in it is what the caller
    // reads afterwards, so the write outlives the call and is a result of the function beside the
    // returned value (design principles 3.1). The write the body leaves is the one `recordWrite`
    // recorded last on the port -- the same node a read of the parameter takes as its version
    // (Builder::valueVersionOf) -- and a parameter the body never wrote has none.
    node_vec_t writers;
    const auto collect = [&](const auto &ports, const bool with) {
        const size_t count = with ? funcType->withTypesCount() : funcType->normTypesCount();
        for (size_t i = 0; i < ports.size() && i < count; ++i) {
            if (!(with ? funcType->withIsVarAt(i) : funcType->normIsVarAt(i))) {
                continue;
            }
            const node_handle_t port = graph->view().ref(ports[i]);
            if (port == nullptr) {
                continue;
            }
            if (const auto writer = modifierOf(port);
                writer.has_value() && sameGraph(*writer, graph)) {
                writers.push_back(*writer);
            }
        }
    };
    collect(graph->view().withPorts(), true);
    collect(graph->view().normPorts(), false);
    if (writers.empty()) {
        return anchor;
    }
    // What the exit already uses, reached back the way the run time lays the graph out: data ports,
    // sync edges and the control edges it waits on. Inside a `sync` block the chain carries the
    // write to the exit already, so nothing is added there and the two bodies build one shape --
    // the same `:op/assn_l` node, used by the same exit, whether the write is written in a block or
    // not.
    const auto *draft = nodeDraftOf(anchor);
    std::set<draft_node_ref_t> reached{nodeIdOf(anchor)};
    std::vector<draft_node_ref_t> work{nodeIdOf(anchor)};
    while (!work.empty()) {
        const draft_node_ref_t id = work.back();
        work.pop_back();
        for (const auto inputs :
             {draft->normInputsOf(id), draft->withInputsOf(id), draft->ctrlInputsOf(id)}) {
            for (const draft_node_ref_t input : inputs) {
                if (reached.insert(input).second) {
                    work.push_back(input);
                }
            }
        }
        for (const draft_node_ref_t input : draft->syncInputsOf(id)) {
            if (reached.insert(input).second) {
                work.push_back(input);
            }
        }
    }
    node_handle_t gate = nullptr;
    for (node_handle_t writer : writers) {
        if (reached.contains(nodeIdOf(writer))) {
            continue;
        }
        if (gate == nullptr) {
            if (nodeIsKind(anchor, runtime::GCNodeKind::Gate)) {
                // The exit's own GATE, made for the chain tail: the wait goes on it.
                gate = anchor;
            } else {
                gate = graph->addGateNode(nodeTypeOf(anchor));
                linkNodes(LinkType::Norm, anchor, gate);
            }
        }
        if (linkCheek(writer, gate) && !runtime::hasControlDependency(
                                           *nodeTransactionOf(gate),
                                           nodeIdOf(writer),
                                           nodeIdOf(gate))) {
            // The control edge is what makes the write run where the value it wrote has no reader
            // of its own in the body (docs/design/effects/edges.cn.md 1; design principles 3.5,
            // F3): the exit waits on it, and the wait is why it runs at all.
            writeControlLink(writer, gate);
        }
    }
    return gate != nullptr ? gate : anchor;
}

void Builder::setBodyResult(const compile_graph_ptr_t &graph, node_handle_t result) {
    if (graph->view().exitNode() != runtime::kInvalidNodeRef) {
        return;
    }
    // A function with `var` parameters hands their final values back beside its result
    // (var_results.h): what it returns is the pack, and the wait of the block's GATE moves onto the
    // GATE that hands the pack on.
    const bool packs = !varCells() && !camel::compile::varParamTypesOf(graph->funcType()).empty();
    if (result == nullptr) {
        result = graph->addStaticDataNode(Data::null());
        if (packs) {
            node_handle_t packed = packVarResults(graph, nullptr, nullptr);
            setGraphReturnFromResult(graph, nodeIdOf(packed), nodeIdOf(packed), nodeTypeOf(packed));
            return;
        }
        node_handle_t anchor = exitUsesVariableParameterWrites(graph, result);
        setGraphReturnFromResult(graph, nodeIdOf(anchor), nodeIdOf(result), Type::Void());
        return;
    }
    // The graph returns what the GATE a sync block ends with forwards, not the GATE itself.
    node_handle_t value = behindSyncGate(result);
    checkDeclaredReturn(graph, nodeTypeOf(value), 0);
    if (packs) {
        node_handle_t packed = packVarResults(graph, value, nullptr);
        node_handle_t anchor = packed;
        if (result != value) {
            anchor = graph->addGateNode(nodeTypeOf(packed));
            linkNodes(LinkType::Norm, packed, anchor);
            writeSyncStatement(result, anchor);
        }
        setGraphReturnFromResult(graph, nodeIdOf(anchor), nodeIdOf(packed), nodeTypeOf(packed));
        return;
    }
    setGraphReturnFromResult(
        graph,
        nodeIdOf(exitUsesVariableParameterWrites(graph, result)),
        nodeIdOf(value),
        nodeTypeOf(value));
}

} // namespace camel::compile::gir
