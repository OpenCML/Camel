// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Control flow: branches, the arms of a match, loops, and the exit each of them gives.
 */

#include "../typecheck/loop_types.h"
#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context.h"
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
#include "camel/runtime/core_facts.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/loop.h"
#include "camel/runtime/node_operator.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/other.h"

#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/diagnostics/messages/syntax.h"
#include "camel/core/operator_table.h"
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

/// A `var` a loop's body writes: the state the loop carries for it (design principles 3.5).
struct LoopCarriedState {
    /// The value the loop starts from: the `var` as it stands where the loop is written.
    node_handle_t start = nullptr;
    std::string name;
    /// The body's port for the state, once the body's region declares it.
    node_handle_t port = nullptr;
};

/// The table a loop keeps for the `var`s its body writes, saved when the loop starts and put
/// back when it is built: a loop written in a body of its own has its own. A record this loop
/// wrote on an enclosing head's port is that head's next value, not this loop's -- the port
/// outlives this loop -- so it goes back with the value the body wrote.
class Builder::LoopStateTables {
  public:
    explicit LoopStateTables(Builder &self) : self_(self), outerWrites_(self.loopStateWrites_) {
        for (const node_handle_t port : self.ssa_.portsInScope(self.nodeScope_)) {
            enclosing_.insert(port);
        }
    }
    ~LoopStateTables() {
        for (const auto &entry : self_.loopStateWrites_) {
            if (!enclosing_.contains(entry.first)) {
                continue;
            }
            outerWrites_[entry.first] = entry.second;
        }
        self_.loopStateWrites_ = std::move(outerWrites_);
    }
    LoopStateTables(const LoopStateTables &)            = delete;
    LoopStateTables &operator=(const LoopStateTables &) = delete;

  private:
    Builder &self_;
    std::unordered_map<node_handle_t, node_handle_t> outerWrites_;
    std::unordered_set<node_handle_t> enclosing_;
};

/// The one place the written form of a repetition is mapped to the way its rounds join: `each`
/// and the bracket comprehension collect by position (or keep, when a condition tells the
/// rounds apart).
struct EachCombiner {
    runtime::EachJoin join;
};

/// One part of the state a loop's struct state was split into (design principles 3.5): a leaf
/// is a state of the loop, and an aggregate is rebuilt from its children where a round's value
/// is one struct. `steps` are the part's indices from the state the loop declared, which is the
/// path the graph and the diagnostics name it by; `bodyNodes`/`condNodes` are the reads of the
/// old state this part replaces; `component` is a leaf's position among the loop's states.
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

node_handle_t
Builder::castNodeTo(node_handle_t value, Type *target, const GCT::node_ptr_t &origin) {
    // 装入不是转换 (design principles 7.1): the step the compiler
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
    // its `from` clause, which is a defect of the build), a type not known yet (neither the
    // holder's nor the program's), and a pair the operator's own rule refuses -- which the relation
    // above has already refused, so reaching it here means the declaration and the relation
    // disagree and that is the compiler's defect, not the program's.
    const oper_group_ptr_t group = builtinOperatorGroupNamed("enter");
    if (group == nullptr) {
        diags_->of(InternalDiag::UnknownInternalError)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                "the built-in operator 'enter' has no group: the prelude's declaration of "
                "'std:op/enter' did not load");
        throw BuildAbortException();
    }
    if (source == nullptr || target == nullptr) {
        diags_->of(SemanticDiag::OperatorSignatureUnresolved)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                camel::core::kEnterOperatorUri,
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
    // which only a prelude missing its `from` declaration produces and is a defect of the build;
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
                "the built-in operator 'cast' has no group: the prelude's declaration of "
                "'std:op/cast' did not load");
        throw BuildAbortException();
    }
    if (source == nullptr || target == nullptr) {
        diags_->of(SemanticDiag::OperatorSignatureUnresolved)
            .atOrigin(origin != nullptr ? origin->origin() : camel::source::kInvalidOriginId)
            .commit(
                camel::core::kCastOperatorUri,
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
    // The check the compiler makes where a shape is not in the type (design principles 7.4). A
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
    // states `panic` (`src/kernel/builtin/executors/builtin_semantics.cpp`), so a pass that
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

node_handle_t Builder::fillNodeOf(
    node_handle_t tmpl, Type *type, const std::vector<node_handle_t> &values,
    const std::vector<runtime::gc_slot_idx_t> &slots) {
    // The fill this builds is generated from a template, not a construction point the program
    // wrote: there is no GCT node here to derive an origin from, so nothing is registered. A caller
    // that has one registers the label of its own construction after this returns (`gir.pick.case`,
    // `gir.static.tuple.fill`). The name `gir.fill` is not kept: a call that records nothing reads
    // as a source that can be looked up, and there is none. `fill::<T, ...F>(template: T,
    // ...fields: ...F): T` says a construction is about the type it makes and the values it is made
    // of: the template comes first as an ordinary operand and the values follow it in the order the
    // target lays its components out, which is the order the call is built with. Nothing here
    // configures the call -- `with` is what says which function this is -- so the whole call is
    // ordinary parameters, and the two facts of the payload are carried by the call: the type (the
    // result and the first type argument) and the order (the operand order). The values' types are
    // the written `...F`, so the call is resolved with the list it is linked with. The components
    // the values fill, when they are not `0 .. n-1`: one `int` constant per value, the call's
    // `with` arguments (`fill::<(int, int)><1, 0>(...)` in the prelude).
    bool inOrder = true;
    for (size_t i = 0; i < slots.size(); ++i) {
        inOrder = inOrder && slots[i] == static_cast<runtime::gc_slot_idx_t>(i);
    }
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
            const std::vector<Type *> withTypes(inOrder ? 0 : values.size(), Type::Int64());
            const auto op = group->resolveForCall(types, type, withTypes, types, statics);
            if (op.has_value()) {
                node_handle_t node = currGraph_->addOperNode(*op, 0);
                stampPermissions(node);
                linkNodes(LinkType::Norm, tmpl, node);
                for (node_handle_t value : values) {
                    linkNodes(LinkType::Norm, value, node);
                }
                if (!inOrder) {
                    for (const runtime::gc_slot_idx_t slot : slots) {
                        const data_ptr_t place = tt::as_shared<Data>(
                            std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(slot)));
                        node_handle_t placeNode = currGraph_->addStaticDataNode(place);
                        rememberConstant(placeNode, place);
                        linkNodes(LinkType::With, placeNode, node);
                    }
                }
                return node;
            }
        }
    }
    // No declaration answered: the call is written by the operator alone, and it is the same
    // construction.
    node_handle_t fillNode = currGraph_->addConstruction(
        type,
        tmpl,
        values,
        inOrder ? std::vector<runtime::gc_slot_idx_t>{} : slots);
    stampPermissions(fillNode);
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
    // No declaration answered: the read is written by the operator alone, and it is the same read.
    node_handle_t accsNode = currGraph_->addMemberReadNode(target, at);
    stampPermissions(accsNode);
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
    node_handle_t accsNode = currGraph_->addMemberReadNode(target, key);
    stampPermissions(accsNode);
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
        if (preserveWaits && !syncInputsOf(node).empty()) {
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

/// The results of the arms a loop body ends in: the value itself, or, behind a merge (an `if` or a
/// `match`), the result of each arm, looking through the JOINs of an `else if` chain.
std::vector<node_handle_t> loopArmResultsOf(node_handle_t node) {
    node = loopStateValueOf(node, false);
    if (node == nullptr || !nodeIsKind(node, runtime::GCNodeKind::Pick)) {
        return {node};
    }
    std::vector<node_handle_t> arms;
    // The arms' values follow the selector.
    const auto branchInputs = normInputsOf(node);
    for (const runtime::gc_node_ref_t input : branchInputs.subspan(1)) {
        const std::vector<node_handle_t> inner = loopArmResultsOf(nodeDraftOf(node)->ref(input));
        arms.insert(arms.end(), inner.begin(), inner.end());
    }
    return arms;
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

/// A state initialised by the empty array literal and nothing else: the collection seed the loop
/// may fill in place and hand out as its value.
bool isEmptyArrayLiteral(node_handle_t node) {
    if (!isConstruction(node) && !nodeIsKind(node, runtime::GCNodeKind::Data)) {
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
    // struct layout does not move a field (design principles 7.2). Both are looked through, so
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
/// `with.size() == 1`). The value operand is the ordinary one, which is what tells the caller the
/// read is of the value it asked about.
std::optional<size_t> accessedPartOf(node_handle_t node, const Type *type) {
    if (type == nullptr || node == nullptr) {
        return std::nullopt;
    }
    const bool structType = type->code() == TypeCode::Struct;
    const bool tupleType  = type->code() == TypeCode::Tuple;
    if (!structType && !tupleType) {
        return std::nullopt;
    }
    // The member read is the operator's shape (`OperShape::Access`, camel/runtime/oper_shape.h),
    // and which of the two reads it is says itself: `:op/access_key` names a field and
    // `:op/access` a place. `memberReadOf` answers it from the node's operands -- the value as the
    // ordinary operand, the member as the `with` constant -- whether the builder resolved the
    // declaration for the call or a pass wrote the call by operator alone.
    const auto member = camel::runtime::memberReadOf(*nodeDraftOf(node), nodeIdOf(node));
    if (!member.has_value()) {
        return std::nullopt;
    }
    // The aggregate and the member are two statements of one read: a struct's members are named, a
    // tuple's are placed. A pair that disagrees is no read this helper can name.
    if ((member->kind == runtime::MemberKind::StructKey) != structType) {
        return std::nullopt;
    }
    size_t index = 0;
    if (structType) {
        const auto field = tt::as_ptr<const StructType>(type)->findField(member->key);
        if (!field.has_value()) {
            return std::nullopt;
        }
        index = *field;
    } else {
        if (static_cast<uint64_t>(member->place) >= tt::as_ptr<const TupleType>(type)->size()) {
            return std::nullopt;
        }
        index = member->place;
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
    node_handle_t output = arm->output;
    if (exitType != nullptr && exitType->code() == TypeCode::Void &&
        !isVoidGraphExitType(nodeTypeOf(output))) {
        // The checking stage recorded the arm's block as giving nothing, though its tail built a
        // value (a write hands on the value it wrote): what enters the join is a `void` (the
        // null constant) that waits for the tail node, so the write and what it read stay
        // reached from the arm.
        node_handle_t none = currGraph_->addStaticDataNode(Data::null());
        node_handle_t wait = currGraph_->addGateNode(Type::Void());
        linkNodes(LinkType::Norm, none, wait);
        linkNodes(LinkType::Sync, output, wait);
        output = wait;
    }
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
    if (normInputsOf(coerced).empty() && !syncInputsOf(output).empty()) {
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
        camel::core::rtdata::toSlot(::Tuple::create(count, staticValueAllocator(currGraph_)));
    node_handle_t source = draft.ref(draft.materializeStaticValue(empty, tupleType));
    node_handle_t filled = fillNodeOf(source, tupleType, components);
    draft.setInsertRegion(outerRegion);
    registerNodeOrigin(context_, filled, origin, "gir.pick.case");
    return filled;
}

bool Builder::branchTakesNoValue(const GCT::node_ptr_t &gct) const {
    // A `return` in a function declared `: void`, and the tail of such a body, stand in a
    // position whose type is `void`: nothing takes what the branch gives there (design
    // principles 4.1).
    if (expectedValueType_ != nullptr && expectedValueType_->code() == TypeCode::Void) {
        return true;
    }
    // A branch written as a statement is the statement whose value the block drops
    // (visitExecNode): the same position.
    return gct != nullptr && unusedStatement_ == gct;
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
    return funcType->exitType();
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
    return funcType->exitType();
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
        // (design principles 7.1, docs/reference/statements.cn.md 5).
        return expectedValueType_;
    }
    return declaredExitTypeHere();
}

node_handle_t Builder::adaptExitValue(const GCT::node_ptr_t &gct, node_handle_t value) {
    Type *declared  = declaredExitTypeHere();
    Type *valueType = valueTypeOf(nodeTypeOf(value));
    if (valueType != nullptr && valueType->equals(errorType())) {
        // An error value handed out by a function that declares a `T!` is that type's failed
        // arm (design principles 3.6): `return error('DivByZero', '...')` fails with that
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
    // `return v` under a declared `T?` / `T!` puts `v` into that form (design principles 3.7;
    // coerceTo): it is the position a value enters by itself, and an error value written there
    // becomes the failed arm of that `T!`. The declared type is also the name the value is used
    // as: an unnamed
    // struct value in a declared named type is given that type here (a CAST that moves
    // nothing, or a copy when the fields are written in another order; design principles
    // 7.1, 7.2), so a named type is never erased to its shape. Applying the position's type
    // unless the value already has it is the same rule checkValue applies everywhere else;
    // a value that fits neither way is left alone for checkDeclaredReturn to report. In a
    // branch arm the position is the arm's (design principles 7.1: a `return` there is not the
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
    arm->bodyNode              = exec;
    if (context_ && context_->sourceContext()) {
        const auto origin = deriveGirOrigin(
            context_,
            exec,
            camel::source::OriginKind::Graph,
            kind == runtime::GCRegionKind::Arm ? "gir.pick.case.graph" : "gir.loop.graph",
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
    // A body given by the caller is a body of its own like any other (see visitBodyNode). The
    // block's chain starts empty here too: the ports a body declares are built before its body
    // is, and a statement built there is the region's first, not a continuation of the one the
    // enclosing block stopped at -- a sync edge from that one would join two blocks.
    const bool outerSynced        = synced_;
    const node_handle_t outerLast = lastSyncedNode_;
    synced_                       = false;
    lastSyncedNode_               = {};
    const auto finish             = [&] {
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

void Builder::setArmResult(ArmBuild &arm, node_handle_t result, Type *recordedType) {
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
    // The arm's value is the value its block gives, as the checking stage recorded it. The node
    // the tail built stays the arm's output (its effects are anchored there); a block recorded as
    // giving nothing therefore hands on no value, even when that node is an assignment's name.
    if (recordedType == nullptr) {
        recordedType = arm.recordedBlockType;
    }
    // Only a block the checking stage recorded as giving nothing (a tail assignment, a position
    // that takes no value) wins over the node the tail built; a block it left unrecorded -- one
    // that ends in a `return` -- hands on the value its node has.
    arm.type = recordedType != nullptr && isVoidGraphExitType(recordedType) ? Type::Void()
                                                                            : nodeTypeOf(value);
}

node_handle_t Builder::visitTaggedPickNode(const GCT::node_ptr_t &gct) {
    using Kind         = GCT::BranchKind;
    const Kind kind    = gct->branchKind();
    const bool onNull  = kind == Kind::NullThen;
    const char *symbol = onNull ? "??" : "!!";

    // The left side is a `T?` (`T!`) as the name it is, and the right side is a `T` or the
    // same `T?` (design principles 3.7): neither is in the position the whole expression
    // stands at, so neither takes that position's type. The position's type applies to the
    // branch's value once, where the branch stands (`checkValue`); leaking it down here gave
    // the subject's arms a `float?` and the right side the form of the whole result.
    node_handle_t subject = nullptr;
    {
        ExpectedValueScope subjectScope(expectedValueType_, nullptr);
        subject = valueNodeOf(visit(gct->at(0)));
    }
    // `a ?? d` where `a` cannot be null is allowed, with a warning (design principles 3.7): a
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
    // Design principles 3.7: the right-hand side is a `T`, and the result is a `T`; or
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

// `x!` (design principles 3.6): the value out of `x`, and the failure it carries becomes a fault.
// It is the same structure as `x !! fail(...)`: a branch on the tag of `x`, whose arm taken when
// the value is null (has failed) raises the fault, and whose other arm is the value taken out. The
// mark does not say which tag it takes apart -- the type of `x` does -- so both arms are made here:
// a `T?` whose `null` becomes the fault `NullValue`, a `T!` whose error becomes a fault with that
// error's own kind and message. The report is located at the `!`, where the program said the take
// has to succeed.
node_handle_t Builder::visitUnwrapPickNode(const GCT::node_ptr_t &gct) {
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
            // `null` becomes the fault `NullValue` (design principles 3.6). The kind says what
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
        // `!` it stands at (design principles 3.6).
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
        // where the error was made beside the `!` it stands at (design principles 3.6).
        *call << make(tree_->makeDRef(bindTemporary(location)));
    }
    recordMadeCallOperator(call, internalOperatorGroup(camel::core::constructedOperators().fail));
    return visitLinkNode(call);
}

// `x -> f` where `x` is a `T?` or a `T!` and no overload of `f` takes it as it is (design
// principles 3.6): a branch on the tag of `x`. The arm taken when `x` is null (has failed) hands it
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
        // The side that did not open is named with a binding, the way the value's side above names
        // both of its spellings: the word `error` is the keyword that takes that side (design
        // principles 3.7), and the name after it is what the arm reads the failure under. A
        // `T?`'s side binds nothing, so it is named as written.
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
            caseStep.bind = [&, caseNode, onTagged, caseType] {
                if (onTagged) {
                    // `case error` matches the error and binds nothing; the name is bound only
                    // where the pattern wrote one (`case error e`).
                    if (type->isFallible() && !caseNode->binding().empty()) {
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
        // `case error` matches the error and binds nothing; the name is bound only where the
        // pattern wrote one (`case error e`).
        if (type->isFallible() && !taggedCase->binding().empty()) {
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
    return expr->type() == GCT::NodeKind::PICK && expr->branchKind() == kind;
}

/// The right side of the `&&` / `||` branch `pick` (see GCT::BranchKind for its layout).
GCT::node_ptr_t rightSideOf(const GCT::node_ptr_t &pick) {
    const bool isAnd = pick->branchKind() == GCT::BranchKind::LogicalAnd;
    return pick->at(isAnd ? 1 : 2)->at(0)->at(0);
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
    if (!camel::core::isEqualityOperatorGroup(op) && !camel::core::isInequalityOperatorGroup(op)) {
        return std::nullopt;
    }
    const bool nullFirst     = isNullLiteral(expr->at(1));
    const auto &subject      = expr->at(nullFirst ? 2 : 1);
    const auto &comparedWith = expr->at(nullFirst ? 1 : 2);
    if (!isNullLiteral(comparedWith) || subject->type() != GCT::NodeKind::DREF) {
        return std::nullopt;
    }
    return NullTest{
        subject->name(),
        expr,
        subject,
        camel::core::isInequalityOperatorGroup(op),
        true};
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
        expr->at(0)->type() == GCT::NodeKind::DREF &&
        camel::core::isNegationOperatorGroup(expr->at(0)->name())) {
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
/// (design principles 3.7).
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

node_handle_t Builder::buildNullTest(
    const GCT::node_ptr_t &gct, const std::vector<Argument> &normInputs,
    const type_vec_t &normInputTypes) {
    if (gct == nullptr || normInputs.size() != 2 || normInputTypes.size() != normInputs.size()) {
        return nullptr;
    }
    // The checker's record names the tag test and the side the written operator negates it on
    // (design principles 3.8); a call whose record is another selection is not this test.
    const GCT::TypedTree::TypedNode *groupTyped = typedRecordOf(gct);
    if (groupTyped == nullptr || groupTyped->resolution == nullptr ||
        groupTyped->resolution->status != GCT::TypedTree::ResolutionRecord::Status::Selected ||
        groupTyped->selected.kind != GCT::TypedTree::SelectedDecl::Kind::Rule ||
        groupTyped->selected.resolvedOperator.oper != camel::core::oper::TagIsNull ||
        groupTyped->selected.resolvedOperator.group != nullptr) {
        return nullptr;
    }
    const bool nullFirst = isNullLiteral(normInputs[0].expr);
    if (nullFirst == isNullLiteral(normInputs[1].expr)) {
        return nullptr; // no `null` written, or two
    }
    const size_t subject = nullFirst ? 1 : 0;
    Type *subjectType    = valueTypeOf(normInputTypes[subject]);
    if (subjectType == nullptr || subjectType->code() == TypeCode::Void) {
        return nullptr;
    }
    const bool negated = groupTyped->selected.resolvedOperator.negated;
    if (asNullable(subjectType) == nullptr) {
        // A value whose type is never null (`5`, an `int`, a name already narrowed to a `T`):
        // the test is allowed and its result is fixed, which is worth a warning (design
        // principles 3.7). The value itself is not needed, so nothing evaluates it. `null`
        // itself (type `void`) is left to the comparison of two `null`s, which is refused.
        const auto &written   = normInputs[subject].expr;
        const std::string who = written->type() == GCT::NodeKind::DREF
                                    ? std::format("'{}'", written->name())
                                    : std::string("This value");
        diags_->of(SemanticDiag::NullTestNeverNull)
            .atOrigin(gct->origin())
            .commit(who, subjectType->toString(), negated ? "true" : "false");
        const GCT::node_ptr_t literal =
            tree_->makeData(tt::as_shared<Data>(std::make_shared<BoolData>(negated)));
        literal->setOrigin(gct->origin());
        return visitDataNode(literal);
    }
    node_handle_t isNull = applyTagOperator(
        camel::core::oper::TagIsNull,
        bindTemporary(normInputs[subject].node),
        gct);
    return negated
               ? applyTagOperator(camel::core::negationOperatorGroup(), bindTemporary(isNull), gct)
               : isNull;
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
    // Design principles 3.7: the construct is still allowed on a left side that cannot be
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
    // The type stage records the reopened form of the subject: `T?` for a value it knows cannot
    // be null, for `??` and for a `match` on a name an enclosing null test narrowed.
    Type *reopenedType = TupleType::nullable(type);
    if (const gct::TypedTree::TypedNode *typed = typedRecordOf(at);
        typed != nullptr && typed->narrowing.has_value() && typed->narrowing->reopened != nullptr) {
        reopenedType = typed->narrowing->reopened;
    }
    node_handle_t reopened = coerceTo(subject, reopenedType, at);
    GUARD(reopened != nullptr, "A value always enters the nullable form of its own type.");
    return reopened;
}

node_handle_t Builder::visitConditionPickNode(const GCT::node_ptr_t &gct) {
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

    // `&&` and `||` are branches (design principles 6.2), but their operands are not in the
    // position the whole expression stands at: the condition and both sides are `bool`
    // whatever that position wants. The position's type applies to the branch's value once,
    // where the branch stands (`checkValue`); leaking it down here made a `bool?` operand out
    // of the literal `false` in `let o: bool? = true || false`.
    Type *const operandType = logical ? Type::Bool() : expectedValueType_;
    ExpectedValueScope operandScope(expectedValueType_, operandType);

    // Narrowing (design principles 3.7). In the arm of `if x != null then A else B`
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
        const bool mutableName = ssa_.find(nodeScope_, test.name) != nullptr;
        // A name a closure captured is not a variable any more once the capture is by value
        // (design principles 3.5): the port is the value the name had where the closure was made,
        // and a write of the name elsewhere binds another value without reaching the port, so
        // nothing can rewrite what the closure holds between the test and the use. Narrowing it is
        // therefore sound -- BENIGN on purpose: the arm is kept, and the message below is the one a
        // `var` that really can be rewritten still gets. `ok_narrowing_a_captured_nullable_var`
        // pins it.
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
    // An `if` without `else` has no value (design principles 4.1; see buildBranch).
    const bool valueless = !logical && elseArm.exec->size() == 0;
    return buildBranch(gct, condNode, &arms, valueless);
}

node_handle_t Builder::visitPickNode(const GCT::node_ptr_t &gct) {
    ENTER("PICK");
    const auto kind = gct->branchKind();
    if (kind == GCT::BranchKind::NullThen || kind == GCT::BranchKind::ErrorThen) {
        node_handle_t node = visitTaggedPickNode(gct);
        LEAVE("PICK");
        return node;
    }
    if (kind == GCT::BranchKind::Unwrap) {
        node_handle_t node = visitUnwrapPickNode(gct);
        LEAVE("PICK");
        return node;
    }
    // `&&`, `||`, and an `if` whose condition compares names with `null` (design principles
    // 3.7). Any other `if`, and every `match`, is built below.
    if (node_handle_t node = visitConditionPickNode(gct)) {
        LEAVE("PICK");
        return node;
    }
    // The condition of an `if` is a `bool` (design principles 4.1), and the value a `match`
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
    // visitTaggedPickNode).
    if (asTagged(valueTypeOf(nodeTypeOf(condNode))) == nullptr && isNarrowedName(gct->at(0))) {
        // `match x { case null => ...  case v => ... }` where an `if` around it already
        // narrowed `x` to a `T` (design principles 3.7): allowed, with a warning. A match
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
                // principles 3.7): over any other type there is no mark to take apart.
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
    LEAVE("PICK");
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
    // Design principles 4.1: a `match` must have a default case, and the compiler adds no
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
    // (design principles 6.2: `a && b` is `if a then b else false`).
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
    // `f32` compares it with 3.0 (design principles 7.1) exactly as the branch that dispatches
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
            // The comparison is the compiler's node, but what it compares is written: the subject
            // and the case value, after the conversion the branch gives a case value of another
            // type. Their types name the `==` rule, which is asked here and carried by the call.
            const type_vec_t compareTypes{subjectType, converted ? subjectType : caseType};
            caseStep.condition = applyInternalOperator(
                camel::core::equalityOperatorGroup(),
                nullptr,
                {tree_->makeDRef(name), operand},
                caseNode,
                &compareTypes);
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
    // The branch is one node: it owns the arms, its inputs are the selector, the values the cases
    // compare with and the value each arm gives, and its value is the value of the arm taken. It
    // is typed from the arms as they are added (`joinType`), and written once all of them are.
    node_handle_t pickNode = currGraph_->addPickNode(nullptr, 0);
    node_handle_t joinNode = pickNode; // the node that carries the branch's value
    registerNodeOrigin(
        context_,
        pickNode,
        gct,
        "gir.pick",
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
    // value the block drops. One rule (design principles 4.1):
    // the arms' effects happen, no value is joined,
    // and what the arms give is dropped. It is known before the arms are added, and an `if` that
    // does write an `else` does not undo it.
    const bool joinsNoValue = dropsArmValues || branchTakesNoValue(gct);

    linkNodes(LinkType::Norm, condNode, pickNode);
    std::vector<arm_ptr_t> armList;

    // Makes `arm` the next arm of the branch.
    const auto addArm = [&](const arm_ptr_t &arm) {
        const BodyKey key{true, nullptr, arm->bodyId};
        if (dropsArmValues) {
            // The arm of an `if` without `else` gives a value nothing takes.
            rejectDiscardedValue(key);
        }
        bodyValueStatement_.erase(key);
        armList.push_back(arm);
        Type *exitType = arm->exitType();

        if (absentElse || joinsNoValue) {
            // Design principles 4.1: an `if` without `else` has no value, and neither has a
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
            // enter the form of the other (design principles 3.7): `if c then 1 else null`
            // is an `int?`, `if c then v else failed` a `T!`. The arm that is not of the
            // joined type gets the CAST at its exit once the type is known (below).
            Type *unified = joinTypes(joinType, exitType);
            // An arm that gives no value (`void`: a write, a call of a function that returns
            // nothing, or the literal `null`) gives the null of the branch's position. Where the
            // branch stands at a value-taking position `P` and the null enters `P` (`T?`, and
            // `T?!`, whose null is the successful fallible holding null), the other arm's value
            // already stands at `P`, and the branch is `P` itself: joining with `void` gives
            // `P?` (design principles 4.1), which for `T?!` would be `T?!?`, a type the position
            // does not take. `if n > 5 then null else n` at `int?!` is `int?!`; `maybe(3)!` then
            // strips `!` and gives `int?`, with no `?` added by the join. A branch that stands at
            // no position keeps the join with `void`, `T?`.
            if (unified != nullptr &&
                (joinType->code() == TypeCode::Void || exitType->code() == TypeCode::Void)) {
                Type *none  = joinType->code() == TypeCode::Void ? joinType : exitType;
                Type *value = joinType->code() == TypeCode::Void ? exitType : joinType;
                if (value->code() != TypeCode::Void && expectedValueType_ != nullptr &&
                    expectedValueType_->code() != TypeCode::Void &&
                    entersImplicitly(expectedValueType_, value) &&
                    entersImplicitly(expectedValueType_, none)) {
                    unified = expectedValueType_;
                }
            }
            if (unified != nullptr && unified != joinType) {
                joinType = unified;
                setNodeType(joinNode, joinType);
            }
            if (unified == nullptr) {
                // Two arrays whose element types do not unify have no common type either, and the
                // element type of a value is part of its type (design principles 7.1): the join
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
                // An `if`: the condition is a bool (docs/reference/statements.cn.md 4.1: no
                // truth-value conversion). Anything else was compared bit for bit with `true`.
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
                // principles 7.1): `match x { case 3 => ... }` with `x: f32` compares the f32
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
                linkNodes(LinkType::With, valueNode, pickNode);
                caseExecNode = caseNode->at(1);
                break;
            }
            default:
                throw std::runtime_error("Unknown case type in PICK node.");
            }

            subGraph = buildArm(caseExecNode);
        }
        addArm(subGraph);
    }
    // A node belongs to the arm whose region it was built in, and runs only while that arm is
    // taken; an arm that reads a node of another arm would break the branch-arm invariant
    // (branch_arms.cpp). Every name an arm wrote is restored to the value the branch was entered
    // with when the arm ends (SsaEnv::endArm), so this cannot happen, and it is checked here before
    // the graph is written.
    if (armList.size() > 1) {
        auto &draft                = currGraph_->transaction().edit();
        const draft_node_ref_t end = static_cast<draft_node_ref_t>(draft.nodeSlotCount());
        for (const arm_ptr_t &arm : armList) {
            for (draft_node_ref_t id = arm->firstNode; id < end; ++id) {
                if (!draft.alive(id) || draft.nodeRegion(id) != arm->region) {
                    continue;
                }
                for (auto inputs : {draft.normInputsOf(id), draft.withInputsOf(id)}) {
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
                        diags_->of(InternalDiag::UnknownInternalError)
                            .atOrigin(gct->origin())
                            .commit(
                                "an arm of this branch reads a value built in another arm. The "
                                "builder cannot produce this: a name is the only way an arm "
                                "reaches a value of the enclosing scope, and SsaEnv::endArm "
                                "restores every name the arm wrote to the value the branch was "
                                "entered with before the next arm is built; the bindings an arm "
                                "makes go with its scope (leaveBlockScope)");
                        throw BuildAbortException();
                    }
                }
            }
        }
    }
    // A `var` an arm writes as a value is carried by the branch's merge. The join carries one value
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
        const auto typeOf = [](node_handle_t value) {
            return value != nullptr ? valueTypeOf(nodeTypeOf(value)) : nullptr;
        };
        const auto carry = ssa_.branchCarry(writes, nodeScope_, typeOf);
        if (carry.has_value() && !carry->complete) {
            // The arms wrote a `var` the join has no one slot type for. Dropping the write would
            // leave a read after the branch on the value the name entered with.
            diags_->of(InternalDiag::UnknownInternalError)
                .atOrigin(gct->origin())
                .commit(
                    "the arms of this branch hand the join a name with no single type. The "
                    "builder cannot produce this: a declaration has a value before any branch, "
                    "and ssaAssignmentOf enters every written value into the declaration's own "
                    "type, so every handed value has the type of the value before the branch");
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
    // Every arm's value has to fit the branch's type: an arm that hands the slot a value of another
    // type builds a graph that breaks its own edge invariants.
    if (joinType != nullptr && !absentElse && joinType->code() != TypeCode::Void) {
        for (const arm_ptr_t &arm : armList) {
            Type *exitType = arm->exitType();
            if (exitType == nullptr || exitType->code() == TypeCode::Void ||
                joinType->assignableFrom(exitType)) {
                continue;
            }
            diags_->of(InternalDiag::UnknownInternalError)
                .atOrigin(gct->origin())
                .commit(
                    "an arm of this branch hands the join a value of " + exitType->toString() +
                    ", which the join's type " + joinType->toString() +
                    " does not hold. The builder cannot produce this: addArm settles the join's "
                    "type from the arms' exit types with joinTypes and reports "
                    "BranchReturnTypeMismatch or BranchElementTypeMismatch for arms that do not "
                    "unify, and coerceArmExit enters every arm whose exit enters the joined type "
                    "implicitly (above)");
            throw BuildAbortException();
        }
    }
    // The merge takes what each arm gives; each arm is the region it was built in, which the
    // PICK owns now that it is there.
    auto &draft = currGraph_->transaction().edit();
    // What each arm gives, in arm order: the value the branch takes when that arm is taken.
    std::vector<draft_node_ref_t> joinWithInputs;
    for (size_t i = 0; i < armList.size(); ++i) {
        joinWithInputs.push_back(nodeIdOf(armList[i]->output));
        draft.setRegionOwner(armList[i]->region, nodeIdOf(pickNode), static_cast<uint32_t>(i));
        draft.setRegionResult(armList[i]->region, nodeIdOf(armList[i]->output));
    }
    const size_t armCount = armList.size();
    // The selector is the branch's one normal input so far; the arms' values follow it.
    std::vector<draft_node_ref_t> pickNormInputs(
        normInputsOf(pickNode).begin(),
        normInputsOf(pickNode).end());
    const size_t selectorCount = pickNormInputs.size();
    std::vector<draft_node_ref_t> pickWithInputs(
        withInputsOf(pickNode).begin(),
        withInputsOf(pickNode).end());
    const auto *pickHeader = nodeHeaderOf(pickNode);
    // The branch reads its selector and then the value each arm gives.
    pickNormInputs.resize(selectorCount);
    pickNormInputs.insert(pickNormInputs.end(), joinWithInputs.begin(), joinWithInputs.end());
    const auto pickDataIndex =
        pickHeader->dataIndex != 0 ? pickHeader->dataIndex : currGraph_->addRuntimeSlot(joinType);
    runtime::GCPickBody pickBody{.armCount = static_cast<runtime::gc_cnt_t>(armCount)};
    currGraph_->edit().rewriteNode(
        nodeIdOf(pickNode),
        runtime::DraftNodeInit{
            .dataIndex    = pickDataIndex,
            .dataType     = joinType,
            .runtimeFlags = pickHeader->runtimeFlags,
            .kind         = runtime::GCNodeKind::Pick,
            .payload      = std::as_bytes(std::span{&pickBody, 1}),
            .normInputs   = pickNormInputs,
            .withInputs   = pickWithInputs});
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
                registerNodeOrigin(context_, value, gct, "gir.pick.join");
            }
            ssa_.rebind(nodeScope_, ssaCarried[i], value);
            noteLoopStateWrite(ssaCarried[i], value);
        }
    }
    // The arms of this branch exclude each other (design principles 7.4): the check on the built
    // graph reads which arm a read stands in from the region of the PICK node, so nothing is
    // recorded here.

    // The branch is the user of the variables its arms used, and the writer of those they wrote;
    // it begins at PICK and is complete at merge, and the merge is the version of the variable an
    // arm wrote through its own value.
    chainStatement(pickNode, joinNode);

    if (ssaBranchValue) {
        // The branch's own value travelled as the tuple's first member: what the branch is worth to
        // whoever asked for it is that member, read through the ordinary access node -- so a branch
        // and a loop bring several values out the same way.
        node_handle_t branchValue = memberReadNodeOf(joinNode, ssaBranchType, 0, gct);
        registerNodeOrigin(context_, branchValue, gct, "gir.pick.join");
        return branchValue;
    }
    return joinNode;
}

void Builder::chainStatement(node_handle_t chainEntry, node_handle_t chainExit) {
    if (synced_) {
        // The statement is one statement of the block: the chain enters it and continues from the
        // node it is complete at, and the control edge the kind names the same pair with goes
        // beside the sync edge (linkSyncStatement writes them as one pair).
        linkSyncStatement(lastSyncedNode_, chainEntry);
        lastSyncedNode_ = chainExit;
    }
}

void Builder::attachLoopParts(
    node_handle_t loopNode, const arm_ptr_t &bodyPart, const arm_ptr_t &condPart,
    const GCT::node_ptr_t &gct, const arm_ptr_t &filterPart) {
    // The With inputs of the node are the results of its parts (the body's, then the
    // condition's) and the slot the rounds are counted in; the parts are its regions. The filter's
    // value is read from its region's result by the plan and is not a With input, so the body and
    // condition results keep the slots they had.
    linkNodes(LinkType::With, bodyPart->output, loopNode);
    if (condPart) {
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
    if (filterPart) {
        draft.setRegionOwner(filterPart->region, nodeIdOf(loopNode), 2);
        draft.setRegionResult(filterPart->region, nodeIdOf(filterPart->output));
    }

    // The LOOP is one statement of the block.
    chainStatement(loopNode, loopNode);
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
            camel::core::rtdata::toSlot(::Tuple::create(count, staticValueAllocator(currGraph_)));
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

node_handle_t Builder::attachVisibleLoopSequence(
    node_handle_t loopNode, const std::vector<Type *> &states, uint32_t firstCollection,
    const GCT::node_ptr_t &gct) {
    // The value is the states after the rounds, in round order: one array, whose element is the
    // state -- the state itself when the head declares one, and the tuple the head writes when it
    // declares several (docs/reference/repetition.cn.md 2.1: the round's value is the state,
    // and a head of several states writes them as one tuple). The array is the loop's collection
    // slot, which sits after every state in the LOOP's With inputs; the state the last round left
    // is still there, in front of it, for the `var`s the body wrote and for autodiff, and the
    // program's value no longer reads it.
    const size_t count = states.size();
    Type *elementType =
        count == 1 ? states.front() : static_cast<Type *>(TupleType::create(states));
    Type *sequenceType  = ArrayType::create(elementType);
    node_handle_t value = memberReadNodeOf(loopNode, sequenceType, firstCollection);
    registerNodeOrigin(context_, value, gct, "gir.loop.value");
    return value;
}

node_handle_t Builder::attachSpreadLoopSequence(
    node_handle_t loopNode, Type *sequenceType, uint32_t member, const GCT::node_ptr_t &gct) {
    // A loop of no state whose round hands out a run: the value is the one collection slot the
    // runs were joined into, read as the array it is -- there is no state for an array of them to
    // hold, so the value is `T[]` and not `T[][]` (`docs/design/structures/delivery.cn.md`
    // 3.1: a loop with no state is worth its body's value each round, and the rounds' values join
    // in round order). The plan's layout says which member the slot is (`k == 0`); a state count
    // does not.
    node_handle_t value = memberReadNodeOf(loopNode, sequenceType, member);
    registerNodeOrigin(context_, value, gct, "gir.loop.value");
    return value;
}

node_handle_t
Builder::endingNodeOf(node_handle_t node, Type *terminal, const GCT::node_ptr_t &origin) {
    // The compiler's own terminal read. The result is the terminal value together with the number
    // of elements that consumption delivered, `(terminal, rounds)`: the two are one read of the
    // stream, not a second consumption. The operator is built here rather than declared in the
    // library; the operator table entry and its kernel are the run's way to run one consumption to
    // its end.
    FunctionTypeFactory parameters;
    parameters.addNormArg("s", nodeTypeOf(node), false);
    parameters.setExitType(TupleType::create({terminal, Type::Int64()}));
    if (auto *stream = asStreamType(valueTypeOf(nodeTypeOf(node)))) {
        parameters.setResources(stream->resources());
    }
    FunctionType *type = parameters.build();
    auto op            = std::make_shared<OperatorIndex>(
        "ending",
        type,
        std::string(camel::core::kEndingOperatorUri),
        camel::core::OperatorTable::instance().intern(camel::core::kEndingOperatorUri));
    node_handle_t read = currGraph_->addOperNode(op, 0);
    registerNodeOrigin(context_, read, origin, "gir.ending");
    stampPermissions(read);
    linkNodes(LinkType::Norm, node, read);
    return read;
}

void Builder::handCarriedStatesOut(
    node_handle_t loopNode, const std::vector<LoopCarriedState> &carried,
    const std::vector<Type *> &states, size_t firstState, uint32_t firstMember, bool wrapped,
    const GCT::node_ptr_t &gct, bool terminalIsStream) {
    // A `var` the body wrote is a state of the loop, so a read written after the loop reads the
    // state the loop hands out: the component of the loop's value at the position the state has
    // among the loop's states. Whether that value is a tuple is not a question about the program's
    // states alone -- a loop of several states hands out a tuple -- so the caller says it, and this
    // reads the component out of the tuple it was told about; the read stands in the region the
    // loop is written in, which is where a read after the loop looks for it.
    node_handle_t source = loopNode;
    if (terminalIsStream) {
        // A loop that delivers a stream is a recipe until something consumes it. A read of a state
        // name after the loop is that consumer: it reads the loop's terminal, which runs the loop
        // to its end once. The ending is its own node, so two reads of the name share one run, and
        // an explicit consumer of the loop's value beside it is a second run. The ending hands out
        // the terminal beside its delivered-element count; a state name reads the terminal member.
        Type *terminal     = states.size() == 1 ? states.front() : TupleType::create(states);
        node_handle_t read = endingNodeOf(loopNode, terminal, gct);
        source             = memberReadNodeOf(read, terminal, 0, gct);
        registerNodeOrigin(context_, source, gct, "gir.loop.value");
    }
    for (size_t j = 0; j < carried.size(); ++j) {
        const size_t index  = firstState + j;
        node_handle_t value = source;
        if (wrapped) {
            value = memberReadNodeOf(
                source,
                states[index],
                terminalIsStream ? static_cast<uint32_t>(index)
                                 : firstMember + static_cast<uint32_t>(index),
                gct);
            registerNodeOrigin(context_, value, gct, "gir.loop.value");
        }
        // The write the head hands out is recorded where the loop is written: on the head of a
        // loop around this one, if there is one, so this loop's write is that loop's next state
        // too. This loop's own port went back with the body it was declared in, so the name
        // here is the enclosing declaration's again -- the one whose port, if any, takes this
        // record.
        noteLoopStateWrite(carried[j].name, value);
        ssa_.rebind(nodeScope_, carried[j].name, value);
    }
}

EachCombiner Builder::eachJoinOf(const GCT::node_ptr_t &gct) {
    // The join is the form's: an `each` says the rounds have no order among them whoever wrote it,
    // so where the repetition came from is no part of what this builder decides. A comprehension is
    // the one form whose rounds are ordered, and its join is the one `each` names: it collects its
    // rounds' values in the rounds' order, which is the LOOP `visitEachNode` builds for it.
    const camel::core::RepetitionForm form = gct->eachForm();
    EachCombiner combiner{runtime::EachJoin::Collect};
    // `arrived` is the one `each` modifier that changes how the kept results are numbered: by the
    // order the rounds finish instead of by their place in the space. An `if` still filters, so the
    // arrived join and the keep flag are independent.
    if (form == camel::core::RepetitionForm::Each && gct->eachArrived()) {
        combiner.join = runtime::EachJoin::Arrived;
        return combiner;
    }
    combiner.join = gct->eachKeeps() ? runtime::EachJoin::Keep : runtime::EachJoin::Collect;
    return combiner;
}

bool Builder::tupleComponentCounts(
    node_handle_t space, const TupleType *spaceTuple, const GCT::node_ptr_t &expr,
    const char *label, std::vector<std::function<node_handle_t(node_handle_t)>> &reads,
    node_handle_t &count) {
    // The core's two operators a component read stands on, by the names the prelude declares them
    // with: the element read (`:op/idx_arr`) and the length (`:struct/len_arr`). Both are the
    // core's own, and the type each node answers is the one this builder knows, so nothing here
    // resolves a module's overload.
    const auto coreOperator = [](std::string_view uri) -> camel::core::OperId {
        const auto found = camel::core::OperatorTable::instance().lookup(uri);
        return found.has_value() ? *found : camel::core::kNoOper;
    };
    const auto coreOperatorNode = [&](camel::core::OperId oper,
                                      Type *type,
                                      const std::vector<node_handle_t> &operands,
                                      const GCT::node_ptr_t &origin) -> node_handle_t {
        if (oper == camel::core::kNoOper) {
            return nullptr;
        }
        node_handle_t node = currGraph_->addOperNode(type, oper);
        stampPermissions(node);
        for (node_handle_t operand : operands) {
            linkNodes(LinkType::Norm, operand, node);
        }
        registerNodeOrigin(context_, node, origin, label);
        return node;
    };
    const camel::core::OperId indexOper  = coreOperator(camel::core::uri::IndexArr);
    const camel::core::OperId lengthOper = coreOperator(camel::core::uri::StructLenArr);
    // A string is read by its own two operators, not by the array's: its `[]` answers the one
    // character at a code point (`uri::IndexStr`, whose indices count code points, as its executor
    // states) and `len` a string's code points (`uri::StructLenStr`). The two agree, which is what
    // makes a string's length the count of the rounds it gives.
    const camel::core::OperId indexStrOper  = coreOperator(camel::core::uri::IndexStr);
    const camel::core::OperId lengthStrOper = coreOperator(camel::core::uri::StructLenStr);
    // The prelude's `to_array` declaration is what makes a range component answerable; asking for
    // the type here reads it, as the interval space reads it.
    Type *rangeComponentType = rangeValueType();
    count                    = nullptr;
    reads.assign(spaceTuple->size(), nullptr);
    for (size_t i = 0; i < spaceTuple->size(); ++i) {
        Type *componentType = spaceTuple->typeAt(i);
        if (componentType != nullptr && componentType->code() == TypeCode::Stream) {
            // A stream component is not read here and has no count: the run pulls one element a
            // round through a consumption of its own and writes it into a port of the round's
            // region (`pullEveryComponent`), and the round ends when it has nothing left. It takes
            // part in no count and in no `shortest`: a stream has none to give.
            continue;
        }
        node_handle_t component =
            memberReadNodeOf(space, componentType, static_cast<uint32_t>(i), expr);
        registerNodeOrigin(context_, component, expr, label);
        node_handle_t componentCount = nullptr;
        if (componentType != nullptr && componentType->code() == TypeCode::Array) {
            Type *element  = tt::as_ptr<ArrayType>(componentType)->firstDimensionElement();
            componentCount = coreOperatorNode(lengthOper, Type::Int64(), {component}, expr);
            reads[i] =
                [this, component, element, indexOper](node_handle_t position) -> node_handle_t {
                node_handle_t read = currGraph_->addOperNode(element, indexOper);
                stampPermissions(read);
                linkNodes(LinkType::Norm, component, read);
                linkNodes(LinkType::Norm, position, read);
                return read;
            };
        } else if (componentType != nullptr && componentType->code() == TypeCode::String) {
            componentCount = coreOperatorNode(lengthStrOper, Type::Int64(), {component}, expr);
            reads[i] = [this, component, indexStrOper](node_handle_t position) -> node_handle_t {
                node_handle_t read = currGraph_->addOperNode(Type::String(), indexStrOper);
                stampPermissions(read);
                linkNodes(LinkType::Norm, component, read);
                linkNodes(LinkType::Norm, position, read);
                return read;
            };
        } else if (
            rangeComponentType != nullptr && componentType != nullptr &&
            componentType->equals(rangeComponentType)) {
            componentCount = rangeHelperCall(rangeCountGraph_, {component}, expr);
            reads[i]       = [this, component](node_handle_t position) -> node_handle_t {
                return rangeHelperCall(rangeNthGraph_, {component, position}, nullptr);
            };
        } else {
            return false;
        }
        if (componentCount == nullptr) {
            return false;
        }
        // The rounds are the positions every component has: the shortest count so far.
        count = count == nullptr ? componentCount
                                 : rangeHelperCall(shortestGraph(), {count, componentCount}, expr);
        if (count == nullptr) {
            return false;
        }
    }
    return true;
}

Type *Builder::iterableElements(
    node_handle_t &iterable, Type *type, const GCT::node_ptr_t &expr, node_handle_t &streamed,
    const char *originLabel) {
    // An array gives its own elements along its first dimension. A string and a map give theirs
    // through the `__iter__` operator their type declares (design principles 4.3, 14.5):
    // the code points of a string as one-character strings, and the (key, value) pairs of a map in
    // key order. The operator is resolved like any other, by the type of the sequence; the
    // repetition then takes the array it gives, on every back end, with one driver.
    //
    // A repetition over an array of any rank is the core's, and no module takes part in it: `t[i]`
    // takes the i-th along the first dimension (design principles 7.4), so the round of a rank-1
    // array is its element and the round of a higher-rank one is the row one dimension shorter
    // (ArrayType::firstDimensionElement). The tensor module declares no `__iter__` for a numeric
    // array (`tensor:iter`, sub-arrays along the first dimension): asking it here would make the
    // iterable position an OPER node, which would hide a constant array's row count from
    // `core.loopDomain` (runtime/core_facts.cpp, constantLength). Design principles 7.4 states it
    // once, in the core, for every array (one thing, one spelling).
    //
    // `__iter__` reaches a compilation unit only if it imports the module that declares it, and
    // the standard library's own array code compiles without it.
    //
    // One `__iter__` answers in one of two shapes, and the shape the operator answers with is what
    // the repetition does (design principles 5.1: `for` also takes a value that turns into a
    // stream): an array, which it takes as it takes any array, or a stream (`int..`), which a `for`
    // walks one pull per round and an EACH has no form for -- `streamed` is that value, and the
    // caller refuses it. A stream is a recipe, so that form is written in Camel and not as a
    // kernel: the string's and the map's `__iter__` are kernel operators, and a range declares
    // none -- it is walked by index, which is the form the round is built from (design principles
    // 6.2, 7.7).
    //
    // Nothing answering for a type is not reported here: the caller says it in its own words -- a
    // `for` names the value and its type (`LoopSequenceNotIterable`), an `each` names the type
    // (`ComprehensionSourceRefused`) -- so the one hole in the space is answered where each
    // repetition reads it.
    if (type == nullptr) {
        return nullptr;
    }
    if (type->code() == TypeCode::Tuple) {
        // A tuple of sequences is one iteration space, taken by position (design repetition,
        // section 2): `each for (x, y) in (xs, ys)` and `loop for (x, y) in (xs, ys)` walk the same
        // space, one element of every component per round, and the rounds end when any component
        // does. Each component is read the way a space of its own is read -- an array along its
        // first dimension, a range by its two bounds and the round's number -- so the round of this
        // space has no single value the space could hand over: what the repetition's names stand
        // for is read from the components, one read per name, in the region of the round.
        //
        // What answers here is the type of that round: the tuple of the components' element types,
        // in the order the head writes its names. The count is the shortest component's, and the
        // caller builds it; this function answers only what a round is made of, as it does for one
        // sequence.
        //
        // Four kinds of component make a round here, and each is read its own way: an array along
        // its first dimension, a range by its two bounds and the round's number, a string by its
        // code point at the round's number (a string's indices count code points, so its length and
        // its element reads agree), and a stream by one pull a round. A string's round element is
        // the one-character string the string's own `[]` answers, which is what `for` and `each`
        // walk it as; a stream's round element is one element as it arrives, and it has no count to
        // give (the pull that finds nothing is what ends the repetition, and every other component
        // is asked whether this round exists before one is pulled -- the execution layer's
        // `pullEveryComponent`). Nothing here says how a component is read: this function answers
        // only what a round is made of.
        //
        // A component that is none of them is not a space here: a map or a named type's
        // `operator for` answers its elements through an operator that hands over a stream, and a
        // component written as a space of its own (one of those two) is not one of the four forms a
        // component is read in. The tuple answers nothing and the caller reports it by name, the
        // same report one such source gets on its own.
        const auto *spaceTuple = tt::as_ptr<TupleType>(type);
        std::vector<Type *> roundElements;
        roundElements.reserve(spaceTuple->size());
        for (size_t i = 0; i < spaceTuple->size(); ++i) {
            Type *component = spaceTuple->typeAt(i);
            if (component == nullptr) {
                return nullptr;
            }
            if (component->code() == TypeCode::Array) {
                roundElements.push_back(tt::as_ptr<ArrayType>(component)->firstDimensionElement());
                continue;
            }
            if (component->code() == TypeCode::String) {
                roundElements.push_back(Type::String());
                continue;
            }
            if (rangeValueType() != nullptr && component->equals(rangeValueType())) {
                roundElements.push_back(asArrayType(rangeArrayType())->firstDimensionElement());
                continue;
            }
            if (component->code() == TypeCode::Stream) {
                // One element a round, as it arrives: the round's element type is the stream's own,
                // and no count is asked of it here (`StreamType::elemType`).
                roundElements.push_back(tt::as_ptr<StreamType>(component)->elemType());
                continue;
            }
            return nullptr;
        }
        return TupleType::create(roundElements);
    }
    if (type->code() != TypeCode::Array) {
        // A `__iter__` written in Camel, as the one call the repetition makes: the overload that
        // takes this type, chosen by the type itself. Any other shape of declaration (a generic
        // one, or one whose parameter is another type) is not this type's answer.
        const auto camelIterableOf = [&](const compile_graph_ptr_t &graph) -> node_handle_t {
            FunctionType *signature = graph != nullptr ? graph->funcType() : nullptr;
            if (signature == nullptr || signature->withTypesCount() != 0 ||
                signature->normTypesCount() != 1 || signature->normTypeAt(0) == nullptr ||
                !signature->normTypeAt(0)->assignableFrom(type)) {
                return nullptr;
            }
            node_handle_t call = createFuncDataNode(graph, false, true);
            registerNodeOrigin(context_, call, expr, originLabel);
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
        // `__iter__` is the operator group a `for` calls (design principles 6.3), and the operator
        // is `for`: a program declares `func operator for(v: V): T..` and it lands in this group,
        // exactly as `func operator []` lands in `__idx__`. What it declares is taken first, as the
        // more specific overload (4.3), from the module the repetition is written in and from what
        // it imports.
        for (const compile_graph_ptr_t &graph :
             operatorOverloadsOf(camel::core::iterationOperatorGroup()).graphs) {
            if ((elements = camelIterableOf(graph)) != nullptr) {
                break;
            }
        }
        // The group's kernel members -- a string's characters, a map's pairs -- answer for their
        // own types: several overloads with no one OperId naming them, so the group is looked up by
        // its name.
        if (elements == nullptr) {
            if (const auto iter = importedEntity(camel::core::iterationOperatorGroup());
                iter.has_value()) {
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
            registerNodeOrigin(context_, array, expr, originLabel);
            linkNodes(LinkType::Norm, iterable, array);
            elements = array;
        }
        if (elements == nullptr) {
            // A named type's own module says how to walk it (design principles 7.7), which is
            // where a range's stream stands: the prelude declares `Range` and its `for` together,
            // and a program that walks a range imports neither. The module is the one the type's
            // declaration records, so nothing is searched for by name.
            for (const auto &[module, typeName] : declaringModulesOf({}, {type})) {
                for (const auto &overload : program_->exports_->exportedOperatorOverloads(
                         *module,
                         camel::core::iterationOperatorGroup())) {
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
            return nullptr;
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
}

// The name an assignment writes: the variable its target's path starts at (`placeRootOf`), which is
// the name whose value the write changes -- the path is rebuilt into a new value of that variable.
// A form that writes no name of the program's (the builder's own rebuild of a path, the forms that
// reach a call) answers the place's root all the same, and the reader that cares about the form
// asks it.
const GCT::Node *Builder::writtenNameOf(const GCT::node_ptr_t &assign) const {
    if (assign == nullptr || assign->type() != GCT::NodeKind::ASSIGN) {
        return nullptr;
    }
    return placeRootOf(assign->assignmentTarget());
}

// The names a round may write are the ones declared in the body it is given: its own `var`s, the
// head of a repetition written inside it (that repetition's state and element are declared where it
// stands, which is in this body), and the elements this repetition hands the round. A name declared
// anywhere else cannot be written by a round: the repetition has no state and its rounds are not
// ordered among themselves (design principles 4.2), so the value the statement after it reads would
// be the one the round that last ran wrote.
//
// Which declaration a write means is the innermost one whose block encloses the write, not whether
// the name is declared somewhere in the body: a body that declares `x` of its own writes that `x`,
// and a write in a block that declares no `x` writes the `x` around it -- the name outside this
// body, which this reports. The blocks are the tree's own (`EXEC`), and a repetition's head
// declares its names in the block its body is; a loop's initial values are evaluated where the loop
// stands, so they are walked before the head's names are in scope.
void Builder::reportEachRoundsWritingOutside(const GCT::node_ptr_t &gct) {
    std::vector<std::unordered_set<std::string>> blocks(1);
    // The element a round is given is the repetition's own name, not one around it.
    for (size_t i = 0; i < gct->eachNameCount(); ++i) {
        blocks.back().insert(gct->eachElementName(i));
    }
    const auto declareHere = [&](const std::string &name) {
        if (!name.empty()) {
            blocks.back().insert(name);
        }
    };
    // The names a declaration binds: `var x = e` is a `VARI` whose first child is the name, and a
    // declaration of several names (`var (p, q) = f()`) wraps them in a block of its own.
    const std::function<void(const GCT::node_ptr_t &)> declareAll =
        [&](const GCT::node_ptr_t &node) {
            const GCT::node_ptr_t first = node->size() == 0 ? nullptr : node->at(0);
            if (first == nullptr) {
                return;
            }
            if (first->type() == GCT::NodeKind::NREF) {
                declareHere(first->name());
                return;
            }
            if (first->type() != GCT::NodeKind::EXEC) {
                return;
            }
            for (size_t i = 0; i < first->size(); ++i) {
                const GCT::node_ptr_t &binding = first->at(i);
                if (binding == nullptr) {
                    continue;
                }
                if (binding->type() == GCT::NodeKind::NREF) {
                    declareHere(binding->name());
                } else if (binding->type() == GCT::NodeKind::VARI) {
                    declareAll(binding);
                }
            }
        };
    const auto declaresName = [&](const std::string &name) {
        for (auto frame = blocks.rbegin(); frame != blocks.rend(); ++frame) {
            if (frame->contains(name) || frame->contains(moduleLevelName(name))) {
                return true;
            }
        }
        return false;
    };
    const std::function<void(const GCT::node_ptr_t &)> walk = [&](const GCT::node_ptr_t &node) {
        if (node == nullptr) {
            return;
        }
        const GCT::NodeKind kind = node->type();
        if (kind == GCT::NodeKind::VARI) {
            declareAll(node);
        }
        if (kind == GCT::NodeKind::ASSIGN &&
            (node->assignmentForm() == GCT::AssignmentForm::Plain ||
             node->assignmentForm() == GCT::AssignmentForm::Compound)) {
            const GCT::Node *written = writtenNameOf(node);
            if (written != nullptr && !declaresName(written->name())) {
                diags_->of(SemanticDiag::EachRoundWritesOutside)
                    .atOrigin(node->origin())
                    .commit(
                        std::string(camel::core::repetitionFormName(gct->eachForm())),
                        written->name());
                throw BuildAbortException();
            }
        }
        const bool block      = kind == GCT::NodeKind::EXEC;
        const bool repetition = kind == GCT::NodeKind::LOOP || kind == GCT::NodeKind::EACH ||
                                kind == GCT::NodeKind::SLOOP || kind == GCT::NodeKind::SFOR;
        if (!block && !repetition) {
            for (size_t i = 0; i < node->size(); ++i) {
                walk(node->at(i));
            }
            return;
        }
        // A loop's initial values are evaluated where the loop stands: they see the names around
        // the loop, not the ones its head declares.
        std::unordered_set<const GCT::Node *> beforeTheHead;
        if (kind == GCT::NodeKind::LOOP) {
            for (size_t j = 0; j < node->loopStateCount(); ++j) {
                const GCT::node_ptr_t initial = node->loopInitial(j);
                beforeTheHead.insert(initial);
                walk(initial);
            }
        }
        blocks.emplace_back();
        if (kind == GCT::NodeKind::LOOP) {
            for (size_t j = 0; j < node->loopStateCount(); ++j) {
                declareHere(node->loopStateName(j));
            }
            if (camel::core::loopHasIterable(node->loopKind())) {
                declareHere(node->loopElementName());
            }
        } else if (kind == GCT::NodeKind::EACH) {
            for (size_t i = 0; i < node->eachNameCount(); ++i) {
                declareHere(node->eachElementName(i));
            }
        } else if (kind == GCT::NodeKind::SLOOP) {
            for (size_t j = 0; j < node->staticLoopStateCount(); ++j) {
                declareHere(node->staticLoopStateName(j));
            }
            declareHere(node->staticLoopValueName());
        } else if (kind == GCT::NodeKind::SFOR) {
            declareHere(node->staticForValueName());
            declareHere(node->staticForTypeName());
            declareHere(node->staticForTagsName());
        }
        for (size_t i = 0; i < node->size(); ++i) {
            if (beforeTheHead.contains(node->at(i))) {
                continue;
            }
            walk(node->at(i));
        }
        blocks.pop_back();
    };
    if (gct->eachCondition() != nullptr) {
        walk(gct->eachCondition());
    }
    walk(gct->eachBody());
}

node_handle_t Builder::rangeBoundNumber(node_handle_t bound, const GCT::node_ptr_t &where) {
    if (bound == nullptr) {
        return nullptr;
    }
    Type *boundType = valueTypeOf(nodeTypeOf(bound));
    if (boundType == nullptr || asNullable(boundType) == nullptr) {
        return bound;
    }
    return applyTagOperator(camel::core::oper::TagNullValue, bindTemporary(bound), where);
}

node_handle_t Builder::visitKeyedEachNode(const GCT::node_ptr_t &gct) {
    ENTER("EACH (keyed)");
    const gct::TypedTree::TypedNode *typed = typedRecordOf(gct);
    const gct::TypedTree::EachFacts *facts =
        typed != nullptr && typed->each.has_value() ? &*typed->each : nullptr;
    if (facts == nullptr || !facts->keyed) {
        diags_->of(SemanticDiag::ByKeyNotInPattern).atOrigin(gct->origin()).commit(std::string());
        throw BuildAbortException();
    }
    // The type stage records which key the written form cannot use; the report and the stop are
    // the graph builder's, as for every other type decision this stage does not report itself.
    {
        using KeyProblem              = gct::TypedTree::EachFacts::KeyProblem;
        const gct::node_ptr_t keyExpr = gct->eachKeyExpr();
        const auto keyOrigin =
            keyExpr != nullptr && keyExpr->origin() != 0 ? keyExpr->origin() : gct->origin();
        switch (facts->keyProblem) {
        case KeyProblem::None:
            break;
        case KeyProblem::NotInPattern:
            diags_->of(SemanticDiag::ByKeyNotInPattern)
                .atOrigin(keyOrigin)
                .commit(facts->keyProblemName);
            throw BuildAbortException();
        case KeyProblem::ReadsOutsidePattern:
            diags_->of(SemanticDiag::ByKeyReadsOutsidePattern)
                .atOrigin(keyOrigin)
                .commit(facts->keyProblemName);
            throw BuildAbortException();
        case KeyProblem::CoGroupNotShared:
            diags_->of(SemanticDiag::CoGroupKeyNotShared)
                .atOrigin(keyOrigin)
                .commit(facts->keyProblemName);
            throw BuildAbortException();
        }
    }
    const size_t sourceCount  = facts->sources.size();
    const auto &eachFacts     = *facts;
    const std::string keyName = eachFacts.keyName;
    Type *keyType             = eachFacts.keyType;
    if (keyType == nullptr) {
        keyType = Type::Int64();
    }

    // Each source stands as one normal input of the EACH: arrays as arrays, streams as the
    // stream values they are. A space written as a tuple of sources is split here, so the run
    // always receives one value per source and never a tuple it has to take apart itself.
    std::vector<node_handle_t> sourceNodes;
    sourceNodes.reserve(sourceCount);
    if (eachFacts.pairSpace) {
        ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
        node_handle_t spaceNode = valueNodeOf(visit(gct->eachSpace()));
        Type *spaceDeclaredType = nodeTypeOf(spaceNode);
        for (size_t s = 0; s < sourceCount; ++s) {
            Type *sourceType        = eachFacts.sources[s].type;
            node_handle_t component = memberReadNodeOf(spaceNode, sourceType, s, gct);
            registerNodeOrigin(context_, component, gct, "gir.each.source");
            if (sourceType != nullptr && sourceType->code() == TypeCode::Stream) {
                sourceNodes.push_back(component);
            } else if (
                sourceType != nullptr && rangeValueType() != nullptr &&
                sourceType->equals(rangeValueType())) {
                node_handle_t array = rangeArrayNode(component, gct->eachSpace());
                if (array == nullptr) {
                    diags_->of(SemanticDiag::ComprehensionSourceRefused)
                        .atOrigin(gct->eachSpace()->origin())
                        .commit(sourceType->toString());
                    throw BuildAbortException();
                }
                sourceNodes.push_back(array);
            } else if (sourceType != nullptr && sourceType->code() == TypeCode::Array) {
                sourceNodes.push_back(component);
            } else {
                node_handle_t streamed = nullptr;
                Type *elements         = iterableElements(
                    component,
                    sourceType,
                    gct->eachSpace(),
                    streamed,
                    "gir.each.source");
                if (elements == nullptr) {
                    diags_->of(SemanticDiag::ComprehensionSourceRefused)
                        .atOrigin(gct->eachSpace()->origin())
                        .commit(
                            sourceType != nullptr ? sourceType->toString() : std::string("void"));
                    throw BuildAbortException();
                }
                sourceNodes.push_back(streamed != nullptr ? streamed : component);
            }
        }
        (void)spaceDeclaredType;
    } else {
        ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
        node_handle_t spaceNode = valueNodeOf(visit(gct->eachSpace()));
        Type *spaceDeclaredType = nodeTypeOf(spaceNode);
        node_handle_t sequence  = functionValueOf(spaceNode, gct->eachSpace());
        Type *spaceType         = valueTypeOf(nodeTypeOf(sequence));
        if (isOpenIntervalExpr(gct->eachSpace())) {
            diags_->of(SyntaxDiag::OpenIntervalHasNoFinishedEnd)
                .atOrigin(gct->eachSpace()->origin())
                .commit("each for");
            throw BuildAbortException();
        }
        if (spaceDeclaredType != nullptr && spaceDeclaredType->code() == TypeCode::Stream) {
            sourceNodes.push_back(sequence);
        } else if (
            spaceType != nullptr && rangeValueType() != nullptr &&
            spaceType->equals(rangeValueType())) {
            node_handle_t array = rangeArrayNode(spaceNode, gct->eachSpace());
            if (array == nullptr) {
                diags_->of(SemanticDiag::ComprehensionSourceRefused)
                    .atOrigin(gct->eachSpace()->origin())
                    .commit(spaceType->toString());
                throw BuildAbortException();
            }
            sourceNodes.push_back(array);
        } else if (spaceType != nullptr && spaceType->code() == TypeCode::Array) {
            sourceNodes.push_back(sequence);
        } else {
            node_handle_t streamed = nullptr;
            Type *elements =
                iterableElements(sequence, spaceType, gct->eachSpace(), streamed, "gir.each.space");
            if (elements == nullptr) {
                diags_->of(SemanticDiag::ComprehensionSourceRefused)
                    .atOrigin(gct->eachSpace()->origin())
                    .commit(spaceType != nullptr ? spaceType->toString() : std::string("void"));
                throw BuildAbortException();
            }
            sourceNodes.push_back(streamed != nullptr ? streamed : sequence);
        }
    }

    // One key region per source. Its single port is that source's whole element, and the pattern
    // is destructured inside the region: the key expression reads the pattern's names exactly as
    // it was written. A co-group's shared key name is destructured from each source in turn.
    const auto bindSourceLeaves = [&](ArmBuild &part, node_handle_t port, size_t source) {
        std::unordered_set<std::string> bound;
        for (const auto &leaf : eachFacts.leaves) {
            if (leaf.source != source || leaf.name == "_" || !bound.insert(leaf.name).second) {
                continue;
            }
            Type *current        = eachFacts.sources[source].element;
            node_handle_t access = port;
            for (const auto &step : leaf.path) {
                Type *next = nullptr;
                if (current != nullptr && current->code() == TypeCode::Tuple) {
                    next = tt::as_ptr<TupleType>(current)->typeAt(step.index);
                } else if (current != nullptr && current->code() == TypeCode::Struct) {
                    next = tt::as_ptr<StructType>(current)->typeAt(step.index);
                }
                access = step.field ? memberReadNodeOf(access, next, step.name, gct)
                                    : memberReadNodeOf(access, next, step.index, gct);
                registerNodeOrigin(context_, access, gct, "gir.each.element");
                current = next;
            }
            insertNode(leaf.name, access);
        }
    };
    const auto sourcePorts = [&](ArmBuild &part, size_t source, Type *element) {
        node_handle_t port = currGraph_->addRegionPortNode(element, "$elem");
        part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
        part.ports.push_back(port);
        bindSourceLeaves(part, port, source);
        FunctionTypeFactory params;
        params.addNormArg("$elem", element, false);
        params.setExitType(Type::Void());
        const std::vector<runtime::gc_node_ref_t> ids{nodeIdOf(port)};
        part.graph->edit().setRegionPorts(part.region, ids);
        part.graph->edit().setRegionParams(part.region, params.build());
    };
    std::vector<arm_ptr_t> keyParts;
    keyParts.reserve(sourceCount);
    std::vector<arm_ptr_t> condParts;
    if (gct->eachCondition() != nullptr) {
        condParts.reserve(sourceCount);
    }
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        for (size_t s = 0; s < sourceCount; ++s) {
            keyParts.push_back(buildArm(
                gct->eachKeyExpr(),
                [&]() -> node_handle_t { return valueNodeOf(visit(gct->eachKeyExpr())); },
                runtime::GCRegionKind::EachKey,
                [&](ArmBuild &part) { sourcePorts(part, s, eachFacts.sources[s].element); }));
        }
        if (gct->eachCondition() != nullptr) {
            for (size_t s = 0; s < sourceCount; ++s) {
                condParts.push_back(buildArm(
                    gct->eachCondition(),
                    [&]() -> node_handle_t { return valueNodeOf(visit(gct->eachCondition())); },
                    runtime::GCRegionKind::EachCond,
                    [&](ArmBuild &part) { sourcePorts(part, s, eachFacts.sources[s].element); }));
            }
        }
    }

    // The body's ports are the key and one whole-element substream per source. The pattern's
    // other names are not ports: each is a projection loop over one of these substreams, built in
    // the body region before the body's statements, and bound to the name the body reads.
    struct BodyPorts {
        node_handle_t key = nullptr;
        std::vector<node_handle_t> subs;
    } bodyPorts;
    arm_ptr_t bodyPart;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        bodyPart = buildArm(
            gct->eachBody(),
            [&]() -> node_handle_t {
                for (size_t i = 0;
                     i < eachFacts.projections.size() && i < gct->eachProjectionCount();
                     ++i) {
                    const auto &leaf = eachFacts.projections[i];
                    if (leaf.name == "_" || leaf.name == keyName) {
                        continue;
                    }
                    node_handle_t projection = valueNodeOf(visit(gct->eachProjection(i)));
                    if (projection != nullptr) {
                        insertNode(leaf.name, projection);
                    }
                }
                return visitBodyNode(gct->eachBody());
            },
            runtime::GCRegionKind::EachBody,
            [&](ArmBuild &part) {
                bodyPorts.key = currGraph_->addRegionPortNode(keyType, "$key");
                part.graph->edit().setNodeRegion(nodeIdOf(bodyPorts.key), part.region);
                part.ports.push_back(bodyPorts.key);
                insertNode(keyName, bodyPorts.key);
                FunctionTypeFactory params;
                params.addNormArg("$key", keyType, false);
                for (size_t s = 0; s < sourceCount; ++s) {
                    Type *streamType =
                        eachFacts.sources[s].element != nullptr
                            ? static_cast<Type *>(camel::core::type::StreamType::create(
                                  eachFacts.sources[s].element))
                            : eachFacts.sources[s].type;
                    const std::string name = "$sub" + std::to_string(s);
                    node_handle_t port     = currGraph_->addRegionPortNode(streamType, name);
                    part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
                    part.ports.push_back(port);
                    bodyPorts.subs.push_back(port);
                    insertNode("eachSub" + std::to_string(s), port);
                    params.addNormArg(name, streamType, false);
                }
                params.setExitType(Type::Void());
                std::vector<runtime::gc_node_ref_t> ids;
                ids.reserve(part.ports.size());
                for (node_handle_t port : part.ports) {
                    ids.push_back(nodeIdOf(port));
                }
                part.graph->edit().setRegionPorts(part.region, ids);
                part.graph->edit().setRegionParams(part.region, params.build());
            });
    }

    Type *bodyType  = bodyPart->exitType();
    Type *valueType = nullptr;
    if (bodyType == nullptr || bodyType->code() == TypeCode::Void) {
        valueType = Type::Void();
    } else if (bodyType->code() == TypeCode::Stream) {
        valueType = bodyType;
    } else {
        valueType = camel::core::type::MapType::get(keyType, bodyType);
    }
    node_handle_t eachNode =
        currGraph_->addRegionEachNode(runtime::EachJoin::Collect, /*spaceForm=*/0, valueType);
    registerNodeOrigin(context_, eachNode, gct, "gir.each");
    stampPermissions(eachNode);
    for (node_handle_t source : sourceNodes) {
        linkNodes(LinkType::Norm, source, eachNode);
    }
    // The body's result comes first, as it does for every EACH; the key and condition results
    // follow it as inputs of this node, so they stay live, and the round slot comes last. The plan
    // reads the key and condition regions themselves for their ranges and result slots.
    linkNodes(LinkType::With, bodyPart->output, eachNode);
    for (const arm_ptr_t &keyPart : keyParts) {
        linkNodes(LinkType::With, keyPart->output, eachNode);
    }
    for (const arm_ptr_t &condPart : condParts) {
        linkNodes(LinkType::With, condPart->output, eachNode);
    }
    linkNodes(LinkType::With, currGraph_->addRegionPortNode(Type::Int64(), ""), eachNode);
    auto &draft = currGraph_->transaction().edit();
    draft.setRegionOwner(bodyPart->region, nodeIdOf(eachNode), 1);
    draft.setRegionResult(bodyPart->region, nodeIdOf(bodyPart->output));
    for (size_t s = 0; s < keyParts.size(); ++s) {
        draft.setRegionOwner(keyParts[s]->region, nodeIdOf(eachNode), static_cast<uint32_t>(2 + s));
        draft.setRegionResult(keyParts[s]->region, nodeIdOf(keyParts[s]->output));
    }
    for (size_t s = 0; s < condParts.size(); ++s) {
        draft.setRegionOwner(condParts[s]->region, nodeIdOf(eachNode), static_cast<uint32_t>(s));
        draft.setRegionResult(condParts[s]->region, nodeIdOf(condParts[s]->output));
    }
    chainStatement(eachNode, eachNode);
    writeRepetitionResultType(eachNode, valueType);
    LEAVE("EACH (keyed)");
    return eachNode;
}

node_handle_t Builder::visitEachNode(const GCT::node_ptr_t &gct) {
    ENTER("EACH");
    // A round has nowhere to leave a value: what it hands out is the round's own value, by
    // position, and the rounds are not ordered among themselves (design principles 4.2). A write to
    // a name the body does not declare would be read by the statement after the repetition whatever
    // the other rounds did -- on a parallel back end, while they are still running. The graph it
    // made was legal node by node and crossed the repetition's region, which a back end refuses;
    // the report belongs where the write is written
    // (docs/design/structures/delivery.cn.md 3.2).
    if (gct->eachForm() != camel::core::RepetitionForm::Comprehension) {
        reportEachRoundsWritingOutside(gct);
    }
    if (gct->eachHasKey()) {
        return visitKeyedEachNode(gct);
    }
    const EachCombiner combiner = eachJoinOf(gct);
    // A spread written where the body's value goes asks the EACH to put the round's whole run into
    // its value, where the round stands (docs/design/structures/join.cn.md 2). The body is a block
    // whose value is its last statement, so only that position is a round's run; a spread elsewhere
    // is an array literal's item or a call's rest argument and has its own position.
    bool spreadBody                          = false;
    GCT::node_ptr_t spreadRunExpr            = nullptr;
    const node_handle_t enclosingSpreadValue = spreadValue_;
    if (const GCT::node_ptr_t body = gct->eachBody(); body != nullptr) {
        const GCT::node_ptr_t bodyValue = body->type() == GCT::NodeKind::EXEC && body->size() > 0
                                              ? body->at(body->size() - 1)
                                              : body;
        if (bodyValue != nullptr && bodyValue->type() == GCT::NodeKind::SPRD) {
            spreadBody    = true;
            spreadRunExpr = bodyValue->at(0);
            spreadValue_  = nullptr;
        }
    }
    // The names the rounds are given. Several of them pair several sequences: the space is the
    // tuple of those sequences, and a round takes one element from each of them, the round after
    // the last one any of them has ending the repetition (docs/reference/repetition.cn.md
    // 2.2). Each name is a field of the round's tuple.
    const size_t nameCount = gct->eachNameCount();
    {
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < nameCount; ++i) {
            // A leaf that binds nothing takes a position and names nothing, so two of them are
            // not one name written twice (GCT::kDiscardName marks such a leaf).
            if (gct->eachElementName(i) == GCT::kDiscardName) {
                continue;
            }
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
    // so the position the EACH stands in does not reach it (design principles 7.1), exactly as for
    // a loop's sequence.
    node_handle_t sequence  = nullptr;
    node_handle_t spaceNode = nullptr;
    Type *spaceDeclaredType = nullptr;
    {
        ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
        spaceNode = valueNodeOf(visit(gct->eachSpace()));
        // The type the space declares, read before its runtime form: a stream value is encoded as
        // a function value, and the encoding is not the type. This is the type the port carries
        // and the one a reader of the graph asks for the space.
        spaceDeclaredType = nodeTypeOf(spaceNode);
        sequence          = functionValueOf(spaceNode, gct->eachSpace());
    }
    Type *spaceType = valueTypeOf(nodeTypeOf(sequence));

    // An interval written with an end left out names no integers, and a comprehension walks the
    // integers it names: `each for x in 1..` has no stop to count to, so the mistake is named
    // here, where the walk is written, and the value `1..` itself is not refused -- what a
    // subscript does with it is fill the end in from the array it slices (design principles 6.2).
    if (isOpenIntervalExpr(gct->eachSpace())) {
        diags_->of(SyntaxDiag::OpenIntervalHasNoFinishedEnd)
            .atOrigin(gct->eachSpace()->origin())
            .commit("each for");
        throw BuildAbortException();
    }

    // The space is an array, or a range. A range is iterated by index -- the element of a round is
    // the integer its two bounds and the round's number give, and no array of it is ever built
    // (design principles 6.2) -- so it is one form of the same node, not an array made first. The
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
    // The space is an array, a range, a stream, or a value `for` walks (design principles 4.3): a
    // string's code points, a map's pairs in key order, a tensor's rows, a value of a named type
    // whose module declares `operator for`. An array and a range keep the two forms of the node --
    // a range's element is computed from its bounds and the round's number, and no array of it is
    // built. Anything else is resolved by the one lookup a loop's `for` makes
    // (`iterableElements`), and the rounds are the elements of the array it answers.
    //
    // A space whose type is a stream is walked as one (design principles 5.1;
    // docs/reference/streams.cn.md sections 2 and 3): the port keeps the type it
    // declares, the element of a round is one element as it arrives, and its index is the
    // element's position in the stream (design principles 4.2). Nothing is added to the node for
    // it: the space port's type says the walk is over a stream, and the form of the iteration
    // space stays the array one, because a stream is not one of the forms that enumeration names.
    // A value that is not a stream but answers `for` with one is a space of the same shape, and
    // the node it answers takes the space port.
    const bool streamSpace =
        spaceDeclaredType != nullptr && spaceDeclaredType->code() == TypeCode::Stream;
    node_handle_t streamed = nullptr;
    node_handle_t space    = sequence;
    Type *spaceElements    = nullptr;
    if (!intervalSpace) {
        if (!streamSpace) {
            spaceElements =
                iterableElements(space, spaceType, gct->eachSpace(), streamed, "gir.each.space");
            if (spaceElements == nullptr) {
                diags_->of(SemanticDiag::ComprehensionSourceRefused)
                    .atOrigin(gct->eachSpace()->origin())
                    .commit(spaceType != nullptr ? spaceType->toString() : std::string("void"));
                throw BuildAbortException();
            }
            // The node an `__iter__` answer walks takes the space port; the answer's shape is the
            // delivery the type checker states (`EachFacts.stream`), not a reading of this node.
            sequence = streamed != nullptr ? streamed : space;
        } else {
            spaceElements = tt::as_ptr<StreamType>(spaceDeclaredType)->elemType();
            if (spaceType == nullptr || !spaceType->equals(spaceDeclaredType)) {
                setNodeType(sequence, spaceDeclaredType);
            }
        }
    }
    // A space that is a tuple of sequences is one space, taken by position (design repetition,
    // section 2): every round takes one element of each component, and the rounds end when any
    // component does, so an empty component is no round at all -- the same boundary an empty array
    // has as a space of its own.
    //
    // It is walked one of two ways, and the space's own shape says which. A tuple of counted
    // sequences (arrays, strings, ranges) has a count -- the shortest component's -- so the space
    // walked is `0 .. shortest - 1`, its element is the round's position, and each component is
    // read at that position inside the region of the round (`declarePorts` below): no array of a
    // range is built and the sequences are not paired up first. A tuple holding a stream has no
    // count to walk -- a stream's elements do not exist until one is asked for -- so the space is
    // handed over as it is written, the tuple itself: the counted components are read by the
    // round's own region on the graph, at the round's number, each stream component is pulled
    // through a consumption of its own and written into a port (`pullEveryComponent`), and the
    // repetition ends at the shortest counted component or at the first stream that has nothing
    // left. Nothing is counted here and no interval of positions is built for that space, and the
    // delivery follows it the way the repetition table says: a tuple with a stream component is
    // delivered as a stream (`docs/reference/repetition.cn.md` section 5).
    const bool tupleSpace = spaceType != nullptr && spaceType->code() == TypeCode::Tuple;
    const auto *spaceTuple = tupleSpace ? tt::as_ptr<TupleType>(spaceType) : nullptr;
    // Whether a component is a stream, i.e. whether the space is pulled rather than counted: one
    // flag, read from the space's type, because that is what says how a component is read.
    bool tuplePulls = false;
    if (tupleSpace) {
        for (size_t i = 0; i < spaceTuple->size(); ++i) {
            const Type *component = spaceTuple->typeAt(i);
            if (component != nullptr && component->code() == TypeCode::Stream) {
                tuplePulls = true;
                break;
            }
        }
    }
    // The rounds of a tuple holding a stream arrive as its elements do: the EACH walks a space
    // that is pulled. Its delivery is the one `EachFacts.stream` states below.
    // One read per component, from the component's own value and the round's position: an array
    // along its first dimension, a string by its code point at that position, and a range by its
    // two bounds
    // (`declarePorts` asks them, with the port as the position). One entry per field of the space,
    // and none for a stream field: a stream's element is a port the run fills, not a read.
    std::vector<std::function<node_handle_t(node_handle_t)>> tupleComponentRead;
    // The rounds' upper bound for a pulled tuple: the shortest counted component's count, or
    // nothing when every component is a stream (the rounds then end when one of the streams does).
    node_handle_t spaceCap = nullptr;
    if (tupleSpace) {
        if (nameCount != spaceTuple->size()) {
            // The head writes one name per sequence of the space, in that order: a count that does
            // not match has no order to give the names, and no component for one of them.
            diags_->of(SemanticDiag::TupleUnpackingCountMismatch).atOrigin(gct->origin()).commit();
            throw BuildAbortException();
        }
    }
    // A counted tuple: the components are read here, one per name, and the space walked is the
    // interval of the positions they share. A pulled tuple (one with a stream component) builds the
    // same reads for its counted components and hands the space over as it is written; the streams
    // are pulled by the run, and its rounds stop at `spaceCap` -- the shortest counted component --
    // or at the first stream that has nothing left.
    if (tupleSpace) {
        // A counted tuple: the components are read here, one per name, and the space walked is the
        // interval of the positions they share. A pulled tuple (one with a stream component) builds
        // the same reads for its counted components and hands the space over as it is written; the
        // streams are pulled by the run, and its rounds stop at `spaceCap` -- the shortest counted
        // component -- or at the first stream that has nothing left.
        node_handle_t count   = nullptr;
        const bool readsBuilt = tupleComponentCounts(
            spaceNode,
            spaceTuple,
            gct->eachSpace(),
            "gir.each.component",
            tupleComponentRead,
            count);
        if (!readsBuilt) {
            diags_->of(SemanticDiag::ComprehensionSourceRefused)
                .atOrigin(gct->eachSpace()->origin())
                .commit(spaceType->toString());
            throw BuildAbortException();
        }
        if (tuplePulls) {
            // The space is handed over as the tuple it is written as: the counted components are
            // read in the round's region at the round's number (`tupleComponentRead`), the streams
            // are pulled by the run, and `count` -- the shortest counted component, or nothing when
            // every component is a stream -- is the rounds' upper bound, linked as the EACH's own
            // input below. No interval of positions is built, because the space is not one.
            spaceCap = count;
        } else {
            // `0 .. count - 1`: the positions the components share. An interval of no round is no
            // round at all, which is what an empty component asks for.
            const data_ptr_t zero =
                tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(int64_t{0}));
            node_handle_t zeroNode = currGraph_->addStaticDataNode(zero);
            rememberConstant(zeroNode, zero);
            sequence  = intervalValue(zeroNode, count, gct->eachSpace());
            spaceNode = sequence;
        }
    }
    // A range that is not written `a .. b` (a parameter, a call's answer, a range built by
    // `to_range`) has no pair of bounds among its inputs: the rounds are then the integers
    // `0 .. range_count(r)`, and the element of round `k` is `range_nth(r, k)`, both read from the
    // value when the node runs. No array of the range is built, and the step is the range's own.
    const bool runtimeRange  = intervalSpace && nameCount == 1 && rangeCountGraph_ != nullptr &&
                               rangeNthGraph_ != nullptr &&
                               !intervalLiteralNodes_.contains(
                                   {currGraph_.get(), static_cast<uint32_t>(nodeIdOf(spaceNode))}) &&
                               !intervalLiteralNodes_.contains(
                                   {currGraph_.get(), static_cast<uint32_t>(nodeIdOf(sequence))});
    node_handle_t rangeValue = nullptr;
    if (runtimeRange) {
        rangeValue          = sequence;
        node_handle_t count = rangeHelperCall(rangeCountGraph_, {rangeValue}, gct->eachSpace());
        const data_ptr_t zero =
            tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(int64_t{0}));
        node_handle_t zeroNode = currGraph_->addStaticDataNode(zero);
        rememberConstant(zeroNode, zero);
        sequence  = intervalValue(zeroNode, count, gct->eachSpace());
        spaceNode = sequence;
    }
    // An interval written `a .. b` is the one the builder made a `:range/to_range` call for with
    // the step `1` -- the mark `intervalValue` leaves (builder_composition.cpp) -- and its two
    // bounds are that call's normal inputs: read from the graph rather than from the shape of the
    // source, so the same fact has one source here and in the EACH below. A comprehension that
    // collects its rounds hands them to the LOOP it is built as, which walks the interval itself
    // rather than an array of it. A range that is a value is not that: its step is its own, its
    // rounds are counted and its element read by `range_nth`, and it keeps the array form.
    node_handle_t intervalFrom = nullptr;
    node_handle_t intervalTo   = nullptr;
    // A counted tuple space's count is the interval's own upper bound and its lower bound is the
    // zero the builder wrote: the rounds are the positions every component has, walked as an
    // interval rather than through an array of the positions (`[f(x, y) for (x, y) in (xs, ys)]`
    // collects them). A pulled tuple has no such count and its space is the tuple itself, whose
    // inputs are its components and not an interval's two bounds.
    if (((tupleSpace && !tuplePulls) ||
         (intervalSpace && intervalLiteralNodes_.contains(
                               {currGraph_.get(), static_cast<uint32_t>(nodeIdOf(spaceNode))})))) {
        intervalFrom = currGraph_->normInputNodeOf(spaceNode, 0);
        intervalTo   = currGraph_->normInputNodeOf(spaceNode, 1);
        // The bounds of a range value are the two ends its declaration takes — `int?` — so the
        // number a round counts from is the payload of the optional, the read the scalar form of a
        // loop makes too (`rangeBoundNumber`), not a second one.
        intervalFrom = rangeBoundNumber(intervalFrom, gct);
        intervalTo   = rangeBoundNumber(intervalTo, gct);
    }
    // A round of a range is given the integer the bounds count: the element type of the array the
    // range stands for (the prelude's `to_array` gives `int[]`), so `x` in `[x for x in 0 .. 4]` is
    // an `int`, exactly as it is when the range is turned into an array. A space of any other kind
    // has the elements `iterableElements` answered: an array's own, or the ones a `__iter__`
    // overload gives for a string's code points or a map's pairs. A tuple space's round is the
    // round's number -- whether the components are counted or pulled -- so the port is an `int` and
    // the names are read from the components in the region (`declarePorts` below): a counted one at
    // the port's number, a pulled one from the port the run filled.
    Type *elementType = tupleSpace      ? Type::Int64()
                        : intervalSpace ? asArrayType(rangeArrayType())->firstDimensionElement()
                                        : spaceElements;

    // The body (and, when the rounds are told apart, the condition) is a region of this graph, and
    // the round's element is its port: the name the comprehension binds reads it, and the region
    // declares it so the graph says what the round is given. A tuple space's port carries the
    // round's position instead, and every name is read from its own component there, so the
    // question "does the element have a field per name" is that space's own count (asked above,
    // where the components are read) and not this one.
    if (!tupleSpace && nameCount > 1 &&
        (elementType->code() != TypeCode::Tuple ||
         tt::as_ptr<TupleType>(elementType)->size() != nameCount)) {
        diags_->of(SemanticDiag::TupleUnpackingCountMismatch).atOrigin(gct->origin()).commit();
        throw BuildAbortException();
    }
    const auto declarePorts = [&](ArmBuild &part) {
        if (tupleSpace && !tuplePulls) {
            // The round's position is the port, and a name stands for one component read at that
            // position: the reads are the ones built with the space (`tupleComponentRead`), made
            // here so that they run in the region of the round.
            node_handle_t port = currGraph_->addRegionPortNode(Type::Int64(), "$round");
            part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
            insertNode("$round", port);
            for (size_t i = 0; i < nameCount; ++i) {
                if (gct->eachElementName(i) == GCT::kDiscardName) {
                    continue;
                }
                node_handle_t access = tupleComponentRead[i](port);
                registerNodeOrigin(context_, access, gct, "gir.each.element");
                insertNode(gct->eachElementName(i), access);
            }
            part.ports.push_back(port);
            FunctionTypeFactory params;
            params.addNormArg("$round", Type::Int64(), false);
            params.setExitType(Type::Void());
            const std::vector<runtime::gc_node_ref_t> ids{nodeIdOf(port)};
            part.graph->edit().setRegionPorts(part.region, ids);
            part.graph->edit().setRegionParams(part.region, params.build());
            return;
        }
        if (tuplePulls) {
            // The round of a space written with a stream: the port carries the round's number
            // (every counted component's name reads it, on the graph, at that number), the second
            // port is the round's own number again -- the index the plan names beside the table,
            // which the run writes too -- and then one port per stream component, in the order the
            // space states them, which the run pulls and fills (`pullEveryComponent`). The order is
            // the plan's: the ports are the element, the index, then the stream components.
            node_handle_t roundPort = currGraph_->addRegionPortNode(Type::Int64(), "$round");
            part.graph->edit().setNodeRegion(nodeIdOf(roundPort), part.region);
            insertNode("$round", roundPort);
            part.ports.push_back(roundPort);
            node_handle_t indexPort = currGraph_->addRegionPortNode(Type::Int64(), "$index");
            part.graph->edit().setNodeRegion(nodeIdOf(indexPort), part.region);
            insertNode("$index", indexPort);
            part.ports.push_back(indexPort);
            FunctionTypeFactory params;
            params.addNormArg("$round", Type::Int64(), false);
            params.addNormArg("$index", Type::Int64(), false);
            for (size_t i = 0; i < spaceTuple->size(); ++i) {
                Type *componentType = spaceTuple->typeAt(i);
                if (componentType != nullptr && componentType->code() == TypeCode::Stream) {
                    const std::string name = "$stream" + std::to_string(i);
                    node_handle_t port     = currGraph_->addRegionPortNode(
                        tt::as_ptr<StreamType>(componentType)->elemType(),
                        name);
                    part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
                    part.ports.push_back(port);
                    params.addNormArg(
                        name,
                        tt::as_ptr<StreamType>(componentType)->elemType(),
                        false);
                    if (gct->eachElementName(i) != GCT::kDiscardName) {
                        // The name the head writes for this component is the element the run pulled
                        // into its port.
                        insertNode(gct->eachElementName(i), port);
                    }
                    continue;
                }
                if (gct->eachElementName(i) == GCT::kDiscardName) {
                    continue;
                }
                node_handle_t access = tupleComponentRead[i](roundPort);
                registerNodeOrigin(context_, access, gct, "gir.each.element");
                insertNode(gct->eachElementName(i), access);
            }
            params.setExitType(Type::Void());
            std::vector<runtime::gc_node_ref_t> ids;
            ids.reserve(part.ports.size());
            for (node_handle_t port : part.ports) {
                ids.push_back(nodeIdOf(port));
            }
            part.graph->edit().setRegionPorts(part.region, ids);
            part.graph->edit().setRegionParams(part.region, params.build());
            return;
        }
        node_handle_t port = currGraph_->addRegionPortNode(
            elementType,
            runtimeRange ? std::string("$round") : portName);
        part.graph->edit().setNodeRegion(nodeIdOf(port), part.region);
        insertNode(runtimeRange ? std::string("$round") : portName, port);
        if (runtimeRange) {
            // The name the program writes is the range's integer of this round.
            insertNode(portName, rangeHelperCall(rangeNthGraph_, {rangeValue, port}, gct));
        }
        part.ports.push_back(port);
        if (nameCount > 1) {
            const auto *tuple = tt::as_ptr<TupleType>(elementType);
            for (size_t i = 0; i < nameCount; ++i) {
                // The field a round is given at this position is the one the head names there. A
                // leaf that binds nothing has no name to give it, and the position it takes is
                // still the position of the field: the index walks the elements, not the names.
                if (gct->eachElementName(i) == GCT::kDiscardName) {
                    continue;
                }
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
        const size_t diagsBefore = diags_->count();
        try {
            bodyPart =
                buildArm(gct->eachBody(), {}, runtime::GCRegionKind::EachBody, [&](ArmBuild &part) {
                    declarePorts(part);
                });
        } catch (const BuildAbortException &) {
            // The element expression of a comprehension failed: the report names the element and
            // where it is, and says which comprehension's elements were being built -- the
            // secondary label an instance of a generic function carries (instantiateGeneric), so
            // the reader is told the element type beside the error.
            if (gct->eachForm() == camel::core::RepetitionForm::Comprehension) {
                diags_->addRelatedToErrorsFrom(
                    diagsBefore,
                    DiagLabel{
                        SourceRange{gct->eachBody()->origin()},
                        std::format(
                            "in a list comprehension whose elements have type '{}'",
                            elementType->toString()),
                        ""},
                    3);
            }
            throw;
        }
    }
    Type *resultType = bodyPart->exitType();
    // The run a spread round hands out: the body's value is the operand of its `...` (the
    // value-position case `Builder::dispatch` answers), and its element type is the EACH's value
    // element, not the run itself. A run that is not an array or a stream is the range/string side
    // of the spread rules, which this layer does not build yet; saying so is the compiler saying it
    // has no answer for a shape a program can write.
    Type *spreadRunType        = nullptr;
    Type *spreadRunElementType = nullptr;
    if (spreadBody) {
        const node_handle_t runValue = spreadValue_;
        spreadValue_                 = enclosingSpreadValue;
        spreadRunType = runValue != nullptr ? valueTypeOf(nodeTypeOf(runValue)) : nullptr;
        if (spreadRunType != nullptr && spreadRunType->code() == TypeCode::Array) {
            const auto *runArray = dynamic_cast<const ArrayType *>(spreadRunType);
            spreadRunElementType = runArray != nullptr ? runArray->firstDimensionElement()
                                                       : static_cast<Type *>(nullptr);
        } else if (spreadRunType != nullptr && spreadRunType->code() == TypeCode::Stream) {
            const auto *runStream = dynamic_cast<const StreamType *>(spreadRunType);
            spreadRunElementType =
                runStream != nullptr ? runStream->elemType() : static_cast<Type *>(nullptr);
        } else {
            diags_->of(SemanticDiag::SpreadRoundNotSequence)
                .atOrigin(
                    spreadRunExpr != nullptr && spreadRunExpr->origin() != 0
                        ? spreadRunExpr->origin()
                        : gct->origin())
                .commit(
                    spreadRunType != nullptr ? spreadRunType->toString()
                                             : std::string("this value"));
            throw BuildAbortException();
        }
    }
    // A body that gives no value has nothing to collect, and the repetition then keeps nothing:
    // its value is `void`, and it is a walk for its effect. That is the collecting join's own rule
    // about its value -- the value is the rounds' results, and `void` when a round gives none (the
    // join table of the repetition reference) -- so the join is the one the program wrote and only
    // the value's shape changes: no array of the rounds is made, and no element type is asked of
    // it. The rounds still run, and their effects still happen: a repetition is its region's
    // synchronous predecessor whatever its value is.
    const bool keepsNothing = resultType == nullptr || resultType->code() == TypeCode::Void;

    // A comprehension is the sugar for "the value of each round, by position", and its rounds are
    // ordered: it is built as the LOOP that collects them, whatever the space is, and the unordered
    // shape is a pass's answer for the rounds it can show do not meet (design principles 4.2). A
    // stream space is walked the same way: the LOOP pulls one element a round and its collected
    // value is the array of the rounds' results. Nothing is reported: the shape is the meaning the
    // program wrote, not a lowering it was talked out of, and a round that writes is no reason to
    // demote it either -- the LOOP it is built as already has the order a write would need. The
    // arms are built once, as the regions the ports and the reports need; the ordered lowering
    // takes the nodes they made and builds the LOOP's own regions from them, because a region's
    // kind cannot change once it is made.
    if (gct->eachForm() == camel::core::RepetitionForm::Comprehension) {
        const draft_node_ref_t first = condPart != nullptr
                                           ? std::min(bodyPart->firstNode, condPart->firstNode)
                                           : bodyPart->firstNode;
        const auto &draft            = currGraph_->transaction().graph();
        std::vector<draft_node_ref_t> made;
        for (draft_node_ref_t id = first; id < draft.nodeSlotCount(); ++id) {
            if (draft.alive(id)) {
                made.push_back(id);
            }
        }
        return buildCollectedLoop(
            gct,
            sequence,
            runtimeRange ? rangeValue : nullptr,
            intervalFrom,
            intervalTo,
            elementType,
            keepsNothing ? nullptr : resultType,
            bodyPart,
            condPart,
            made,
            std::string("comprehension"));
    }

    // The value is the rounds' results: one per round (by position), or one per round whose
    // condition holds, in the rounds' order (keep) or in the order the rounds finish (arrived). The
    // join comes from the combiner, the one place this builder decides it; nothing below names a
    // second source for the same fact.
    //
    // Delivery follows the position the repetition stands in: an array position takes the array of
    // the rounds' results, a stream position the stream they make as they arrive. Without a
    // position it follows the space (design principles 4.2, 5.4; the repetition reference, delivery
    // section): a space that is a stream -- written so, a tuple with a stream component, or a type
    // whose own `operator for` answers one -- is delivered as a stream, and a counted space as an
    // array. The type checker states that shape once (`EachFacts.stream`), from the same position,
    // space and run the builder walks; the builder reads it and names no second judgement.
    Type *valueElement = spreadBody ? spreadRunElementType : resultType;
    const gct::TypedTree::TypedNode *typed = typedRecordOf(gct);
    const gct::TypedTree::EachFacts *eachFacts =
        typed != nullptr && typed->each.has_value() ? &*typed->each : nullptr;
    const bool deliversStream = eachFacts != nullptr && eachFacts->stream;
    // An EACH has no state of its own: the value a stream it delivers ends with is the one its
    // iteration space ends with. A single stream hands its terminal over; a tuple space hands the
    // tuple of its components' terminals, a counted component handing the empty tuple; a counted
    // space itself ends with the empty tuple. An unstated terminal stays unstated.
    const auto terminalOfSpace = [](Type *space) -> Type * {
        if (space == nullptr) {
            return nullptr;
        }
        if (space->code() == TypeCode::Stream) {
            return static_cast<StreamType *>(space)->terminalType();
        }
        if (space->code() != TypeCode::Tuple) {
            return TupleType::create();
        }
        const auto *tuple = static_cast<TupleType *>(space);
        std::vector<Type *> parts;
        parts.reserve(tuple->size());
        for (size_t i = 0; i < tuple->size(); ++i) {
            Type *field = tuple->typeAt(i);
            if (field != nullptr && field->code() == TypeCode::Stream) {
                Type *terminal = static_cast<StreamType *>(field)->terminalType();
                if (terminal == nullptr) {
                    return nullptr;
                }
                parts.push_back(terminal);
            } else {
                parts.push_back(TupleType::create());
            }
        }
        return TupleType::create(parts);
    };
    Type *valueTerminal = deliversStream ? terminalOfSpace(spaceType) : nullptr;
    Type *valueType = keepsNothing
                          ? static_cast<Type *>(Type::Void())
                          : (deliversStream ? static_cast<Type *>(StreamType::create(
                                                  valueElement,
                                                  camel::core::sem::ResourceSignature{},
                                                  valueTerminal))
                                            : static_cast<Type *>(ArrayType::create(valueElement)));
    // A counted tuple space walks the interval `0 .. shortest - 1`, so it is the interval form of
    // the EACH too: the round's element is the round's number, and the components are read at it in
    // the body (the port is that number). A pulled tuple space is the tuple itself, so it keeps the
    // array form: the space is one value, and the round's number and the pulled elements are bound
    // by the run.
    node_handle_t eachNode = currGraph_->addRegionEachNode(
        combiner.join,
        (intervalSpace || (tupleSpace && !tuplePulls)) ? 1 : 0,
        valueType);
    registerNodeOrigin(context_, eachNode, gct, "gir.each");
    stampPermissions(eachNode);
    linkNodes(LinkType::Norm, sequence, eachNode);
    // A range's two bounds are the EACH's own normal inputs, after the space: the round's element
    // is computed from them and the round's number, and no array of the range is ever built
    // (design principles 6.2). They are read from the graph -- the normal inputs of the space's
    // `:range/to_range` -- rather than from the shape of the source, so the same fact has one
    // source. The order is fixed: input 0 is the space, 1 the lower bound, 2 the upper bound, and
    // an array space has only input 0 (exec_plan.cpp reads them in that order). A counted tuple
    // space's count is the interval's own upper bound, so its rounds are read the same way.
    if (intervalSpace || (tupleSpace && !tuplePulls)) {
        for (size_t bound = 0; bound < 2; ++bound) {
            if (node_handle_t edge = currGraph_->normInputNodeOf(spaceNode, bound)) {
                linkNodes(LinkType::Norm, edge, eachNode);
            }
        }
    }
    // A pulled tuple's upper bound is its counted components' shortest, computed above: it is the
    // EACH's own input after the space, and a space of streams only has none to link -- its rounds
    // end when one of the streams does, and that is a different state from a bound of 0.
    if (tuplePulls && spaceCap != nullptr) {
        linkNodes(LinkType::Norm, spaceCap, eachNode);
    }
    // The With inputs are the results of the regions (the body's, then the condition's) and the
    // slot the rounds are counted in; the regions are the node's own, the condition at index 0 and
    // the body at index 1 (graph_view's regionsOwnedBy reads them in that order).
    linkNodes(LinkType::With, bodyPart->output, eachNode);
    if (condPart) {
        linkNodes(LinkType::With, condPart->output, eachNode);
    }
    linkNodes(LinkType::With, currGraph_->addRegionPortNode(Type::Int64(), ""), eachNode);
    auto &draft = currGraph_->transaction().edit();
    draft.setRegionOwner(bodyPart->region, nodeIdOf(eachNode), 1);
    draft.setRegionResult(bodyPart->region, nodeIdOf(bodyPart->output));
    if (spreadBody) {
        // The round's exit hands out a run: the region keeps that fact (`GCRegionExit`), which the
        // plan reads to know the EACH's value joins the runs element by element.
        draft.setRegionExit(bodyPart->region, runtime::GCRegionExit::Spread);
    }
    if (condPart) {
        draft.setRegionOwner(condPart->region, nodeIdOf(eachNode), 0);
        draft.setRegionResult(condPart->region, nodeIdOf(condPart->output));
    }
    chainStatement(eachNode, eachNode);
    writeRepetitionResultType(eachNode, valueType);
    LEAVE("EACH");
    return eachNode;
}

node_handle_t
Builder::buildEachValue(const GCT::node_ptr_t &gct, const node_handle_t &space, Type *resultType) {
    // The space is a stream and the value is the array its positions make: the rounds are pulled
    // from the space, and the array is what the conversion asks the repetition for. The join is the
    // collecting one -- the positions are the value, by position -- and no condition tells the
    // rounds apart, because the conversion takes all of them (repetition 2.1, streams 1).
    ENTER("EACH");
    node_handle_t elementPort{};
    arm_ptr_t body = buildArm(
        gct,
        [&] { return elementPort; },
        runtime::GCRegionKind::EachBody,
        [&](ArmBuild &part) {
            // A body that is the element itself: one port, and that port is the value the region
            // hands back. Every EACH body is built here, so the node has one construction whatever
            // wrote it, and a conversion's body is the smallest one of them.
            elementPort = currGraph_->addRegionPortNode(resultType, std::string("$element"));
            part.graph->edit().setNodeRegion(nodeIdOf(elementPort), part.region);
            part.ports.push_back(elementPort);
            FunctionTypeFactory params;
            params.addNormArg("$element", resultType, false);
            params.setExitType(Type::Void());
            const std::vector<runtime::gc_node_ref_t> ids{nodeIdOf(elementPort)};
            part.graph->edit().setRegionPorts(part.region, ids);
            part.graph->edit().setRegionParams(part.region, params.build());
        });
    // The value is an array, not a stream: a stream space hands its positions to the repetition a
    // round at a time, and this is the one form that says the positions are a value here, taken as
    // they come. The node's type is the answer, and the plan reads the delivery from it (a stream
    // delivers, an array collects) -- there is no second statement of the same fact.
    Type *valueType = ArrayType::create(resultType);
    node_handle_t eachNode =
        currGraph_->addRegionEachNode(runtime::EachJoin::Collect, /*spaceForm=*/0, valueType);
    registerNodeOrigin(context_, eachNode, gct, "gir.each");
    stampPermissions(eachNode);
    linkNodes(LinkType::Norm, space, eachNode);
    // The With inputs are the results of the regions and the slot the rounds are counted in; this
    // form has no condition region, so the body is the node's only region and it sits at index 1
    // (graph_view's regionsOwnedBy reads the condition first, whether or not there is one).
    linkNodes(LinkType::With, body->output, eachNode);
    linkNodes(LinkType::With, currGraph_->addRegionPortNode(Type::Int64(), ""), eachNode);
    auto &draft = currGraph_->transaction().edit();
    draft.setRegionOwner(body->region, nodeIdOf(eachNode), 1);
    draft.setRegionResult(body->region, nodeIdOf(body->output));
    chainStatement(eachNode, eachNode);
    LEAVE("EACH");
    return eachNode;
}

node_handle_t Builder::visitLoopNode(const GCT::node_ptr_t &gct) {
    // A loop whose space is a stream reads its space through the loop's own framework (the plan
    // gives it a cursor slot), so the rounds are pulls of the space and nothing collects them
    // where they are made. Which form the loop hands on -- a stream of the rounds or an array of
    // its states -- is the type stage's record (`LoopFacts.stream`, read below), an array of the
    // round's run or a stream of its elements for a spread round as for every other.
    ENTER("LOOP");
    // The type stage's record of this loop: its states (the declared ones, then the `var`s it
    // carries), the round's element types, and whether the value it hands out is a stream. The
    // parts the stage leaves empty keep the answer the graph is built from.
    const gct::TypedTree::TypedNode *typed = typedRecordOf(gct);
    const gct::TypedTree::LoopFacts *loopFacts =
        typed != nullptr && typed->loop.has_value() ? &*typed->loop : nullptr;
    using camel::core::LoopKind;
    const LoopKind kind    = gct->loopKind();
    const size_t k         = gct->loopStateCount();
    const bool hasIterable = camel::core::loopHasIterable(kind);

    // A spread written where the body's value goes asks the repetition to put the round's whole
    // segment into what it hands out, where the round stands (docs/design/structures/join.cn.md 2).
    // A loop whose head declares a state has no such position: every round hands on the next
    // state, and a state is one value. A loop without one hands out the run its round's body
    // gives: the rounds' runs join in round order, which the region records as its exit's kind
    // (`GCRegionExit::Spread`) and the plan carries as one collection slot. The body is a block
    // whose value is its last statement, and a spread in any other position is a call's rest
    // argument or an array literal's item, which have their own positions and their own rules --
    // so only the body's value is asked here.
    bool spreadBody = false;
    GCT::node_ptr_t spreadRunExpr = nullptr;
    // A spread written in this body stands for this round, and one written in a body inside it
    // stands for that one: the value the operand is built as is kept while the body is built and
    // the enclosing one is put back after (spreadValue_).
    const node_handle_t enclosingSpreadValue = spreadValue_;
    if (const GCT::node_ptr_t body = gct->loopBody(); body != nullptr) {
        const GCT::node_ptr_t bodyValue = body->type() == GCT::NodeKind::EXEC && body->size() > 0
                                              ? body->at(body->size() - 1)
                                              : body;
        if (bodyValue != nullptr && bodyValue->type() == GCT::NodeKind::SPRD) {
            if (k != 0) {
                diags_->of(SemanticDiag::LoopStateBodySpread)
                    .atOrigin(bodyValue->origin())
                    .commit();
                throw BuildAbortException();
            }
            spreadBody    = true;
            spreadRunExpr = bodyValue->at(0);
            spreadValue_  = nullptr;
        }
    }

    // The names of the head are declared once, together (design principles 4.3).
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
    // cases/linear/loops/zero_leaf_state.cml). A loop state that starts as the empty array has no
    // type of its own: it is stated at the head, and a state whose first value is left without a
    // type is reported as untyped.
    const auto literalEnters = [&](const GCT::node_ptr_t &expr, Type *type) -> bool {
        if (expr == nullptr || type == nullptr || asTagged(type) != nullptr) {
            return false;
        }
        const std::optional<literal::Value> exact = literalValueOfExpr(expr);
        return exact.has_value() && literal::kindEnters(*exact, type);
    };

    // The first values and the array: evaluated once, where the loop is (they do not see the
    // names of the head). The loop's value is the sequence of its rounds -- the state itself for
    // one state, the tuple of the states for several -- so each first value stands at the
    // sequence's element, or at the component of that element tuple, and a numeric literal
    // written there takes that type (design principles 7.1): `let ns: f32.. = loop s = 0.0
    // while s < 3.0 do s + 1.0` is a loop of `f32`, and the body's and the condition's literals
    // follow from the state's type. A state written as the empty literal is not typed by the
    // loop's position: an empty array has no type of its own, so the head states the state's type
    // (`loop acc: int[] = []`), and a state left without one is reported untyped. A state whose
    // first value is anything else keeps its own type, whatever the position says.
    std::vector<Type *> stateExpected(k, nullptr);
    std::vector<bool> literalAtPosition(k, false);
    // The head may state the type of any of its states (`loop acc: int[] = []`): a stated state
    // has that type, its first value has to be held by it, and its next value is checked against
    // it; a state that writes no type takes the type of its first value. A partial head is how a
    // loop mixes a type it needs written with one its first value gives.
    std::vector<Type *> statedTypes(k, nullptr);
    for (size_t j = 0; j < k; ++j) {
        const GCT::node_ptr_t stated = gct->loopStateType(j);
        statedTypes[j]               = stated == nullptr ? nullptr : stated->dataType();
    }
    // A state written as the empty array literal (`loop acc = []`) has no type of its own and the
    // loop's position must not give it one: the empty literal stays untyped, so only a type the
    // head states can hold it. It is the one literal that does not enter the position it is
    // written at.
    const auto emptyArrayInitial = [](const GCT::node_ptr_t &expr) {
        if (expr == nullptr || expr->type() != GCT::NodeKind::DATA || expr->data() == nullptr) {
            return false;
        }
        const auto array = std::dynamic_pointer_cast<ArrayData>(expr->data());
        return array != nullptr && array->raw().empty();
    };
    if (expectedValueType_ != nullptr) {
        Type *position = valueTypeOf(expectedValueType_);
        for (size_t j = 0; j < k; ++j) {
            // The loop's value is the sequence of the states, so a position states one state's
            // type as the sequence element and several as the components of that element tuple.
            Type *state = camel::compile::typecheck::loop_types::stateExpected(position, k, j);
            if (state == nullptr) {
                continue;
            }
            if (k == 1) {
                if (!emptyArrayInitial(gct->loopInitial(j))) {
                    stateExpected[j]     = state;
                    literalAtPosition[j] = literalEnters(gct->loopInitial(j), state);
                }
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
    for (size_t j = 0; j < k; ++j) {
        const auto &expr   = gct->loopInitial(j);
        Type *loopExpected = statedTypes[j] != nullptr ? statedTypes[j] : stateExpected[j];
        node_handle_t node;
        {
            ExpectedValueScope stateScope(expectedValueType_, loopExpected);
            // A literal in the position is made in the position's type; the empty literal is
            // left as it is and takes that type below.
            node_handle_t built{};
            if (literalAtPosition[j] || statedTypes[j] != nullptr) {
                built = visitInPosition(expr, loopExpected);
            } else {
                built = valueNodeOf(visit(expr));
            }
            node = functionValueOf(built, expr);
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
            // The first value gives no type the state can have.
            if (statedTypes[j] != nullptr) {
                // The head stated the type, and the first value gives none that it holds.
                diags_->of(SemanticDiag::LoopStateTypeMismatch)
                    .atOrigin(expr->origin())
                    .commit(
                        gct->loopStateName(j),
                        type ? type->toString() : std::string("void"),
                        statedTypes[j]->toString());
                throw BuildAbortException();
            } else {
                diags_->of(SemanticDiag::LoopStateWithoutType)
                    .atOrigin(expr->origin())
                    .commit(gct->loopStateName(j), type ? type->toString() : std::string("void"));
                throw BuildAbortException();
            }
        } else if (statedTypes[j] != nullptr && !statedTypes[j]->assignableFrom(type)) {
            // The state's type is the one the head states, and the first value has to be held by
            // it: the value the state starts from is the value it has.
            diags_->of(SemanticDiag::LoopStateTypeMismatch)
                .atOrigin(expr->origin())
                .commit(gct->loopStateName(j), type->toString(), statedTypes[j]->toString());
            throw BuildAbortException();
        }
        emptyInitial[j] = isEmptyArrayLiteral(node);
        initial.push_back(node);
        Type *stateType = statedTypes[j] != nullptr ? statedTypes[j] : type;
        // The type stage records the state's type: the written head type, else the type of a
        // first value that has one, else the type the loop's position gives it.
        if (loopFacts != nullptr && j < loopFacts->states.size() && !loopFacts->states[j].carried &&
            loopFacts->states[j].type != nullptr) {
            stateType = loopFacts->states[j].type;
        }
        stateTypes.push_back(stateType);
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
        // a statement branch (a merge) or a loop body (that head's value) -- in the order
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
                // about, and the builder's own rebuilds (`Rebuilt`) are not the program's
                // writes.
                // The name a statement of the body writes: the target itself, or -- a path (`v[i] =
                // e`, `v.f = e`) -- the variable the path starts at. A path writes the whole
                // variable: this lowering rebuilds it as a new version of that variable
                // (`pathAssignmentOf`), so the name to carry is the root of the path, and it goes
                // into the set `x = e` goes into. A cell path (the other lowering) is a store into
                // the cell and stays out of this set, which is why the walk only runs on the SSA
                // path.
                // The name a statement of the body writes: `writtenNameOf`, which is the root of a
                // path (`v`, `v.f`, `v[i]`) -- the same answer the repetition's write report asks
                // for, so the two cannot disagree about which name a statement writes.
                const GCT::Node *writtenName = writtenNameOf(node);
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
                if ((node->type() == GCT::NodeKind::LINK || node->type() == GCT::NodeKind::WITH)) {
                    for (size_t argument = 1; argument < node->size(); ++argument) {
                        const GCT::Node *place = placeRootOf(node->at(argument));
                        if (place == nullptr || !argumentMayWriteBack(node, argument, {})) {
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
            if (!nodeAt(name).has_value()) {
                continue;
            }
            // The name stands for a value: the body's name is the port, and the head carries
            // whatever the body wrote.
            const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
            const node_handle_t value  = ssa_.valueOf(entry);
            if (entry == nullptr || value == nullptr) {
                continue;
            }
            Type *stored = entry->type != nullptr ? entry->type : valueTypeOf(nodeTypeOf(value));
            if (stored == nullptr || stored->code() == TypeCode::Void) {
                continue;
            }
            node_handle_t start = underTheCopy(value);
            if (start == nullptr) {
                continue;
            }
            carried.push_back(LoopCarriedState{start, name, nullptr});
            stateTypes.push_back(stored);
            initial.push_back(start);
            emptyInitial.push_back(false);
        }
    }
    node_handle_t sequence    = nullptr;
    node_handle_t spaceDirect = nullptr;
    Type *elementType      = nullptr;
    // Whether the loop walks an interval as the interval it is (the counted form) instead of
    // pulling a stream of it: a finite range is a finite iteration space, so its two ends are the
    // rounds' count and every form of the repetition that walks one -- the `loop` statement here
    // and the comprehension in `visitEachNode` -- writes it the same way (design principles 6.2).
    bool intervalIterable = false;
    // The space is several sequences written as one tuple (`for (x, y) in (a, b)`): a round takes
    // the element each component has at that position, and the components are read in the round's
    // region (`declarePorts`) rather than by the run. `tupleComponentRead` holds one read per
    // component, keyed by the round's position, and `tupleRoundType` is what a round's element is
    // -- the tuple of the components' element types -- for a head that takes it as one name.
    bool tupleSpace      = false;
    bool streamSpace     = false;
    Type *tupleRoundType = nullptr;
    // The tuple the space is written as, when it is several sequences: its components in the order
    // the program states them, and the type the round's ports are declared from. A head that writes
    // a name per component reads its own component's read; a component that is a stream has a port
    // of the round's own instead (`declarePorts` below).
    const TupleType *tupleSpaceType = nullptr;
    std::vector<std::function<node_handle_t(node_handle_t)>> tupleComponentRead;
    // The rounds' upper bound of a space of several sequences, when the run pulls its streams: the
    // shortest counted component, linked after the space as the loop's second normal input (the
    // plan reads it there, and the loop ends its rounds at it: `ExecLoop::spaceCap`). Nothing when
    // every component is a stream, which has no count to give.
    node_handle_t tupleSpaceCap = nullptr;
    // The names the round's ports have when the space is several sequences: the round's position,
    // then one per stream component (`$stream0`, `$stream1`, ... in the order the space states
    // them). A name the program wrote is not one of these -- it is read from the components -- so
    // the region's parameters are these and the head's names are nodes in the region.
    std::vector<std::string> tupleStreamPortNames;
    // The range's value when the space is a range that is a value: the rounds walked are the
    // rounds' numbers and the name the arm writes is `range_nth` of the round.
    node_handle_t rangeValue = nullptr;
    // The elements of the sequence are the rounds, resolved in one place for the two repetitions
    // (`iterableElements`): an array's own along its first dimension, or the array a `__iter__`
    // overload answers for a string, a map, a tensor or a value of a named type.
    // `for i in a..b` reads the value the interval is (design principles 6.2, 7.4): the library's
    // `Range`, whose two bounds are its normal inputs once the builder has made the interval a
    // `:range/to_range` call (`intervalValue`, builder_composition.cpp). A finite range is an
    // iteration space of a known count -- `(b - a + step - 1) / step` -- so the loop walks it as
    // the counted form of a LOOP and gives a round `from + round`; no array of the range is built
    // and no stream of it is pulled. A range held in a value has the same count, read from the
    // value when the node runs (`range_count`), so it is the counted form too.
    if (hasIterable) {
        const auto &expr = gct->loopSequence();
        Type *spaceDeclaredType = nullptr;
        // A walk that counts the rounds of an interval written with an end left out has no stop to
        // count to: `loop s = 0 for x in 1.. do …` is refused where the walk is written, the same
        // judgement the comprehension makes (visitEachNode). A head that also writes a `while`
        // counts to a condition of its own, so only the head with none is refused, and the value
        // `1..` itself is not (design principles 6.2).
        if (isOpenIntervalExpr(expr) && !camel::core::loopHasCondition(kind)) {
            diags_->of(SyntaxDiag::OpenIntervalHasNoFinishedEnd)
                .atOrigin(expr->origin())
                .commit("for");
            throw BuildAbortException();
        }
        {
            // The sequence is not the loop's value, so the position the loop stands in does not
            // reach it (design principles 7.1): its literals have the types they are written with.
            ExpectedValueScope sequenceScope(expectedValueType_, nullptr);
            const node_handle_t spaceValue = valueNodeOf(visit(expr));
            // The type the space declares, read before its runtime form: a stream value is encoded
            // as a function value, and the encoding is not the type. The declared type is the
            // node's own, taken before any value-type reading turns the value into the form it is
            // written with; the space is the value the program named, so this type is what the
            // graph and the loop machinery read.
            spaceDeclaredType = nodeTypeOf(spaceValue);
            sequence          = functionValueOf(spaceValue, expr);
        }
        Type *sequenceType = valueTypeOf(nodeTypeOf(sequence));
        streamSpace        = sequenceType != nullptr && sequenceType->code() == TypeCode::Stream;
        // The interval is the value the builder made of the `..` link (`intervalValue`,
        // builder_composition.cpp), and its two bounds are that value's first two inputs: read
        // from the graph rather than from the shape of the source, so the same fact has one
        // source here and in the comprehension. The pair of bounds is a FILL because that is what
        // a reader of the graph asks for them (`GCGraph::intervalBoundsOf`), and the kind is the
        // type it makes. The ends are the record's `int?` fields, so the number a round counts is
        // the payload of the optional (`rangeBoundNumber`), not the box.
        if (sequenceType != nullptr && rangeValueType() != nullptr &&
            sequenceType->equals(rangeValueType()) &&
            intervalLiteralNodes_.contains(
                {currGraph_.get(), static_cast<uint32_t>(nodeIdOf(sequence))})) {
            node_handle_t intervalFrom = currGraph_->normInputNodeOf(sequence, 0);
            node_handle_t intervalTo   = currGraph_->normInputNodeOf(sequence, 1);
            intervalFrom               = rangeBoundNumber(intervalFrom, expr);
            intervalTo                 = rangeBoundNumber(intervalTo, expr);
            if (intervalFrom != nullptr && intervalTo != nullptr) {
                Type *boundsType = TupleType::create({Type::Int64(), Type::Int64()});
                const slot_t shape = camel::core::rtdata::toSlot(
                    ::Tuple::create(2, staticValueAllocator(currGraph_)));
                auto &draft        = currGraph_->transaction().edit();
                node_handle_t tmpl = draft.ref(draft.materializeStaticValue(shape, boundsType));
                sequence           = fillNodeOf(tmpl, boundsType, {intervalFrom, intervalTo});
                // A round is given the integer the bounds count: the element type of the array the
                // range stands for (the prelude's `to_array` gives `int[]`), so `i` in
                // `for i in 0 .. n` is an `int`, exactly as it is for the comprehension.
                elementType      = asArrayType(rangeArrayType())->firstDimensionElement();
                intervalIterable = true;
            }
        }
        // A range that is a value -- a parameter, a call's answer, one `to_range` built -- has no
        // pair of bounds among the head's own inputs to read, and it is still walked by index: the
        // rounds are `0 .. range_count(r)` and the element of round `k` is `range_nth(r, k)`, both
        // read from the value when the node runs, so no array of the range is built and no stream
        // of it is pulled. The rounds walked are the rounds' numbers, and the arm writes the
        // range's integer of that round (`declarePorts`); the EACH form reads a range value the
        // same two ways (visitEachNode), because a range is one iteration space however it is
        // spelled (design principles 6.2).
        if (!intervalIterable && sequenceType != nullptr && rangeValueType() != nullptr &&
            sequenceType->equals(rangeValueType()) && rangeCountGraph_ != nullptr &&
            rangeNthGraph_ != nullptr) {
            rangeValue          = sequence;
            node_handle_t count = rangeHelperCall(rangeCountGraph_, {rangeValue}, expr);
            const data_ptr_t zero =
                tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(int64_t{0}));
            node_handle_t zeroNode = currGraph_->addStaticDataNode(zero);
            rememberConstant(zeroNode, zero);
            // The pair of bounds is `0` and the range's count, in the same shape the interval
            // written in the head takes: a round is then the round's own number.
            Type *boundsType = TupleType::create({Type::Int64(), Type::Int64()});
            const slot_t shape =
                camel::core::rtdata::toSlot(::Tuple::create(2, staticValueAllocator(currGraph_)));
            auto &draft        = currGraph_->transaction().edit();
            node_handle_t tmpl = draft.ref(draft.materializeStaticValue(shape, boundsType));
            sequence           = fillNodeOf(tmpl, boundsType, {zeroNode, count});
            elementType        = asArrayType(rangeArrayType())->firstDimensionElement();
            intervalIterable   = true;
        }
        // `for x in s` where `s` is a stream is an ordinary LOOP whose space is the value, whatever
        // the value's form: a sequence holds its elements already and answers a position, a region
        // computes them by running the construct it names, and a value that is a function value is
        // one call. The plan gives such a loop a cursor slot and the round's element is one pull
        // through it (`exec_plan.cpp`, `ExecLoop::cursorSlot`; `loop_frame.h`, `loopBegin` and
        // `loopTest`), so no form of the space is written into the graph and a space that is a name
        // or a parameter reads the same as one that is a call.
        //
        // A loop that carries no state is the same loop: it makes the same rounds, and it hands on
        // the body's values as its sequence when the body has a value (`unfold` walks the pairs it
        // makes that way). What a repetition hands on is decided by the space
        // and the body, not by whether the head also carries state, so the space is read here for
        // both.

        // A stream space is walked through a cursor slot (below): that is what the space makes,
        // not the form the loop hands out -- `LoopFacts.stream` says that.
        const bool declaredStreamSpace = !intervalIterable && spaceDeclaredType != nullptr &&
                                         spaceDeclaredType->code() == TypeCode::Stream;
        if (declaredStreamSpace) {
            // Every loop whose space is a stream is an ordinary LOOP: the plan gives it a cursor
            // slot, and the round's element is one pull of the space the loop's own framework holds
            // the position of (`exec_plan.cpp`, `ExecLoop::cursorSlot`; `loop_frame.h`, `loopBegin`
            // and `loopTest`). What a pull is depends on the value's form, and the loop's framework
            // asks the value where it runs: a sequence answers a position, a region runs its own
            // construct, and a value that is a function value is one call of it. No form of the
            // space is written into the graph, so a space that is a name or a parameter reads the
            // same as one that is a call: the value is a recipe and the consumption is the
            // reader's (design principles 5.3).
            // A round's `x` is one element of the stream, and the space's type states it.
            elementType =
                static_cast<camel::core::type::StreamType *>(spaceDeclaredType)->elemType();
            // The node stands for the value the program named. When reading the value's runtime
            // form gave the node another type, the declared one is what it carries: the form is the
            // value's, not the node's type, and a reader of the graph asks the space its type.
            if (sequenceType == nullptr || !sequenceType->equals(spaceDeclaredType)) {
                setNodeType(sequence, spaceDeclaredType);
            }
        }
        if (!intervalIterable && !declaredStreamSpace) {
            node_handle_t streamed = nullptr;
            elementType = iterableElements(sequence, sequenceType, expr, streamed, "gir.loop.iter");
            // A walk that answers a stream is walked as that stream: the answer is the recipe and a
            // round is one pull of it, which is the machine a space whose type is a stream takes,
            // and the machine an `each` reads the same answer with (visitEachNode). Nothing in the
            // standard library answers a stream -- a range declares no `for` and is walked by index
            // -- so this form is one a module writes, and it is the form the loop reads it by.
            if (elementType == nullptr) {
                diags_->of(SemanticDiag::LoopSequenceNotIterable)
                    .atOrigin(expr->origin())
                    .commit(
                        sourceTextOf(expr),
                        sequenceType != nullptr ? sequenceType->toString() : std::string("void"));
                throw BuildAbortException();
            }
            if (streamed != nullptr) {
                // A sequence that answers with a stream is walked the way a stream is: the space of
                // the repetition is the stream the answer names, and the plan gives it a cursor
                // slot its rounds pull through (`exec_plan.cpp`, `ExecLoop::cursorSlot`;
                // `loop_frame.h`, `loopBegin` and `loopTest`), exactly as for a space declared as a
                // stream. The answer is a recipe and no callable value -- `Stream` and `Function`
                // are unrelated runtime forms (`camel/core/rtdata/stream.h`,
                // `camel/core/rtdata/func.h`) -- so a round is not a CALL of it: that read a recipe
                // as a function, which crashed every back end.
                Type *streamType = valueTypeOf(nodeTypeOf(streamed));
                if (streamType != nullptr && streamType->code() == TypeCode::Stream) {
                    sequence          = streamed;
                    sequenceType      = streamType;
                    spaceDeclaredType = streamType;
                    elementType       = static_cast<StreamType *>(streamType)->elemType();
                    if (!nodeTypeOf(streamed)->equals(streamType)) {
                        setNodeType(streamed, streamType);
                    }
                }
            }
        }
        // A space written as several sequences is one iteration space, taken by position (design
        // repetition 2.1): a round takes one element of every component, and a component that is a
        // stream is pulled one element per round. A counted space -- one of arrays, strings and
        // ranges -- has as many rounds as its shortest component has positions, so it is the
        // counted form of a LOOP: the nodes that read each component at a position are built here,
        // once, and the space the loop walks is `0 .. shortest - 1`, which is the pair a range is.
        // The round's element is that position and the body's region reads the components at it
        // (`declarePorts` below), so no tuple of the components and no array of them is built per
        // round. A space holding a stream has no such count -- a stream's rounds are the run's --
        // and the space is handed over as the tuple it is written as: the run pulls the stream
        // components into ports of the round's region, the counted ones are read there at the
        // round's number, and the shortest counted component is linked after the space as the
        // rounds' upper bound (a space of streams only has none).
        tupleSpace =
            !intervalIterable &&
            !(spaceDeclaredType != nullptr && spaceDeclaredType->code() == TypeCode::Stream) &&
            sequenceType != nullptr && sequenceType->code() == TypeCode::Tuple;
        // The type stage's round element: the sequence's element, or -- for a head that writes
        // one name over a space of several sequences -- the tuple of the components' elements.
        // A head that names the components one by one reads each at the round's position
        // (`declarePorts` below), and a one-component tuple space stays the tuple it is written
        // as, so both keep the reads they are built from.
        if (loopFacts != nullptr && gct->loopElementCount() == 1 &&
            loopFacts->elements.size() == 1 && loopFacts->elements[0] != nullptr &&
            (!tupleSpace || static_cast<const TupleType *>(sequenceType)->size() > 1)) {
            elementType = loopFacts->elements[0];
        }
        if (tupleSpace) {
            const auto *spaceTuple = static_cast<const TupleType *>(sequenceType);
            bool hasStream         = false;
            for (size_t i = 0; i < spaceTuple->size(); ++i) {
                Type *componentType = spaceTuple->typeAt(i);
                if (componentType != nullptr && componentType->code() == TypeCode::Stream) {
                    hasStream = true;
                }
            }
            if (hasStream) {
                streamSpace = true;
            }
            node_handle_t count   = nullptr;
            const bool readsBuilt = tupleComponentCounts(
                sequence,
                spaceTuple,
                expr,
                "gir.loop.component",
                tupleComponentRead,
                count);
            if (!readsBuilt) {
                diags_->of(SemanticDiag::LoopSequenceNotIterable)
                    .atOrigin(expr->origin())
                    .commit(sourceTextOf(expr), spaceTuple->toString());
                throw BuildAbortException();
            }
            if (gct->loopElementCount() > 1 && gct->loopElementCount() != spaceTuple->size()) {
                // The head writes one name per sequence of the space, in that order: a count that
                // does not match has no order to give the names, and no component for one of them
                // (the same judgement an `each` makes of the same space).
                diags_->of(SemanticDiag::TupleUnpackingCountMismatch)
                    .atOrigin(gct->origin())
                    .commit();
                throw BuildAbortException();
            }
            tupleSpaceType = spaceTuple;
            // The tuple a round's element is, for a head that takes it as one name: what
            // `iterableElements` answered for the space, before the space is taken apart below.
            tupleRoundType = elementType;
            if (!hasStream) {
                // `0 .. count - 1`: the positions the components share. The pair is the pair a
                // range is, built the way the range path builds it, so the plan reads the space's
                // two bounds from the node and no call is made for a value nothing names. An empty
                // component asks for no round, which is what `0 .. -1` is.
                const data_ptr_t zero =
                    tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(int64_t{0}));
                node_handle_t zeroNode = currGraph_->addStaticDataNode(zero);
                rememberConstant(zeroNode, zero);
                Type *boundsType = TupleType::create({Type::Int64(), Type::Int64()});
                const slot_t shape = camel::core::rtdata::toSlot(
                    ::Tuple::create(2, staticValueAllocator(currGraph_)));
                auto &draft        = currGraph_->transaction().edit();
                node_handle_t tmpl = draft.ref(draft.materializeStaticValue(shape, boundsType));
                sequence           = fillNodeOf(tmpl, boundsType, {zeroNode, count});
                elementType        = Type::Int64();
                intervalIterable   = true;
            } else {
                // The space is handed over as it is written, and its bound is linked after it (the
                // loop node is built below). The first port of the round is the round's number,
                // which is what the region reads the counted components at.
                elementType   = Type::Int64();
                tupleSpaceCap = count;
            }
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
        // The ports the round's element part declares: the round's position, then one per stream
        // component -- the names the run writes into, not the names the program wrote (those are
        // read from the components inside the region).
        const size_t elementPorts =
            withElement ? (tupleSpace ? 1 + tupleStreamPortNames.size() : 1) : 0;
        for (size_t i = 0; i < part.ports.size(); ++i) {
            std::string name;
            if (i < elementPorts) {
                name = i == 0 ? (tupleSpace ? std::string("$round") : gct->loopElementName())
                              : tupleStreamPortNames[i - 1];
            } else {
                name = stateNames[i - elementPorts];
            }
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
            if (tupleSpace) {
                // The first port is the round's position -- the interval walked is `0 .. shortest`,
                // or, when a component is a stream, the number the run writes there -- and every
                // name is read from its component at that position, the way an EACH reads the names
                // of a tuple. A component that is a stream has no read: it is pulled by the run
                // into a port of its own, one port per stream component in the order the space
                // states them (`pullTupleRound`, loop_frame.h), and the name reads that port. A
                // head that writes one name for a space of several sequences takes the tuple the
                // components make at that position: the round's element is that tuple (design
                // repetition 2.1), and the name is bound to it rather than to any one component.
                node_handle_t port     = add(std::string("$round"), Type::Int64());
                const auto *spaceTuple = tupleSpaceType;
                const bool oneName     = gct->loopElementCount() == 1;
                std::vector<node_handle_t> streamPorts(spaceTuple->size(), nullptr);
                for (size_t i = 0; i < spaceTuple->size(); ++i) {
                    Type *componentType = spaceTuple->typeAt(i);
                    if (componentType != nullptr && componentType->code() == TypeCode::Stream) {
                        const std::string name = std::string("$stream") + std::to_string(i);
                        streamPorts[i] =
                            add(name, static_cast<StreamType *>(componentType)->elemType());
                        tupleStreamPortNames.push_back(name);
                    }
                }
                std::vector<node_handle_t> fields;
                for (size_t i = 0; i < tupleComponentRead.size(); ++i) {
                    node_handle_t access = tupleComponentRead[i] != nullptr
                                               ? tupleComponentRead[i](port)
                                               : streamPorts[i];
                    if (access != nullptr) {
                        registerNodeOrigin(context_, access, gct, "gir.loop.element");
                    }
                    if (oneName) {
                        fields.push_back(access);
                        continue;
                    }
                    if (gct->loopElementName(i) == GCT::kDiscardName) {
                        continue;
                    }
                    insertNode(gct->loopElementName(i), access);
                }
                if (oneName) {
                    const slot_t shape = camel::core::rtdata::toSlot(
                        ::Tuple::create(fields.size(), staticValueAllocator(currGraph_)));
                    auto &draft = currGraph_->transaction().edit();
                    node_handle_t tmpl =
                        draft.ref(draft.materializeStaticValue(shape, tupleRoundType));
                    insertNode(gct->loopElementName(), fillNodeOf(tmpl, tupleRoundType, fields));
                }
            } else if (rangeValue != nullptr) {
                // The port is the round's number -- the interval walked is `0 .. range_count` --
                // and the name the program writes is the range's integer of that round. The two
                // are kept apart the way the EACH keeps them: the graph tells the number from the
                // integer, and the region's parameter is still the name the program wrote.
                node_handle_t port = add(std::string("$round"), elementType);
                insertNode(
                    gct->loopElementName(),
                    rangeHelperCall(rangeNthGraph_, {rangeValue, port}, gct));
            } else {
                add(gct->loopElementName(), elementType);
            }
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
    arm_ptr_t filterPart;
    arm_ptr_t bodyPart;
    // The body's own names of the `var`s it carries are ports of its region, and a write to one of
    // them is the round's next value (loopStateAssignmentOf). The two tables of that record are
    // this loop's, and are put back as they were when it is built: a loop written in a body of its
    // own has its own. Which head a name belongs to is not a table of its own -- the SSA
    // environment keeps the port on the declaration, so the innermost head is the one a write
    // inside the body finds and the enclosing one is what a write after the loop finds.
    LoopStateTables carriedScope(*this);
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
        if (gct->loopHasFilter()) {
            filterPart = buildArm(
                gct->loopFilter(),
                {},
                runtime::GCRegionKind::LoopFilter,
                [&](ArmBuild &part) { declarePorts(part, hasIterable, gct->loopFilter()); });
            Type *filterType = filterPart->exitType();
            if (filterType == nullptr || filterType->code() != TypeCode::Bool) {
                diags_->of(SemanticDiag::ConditionNotBool)
                    .atOrigin(gct->loopFilter()->origin())
                    .commit(filterType ? filterType->toString() : std::string("void"));
                throw BuildAbortException();
            }
            if (tupleSpace) {
                // The filter's element ports name the same fields the body's do; the body fills the
                // list again for its own ports, so start it clean.
                tupleStreamPortNames.clear();
            }
        }
        bodyPart =
            buildArm(gct->loopBody(), {}, runtime::GCRegionKind::LoopBody, [&](ArmBuild &part) {
                declarePorts(part, hasIterable, gct->loopBody());
                // The name of a carried `var` is the port the body reads and writes: a read takes
                // the port, an assignment rebinds it, and the write is the round's next state
                // (noteLoopStateWrite).
                const size_t base = hasIterable ? 1 : 0;
                for (size_t j = 0; j < carried.size(); ++j) {
                    const size_t at = base + declaredStates + j;
                    if (at >= part.ports.size()) {
                        continue;
                    }
                    carried[j].port = part.ports[at];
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
                }
            });
    }
    // What a head of no state hands out is what its body gives, one position a round
    // (docs/reference/repetition.cn.md 2.1). Read it here, while it still exists: the carried
    // state machinery below replaces the body's value with the carried state tuple the loop's
    // plan hands on. A head that declares a state is not read this way -- its body's value is
    // the next state.
    Type *noStateBodyType          = nullptr;
    node_handle_t noStateBodyValue = nullptr;
    if (declaredStates == 0 && !spreadBody) {
        noStateBodyValue = bodyPart->value;
        noStateBodyType  = bodyPart->exitType();
    }
    // A stream loop with no state in its head hands out its body's value a round. Where the body
    // also writes a `var` of the enclosing scope, that `var` is carried as the loop's state, and
    // the runtime's round value is that state: the body's value is handed out correctly only when
    // it is the state's new value itself (`{ n = n + 1; n }`). The test is the one the graph
    // shows -- the same node -- and not a guess about equal values (`n + 0` is another node).
    bool bodyValueIsCarriedState = false;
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
            if (declaredStates == 0 && carried.size() == 1 && noStateBodyValue != nullptr &&
                next == noStateBodyValue) {
                bodyValueIsCarriedState = true;
            }
            components[declaredStates + j] = next;
        }
        // The head state's next value has to fit the type the head gave it (
        // docs/reference/repetition.cn.md 2.1: a body's value is the next state, and a value that
        // does not fit the state's type is a `LoopBodyTypeMismatch`). A `var` the body writes is
        // its own next value, so the components checked here are the head's.
        for (size_t j = 0; j < declaredStates; ++j) {
            if (components[j] == nullptr || stateTypes[j] == nullptr) {
                continue;
            }
            Type *givenType = valueTypeOf(nodeTypeOf(components[j]));
            if (givenType != nullptr && !stateTypes[j]->assignableFrom(givenType)) {
                diags_->of(SemanticDiag::LoopBodyTypeMismatch)
                    .atOrigin(gct->loopBody()->origin())
                    .commit(givenType->toString(), stateTypes[j]->toString());
                throw BuildAbortException();
            }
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
                ::Tuple::create(stateCount, staticValueAllocator(currGraph_)));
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
            writeOrderLink(bodyPart->output, result);
        }
        bodyPart->output = result;
        bodyPart->value  = result;
        bodyPart->type   = nextType;
        bodyDraft.setRegionResult(bodyPart->region, nodeIdOf(result));
        stateType = nextType;
    }
    // A body whose value is void gives no position; the carried states do not make it one.
    const bool noStateDelivers = declaredStates == 0 && noStateBodyValue != nullptr &&
                                 noStateBodyType != nullptr &&
                                 noStateBodyType->code() != camel::core::type::TypeCode::Void;
    const bool expectedArray =
        expectedValueType_ != nullptr && expectedValueType_->code() == TypeCode::Array;
    // A loop whose value nothing takes keeps the carried states as its value: a value nobody reads
    // has no shape to answer, and the ordinary graph of an outer `var` a loop grows by append has
    // no collecting slot (test/cases/compile/var/append_collection_*). Where the value is read, a
    // head of no state hands out the body's value (repetition 2.1), collected below.
    const bool loopValueUnused = branchTakesNoValue(gct);
    const bool collectNoStateValue =
        noStateDelivers && !(declaredStates == 0 && !carried.empty() && loopValueUnused);
    const bool deliversStream = (loopFacts != nullptr && loopFacts->stream) ||
                                (loopFacts != nullptr && streamSpace && !expectedArray &&
                                 (declaredStates > 0 || noStateDelivers));
    if (noStateDelivers && deliversStream && !carried.empty() && !bodyValueIsCarriedState) {
        // A stream loop's positions are the states it hands out each round (repetition 2.1). A
        // head of no state hands out the body's value, but a carried `var` makes the round's value
        // the carried state; a different body value has no place in the stream. Refuse it by
        // name rather than hand the state out as the body value.
        diags_->of(SemanticDiag::LoopStreamCarriedState)
            .atOrigin(gct->loopBody()->origin())
            .commit(carried.front().name);
        throw BuildAbortException();
    }
    // The body gives the next state: of the state's type, or a value that enters it (an
    // `int` where the state is an `int?`, design principles 3.7).
    //
    // A head with no state (`loop for x in xs do println(x)`) has nothing to hand on: the body's
    // value is not a state, and a loop written for its effects is free to give one anyway
    // (`println` gives an `int`). It is discarded, and the round hands the loop the state it
    // already carries, which is the empty tuple. A body with a value keeps that value for the
    // position it gives, and where the loop delivers a stream the round's value stays the body's
    // value itself: the plan reads the round off the body's result slot (`loop.delivers`), so
    // nothing may replace it.
    if (stateCount == 0) {
        if (!(noStateDelivers && loopFacts != nullptr && loopFacts->stream)) {
            auto &draft                = currGraph_->transaction().edit();
            const uint32_t outerRegion = draft.insertRegion();
            draft.setInsertRegion(bodyPart->region);
            const slot_t empty =
                camel::core::rtdata::toSlot(::Tuple::create(0, staticValueAllocator(currGraph_)));
            node_handle_t nothing = draft.ref(draft.materializeStaticValue(empty, stateType));
            registerNodeOrigin(context_, nothing, gct->loopBody(), "gir.loop.state");
            if (bodyPart->output != nullptr && bodyPart->output != bodyPart->value) {
                writeOrderLink(bodyPart->output, nothing);
            }
            bodyPart->output = nothing;
            bodyPart->value  = nothing;
            bodyPart->type   = stateType;
            draft.setRegionResult(bodyPart->region, nodeIdOf(nothing));
            draft.setInsertRegion(outerRegion);
        }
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
    // tuple of their next values, and the struct is rebuilt from them: once per round, in the slot
    // the rounds are collected in, for a loop whose value is the sequence of those rounds
    // (docs/reference/repetition.cn.md 2.1: the value is the state after each round, in round
    // order, with no initial state).
    //
    // What this buys is the in-place guarantee of design principles 3.5 for an array field: the
    // field is a state of its own, so `s.xs->append<v>` grows the loop's own array each round
    // instead of copying the struct's array. A part that never changes is still handed on, and
    // nothing observable changes: an array part is copied once when the loop is entered, and the
    // struct a reader sees is built from the parts of the round that reader names. A body that
    // uses the struct as a whole (a call, a branch, `return s`) is left alone.
    SplitPart splitRoot;
    std::vector<SplitPart *> splitComponents;
    bool splitApplied    = false;
    Type *splitValueType = nullptr;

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

    const auto splitStructState = [&](bool deliversStream) -> bool {
        // A loop whose value is a stream hands its positions on as the rounds make them: the value
        // is the loop itself and nothing is rebuilt from the parts, so a struct state stays whole
        // there. A loop whose value is the sequence of its rounds is the case this split is for: a
        // struct's fields are the state's components (design principles 3.5), and the collection
        // assembles each round's struct from them.
        if (deliversStream) {
            return false;
        }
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
            const slot_t empty = camel::core::rtdata::toSlot(
                ::Tuple::create(count, staticValueAllocator(currGraph_)));
            node_handle_t source = draft.ref(draft.materializeStaticValue(empty, valueType));
            result               = fillNodeOf(source, valueType, resolved);
            registerNodeOrigin(context_, result, gct->loopBody(), "gir.loop.split");
        }
        if (bodyPart->output != bodyPart->value) {
            // A `sync` body's effects are ordered by the gate around the old value; the new
            // state comes after them.
            writeOrderLink(bodyPart->output, result);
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
        stateType      = valueType;
        splitValueType = valueType;
        splitApplied   = true;
        refreshPorts(*bodyPart, hasIterable);
        if (condPart != nullptr) {
            refreshPorts(*condPart, false);
        }
        return true;
    };
    // The run a spread round hands out, read off the value the body built: the body's value is
    // the operand of the `...` (the value-position case `Builder::dispatch` answers). An array run
    // is collected as the one value the rounds join; a stream run is the other delivery and the
    // loop's value is that stream.
    Type *spreadRunType        = nullptr;
    Type *spreadRunElementType = nullptr;
    Type *spreadValueTupleType = nullptr;
    if (spreadBody) {
        // The run is the value the `...`'s operand was built as (`spreadValue_`, kept while the
        // body was built): the body's own value is the round's result -- the state tuple, which is
        // empty for a head of no state -- so the run is not part of it.
        const node_handle_t runValue = spreadValue_;
        spreadValue_                 = enclosingSpreadValue;
        Type *runType = runValue != nullptr ? valueTypeOf(nodeTypeOf(runValue)) : nullptr;
        if (runType != nullptr &&
            (runType->code() == TypeCode::Array || runType->code() == TypeCode::Stream)) {
            // The round's result is the tuple the plan's layout names: the k state values first,
            // then the one run at the collection slot the plan put at position k
            // (`bodyCollectionResultIndex(0) = 0`). It is filled in the body's region, where the
            // run is built, with the same type the loop's value gets below. A round's result is a
            // tuple, never the run itself; the states are the round's next state values, read off
            // the body's own result.
            std::vector<Type *> componentTypes = stateTypes;
            componentTypes.push_back(runType);
            Type *valueTupleType       = TupleType::create(componentTypes);
            auto &bodyDraft            = currGraph_->transaction().edit();
            const uint32_t outerRegion = bodyDraft.insertRegion();
            bodyDraft.setInsertRegion(bodyPart->region);
            const slot_t empty = camel::core::rtdata::toSlot(
                ::Tuple::create(componentTypes.size(), staticValueAllocator(currGraph_)));
            node_handle_t source =
                bodyDraft.ref(bodyDraft.materializeStaticValue(empty, valueTupleType));
            std::vector<node_handle_t> components;
            if (stateTypes.size() == 1) {
                components.push_back(bodyPart->value);
            } else if (!stateTypes.empty()) {
                Type *stateTupleType = TupleType::create(stateTypes);
                for (size_t state = 0; state < stateTypes.size(); ++state) {
                    components.push_back(addPartAccess(stateTupleType, bodyPart->value, state));
                }
            }
            components.push_back(runValue);
            node_handle_t filled = fillNodeOf(source, valueTupleType, components);
            bodyDraft.setInsertRegion(outerRegion);
            registerNodeOrigin(context_, filled, gct->loopBody(), "gir.loop.value");
            bodyPart->value      = filled;
            bodyPart->output     = filled;
            bodyPart->type       = valueTupleType;
            spreadRunType        = runType;
            spreadValueTupleType = valueTupleType;
            if (runType->code() == TypeCode::Array) {
                const auto *runArray = static_cast<const ArrayType *>(runType);
                spreadRunElementType = runArray != nullptr ? runArray->firstDimensionElement()
                                                           : static_cast<Type *>(nullptr);
            } else {
                const auto *runStream = static_cast<const StreamType *>(runType);
                spreadRunElementType =
                    runStream != nullptr ? runStream->elemType() : static_cast<Type *>(nullptr);
            }
        } else {
            diags_->of(SemanticDiag::SpreadRoundNotSequence)
                .atOrigin(
                    spreadRunExpr != nullptr && spreadRunExpr->origin() != 0
                        ? spreadRunExpr->origin()
                        : gct->origin())
                .commit(runType != nullptr ? runType->toString() : std::string("this value"));
            throw BuildAbortException();
        }
    }
    // The value a loop hands the program is the sequence of the states after its rounds, wherever
    // the loop is written (docs/reference/repetition.cn.md 2.1): several declared states hand
    // out one sequence per state, and a struct state hands out a sequence of the struct. A head of
    // no state hands out what its body gives, one position a round; a body whose value is void
    // gives no position and the loop hands nothing out. The shape the sequence takes
    // (docs/reference/repetition.cn.md 5) is the type stage's answer (`LoopFacts.stream`): an
    // array position collects the rounds whatever the space -- a stream space, a tuple space with a
    // stream component, a spread stream or a `while`-only head included -- and a stream position
    // hands them out one at a time; with no array or stream position the space decides. The run the
    // round spreads is read above for the collection's layout and its element; whether the loop
    // hands out a stream is the same answer as for every other loop, not a second reading of the
    // run.
    // A space that is a stream is walked a round at a time either way, because its elements do not
    // exist until they are asked for; that is not the delivery. The type stage states the delivery
    // in `LoopFacts`; where its walk could not give the space a type (the empty entry of a generic
    // body read through a computed function value), the builder's own sequence type is the same
    // answer, short only of an array position, which collects the space's positions. The delivery
    // and the expected-array question were answered above, where the stream's carried state is
    // refused when its round value cannot be the body's value.
    // The type stage's answer includes the position's expected type (repetition 5): under an
    // expected stream a counted loop hands its rounds out one at a time, so a round runs as the
    // consumer asks for its position and a round's fault ends the stream at that position; under
    // an expected array the rounds are collected, a stream space's positions included.
    const bool sequenceDelivery = !deliversStream && declaredStates > 0;
    // The split rebuilds the body and condition ports around the state's components; a filter
    // region reads the state as a whole in the same head, so the two rewrites would have to be
    // done together. The filter form keeps the state whole, which is always correct.
    splitApplied = filterPart == nullptr && splitStructState(deliversStream);
    if (splitApplied) {
        // The empty-array collection is a slot beside one state; a part of a struct state is not
        // an empty literal -- the literal is the struct, and its parts are read out of it -- so no
        // component starts empty and there is nothing to collect for one.
        emptyInitial.assign(stateTypes.size(), false);
    }

    // A delivering loop collects nothing: its positions are handed out one at a time, and the
    // construct the outer walk skips has no array to fill (docs/internals/exec-relation.cn.md 9).
    //
    // An empty-array state whose only use is `append` becomes a collection slot: the loop then
    // hands out the appended values as one array, built by the driver in one pass, beside the state
    // the program sees (design principles 4.3; the tape autodiff and the exporter read). The state
    // stays the program's value and its gradient channel; the slot is internal, and the FILL below
    // hides it from the loop's users. A declared state the program reads as a sequence is one
    // collection slot of its own, whatever its shape: a loop of several states hands out one array
    // of the tuples its rounds leave, and a struct state an array of the struct
    // (attachVisibleLoopSequence). That slot holds the struct a round leaves, assembled from the
    // round's parts where the round ends (repetition 2.1: a position is the state after that
    // round), and not the parts themselves.
    //
    // The parts a split made are the parts of one such row, so they are not slots of their own:
    // the row is.
    const size_t sequenceStates =
        splitApplied ? stateTypes.size() : (sequenceDelivery ? declaredStates : 0);
    std::vector<bool> sequenceCollected;
    const std::vector<Type *> collected =
        deliversStream ? std::vector<Type *>()
                       : collectLoopAppends(
                             bodyPart,
                             camel::core::loopHasIterable(gct->loopKind()),
                             gct->loopBody(),
                             stateTypes,
                             emptyInitial,
                             sequenceStates,
                             splitApplied ? &splitRoot : nullptr,
                             &sequenceCollected,
                             collectNoStateValue ? noStateBodyType : nullptr,
                             collectNoStateValue ? noStateBodyValue : nullptr);
    // The collection slot the value is delivered from: the one the collection marked. A loop of
    // several declared states marks one slot, the array of the tuples the rounds hand on; a state
    // the body grows by `append` keeps the slot of the state it grows, which is not the program's
    // value.
    size_t deliveryCount = 0;
    size_t deliverySlot  = sequenceCollected.size();
    for (size_t i = 0; i < sequenceCollected.size(); ++i) {
        if (sequenceCollected[i]) {
            ++deliveryCount;
            deliverySlot = i;
        }
    }
    if (deliveryCount != 1) {
        deliverySlot = sequenceCollected.size();
    }
    Type *loopValueType = splitApplied ? splitValueType : stateType;
    if (spreadBody) {
        if (deliversStream) {
            // The run is a stream: the loop's value is that stream, as a stream space's value is.
            loopValueType = camel::core::type::StreamType::create(
                spreadRunElementType,
                camel::core::sem::ResourceSignature{},
                stateType);
        } else {
            // The loop's value is the tuple of its states and its one run slot
            // (`LoopLayout{k, 1}`); the program reads the joined array the driver builds in that
            // slot, so the value type here is the tuple the plan's layout names.
            loopValueType = spreadValueTupleType;
        }
    } else if (deliversStream) {
        // The positions are the states the head declares (docs/reference/repetition.cn.md, "the
        // state after each round"): a `var` the body writes is carried as the loop's state so its
        // final value reaches the name after the loop, but it is not a position the stream hands
        // out. A head of no state hands out what its body gives; where it carries a `var` and
        // declares none, that is the carried state itself, and only a body value that is that
        // state's new value can be handed out (the form refused above, LoopStreamCarriedState).
        Type *positionType = noStateBodyType;
        if (declaredStates == 1) {
            positionType = stateTypes.front();
        } else if (declaredStates > 1) {
            positionType = declaredStates == stateTypes.size()
                               ? stateType
                               : static_cast<Type *>(TupleType::create(
                                     std::vector<Type *>(
                                         stateTypes.begin(),
                                         stateTypes.begin() + declaredStates)));
        }
        loopValueType      = camel::core::type::StreamType::create(
            positionType,
            camel::core::sem::ResourceSignature{},
            stateType);
    } else if (!collected.empty()) {
        std::vector<Type *> components = stateTypes;
        for (Type *element : collected) {
            components.push_back(ArrayType::create(element));
        }
        loopValueType = TupleType::create(components);
    }

    node_handle_t loopNode = currGraph_->addRegionLoopNode(kind, loopValueType);
    if (!collected.empty() || spreadBody) {
        // The one collection slot a spread round fills: it sits after the k state values, so the
        // body's per-round result is the tuple the plan's layout names and the driver reads the
        // run out of it. A stream run is delivered as a stream, where the activity takes the run
        // out of that slot and hands its elements on; it still needs the slot to carry the run.
        currGraph_->edit().setLoopCollectionCount(
            nodeIdOf(loopNode),
            spreadBody ? 1u : static_cast<uint32_t>(collected.size()));
    }
    registerNodeOrigin(context_, loopNode, gct, "gir.loop");
    stampPermissions(loopNode);
    if (intervalIterable) {
        // The LOOP takes its elements from the interval the pair of bounds is, not from an array of
        // them (camel::core::LoopIterableForm): the kernel reads the two bounds and gives a round
        // `from + round`, and no array of the range is written, read or counted. A comprehension's
        // collected LOOP is written the same way (buildCollectedLoop), so the two repetitions have
        // one form.
        currGraph_->edit().setLoopIterableInterval(nodeIdOf(loopNode));
    }
    if (sequence != nullptr) {
        linkNodes(LinkType::Norm, sequence, loopNode);
    }
    if (tupleSpaceCap != nullptr) {
        // The rounds' upper bound of a space of several sequences: the shortest counted component,
        // linked after the space, where the plan reads it (`ExecLoop::spaceCap`) and the state
        // begins one value later. A space of streams only links nothing, and its rounds end when
        // one of the streams does.
        linkNodes(LinkType::Norm, tupleSpaceCap, loopNode);
    }
    for (node_handle_t node : initial) {
        linkNodes(LinkType::Norm, node, loopNode);
    }
    attachLoopParts(loopNode, bodyPart, condPart, gct, filterPart);
    if (spreadBody) {
        // The round's exit hands out a run: the region keeps that fact (`GCRegionExit`), which is
        // where the plan reads it from and what the graph dump shows. It is the one record that
        // says "this round gave a run" -- the builder does not rewrite the round into an
        // accumulation, so the graph still shows the spread as written.
        currGraph_->edit().setRegionExit(bodyPart->region, runtime::GCRegionExit::Spread);
    }

    // The program sees the states its head declares: not the collection slots beside them, and not
    // the `var`s the body wrote, which are the loop's own state and no value of the program's (a
    // `loop i = 0 while …` whose body writes an outer `var` is still worth its `i`).
    //
    // A head that declares no state hands out the values its body gives; a body whose value is
    // void hands nothing out, and the loop's value is void (design principles 4.3), so it is
    // written where a statement goes and there is no value to bind. The node's own value is still
    // the state the rounds hand on -- the empty tuple, or the `var`s the body wrote -- which is the
    // plan's business and not the program's.
    //
    // A head that declares state hands the sequence of the states its rounds leave
    // (docs/reference/repetition.cn.md 2.1), or the stream those positions make where the
    // space is one. A body that ends in a branch or a `match` hands that sequence too: the merge
    // forwards one arm's tuple, and the collection reads each state's next value off the merge. A
    // body the collection cannot read as the states leaves no sequence to hand out, and a loop that
    // declares states has no other value: the delivery names the loop it happened at instead of
    // answering the state tuple in silence. A body whose value is a spread hands out the run its
    // round made instead: the rounds' runs join in round order and the loop's value is that one
    // sequence, which the plan collects in one slot (spreadBody).
    node_handle_t loopValue = nullptr;
    if (spreadBody) {
        // The array run's sequence is the collection slot; a stream run's value is the recipe
        // itself, as a delivering loop's value is (docs/internals/exec-relation.cn.md 9).
        loopValue =
            deliversStream ? loopNode : attachSpreadLoopSequence(loopNode, spreadRunType, 0, gct);
    } else if (deliversStream) {
        // The value is the stream itself: the recipe the plan makes for this construct and the
        // outer walk hands on (docs/internals/exec-relation.cn.md 9). The states -- or, for a head
        // of no state, the values its body gives -- are the stream's positions, so nothing here
        // hands a state out of the loop.
        loopValue = loopNode;
    } else if (deliverySlot < sequenceCollected.size()) {
        // The value is the sequence of the states after the rounds: one array whose element is the
        // state, the tuple when the head writes several, and the struct where the head's one state
        // is a struct the builder split -- that element is the row the collection assembled from
        // the parts. A head of no state hands its body's values instead: the one collection's
        // element is that value. Which of the collections is that sequence is a question the
        // collection answered (deliverySlot); the slots before it are the wiring the body grows
        // through, and the slot the sequence sits in comes after the states
        // (attachVisibleLoopSequence).
        const std::vector<Type *> visible =
            splitApplied ? std::vector<Type *>{splitRoot.type}
            : declaredStates == 0
                ? std::vector<Type *>{noStateBodyType}
                : std::vector<Type *>(stateTypes.begin(), stateTypes.begin() + declaredStates);
        loopValue = attachVisibleLoopSequence(
            loopNode,
            visible,
            static_cast<uint32_t>(stateTypes.size() + deliverySlot),
            gct);
    } else if (declaredStates == 0) {
        // Nothing is wanted of it: a head of no state written for its effects hands nothing, and a
        // loop is not a value where none is read (design principles 4.3).
        const auto node = currGraph_->edit().materializeStaticValue(NullSlot, Type::Void());
        loopValue       = currGraph_->view().ref(node);
        registerNodeOrigin(context_, loopValue, gct, "gir.loop.value");
    } else {
        // The collection made no sequence for a loop that hands no stream, so no value was made for
        // it. This is the collection and the delivery disagreeing about the same body: a fault of
        // the compiler, said with the loop it was found at rather than answered with a value the
        // design does not describe.
        throw std::logic_error(
            "gir.loop: a loop that declares states collected no sequence to hand out, so it has no "
            "value; the body it was built from is one the collection does not read (node " +
            std::to_string(nodeIdOf(loopNode)) + ", " + std::to_string(declaredStates) +
            " declared state(s))");
    }
    // A `var` the body wrote is a state of the loop, so a read written after the loop reads the
    // state the loop hands out: the ACCS of the loop's value, which is what the `let` writing's
    // destructuring is. Nothing of the `var`'s unit is left to read (dropCarriedVariableUnits).
    //
    // A state the declaration built as a value is the head's phi for the name: the name
    // is rebound to what the head hands out, so every read after the loop takes that value and no
    // cell is involved anywhere. The rebinding is a write of the name in the region the loop is
    // written in, so the head of a loop *around* this one takes it too (noteLoopStateWrite), and an
    // arm around it has the join carry it.
    if (!deliversStream) {
        handCarriedStatesOut(
            loopNode,
            carried,
            stateTypes,
            declaredStates,
            0,
            stateTypes.size() > 1 || !collected.empty(),
            gct);
    } else if (!carried.empty()) {
        handCarriedStatesOut(
            loopNode,
            carried,
            stateTypes,
            declaredStates,
            0,
            stateTypes.size() > 1,
            gct,
            true);
    }
    if (splitApplied) {
        // The programme sees the struct, not its parts, and the loop's value is already that
        // struct: the collection assembled one row per round from the parts, so there is nothing
        // to rebuild after the loop and no part of an array of the loop's is copied here.
        GUARD(
            sequenceDelivery,
            "gir.loop: a struct state was split out of a loop whose value is not the sequence of "
            "its rounds, so the parts have no row to be handed out as");
    }
    writeRepetitionResultType(loopNode, loopValueType);
    LEAVE("LOOP");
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
    // A `return` whose value the type-checking stage recorded stands in the declared exit
    // type's position; every other exit stands in the position of the construct it is in. The
    // stage records that position on the value only where the exit has one (`walkExit`), so an
    // exit with no position asks nothing of the record.
    Type *exitExpected = expectedExitTypeHere();
    if (exitExpected != nullptr) {
        if (Type *recorded = typedExpectedOf(gct->at(0)); recorded != nullptr) {
            exitExpected = recorded;
        }
    }
    ExpectedValueScope expectedScope(expectedValueType_, exitExpected);
    // `return f`: the function value of a function named here. The name itself is not a
    // value, and left in place it reached the end of compilation as a DREF node. A declared
    // function named at a function-typed exit is the declaration's value of that type, its
    // trailing parameters the type leaves out filled from the declaration's defaults
    // (expressions 6.1).
    node_handle_t resNode = valueNodeOf(visit(gct->at(0)));
    // A name of several functions is no value here: the position does not choose among
    // overloads at a `return`, so only a name that is one declaration can be its value of the
    // exit's type (expressions 3.2, 6.1).
    if (exitExpected != nullptr && exitExpected->code() == TypeCode::Function &&
        isDrefNode(resNode) && !genericDrefs_.contains(resNode) &&
        singleGraphOfDref(nodeGraphOf(resNode)->drefTarget(resNode)) != nullptr) {
        node_handle_t chosen =
            overloadValueFor(resNode, tt::as_ptr<FunctionType>(exitExpected), gct->at(0));
        if (chosen != nullptr) {
            resNode = chosen;
        } else {
            rejectFillWithoutDefault(gct->at(0));
        }
    }
    resNode = functionValueOf(resNode, gct);
    // The value a `return` hands back takes the declared return type: the return slot is a
    // position like a declaration, as `test/cases/compile/array_shape/rank_zero_slot_return.cml`
    // says in its own words, and a rank-zero return does take it. The position's type is already
    // in scope above (`exitExpected`), but a literal whose elements are all written is a
    // finished constant by the time it is read here, so it is asked for the shape only where the
    // position states one and the value leaves it open (`compositeDataInType`); a value that
    // states more than the position does is left as it is, for the check below to speak about.
    if (const data_ptr_t written = constantOfNode(resNode); written != nullptr) {
        Type *declaredExit = exitExpected;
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
        resNode = genericValueFor(resNode, exitExpected, gct->at(0));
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
    // result (`FunctionType::loweredExitType`). The result is judged against the declared one
    // first, as the pack is the signature's and not the program's.
    bool returnChecked = false;
    if (activeStaticBody_ == nullptr && activeRestBody_ == nullptr && activeArm() == nullptr &&
        currentBlock_ == functionBody_ && !droppedGraphs().contains(unitGraphKeyOf(currGraph_))) {
        checkDeclaredReturn(currGraph_, nodeTypeOf(resNode), gct->origin(), gct->at(0));
        returnChecked = true;
        resNode       = packVarResults(currGraph_, resNode, gct);
    }
    node_handle_t outputAnchor = resNode;
    node_vec_t pendingCtrlInputs;
    if (synced_ && lastSyncedNode_ != nullptr) {
        pendingCtrlInputs.push_back(lastSyncedNode_);
    }

    // The exit takes the value by a data edge, and the statement the chain ends with reaches it by
    // a sync edge: the value's own node is what the graph hands on, and only a value that does not
    // already read that statement needs the edge -- with it, a GATE to carry the order. A value
    // that came out of that statement (the `v` of `v = 2; v`) is ordered after it already, so it
    // takes no control edge and no GATE, and the tail `return v` and a body whose last statement
    // is `v` ask this once and build one graph (docs/design/graph-model/model.cn.md 5.3).
    node_vec_t syncInputs;
    for (node_handle_t ctrlInput : pendingCtrlInputs) {
        if (!valueNeedsSyncEdge(resNode, ctrlInput)) {
            continue;
        }
        syncInputs.push_back(ctrlInput);
    }
    // The chain tail's sync edge may only sit on a value node this block alone owns
    // (docs/design/graph-model/model.cn.md 5.3): a node some other block already reaches by a sync
    // edge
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
        if (linkCheek(ctrlInput, outputAnchor) && !runtime::hasWaitPath(
                                                      *nodeTransactionOf(outputAnchor),
                                                      nodeIdOf(ctrlInput),
                                                      nodeIdOf(outputAnchor))) {
            if (ctrlInput == lastSyncedNode_) {
                // The chain's tail: the statement the chain ends with reaches the value the graph
                // hands on by a sync edge (docs/design/graph-model/model.cn.md 5.3).
                writeSyncStatement(ctrlInput, outputAnchor);
            } else {
                // The `var` modifier of the returned value: it only orders -- the modifier is
                // reached by the data port that reads it, so nothing here carries "used" -- and an
                // edge that only orders is an order edge (docs/design/evaluation/evaluation.cn.md
                // 2; design principles 3.1).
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
        // the function's (design principles 8.3): the block hands it to whatever takes the block,
        // and the statement it is gives it to what takes that. The function's exit is written by
        // the `return` of its own body only, so a block's `return` never overwrites the value the
        // function hands on.
    } else {
        if (!returnChecked) {
            checkDeclaredReturn(currGraph_, nodeTypeOf(resNode), gct->origin(), gct->at(0));
        }
        if (!droppedGraphs().contains(unitGraphKeyOf(currGraph_))) {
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
    // The last statement of a body is the value the body hands on: a branch there (`if c then
    // … else …` as a function's whole body) stands in the position of that value, and so do
    // the `return`s written in its arms (design principles 7.1: an arm's `return` takes the type of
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
        throw;
    }
    // The arm's value is the value of the block whose body this is: hand its checked block type to
    // the arm, which reads it when the arm hands its result on. The node pointer names this block,
    // so a body built while this one is in hand (a lambda in the arm, another arm) does not
    // replace it.
    if (ArmBuild *arm = activeArm(); arm != nullptr && arm->bodyNode == gct) {
        arm->recordedBlockType = typedTypeOf(gct);
    }
    synced_         = outerSynced;
    lastSyncedNode_ = outerLast;
    return result;
}

/// The append `append` writes: the table gives it a well-known id (`oper::Append`), so a
/// declaration is recognised by the id it holds (`OperatorIndex::oper`); the owned form has its own
/// (`oper::AppendOwned`).
camel::core::OperId appendArrayOper() {
    return camel::core::oper::Append;
}

node_handle_t Builder::buildCollectedLoop(
    const GCT::node_ptr_t &gct, node_handle_t sequence, node_handle_t rangeValue,
    node_handle_t intervalFrom, node_handle_t intervalTo, Type *elementType, Type *resultType,
    const arm_ptr_t &bodyPart, const arm_ptr_t &condPart, std::vector<draft_node_ref_t> &made,
    const std::string &orderedAs) {
    {
        // The arms' regions are given up before the LOOP is made. The nodes go first (they still
        // the regions), then the regions end: a region's kind cannot change once it is made, so the
        // body region of the LOOP is a new one and this one is Dead -- what it held goes to the
        // region around it, which is where the repetition stands.
        auto &draft = currGraph_->transaction().edit();
        for (draft_node_ref_t id : made) {
            if (!draft.containsNode(id)) {
                continue;
            }
            // A capture port is the graph's, not the round's. The first build made it when the
            // round read a name it captures, and the graph names it from then on (its closure or
            // `with` port, its capture name) with `capturedValues_` holding it for the second
            // build to read through. Erasing it here left the cache holding a node that was gone
            // and the second build read that dead handle: the port outlives the round
            // the way one made before the round does (`monte_capture_precreated`).
            if (isCapturePortOf(currGraph_.get(), id)) {
                continue;
            }
            draft.eraseNode(id);
        }
        if (condPart != nullptr) {
            draft.retireRegion(condPart->region);
        }
        draft.retireRegion(bodyPart->region);
    }
    // The space is the repetition's own, and a range is walked as the interval it is: the LOOP's
    // first input is then the pair of its two bounds and a round takes `from + round`, so no array
    // of the range is ever built (design principles 6.2). The pair is a construction -- a FILL of
    // the two integers -- because that is what a reader of the graph asks for the bounds
    // (`GCGraph::intervalBoundsOf`), and the kind is the type it makes. A range whose bounds are
    // not two inputs of the space has none to read: that one is walked as the array the prelude's
    // `to_array` gives, the way it was before this form existed.
    bool intervalIterable = false;
    if (Type *spaceType = valueTypeOf(nodeTypeOf(sequence)); spaceType != nullptr &&
                                                             rangeValueType() != nullptr &&
                                                             spaceType->equals(rangeValueType())) {
        if (intervalFrom != nullptr && intervalTo != nullptr) {
            Type *boundsType = TupleType::create({Type::Int64(), Type::Int64()});
            const slot_t shape =
                camel::core::rtdata::toSlot(::Tuple::create(2, staticValueAllocator(currGraph_)));
            auto &draft        = currGraph_->transaction().edit();
            node_handle_t tmpl = draft.ref(draft.materializeStaticValue(shape, boundsType));
            sequence           = fillNodeOf(tmpl, boundsType, {intervalFrom, intervalTo});
            intervalIterable   = true;
        } else if (node_handle_t asArray = rangeArrayNode(sequence, gct); asArray != nullptr) {
            sequence = asArray;
        }
    }
    // A repetition whose body gives no value keeps nothing (`resultType` is null here): there is no
    // state to hand on, no slot for one and no port naming it, and the loop's value is `void`. That
    // is the shape a `loop for` whose head declares no state makes (visitLoopNode). Otherwise the
    // rounds' values are collected into one array, in the rounds' order.
    const bool keepsValue = resultType != nullptr;
    Type *loopType = keepsValue ? static_cast<Type *>(ArrayType::create(resultType))
                                : static_cast<Type *>(TupleType::create(std::vector<Type *>{}));
    // The state the rounds start from: nothing kept is a static empty array, written as an edit and
    // read as a view (two steps, two sides); one constant node serves every round.
    node_handle_t initial = nullptr;
    if (keepsValue) {
        const slot_t empty = camel::core::rtdata::toSlot(
            ::Array::create(staticValueAllocator(currGraph_), asArrayType(loopType), size_t{0}));
        initial =
            currGraph_->view().ref(currGraph_->edit().materializeStaticValue(empty, loopType));
    }
    // The name of the state inside the body.
    const std::string stateName = "$out";
    // The round's next state is the state with the round's value appended, and -- when the rounds
    // are told apart -- only on the rounds whose condition holds: `if c then append(out, v) else
    // out` is a branch, so a round the condition drops evaluates nothing of the body. A `select`
    // would evaluate both sides and with them the element's effects, which is the one wrong answer
    // a value comparison cannot see. A round the condition drops hands on what it started with.
    node_handle_t statePort = nullptr;
    arm_ptr_t loopBody;
    {
        ExpectedValueScope partScope(expectedValueType_, nullptr);
        const auto nextOf = [&](node_handle_t round, node_handle_t state) -> node_handle_t {
            if (!keepsValue) {
                // The body's own value is the round's whole answer: there is no state to hand on,
                // and nothing of the round is kept.
                return round;
            }
            node_handle_t appended = currGraph_->addOperNode(loopType, appendArrayOper());
            linkNodes(LinkType::Norm, state, appended);
            linkNodes(LinkType::With, round, appended);
            // The node is `append` by the id it was made with, and the collection recogniser reads
            // a round's next state from the operator its record names -- the record a `->append<v>`
            // call writes. Writing it here gives the sentence the repetition stands for the same
            // operator identity as the `->append<v>` the program would write.
            if (const oper_group_ptr_t group = importedOperatorGroupNamed("append");
                group != nullptr) {
                const std::vector<StaticArg> statics(1);
                if (const auto resolved = group->resolve({resultType}, {loopType}, statics);
                    resolved.has_value()) {
                    currGraph_->retargetOperNode(appended, group, *resolved);
                }
            }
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
                // and finds nothing. A walk that keeps nothing has no state to hand on, so the arm
                // it drops gives the same `void` the body gives -- what the round is worth is
                // discarded below, in both shapes.
                arm_ptr_t elseArm = buildArm(
                    gct->eachBody(),
                    [&]() -> node_handle_t {
                        return keepsValue ? statePort
                                          : currGraph_->view().ref(
                                                currGraph_->edit().materializeStaticValue(
                                                    NullSlot,
                                                    Type::Void()));
                    },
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
                // The sequence is the array of the rounds, so the port is the round's number and
                // never the range's element: when the space is a range that is a value, the name
                // the arm writes is `range_nth` of that number, the same pair the EACH's own port
                // declares (visitEachNode). Without it the arm was handed the round's index where
                // the EACH gives the range's integer, and a callback the arm calls with the name
                // read the index -- a wrong answer nothing reports.
                const std::string elementPortName =
                    rangeValue != nullptr ? std::string("$round") : gct->eachElementName();
                node_handle_t elementPort = add(elementPortName, elementType);
                if (rangeValue != nullptr) {
                    insertNode(
                        gct->eachElementName(),
                        rangeHelperCall(rangeNthGraph_, {rangeValue, elementPort}, gct));
                }
                if (keepsValue) {
                    // The state the rounds hand on is a port of the body's region: a walk that
                    // keeps nothing has no such name, and its body reads only the round's element.
                    statePort = add(stateName, loopType);
                }
                FunctionTypeFactory params;
                // The region's parameter keeps the name the program writes -- the port's own name
                // is `$round` only so the graph tells the two apart, as the EACH's port does.
                params.addNormArg(gct->eachElementName(), elementType, false);
                if (keepsValue) {
                    params.addNormArg(stateName, loopType, false);
                }
                params.setExitType(Type::Void());
                std::vector<runtime::gc_node_ref_t> ids;
                for (node_handle_t port : part.ports) {
                    ids.push_back(nodeIdOf(port));
                }
                part.graph->edit().setRegionPorts(part.region, ids);
                part.graph->edit().setRegionParams(part.region, params.build());
            });
    }
    // A walk that keeps nothing hands the loop no value of the round's: the rounds run for their
    // effects, and what a round hands on is the state the loop already carries, which is the empty
    // tuple. The node is made in the body's region -- where what it replaces stands -- and the
    // body's own value is dropped after whatever it did, in the order the round ends in (the shape
    // a `loop for` whose head declares no state makes, visitLoopNode).
    if (!keepsValue && loopBody != nullptr) {
        auto &draft                = currGraph_->transaction().edit();
        const uint32_t outerRegion = draft.insertRegion();
        draft.setInsertRegion(loopBody->region);
        const slot_t nothingKept =
            camel::core::rtdata::toSlot(::Tuple::create(0, staticValueAllocator(currGraph_)));
        node_handle_t nothing = draft.ref(draft.materializeStaticValue(nothingKept, loopType));
        registerNodeOrigin(context_, nothing, gct->eachBody(), "gir.loop.state");
        if (loopBody->output != nullptr && loopBody->output != loopBody->value) {
            writeOrderLink(loopBody->output, nothing);
        }
        loopBody->output = nothing;
        loopBody->value  = nothing;
        loopBody->type   = loopType;
        draft.setRegionResult(loopBody->region, nodeIdOf(nothing));
        draft.setInsertRegion(outerRegion);
    }
    // The state the rounds hand on is the array they are collected in, and an array that starts
    // empty and is only appended to is the collection slot the exporter and the tape autodiff read
    // (design principles 4.3). The recogniser is the hand-written `loop … append` one, so a
    // repetition and the loop it stands for are one shape and not two: the slot is internal, and
    // the access after the LOOP gives the program the array of the rounds' results, which is the
    // value the repetition is.
    const std::vector<Type *> collected =
        keepsValue ? collectLoopAppends(loopBody, true, gct->eachBody(), {loopType}, {true})
                   : std::vector<Type *>{};
    Type *loopValueType = loopType;
    if (!collected.empty()) {
        std::vector<Type *> components{loopType};
        for (Type *element : collected) {
            components.push_back(ArrayType::create(element));
        }
        loopValueType = TupleType::create(components);
    }
    // The LOOP: the sequence it walks is the repetition's space, and its one state starts empty.
    node_handle_t loopNode =
        currGraph_->addRegionLoopNode(camel::core::LoopKind::For, loopValueType);
    if (!collected.empty()) {
        currGraph_->edit().setLoopCollectionCount(
            nodeIdOf(loopNode),
            static_cast<uint32_t>(collected.size()));
    }
    registerNodeOrigin(context_, loopNode, gct, "gir.loop");
    stampPermissions(loopNode);
    if (intervalIterable) {
        // The LOOP takes its elements from the interval the pair of bounds is, not from an array
        // of them (camel::core::LoopIterableForm): the kernel reads the two bounds and gives a
        // round `from + round`, and no array of the range is written, read or counted.
        currGraph_->edit().setLoopIterableInterval(nodeIdOf(loopNode));
    }
    // The LOOP is a repetition's ordered shape, and the graph says what was written: it carries the
    // word (`comprehension`) as `repetition.ordered`, which is what a pass reads to know that these
    // rounds are the ones it may show to be independent. A symbol value, one per node, equal values
    // only when two such LOOPs are merged -- the mark is not something to be granted to code that
    // did not have it.
    {
        const auto markKey = camel::core::attr::registerKey(
            "repetition.ordered",
            camel::core::attr::KeySpec{
                .kind    = camel::core::attr::ValueKind::Symbol,
                .combine = camel::core::attr::rules::inner(),
                .merge   = camel::core::attr::rules::equalOnly()});
        const camel::core::attr::AttrSetId attrs =
            camel::core::attr::single(markKey, camel::core::attr::symbol(orderedAs));
        currGraph_->transaction().edit().setNodeAttrs(
            static_cast<runtime::gc_node_ref_t>(nodeIdOf(loopNode)),
            attrs);
    }
    linkNodes(LinkType::Norm, sequence, loopNode);
    if (initial != nullptr) {
        linkNodes(LinkType::Norm, initial, loopNode);
    }
    attachLoopParts(loopNode, loopBody, nullptr, gct);
    // One state is its own value, so the state is what the repetition evaluates to: the LOOP's own
    // value when there is no slot, and the state read out of a collecting LOOP's value when there
    // is one. The slot beside it is the driver's business, not the program's. A walk that keeps
    // nothing has no state to be its value either: its value is `void`, which is what a `loop for`
    // whose head declares no state hands out (visitLoopNode).
    node_handle_t loopValue = nullptr;
    if (!keepsValue) {
        const auto node = currGraph_->edit().materializeStaticValue(NullSlot, Type::Void());
        loopValue       = currGraph_->view().ref(node);
        registerNodeOrigin(context_, loopValue, gct, "gir.loop.value");
    } else {
        loopValue =
            collected.empty() ? loopNode : attachVisibleLoopState(loopNode, {loopType}, 0, gct);
    }
    LEAVE("LOOP");
    return loopValue;
}

std::vector<Type *> Builder::collectLoopAppends(
    const arm_ptr_t &body, bool hasIterable, const GCT::node_ptr_t &stateOrigin,
    const std::vector<Type *> &stateTypes, const std::vector<bool> &emptyInitial,
    size_t forceStates, const SplitPart *rowRoot, std::vector<bool> *sequenceFlags,
    Type *noStateType, node_handle_t noStateValue) {
    const size_t stateCount = stateTypes.size();
    if (emptyInitial.size() != stateCount) {
        return {};
    }
    auto &draft = currGraph_->transaction().edit();
    if (stateCount == 0) {
        // A head of no state hands out what its body gives, one position a round (
        // docs/reference/repetition.cn.md 3.1): the one collection's element is the body's value,
        // and the round hands the loop a tuple whose only component it is -- the head carries no
        // state, so there is nothing in front of it. The value was read before the state machinery
        // replaced the body's value with the empty tuple the head carries.
        if (noStateType == nullptr || noStateValue == nullptr) {
            return {};
        }
        std::vector<Type *> resultTypes{noStateType};
        Type *resultType           = static_cast<Type *>(TupleType::create(resultTypes));
        const uint32_t outerRegion = draft.insertRegion();
        draft.setInsertRegion(body->region);
        const slot_t empty =
            camel::core::rtdata::toSlot(::Tuple::create(1, staticValueAllocator(currGraph_)));
        node_handle_t source = draft.ref(draft.materializeStaticValue(empty, resultType));
        node_handle_t result = fillNodeOf(source, resultType, {noStateValue});
        draft.setInsertRegion(outerRegion);
        body->output = result;
        body->value  = result;
        body->type   = resultType;
        registerNodeOrigin(context_, result, stateOrigin, "gir.loop.collect");
        if (sequenceFlags != nullptr) {
            sequenceFlags->assign(1, true);
        }
        return {noStateType};
    }
    node_handle_t returned = loopStateValueOf(body->value);
    if (returned == nullptr) {
        return {};
    }
    const size_t portBase = hasIterable ? 1 : 0;
    // A delivery that reads several states as one row keeps the round's row values: the row is the
    // tuple of the states, or the struct a split made of them (`rowType`). One state with no row
    // type is the plain case -- the state itself is the round's value.
    const bool deliversOneRow = rowRoot != nullptr || forceStates > 1;
    std::vector<node_handle_t> next(stateCount, nullptr);
    // The read of one state's next value off a value that hands the tuple over whole: the read
    // stands in the round, where the value it reads does.
    const auto readComponent = [&](node_handle_t value, size_t j) -> node_handle_t {
        if (stateTypes[j] == nullptr) {
            return nullptr;
        }
        const uint32_t outerRegion = draft.insertRegion();
        draft.setInsertRegion(body->region);
        // The read is a call of `access`, and a call carries its value only once the slot it sits
        // in says what that value is: a node the round's tuple is built from needs it.
        node_handle_t read = memberReadNodeOf(value, stateTypes[j], static_cast<uint32_t>(j));
        retypeValueNode(currGraph_.get(), read, stateTypes[j]);
        draft.setInsertRegion(outerRegion);
        return read;
    };
    // The arm each state's next value comes from, when the body ends in a branch or a `match`: one
    // entry per state, holding that state's component on each arm. Empty when the body hands its
    // tuple over as one construction, which is the other way a head of several states ends.
    std::vector<std::vector<node_handle_t>> armComponents;
    if (stateCount == 1) {
        next[0] = returned;
    } else if (!isConstruction(returned)) {
        // A body that ends in an `if` or a `match` hands on the tuple of one arm, the merge
        // forwarding the arm that ran. The state's next value is a component of that tuple, read
        // off the merge; which component an arm grew, and how, is asked of the arm (below).
        //
        // A body that gives its tuple as one value -- a call's result, or the tuple a `return` in a
        // block gave -- hands the same tuple over, so each state's next value is read off it at the
        // state's slot. There is one value and not one per arm, so the trace below asks it alone
        // whether it grew a state in place.
        const std::vector<node_handle_t> arms = loopArmResultsOf(returned);
        if (arms.size() <= 1) {
            const Type *oneType = valueTypeOf(nodeTypeOf(returned));
            if (oneType == nullptr || oneType->code() != TypeCode::Tuple) {
                return {};
            }
            armComponents.resize(stateCount);
            for (size_t j = 0; j < stateCount; ++j) {
                next[j] = readComponent(returned, j);
                if (next[j] == nullptr) {
                    return {};
                }
                armComponents[j].push_back(next[j]);
            }
        } else {
            armComponents.resize(stateCount);
            for (node_handle_t arm : arms) {
                const Type *armType = valueTypeOf(nodeTypeOf(arm));
                if (armType == nullptr || armType->code() != TypeCode::Tuple) {
                    return {};
                }
                const auto armKind = constructionKindOf(arm, const_cast<Type *>(armType));
                if (!armKind.has_value() || *armKind != runtime::GCFillKind::Tuple) {
                    return {};
                }
                std::vector<node_handle_t> bySlot(stateCount, nullptr);
                for (const auto &[slot, component] : constructionValuesOf(arm)) {
                    if (slot >= stateCount) {
                        return {};
                    }
                    bySlot[slot] = component;
                }
                for (size_t j = 0; j < stateCount; ++j) {
                    armComponents[j].push_back(bySlot[j]);
                }
            }
            for (size_t j = 0; j < stateCount; ++j) {
                next[j] = readComponent(returned, j);
                if (next[j] == nullptr) {
                    return {};
                }
            }
        }
    } else {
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
    std::vector<bool> sequence;
    // What each state hands on this round, for the states the delivery reads: the next value a
    // round leaves. A loop of several declared states collects them as one tuple a round, so these
    // are the components of that tuple.
    std::vector<node_handle_t> roundValues(stateCount, nullptr);
    // The append shape of one state: it starts empty, the body's next value for it is
    // `state->append<v>`, the append reads the state's own port and nothing else reads it, and `v`
    // is the element the collection then holds. Anything else is not this shape.
    const auto appendedShape = [&](size_t j, Type *&element, node_handle_t &value) -> bool {
        // A state with no entry in `emptyInitial` is not one the head started empty -- the vector
        // says which states did, and a state it does not reach did not.
        if (j >= emptyInitial.size() || !emptyInitial[j] || next[j] == nullptr ||
            !nodeIsKind(next[j], runtime::GCNodeKind::Oper)) {
            return false;
        }
        // The operator is read the way a draft node holds it: as the record of the call the builder
        // resolved, which is what a `->append<v>` writes and what the repetition's own append now
        // writes too. A name is not what a shape is read from.
        const oper_idx_ptr_t *op = nodeGraphOf(next[j])->operTarget(next[j]);
        if (op == nullptr) {
            return false;
        }
        if ((*op)->oper() != appendArrayOper() && (*op)->oper() != camel::core::oper::AppendOwned) {
            return false;
        }
        const auto normIns = normInputsOf(next[j]);
        if (normIns.size() != 1) {
            return false;
        }
        node_handle_t port = nodeDraftOf(next[j])->ref(normIns.front());
        if (port == nullptr || portBase + j >= body->ports.size() ||
            body->ports[portBase + j] != port) {
            return false;
        }
        if (normUsersOf(port).size() + withUsersOf(port).size() != 1) {
            return false;
        }
        const auto withIns = withInputsOf(next[j]);
        if (withIns.size() != 1) {
            return false;
        }
        element = nodeTypeOf(nodeDraftOf(next[j])->ref(withIns.front()));
        if (element == nullptr) {
            return false;
        }
        value = nodeDraftOf(next[j])->ref(withIns.front());
        return true;
    };
    // Which states an arm grows by an update of the state's own port: such a state is one array
    // across rounds, so the value a round leaves for it is that array and the position the sequence
    // keeps is a copy of it (the copy a body that hands the append back itself gets from
    // `appendedShape`). The question is asked of the arms' components, and it decides the copy
    // alone: the shape of the value is decided above, in one place. An update is an operator the
    // table gives a form a loop owns its state with -- the same answer the in-place marking asks
    // for -- so a component merely computed from the state is not one.
    const auto &operatorTable = camel::core::OperatorTable::instance();
    const auto isStateUpdate  = [&](node_handle_t node) {
        if (!nodeIsKind(node, runtime::GCNodeKind::Oper)) {
            return false;
        }
        const camel::core::OperId oper = operIdOf(node);
        if (oper == camel::core::kNoOper) {
            return false;
        }
        // The form the loop owns the state with, or the form it replaced once the update was
        // retargeted to it: both are the same update.
        return operatorTable.inPlaceForm(operatorTable.uri(oper)).has_value() ||
               operatorTable.plainForm(operatorTable.uri(oper)).has_value();
    };
    std::vector<bool> grownInPlace(stateCount, false);
    if (!armComponents.empty()) {
        for (size_t j = 0; j < stateCount; ++j) {
            const size_t portAt = portBase + j;
            if (portAt >= body->ports.size() || body->ports[portAt] == nullptr ||
                stateTypes[j] == nullptr || stateTypes[j]->code() != TypeCode::Array) {
                continue;
            }
            node_handle_t port = body->ports[portAt];
            bool reaches       = !armComponents[j].empty();
            bool updated       = false;
            for (node_handle_t component : armComponents[j]) {
                node_handle_t at = component;
                if (at == nullptr) {
                    reaches = false;
                    break;
                }
                while (at != port) {
                    if (!isStateUpdate(at)) {
                        reaches = false;
                        break;
                    }
                    const auto normIns = normInputsOf(at);
                    if (normIns.empty()) {
                        reaches = false;
                        break;
                    }
                    at      = nodeDraftOf(at)->ref(normIns.front());
                    updated = true;
                }
                if (!reaches) {
                    break;
                }
            }
            grownInPlace[j] = reaches && updated;
        }
    }
    for (size_t j = 0; j < stateCount; ++j) {
        Type *element       = nullptr;
        node_handle_t value = nullptr;
        if (grownInPlace[j] && next[j] != nullptr) {
            // The arms grew this state in place, so the round leaves the array it updated, and that
            // value is what the round's row is built from: a state whose sequence anyone reads is
            // the copying update's, which hands on an array of its own every round (the plan
            // answers that loop "not in place": `planLoopStateReuse`), and a state read only at
            // its end is updated in place with no position anybody looks at. When the round's value
            // is a row of several states, the position the sequence keeps is that row -- for a
            // struct state, the struct assembled from this round's parts -- and this part's array
            // is one of the row's values, not a position of its own.
            if (deliversOneRow && j < forceStates) {
                roundValues[j] = next[j];
            }
            collected.push_back(stateTypes[j]);
            values.push_back(next[j]);
            sequence.push_back(deliversOneRow ? false : true);
            continue;
        }
        if (appendedShape(j, element, value)) {
            // The append is the collection of the elements, and the state the rounds grew is the
            // array those elements make. The position a round leaves is that round's own state
            // value: the append a sequence reader needs is the copying one, which hands on a new
            // array every round, and the in-place append is written only where the sequence is read
            // at its end alone -- the same rule the in-place marking asks of the state. A part of a
            // split struct is that same state here, so its position is the row's and not an array
            // of its own: what a reader of the sequence sees is the struct built from the round,
            // whose array field is this round's array.
            if (deliversOneRow && j < forceStates) {
                roundValues[j] = next[j];
            }
            collected.push_back(stateTypes[j]);
            values.push_back(next[j]);
            sequence.push_back(deliversOneRow ? false : true);
            continue;
        }
        // A state the program reads as a sequence is one collection slot of its own: the value the
        // body handed on this round is one position of the sequence, whatever the state's shape is.
        // The state itself stays in front of the collections (the final state the `var`s and
        // autodiff read), and the array is what the program sees
        // (attachVisibleLoopSequence). `forceStates` is the number of declared states the delivery
        // reads, and a state past it -- a `var` the body wrote -- is not a position of any value. A
        // head of several states collects them as one tuple, so its states are not slots of their
        // own: the tuple is.
        if (j < forceStates && next[j] != nullptr) {
            if (deliversOneRow) {
                roundValues[j] = next[j];
            } else {
                collected.push_back(stateTypes[j]);
                values.push_back(next[j]);
                sequence.push_back(true);
            }
        }
    }
    // The body's next state values, in state order, then one appended element per collection.
    // They are the values the body computed this round; reading them back through an ACCS of
    // the loop's own value would both lose the append (nothing would use it) and hand the
    // driver the state it started with.
    if (stateCount > 1) {
        // A state the body leaves at a constant -- a literal, or a value folded to one -- is not
        // one of the construction's values: the constant is the construction's template, at that
        // slot (`constructionValuesOf` says why). The round leaves the state at it all the same,
        // so the state's next value this round is the template's member there. What a round
        // writes is not the shape of the value: the value of a loop of several states is one
        // array of the tuples its rounds leave, and a constant element is part of a round's tuple
        // like any other (docs/reference/repetition.cn.md 2.1).
        const auto fill = camel::runtime::fillPayloadOf(*nodeDraftOf(returned), nodeIdOf(returned));
        const node_handle_t tmpl =
            fill.has_value() ? nodeDraftOf(returned)->ref(fill->tmpl) : nullptr;
        for (size_t j = 0; j < stateCount; ++j) {
            if (next[j] != nullptr) {
                continue;
            }
            if (tmpl == nullptr) {
                return {}; // a constant component with no template to read it from
            }
            next[j] = memberReadNodeOf(tmpl, stateTypes[j], static_cast<uint32_t>(j));
        }
    }
    if (deliversOneRow) {
        // The round's value of a head of several states is the tuple the head writes, so the
        // sequence is one array of those tuples (docs/reference/repetition.cn.md 2.1): one
        // slot whose element is the tuple, not one slot per state. The tuple the body hands on is
        // that value already; a body that hands on something else -- a body of several states whose
        // value the builder assembles, or the parts a split made of one struct state -- is built
        // from the round's values, a FILL the builder writes in the other places it makes a tuple.
        // With `rowRoot` the round's value is the struct those parts came out of, rebuilt in the
        // layout the state type had, one FILL per aggregate of the tree.
        std::vector<Type *> visible(stateTypes.begin(), stateTypes.begin() + forceStates);
        Type *rowType =
            rowRoot != nullptr ? rowRoot->type : static_cast<Type *>(TupleType::create(visible));
        const Type *returnType = valueTypeOf(nodeTypeOf(returned));
        node_handle_t row      = nullptr;
        if (returnType == rowType) {
            row = returned;
        } else {
            const uint32_t outerRegion = draft.insertRegion();
            draft.setInsertRegion(body->region);
            std::function<node_handle_t(const SplitPart &)> buildRow =
                [&](const SplitPart &part) -> node_handle_t {
                if (!part.split) {
                    node_handle_t leaf = roundValues[part.component];
                    return leaf != nullptr ? leaf : next[part.component];
                }
                std::vector<node_handle_t> values;
                for (const SplitPart &child : part.children) {
                    values.push_back(buildRow(child));
                }
                const size_t count = values.size();
                std::vector<size_t> slots(count);
                std::iota(slots.begin(), slots.end(), size_t{0});
                const bool isStruct = part.type->code() == TypeCode::Struct;
                const slot_t empty =
                    isStruct ? camel::core::rtdata::toSlot(
                                   ::Struct::create(count, staticValueAllocator(currGraph_)))
                             : camel::core::rtdata::toSlot(
                                   ::Tuple::create(count, staticValueAllocator(currGraph_)));
                node_handle_t source = draft.ref(draft.materializeStaticValue(empty, part.type));
                return fillNodeOf(source, part.type, values);
            };
            if (rowRoot != nullptr) {
                row = buildRow(*rowRoot);
            } else {
                const slot_t empty = camel::core::rtdata::toSlot(
                    ::Tuple::create(forceStates, staticValueAllocator(currGraph_)));
                node_handle_t source = draft.ref(draft.materializeStaticValue(empty, rowType));
                std::vector<node_handle_t> parts(
                    roundValues.begin(),
                    roundValues.begin() + forceStates);
                row = fillNodeOf(source, rowType, parts);
            }
            draft.setInsertRegion(outerRegion);
        }
        collected.push_back(rowType);
        values.push_back(row);
        sequence.push_back(true);
    }
    if (noStateType != nullptr && noStateValue != nullptr) {
        // A head that declares no state hands out its body's value even when the body writes outer
        // `var`s: those are carried as the loop's state, and the repetition's positions are the
        // body's value alone (docs/reference/repetition.cn.md 2.1).
        collected.push_back(noStateType);
        values.push_back(noStateValue);
        sequence.push_back(true);
    }
    if (collected.empty()) {
        return {};
    }
    if (sequenceFlags != nullptr) {
        *sequenceFlags = sequence;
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
    const slot_t empty = camel::core::rtdata::toSlot(
        ::Tuple::create(resultTypes.size(), staticValueAllocator(currGraph_)));
    node_handle_t source = draft.ref(draft.materializeStaticValue(empty, resultType));
    node_handle_t result = fillNodeOf(source, resultType, components);
    draft.setInsertRegion(outerRegion);
    body->output = result;
    body->value  = result;
    body->type   = resultType;
    registerNodeOrigin(context_, result, stateOrigin, "gir.loop.collect");
    return collected;
}

void Builder::setBodyResult(
    const compile_graph_ptr_t &graph, node_handle_t result, uint64_t bodyOrigin,
    Type *recordedType) {
    if (graph->view().exitNode() != runtime::kInvalidNodeRef) {
        return;
    }
    // A function with `var` parameters hands their final values back beside its result
    // (`FunctionType::loweredExitType`): what it returns is the pack, and the wait of the block's
    // GATE moves onto the GATE that hands the pack on.
    const bool packs = graph->funcType() != nullptr && graph->funcType()->varParamCount() > 0;
    if (result == nullptr) {
        // The body gave nothing. A function that declares a value cannot be one: it is reported
        // here, at the body, so that no back end is handed a graph whose declared value has no node
        // to come from (SemanticDiag::BodyGivesNoValue). `packs` does not soften that -- the pack
        // carries the `var` parameters' final values, not the value the signature declares.
        if (bodyOrigin != 0) {
            checkDeclaredReturn(graph, Type::Void(), bodyOrigin);
        }
        result = graph->addStaticDataNode(Data::null());
        if (packs) {
            node_handle_t packed = packVarResults(graph, nullptr, nullptr);
            setGraphReturnFromResult(graph, nodeIdOf(packed), nodeIdOf(packed), nodeTypeOf(packed));
            return;
        }
        setGraphReturnFromResult(graph, nodeIdOf(result), nodeIdOf(result), Type::Void());
        return;
    }
    // The graph returns what the GATE a sync block ends with forwards, not the GATE itself.
    node_handle_t value        = behindSyncGate(result);
    const bool endedInSyncGate = result != value;
    // The body gives the value its block gives, as the checking stage recorded it. The node the
    // tail built stays the block's output: its effects are anchored there. A block recorded as
    // giving nothing -- an assignment's tail, a value no position takes -- gives no value, so the
    // body follows the path a body with no result takes, while `result` keeps the tail reachable.
    // A block the checking stage left unrecorded (one that ends in a `return`) keeps the type of
    // the node it built.
    const bool recordedNoValue = recordedType != nullptr && isVoidGraphExitType(recordedType);
    Type *resultType           = recordedNoValue ? Type::Void() : nodeTypeOf(value);
    const bool givesNoValue    = isVoidGraphExitType(resultType);
    // A body that always gave no value is diagnosed where it did before, at the function; a block
    // whose node had a value and whose tail now gives none is diagnosed at the body.
    const uint64_t origin =
        givesNoValue && !isVoidGraphExitType(nodeTypeOf(value)) ? bodyOrigin : 0;
    checkDeclaredReturn(graph, resultType, origin);
    if (givesNoValue) {
        value = nullptr;
    }
    if (packs) {
        node_handle_t packed = packVarResults(graph, value, nullptr);
        node_handle_t anchor = packed;
        if (endedInSyncGate) {
            anchor = graph->addGateNode(nodeTypeOf(packed));
            linkNodes(LinkType::Norm, packed, anchor);
            writeSyncStatement(result, anchor);
        }
        setGraphReturnFromResult(graph, nodeIdOf(anchor), nodeIdOf(packed), nodeTypeOf(packed));
        return;
    }
    // A body that gives no value hands no node on; the exit is still the tail's node, which keeps
    // its effects reachable (a void result reads no value node; setGraphReturnFromResult ignores
    // it for a void exit).
    setGraphReturnFromResult(
        graph,
        nodeIdOf(result),
        nodeIdOf(value != nullptr ? value : result),
        resultType);
}

} // namespace camel::compile::gir
