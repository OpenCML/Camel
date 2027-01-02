// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/graph/graph_view.h"

#include "camel/runtime/graph_refs.h"
#include "camel/runtime/node_operator_view.h"
#include "refusal_readings.h"
#include "split_internal.h"
#include "transpose/signature.h"

#include "camel/core/derivative.h"
#include "camel/core/loop_kind.h"
#include "camel/core/source/ids.h"
#include "camel/core/tags.h"
#include "camel/core/type/enum.h"
#include "camel/runtime/draft_inline.h"

#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include <cstdlib>
#include <format>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace camel::transforms {

/// A refusal, said at the node of the source graph that caused it: the construct the plumbing does
/// not copy, and why. A build that answered with a graph anyway would be a graph that computes
/// something else (design principles 12.1).
bool refuseAt(
    SplitGraph &refusal, const camel::graph::GraphView &source, gc_node_ref_t ref,
    std::string construct, std::string why) {
    refusal.stop.origin    = ref < source.nodeSlotCount()
                                 ? static_cast<camel::source::origin_id_t>(source.originOf(ref))
                                 : camel::source::kInvalidOriginId;
    refusal.stop.construct = std::move(construct);
    refusal.stop.why       = std::move(why);
    return false;
}

/// The condition of the branch whose value is `join`, or `kInvalidNodeRef` when no branch names it:
/// a `Pick` node fills that value and takes the condition as its input, so the condition of
/// the branch is read off the graph and never guessed from the shape of the arms.
gc_node_ref_t branchConditionOf(const rt::GCGraph *graph, gc_node_ref_t join);

/// The `Pick` node that fills the branch value `join`, or `kInvalidNodeRef`: a branch owns the
/// arm regions, so a walk that wants to enter an arm starts here.
gc_node_ref_t branchNodeOf(const rt::GCGraph *graph, gc_node_ref_t join) {
    const camel::graph::GraphView &view = graph->view();
    if (join >= graph->nodeCount() || !view.isBranchValue(join)) {
        return rt::kInvalidNodeRef;
    }
    return view.branchOf(join);
}

gc_node_ref_t branchConditionOf(const rt::GCGraph *graph, gc_node_ref_t join) {
    const gc_node_ref_t branch = branchNodeOf(graph, join);
    if (branch == rt::kInvalidNodeRef) {
        return rt::kInvalidNodeRef;
    }
    const std::span<const gc_node_ref_t> norm = graph->normInputsOf(branch);
    return norm.empty() ? rt::kInvalidNodeRef : norm.front();
}

/// The node's data inputs: its norm inputs followed by its with inputs, in order (`dataInputsOf`
/// below has the whole of it; the walk is written before it and needs the name).
std::vector<gc_node_ref_t> dataInputsOf(const camel::graph::GraphView &view, gc_node_ref_t ref);

/// What one half finds when it enters a region: which region, which arm of which branch, how many
/// nodes live in it, and how many form ports it takes. This is the entrance a branch cut needs --
/// an arm is a region, and a walk that follows `dataInputsOf` never reaches it -- so these numbers
/// are what a cut can say about an arm before it knows how to build one: the arm is not empty, and
/// it is entered through its form ports rather than through a data input of the branch node.
struct RegionWalk {
    uint32_t region    = 0;
    uint32_t arm       = 0;
    size_t members     = 0;
    size_t ports       = 0;
    size_t nestedPicks = 0; // branches inside the region: a walk that enters one meets another
    size_t outside = 0; // distinct nodes it reads from outside itself -- what the cut must carry
};

RegionWalk walkRegion(const rt::GCGraph *graph, uint32_t regionId) {
    RegionWalk walk;
    walk.region                = regionId;
    const rt::GCRegion *region = graph->region(regionId);
    if (region == nullptr) {
        return walk;
    }
    walk.arm   = region->index;
    walk.ports = graph->regionPorts(regionId).size();
    std::unordered_set<gc_node_ref_t> outside;
    for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
        if (graph->nodeRegion(ref) != regionId) {
            continue;
        }
        ++walk.members;
        const rt::GCNode *node = graph->node(ref);
        if (node == nullptr) {
            continue;
        }
        if (node->kind == rt::GCNodeKind::Pick) {
            ++walk.nestedPicks;
        }
        for (gc_node_ref_t input : dataInputsOf(graph->view(), ref)) {
            // A ref that is not a node of this graph is not in any region, and the region query no
            // longer answers the body for it: ask "is this a node" here (`containsNodeRef`), which
            // is the question, instead of leaning on a region query's fallback for a node that is
            // not there.
            if (graph->containsNodeRef(input) && graph->nodeRegion(input) != regionId) {
                const rt::GCNode *read = graph->node(input);
                if (read != nullptr && read->kind != rt::GCNodeKind::Data) {
                    outside.insert(input);
                }
            }
        }
    }
    walk.outside = outside.size();
    return walk;
}

/// The node a value is read through with the gates that only forward it stripped (the same walk
/// `buildVmapGraph` takes to the exit): a gate consumes what it carries and produces that value.
///
/// The walk itself is `camel/runtime/graph.h#valueBehindGates`, and it reads the gate's **first**
/// input: a gate is `GATE(value, writes...)`, so a walk that took the last input would read the
/// last *write* as the value in any body that printed something. The reading is one function in one
/// header so `split`, `transpose` and `vmap` cannot disagree.
gc_node_ref_t ungated(const rt::GCGraph *graph, gc_node_ref_t ref) {
    return valueBehindGates(*graph, ref);
}

/// The data ports of `ref`, in port order: the ordinary ones and then the context ones. The effect
/// runs are not here on purpose -- a node that has one is refused, never copied without it.
///
/// One query, because the face answers the same list: the ordinary group and then the context one,
/// which is the order this walk has always had. It answers a **merge** too, although a merge is not
/// one of the face's kinds -- what a join carries out of its arms is one of its context ports and a
/// cut has to carry it -- and `test::view_ports` pins that answer against the graph's own, node by
/// node, which is what lets this function name no representation at all.
std::optional<ClosureCallShape>
closureCallShapeOf(const camel::graph::GraphView &view, gc_node_ref_t ref) {
    if (!view.contains(ref) || view.kindOf(ref) != camel::graph::NodeKind::Call) {
        return std::nullopt;
    }
    const std::span<const gc_node_ref_t> with = view.inputs(ref, camel::graph::PortGroup::Context);
    const std::span<const gc_node_ref_t> norm = view.inputs(ref, camel::graph::PortGroup::Normal);
    // The closure stands first in the `with` list; the arguments after it are the `with`
    // parameters of the code itself (a lifted graph over a body that reads a weight carries that
    // list, and the call passes it on). They are carried with the call, not part of its shape.
    if (with.empty() || norm.size() % 2 != 0 || !view.contains(with.front()) ||
        view.kindOf(with.front()) != camel::graph::NodeKind::Bind) {
        return std::nullopt;
    }
    const std::span<const gc_node_ref_t> held =
        view.inputs(with.front(), camel::graph::PortGroup::Context);
    // The closure holds the captured values and then a direction for **every** capture, in the same
    // order (`jvp.cpp#liftedCaptureLayoutOf`): the layout halves by position, whatever the
    // capture's type, and a direction is the capture's tangent space, its own type at zero for a
    // discrete value, or the empty tuple where the user's gradient has no place. Only the count is
    // read here; what the halves hold is checked where the captures are read as parameters
    // (`buildClosureCodeAsParams`).
    if (held.size() % 2 != 0) {
        return std::nullopt;
    }
    return ClosureCallShape{with.front(), norm.size() / 2, held.size() / 2};
}

/// The arguments of a call through a closure, in the order of the lifted signature of its code with
/// the captures as parameters: the argument values, the captured values, the argument tangents, the
/// captures' directions.
static std::vector<gc_node_ref_t> closureCallInputsOf(
    const camel::graph::GraphView &view, gc_node_ref_t ref, const ClosureCallShape &shape) {
    const std::span<const gc_node_ref_t> norm = view.inputs(ref, camel::graph::PortGroup::Normal);
    const std::span<const gc_node_ref_t> with = view.inputs(ref, camel::graph::PortGroup::Context);
    const std::span<const gc_node_ref_t> held =
        view.inputs(shape.bind, camel::graph::PortGroup::Context);
    std::vector<gc_node_ref_t> regrouped;
    regrouped.reserve(norm.size() + held.size() + with.size() - 1);
    regrouped.insert(regrouped.end(), norm.begin(), norm.begin() + shape.values);
    regrouped.insert(regrouped.end(), held.begin(), held.begin() + shape.captures);
    regrouped.insert(regrouped.end(), norm.begin() + shape.values, norm.end());
    regrouped.insert(regrouped.end(), held.begin() + shape.captures, held.end());
    // The `with` arguments of the code follow the four groups, where `dataInputsOf` puts every
    // call's context arguments; the closure itself is not data.
    regrouped.insert(regrouped.end(), with.begin() + 1, with.end());
    return regrouped;
}

std::vector<gc_node_ref_t> dataInputsOf(const camel::graph::GraphView &view, gc_node_ref_t ref) {
    if (const auto shape = closureCallShapeOf(view, ref)) {
        return closureCallInputsOf(view, ref, *shape);
    }
    return view.predecessors(ref, camel::graph::EdgeKind::Data);
}

std::vector<gc_node_ref_t> callCarriesOf(const rt::GCGraph &graph, gc_node_ref_t ref) {
    const auto with = graph.withInputsOf(ref);
    if (closureCallShapeOf(graph.view(), ref).has_value()) {
        // The first `with` input is the closure; the ones after it are the code's own `with`
        // arguments, which the call carries like any call's context arguments.
        return with.size() > 1 ? std::vector<gc_node_ref_t>(with.begin() + 1, with.end())
                               : std::vector<gc_node_ref_t>{};
    }
    return std::vector<gc_node_ref_t>(with.begin(), with.end());
}

/// A construction that makes the tuple `type` out of `members`, in order: the static template is
/// the first ordinary operand (the shape the fill copies) and the values follow it. Every writer of
/// a tuple in a runtime graph uses this shape (modules/transforms/jvp.cpp, `liftedPair`).
gc_node_ref_t fillTuple(rt::GraphDraft &draft, Type *type, std::span<const gc_node_ref_t> members) {
    ::Tuple *emptyMembers = ::Tuple::create(members.size(), mm::autoSpace());
    const gc_node_ref_t source =
        draft.materializeStaticValue(toSlot<camel::core::rtdata::Object *>(emptyMembers), type);
    return draft.addConstruction(type, source, members);
}

/// The **lifted signature** a function value stands for, read from its type alone: a value of a
/// lifted type is the lifted function itself, and a value of `(f: F) => Lift<F>` -- the type of the
/// `jvp(v)` node a lift writes for a call through a value (`jvp.cpp#liftedOperatorType`) -- is the
/// operator whose **answer** is that lifted function. Both answers come from types; nothing is read
/// about which graph the value is, because that is not known until the program runs.
camel::core::type::FunctionType *liftedSignatureOf(const camel::core::type::Type *type) {
    // `as_ptr` is an unchecked cast in a release build, so a value that is not a function (the
    // callee of a call through a value can be a parameter of any type) is told apart by its code.
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    auto *self = const_cast<camel::core::type::FunctionType *>(
        tt::as_ptr<camel::core::type::FunctionType>(const_cast<camel::core::type::Type *>(type)));
    if (self == nullptr) {
        return nullptr;
    }
    if (splitHalvesOf(self).pair != nullptr) {
        return self;
    }
    if (self->normTypesCount() != 1 || !self->hasExitType()) {
        return nullptr;
    }
    if (self->exitType() == nullptr ||
        self->exitType()->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    auto *answer = tt::as_ptr<camel::core::type::FunctionType>(self->exitType());
    if (answer == nullptr || splitHalvesOf(answer).pair == nullptr) {
        return nullptr;
    }
    return answer;
}

/// The **type** of the function value a call through a value names. A `Call` node's callee is its
/// first `with` input (`nodevm.cpp#NodeVMSchedPass::run` reads `withInputs().front()`), and that
/// value's type is the only thing a cut can read about it: which graph it stands for is answered
/// when the program runs, so the halves name the signature and call the transform that answers the
/// graph -- `split(v)` -- instead of reading it.
camel::core::type::FunctionType *
callValueSignatureOf(const camel::graph::GraphView &view, gc_node_ref_t ref) {
    if (!view.contains(ref) || view.kindOf(ref) != camel::graph::NodeKind::Call ||
        closureCallShapeOf(view, ref).has_value()) {
        return nullptr;
    }
    const std::span<const gc_node_ref_t> with = view.inputs(ref, camel::graph::PortGroup::Context);
    if (with.empty()) {
        return nullptr;
    }
    const camel::core::type::Type *callee = view.typeOf(with.front());
    // An operator node's type is the operator's own, whose parameters are the operands the node
    // already holds; the value the node produces is the **exit** of that type, and a call of the
    // node runs that answer (`split(v)(y)`, `jvp(v)(x, dx)`, `lift_transpose(v)(ct, ct_t)`). The
    // call's arguments line up with the answer's parameters, not the operator's, so the callable
    // signature is the exit -- the operator's parameters were consumed where the node was made.
    if (view.kindOf(with.front()) == camel::graph::NodeKind::Oper && callee != nullptr &&
        callee->code() == camel::core::type::TypeCode::Function) {
        const auto *operatorType = tt::as_ptr<FunctionType>(const_cast<Type *>(callee));
        if (operatorType != nullptr && operatorType->exitType() != nullptr &&
            operatorType->exitType()->code() == camel::core::type::TypeCode::Function) {
            callee = operatorType->exitType();
        }
    }
    return liftedSignatureOf(callee);
}

/// The **value** ports of a lifted signature, read from the type by the law the lift is written
/// with (`jvp.cpp#liftSignature`): `Lift<F>` is `F`'s parameters followed by each one's **user**
/// tangent, in the same order, and a parameter with no user gradient (`string`, a function) stands
/// in the tangent half as `()`. A discrete parameter (`n: int`) is not such a case: `Tangent<int>`
/// is `int`, so its slot holds `int`. So a parameter list is a lift exactly when every port is
/// followed, `half` places on, by **its own tangent slot** from the one definition the lift writes
/// (`lift.h#liftTangentOf`) -- and that is what this asks of each pair of ports. Nothing here
/// decides by a count alone: a signature whose second half is not the first half's tangent slots is
/// not a lift, answers no value ports, and then no reader splits its argument list
/// (`Half::halfInputsOf`).
std::vector<size_t> valuePortsOf(const camel::core::type::FunctionType *liftedType) {
    std::vector<size_t> values;
    if (liftedType == nullptr) {
        return values;
    }
    // A nominal lifted callee states its value segment itself (`Jvp<F, m>` or `JvpTangent<F, T,
    // m>`): the one reader of that fact answers the count, and the values are the flat ports before
    // it.
    if (isLiftedCalleeType(liftedType)) {
        const auto count = jvpValueCountOf(liftedType);
        if (!count.has_value()) {
            return values;
        }
        values.reserve(*count);
        for (size_t i = 0; i < *count; ++i) {
            values.push_back(i);
        }
        return values;
    }
    const size_t count = liftedType->normTypesCount();
    if (count == 0 || count % 2 != 0) {
        return values;
    }
    const size_t half = count / 2;
    values.reserve(half);
    for (size_t i = 0; i < half; ++i) {
        const Type *value   = liftedType->normTypeAt(i);
        const Type *tangent = liftedType->normTypeAt(half + i);
        if (value == nullptr || tangent == nullptr) {
            return {};
        }
        // The second half is the value's tangent slot from the one definition (`liftTangentOf`,
        // principle 12.1): `int` for a discrete parameter, `()` where the user has no gradient. The
        // lift law writes it and this asks that one answer, not the machinery's different space.
        if (tangent != liftTangentOf(const_cast<Type *>(value))) {
            return {};
        }
        values.push_back(i);
    }
    return values;
}

/// The type of `split(f)` for a function of this type: `(f: F) => forward`, built from the **same
/// law** the operator's resolver asks (`split_operator.cpp#splitOperatorSignature`), so a
/// `split(v)` a cut writes is typed exactly as a `split(v)` a program writes is.
FunctionType *splitOperatorType(FunctionType *function) {
    const SplitHalves halves = splitHalvesOf(function);
    if (halves.pair == nullptr) {
        return nullptr;
    }
    camel::core::type::FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(const_cast<Type *>(halves.pair));
    // The operator value is the callee of the call of the half it answers, and a call is judged by
    // the clause its callee states: the operator states the lifted function's own, the same clause
    // its halves carry (`splitHalvesWith`) and the one `transposeOperatorType` states.
    return factory.build()->withResources(function->resources());
}

/// Which parameter a lifted port belongs to, and whether it is that parameter's tangent. A port
/// that is no parameter's (a seeded value, a residual) answers `npos` and false.
///
/// One mapping, written once: the lift's parameters are `count / 2` values followed by `count / 2`
/// tangents, so port `k < half` is parameter `k`'s value and port `half + k` is its tangent. Every
/// reader of that column walks the same list, and the halves are the same length by construction
/// (a `()` slot for a parameter without a tangent space), so no reader has to skip anything.
std::pair<size_t, bool>
parameterOfPort(const camel::core::type::FunctionType *liftedType, size_t port) {
    constexpr size_t kNone = static_cast<size_t>(-1);
    if (liftedType == nullptr) {
        return {kNone, false};
    }
    const size_t count = liftedType->normTypesCount();
    const size_t half  = count / 2;
    if (port < half) {
        return {port, false};
    }
    if (port < count) {
        return {port - half, true};
    }
    return {kNone, false};
}

/// The two halves of the **answer**, read member by member from the lifted type
/// (`liftedShapeOf` / `liftedMemberOf`, `lift.h`) instead of from two places in the exit's node.
///
/// A lifted answer has two forms, and the type says which one it is:
///
///   - `Lift<R>` is the pair `(R, Tangent<R>)` -- the ordinary case. The exit's two members are the
///     halves as they stand: the forward half's answer and the backward half's.
///   - `Lift<R>` is a tuple of member lifts -- an answer that holds a function. Each member is read
///     back into the source member it came from: a **value** member is itself a pair, and gives its
///     value leg to the forward half and its tangent leg to the backward half; a **function**
///     member gives the lifted function to the forward half and nothing to the backward half, since
///     a function has no tangent space (design principles 12.1).
///
/// Reading two positions instead of this law is what made a cut of a lifted graph walk into a
/// tangent its own value half cannot have: in the second form the answer's first member is itself a
/// pair, so handing it to the forward half as it stands hands it both legs.
struct ExitHalves {
    /// One **function member** of an answer that lifts by component: the placement of the un-lifted
    /// function its forward half answers, and the tuple of its captures' tangents.
    ///
    /// The lifted answer names the function's **lift** -- the signature `Lift<F>` the lift writes
    /// where the value is read (`jvp(v)`). The forward half does not have the directions a lifted
    /// closure closes over (they are the backward half's values), so it answers the function the
    /// lift was made from: the code the lift's target names its lineage after, closed over the
    /// capture **values** alone. The closure a call of that function needs then exists in the
    /// second half, built from the first half's residuals and the second half's values, and the
    /// backward half answers for the member the tangents of those captures -- the tuple whose type
    /// is read from the lifted closure's capture ports, carried on the backward graph's closure
    /// like a residual and not in any public type. `Lift` and `Tangent` are untouched: a function
    /// still has no tangent space.
    struct FunctionAnswer {
        /// The lifted member node in the source graph.
        gc_node_ref_t member = rt::kInvalidNodeRef;
        /// The function value the forward half answers: the primal value node (`v` of `jvp(v)`).
        gc_node_ref_t source = rt::kInvalidNodeRef;
        /// The un-lifted function type the forward half answers the member with.
        Type *sourceType = nullptr;
        /// The code the lift was made from; invalid when the lift did not close the value over
        /// moving captures (a function value that is no lifted closure).
        GraphId primalCode = rt::kInvalidGraphId;
        /// The graph of `primalCode`, as the lifted graph's reference table holds it: the closure
        /// the forward half builds names the graph a program it may not be the split's own holds.
        const rt::GCGraph *primal = nullptr;
        /// The capture values the forward half closes the primal code on (the first closure ports
        /// of the lifted closure's capture list).
        std::vector<gc_node_ref_t> valueCaptures;
        /// The captures' directions: the lifted closure's capture ports after the values, one per
        /// capture (`jvp.cpp#liftedCaptureLayoutOf`), whatever the capture's type.
        std::vector<gc_node_ref_t> directionCaptures;
        /// The tuple type of the directions -- the type of the slot the backward half answers for
        /// this member, read from the lifted closure's capture ports.
        Type *captureTangents = nullptr;
        /// Where reading the member's function value stopped when it did not reach a closure of
        /// this graph: the node the reader stopped at and why. Empty `stopWhy` with an invalid
        /// `primalCode` is not left as a silent "nothing more to read".
        gc_node_ref_t stopNode = rt::kInvalidNodeRef;
        std::string stopWhy;
    };
    /// The nodes the forward half copies, in the answer's member order.
    std::vector<gc_node_ref_t> forward;
    /// For each entry of `forward`, `npos` for a value member and the index of its
    /// `FunctionAnswer` for a function member.
    std::vector<size_t> functionOf;
    std::vector<FunctionAnswer> functions;
    /// The nodes the backward half copies, one per **value** member, in the same order.
    std::vector<gc_node_ref_t> tangent;
    /// Why the answer is not a form `Lift` writes; empty when it is.
    std::string why;
    bool ok() const { return why.empty(); }
    static constexpr size_t kNoFunction = static_cast<size_t>(-1);
    /// The function member the forward root at `at` answers, or null for a value member.
    const FunctionAnswer *functionAt(size_t at) const {
        return at < functionOf.size() && functionOf[at] != kNoFunction ? &functions[functionOf[at]]
                                                                       : nullptr;
    }
};

/// The operand of `jvp(v)`: the operator must read its function operand's graph and have the lifted
/// type.
std::optional<gc_node_ref_t> functionLiftOperandOf(const rt::GCGraph &graph, gc_node_ref_t value) {
    const rt::GCNode *face = graph.node(value);
    if (face == nullptr || face->kind != rt::GCNodeKind::Oper || face->dataType() == nullptr) {
        return std::nullopt;
    }
    const auto *oper = graph.nodeBodyAs<rt::GCOperBody>(value);
    if (oper == nullptr || oper->oper == camel::core::kNoOper ||
        !camel::core::OperatorTable::instance().readsGraphs(oper->oper)) {
        return std::nullopt;
    }
    const std::span<const gc_node_ref_t> operands = graph.normInputsOf(value);
    if (operands.size() != 1) {
        return std::nullopt;
    }
    const rt::GCNode *operand = graph.node(operands.front());
    if (operand == nullptr || operand->dataType() == nullptr ||
        operand->dataType()->code() != TypeCode::Function) {
        return std::nullopt;
    }
    Type *lifted = liftedValueTypeOf(const_cast<Type *>(operand->dataType()));
    if (lifted == nullptr || !const_cast<Type *>(face->dataType())->equals(lifted)) {
        return std::nullopt;
    }
    return operands.front();
}

const rt::GCGraph *calleeGraphOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    const rt::Program *fallback, const std::unordered_map<gc_node_ref_t, GraphId> *overrides);

/// The function values the reader has asked on the chain it is following. A value asked again is a
/// cycle; the chain is reported rather than a length cap, so a legitimate chain has no bound. The
/// ports of a code graph are read from the call that passes them in, so the path also carries those
/// actual arguments while the call's answer is followed.
struct FunctionReadPath {
    struct Step {
        const rt::GCGraph *graph;
        gc_node_ref_t value;
    };
    struct PortValue {
        const rt::GCGraph *graph = nullptr;
        gc_node_ref_t value      = rt::kInvalidNodeRef;
    };
    struct CodePorts {
        const rt::GCGraph *code = nullptr;
        /// One value per `callPortAt` position of `code`: ordinary ports, `with` ports, captures.
        std::vector<PortValue> values;
    };
    std::vector<Step> steps;
    std::vector<CodePorts> codePorts;
};

std::optional<size_t> codePortIndex(const rt::GCGraph &code, gc_node_ref_t port) {
    const auto norm = code.normPorts();
    for (size_t i = 0; i < norm.size(); ++i) {
        if (norm[i] == port) {
            return i;
        }
    }
    const auto with = code.withPorts();
    for (size_t i = 0; i < with.size(); ++i) {
        if (with[i] == port) {
            return norm.size() + i;
        }
    }
    const auto closure = code.closureNodes();
    for (size_t i = 0; i < closure.size(); ++i) {
        if (closure[i] == port) {
            return norm.size() + with.size() + i;
        }
    }
    return std::nullopt;
}

std::optional<FunctionReadPath::PortValue>
pathPortValue(const FunctionReadPath &path, const rt::GCGraph &code, gc_node_ref_t port) {
    const std::optional<size_t> index = codePortIndex(code, port);
    if (!index.has_value()) {
        return std::nullopt;
    }
    for (auto entry = path.codePorts.rbegin(); entry != path.codePorts.rend(); ++entry) {
        if (entry->code != &code || *index >= entry->values.size()) {
            continue;
        }
        const FunctionReadPath::PortValue &value = entry->values[*index];
        if (value.graph != nullptr && value.value != rt::kInvalidNodeRef) {
            return value;
        }
    }
    return std::nullopt;
}

/// Records the actual values of `code`'s ports for the call that passed them in: the call's
/// ordinary arguments, its `with` arguments, and the captures its closure (the call's bind) holds.
/// The code's own port lists are the only names used; no search over graphs of the same type is
/// made.
void recordCodePorts(
    FunctionReadPath &path, const rt::GCGraph &code, const rt::GCGraph &caller, gc_node_ref_t call,
    const ResolvedFunctionValue &callee) {
    FunctionReadPath::CodePorts entry;
    entry.code = &code;
    entry.values.resize(rt::callPortCount(code));
    const auto set = [&](size_t index, const rt::GCGraph *graph, gc_node_ref_t value) {
        if (index < entry.values.size() && graph != nullptr && value != rt::kInvalidNodeRef) {
            entry.values[index] = {graph, value};
        }
    };
    const rt::GCGraph *callGraph =
        caller.node(call) != nullptr && caller.node(call)->kind == rt::GCNodeKind::Call ? &caller
                                                                                        : nullptr;
    const std::span<const gc_node_ref_t> normInputs = caller.normInputsOf(call);
    const std::span<const gc_node_ref_t> withInputs = caller.withInputsOf(call);
    const auto normPorts                            = code.normPorts();
    const auto withPorts                            = code.withPorts();
    const auto closurePorts                         = code.closureNodes();
    const std::optional<ClosureCallShape> shape =
        callGraph != nullptr ? closureCallShapeOf(caller.view(), call) : std::nullopt;
    for (size_t i = 0; i < normPorts.size() && i < normInputs.size(); ++i) {
        set(i, &caller, normInputs[i]);
    }
    const size_t skipped = callGraph != nullptr && !withInputs.empty() ? 1 : 0;
    for (size_t i = 0; i < withPorts.size() && i + skipped < withInputs.size(); ++i) {
        set(normPorts.size() + i, &caller, withInputs[i + skipped]);
    }
    if (shape.has_value()) {
        const std::span<const gc_node_ref_t> held = caller.withInputsOf(
            shape->bind); // the captures the call's closure holds, values then directions
        for (size_t i = 0; i < closurePorts.size() && i < held.size(); ++i) {
            set(normPorts.size() + withPorts.size() + i, &caller, held[i]);
        }
    } else if (callee.bound) {
        const rt::GCGraph *captureGraph =
            callee.captureGraph != nullptr ? callee.captureGraph : &caller;
        for (size_t i = 0; i < closurePorts.size() && i < callee.bound->captures.size(); ++i) {
            set(normPorts.size() + withPorts.size() + i, captureGraph, callee.bound->captures[i]);
        }
    }
    path.codePorts.push_back(std::move(entry));
}

std::string
functionReadChainText(const FunctionReadPath &path, const rt::GCGraph &graph, gc_node_ref_t value) {
    std::string chain;
    for (const FunctionReadPath::Step &step : path.steps) {
        chain += "graph " + std::to_string(static_cast<unsigned>(step.graph->id())) + " node " +
                 std::to_string(static_cast<unsigned>(step.value)) + " -> ";
    }
    chain += "graph " + std::to_string(static_cast<unsigned>(graph.id())) + " node " +
             std::to_string(static_cast<unsigned>(value));
    return chain;
}

const ::Function *runtimeFunctionValueOf(
    const rt::GCGraph &graph, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, gc_node_ref_t ref) {
    std::unordered_set<gc_node_ref_t> resolveSeen;
    std::unordered_set<gc_node_ref_t> tupleSeen;
    using TupleView = std::pair<const ::Tuple *, const camel::core::type::TupleType *>;
    std::function<std::optional<TupleView>(gc_node_ref_t)> tupleView;
    std::function<const ::Function *(gc_node_ref_t)> resolve;
    const auto captureIndex = [&](gc_node_ref_t node) -> std::optional<size_t> {
        if (closureSlots == nullptr || closureTypes == nullptr) {
            return std::nullopt;
        }
        const auto captures = graph.view().ports(camel::graph::PortGroup::Capture);
        for (size_t at = 0; at < captures.size(); ++at) {
            if (captures[at] == node) {
                return at;
            }
        }
        return std::nullopt;
    };
    const auto constantAt = [&](gc_node_ref_t at) -> const ::Function * {
        const rt::GCNode *node = graph.node(at);
        if (node == nullptr || node->kind != rt::GCNodeKind::Data) {
            return nullptr;
        }
        const std::optional<slot_t> constant = graph.view().constantOf(at);
        Type *const type                     = const_cast<Type *>(graph.view().typeOf(at));
        if (!constant.has_value() || type == nullptr || type->code() != TypeCode::Function) {
            return nullptr;
        }
        const ::Function *const value =
            camel::core::rtdata::fromSlot<const ::Function *>(*constant);
        return value != nullptr && value->graph() != nullptr ? value : nullptr;
    };
    const auto capturedAt = [&](gc_node_ref_t at) -> const ::Function * {
        const auto index = captureIndex(at);
        if (!index.has_value() || *index >= closureTypes->size() ||
            *index >= closureSlots->size()) {
            return nullptr;
        }
        Type *const type = closureTypes->typeAt(*index);
        if (type == nullptr || type->code() != TypeCode::Function) {
            return nullptr;
        }
        const ::Function *const value =
            camel::core::rtdata::fromSlot<const ::Function *>(closureSlots->slotAt(*index));
        return value != nullptr && value->graph() != nullptr ? value : nullptr;
    };
    tupleView = [&](gc_node_ref_t at) -> std::optional<TupleView> {
        if (!tupleSeen.insert(at).second) {
            return std::nullopt;
        }
        const rt::GCNode *const node = graph.node(at);
        if (node == nullptr) {
            return std::nullopt;
        }
        if (node->kind == rt::GCNodeKind::Gate) {
            const auto norm = graph.normInputsOf(at);
            return norm.empty() ? std::nullopt : tupleView(norm.front());
        }
        if (node->kind == rt::GCNodeKind::Data) {
            const std::optional<slot_t> constant = graph.view().constantOf(at);
            Type *const type                     = const_cast<Type *>(graph.view().typeOf(at));
            if (constant.has_value() && type != nullptr && type->code() == TypeCode::Tuple) {
                const auto *const tupleType =
                    static_cast<const camel::core::type::TupleType *>(type);
                const ::Tuple *const tuple =
                    camel::core::rtdata::fromSlot<const ::Tuple *>(*constant);
                if (tuple != nullptr) {
                    return TupleView{tuple, tupleType};
                }
            }
            return std::nullopt;
        }
        if (node->kind == rt::GCNodeKind::Port) {
            const auto index = captureIndex(at);
            if (index.has_value() && *index < closureTypes->size()) {
                Type *const type = closureTypes->typeAt(*index);
                if (type != nullptr && type->code() == TypeCode::Tuple) {
                    const auto *const tupleType =
                        static_cast<const camel::core::type::TupleType *>(type);
                    const ::Tuple *const tuple = camel::core::rtdata::fromSlot<const ::Tuple *>(
                        closureSlots->slotAt(*index));
                    if (tuple != nullptr) {
                        return TupleView{tuple, tupleType};
                    }
                }
            }
            return std::nullopt;
        }
        const auto read = memberReadOf(graph, at);
        if (read.has_value() && read->kind == camel::runtime::MemberKind::TupleIndex) {
            const auto base = tupleView(read->value);
            if (!base.has_value() || read->place >= base->second->size()) {
                return std::nullopt;
            }
            Type *const memberType = base->second->typeAt(read->place);
            if (memberType != nullptr && memberType->code() == TypeCode::Tuple) {
                const ::Tuple *const member = camel::core::rtdata::fromSlot<const ::Tuple *>(
                    base->first->slotAt(read->place));
                if (member != nullptr) {
                    return TupleView{
                        member,
                        static_cast<const camel::core::type::TupleType *>(memberType)};
                }
            }
        }
        return std::nullopt;
    };
    resolve = [&](gc_node_ref_t at) -> const ::Function * {
        if (!resolveSeen.insert(at).second) {
            return nullptr;
        }
        const rt::GCNode *const node = graph.node(at);
        if (node == nullptr) {
            return nullptr;
        }
        if (const ::Function *value = constantAt(at)) {
            return value;
        }
        if (const ::Function *value = capturedAt(at)) {
            return value;
        }
        if (node->kind == rt::GCNodeKind::Gate) {
            const auto norm = graph.normInputsOf(at);
            return norm.empty() ? nullptr : resolve(norm.front());
        }
        const auto read = memberReadOf(graph, at);
        if (!read.has_value() || read->kind != camel::runtime::MemberKind::TupleIndex) {
            return nullptr;
        }
        if (const auto fill = fillPayloadOf(graph, read->value);
            fill.has_value() && fill->fillKind == rt::GCFillKind::Tuple) {
            for (size_t k = 0; k < fill->values.size(); ++k) {
                if (fill->slotOf(k) != read->place) {
                    continue;
                }
                if (const ::Function *value = resolve(fill->values[k])) {
                    return value;
                }
            }
        }
        if (const auto view = tupleView(read->value)) {
            if (read->place < view->second->size() &&
                view->second->typeAt(read->place) != nullptr &&
                view->second->typeAt(read->place)->code() == TypeCode::Function) {
                const ::Function *const value = camel::core::rtdata::fromSlot<const ::Function *>(
                    view->first->slotAt(read->place));
                if (value != nullptr && value->graph() != nullptr) {
                    return value;
                }
            }
        }
        return nullptr;
    };
    return resolve(ref);
}

bool resolveFunctionValueIn(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value,
    ResolvedFunctionValue &out, FunctionReadPath &path, const ::Tuple *closureSlots = nullptr,
    const camel::core::type::TupleType *closureTypes = nullptr, bool runtimeValues = false);
bool resolveMemberFunctionIn(
    const rt::GCGraph &graph, const rt::Program *program, const MemberRead &read,
    ResolvedFunctionValue &out, FunctionReadPath &path);

gc_node_ref_t memberValueAtPlace(const rt::GCGraph &graph, gc_node_ref_t value, size_t place) {
    if (const auto fill = fillPayloadOf(graph, value);
        fill.has_value() && fill->fillKind == rt::GCFillKind::Tuple) {
        for (size_t i = 0; i < fill->values.size(); ++i) {
            if (static_cast<size_t>(fill->slotOf(i)) == place) {
                return fill->values[i];
            }
        }
    }
    return rt::kInvalidNodeRef;
}

bool resolveMemberFunctionIn(
    const rt::GCGraph &graph, const rt::Program *program, const MemberRead &read,
    ResolvedFunctionValue &out, FunctionReadPath &path) {
    const gc_node_ref_t base = ungated(&graph, read.value);
    const rt::GCNode *face   = graph.node(base);
    if (face == nullptr) {
        out.stopNode = base;
        out.stopWhy  = "the value a function member is read from has no node";
        return false;
    }
    if (face->kind == rt::GCNodeKind::Call || face->kind == rt::GCNodeKind::Func) {
        const rt::GCGraph *code = nullptr;
        ResolvedFunctionValue callee;
        const bool callBase = face->kind == rt::GCNodeKind::Call;
        if (face->kind == rt::GCNodeKind::Func) {
            // A direct call names its code in the node; its exit is the answer the member is read
            // from.
            code = calleeGraphOf(graph, program, base);
        } else {
            const std::span<const gc_node_ref_t> carried = graph.withInputsOf(base);
            if (carried.empty()) {
                out.stopNode = base;
                out.stopWhy  = "the answer call the member is read from passes no callee";
                return false;
            }
            if (!resolveFunctionValueIn(graph, program, carried.front(), callee, path)) {
                out          = callee;
                out.stopNode = base;
                out.stopWhy  = callee.stopWhy;
                return false;
            }
            if (program != nullptr && callee.bound) {
                code = program->graph(callee.bound->target);
            } else if (callee.codeOnly != nullptr) {
                code = callee.codeOnly;
            }
        }
        if (code == nullptr || code->nodeCount() == 0) {
            out.stopNode = base;
            out.stopWhy  = "the callee the answer is read from has no graph to read its exit from";
            return false;
        }
        const gc_node_ref_t exit   = ungated(code, code->exitNodeRef());
        const gc_node_ref_t member = memberValueAtPlace(*code, exit, read.place);
        if (member == rt::kInvalidNodeRef) {
            out.stopNode = base;
            out.stopWhy = "the answer holds no tuple member at the place the function is read from";
            return false;
        }
        const size_t portsBefore = path.codePorts.size();
        if (callBase) {
            recordCodePorts(path, *code, graph, base, callee);
        }
        const bool resolved = resolveFunctionValueIn(*code, program, member, out, path);
        path.codePorts.resize(portsBefore);
        return resolved;
    }
    const gc_node_ref_t member = memberValueAtPlace(graph, base, read.place);
    if (member != rt::kInvalidNodeRef) {
        return resolveFunctionValueIn(graph, program, member, out, path);
    }
    out.stopNode = base;
    out.stopWhy  = "the value a function member is read from is not a tuple holding that member";
    return false;
}

bool resolveFunctionValueIn(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value,
    ResolvedFunctionValue &out, FunctionReadPath &path, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, bool runtimeValues) {
    if (runtimeValues) {
        if (const ::Function *const known =
                runtimeFunctionValueOf(graph, closureSlots, closureTypes, value);
            known != nullptr) {
            out.source = value;
            out.value  = known;
            return true;
        }
    }
    value                  = ungated(&graph, value);
    const rt::GCNode *face = graph.node(value);
    if (face == nullptr) {
        out.stopNode = value;
        out.stopWhy  = "the function value has no node";
        return false;
    }
    for (const FunctionReadPath::Step &step : path.steps) {
        if (step.graph == &graph && step.value == value) {
            out.stopNode = value;
            out.stopWhy  = "the chain of calls and members a function value passes through is a "
                           "cycle: " +
                           functionReadChainText(path, graph, value);
            return false;
        }
    }
    path.steps.push_back({&graph, value});
    struct ReadStep {
        std::vector<FunctionReadPath::Step> &steps;
        ~ReadStep() { steps.pop_back(); }
    } readStep{path.steps};
    if (face->kind == rt::GCNodeKind::Bind) {
        out.source       = value;
        out.boundNode    = value;
        out.captureGraph = &graph;
        out.bound        = rt::bindOf(graph, value);
        if (!out.bound) {
            out.stopNode = value;
            out.stopWhy  = "the bind node names no closure target";
            return false;
        }
        return true;
    }
    if (const std::optional<gc_node_ref_t> operand = functionLiftOperandOf(graph, value);
        operand.has_value()) {
        ResolvedFunctionValue inner;
        if (!resolveFunctionValueIn(graph, program, *operand, inner, path)) {
            out          = inner;
            out.source   = *operand;
            out.stopNode = inner.stopNode != rt::kInvalidNodeRef ? inner.stopNode : value;
            return false;
        }
        out        = inner;
        out.source = *operand;
        return true;
    }
    if (face->kind == rt::GCNodeKind::Port) {
        out.source = value;
        if (const std::optional<FunctionReadPath::PortValue> actual =
                pathPortValue(path, graph, value);
            actual.has_value()) {
            ResolvedFunctionValue inner;
            if (!resolveFunctionValueIn(*actual->graph, program, actual->value, inner, path)) {
                out          = inner;
                out.source   = actual->value;
                out.stopNode = inner.stopNode != rt::kInvalidNodeRef ? inner.stopNode : value;
                return false;
            }
            out        = inner;
            out.source = inner.source != rt::kInvalidNodeRef ? inner.source : actual->value;
            return true;
        }
        out.stopNode = value;
        out.stopWhy  = "the function value is a port of graph " +
                       std::to_string(static_cast<unsigned>(graph.id())) + " node " +
                       std::to_string(static_cast<unsigned>(value)) +
                       ", and no call on the chain being read passes that port a value";
        return false;
    }
    if (face->kind == rt::GCNodeKind::Oper) {
        const std::optional<MemberRead> read = memberReadOf(graph, value);
        if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
            out.stopNode = value;
            out.stopWhy  = "the function member is read by something other than a tuple place";
            return false;
        }
        ResolvedFunctionValue member;
        const bool found = resolveMemberFunctionIn(graph, program, *read, member, path);
        if (!found) {
            out          = member;
            out.source   = value;
            out.stopNode = member.stopNode != rt::kInvalidNodeRef ? member.stopNode : value;
            return false;
        }
        out = member;
        // The function value the current graph holds is the member the call answer carries; a
        // closure behind a call answer lives in that answer's graph and its captures stay there.
        if (out.captureGraph == &graph && out.boundNode != rt::kInvalidNodeRef) {
            out.source = out.boundNode;
        } else {
            out.source = value;
        }
        return true;
    }
    if (face->kind == rt::GCNodeKind::Data && face->dataType() != nullptr &&
        face->dataType()->code() == TypeCode::Function) {
        out.source       = value;
        const auto named = graph.staticFunctionGraphOf(value);
        if (named.graph != nullptr) {
            out.codeOnly = named.graph;
            out.stopNode = value;
            out.stopWhy  = "the function value names a static graph; its captures, if any, are "
                           "not nodes of the graph being read";
            return true;
        }
        out.stopNode = value;
        out.stopWhy  = "the function value in a data node names no graph this graph can read";
        return false;
    }
    if (face->kind == rt::GCNodeKind::Call) {
        const std::span<const gc_node_ref_t> carried = graph.withInputsOf(value);
        if (carried.empty()) {
            out.stopNode = value;
            out.stopWhy  = "the call yielding the function value passes no callee";
            return false;
        }
        ResolvedFunctionValue callee;
        if (!resolveFunctionValueIn(graph, program, carried.front(), callee, path)) {
            out          = callee;
            out.source   = value;
            out.stopNode = value;
            return false;
        }
        const rt::GCGraph *code = nullptr;
        if (program != nullptr && callee.bound) {
            code = program->graph(callee.bound->target);
        } else if (callee.codeOnly != nullptr) {
            code = callee.codeOnly;
        }
        if (code == nullptr || code->nodeCount() == 0) {
            out.stopNode = value;
            out.stopWhy  = "the call's callee has no graph whose exit is the function value";
            return false;
        }
        const gc_node_ref_t exit = ungated(code, code->exitNodeRef());
        ResolvedFunctionValue answer;
        const size_t portsBefore = path.codePorts.size();
        recordCodePorts(path, *code, graph, value, callee);
        const bool resolved = resolveFunctionValueIn(*code, program, exit, answer, path);
        path.codePorts.resize(portsBefore);
        if (!resolved) {
            out        = answer;
            out.source = value;
            return false;
        }
        out        = answer;
        out.source = value;
        return true;
    }
    if (face->kind == rt::GCNodeKind::Func) {
        // A direct call names its code in the node: its exit is the answer the call yields.
        const rt::GCGraph *code = calleeGraphOf(graph, program, value);
        if (code == nullptr || code->nodeCount() == 0) {
            out.stopNode = value;
            out.stopWhy  = "the call's callee has no graph whose exit is the function value";
            return false;
        }
        const gc_node_ref_t exit = ungated(code, code->exitNodeRef());
        ResolvedFunctionValue answer;
        const size_t portsBefore = path.codePorts.size();
        recordCodePorts(path, *code, graph, value, ResolvedFunctionValue{});
        const bool resolved = resolveFunctionValueIn(*code, program, exit, answer, path);
        path.codePorts.resize(portsBefore);
        if (!resolved) {
            out        = answer;
            out.source = value;
            return false;
        }
        out        = answer;
        out.source = value;
        return true;
    }
    out.source   = value;
    out.stopNode = value;
    out.stopWhy =
        "the function value is decided at run time, so the code it names is not known here";
    return false;
}

bool resolveFunctionValue(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value,
    ResolvedFunctionValue &out) {
    FunctionReadPath path;
    return resolveFunctionValueIn(graph, program, value, out, path);
}

bool resolveFunctionValue(
    const rt::GCGraph &graph, const rt::Program *program, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, gc_node_ref_t value,
    ResolvedFunctionValue &out) {
    FunctionReadPath path;
    return resolveFunctionValueIn(
        graph,
        program,
        value,
        out,
        path,
        closureSlots,
        closureTypes,
        true);
}

const ::Function *knownFunctionValueInGraph(
    const rt::GCGraph &graph, const ::Tuple *closureSlots,
    const camel::core::type::TupleType *closureTypes, gc_node_ref_t value) {
    ResolvedFunctionValue resolved;
    if (!resolveFunctionValue(graph, nullptr, closureSlots, closureTypes, value, resolved)) {
        return nullptr;
    }
    return resolved.value;
}

bool resolveMemberFunction(
    const rt::GCGraph &graph, const rt::Program *program, const MemberRead &read,
    ResolvedFunctionValue &out) {
    FunctionReadPath path;
    return resolveMemberFunctionIn(graph, program, read, out, path);
}

/// The function value an **answer's** lifted member node stands for, and what closes it: read from
/// the graph because the answer's type alone cannot say which graph a function value is.
///
/// The member is `jvp(v)` for a function member (the lift writes a function's lift where the value
/// is read); `v` is the function value of the un-lifted world, and its type is the un-lifted
/// function the forward half answers. The reader follows the value by `resolveFunctionValue`; a
/// closure the lift made over moving captures holds, after its value captures, one direction for
/// **every** capture (`jvp.cpp#liftedCaptureLayoutOf`: the capture's tangent space, its own type
/// at zero for a discrete value, `()` where the user's gradient has no place); the code it lifts
/// is its target's lineage, and how many captures are values is the primal code's own closure port
/// count.
/// Any other function value (a named function, a parameter, a closure the lift did not make over
/// moving captures) is copied as it stands; its capture tangents slot is the empty tuple. When the
/// reader cannot reach a closure of this graph, the node and reason are recorded in
/// `FunctionAnswer::stopNode`/`stopWhy` instead of returning silently.
bool readFunctionAnswer(
    const rt::GCGraph &graph, const rt::Program *program,
    const camel::core::context::Context *context, gc_node_ref_t member,
    ExitHalves::FunctionAnswer &fn, std::string &why) {
    fn.member = ungated(&graph, member);
    ResolvedFunctionValue resolved;
    const bool followed = resolveFunctionValue(graph, program, fn.member, resolved);
    fn.source           = resolved.source != rt::kInvalidNodeRef ? resolved.source : fn.member;
    const rt::GCNode *sourceFace = graph.node(fn.source);
    fn.sourceType = sourceFace != nullptr ? const_cast<Type *>(sourceFace->dataType()) : nullptr;
    if (fn.sourceType == nullptr || fn.sourceType->code() != TypeCode::Function) {
        why = "a function member of the answer is a value whose type is not a function, so the "
              "forward half cannot answer it un-lifted";
        return false;
    }
    fn.captureTangents = TupleType::create(std::vector<Type *>{});
    if (!followed || !resolved.bound || resolved.captureGraph != &graph ||
        resolved.boundNode != fn.source) {
        fn.stopNode = resolved.stopNode != rt::kInvalidNodeRef ? resolved.stopNode : fn.source;
        if (!resolved.stopWhy.empty()) {
            fn.stopWhy = resolved.stopWhy;
        } else if (resolved.bound && resolved.captureGraph != &graph) {
            fn.stopWhy =
                "the function value's code is known, but the captures its closure names are "
                "nodes of the graph that answered it, not of this graph";
        } else {
            fn.stopWhy = "the function value is not a closure of this graph whose code the reader "
                         "can follow";
        }
        return true;
    }
    const auto &bound         = *resolved.bound;
    const rt::GCGraph *target = program != nullptr ? program->graph(bound.target) : nullptr;
    // The code the lifted graph was made from lives in the program the lift read it from, which is
    // not the program the lifted value names. The lifted graph's own reference table holds it when
    // the lift names it; a lift that read the code's body into its own graph names it nowhere, and
    // then the published programs are asked for the identity the lineage states.
    const rt::GCGraph *primal = nullptr;
    if (target != nullptr && rt::isValid(target->lineage())) {
        for (rt::GCGraph *candidate : target->refs()) {
            if (candidate != nullptr && candidate->id() == target->lineage()) {
                primal = candidate;
                break;
            }
        }
        if (primal == nullptr && context != nullptr) {
            camel::core::context::ContextRuntimeFacts(*context).forEachRuntimeProgram(
                [&](const rt::Program &candidate) {
                    if (primal == nullptr) {
                        primal = candidate.graph(target->lineage());
                    }
                });
        }
    }
    if (target == nullptr || primal == nullptr || !rt::isValid(target->lineage()) ||
        target->lineage() == bound.target || target->funcType() == nullptr ||
        !target->funcType()->isInstanceOfTypeFunction("Jvp")) {
        fn.stopNode = fn.source;
        fn.stopWhy  = "the closure's code is known, but it is not the lifted code of a Jvp target";
        return true;
    }
    // The captures of the lifted closure are its code's closure ports: the value captures come
    // first, then one direction for **every** capture (`liftedCaptureLayoutOf`). How many are
    // values is the primal code's own closure port count, so the two are read against the same
    // list the lift read.
    const size_t values = primal->closureNodes().size();
    if (bound.captures.size() < values) {
        why =
            "a lifted closure of the answer holds fewer captures than the code it lifts states, so "
            "the captures the forward half closes on are not known";
        return false;
    }
    fn.primalCode = target->lineage();
    fn.primal     = primal;
    fn.valueCaptures.assign(bound.captures.begin(), bound.captures.begin() + values);
    fn.directionCaptures.assign(bound.captures.begin() + values, bound.captures.end());
    std::vector<Type *> tangents;
    tangents.reserve(fn.directionCaptures.size());
    for (gc_node_ref_t direction : fn.directionCaptures) {
        const Type *type = graph.view().typeOf(direction);
        if (type == nullptr) {
            why = "a direction of the lifted closure's captures has no type, so the backward half "
                  "has no slot type to answer it with";
            return false;
        }
        tangents.push_back(const_cast<Type *>(type));
    }
    if (tangents.size() == 1) {
        fn.captureTangents = tangents.front();
    } else if (!tangents.empty()) {
        fn.captureTangents = TupleType::create(std::move(tangents));
    }
    return true;
}

ExitHalves exitHalvesOf(
    const rt::GCGraph &graph, const rt::Program *program,
    const camel::core::context::Context *context, gc_node_ref_t exit, const Type *exitType) {
    ExitHalves halves;
    if (exit >= graph.nodeCount() || graph.node(exit) == nullptr || exitType == nullptr) {
        halves.why = "the exit is not a node with a type";
        return halves;
    }
    const std::vector<gc_node_ref_t> members = constructionValuesOf(graph.view(), exit);
    const LiftedShape shape = liftedShapeOf(const_cast<Type *>(exitType));
    if (shape.pair) {
        if (members.size() != 2) {
            halves.why =
                "the answer is the pair (value, tangent), and the exit does not hold two members";
            return halves;
        }
        halves.forward.push_back(ungated(&graph, members[0]));
        halves.functionOf.push_back(ExitHalves::kNoFunction);
        halves.tangent.push_back(ungated(&graph, members[1]));
        return halves;
    }
    if (shape.type == nullptr) {
        halves.why = "the answer is not a shape `Lift` writes";
        return halves;
    }
    for (gc_node_ref_t member : members) {
        const Type *madeType = graph.view().typeOf(member);
        if (madeType != nullptr && madeType->code() == TypeCode::Tuple &&
            tt::as_ptr<TupleType>(const_cast<Type *>(madeType))->size() == 0) {
            // A member with no user gradient: `Lift<()>` is `()` and not a pair. The forward half
            // answers the empty value as it stands, and the backward half keeps the `()` place in
            // its cotangent (`splitHalvesWith` types the same way).
            halves.forward.push_back(ungated(&graph, member));
            halves.functionOf.push_back(ExitHalves::kNoFunction);
            halves.tangent.push_back(ungated(&graph, member));
            continue;
        }
        const LiftedMember read =
            liftedMemberOf(madeType != nullptr ? const_cast<Type *>(madeType) : nullptr);
        if (read.forward == nullptr) {
            halves.why = "a member of the answer is not a form `Lift` writes: it is neither a "
                         "(value, tangent) pair nor a lifted function";
            return halves;
        }
        if (!read.value) {
            // A function member: the forward half answers the un-lifted function, and the backward
            // half takes the capture tangents slot.
            ExitHalves::FunctionAnswer fn;
            if (!readFunctionAnswer(graph, program, context, member, fn, halves.why)) {
                return halves;
            }
            halves.functionOf.push_back(halves.functions.size());
            halves.functions.push_back(std::move(fn));
            halves.forward.push_back(halves.functions.back().source);
            continue;
        }
        const std::vector<gc_node_ref_t> legs = constructionValuesOf(graph.view(), member);
        if (legs.size() != 2) {
            halves.why = "a value member of the answer is a pair, and its fill does not hold the "
                         "value and its tangent";
            return halves;
        }
        halves.forward.push_back(ungated(&graph, legs[0]));
        halves.functionOf.push_back(ExitHalves::kNoFunction);
        halves.tangent.push_back(ungated(&graph, legs[1]));
    }
    return halves;
}

bool liftedMemberCallSiteOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t callee,
    LiftedMemberCallSite &site) {
    if (program == nullptr) {
        return false;
    }
    const std::optional<MemberRead> read = memberReadOf(graph, callee);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
        return false;
    }
    site                = LiftedMemberCallSite{};
    site.place          = read->place;
    gc_node_ref_t value = read->value;
    FunctionReadPath readPath;
    // Follow the answer back to the lift whose answer holds the member: a member of a member read
    // names the answer behind it; a tuple construction holds its members at their places; a call's
    // answer is the exit of the lifted function value the call goes through.
    for (;;) {
        const rt::GCNode *face = graph.node(value);
        if (face == nullptr) {
            return false;
        }
        if (face->kind == rt::GCNodeKind::Call) {
            const std::span<const gc_node_ref_t> calleeInputs = graph.withInputsOf(value);
            if (calleeInputs.empty()) {
                return false;
            }
            const gc_node_ref_t liftedValue = calleeInputs.front();
            const std::optional<gc_node_ref_t> liftOperand =
                functionLiftOperandOf(graph, liftedValue);
            if (!liftOperand.has_value()) {
                // A call through a lifted closure: its callee is a function value whose code may
                // be reached through a call or a member read, and that code's exit is the lifted
                // answer the member is read from. The captures the code closes over may live in
                // the code graph rather than in this one; the member call reads them through the
                // answer call's arguments (`memberCallCaptures`), so the code is read here even
                // when its closure is not a node of this graph.
                ResolvedFunctionValue resolved;
                if (!resolveFunctionValueIn(graph, program, liftedValue, resolved, readPath) ||
                    (!resolved.bound && resolved.codeOnly == nullptr)) {
                    return false;
                }
                const rt::GCGraph *liftedCode =
                    resolved.bound ? program->graph(resolved.bound->target) : resolved.codeOnly;
                // The code the member names is the lifted closure's own code: its type is the
                // lifted signature itself, not a nominal `Jvp<F>` application. Accept any code with
                // a function type here; `exitHalvesOf` and the captures gates below decide whether
                // it is a lifted closure this cut can use.
                if (liftedCode == nullptr || liftedCode->funcType() == nullptr) {
                    return false;
                }
                recordCodePorts(readPath, *liftedCode, graph, value, resolved);
                site.answer = value;
                site.lifted = liftedCode;
                break;
            }
            site.answer = value;
            ResolvedFunctionValue resolved;
            if (!resolveFunctionValueIn(graph, program, liftedValue, resolved, readPath)) {
                return false;
            }
            if (resolved.bound) {
                site.code = program->graph(resolved.bound->target);
            } else if (resolved.codeOnly != nullptr) {
                site.code = resolved.codeOnly;
            } else {
                return false;
            }
            break;
        }
        if (face->kind == rt::GCNodeKind::Oper) {
            if (!functionLiftOperandOf(graph, value).has_value()) {
                return false;
            }
            ResolvedFunctionValue resolved;
            if (!resolveFunctionValueIn(graph, program, value, resolved, readPath) ||
                resolved.captureGraph != &graph || !resolved.bound) {
                return false;
            }
            site.code = program->graph(resolved.bound->target);
            break;
        }
        if (const auto fill = fillPayloadOf(graph, value);
            fill.has_value() && fill->fillKind == rt::GCFillKind::Tuple) {
            gc_node_ref_t member = rt::kInvalidNodeRef;
            for (size_t i = 0; i < fill->values.size(); ++i) {
                if (static_cast<size_t>(fill->slotOf(i)) == site.place) {
                    member = fill->values[i];
                    break;
                }
            }
            if (member == rt::kInvalidNodeRef) {
                return false;
            }
            value = member;
            continue;
        }
        const std::optional<MemberRead> inner = memberReadOf(graph, value);
        if (inner.has_value() && inner->kind == rt::MemberKind::TupleIndex) {
            value = inner->value;
            continue;
        }
        return false;
    }
    if (site.lifted == nullptr && site.code == nullptr) {
        return false;
    }
    if (site.lifted != nullptr) {
        if (site.lifted->funcType() == nullptr) {
            return false;
        }
        const gc_node_ref_t exit = ungated(site.lifted, site.lifted->exitNodeRef());
        if (exit >= site.lifted->nodeCount()) {
            return false;
        }
        ExitHalves halves =
            exitHalvesOf(*site.lifted, program, nullptr, exit, site.lifted->funcType()->exitType());
        if (!halves.ok() || site.place >= halves.functionOf.size()) {
            return false;
        }
        const size_t at = halves.functionOf[site.place];
        if (at == ExitHalves::kNoFunction) {
            return false;
        }
        const gc_node_ref_t source = halves.functions[at].source;
        const rt::GCNode *sourceFace =
            source < site.lifted->nodeCount() ? site.lifted->node(source) : nullptr;
        if (sourceFace != nullptr && sourceFace->kind == rt::GCNodeKind::Bind) {
            const auto bound = rt::bindOf(*site.lifted, source);
            site.code        = bound ? program->graph(bound->target) : nullptr;
        }
        if (site.code == nullptr) {
            // The member the answer holds is a member of a call answer inside the lifted code (the
            // cut's forward half, called by the lifted closure), so the Bind that closes the
            // member's lifted code over its captures lives in the callee's graph. Follow the member
            // through the call and the member read to that Bind; the code it names is the same
            // member's lifted code, and the graph that holds the Bind is where the captures of
            // that code are read from.
            const gc_node_ref_t exitMember = memberValueAtPlace(*site.lifted, exit, site.place);
            ResolvedFunctionValue deeper;
            const bool deeperResolved =
                exitMember != rt::kInvalidNodeRef &&
                resolveFunctionValueIn(*site.lifted, program, exitMember, deeper, readPath);
            if (exitMember == rt::kInvalidNodeRef || !deeperResolved || !deeper.bound ||
                deeper.captureGraph == nullptr) {
                return false;
            }
            const rt::GCGraph *boundGraph = deeper.captureGraph;
            const rt::GCGraph *boundCode  = program->graph(deeper.bound->target);
            const auto memberBound        = rt::bindOf(*boundGraph, deeper.boundNode);
            if (boundCode == nullptr || !memberBound) {
                return false;
            }
            // The member's bind lives in the graph the lifted body called, not in the lifted
            // answer's own exit. That graph still has the lifted closure's type, and its ports
            // carry the answer call's arguments; read the captures from the bind itself rather
            // than requiring them to be a member of its graph's exit.
            site.callee     = site.lifted;
            site.lifted     = boundGraph;
            site.code       = boundCode;
            site.memberBind = deeper.boundNode;
        }
    }
    if (site.code == nullptr) {
        return false;
    }
    // The lifted code's captures are its closure ports: values first, then their directions, so
    // the code is cut with its captures as parameters only when both halves are of one length.
    const size_t captures = site.code->closureNodes().size();
    // The lifted code is the function value the call goes through: its signature is the member's
    // own type, which is what says the code and the member are the same function.
    const rt::GCNode *calleeFace = graph.node(callee);
    if (captures % 2 != 0 || calleeFace == nullptr || calleeFace->dataType() == nullptr ||
        site.code->funcType() == nullptr) {
        return false;
    }
    if (site.code->funcType()->equals(const_cast<Type *>(calleeFace->dataType()))) {
        return true;
    }
    // The source body reads the member with its **public** lifted signature; an internal cut's
    // lifted code also answers the moved captures' direction cotangents, because its linear half
    // takes those directions after the tangents. The code is still the function the
    // member names when both take the same value arguments and the code's value answer is the
    // member's with the direction answers appended.
    const FunctionType *memberType =
        tt::as_ptr<FunctionType>(const_cast<Type *>(calleeFace->dataType()));
    const FunctionType *codeType = site.code->funcType();
    if (memberType == nullptr || !isLiftedCalleeType(memberType) || !isLiftedCalleeType(codeType)) {
        return false;
    }
    const std::vector<size_t> memberValues = valuePortsOf(memberType);
    if (memberValues.empty() || memberValues != valuePortsOf(codeType)) {
        return false;
    }
    Type *const memberExit = memberType->exitType();
    Type *const codeExit   = codeType->exitType();
    if (memberExit == nullptr || codeExit == nullptr || memberExit->code() != TypeCode::Tuple ||
        codeExit->code() != TypeCode::Tuple) {
        return false;
    }
    const TupleType *memberTuple = tt::as_ptr<TupleType>(memberExit);
    const TupleType *codeTuple   = tt::as_ptr<TupleType>(codeExit);
    if (memberTuple->size() != 2 || codeTuple->size() != 2) {
        return false;
    }
    // Member 0 of a lifted exit is the value answer; members that hold functions lift by component
    // and stay equal here, so only the value answer is compared.
    Type *const memberValue = memberTuple->typeAt(0);
    Type *const codeValue   = codeTuple->typeAt(0);
    if (memberValue->equals(codeValue)) {
        return true;
    }
    if (memberValue->code() != TypeCode::Tuple || codeValue->code() != TypeCode::Tuple) {
        return false;
    }
    const TupleType *publicValue   = tt::as_ptr<TupleType>(memberValue);
    const TupleType *internalValue = tt::as_ptr<TupleType>(codeValue);
    if (internalValue->size() < publicValue->size()) {
        return false;
    }
    for (size_t i = 0; i < publicValue->size(); ++i) {
        if (!publicValue->typeAt(i)->equals(internalValue->typeAt(i))) {
            return false;
        }
    }
    return true;
}

bool memberCallCaptures(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t answer,
    const LiftedMemberCallSite &site, std::vector<gc_node_ref_t> &captures, std::string &why) {
    why.clear();
    if (site.lifted == nullptr || site.code == nullptr || answer == rt::kInvalidNodeRef ||
        site.lifted->funcType() == nullptr) {
        why = "a call through a function member of a lifted answer has no lifted code whose "
              "captures the call carries";
        return false;
    }
    const rt::GCGraph *calleeGraph = site.callee != nullptr ? site.callee : site.lifted;
    const std::optional<ClosureCallShape> shape = closureCallShapeOf(graph.view(), answer);
    if (!shape.has_value()) {
        // The answer call may go through a lifted function value that is not the reduced closure
        // call (its callee is a computed value, so the code is not a `Bind` node of this graph):
        // the lifted code is then the callee's code and its captures are the callee's lifted
        // parameters, which the answer call passes as its own arguments.
        const FunctionType *calleeType = callValueSignatureOf(graph.view(), answer);
        // A lifted signature whose answer holds a function is not a pair function type, so the
        // value's type alone does not name the lifted signature (`liftedSignatureOf` answers null).
        // The call still has its normal arguments, and the lifted code it goes through has that
        // many norm ports; the two lists are the same lifted call's values and tangents.
        bool aligned = false;
        if (calleeType != nullptr) {
            aligned = calleeGraph->funcType()->equals(const_cast<FunctionType *>(calleeType));
        } else {
            const std::vector<gc_node_ref_t> answerArgs = dataInputsOf(graph.view(), answer);
            const size_t withCount                      = callCarriesOf(graph, answer).size();
            const size_t ordinary =
                answerArgs.size() > withCount ? answerArgs.size() - withCount : 0;
            aligned = ordinary == calleeGraph->funcType()->normTypesCount();
        }
        if (!aligned) {
            why = "the answer call is not a call through the closure the lifted body binds";
            return false;
        }
    }
    if (site.memberBind != rt::kInvalidNodeRef) {
        const auto bound = rt::bindOf(*site.lifted, site.memberBind);
        if (!bound || bound->target != site.code->id()) {
            why = "the answer call's member is not the bind of the member's lifted code";
            return false;
        }
        if (site.code->closureNodes().size() % 2 != 0 ||
            bound->captures.size() != site.code->closureNodes().size()) {
            why = "the captures the lifted answer's bind closes the member's code over are not the "
                  "code's own closure";
            return false;
        }
        captures.assign(bound->captures.begin(), bound->captures.end());
        return true;
    }
    const gc_node_ref_t exit = ungated(site.lifted, site.lifted->exitNodeRef());
    if (exit >= site.lifted->nodeCount()) {
        why = "the lifted answer the member is read from has no exit";
        return false;
    }
    const ExitHalves halves =
        exitHalvesOf(*site.lifted, program, nullptr, exit, site.lifted->funcType()->exitType());
    if (!halves.ok() || site.place >= halves.functionOf.size()) {
        why = "the lifted answer the member is read from does not state member " +
              std::to_string(site.place);
        return false;
    }
    const size_t at = halves.functionOf[site.place];
    if (at == ExitHalves::kNoFunction) {
        why = "member " + std::to_string(site.place) +
              " of the lifted answer is no lifted function the cut can read";
        return false;
    }
    const auto bound = rt::bindOf(*site.lifted, halves.functions[at].source);
    if (!bound || bound->target != site.code->id()) {
        why = "the lifted answer's member is not the bind of the member's lifted code";
        return false;
    }
    // The member's lifted code holds each capture and its direction in its closure; the captures
    // whose values the clone declares as parameters are the first half (`closureCodeAsParams`),
    // and the lifted answer's bind closes the code over exactly that closure.
    if (site.code->closureNodes().size() % 2 != 0 ||
        bound->captures.size() != site.code->closureNodes().size()) {
        why = "the captures the lifted answer's bind closes the member's code over are not the "
              "code's own closure";
        return false;
    }
    captures.assign(bound->captures.begin(), bound->captures.end());
    return true;
}

/// The answer call's argument a capture of the member's lifted code stands for, when the capture
/// is one of the lifted graph's own ports: an ordinary parameter (the argument values, then their
/// tangents), a closure port (the captured values, then their directions), or a `with` port. The
/// list is the one `closureCallInputsOf` puts the call's arguments in; a capture that is not a
/// port stands for a value the lifted body computed and the cut has to make again.
gc_node_ref_t memberCallCaptureArgument(
    const rt::GCGraph &graph, gc_node_ref_t answer, const LiftedMemberCallSite &site,
    gc_node_ref_t capture, std::span<const gc_node_ref_t> arguments) {
    const std::optional<ClosureCallShape> shape = closureCallShapeOf(graph.view(), answer);
    if (site.lifted == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const std::span<const gc_node_ref_t> liftedNorm    = site.lifted->normPorts();
    const std::span<const gc_node_ref_t> liftedClosure = site.lifted->closureNodes();
    const std::span<const gc_node_ref_t> liftedWith    = site.lifted->withPorts();
    if (!shape.has_value()) {
        // A lifted function value called through its computed callee: the callee's own lifted
        // parameters stand first in the answer call's data inputs, values then tangents, and the
        // captures that are those parameters are the arguments at the same positions. A capture
        // held by the callee value's closure is not an argument of the call and has no place here.
        const std::span<const gc_node_ref_t> with = graph.withInputsOf(answer);
        const size_t ordinary = arguments.size() > with.size() ? arguments.size() - with.size() : 0;
        for (size_t i = 0; i < liftedNorm.size(); ++i) {
            if (liftedNorm[i] == capture) {
                return i < ordinary ? arguments[i] : rt::kInvalidNodeRef;
            }
        }
    } else {
        const size_t valueArgs = shape->values;
        const size_t captures  = shape->captures;
        for (size_t i = 0; i < liftedNorm.size(); ++i) {
            if (liftedNorm[i] == capture) {
                const size_t port = i < valueArgs ? i : valueArgs + captures + (i - valueArgs);
                return port < arguments.size() ? arguments[port] : rt::kInvalidNodeRef;
            }
        }
        for (size_t i = 0; i < liftedClosure.size(); ++i) {
            if (liftedClosure[i] == capture) {
                const size_t port =
                    i < captures ? valueArgs + i : 2 * valueArgs + captures + (i - captures);
                return port < arguments.size() ? arguments[port] : rt::kInvalidNodeRef;
            }
        }
    }
    const std::span<const gc_node_ref_t> with = graph.withInputsOf(answer);
    const size_t withArgs                     = with.size() > 1 ? with.size() - 1 : 0;
    for (size_t i = 0; i < liftedWith.size(); ++i) {
        if (liftedWith[i] == capture) {
            const size_t port = arguments.size() - withArgs + i;
            return port < arguments.size() ? arguments[port] : rt::kInvalidNodeRef;
        }
    }
    return rt::kInvalidNodeRef;
}

std::vector<gc_node_ref_t> memberCallCaptureLeaves(
    const rt::GCGraph &graph, gc_node_ref_t answer, const LiftedMemberCallSite &site,
    gc_node_ref_t capture) {
    std::vector<gc_node_ref_t> leaves;
    if (site.lifted == nullptr || site.code == nullptr || answer == rt::kInvalidNodeRef) {
        return leaves;
    }
    const std::vector<gc_node_ref_t> arguments = dataInputsOf(graph.view(), answer);
    std::vector<gc_node_ref_t> pending{capture};
    std::vector<gc_node_ref_t> seen;
    while (!pending.empty()) {
        const gc_node_ref_t at = pending.back();
        pending.pop_back();
        if (at >= site.lifted->nodeCount() || site.lifted->node(at) == nullptr ||
            std::find(seen.begin(), seen.end(), at) != seen.end()) {
            continue;
        }
        seen.push_back(at);
        if (const gc_node_ref_t argument =
                memberCallCaptureArgument(graph, answer, site, at, arguments);
            argument != rt::kInvalidNodeRef) {
            if (std::find(leaves.begin(), leaves.end(), argument) == leaves.end()) {
                leaves.push_back(argument);
            }
            continue;
        }
        for (gc_node_ref_t input : site.lifted->normInputsOf(at)) {
            pending.push_back(input);
        }
        for (gc_node_ref_t input : site.lifted->withInputsOf(at)) {
            pending.push_back(input);
        }
    }
    return leaves;
}

bool memberCallSiteOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    LiftedMemberCallSite &site) {
    if (program == nullptr || closureCallShapeOf(graph.view(), ref).has_value()) {
        return false;
    }
    if (graph.calleeNameOf(ref) != camel::core::kEmptySym || rt::isValid(graph.calleeIdOf(ref))) {
        return false;
    }
    const std::span<const gc_node_ref_t> carried = graph.withInputsOf(ref);
    if (carried.empty()) {
        return false;
    }
    if (liftedMemberCallSiteOf(graph, program, carried.front(), site)) {
        return true;
    }
    // The member's lifted code is not readable where the call stands: its callee is a member read
    // off the answer of a call through a lifted function value. The site still names the answer
    // and the member's place, with no lifted code, so the value half splits the member's lifted
    // closure there and its linear half crosses to the backward half as a residual.
    const std::optional<MemberRead> read = memberReadOf(graph, carried.front());
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
        return false;
    }
    if (!answersAPairAt(graph, program, read->value)) {
        return false;
    }
    site        = LiftedMemberCallSite{};
    site.answer = read->value;
    site.place  = read->place;
    return true;
}

std::string graphLeafNameOf(const std::string &filed) {
    const size_t start = filed.rfind("::");
    std::string leaf   = start == std::string::npos ? filed : filed.substr(start + 2);
    const size_t cut   = leaf.find_first_of("<$(");
    if (cut != std::string::npos) {
        leaf.resize(cut);
    }
    return leaf;
}

/// The graph a rule's right side calls (`rulesets.vmap::vmap_mul<float>`), read from the call the
/// right side makes and not from a scan of the program's graphs by name.
///
/// The instance's right side is a graph of its own program, and the function it answers with --
/// the code a `Bind` names, or the graph a static function value holds -- is a graph of that
/// program too; the helper stands where that function calls it. The call is read the way every
/// call of a graph is (`calleeGraphOf`): by the key its node records, or by the graph identity a
/// by-value call carries, whichever the right side was built with, and the answer is the graph
/// that identity names in the instance's program. A scan of the program's graphs by leaf name
/// would instead take the first graph that happens to share the name, which two versions of a
/// name -- or a closure whose leaf name matches the helper's -- need not be the one the call
/// names.
rt::GCGraph *calleeGraphOfRuleRightSide(
    const rt::GenericRuleInstance &instance, const std::string &name, std::string *why) {
    const auto refuse = [&](std::string reason) -> rt::GCGraph * {
        if (why != nullptr) {
            *why = std::move(reason);
        }
        return nullptr;
    };
    const rt::Program *const program = instance.program;
    const rt::GCGraph *const side    = instance.rhs;
    if (program == nullptr || side == nullptr) {
        return refuse(
            program == nullptr ? "the rule has no right side to read"
                               : "the rule's right side is not a graph the program holds");
    }
    if (name.empty()) {
        return refuse("the rule's right side calls no named function");
    }
    // The graphs the right side answers with: the right side itself, the code its answered
    // closure binds, and the graph a static function value holds. The call to the helper is a
    // node of one of them.
    std::vector<const rt::GCGraph *> answered;
    answered.push_back(side);
    const gc_node_ref_t exitRef = ungated(side, side->exitNodeRef());
    if (const rt::GCNode *const exit =
            exitRef == rt::kInvalidNodeRef ? nullptr : side->node(exitRef);
        exit != nullptr) {
        if (const auto bound = rt::bindOf(*side, exitRef)) {
            if (const rt::GCGraph *code = program->graph(bound->target); code != nullptr) {
                answered.push_back(code);
            }
        } else if (exit->kind == rt::GCNodeKind::Data && exit->dataIndex < 0) {
            const std::span<const slot_t> slots = side->staticSlots();
            const size_t at = static_cast<size_t>(-static_cast<std::ptrdiff_t>(exit->dataIndex));
            if (at < slots.size()) {
                const ::Function *const function =
                    camel::core::rtdata::fromSlot<const ::Function *>(slots[at]);
                if (function != nullptr && function->graph() != nullptr) {
                    if (const rt::GCGraph *code = program->graph(function->graph()->id());
                        code != nullptr) {
                        answered.push_back(code);
                    }
                }
            }
        }
    }
    for (const rt::GCGraph *const graph : answered) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const gc_node_ref_t ref = it.ref();
            if (graph->calleeNameOf(ref) == camel::core::kEmptySym &&
                !rt::isValid(graph->calleeIdOf(ref))) {
                continue;
            }
            const rt::GCGraph *const target = calleeGraphOf(*graph, program, ref);
            if (target != nullptr &&
                (target->name() == name || graphLeafNameOf(target->name()) == name)) {
                return const_cast<rt::GCGraph *>(target);
            }
        }
    }
    return refuse("no graph the rule's right side calls is named `" + name + "`");
}

const rt::GCGraph *calleeGraphOf(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    const rt::Program *fallback, const std::unordered_map<gc_node_ref_t, GraphId> *overrides) {
    if (program == nullptr && fallback == nullptr) {
        return nullptr;
    }
    const auto resolveIn = [&](const rt::Program *p, gc_node_ref_t node) -> const rt::GCGraph * {
        if (p == nullptr) {
            return nullptr;
        }
        if (p->holds(graph)) {
            if (const rt::GCGraph *target = p->calleeOf(p->enclosingTable(&graph), graph, node);
                target != nullptr) {
                return target;
            }
        }
        if (const camel::core::SymId name = graph.calleeNameOf(node);
            name != camel::core::kEmptySym) {
            if (const rt::GCGraph *target = p->calleeOfName(p->rootTable(), name);
                target != nullptr) {
                return target;
            }
        }
        const GraphId id = graph.calleeIdOf(node);
        return rt::isValid(id) ? p->graph(id) : nullptr;
    };
    const auto resolve = [&](gc_node_ref_t node) -> const rt::GCGraph * {
        if (const rt::GCGraph *target = resolveIn(program, node); target != nullptr) {
            return target;
        }
        return resolveIn(fallback, node);
    };
    if (overrides != nullptr) {
        if (const auto at = overrides->find(ref);
            at != overrides->end() && rt::isValid(at->second)) {
            if (const rt::Program *p = program; p != nullptr) {
                if (const rt::GCGraph *target = p->graph(at->second); target != nullptr) {
                    return target;
                }
            }
            if (const rt::Program *p = fallback; p != nullptr) {
                if (const rt::GCGraph *target = p->graph(at->second); target != nullptr) {
                    return target;
                }
            }
        }
    }
    if (const auto shape = closureCallShapeOf(graph.view(), ref)) {
        // The code of the closure with its captures as parameters: the graph the cut reads.
        const rt::GCGraph *code = resolve(shape->bind);
        return code != nullptr ? closureCodeAsParams(program, code->id()) : nullptr;
    }
    if (const rt::GCGraph *named = resolve(ref); named != nullptr) {
        return named;
    }
    // A call through a function member of a lifted answer whose lift the cut can read here: the
    // member's lifted code with its captures as parameters, the graph the call is cut as.
    LiftedMemberCallSite site;
    if (memberCallSiteOf(graph, program, ref, site) && site.code != nullptr &&
        site.answer != rt::kInvalidNodeRef) {
        return closureCodeAsParams(program, site.code->id());
    }
    return nullptr;
}

/// The lifted graph a lifted layer calls, or null when `graph` is not a lifted layer.
///
/// `jvp(f)` answers a layer over its lifted graph when `f` has a function parameter
/// (`jvp.cpp#buildBoundaryLayer`) or a closure whose function captures are lifted or whose captures
/// move (`jvp.cpp#buildClosureLayer`): a graph typed the answer's signature whose exit calls the
/// lifted graph `member` -- a direct call in a boundary layer, and in a closure layer a call
/// through a bind of `member` over exactly the captures the graph declares, the layer lifting each
/// function-valued capture once (`transforms:jvp`) on its way into the lifted code. The layer is
/// read by its structure, not by its name or by its type's label: an open signature (an impure
/// `f`) carries no `Jvp` label at all, and the layer's answer is still the layer's. A source graph
/// that calls a known function passes the source's own places on both sides, not lifts of them,
/// so it is not read as a layer.
///
/// The cut of a layer is the cut of the layer **inlined** down to `member` (`inlineLayerGraph`):
/// the cut reads one graph of the layer's own signature and closure, and every half rule is the
/// rule the cut applies to any other graph. What the layer's closure is -- the captures the caller
/// holds, with a direction for each moved capture -- and how its bind hands them to the lifted
/// code are then the inlined graph's own structure, read by the same rules as any graph's.
const rt::GCGraph *layerMemberOf(const rt::GCGraph &graph, const rt::Program *program) {
    if (program == nullptr) {
        return nullptr;
    }
    const gc_node_ref_t exit = ungated(&graph, graph.exitNodeRef());
    if (exit >= graph.nodeCount() || graph.node(exit) == nullptr) {
        return nullptr;
    }
    const rt::GCNode *const exitNode = graph.node(exit);
    const FunctionType *const layer  = graph.funcType();
    if (layer == nullptr) {
        return nullptr;
    }
    if (exitNode->kind == rt::GCNodeKind::Func) {
        // A boundary layer: its exit is the direct call of the lifted graph. The layer's value
        // places are the source's own; the lifted graph's are their lifts (`liftedValueTypeOf`),
        // and its tangent places, `with` list and answer are the layer's own.
        const rt::GCGraph *const target = calleeGraphOf(graph, program, exit);
        const FunctionType *const code  = target != nullptr ? target->funcType() : nullptr;
        if (code == nullptr || layer->normTypesCount() == 0 || layer->normTypesCount() % 2 != 0 ||
            code->normTypesCount() != layer->normTypesCount() ||
            code->withTypesCount() != layer->withTypesCount() ||
            !liftValuesAreFunctions(const_cast<FunctionType *>(layer))) {
            return nullptr;
        }
        // A labelled signature that names a moved prefix or the capture bit is the lifted form's,
        // not the boundary's: a lifted graph calling another lifted graph is not a layer.
        if (!layer->nominalValueArguments().empty() &&
            (!layer->nominalValueArguments().front().isInt() ||
             layer->nominalValueArguments().front().number != 0)) {
            return nullptr;
        }
        for (size_t i = 0; i < layer->withTypesCount(); ++i) {
            if (layer->withTypeAt(i) == nullptr || code->withTypeAt(i) == nullptr ||
                !layer->withTypeAt(i)->equals(code->withTypeAt(i))) {
                return nullptr;
            }
        }
        const size_t values = layer->normTypesCount() / 2;
        for (size_t i = 0; i < values; ++i) {
            Type *const place     = layer->normTypeAt(i);
            Type *const codePlace = code->normTypeAt(i);
            Type *const lifted    = liftedValueTypeOf(place);
            if (place == nullptr || codePlace == nullptr || lifted == nullptr ||
                !codePlace->equals(lifted)) {
                return nullptr;
            }
        }
        for (size_t i = values; i < layer->normTypesCount(); ++i) {
            if (layer->normTypeAt(i) == nullptr || code->normTypeAt(i) == nullptr ||
                !layer->normTypeAt(i)->equals(code->normTypeAt(i))) {
                return nullptr;
            }
        }
        if (layer->exitType() == nullptr || code->exitType() == nullptr ||
            !layer->exitType()->equals(code->exitType())) {
            return nullptr;
        }
        return target;
    }
    if (exitNode->kind != rt::GCNodeKind::Call) {
        return nullptr;
    }
    // A closure layer: its exit is a call through a bind of the lifted graph. The bind's captures
    // are the captures the layer declares, one for one, and the call passes the layer's own places
    // -- a place the lifted graph lifted arrives as a lift of the layer's port
    // (`transforms:jvp`), every other place is the port itself.
    const std::span<const gc_node_ref_t> carried = graph.withInputsOf(exit);
    if (carried.empty()) {
        return nullptr;
    }
    const gc_node_ref_t bind = carried.front();
    if (bind >= graph.nodeCount() || graph.node(bind) == nullptr ||
        graph.node(bind)->kind != rt::GCNodeKind::Bind) {
        return nullptr;
    }
    const rt::GCGraph *const member = calleeGraphOf(graph, program, bind);
    const FunctionType *const code  = member != nullptr ? member->funcType() : nullptr;
    if (member == nullptr || code == nullptr || layer->normTypesCount() != code->normTypesCount() ||
        layer->withTypesCount() != code->withTypesCount() || layer->exitType() == nullptr ||
        code->exitType() == nullptr || !layer->exitType()->equals(code->exitType())) {
        return nullptr;
    }
    const std::span<const gc_node_ref_t> ports     = graph.normPorts();
    const std::span<const gc_node_ref_t> arguments = graph.normInputsOf(exit);
    const std::span<const gc_node_ref_t> given     = graph.withInputsOf(bind);
    if (ports.size() != layer->normTypesCount() || arguments.size() != ports.size() ||
        carried.size() != 1 + layer->withTypesCount() ||
        given.size() != member->closureNodes().size()) {
        return nullptr;
    }
    for (size_t i = 0; i < arguments.size(); ++i) {
        Type *const place  = const_cast<Type *>(layer->normTypeAt(i));
        Type *const lifted = const_cast<Type *>(code->normTypeAt(i));
        if (place == nullptr || lifted == nullptr) {
            return nullptr;
        }
        const gc_node_ref_t argument = arguments[i];
        if (argument == ports[i]) {
            if (!place->equals(lifted)) {
                return nullptr;
            }
            continue;
        }
        if (argument >= graph.nodeCount() || graph.node(argument) == nullptr ||
            graph.node(argument)->kind != rt::GCNodeKind::Oper) {
            return nullptr;
        }
        const std::span<const gc_node_ref_t> operands = graph.normInputsOf(argument);
        if (operands.size() != 1 || operands.front() != ports[i] ||
            !functionLiftOperandOf(graph, argument).has_value()) {
            return nullptr;
        }
        Type *const liftedPlace = liftedValueTypeOf(place);
        if (liftedPlace == nullptr || !liftedPlace->equals(lifted)) {
            return nullptr;
        }
    }
    return member;
}

/// The lifted layer a cut has to inline, or null: the graph the cut is asked for is a lifted layer,
/// or is the lifted graph of a layer the origin value names (`transpose` cuts a lifted graph it
/// reached from the layer value it transposes).
const rt::GCGraph *
layerToInline(const rt::Program *program, const ::Function *origin, const rt::GCGraph *function) {
    if (program == nullptr || function == nullptr) {
        return nullptr;
    }
    if (layerMemberOf(*function, program) != nullptr) {
        return function;
    }
    if (origin == nullptr || origin->graph() == nullptr || origin->graph() == function) {
        return nullptr;
    }
    return layerMemberOf(*origin->graph(), program) == function ? origin->graph() : nullptr;
}

/// A lifted layer inlined down to the lifted graph it calls: a copy of the layer graph with its
/// exit call spliced to the body of `member` (`inlineCallableInDraft`), so the graph the cut reads
/// is the layer's own signature and closure over the lifted code's body. The copy carries the name
/// of `named` -- `member`, the graph the layer calls, or the layer itself when the cut asked for
/// the layer's own graph -- so a half's name is the member's name. Answers null when the splice
/// cannot be made.
const rt::GCGraph *inlineLayerGraph(
    const camel::core::context::context_ptr_t &context, const rt::Program *program,
    const rt::GCGraph &layer, const rt::GCGraph &member, const rt::GCGraph &named,
    rt::GraphDraftGroup &group) {
    rt::RuntimeGraphDraftSession session(context, program, const_cast<rt::GCGraph *>(&layer));
    const rt::GraphId made = group.reserve(
        std::string(named.mangledName()),
        std::string(named.name()),
        named.nameComesFromSource());
    rt::GraphTransaction &transaction = group.transaction(made);
    gc_node_ref_t exit                = rt::kInvalidNodeRef;
    {
        auto &draft                            = transaction.edit();
        const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphWhole(transaction, &layer);
        exit                                   = cloned.exitNode;
        if (exit == rt::kInvalidNodeRef) {
            return nullptr;
        }
        draft.setFuncType(const_cast<FunctionType *>(layer.funcType()));
        draft.setDeclarationFacts(named.declarationFacts());
    }
    if (transaction.edit().header(exit)->kind == rt::GCNodeKind::Call) {
        // A call through the bind of the lifted graph becomes the direct call
        // `inlineCallableInDraft` reads: the lifted graph with its captures as trailing arguments,
        // bound over the layer's bind captures.
        if (!rt::devirtualizeStaticCallInDraft(session, transaction, exit, true)) {
            return nullptr;
        }
        group.adopt(session.work());
    }
    const size_t slotsBefore           = transaction.edit().nodeSlotCount();
    const rt::DraftInlineResult splice = rt::inlineCallableInDraft(session, transaction, exit);
    if (splice.valueExit == rt::kInvalidNodeRef) {
        return nullptr;
    }
    {
        // The arguments of a layer's exit are values the layer computes, not statements a body has
        // to follow: the splice orders the body after every argument that carries ordering (a
        // lifted function place, `transforms:jvp`), and a layer has no statement before its call.
        // An order edge from a node the layer brought in to a node the splice made is the
        // splice's own; the body's own statements keep theirs. Dropped, so the cut reads the body
        // the splice inlined and not the order the splice invented for it.
        auto &draft = transaction.edit();
        for (gc_node_ref_t id = static_cast<gc_node_ref_t>(slotsBefore); id < draft.nodeSlotCount();
             ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const std::vector<gc_node_ref_t> order =
                draft.view().predecessors(id, camel::graph::EdgeKind::Order);
            if (order.empty()) {
                continue;
            }
            std::vector<gc_node_ref_t> kept;
            kept.reserve(order.size());
            for (gc_node_ref_t pred : order) {
                if (pred >= static_cast<gc_node_ref_t>(slotsBefore)) {
                    kept.push_back(pred);
                }
            }
            if (kept.size() != order.size()) {
                draft.setOrderInputs(id, kept);
            }
        }
    }
    group.adopt(session.work());
    {
        auto &draft = transaction.edit();
        draft.setExitNode(splice.valueExit);
        draft.setOutputNode(splice.valueExit);
        draft.setReturnNode(splice.valueExit, rt::GCReturnKind::Self);
    }
    group.encode();
    return group.encoded(made);
}

/// Whether the function a **call through a value** names answers the pair, asked of its **type**:
/// the same question `answersAPair` asks of a callee graph, asked of the signature where there is
/// no graph to ask yet. Which graph the value turns out to be is asked at run time by `split(v)`
/// itself, which refuses there, by name, when the graph does not answer a pair.
bool answersAPairByValueAt(const camel::graph::GraphView &graph, gc_node_ref_t ref) {
    camel::core::type::FunctionType *valueType = callValueSignatureOf(graph, ref);
    if (valueType == nullptr) {
        return false;
    }
    return splitHalvesOf(valueType).pair != nullptr;
}

/// Whether the call `ref` names a function that answers the pair (`answersAPair`) -- by a callee
/// graph it names, or, for a call through a value, by the value's signature
/// (`answersAPairByValueAt`). This is the one thing the cut needs to know about a callee, and it is
/// a question about **content**, not about where the graph came from: a call to such a callee is
/// answered, on the value half, by `split`'s forward half of that callee.
bool answersAPairAt(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref,
    bool acceptLiftedCallExit) {
    if (ref >= graph.nodeCount() || graph.node(ref) == nullptr) {
        return false;
    }
    if (graph.node(ref)->kind == rt::GCNodeKind::Call) {
        if (closureCallShapeOf(graph.view(), ref).has_value()) {
            return answersAPair(calleeGraphOf(graph, program, ref), nullptr, acceptLiftedCallExit);
        }
        return answersAPairByValueAt(graph.view(), ref);
    }
    if (graph.node(ref)->kind != rt::GCNodeKind::Func) {
        return false;
    }
    return answersAPair(calleeGraphOf(graph, program, ref), nullptr, acceptLiftedCallExit);
}

/// The type of the linear half of a call to a function that answers the pair: the callee's own
/// backward half, `(tangents) => tangent`. A call through a value has no callee graph to ask, so
/// the type comes from the value's signature -- the same halves, read from the only place that
/// exists before the program runs. Null when the call has no linear half.
Type *linearHalfTypeOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call) {
    const auto *callee           = calleeGraphOf(graph, program, call);
    const FunctionType *linearOf = callee != nullptr && callee->funcType() != nullptr
                                       ? callee->funcType()
                                       : callValueSignatureOf(graph.view(), call);
    return linearOf != nullptr
               ? splitHalvesWith(const_cast<FunctionType *>(linearOf), nullptr).backward
               : nullptr;
}

/// Whether a call through a function value reads a value the caller carries as a `with` parameter.
/// A source graph's `with` parameters keep their place after the source's own parameters when a
/// lift gives the graph its halves: the callee's place among the lifted value ports tells whether
/// it is one. (A graph not made by a lift has its `with` ports themselves.)
bool callCalleeIsCarriedWithParameter(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call) {
    const std::span<const gc_node_ref_t> with = graph.withInputsOf(call);
    if (with.empty() || with.front() == rt::kInvalidNodeRef) {
        return false;
    }
    const gc_node_ref_t callee                     = with.front();
    const std::span<const gc_node_ref_t> withPorts = graph.withPorts();
    if (std::find(withPorts.begin(), withPorts.end(), callee) != withPorts.end()) {
        return true;
    }
    if (program == nullptr || !rt::isValid(graph.lineage())) {
        return false;
    }
    const rt::GCGraph *source = program->graph(graph.lineage());
    if (source == nullptr) {
        return false;
    }
    const std::span<const gc_node_ref_t> normPorts = graph.normPorts();
    const auto at = std::find(normPorts.begin(), normPorts.end(), callee);
    if (at == normPorts.end()) {
        return false;
    }
    const size_t index      = static_cast<size_t>(at - normPorts.begin());
    const size_t sourceNorm = source->normPorts().size();
    const size_t sourceWith = source->withPorts().size();
    return index >= sourceNorm && index < sourceNorm + sourceWith;
}

Type *
linearHalfCarriedByCut(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call) {
    Type *linear = linearHalfTypeOf(graph, program, call);
    if (linear == nullptr) {
        return nullptr;
    }
    // A call through a function value whose code the graph cannot name has only a signature. Its
    // linear half would be `split` of a value the cut has not read; a call to a graph this cut can
    // name, or through a closure whose code it holds, has the graph its half comes from. A value
    // the caller carries as a `with` parameter is the exception: the caller hands it in a carried
    // position, so the cut reads its half from the value when the forward round runs.
    return calleeGraphOf(graph, program, call) != nullptr ||
                   callCalleeIsCarriedWithParameter(graph, program, call)
               ? linear
               : nullptr;
}

/// The type a call's linear half answers: the tangent its backward half computes. A **nested**
/// cut's answer holds the moved captures' directions after the values its source reads,
/// so the source's tangent read is declared with the public lift's type (a scalar
/// lift's is `(float,)`) while the linear half the cut carries answers the internal pair's tangent
/// (`(float, float)`). A call to the linear half is typed with the answer of the function
/// `linearHalfTypeOf` names, not with the source read's declaration.
Type *linearAnswerTypeOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t call) {
    Type *linear         = linearHalfTypeOf(graph, program, call);
    const auto *function = linear != nullptr ? tt::as_ptr<FunctionType>(linear) : nullptr;
    return function != nullptr ? function->exitType() : nullptr;
}

/// The tangent arguments a call passes: the second half of its **ordinary** arguments, the halves
/// being the values and then their tangents (`jvpSignature`). The `with` arguments stand after both
/// halves (`dataInputsOf` hands back the ordinary ones first), so the list to halve is the ordinary
/// one, not the whole data list.
///
/// One place of that second half is not a tangent anybody takes. A parameter with no **user
/// gradient** takes a `()` slot in the lifted signature (`Tangent<string> = ()`), the slot holds
/// the empty tuple, and the half that *reads* tangents declares **no port** for it:
/// `buildSplitGraph` gives the backward half one port per parameter that is not `()` and skips the
/// rest. A discrete value (`n: int`) is different: `Tangent<int>` is `int`, a typed slot and a real
/// port, so it is handed on like any other argument. So the empty slot's argument is dropped here,
/// by the callee's own signature -- the same list, read from the same place (`parameterOfPort`), so
/// a call site and the graph it calls number their ports alike.
///
/// Handing a `()` slot on was one argument too many, and the run time says so by name:
/// `Runtime indirect call norm-arity mismatch: caller graph '..._backward' node 6 has 2 args,
/// target graph '..._backward' has 1 norm ports`.
std::vector<gc_node_ref_t>
tangentArgumentsOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref) {
    const std::vector<gc_node_ref_t> all = dataInputsOf(graph.view(), ref);
    const size_t withCount               = callCarriesOf(graph, ref).size();
    const size_t ordinary                = all.size() > withCount ? all.size() - withCount : 0;
    size_t half                          = ordinary / 2;
    const auto *callee                   = calleeGraphOf(graph, program, ref);
    // A call through a **value** hands its arguments by the value's own lifted signature: the
    // signature is what says which of them are values and which tangents. The code the value names
    // (when the cut can read it) is a different thing -- a member call's code has the captures the
    // value closes over as leading parameters, so halving its parameter list would take a capture
    // for a tangent. A call to a named graph has no value signature and reads its callee's type.
    const FunctionType *valueSignature = callValueSignatureOf(graph.view(), ref);
    const FunctionType *calleeType     = valueSignature != nullptr
                                             ? valueSignature
                                             : (callee != nullptr ? callee->funcType() : nullptr);
    if (isLiftedCalleeType(calleeType)) {
        const auto layout = liftedCallLayoutOf(calleeType, ordinary);
        if (!layout.has_value()) {
            return {};
        }
        half = layout->valueCount;
    }
    std::vector<gc_node_ref_t> tangents;
    tangents.reserve(half);
    for (size_t i = half; i < ordinary; ++i) {
        if (calleeType != nullptr && i < calleeType->normTypesCount()) {
            const Type *tangentType = calleeType->normTypeAt(i);
            // Whether the slot is handed on is the one `liftTangentOf` answer the callee's
            // own list was written from (principle 12.1): `Tangent<int>` is `int`, so the zero a
            // discrete value's slot carries is an argument like any other, while a `string` or a
            // function answers `()` and is not an argument anyone takes. Asking the machinery here
            // dropped the discrete slot and left the callee a port short.
            const Type *const slot = tangentType;
            Type *const slotTangent =
                slot != nullptr ? liftTangentOf(const_cast<Type *>(slot)) : nullptr;
            const auto *const slotTuple =
                slotTangent != nullptr && slotTangent->code() == TypeCode::Tuple
                    ? tt::as_ptr<TupleType>(slotTangent)
                    : nullptr;
            const bool typedSlot =
                slotTangent != nullptr && !(slotTuple != nullptr && slotTuple->size() == 0);
            if (!typedSlot) {
                continue; // the `()` slot of a parameter with no user gradient
            }
        }
        tangents.push_back(all[i]);
    }
    // A call through a function member of a lifted answer: what crosses the cut is the cut of the
    // member's lifted code with its captures as parameters, whose tangent half takes the call's own
    // tangents and then the directions of the captures it closes on -- the answer call's tangents,
    // in the answer's order.
    LiftedMemberCallSite memberSite;
    if (memberCallSiteOf(graph, program, ref, memberSite) && memberSite.code != nullptr &&
        memberSite.answer != rt::kInvalidNodeRef) {
        for (gc_node_ref_t argument : tangentArgumentsOf(graph, program, memberSite.answer)) {
            tangents.push_back(argument);
        }
    }
    return tangents;
}

/// The type of the function value a call names: a call through a value (including the reduced
/// closure-call shape), or a call to a named graph. Null when the call names no type the cut can
/// read.
const camel::core::type::FunctionType *
calleeTypeOfCall(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t value) {
    const rt::GCNode *const callNode = graph.node(value);
    if (callNode == nullptr) {
        return nullptr;
    }
    if (callNode->kind == rt::GCNodeKind::Call) {
        if (const camel::core::type::FunctionType *valueType =
                callValueSignatureOf(graph.view(), value);
            valueType != nullptr) {
            return valueType;
        }
        if (closureCallShapeOf(graph.view(), value).has_value()) {
            if (const rt::GCGraph *const closure = calleeGraphOf(graph, program, value);
                closure != nullptr) {
                return closure->funcType();
            }
        }
        return nullptr;
    }
    if (callNode->kind == rt::GCNodeKind::Func) {
        if (const rt::GCGraph *const callee = calleeGraphOf(graph, program, value);
            callee != nullptr) {
            return callee->funcType();
        }
    }
    return nullptr;
}

/// Whether a call to `calleeType` answers in the **pair** form `(R, Tangent<R>)`, rather than
/// the component-wise form a result that holds a function lifts to. The callee's own type is
/// already lifted (it is the `Lift<F>` a call through a value has, or the lifted graph a call
/// names), so its exit is `Lift<R>`; `liftedShapeOf` must be asked of `F`'s un-lifted exit `R`,
/// which the `Jvp<F>` application names. A callee that is not a lifted application answers a
/// hand-written pair, and that is the pair form.
bool callAnswerIsPairForm(const camel::core::type::FunctionType *calleeType) {
    if (calleeType == nullptr) {
        return true;
    }
    if (!calleeType->isInstanceOfTypeFunction("Jvp")) {
        // A lifted signature without the application: a lifted code whose captures are declared as
        // parameters, which is the graph a call through a captured lifted function is cut as. Its
        // exit is `Lift<R>` itself, so the form is read there: the pair form has a tangent space
        // and is read as the pair, and the component-wise form (a result that holds a function, so
        // the tuple has none) is not. A hand-written signature whose exit is no lift's shape keeps
        // the pair form it always had.
        if (calleeType->exitType() == nullptr) {
            return true;
        }
        const LiftedShape shape = liftedShapeOf(const_cast<Type *>(calleeType->exitType()));
        return shape.pair || shape.type == nullptr;
    }
    const auto layout = liftedCallLayoutOf(calleeType, calleeType->normTypesCount());
    if (!layout.has_value() || layout->valuesFunction == nullptr ||
        !layout->valuesFunction->hasExitType()) {
        return true;
    }
    return liftedShapeOf(const_cast<Type *>(layout->valuesFunction->exitType())).pair;
}

bool callAnswerLiftsByComponent(
    const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref) {
    const camel::core::type::FunctionType *const calleeType = calleeTypeOfCall(graph, program, ref);
    if (calleeType == nullptr) {
        return false;
    }
    return !callAnswerIsPairForm(calleeType);
}

/// The call whose pair's **tangent** component `ref` reads, when `ref` is that read: an access node
/// of the tuple kind taking component 1 of a call to a function that answers a pair. Component 0 is
/// not one of these -- the value the call computes is a value like any other, and the forward half
/// has it as the first component of what its own call answered.
gc_node_ref_t
pairTangentReadOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref) {
    if (nodeOperatorOf(graph, ref) != NodeOperator::Access) {
        return rt::kInvalidNodeRef;
    }
    const std::optional<MemberRead> read = memberReadOf(graph, ref);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->place != 1) {
        return rt::kInvalidNodeRef;
    }
    // The value read is the aggregate the member is read of; the place is the call's `with`
    // constant and not a value.
    const gc_node_ref_t value = read->value;
    if (!answersAPairAt(graph, program, value)) {
        return rt::kInvalidNodeRef;
    }
    // A call whose answer is `Lift<R>` in the **component-wise** form (a result holding a
    // function) reads place 1 as that lifted function member, not as a tangent of the call: the
    // pair form `(R, Tangent<R>)` is the only one whose second place is the tangent. The call's
    // own answer type is already `Lift<R>`, so the form is read from the callee's `Jvp<F>` label
    // and `F`'s exit, not by lifting the call's answer a second time. In the value half the copy
    // of such a call answers the lifted members themselves (`splitHalvesWith` reads the exit's
    // members through `liftedMemberOf`), so this is an ordinary member read in both halves.
    const rt::GCNode *const callNode = graph.node(value);
    if (callNode == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const camel::core::type::FunctionType *const calleeType =
        calleeTypeOfCall(graph, program, value);
    if (calleeType != nullptr && !callAnswerIsPairForm(calleeType)) {
        return rt::kInvalidNodeRef;
    }
    return value;
}

/// The call whose **value member's tangent** `ref` reads, when `ref` is that read: a call that
/// answers its lifted pair **by component** (its source result holds a function, so `Lift<R>` is a
/// tuple of member lifts) reads a value member as the pair `(value, tangent)`. The value half's
/// copy of such a call answers `(valueHalf, lin)`: `valueHalf` holds each value member's value
/// alone (the tangent is `lin`), and the member the source reads as a pair is a member read of the
/// call whose second place `ref` reads. The tangent is the call's own linear half applied to the
/// call's tangent arguments, the same law `pairTangentReadOf` names for the pair form. Invalid for
/// every other read -- a function member of the same answer is the lifted function itself, and a
/// read of a member of it is not a tangent.
gc_node_ref_t
componentTangentReadOf(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref) {
    if (nodeOperatorOf(graph, ref) != NodeOperator::Access) {
        return rt::kInvalidNodeRef;
    }
    const std::optional<MemberRead> read = memberReadOf(graph, ref);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->place != 1) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t member = read->value;
    if (member >= graph.nodeCount() || graph.node(member) == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const std::optional<MemberRead> memberRead = memberReadOf(graph, member);
    if (!memberRead.has_value() || memberRead->kind != rt::MemberKind::TupleIndex) {
        return rt::kInvalidNodeRef;
    }
    const gc_node_ref_t call = memberRead->value;
    if (call >= graph.nodeCount() || graph.node(call) == nullptr ||
        !answersAPairAt(graph, program, call) ||
        !callAnswerLiftsByComponent(graph, program, call)) {
        return rt::kInvalidNodeRef;
    }
    const Type *const memberType = graph.node(member)->dataType();
    if (memberType == nullptr || graph.node(ref)->dataType() == nullptr) {
        return rt::kInvalidNodeRef;
    }
    const LiftedMember valueMember = liftedMemberOf(const_cast<Type *>(memberType));
    if (!valueMember.value || valueMember.tangent == nullptr ||
        !valueMember.tangent->equals(const_cast<Type *>(graph.node(ref)->dataType()))) {
        return rt::kInvalidNodeRef;
    }
    return call;
}

/// `lin`: the backward graph, closed over the residuals the forward half computed.
///
/// A BIND of the backward graph over the residuals the forward half computed, the shape a rule's
/// right side already builds for its closure (`rule_expand.cpp` reads one back): the node names the
/// backward graph, whose closure layout is the one this build read from that graph, and its
/// inputs are the residual values in slot order. The kernel builds `lin` once it has
/// the graph: the values do not exist before the forward half
/// runs, so `lin` is built where they do, and what it captures is stated by no signature.
///
/// Here because *two* builds write this shape, not one: the cut hands `lin` out of the forward
/// half, and a call site that transposes a pair-answering callee closes the same graph over the
/// same values
/// (`transpose/walk.cpp`, `transposePairCall`). One writer, so a closure a cut made and a closure a
/// call site made are the same value.
gc_node_ref_t buildLinearClosure(
    rt::GraphDraft &draft, const rt::Program *program, GraphId backwardId,
    const camel::core::type::TupleType *closure, FunctionType *linType,
    std::span<const gc_node_ref_t> residuals) {
    (void)program;
    (void)closure;
    return draft.addBindNode(backwardId, linType, residuals);
}

bool typeNeedsAShapeWitness(const camel::core::type::Type *type) {
    if (type != nullptr && camel::core::isAggregate(type)) {
        // A model holding an array of unstated extent: the zero of that member needs its shape.
        const size_t count =
            camel::core::aggregateSize(const_cast<camel::core::type::Type *>(type));
        for (size_t i = 0; i < count; ++i) {
            if (typeNeedsAShapeWitness(
                    camel::core::aggregateElement(
                        const_cast<camel::core::type::Type *>(type),
                        i))) {
                return true;
            }
        }
        return false;
    }
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Array) {
        return false;
    }
    const auto *const arrayType = tt::as_ptr<ArrayType>(const_cast<Type *>(type));
    const std::span<const camel::core::type::ExtentForm> stated =
        arrayType != nullptr ? arrayType->extents()
                             : std::span<const camel::core::type::ExtentForm>();
    if (stated.empty()) {
        return true;
    }
    for (const camel::core::type::ExtentForm &form : stated) {
        if (!form.evaluate({}).has_value()) {
            return true;
        }
    }
    return false;
}

namespace {

/// The enum a branch's residual is: one per branch, named by the function and the branch value
/// (both fixed by the graph, so one program compiled twice makes the same name), one variant `armK`
/// per arm whose fields are the values that arm's tangent side reads. It belongs to no module and
/// is in no name table: a residual's place is invisible to the user, so nothing can write its name.
/// The same shape of the same branch is made once.
camel::core::type::EnumType *residualEnumOf(
    std::string_view function, gc_node_ref_t join, const std::vector<std::vector<Type *>> &fields) {
    static std::mutex guard;
    static std::unordered_map<std::string, camel::core::type::EnumType *> made;
    const std::string name = std::format("{}__branch{}", function, join);
    std::string key        = name;
    for (const std::vector<Type *> &arm : fields) {
        key += '|';
        for (Type *type : arm) {
            key += type != nullptr ? type->toString() : std::string("?");
            key += ',';
        }
    }
    const std::lock_guard<std::mutex> lock(guard);
    if (const auto known = made.find(key); known != made.end()) {
        return known->second;
    }
    auto *decl = camel::core::type::EnumDecl::create(name, {}, nullptr);
    std::vector<camel::core::type::EnumVariant> variants;
    for (size_t i = 0; i < fields.size(); ++i) {
        camel::core::type::EnumVariant variant;
        variant.name       = std::format("arm{}", i);
        variant.shape      = fields[i].empty() ? camel::core::type::VariantShape::Unit
                                               : camel::core::type::VariantShape::Tuple;
        variant.fieldTypes = fields[i];
        variant.fieldOrigins.assign(fields[i].size(), camel::source::kInvalidOriginId);
        variants.push_back(std::move(variant));
    }
    decl->define(std::move(variants));
    camel::core::type::EnumType *type = camel::core::type::EnumType::get(decl, {});
    made.emplace(key, type);
    return type;
}

/// Whether `ref` reads the tangent half of a loop's state: a loop's value carries each state as the
/// lifted pair `(value, tangent)` the lift wrote, so the member 1 read of a state is the tangent
/// the backward half seeds from its own loop. `planBranch` reads a branch standing **after** a loop
/// the cut plans outside the arms (`outLoops`); `armLoopProjection` names the projections of the
/// loops an arm runs itself, and this is the same answer for the outer loop. Without it the tangent
/// projection is read as an ordinary value the arms compute and the forward half tries to build it:
/// from the source loop's pair read, which the forward half does not have.
bool isTangentOfALoopState(const rt::GCGraph *function, gc_node_ref_t ref) {
    const std::optional<MemberRead> read = memberReadOf(*function, ref);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->place != 1) {
        return false;
    }
    std::vector<uint32_t> places{1};
    gc_node_ref_t at = read->value;
    for (size_t guard = 0; guard <= function->nodeCount(); ++guard) {
        const rt::GCNode *node = function->node(at);
        if (node == nullptr) {
            return false;
        }
        if (node->kind == rt::GCNodeKind::Loop) {
            std::reverse(places.begin(), places.end());
            const camel::graph::GraphView &view = function->view();
            const camel::graph::LoopForm form   = view.loopFormOf(at);
            uint32_t body                       = 0;
            for (uint32_t region = 1; region < view.regionCount(); ++region) {
                const camel::graph::RegionRecord one = view.region(region);
                if (one.owner == at && one.kind == camel::graph::RegionKind::LoopBody) {
                    body = region;
                    break;
                }
            }
            if (body == 0) {
                return false;
            }
            const size_t first = camel::core::loopHasIterable(form.kind) ? 1 : 0;
            const size_t ports = view.regionParameters(body).size();
            if (ports <= first) {
                return false;
            }
            const size_t stateCount = ports - first;
            const auto isPair       = [&](gc_node_ref_t stateRead) {
                const rt::GCNode *face = function->node(stateRead);
                return face != nullptr && face->dataType() != nullptr &&
                       liftedMemberOf(const_cast<Type *>(face->dataType())).value;
            };
            if (node->isTerminalRecord()) {
                if (stateCount == 1) {
                    return places.size() == 2 && places[0] == 0 && places[1] == 1;
                }
                return places.size() == 3 && places[0] == 0 && places[1] < stateCount &&
                       places[2] == 1 && isPair(read->value);
            }
            if (stateCount == 1) {
                return places.size() == 1 && places[0] == 1 && isPair(read->value);
            }
            return places.size() == 2 && places[0] < stateCount && places[1] == 1 &&
                   isPair(read->value);
        }
        const std::optional<MemberRead> up = memberReadOf(*function, at);
        if (!up.has_value() || up->kind != rt::MemberKind::TupleIndex) {
            return false;
        }
        places.push_back(up->place);
        at = up->value;
    }
    return false;
}

/// The value projection of a loop round's state pair port: the half of the state the round itself
/// holds, read in the round's body or condition region. It is a value -- of the forward half, and a
/// residual of the backward one -- not a tangent merely because the port it projects is the pair
/// `jvp` wrote: a walk that reaches the state through this projection reads the state's value, and
/// stopping the walk at the pair port would ask neither half for the value the round holds.
bool isValueOfALoopState(const rt::GCGraph *function, gc_node_ref_t ref) {
    const std::optional<MemberRead> read = memberReadOf(*function, ref);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->place != 0) {
        return false;
    }
    const rt::GCNode *port = function->node(read->value);
    if (port == nullptr || port->kind != rt::GCNodeKind::Port) {
        return false;
    }
    const uint32_t region = function->nodeRegion(read->value);
    if (region == 0) {
        return false;
    }
    const camel::graph::RegionRecord one = function->view().region(region);
    if (one.kind != camel::graph::RegionKind::LoopBody &&
        one.kind != camel::graph::RegionKind::LoopCond) {
        return false;
    }
    return port->dataType() != nullptr &&
           liftedMemberOf(const_cast<Type *>(port->dataType())).value;
}

} // namespace

bool planBranch(
    const rt::GCGraph *function, const rt::Program *program, gc_node_ref_t join, BranchPlan &plan,
    std::string &why, const std::unordered_set<gc_node_ref_t> *tangentPorts, bool plain) {
    plan      = BranchPlan{};
    plan.join = join;
    plan.home = function->nodeRegion(join);
    plan.pick = branchNodeOf(function, join);
    if (plan.pick == rt::kInvalidNodeRef) {
        why = "the join names no branch";
        return false;
    }
    plan.condition = branchConditionOf(function, join);
    // What the branch value carries is read from its type: the pair of one value, a tuple some of
    // whose members are pairs, or a value that has no tangent at all.
    Type *const joinType =
        function->node(join) != nullptr ? function->node(join)->dataType() : nullptr;
    if (joinType == nullptr) {
        why = "the join has no type";
        return false;
    }
    plan.plain = plain;
    if (plain) {
        plan.shape = BranchShape::Pure;
    } else if (liftedMemberOf(joinType).value) {
        plan.shape = BranchShape::Pair;
    } else {
        plan.shape = BranchShape::Pure;
        if (joinType->code() == camel::core::type::TypeCode::Tuple) {
            const auto *tuple = static_cast<const camel::core::type::TupleType *>(joinType);
            for (size_t j = 0; j < tuple->size(); ++j) {
                const LiftedMember member = liftedMemberOf(const_cast<Type *>(tuple->typeAt(j)));
                plan.pairMember.push_back(member.value ? 1 : 0);
                plan.memberTypes.push_back(
                    member.value ? member.forward : const_cast<Type *>(tuple->typeAt(j)));
                if (member.value) {
                    plan.pairTangentTypes.push_back(member.tangent);
                    plan.shape = BranchShape::Mixed;
                }
            }
        }
    }
    for (uint32_t region = 1; region < function->regionCount(); ++region) {
        const rt::GCRegion *one = function->region(region);
        if (one == nullptr || one->kind != rt::GCRegionKind::Arm || one->owner != plan.pick) {
            continue;
        }
        if (one->result >= function->nodeCount()) {
            why = "an arm has no yield";
            return false;
        }
        const std::vector<gc_node_ref_t> results =
            constructionValuesOf(function->view(), one->result);
        ArmCut arm;
        arm.memberSlot.clear();
        arm.region = region;
        arm.index  = one->index;
        arm.result                   = one->result;
        const rt::GCNode *resultNode = function->node(one->result);
        arm.fault = resultNode != nullptr && resultNode->dataType() != nullptr &&
                    resultNode->dataType()->code() == camel::core::type::TypeCode::Never;
        if (arm.fault) {
            // A fault does not answer a value; the branch's type still says what a non-faulting
            // arm would have answered. Each half rebuilds the fault in its own arm.
            plan.arms.push_back(arm);
            continue;
        }
        if (plan.shape == BranchShape::Pure) {
            arm.value = one->result;
        } else if (plan.shape == BranchShape::Pair) {
            if (results.size() != 2) {
                why = "an arm's yield is not the pair (value, tangent)";
                return false;
            }
            arm.value   = results[0];
            arm.tangent = results[1];
        } else {
            // The members the literal lists are the fill's values, at the slots its payload names;
            // a slot it does not list is a constant of the template.
            const auto fill = fillPayloadOf(*function, one->result);
            if (!fill || fill->values.size() > plan.pairMember.size()) {
                why = "an arm's yield is not a construction of the tuple the branch joins";
                return false;
            }
            std::vector<gc_node_ref_t> listedAt(plan.pairMember.size(), rt::kInvalidNodeRef);
            for (size_t i = 0; i < fill->values.size(); ++i) {
                if (fill->slots[i] < 0 ||
                    static_cast<size_t>(fill->slots[i]) >= plan.pairMember.size()) {
                    why = "an arm's yield fills a place the tuple does not have";
                    return false;
                }
                listedAt[static_cast<size_t>(fill->slots[i])] = fill->values[i];
            }
            const std::span<const gc_node_ref_t> template_ = function->normInputsOf(one->result);
            const std::optional<slot_t> templateSlot =
                !template_.empty() ? function->view().constantOf(template_.front()) : std::nullopt;
            for (size_t j = 0; j < plan.pairMember.size(); ++j) {
                if (listedAt[j] == rt::kInvalidNodeRef) {
                    if (plan.pairMember[j] != 0 || !templateSlot.has_value()) {
                        why = "a member of an arm's yield is neither listed nor a constant";
                        return false;
                    }
                    arm.memberValue.push_back(rt::kInvalidNodeRef);
                    arm.memberTangent.push_back(rt::kInvalidNodeRef);
                    arm.memberSlot.push_back(
                        camel::core::rtdata::fromSlot<::Tuple *>(*templateSlot)->slotAt(j));
                    continue;
                }
                arm.memberSlot.push_back(slot_t{});
                if (plan.pairMember[j] == 0) {
                    arm.memberValue.push_back(listedAt[j]);
                    arm.memberTangent.push_back(rt::kInvalidNodeRef);
                    continue;
                }
                const auto pair = fillPayloadOf(*function, listedAt[j]);
                if (!pair.has_value() || pair->values.size() != 2) {
                    why = "a member of an arm's yield is not built as the pair (value, tangent)";
                    return false;
                }
                arm.memberValue.push_back(pair->values[0]);
                arm.memberTangent.push_back(pair->values[1]);
            }
        }
        plan.arms.push_back(arm);
    }
    std::sort(plan.arms.begin(), plan.arms.end(), [](const ArmCut &a, const ArmCut &b) {
        return a.index < b.index;
    });
    if (plan.arms.size() != 2 || plan.condition == rt::kInvalidNodeRef) {
        why = "the branch is not an if of two arms with a condition";
        return false;
    }
    if (!plain) {
        // A loop the arm runs is planned here, before the variant's fields are read: its tape is
        // one of them, and its projections are what the forward and backward arms seed.
        for (ArmCut &arm : plan.arms) {
            std::vector<gc_node_ref_t> roots;
            const auto addRoot = [&](gc_node_ref_t ref) {
                if (ref != rt::kInvalidNodeRef) {
                    roots.push_back(ref);
                }
            };
            if (plan.shape == BranchShape::Mixed) {
                for (gc_node_ref_t member : arm.memberValue) {
                    addRoot(member);
                }
                for (gc_node_ref_t member : arm.memberTangent) {
                    addRoot(member);
                }
            } else {
                addRoot(arm.value);
                if (plan.shape == BranchShape::Pair) {
                    addRoot(arm.tangent);
                }
            }
            if (roots.empty()) {
                continue;
            }
            std::ostringstream armWhy;
            if (!planArmLoops(function, program, arm.region, roots, armWhy, arm.loops, why)) {
                return false;
            }
        }
    }
    std::unordered_map<gc_node_ref_t, const InnerLoopCut *> armLoopAt;
    std::unordered_map<gc_node_ref_t, const LoopProjection *> armLoopProjection;
    std::unordered_map<gc_node_ref_t, const InnerLoopCut *> armLoopOfProjection;
    for (const ArmCut &arm : plan.arms) {
        for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
            armLoopAt[loop->loop] = loop.get();
            for (const LoopProjection &projection : loop->cut->projections) {
                armLoopProjection[projection.node]   = &projection;
                armLoopOfProjection[projection.node] = loop.get();
            }
        }
    }
    if (plan.shape == BranchShape::Mixed) {
        // One pair member answers its tangent alone; more answer the tuple of them.
        plan.tangentType = plan.pairTangentTypes.size() == 1
                               ? plan.pairTangentTypes.front()
                               : camel::core::type::TupleType::create(std::vector<Type *>(
                                     plan.pairTangentTypes.begin(),
                                     plan.pairTangentTypes.end()));
    } else if (plan.shape == BranchShape::Pair) {
        const ArmCut *typed = nullptr;
        for (const ArmCut &arm : plan.arms) {
            if (!arm.fault) {
                typed = &arm;
                break;
            }
        }
        if (typed == nullptr) {
            why = "every arm of the branch faults, so the branch has no value to cut";
            return false;
        }
        plan.valueType   = function->node(typed->value) != nullptr
                               ? function->node(typed->value)->dataType()
                               : nullptr;
        plan.tangentType = function->node(typed->tangent) != nullptr
                               ? function->node(typed->tangent)->dataType()
                               : nullptr;
        if (plan.valueType == nullptr || plan.tangentType == nullptr) {
            why = "an arm's half of the pair has no type";
            return false;
        }
    }
    // Which nodes are on the tangent side: a tangent parameter, a read of the tangent of a call or
    // of a branch, and anything that reads one. The rest of what an arm's tangent side reads is a
    // value of the forward half.
    // A branch whose value carries a value (a `(value, tangent)` pair or a tuple with a value
    // member) is not a tangent whole: what reads its value is a value, and what reads a tangent
    // half of it is a member read. A branch whose value is the tangent itself -- every arm yields
    // what it reads on the tangent side and the value `(value, tangent)` has no value member --
    // answers a tangent whole, so an input that reads it is on the tangent side.
    const auto branchCarriesValue = [&](gc_node_ref_t ref) -> bool {
        const rt::GCNode *join = function->node(ref);
        Type *joinType         = join != nullptr ? join->dataType() : nullptr;
        if (joinType == nullptr) {
            return false;
        }
        if (liftedMemberOf(joinType).value) {
            return true;
        }
        if (joinType->code() == camel::core::type::TypeCode::Tuple) {
            const auto *tuple = tt::as_ptr<TupleType>(joinType);
            for (size_t i = 0; i < tuple->size(); ++i) {
                if (liftedMemberOf(const_cast<Type *>(tuple->typeAt(i))).value) {
                    return true;
                }
            }
        }
        return false;
    };
    const std::span<const gc_node_ref_t> ports = function->normPorts();
    std::unordered_map<gc_node_ref_t, char> memo;
    std::function<bool(gc_node_ref_t)> tangentSide = [&](gc_node_ref_t ref) -> bool {
        if (const auto known = memo.find(ref); known != memo.end()) {
            return known->second != 0;
        }
        memo[ref]              = 0;
        if (const auto projection = armLoopProjection.find(ref);
            projection != armLoopProjection.end()) {
            // A loop's value half read by the tangent side is a value the arm computes; the loop's
            // tangent half is computed by the backward loop and is tangent side itself.
            memo[ref] = projection->second->tangent ? 1 : 0;
            return projection->second->tangent;
        }
        const rt::GCNode *node = function->node(ref);
        bool side              = false;
        if (node == nullptr || node->kind == rt::GCNodeKind::Data) {
            side = false;
        } else if (tangentPorts != nullptr && tangentPorts->contains(ref)) {
            // The tangent a loop's round carries (the half of the state's pair port the lift
            // reads).
            side = true;
            if (std::find(plan.portsRead.begin(), plan.portsRead.end(), ref) ==
                plan.portsRead.end()) {
                plan.portsRead.push_back(ref);
            }
        } else if (node->kind == rt::GCNodeKind::Port) {
            // A loop's round port is the pair `jvp` wrote for the round's state: the forward
            // half's loop carries the value alone and the backward half's loop the tangent, so
            // the pair itself is no value of either half. A walk that reads the tangent's
            // projection and then its port must stop at the port rather than hand it to this
            // half: it is tangent-side, but it is not a value the caller passes as a port.
            const uint32_t portRegion = function->nodeRegion(ref);
            const bool aRoundPort =
                portRegion != 0 &&
                (function->region(portRegion)->kind == rt::GCRegionKind::LoopBody ||
                 function->region(portRegion)->kind == rt::GCRegionKind::LoopCond) &&
                node->dataType() != nullptr &&
                liftedMemberOf(const_cast<camel::core::type::Type *>(node->dataType())).value;
            if (aRoundPort) {
                side = true;
            } else {
                const auto at = std::find(ports.begin(), ports.end(), ref);
                side =
                    at != ports.end() &&
                    parameterOfPort(function->funcType(), static_cast<size_t>(at - ports.begin()))
                        .second;
                if (!side && tangentPorts != nullptr && tangentPorts->contains(ref)) {
                    side = true;
                    if (std::find(plan.portsRead.begin(), plan.portsRead.end(), ref) ==
                        plan.portsRead.end()) {
                        plan.portsRead.push_back(ref);
                    }
                }
            }
        } else if (isValueOfALoopState(function, ref)) {
            // The state a round holds: the value projection of the round's pair port is the value
            // the round reads, so the forward half carries it and the backward half takes it as a
            // residual. Only the pair port read whole (above) is no value of either half.
            side = false;
        } else if (pairTangentReadOf(*function, program, ref) != rt::kInvalidNodeRef) {
            side = true;
        } else if (isTangentOfALoopState(function, ref)) {
            side = true;
        } else {
            const std::optional<MemberRead> read    = memberReadOf(*function, ref);
            const std::span<const gc_node_ref_t> in = function->normInputsOf(ref);
            if (read.has_value() && read->kind == rt::MemberKind::TupleIndex && read->place == 1 &&
                in.size() == 1 && function->view().isBranchValue(in.front())) {
                side = true;
            }
            // The tangent half of a pair member of a branch's tuple.
            if (read.has_value() && read->kind == rt::MemberKind::TupleIndex && read->place == 1 &&
                in.size() == 1 && isPairMemberRead(function, in.front())) {
                side = true;
            }
            // The value a call of a pair-answering callee computed is a value of the forward half,
            // whatever tangents the call was also handed: the tangent side reads it as it reads any
            // value the arm computed.
            const bool valueOfAPairCall =
                read.has_value() && read->kind == rt::MemberKind::TupleIndex && read->place == 0 &&
                in.size() == 1 && answersAPairAt(*function, program, in.front());
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                if (valueOfAPairCall) {
                    break;
                }
                // A branch that carries a value is not a tangent whole; a branch whose value is the
                // tangent itself (the tangent side of a rule's branch, like `if a >= b then da
                // else db`) is one, and an input that reads it is on the tangent side.
                if (function->view().isBranchValue(input) && branchCarriesValue(input)) {
                    continue;
                }
                if (!side && input < function->nodeCount() && tangentSide(input)) {
                    side = true;
                }
            }
        }
        memo[ref] = side ? 1 : 0;
        return side;
    };
    if (plan.shape == BranchShape::Pure) {
        // A value with no tangent: copied as it is by the forward half, never read by the backward
        // one. There is no enum, because nothing of it crosses the cut as a branch. The exception
        // is a value that *is* a tangent -- every arm yields something that reads a tangent --
        // which the backward half reads as a branch and which therefore crosses as an enum. An arm
        // that does not move yields a constant, so it is enough that one arm reads one.
        bool tangentOnly = false;
        for (const ArmCut &arm : plan.arms) {
            tangentOnly = tangentOnly || (!plain && tangentSide(arm.value));
        }
        if (!tangentOnly) {
            plan.valueType = joinType;
            plan.fields.assign(plan.arms.size(), {});
            return true;
        }
        plan.tangentOnly = true;
        plan.shape       = BranchShape::Pair;
        for (ArmCut &arm : plan.arms) {
            arm.tangent = arm.value;
            arm.value   = rt::kInvalidNodeRef;
        }
        plan.valueType   = nullptr;
        plan.tangentType = joinType;
    }
    std::vector<std::vector<Type *>> fieldTypes;
    std::unordered_map<gc_node_ref_t, Type *> innerEnums;
    const auto addArmLoopGuards = [](const InnerLoopCut &loop, std::vector<gc_node_ref_t> &stack) {
        const LoopCut &cut = *loop.cut;
        for (size_t j : cut.paired) {
            if (cut.states[j].initialTangent != rt::kInvalidNodeRef) {
                stack.push_back(cut.states[j].initialTangent);
            }
        }
        if (cut.elementPaired && cut.tangentIterable != rt::kInvalidNodeRef) {
            stack.push_back(cut.tangentIterable);
        }
        for (const Residual &outside : cut.outside) {
            stack.push_back(outside.node);
        }
    };
    for (const ArmCut &arm : plan.arms) {
        if (arm.fault) {
            plan.fields.push_back({});
            plan.fieldTypes.push_back({});
            fieldTypes.push_back({});
            continue;
        }
        std::vector<gc_node_ref_t> fields;
        std::unordered_set<gc_node_ref_t> visited;
        std::vector<gc_node_ref_t> stack;
        if (plan.shape == BranchShape::Pair) {
            stack.push_back(arm.tangent);
        } else {
            for (gc_node_ref_t member : arm.memberTangent) {
                if (member != rt::kInvalidNodeRef) {
                    stack.push_back(member);
                }
            }
        }
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref >= function->nodeCount() || !visited.insert(ref).second) {
                continue;
            }
            const rt::GCNode *node = function->node(ref);
            if (node == nullptr || node->kind == rt::GCNodeKind::Data) {
                continue;
            }
            if (const auto loop = armLoopAt.find(ref); loop != armLoopAt.end()) {
                // The loop cell is not a field: its tape is, and what its tangent loop reads is
                // what the variant has to hand the backward arm besides it.
                addArmLoopGuards(*loop->second, stack);
                continue;
            }
            if (const auto projection = armLoopProjection.find(ref);
                projection != armLoopProjection.end()) {
                const auto loop = armLoopOfProjection.find(ref);
                if (loop != armLoopOfProjection.end()) {
                    addArmLoopGuards(*loop->second, stack);
                }
                if (projection->second->tangent) {
                    continue;
                }
            }
            if (isPairMemberRead(function, ref)) {
                // Read half by half: the member itself is not carried, the branch it belongs to is.
                stack.push_back(function->normInputsOf(ref).front());
                continue;
            }
            if (const gc_node_ref_t call = pairTangentReadOf(*function, program, ref);
                call != rt::kInvalidNodeRef) {
                if (function->nodeRegion(call) != arm.region) {
                    // The call stands before the arm; the forward half makes it and hands its
                    // linear half over as a residual, not as an arm field.
                    plan.linearOutside.insert(call);
                    if (std::find(plan.outside.begin(), plan.outside.end(), call) ==
                        plan.outside.end()) {
                        plan.outside.push_back(call);
                    }
                    continue;
                }
                // The tangent of a call made inside this arm is the call of its linear half on the
                // tangents the arm was handed: what crosses is `lin`, one more field of this arm's
                // variant, and the values the call was given are the forward half's business.
                FunctionType *calleeType = nullptr;
                if (function->node(call)->kind == rt::GCNodeKind::Call) {
                    calleeType = callValueSignatureOf(function->view(), call);
                } else if (const auto *callee = calleeGraphOf(*function, program, call)) {
                    calleeType = callee->funcType();
                }
                const SplitHalves halves = splitHalvesWith(calleeType, nullptr);
                if (halves.backward == nullptr) {
                    why = "a call inside an arm whose callee's cut states no linear half";
                    return false;
                }
                if (plan.linearFields.emplace(call, halves.backward).second) {
                    fields.push_back(call);
                }
                for (gc_node_ref_t argument : tangentArgumentsOf(*function, program, call)) {
                    stack.push_back(argument);
                }
                continue;
            }
            if (tangentSide(ref)) {
                if (function->view().isBranchValue(ref) &&
                    function->nodeRegion(ref) == arm.region) {
                    // A branch nested in the arm: its enum is one more field of this arm's variant,
                    // built by the forward half inside the arm and matched by the backward half.
                    BranchPlan inner;
                    std::string innerWhy;
                    if (!planBranch(function, program, ref, inner, innerWhy, tangentPorts, plain)) {
                        why = innerWhy;
                        return false;
                    }
                    fields.push_back(ref);
                    if (inner.shape != BranchShape::Pure) {
                        plan.branchFields.insert(ref);
                        innerEnums[ref] = inner.residualType;
                        for (gc_node_ref_t outer : inner.outside) {
                            stack.push_back(outer);
                        }
                        for (gc_node_ref_t port : inner.portsRead) {
                            if (std::find(plan.portsRead.begin(), plan.portsRead.end(), port) ==
                                plan.portsRead.end()) {
                                plan.portsRead.push_back(port);
                            }
                        }
                    }
                    continue;
                }
                if (function->view().isBranchValue(ref) &&
                    function->nodeRegion(ref) != arm.region) {
                    // The tangent of a branch computed before this one (in the region this one
                    // stands in, or one it stands inside): the backward half builds that branch
                    // first and the arm reads its answer, so the branch is an input of this one,
                    // and the cut carries its enum as it carries any branch the tangent side reads.
                    if (std::find(plan.outside.begin(), plan.outside.end(), ref) ==
                        plan.outside.end()) {
                        plan.outside.push_back(ref);
                    }
                    continue;
                }
                // A loop the function runs before this branch is a value the arm reads, not a
                // loop of its own: the branch cut plans it before the branch and hands the arm
                // its projections (the straight body does the same). A loop inside the arm stays
                // the unplanned shape this refusal names.
                if (node->kind == rt::GCNodeKind::Loop && function->nodeRegion(ref) != arm.region) {
                    if (std::find(plan.outside.begin(), plan.outside.end(), ref) ==
                        plan.outside.end()) {
                        plan.outside.push_back(ref);
                    }
                    continue;
                }
                if (isTangentOfALoopState(function, ref)) {
                    // The tangent half of a state of a loop the cut plans outside this branch:
                    // the backward loop hands the arm that projection through its own state port,
                    // so the arm reads it as a seed and the forward half of the branch never
                    // carries it (the pair it projects is not a forward value at all).
                    continue;
                }
                if (function->view().kindOf(ref) == camel::graph::NodeKind::Pick ||
                    node->kind == rt::GCNodeKind::Loop) {
                    why = "an arm holds a branch or a loop of its own";
                    return false;
                }
                for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                    stack.push_back(input);
                }
                continue;
            }
            const uint32_t at = function->nodeRegion(ref);
            if (at == arm.region && node->kind == rt::GCNodeKind::Oper &&
                camel::core::tag::declaresRecompute(*function) &&
                !waitsOnAStatement(*function, ref)) {
                // The rule is the straight-line body's: a value the tangent side reads crosses the
                // cut and is stored, unless the graph says its values are computed again on the
                // backward pass (`#recompute`, `residualsOf`), and then only what the backward half
                // already has crosses. An arm that is told so computes the operator again from what
                // it reads, which is classified below like any other read.
                for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                    stack.push_back(input);
                }
                continue;
            }
            if (at == arm.region) {
                fields.push_back(ref);
            } else if ([&]() {
                           // A region the branch stands in or inside which it stands: a value of it
                           // is available to the arm whole.
                           for (uint32_t up = plan.home; up != 0;
                                up          = function->region(up)->parent) {
                               if (up == at) {
                                   return true;
                               }
                           }
                           return at == 0;
                       }()) {
                if (std::find(plan.outside.begin(), plan.outside.end(), ref) ==
                    plan.outside.end()) {
                    plan.outside.push_back(ref);
                }
            } else {
                why = "an arm reads a value of another arm or of a region inside one";
                return false;
            }
        }
        std::sort(fields.begin(), fields.end());
        if (plan.shape != BranchShape::Pure) {
            for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
                fields.push_back(loop->loop);
            }
        }
        plan.fields.push_back(fields);
        std::vector<Type *> types;
        for (gc_node_ref_t field : fields) {
            const auto inner  = innerEnums.find(field);
            const auto linear = plan.linearFields.find(field);
            const auto loop   = armLoopAt.find(field);
            types.push_back(
                loop != armLoopAt.end()             ? loop->second->tape.arrayType
                : linear != plan.linearFields.end() ? linear->second
                : inner != innerEnums.end()         ? inner->second
                                                    : function->node(field)->dataType());
        }
        plan.fieldTypes.push_back(types);
        fieldTypes.push_back(std::move(types));
    }
    std::sort(plan.outside.begin(), plan.outside.end());
    plan.fieldless = plan.arms.size() == 2 &&
                     std::all_of(plan.fields.begin(), plan.fields.end(), [](const auto &arm) {
                         return arm.empty();
                     });
    plan.residualType =
        plan.fieldless ? Type::Bool() : residualEnumOf(function->name(), join, fieldTypes);
    return true;
}

static std::vector<Residual> residualsOfWithContext(
    const rt::GCGraph &lifted, const rt::Program *program,
    const camel::core::context::Context *context, std::string *why) {
    std::vector<Residual> residuals;
    if (lifted.funcType() == nullptr) {
        return residuals;
    }
    // The exit's two sides, read from the lifted type by the one reader of that law
    // (`exitHalvesOf`): the answer is the pair (value, tangent), or a tuple of member lifts whose
    // value members give their two legs to the two halves and whose function member belongs to the
    // forward half alone. A graph whose answer is not a shape `Lift` writes is not a lifted graph,
    // and there is no cut to compute residuals of.
    const gc_node_ref_t exit = ungated(&lifted, lifted.exitNodeRef());
    if (nodeOperatorOf(lifted, exit) != NodeOperator::Fill) {
        return residuals;
    }
    const ExitHalves exitHalves =
        exitHalvesOf(lifted, program, context, exit, lifted.funcType()->exitType());
    if (!exitHalves.ok()) {
        return residuals;
    }

    // The inputs of a node whose value the half **before** the cut would read: for a call of a
    // callee that answers the pair, the ordinary arguments that are values (the callee's own type
    // names them, `valuePortsOf`) and the `with` arguments; for any other call, everything but the
    // tangent arguments. A tangent argument is made after the cut, from the tangents the second
    // half is handed, so the walks that say "before the cut" and "after the cut" read the same
    // list -- a value that only a tangent argument reads is not before the cut, and the forward
    // half, which copies by value arguments alone, never computes it.
    const auto valueInputsOf = [&](gc_node_ref_t ref, std::vector<gc_node_ref_t> &onward) -> bool {
        // A closure the lift made over moving captures -- `Bind(lifted code, (values, directions))`
        // -- is read by the forward half as the un-lifted code closed over its **value** captures
        // alone (`readFunctionAnswer`): a direction is the second half's to make from its own
        // tangents. A value only a direction reads is therefore not before the cut; counting it
        // there would carry it as a residual whose computation belongs to the backward half (the
        // value half has no port to hand a direction's producer to, and refused on the reason).
        if (const rt::GCNode *face = ref < lifted.nodeCount() ? lifted.node(ref) : nullptr;
            face != nullptr && face->kind == rt::GCNodeKind::Bind) {
            ExitHalves::FunctionAnswer fn;
            std::string bindWhy;
            if (readFunctionAnswer(lifted, program, context, ref, fn, bindWhy) &&
                rt::isValid(fn.primalCode)) {
                onward.insert(onward.end(), fn.valueCaptures.begin(), fn.valueCaptures.end());
                return true;
            }
        }
        const auto *lateCallee                     = calleeGraphOf(lifted, program, ref);
        const std::vector<gc_node_ref_t> arguments = dataInputsOf(lifted.view(), ref);
        const size_t withArguments                 = callCarriesOf(lifted, ref).size();
        const size_t ordinary =
            arguments.size() > withArguments ? arguments.size() - withArguments : 0;
        if (answersAPair(lateCallee) || answersAPairByValueAt(lifted.view(), ref)) {
            // Which of the call's ordinary arguments are values is the callee's
            // signature's answer, read from its type by the one reader of that law
            // (`valuePortsOf`): the arguments the second half walks into are those ports,
            // and the call's `with` arguments come after them. This is the same reading
            // `Half::halfInputsOf` makes at the call it places, so one callee's value
            // ports are numbered one way in the cut and in the walk over it. A count is
            // not a reading here: a signature whose second half is not the first half's
            // tangent spaces is not a lift, and the walk then stops with a name rather
            // than halving the list.
            const camel::core::type::FunctionType *lateType =
                callValueSignatureOf(lifted.view(), ref);
            if (lateType == nullptr && lateCallee != nullptr) {
                lateType = lateCallee->funcType();
            }
            if (isLiftedCalleeType(lateType)) {
                const auto layout = liftedCallLayoutOf(lateType, ordinary);
                if (!layout.has_value()) {
                    if (why != nullptr) {
                        *why = "a call the backward half computes after the cut passes " +
                               std::to_string(ordinary) +
                               " ordinary arguments, and its callee's type does not state the "
                               "seam the tangents stand behind: " +
                               (lateCallee != nullptr ? lateCallee->name()
                                                      : std::string("a function value"));
                    }
                    return false;
                }
                for (size_t port = 0; port < layout->valueCount; ++port) {
                    if (port < ordinary) {
                        onward.push_back(arguments[port]);
                    }
                }
            } else {
                const std::vector<size_t> valuePorts = valuePortsOf(lateType);
                if (valuePorts.empty() && ordinary > 0) {
                    if (why != nullptr) {
                        *why = "a call the backward half computes after the cut passes " +
                               std::to_string(ordinary) +
                               " ordinary arguments, and its callee's type does not state the "
                               "seam the tangents stand behind: " +
                               (lateCallee != nullptr ? lateCallee->name()
                                                      : std::string("a function value"));
                    }
                    return false;
                }
                for (size_t port : valuePorts) {
                    if (port < ordinary) {
                        onward.push_back(arguments[port]);
                    }
                }
            }
            for (size_t i = ordinary; i < arguments.size(); ++i) {
                onward.push_back(arguments[i]);
            }
        } else {
            const FunctionType *lateType = lateCallee != nullptr
                                               ? lateCallee->funcType()
                                               : callValueSignatureOf(lifted.view(), ref);
            if (isLiftedCalleeType(lateType)) {
                const auto layout = liftedCallLayoutOf(lateType, ordinary);
                if (!layout.has_value()) {
                    if (why != nullptr) {
                        *why = "a call to a lifted callee passes " + std::to_string(ordinary) +
                               " ordinary arguments, and its type does not state the value "
                               "segment the tangents stand behind: " +
                               (lateCallee != nullptr ? lateCallee->name()
                                                      : std::string("a function value"));
                    }
                    return false;
                }
                for (size_t i = 0; i < arguments.size(); ++i) {
                    if (i >= layout->valueCount && i < ordinary) {
                        continue; // a tangent argument is computed after the cut
                    }
                    onward.push_back(arguments[i]);
                }
            } else {
                onward.insert(onward.end(), arguments.begin(), arguments.end());
            }
        }
        return true;
    };
    // Which side of the cut every node is on, as the exit says it: what the forward half computes
    // is computed before the cut, what the backward half computes is computed after it.
    const size_t nodeCount = static_cast<size_t>(lifted.nodeCount());
    std::vector<char> beforeCut(nodeCount, 0);
    {
        std::vector<gc_node_ref_t> stack;
        for (gc_node_ref_t resultHalf : exitHalves.forward) {
            if (resultHalf < nodeCount && beforeCut[resultHalf] == 0) {
                stack.push_back(resultHalf);
                beforeCut[resultHalf] = 1;
            }
        }
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            // A call the second half cannot be read from is refused where the walk below meets it,
            // by name; here it only means "everything", which is the wider and safe reading.
            std::vector<gc_node_ref_t> inputs;
            const std::string reasonBefore = why != nullptr ? *why : std::string();
            if (!valueInputsOf(ref, inputs)) {
                inputs = dataInputsOf(lifted.view(), ref);
                if (why != nullptr) {
                    *why = reasonBefore;
                }
            }
            for (gc_node_ref_t input : inputs) {
                if (input < nodeCount && beforeCut[input] == 0) {
                    beforeCut[input] = 1;
                    stack.push_back(input);
                }
            }
        }
    }
    // The index of a parameter is its place in the graph's port list (`(value, tangent)` pairs), so
    // the value of the k-th parameter is at 2k.
    std::vector<size_t> portIndex(nodeCount, Residual::kNotAParameter);
    const std::span<const gc_node_ref_t> ports = lifted.normPorts();
    for (size_t i = 0; i < ports.size(); ++i) {
        if (ports[i] < nodeCount) {
            portIndex[ports[i]] = i;
        }
    }
    // The `with` ports of the lifted graph: a value the call supplies, read by the body through a
    // port of its own. A `with` port the tangent side reads crosses the cut like any other value it
    // reads -- everything the later half reads is a residual, `with` values included -- so it is a
    // residual, and the backward half reads it out of `lin`'s closure instead of taking a `with`
    // list of its own. Asking it here, and not only through the walk below, is what makes the
    // answer independent of whether the result side happens to read the same weight: a weight only
    // the tangent side reads is still a value that side reads.
    const std::span<const gc_node_ref_t> withPorts = lifted.withPorts();
    const auto isWithPort                          = [&withPorts](gc_node_ref_t ref) {
        return std::find(withPorts.begin(), withPorts.end(), ref) != withPorts.end();
    };
    // The values the body captured where it was written, which are a third kind of port: not a
    // parameter (no place in the pair) and not a `with` port (no argument at the call). A capture
    // the tangent side reads crosses the cut like the other two -- 后一半要读的东西都是残差 -- and
    // the forward half holds the port it enters by (`addCapturePorts`), so it is carried as a
    // residual and read out of `lin`'s closure. Without this arm the walk reached a port with no
    // producer, went nowhere, and the cut refused at it: "the port is not a parameter of the
    // graph".
    const std::span<const gc_node_ref_t> captures = lifted.closureNodes();
    const auto isCaptured                         = [&captures](gc_node_ref_t ref) {
        return std::find(captures.begin(), captures.end(), ref) != captures.end();
    };
    // A value the tangent side reads and the result side already computed crosses the cut: it is a
    // residual, and the walk stops at it (what is inside the forward half is not this function's
    // business). A node the result side never reaches is part of the tangent chain: the walk goes
    // through it.
    std::vector<char> visited(nodeCount, 0);
    std::vector<gc_node_ref_t> found;
    // The calls whose **linear half** crosses the cut, in the order the walk named them: the call
    // site does not see the residuals of the callee's body, it sees
    // `lin_g`.
    std::vector<gc_node_ref_t> linearHalves;
    {
        // Two worklists. `stack` is the walk proper; `later` holds the tangent arguments of such a
        // call, which are computed **after** the cut -- the second half works them out from the
        // tangents it was handed -- even though the result side reaches them (they are inputs of
        // the call it copies). The walk goes through them instead of stopping at them, and it
        // drains the ordinary list first so that a value reached both ways keeps the reading it has
        // today.
        std::vector<gc_node_ref_t> stack;
        std::vector<gc_node_ref_t> later;
        for (gc_node_ref_t tangentRoot : exitHalves.tangent) {
            if (tangentRoot < nodeCount) {
                stack.push_back(tangentRoot);
            }
        }
        while (!stack.empty() || !later.empty()) {
            const bool behindCut    = stack.empty();
            const gc_node_ref_t ref = behindCut ? later.back() : stack.back();
            if (behindCut) {
                later.pop_back();
            } else {
                stack.pop_back();
            }
            if (ref >= nodeCount || visited[ref] != 0) {
                continue;
            }
            visited[ref] = 1;
            if (isWithPort(ref) || isCaptured(ref)) {
                // A `with` port or a capture has no producer on either side of the cut, so nothing
                // is computed for it and the walk has nowhere further to go: the value is the
                // caller's -- an argument for one, the closure tuple for the other -- and the
                // forward half is the half that holds the port which receives it. Reached behind
                // the cut it is still supplied, not computed: a lifted call's lifted callee can be
                // a capture that only the tangent chain reads after the cut, and walking into its
                // inputs would find no producer and leave the backward half at a port with no
                // residual.
                if (std::find(found.begin(), found.end(), ref) == found.end()) {
                    found.push_back(ref);
                }
                continue;
            }
            // A branch the tangent side reads: what crosses is one value, the enum the arm that ran
            // makes (design principles 12.1, the branch's residual), and what the arms read from
            // outside themselves is read like any other value the tangent side reads.
            // A pair member of a branch's tuple is read half by half: the member itself is
            // never carried, the branch it is a member of is.
            if (const std::optional<MemberRead> memberRead = memberReadOf(lifted, ref);
                memberRead.has_value() && memberRead->kind == rt::MemberKind::TupleIndex) {
                const std::span<const gc_node_ref_t> memberIn = lifted.normInputsOf(ref);
                if (memberIn.size() == 1 && lifted.view().isBranchValue(memberIn.front()) &&
                    lifted.node(memberIn.front())->dataType() != nullptr &&
                    lifted.node(memberIn.front())->dataType()->code() ==
                        camel::core::type::TypeCode::Tuple &&
                    !liftedMemberOf(lifted.node(memberIn.front())->dataType()).value) {
                    const auto *joinTuple = static_cast<const camel::core::type::TupleType *>(
                        lifted.node(memberIn.front())->dataType());
                    if (memberRead->place < joinTuple->size() &&
                        liftedMemberOf(const_cast<Type *>(joinTuple->typeAt(memberRead->place)))
                            .value) {
                        if (visited[memberIn.front()] == 0) {
                            stack.push_back(memberIn.front());
                        }
                        continue;
                    }
                }
            }
            if (lifted.view().isBranchValue(ref)) {
                BranchPlan plan;
                std::string planWhy;
                if (!planBranch(&lifted, program, ref, plan, planWhy)) {
                    if (why != nullptr) {
                        *why = "a branch the backward half reads is not one the cut can carry: " +
                               planWhy;
                    }
                    return {};
                }
                if (plan.shape != BranchShape::Pure) {
                    if (std::find(found.begin(), found.end(), ref) == found.end()) {
                        found.push_back(ref);
                    }
                    for (gc_node_ref_t outside : plan.outside) {
                        if (outside < nodeCount && visited[outside] == 0) {
                            stack.push_back(outside);
                        }
                    }
                    continue;
                }
            }
            // A read of the pair's **tangent** component of a call whose callee answers the pair:
            // what it stands for is that callee's own linear half applied to the tangents the call
            // passes. So the cut carries the half -- the forward half reads it as the second
            // component of what its call answered, the backward half calls it -- and the values
            // inside the callee stay inside it, in its closure.
            if (const gc_node_ref_t call = pairTangentReadOf(lifted, program, ref);
                call != rt::kInvalidNodeRef) {
                Type *linType = linearHalfTypeOf(lifted, program, call);
                if (linType == nullptr) {
                    // No linear half to name: the call is then only the pair it is, and the branch
                    // below reads it the way it read one before the half existed.
                    stack.push_back(call);
                    continue;
                }
                if (std::find(linearHalves.begin(), linearHalves.end(), call) ==
                    linearHalves.end()) {
                    linearHalves.push_back(call);
                }
                // The call's **tangent arguments** go on the late list: they are what the second
                // half works out from the tangents it was handed, so the cut does not carry them.
                // They are walked
                // -- through the call's own value arguments, which the second half reads and which
                // therefore are residuals -- but with the same rule the result side uses, which is
                // why a call there is descended by its value arguments alone.
                for (gc_node_ref_t argument : tangentArgumentsOf(lifted, program, call)) {
                    if (argument < nodeCount && visited[argument] == 0 &&
                        std::find(later.begin(), later.end(), argument) == later.end()) {
                        later.push_back(argument);
                    }
                }
                // A call through a function member of a lifted answer: the linear half the cut
                // carries is the cut of the member's lifted code with its captures as parameters,
                // and what the second half hands it after the call's tangents are the directions
                // of the captures the code closes over (`copyMemberPairCall`'s backward half,
                // which makes them from the residuals). A direction the lifted body computed reads
                // the answer call's arguments; the values among them that the second half reads
                // cross as residuals, so the walk visits the leaves of each direction's
                // computation.
                if (LiftedMemberCallSite memberSite;
                    memberCallSiteOf(lifted, program, call, memberSite)) {
                    if (memberSite.code != nullptr) {
                        const size_t valueCaptures = memberSite.code->closureNodes().size() / 2;
                        std::vector<gc_node_ref_t> captures;
                        std::string unused;
                        if (memberCallCaptures(
                                lifted,
                                program,
                                memberSite.answer,
                                memberSite,
                                captures,
                                unused)) {
                            for (size_t i = valueCaptures; i < captures.size(); ++i) {
                                for (gc_node_ref_t leaf : memberCallCaptureLeaves(
                                         lifted,
                                         memberSite.answer,
                                         memberSite,
                                         captures[i])) {
                                    if (leaf < nodeCount && visited[leaf] == 0 &&
                                        std::find(later.begin(), later.end(), leaf) ==
                                            later.end()) {
                                        later.push_back(leaf);
                                    }
                                }
                            }
                        }
                    }
                }
                // A **call through a value** whose answer is the pair has no graph of its own to
                // take the linear half from: the half is `split` of the callee value, so the
                // backward half needs that value itself. It crosses as a residual; the walk looks
                // at where the value is made (and finds the captures its lift reads) rather than
                // carrying the callee's closure into this cut. A named callee's linear half is its
                // graph's own second half and crosses as the call above.
                if (calleeGraphOf(lifted, program, call) == nullptr &&
                    !closureCallShapeOf(lifted.view(), call).has_value()) {
                    const std::span<const gc_node_ref_t> with = lifted.withInputsOf(call);
                    if (!with.empty()) {
                        const gc_node_ref_t calleeValue = with.front();
                        if (calleeValue < nodeCount && visited[calleeValue] == 0) {
                            stack.push_back(calleeValue);
                        }
                    }
                }
                continue;
            }
            // A read of the **tangent** of a value member of a call whose answer lifts by
            // component: the tangent of such a member is the call's own linear half applied to the
            // tangents the call passes, the same law the pair form above follows. So the cut
            // carries the half -- the forward half reads it as the second component of what its
            // call answered, the backward half calls it -- and never recomputes the call: its
            // answer is a tuple with a lifted function member, and a tuple that holds a function
            // has no cotangent space for the transposition of the backward half to join.
            if (const gc_node_ref_t call = componentTangentReadOf(lifted, program, ref);
                call != rt::kInvalidNodeRef) {
                if (linearHalfTypeOf(lifted, program, call) == nullptr) {
                    // No linear half to name: the walk goes through the call and its members the
                    // way it did before the half existed.
                    stack.push_back(call);
                    continue;
                }
                if (std::find(linearHalves.begin(), linearHalves.end(), call) ==
                    linearHalves.end()) {
                    linearHalves.push_back(call);
                }
                for (gc_node_ref_t argument : tangentArgumentsOf(lifted, program, call)) {
                    if (argument < nodeCount && visited[argument] == 0 &&
                        std::find(later.begin(), later.end(), argument) == later.end()) {
                        later.push_back(argument);
                    }
                }
                // A call through a value whose answer lifts by component has no graph of its own to
                // take the linear half from either: the half is `split` of the callee value, so the
                // walk looks at where the value is made, as for the pair form.
                if (calleeGraphOf(lifted, program, call) == nullptr &&
                    !closureCallShapeOf(lifted.view(), call).has_value()) {
                    const std::span<const gc_node_ref_t> with = lifted.withInputsOf(call);
                    if (!with.empty()) {
                        const gc_node_ref_t calleeValue = with.front();
                        if (calleeValue < nodeCount && visited[calleeValue] == 0) {
                            stack.push_back(calleeValue);
                        }
                    }
                }
                continue;
            }
            if (behindCut) {
                // A value the second half computes *after* the cut -- one of the tangent arguments
                // of such a call. The walk goes through it to the values it reads, and never
                // carries the node itself: what it reads crosses the cut by the rules below, one
                // step further in, and its own tangents (a rule kernel's, read from the callee's
                // lifted label) are the second half's arguments rather than values that cross.
                // Walking into those is what made a parameter's tangent arrive as the parameter's
                // value: the second half then read its own argument out of the closure, and
                // `twice(c + y)` was transposed as `3*(c+y)` instead of `3*(dc+dy)`.
                //
                // A parameter's *value* reached here is a value the second half reads after the
                // cut, so it crosses like any other residual: the tangent argument of an earlier
                // pair-answering call may be the only place it is read (`de = w*dx + x*dw` passes
                // x's value to the tangent of the callee). A tangent port stays the second half's
                // own argument and does not cross.
                if (portIndex[ref] != Residual::kNotAParameter) {
                    const auto [valuePort, isTangent] =
                        parameterOfPort(lifted.funcType(), portIndex[ref]);
                    if (!isTangent && valuePort < ports.size() && ports[valuePort] < nodeCount &&
                        std::find(found.begin(), found.end(), ports[valuePort]) == found.end()) {
                        found.push_back(ports[valuePort]);
                    }
                    continue;
                }
                std::vector<gc_node_ref_t> onward;
                if (!valueInputsOf(ref, onward)) {
                    return {};
                }
                for (gc_node_ref_t input : onward) {
                    if (input < nodeCount && visited[input] == 0) {
                        later.push_back(input);
                    }
                }
                continue;
            }
            if (!behindCut && beforeCut[ref] != 0 &&
                std::find(exitHalves.tangent.begin(), exitHalves.tangent.end(), ref) ==
                    exitHalves.tangent.end() &&
                portIndex[ref] == Residual::kNotAParameter) {
                // A call of a callee that answers the pair (value, tangent) reads both sides of the
                // cut and is not itself carried (see the note where the list is filtered below):
                // what the tangent half recomputes the pair from is the values its caller passes,
                // so the walk goes through the call and keeps the value arguments. **Which callees
                // those are is decided by the callee's content** (`answersAPair`, the same
                // criterion the cut itself is built on) -- not by a record of what the callee was
                // lifted from, which would answer differently for a hand-written graph of the same
                // content.
                //
                // A **port** is not one of these, even when the result side reaches it: no half can
                // carry a port as a computed value, and the tangent port in particular is reached
                // by the result side for a reason that has nothing to do with the tangent half -- a
                // call of a pair-answering callee is handed the tangents as ordinary arguments, so
                // the value half walks into the seed of every parameter its callee is called with.
                // Kept here, the seed would go into the closure as "parameter k's value" and the
                // backward half would read the seed's slot where it should read its own port: for
                // `f(x) = 2.0 * x`, `g(x) = f(x) * x`, `g`'s lin came out `mul_tangent(y, x,
                // lin_f(x), x)` -- the value in the tangent's place, a constant function of its
                // argument, 36.0 for every `dx`, and `grad(g)` answered 0.0 without a word.
                // The port branch below is the one that states what a port
                // contributes: the value port of its own parameter, which is the only thing the
                // forward half can hand over.
                const auto *calleeGraph = calleeGraphOf(lifted, program, ref);
                if (!answersAPair(calleeGraph) && !answersAPairByValueAt(lifted.view(), ref)) {
                    found.push_back(ref);
                    continue;
                }
                const std::vector<gc_node_ref_t> arguments = dataInputsOf(lifted.view(), ref);
                // Which of those arguments are values is the callee's signature's answer, read
                // from its type (`valuePortsOf`): the ports of `Lift<F>` whose partner is their own
                // tangent space. `dataInputsOf` is the ordinary inputs followed by the context
                // ones, so the ports are numbered in the ordinary list and the call's `with`
                // arguments are added after them. Anything the tangent half reads *beyond* these
                // values is a residual the cut carries, decided by what the callee reads
                // (`residualsOf` above), never by where a parameter stands.
                const size_t withArguments = callCarriesOf(lifted, ref).size();
                const size_t valueArguments =
                    arguments.size() > withArguments ? arguments.size() - withArguments : 0;
                const camel::core::type::FunctionType *calleeType =
                    callValueSignatureOf(lifted.view(), ref);
                if (calleeType == nullptr && calleeGraph != nullptr) {
                    calleeType = calleeGraph->funcType();
                }
                for (size_t port : valuePortsOf(calleeType)) {
                    if (port >= valueArguments) {
                        continue;
                    }
                    const gc_node_ref_t input = arguments[port];
                    if (input < nodeCount && visited[input] == 0) {
                        stack.push_back(input);
                    }
                }
                // ...and the context arguments themselves, which are values it reads just as it
                // reads the ordinary ones.
                for (size_t i = valueArguments; i < arguments.size(); ++i) {
                    const gc_node_ref_t input = arguments[i];
                    if (input < nodeCount && visited[input] == 0) {
                        stack.push_back(input);
                    }
                }
                continue;
            }
            if (!behindCut && portIndex[ref] != Residual::kNotAParameter) {
                // A parameter the tangent side reads is a residual too, even though the result side
                // never reached it -- and what goes into the packet is the parameter's *value*
                // port, not its tangent. The forward half is handed "the value of every parameter
                // in, (result, residuals) out": it has a port for every value and none for a
                // tangent, so a value port is the only thing it can hand over. `xs[i]` is the shape
                // that needs it: the transpose of the read writes its cotangent into
                // `zeros_like(xs)`, a `T[]`'s length is not a thing its type carries, and this
                // parameter holds the array.
                const size_t index = portIndex[ref];
                // Which parameter this port belongs to, asked of the one mapping that knows the
                // layout `jvpSignature` writes (`parameterOfPort`) instead of restating it: a port
                // below the half is its own parameter's value and one above it is the tangent whose
                // value stands exactly `half` places earlier.
                const size_t valuePort = parameterOfPort(lifted.funcType(), index).first;
                // A parameter the tangent side reads crosses too: the residual set is what the
                // backward half actually reads, whether the forward half computed it or it is a
                // parameter itself. The rule does not split by
                // type.
                if (valuePort < ports.size() && ports[valuePort] < nodeCount &&
                    std::find(found.begin(), found.end(), ports[valuePort]) == found.end()) {
                    found.push_back(ports[valuePort]);
                }
                continue;
            }
            for (gc_node_ref_t input : dataInputsOf(lifted.view(), ref)) {
                if (input < nodeCount && visited[input] == 0) {
                    stack.push_back(input);
                }
            }
        }
    }
    // Program order: the parameters by their index, then the computed values by their node.
    // A graph that says its calls are recomputed on the backward pass (the `#recompute` fact,
    // camel/core/tags.h) crosses the cut with its parameters and nothing else: every other value is
    // computed again in the backward half from them, because a
    // value that is not a residual is not where Half's walk stops -- it copies what produces it
    // instead (the `crossesCut` branch of copyHalf). The mark says "store less, compute again", and
    // this is the whole of what it buys at the cut: the parameters are what the call is given, and
    // what the body made of them is not carried. The values are the same either way; only the count
    // of what crosses the cut changes, which is why the reading below prints the mark beside it.
    if (camel::core::tag::declaresRecompute(lifted)) {
        std::erase_if(
            found,
            [&portIndex, &linearHalves, &isWithPort, &isCaptured](gc_node_ref_t ref) {
                if (std::find(linearHalves.begin(), linearHalves.end(), ref) !=
                    linearHalves.end()) {
                    // A linear half is not recomputed here: it is the callee's own second half, and
                    // recomputing it would mean rebuilding the callee inside this one.
                    return false;
                }
                // What the call supplies is not what the body computed: a parameter, a `with` value
                // and a captured value are all given, so the backward half cannot make them again
                // -- it would have nothing to make them from. Recomputing them would drop the value
                // the second half reads and the cut would refuse at a port with no producer. They
                // cross; what the body made of them does not.
                if (isWithPort(ref) || isCaptured(ref)) {
                    return false;
                }
                return portIndex[ref] == Residual::kNotAParameter;
            });
    }
    // A call of a callee that answers the pair (value, tangent) is not a value the cut can carry,
    // and the reason is the same one that makes the call readable at all: the pair. The value half
    // does not read tangents, so it answers with the graph the callee's value component comes from
    // (a call of `f`, not of `jvp_of_f`), which is the result and not the pair; the tangent half
    // rebuilds the pair from the values it is handed. A pair built by one half cannot be what the
    // other half reads, so the pair is not a residual -- the values it is made of are (`x` crosses,
    // and the value the call made crosses; the tangent does not). Without this the forward half
    // would hand a float where the tuple says a pair, which is a type error at run time, not a
    // refusal.
    //
    // The callee is named by its **content** (`answersAPair`), the same criterion the cut is built
    // on: a hand-written graph that answers the pair is treated exactly as a graph lifted by `jvp`.
    if (program != nullptr) {
        std::erase_if(found, [&](gc_node_ref_t ref) {
            if (std::find(linearHalves.begin(), linearHalves.end(), ref) != linearHalves.end()) {
                // A call whose linear half crosses is the one call that *is* carried: what crosses
                // is `lin`, which only exists because the forward half made that call.
                return false;
            }
            const auto *calleeGraph = calleeGraphOf(lifted, program, ref);
            return answersAPair(calleeGraph) || answersAPairByValueAt(lifted.view(), ref);
        });
    }
    // The linear halves are the remaining members of the list: a computed value like any other, in
    // program order, and after the parameters (they are not parameters).
    for (gc_node_ref_t call : linearHalves) {
        if (std::find(found.begin(), found.end(), call) == found.end()) {
            found.push_back(call);
        }
    }
    // The parameters' values come first, each in its own parameter's slot, so that a closure two
    // programs of one type build cannot mean two different things. The walk can reach one value by
    // two routes -- a
    // parameter's value port seen as a value that crosses the cut, and the same port seen as what a
    // parameter the tangent side reads stands for (`ports[valuePort]` below) -- and while a second
    // copy of a value is not lost information, it must not take a slot that belongs to another
    // parameter. Two programs of one type show why:
    //
    //     sum(x * s)  residuals [x, s, s]     slots 0 and 1 are `x` and `s`
    //     sum(s * x)  residuals [x, x, s]     slot 1 is `x` again, and `s` stands at 2
    //
    // The transposition read slot 1 for `s`, found an array, and its type check refused it --
    // rightly, an array is not the number `s` holds -- then asked for the value it could not find,
    // which added a norm port no call site fills. So a value that appears more than once is placed
    // after everything that appears once: the copies are kept (the count is the graph's answer, and
    // the reading below prints it), and the slots of the parameters stay their own.
    {
        // The value of **every** parameter crosses the cut, not only the ones the tangent half
        // reads (when a transposition needs the zero of an input's shape and no one reads its
        // cotangent, the forward half captures that input, or its shape, as a residual). The
        // transposed half builds that zero with the space's `zeros_like`, which reads its operand's
        // shape, and an open length is nowhere in the type -- the value is the only witness there
        // is. Without it, `transpose` would stand in for the missing witness with the zero the
        // *type* states, an empty array for an open extent, and an unwitnessed zero is wrong at
        // every length but 0.
        //
        // **Added to the parameters' own prefix**, in port order: the ordering block below writes
        // that invariant down (a parameter's value stands in the prefix, a computed value after
        // it), so a parameter the tangent half did not read belongs there too -- appending it at
        // the end would put a parameter after a computed value, and `stop_gradient`'s library path
        // would read the wrong slot and answer `dL/dx=0.0`. The ordering below puts a parameter's
        // value in the prefix, so the values added here are in the prefix in port order and nothing
        // the walk numbered is displaced by more than the count of parameters it did not reach. The
        // transposed half reads them by counting its own parameters (`transpose/walk.cpp`, the zero
        // of an unread parameter -- one reader, and it checks the type before it uses one).
        {
            const size_t half =
                lifted.funcType() != nullptr ? lifted.funcType()->normTypesCount() / 2 : 0;
            const auto wantsAWitness = [&](size_t parameter) -> bool {
                return typeNeedsAShapeWitness(lifted.funcType()->normTypeAt(parameter));
            };
            for (size_t k = 0; k < half && k < ports.size(); ++k) {
                if (!wantsAWitness(k)) {
                    continue;
                }
                const gc_node_ref_t valuePort = ports[k];
                if (valuePort < nodeCount &&
                    std::find(found.begin(), found.end(), valuePort) == found.end()) {
                    found.push_back(valuePort);
                }
            }
        }
        std::vector<gc_node_ref_t> once;
        std::vector<gc_node_ref_t> again;
        for (const gc_node_ref_t ref : found) {
            if (std::find(once.begin(), once.end(), ref) == once.end()) {
                once.push_back(ref);
            } else {
                again.push_back(ref);
            }
        }
        std::sort(once.begin(), once.end(), [&portIndex](gc_node_ref_t a, gc_node_ref_t b) {
            const bool aIsPort = portIndex[a] != Residual::kNotAParameter;
            const bool bIsPort = portIndex[b] != Residual::kNotAParameter;
            if (aIsPort != bIsPort) {
                return aIsPort;
            }
            if (aIsPort) {
                return portIndex[a] < portIndex[b];
            }
            return a < b;
        });
        std::sort(again.begin(), again.end(), [&portIndex](gc_node_ref_t a, gc_node_ref_t b) {
            const bool aIsPort = portIndex[a] != Residual::kNotAParameter;
            const bool bIsPort = portIndex[b] != Residual::kNotAParameter;
            if (aIsPort != bIsPort) {
                return aIsPort;
            }
            if (aIsPort) {
                return portIndex[a] < portIndex[b];
            }
            return a < b;
        });
        std::vector<gc_node_ref_t> ordered;
        ordered.reserve(found.size());
        ordered.insert(ordered.end(), once.begin(), once.end());
        ordered.insert(ordered.end(), again.begin(), again.end());
        found = std::move(ordered);
    }
    residuals.reserve(found.size());
    for (gc_node_ref_t ref : found) {
        Residual residual;
        residual.node = ref;
        if (std::find(linearHalves.begin(), linearHalves.end(), ref) != linearHalves.end()) {
            // The linear half of a call: its type is the callee's own backward half, `(tangents) =>
            // tangent`, and its name is the call because that is what it is the second answer of.
            residual.parameter  = Residual::kNotAParameter;
            residual.linearHalf = true;
            residual.type       = linearHalfTypeOf(lifted, program, ref);
            residuals.push_back(residual);
            continue;
        }
        if (lifted.view().isBranchValue(ref)) {
            BranchPlan plan;
            std::string planWhy;
            if (!planBranch(&lifted, program, ref, plan, planWhy)) {
                return {};
            }
            if (plan.shape != BranchShape::Pure) {
                residual.parameter = Residual::kNotAParameter;
                residual.branch    = true;
                residual.type      = plan.residualType;
                residuals.push_back(residual);
                continue;
            }
        }
        const size_t index = portIndex[ref];
        if (index != Residual::kNotAParameter) {
            // A parameter's value: its type is the parameter's, and its number is half its index.
            residual.parameter = parameterOfPort(lifted.funcType(), index).first;
            if (index < lifted.funcType()->normTypesCount()) {
                const size_t valuePlace = lifted.funcType()->normTypesCount() / 2;
                residual.type = index < valuePlace ? sourceValueTypeAt(lifted.funcType(), index)
                                                   : lifted.funcType()->normTypeAt(index);
            } else {
                residual.type = lifted.node(ref)->dataType();
            }
        } else {
            residual.parameter = Residual::kNotAParameter;
            residual.type = lifted.node(ref) != nullptr ? lifted.node(ref)->dataType() : nullptr;
        }
        residuals.push_back(residual);
    }

    return residuals;
}

std::vector<Residual>
residualsOf(const rt::GCGraph &lifted, const rt::Program *program, std::string *why) {
    return residualsOfWithContext(lifted, program, nullptr, why);
}

/// The callees whose own cuts a graph's **value half** needs: the pair-answering calls that half
/// copies, found by the same walk it makes -- all of a node's inputs, and at a call to a function
/// that answers the pair the values the caller passes plus the call's `with` arguments, because
/// that is what the forward half of that callee takes. `roots` are the nodes that half computes;
/// the exit's value members for a straight body, and the branch's own forward roots for a branch
/// whose value is the exit. Reserved before either member of this cut is built, so that a body that
/// calls itself names the graph it is being built into.
std::vector<rt::GCGraph *> pairCalleesOnValueChainFrom(
    const rt::GCGraph &graph, const rt::Program *program,
    const camel::core::context::Context *context, const std::vector<gc_node_ref_t> &roots) {
    std::vector<rt::GCGraph *> callees;
    const size_t nodeCount = static_cast<size_t>(graph.nodeCount());
    std::vector<char> visited(nodeCount, 0);
    std::vector<gc_node_ref_t> stack;
    for (gc_node_ref_t resultHalf : roots) {
        if (resultHalf >= nodeCount || visited[resultHalf] != 0) {
            continue;
        }
        visited[resultHalf] = 1;
        stack.push_back(resultHalf);
    }
    while (!stack.empty()) {
        const gc_node_ref_t ref = stack.back();
        stack.pop_back();
        std::vector<gc_node_ref_t> inputs;
        // Only a callee whose own cut can be built is one whose cut this cut demands: a lifted
        // callee whose exit is a call's result answers the pair by its signature, but a cut takes
        // its two halves from an exit that is the pair itself, so demanding that cut refuses the
        // caller outright. Where the call is to such a callee and its cut is not demanded, the
        // caller's halves handle the call as they handle any call of a lifted function whose code
        // the cut cannot read here.
        if (answersAPairAt(graph, program, ref, /*acceptLiftedCallExit=*/false)) {
            const auto *callee = calleeGraphOf(graph, program, ref);
            if (callee != nullptr) {
                callees.push_back(const_cast<rt::GCGraph *>(callee));
            }
            const std::vector<gc_node_ref_t> all = dataInputsOf(graph.view(), ref);
            // The values the caller passes, read from the callee's signature (`valuePortsOf`), and
            // then the call's `with` arguments, which that reading does not name.
            const camel::core::type::FunctionType *calleeType =
                callValueSignatureOf(graph.view(), ref);
            if (calleeType == nullptr && callee != nullptr) {
                calleeType = callee->funcType();
            }
            const size_t withCount = callCarriesOf(graph, ref).size();
            const size_t ordinary  = all.size() > withCount ? all.size() - withCount : 0;
            for (size_t port : valuePortsOf(calleeType)) {
                if (port < ordinary) {
                    inputs.push_back(all[port]);
                }
            }
            for (size_t i = ordinary; i < all.size(); ++i) {
                inputs.push_back(all[i]);
            }
        } else {
            inputs = dataInputsOf(graph.view(), ref);
        }
        for (gc_node_ref_t input : inputs) {
            if (input < nodeCount && visited[input] == 0) {
                visited[input] = 1;
                stack.push_back(input);
            }
        }
    }
    return callees;
}

/// The value chain of a straight body: its exit's value members, read from the lifted type.
std::vector<rt::GCGraph *> pairCalleesOnValueChain(
    const rt::GCGraph &graph, const rt::Program *program,
    const camel::core::context::Context *context) {
    const gc_node_ref_t exit = ungated(&graph, graph.exitNodeRef());
    if (nodeOperatorOf(graph, exit) != NodeOperator::Fill || graph.funcType() == nullptr) {
        return {};
    }
    const ExitHalves answerHalves =
        exitHalvesOf(graph, program, context, exit, graph.funcType()->exitType());
    if (!answerHalves.ok()) {
        return {};
    }
    return pairCalleesOnValueChainFrom(graph, program, context, answerHalves.forward);
}

/// Whether the `Bind` at `ref` is a lifted closure over moving captures: its code is a lifted graph
/// and its captures are its context inputs. This is the one criterion `readsLiftedClosure` and
/// `Half::reducesFunctions` both ask.
bool liftedClosureAt(const rt::GCGraph &graph, const rt::Program *program, gc_node_ref_t ref) {
    const rt::GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != rt::GCNodeKind::Bind) {
        return false;
    }
    const rt::GCGraph *code = nullptr;
    if (program != nullptr) {
        if (const auto bound = rt::bindOf(graph, ref)) {
            code = program->graph(bound->target);
        }
    }
    if (code == nullptr) {
        code = calleeGraphOf(graph, program, ref);
    }
    if (code == nullptr || !rt::isValid(code->lineage())) {
        return false;
    }
    return !graph.view().inputs(ref, camel::graph::PortGroup::Context).empty();
}

/// Whether the graph reads a lifted closure over moving captures (`liftedClosureAt`). Such a graph
/// is cut in the source world, and every lifted function value its forward half reads is reduced to
/// the source-world value it lifts (`split_internal.h#Half::reducesFunctions`,
/// `#Half::copySourceWorldFunction`). A graph with no such closure keeps its lifted function values
/// lifted, so every call it makes to a cut callee has to be asked whether the argument it passes is
/// one the callee's forward half can take.
bool readsLiftedClosure(const rt::GCGraph &graph, const rt::Program *program) {
    const size_t count = graph.nodeCount();
    for (gc_node_ref_t ref = 0; ref < count; ++ref) {
        if (liftedClosureAt(graph, program, ref)) {
            return true;
        }
    }
    return false;
}

/// Whether the calls this graph makes to `callee` pass a **function value that cannot be reduced
/// back to the source function**: a lifted function value where the callee's forward half takes
/// the source-world function. The forward half answers the source-world value, so its parameters
/// are the source's own types (`splitHalvesWith` types them with `sourceValueTypeAt`); a lifted
/// function value is taken only when `Half::copySourceWorldFunction` reduced it, which a graph that
/// reads no lifted closure does not do. A call that would hand the lifted self to the forward half
/// is a call this cut has no rule for -- not a graph with an argument of the wrong type.
bool callPassesUnreducedFunction(
    const rt::GCGraph &graph, const rt::Program *program, const rt::GCGraph *callee,
    const camel::core::type::FunctionType *forwardType) {
    if (callee == nullptr || callee->funcType() == nullptr || forwardType == nullptr) {
        return false;
    }
    const std::vector<size_t> valuePorts = valuePortsOf(callee->funcType());
    const size_t count                   = graph.nodeCount();
    for (gc_node_ref_t ref = 0; ref < count; ++ref) {
        const rt::GCNode *node = graph.node(ref);
        if (node == nullptr ||
            (node->kind != rt::GCNodeKind::Func && node->kind != rt::GCNodeKind::Call)) {
            continue;
        }
        const rt::GCGraph *called = calleeGraphOf(graph, program, ref);
        if (called == nullptr || called->id() != callee->id()) {
            continue;
        }
        const std::vector<gc_node_ref_t> inputs = dataInputsOf(graph.view(), ref);
        const auto unhanded                     = [&](gc_node_ref_t input, const Type *parameter) {
            if (input >= graph.nodeCount() || parameter == nullptr ||
                parameter->code() != camel::core::type::TypeCode::Function) {
                return false;
            }
            const rt::GCNode *argument = graph.node(input);
            const Type *argumentType   = argument != nullptr ? argument->dataType() : nullptr;
            if (argumentType == nullptr ||
                argumentType->code() != camel::core::type::TypeCode::Function) {
                return false;
            }
            return isLiftedCalleeType(
                       tt::as_ptr<camel::core::type::FunctionType>(
                           const_cast<Type *>(argumentType))) &&
                   !isLiftedCalleeType(
                       tt::as_ptr<camel::core::type::FunctionType>(const_cast<Type *>(parameter)));
        };
        for (size_t at = 0; at < valuePorts.size() && at < forwardType->normTypesCount(); ++at) {
            const size_t port = valuePorts[at];
            if (port < inputs.size() && unhanded(inputs[port], forwardType->normTypeAt(at))) {
                return true;
            }
        }
        const std::vector<gc_node_ref_t> carries = callCarriesOf(graph, ref);
        for (size_t at = 0; at < carries.size() && at < forwardType->withTypesCount(); ++at) {
            if (unhanded(carries[at], forwardType->withTypeAt(at))) {
                return true;
            }
        }
    }
    return false;
}

/// The pair-answering callees whose cuts this cut's forward half needs, each with its own cut in
/// `cuts`: the calls found by walking the value chain from `roots` (a straight body's exit's value
/// members, or a branch's forward roots) and then the calls each callee's own forward half needs.
/// The table lives only for the length of one transform call: it is not part of any graph and
/// nothing in the core knows about it (the same shape `jvp` uses for its own recursion). This
/// cut's own entry is in it before the walk, so a body that calls itself names the graph being
/// built. `nestedPrograms` collects the programs the direct callee cuts stand on. A cut of a cut
/// needs no transitive list here: the nested build's two halves are graphs its own program holds,
/// and a second callee's cut was made into the same program, so adopting that program brings the
/// whole chain (`Program::bindTaken`). `callsFrom` names the caller in the refusal ("branch" or
/// "body") so the reading says where the walk was started. Returns the refusal that stops the
/// walk, or null when every needed cut was made.
std::optional<SplitGraph> collectCalleeCuts(
    const camel::core::context::context_ptr_t &context, const ::Function *closureValue,
    const rt::Program *program, rt::GCGraph *function, GraphId forwardId, Type *selfAnswer,
    const camel::core::type::FunctionType *selfForwardType, const std::vector<gc_node_ref_t> &roots,
    std::string_view callsFrom, std::ostream &os, std::unordered_map<GraphId, CutMember> &cuts,
    std::vector<rt::ProgramHold> &nestedPrograms) {
    {
        CutMember self;
        self.forwardId = forwardId;
        self.answer    = selfAnswer;
        cuts.emplace(function->id(), self);
    }
    const auto remember = [&nestedPrograms, &context](const SplitGraph &nested) {
        const rt::Program *standsOn = nested.program.get();
        if (standsOn == nullptr) {
            return;
        }
        const bool known = std::any_of(
            nestedPrograms.begin(),
            nestedPrograms.end(),
            [standsOn](const rt::ProgramHold &held) { return held.get() == standsOn; });
        if (!known) {
            nestedPrograms.emplace_back(*context, standsOn);
        }
    };
    std::vector<const rt::GCGraph *> pending{function};
    for (size_t at = 0; at < pending.size(); ++at) {
        const std::vector<rt::GCGraph *> callees =
            at == 0 ? pairCalleesOnValueChainFrom(*pending[at], program, context.get(), roots)
                    : pairCalleesOnValueChain(*pending[at], program, context.get());
        // A graph that reads a lifted closure is cut in the source world, where the forward half
        // reduces every lifted function value to the source function the lift consumed. A graph
        // with no such closure keeps them lifted: a call it makes to a cut callee that passes one
        // as a source-world parameter is a call the cut has no rule for.
        const bool reducesFunctionsHere = readsLiftedClosure(*pending[at], program);
        for (const auto *callee : callees) {
            if (callee == nullptr || callee->funcType() == nullptr) {
                continue;
            }
            if (cuts.find(callee->id()) != cuts.end()) {
                // A body that calls itself names the cut being built, whose entry is already in
                // the table. Its own call still passes the callee's forward half its arguments:
                // asking only the callees that are built here would skip the recursive call and
                // hand the forward half a lifted function it cannot reduce.
                if (callee->id() == function->id() && !reducesFunctionsHere &&
                    callPassesUnreducedFunction(*pending[at], program, callee, selfForwardType)) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Callee) << " (the call of `"
                       << callee->name()
                       << "` passes a function value the forward half cannot reduce "
                          "to the source function, while the callee's forward half takes the "
                          "source-world "
                       << "function)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Callee));
                    return SplitGraph{};
                }
                continue;
            }
            // The callee's own cut, built here and now, in a group of its own: the two members it
            // makes are graphs of this context, and this build's program adopts them below, so that
            // the call this forward half writes resolves at run time.
            const SplitGraph nested = buildSplitGraph(
                context,
                closureValue,
                program,
                const_cast<rt::GCGraph *>(callee),
                os);
            if (nested.forward == nullptr || !nested.program) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << " (the cut of `"
                   << callee->name() << "`, which this " << callsFrom << " calls, "
                   << "does not build: "
                   << (nested.stop.why.empty() ? "no reason was given" : nested.stop.why) << ")\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Callee));
                SplitGraph refusal;
                refusal.stop.origin   = nested.stop.origin;
                refusal.stop.sentence = nested.stop.sentence;
                return refusal;
            }
            CutMember member;
            member.forwardId       = nested.forward->id();
            member.forwardType     = nested.forward->funcType();
            member.forwardClosures = nested.forward->closureNodes().size();
            member.answer          = nested.forward->funcType() != nullptr
                                         ? nested.forward->funcType()->exitType()
                                         : nullptr;
            if (member.answer == nullptr) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << " (the forward "
                   << "half of `" << callee->name() << "` declares no exit type)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Callee));
                return SplitGraph{};
            }
            if (!reducesFunctionsHere &&
                callPassesUnreducedFunction(*pending[at], program, callee, member.forwardType)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Callee) << " (the call of `"
                   << callee->name() << "` passes a function value the forward half cannot reduce "
                   << "to the source function, while the callee's forward half takes the "
                      "source-world "
                   << "function)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Callee));
                return SplitGraph{};
            }
            cuts.emplace(callee->id(), member);
            // The callee's cut itself: what that program took travels with it.
            remember(nested);
            pending.push_back(callee);
        }
    }
    return std::nullopt;
}

SplitHalves splitHalvesOf(FunctionType *function) { return splitHalvesWith(function, nullptr); }

SplitHalves splitHalvesWith(
    FunctionType *function, Type *residuals, const std::vector<Type *> &captureDirections,
    bool directionsInClosure) {
    SplitHalves halves;
    if (function == nullptr) {
        halves.why = "there is no function to split";
        return halves;
    }
    // A `with` parameter is not a reason to refuse: both halves declare it as a port of their own
    // (`addWithPorts`), so the captured value enters each half the way the lifted body read it. It
    // is not refused with "a captured value has no port to enter them by": the closure has
    // capture ports of its own -- and a `jvp` that lifts a
    // weight, which is what design principles 12.1's `vjp = transpose(split(jvp(f)))` needs, can
    // only be cut if `split` takes such a function.
    const size_t count = function->normTypesCount();
    // A lifted closure with no parameter of its own still has lift work when its captures move:
    // its closure is what the lift work is on, and the graph build passes the residuals here (a
    // signature alone cannot tell). The shape from types alone -- the operator resolver -- keeps
    // the old refusal for a nullary function.
    if (count % 2 != 0 || (count == 0 && residuals == nullptr)) {
        halves.why = "`split` takes a lifted function, whose parameters are the value of every "
                     "parameter and then the tangent of every one, so they come in two halves of "
                     "equal length";
        return halves;
    }
    if (!function->hasExitType()) {
        halves.why = "`split` takes a lifted function, whose result is the pair (result, tangent)";
        return halves;
    }
    // Where the cut is made is `Lift<exit>`'s shape (`liftedShapeOf`, lift.h), and it has two
    // forms:
    //
    //   - `Lift<R>` is the pair `(R, Tangent<R>)` -- the ordinary case, cut along the two members;
    //   - `Lift<R>` is a tuple of member lifts -- a result that holds a function. It is cut **by
    //     component**, which is what `split.h`'s own sentence says the cut is ("along the pair, not
    //     along a position"): a member with a tangent space gives its value to the forward half and
    //     its tangent to the backward half, a function member gives the lifted function to the
    //     forward half and nothing to the backward half (a function has no tangent). `LiftedMember`
    //     reads each member back (`lift.h`), so this asks the law and never guesses at a two-tuple.
    //
    // Both forms end in the same two types -- the forward half's answer value `result` and the
    // backward half's answer `tangent` -- so everything below this point is one code path.
    // A lifted function's exit is already `Lift<R>`: `Lift<R>` is the pair `(R, Tangent<R>)`
    // or, when `R` holds a function, the tuple of its members' lifts. `liftedShapeOf` reads
    // `Lift<R>` from the **un-lifted** `R`, so applying it to the exit again would lift the
    // lift: for a component-wise answer its second member is a lifted function, not a tangent,
    // and the answer would be read as a pair whose tangent is that function (the copy then
    // answers the callee's `lin` in a place the source reads the lifted function member).
    // The `Jvp<F>` application names `F`, whose exit is the un-lifted `R`; read the shape
    // there. A function written without the application is already the un-lifted source, so
    // its exit is the type `liftedShapeOf` takes.
    const Type *sourceExit = nullptr;
    if (function->isInstanceOfTypeFunction("Jvp")) {
        if (const auto layout = liftedCallLayoutOf(function, function->normTypesCount());
            layout.has_value() && layout->valuesFunction != nullptr &&
            layout->valuesFunction->hasExitType()) {
            sourceExit = layout->valuesFunction->exitType();
        }
    }
    const LiftedShape liftedExit = liftedShapeOf(
        const_cast<Type *>(sourceExit != nullptr ? sourceExit : function->exitType()));
    Type *result                 = nullptr;
    Type *tangent                = nullptr;
    if (liftedExit.pair) {
        if (function->exitType()->code() != TypeCode::Tuple) {
            halves.why =
                "`split` takes a lifted function, whose result is the pair (result, tangent)";
            return halves;
        }
        const auto *exitPair = tt::as_ptr<TupleType>(function->exitType());
        if (exitPair->size() != 2) {
            halves.why = "`split` takes a lifted function, whose result is the pair (result, "
                         "tangent); this one answers " +
                         std::to_string(exitPair->size()) + " values";
            return halves;
        }
        // The pair a lifted function answers with is `(R, Tangent<R>)`, the two members of its
        // exit type. The source exit names the un-lifted R: for a result that is itself a pair
        // (a pullback's `(float,)`, a source returning two values), using R's members as the
        // answer's pair would read one value out of the source where the lifted answer has two.
        // The shape is read at the source exit (`liftedExit`), the pair from the lifted exit.
        const auto *sourcePair = exitPair;
        if (sourcePair->size() != 2) {
            halves.why =
                "`split` takes a lifted function whose result lifts to the pair (result, tangent), "
                "and the source answers " +
                std::to_string(sourcePair->size()) + " values";
            return halves;
        }
        result  = sourcePair->typeAt(0);
        tangent = sourcePair->typeAt(1);
        if (result == nullptr || tangent == nullptr) {
            halves.why = "the pair a lifted function answers with has a component without a type";
            return halves;
        }
    } else if (function->exitType()->code() == TypeCode::Function) {
        // The answer is a lifted function itself: `Lift<F>` is `liftSignature(F)`, the lifted
        // closure -- one function component, no tangent (a function is not a vector space). The
        // forward half answers the un-lifted function `F`, which is the source exit the `Jvp`
        // application on the function names; a lifted closure read without that application is
        // named by its own label. The exit is a **function**, not a tuple of member lifts, so it
        // is not read member by member.
        Type *unlifted = sourceExit != nullptr && sourceExit->code() == TypeCode::Function
                             ? const_cast<Type *>(sourceExit)
                             : nullptr;
        if (unlifted == nullptr) {
            const auto *liftedFunction = tt::as_ptr<FunctionType>(function->exitType());
            if (liftedFunction != nullptr && isLiftedCalleeType(liftedFunction)) {
                if (const auto exitLayout =
                        liftedCallLayoutOf(liftedFunction, liftedFunction->normTypesCount());
                    exitLayout.has_value() && exitLayout->valuesFunction != nullptr &&
                    exitLayout->valuesFunction->code() == TypeCode::Function) {
                    unlifted = const_cast<FunctionType *>(exitLayout->valuesFunction);
                }
            }
        }
        if (unlifted == nullptr) {
            halves.why =
                "`split` takes a lifted function whose result is itself a lifted function, and "
                "the un-lifted function it was lifted from is not stated by the `Jvp` "
                "application the result carries";
            return halves;
        }
        result  = unlifted;
        tangent = TupleType::create(std::vector<Type *>{});
    } else if (liftedExit.type != nullptr) {
        const auto *lifted = tt::as_ptr<TupleType>(function->exitType());
        // The answer's **source** members: `Lift<R>` is the tuple of the lifts of `R`'s members,
        // and the function member a lift writes is the lifted signature `Lift<F>`. The forward half
        // answers the un-lifted function `F`, so the type of a function member is read
        // from the source exit `R` -- which the `Jvp` application on the function names, and which
        // is the only place `F` is still written.
        const TupleType *sourceTuple = nullptr;
        if (sourceExit != nullptr && sourceExit->code() == TypeCode::Tuple) {
            sourceTuple = tt::as_ptr<TupleType>(const_cast<Type *>(sourceExit));
            if (sourceTuple->size() != lifted->size()) {
                sourceTuple = nullptr;
            }
        }
        std::vector<Type *> forwardMembers;
        std::vector<Type *> tangentMembers;
        forwardMembers.reserve(lifted->size());
        tangentMembers.reserve(lifted->size());
        for (size_t index = 0; index < lifted->size(); ++index) {
            const Type *memberType = lifted->typeAt(index);
            if (memberType != nullptr && memberType->code() == TypeCode::Tuple &&
                tt::as_ptr<TupleType>(const_cast<Type *>(memberType))->size() == 0) {
                // A member the user's gradient has no place for: `Lift<()>` is `()` and not a
                // pair (`liftTangentOf`). The forward half answers the empty value as it stands,
                // and the backward half keeps the `()` place in its cotangent -- the place a `()`
                // parameter keeps in `Vjp<F>`'s answer -- so the transposed half answers one slot
                // per member the way it answers one per parameter.
                forwardMembers.push_back(const_cast<Type *>(memberType));
                tangentMembers.push_back(const_cast<Type *>(memberType));
                continue;
            }
            const LiftedMember member = liftedMemberOf(const_cast<Type *>(lifted->typeAt(index)));
            if (member.forward == nullptr) {
                halves.why = "`split` takes a lifted function whose result lifts by component, and "
                             "member " +
                             std::to_string(index) +
                             " of that result is not a form `Lift` writes: "
                             "it is neither a `(value, tangent)` pair nor a lifted function";
                return halves;
            }
            if (!member.value) {
                // The un-lifted function the forward half answers is the member of the source
                // result the lift was read from. A graph whose type is a lifted signature without
                // the `Jvp` application (a lifted code whose captures are declared as parameters --
                // the graph a call through a captured lifted function is cut as) does not carry
                // that source result, and the un-lifted function is then the one the lifted
                // function member's own `Jvp<F>` label names.
                Type *sourceMember = sourceTuple != nullptr && sourceTuple->typeAt(index) != nullptr
                                         ? const_cast<Type *>(sourceTuple->typeAt(index))
                                         : nullptr;
                const Type *memberType = lifted->typeAt(index);
                if (sourceMember == nullptr && memberType != nullptr &&
                    memberType->code() == TypeCode::Function) {
                    const auto *memberFunction =
                        tt::as_ptr<FunctionType>(const_cast<Type *>(memberType));
                    if (memberFunction != nullptr && isLiftedCalleeType(memberFunction)) {
                        const auto layout =
                            liftedCallLayoutOf(memberFunction, memberFunction->normTypesCount());
                        if (layout.has_value() && layout->valuesFunction != nullptr &&
                            layout->valuesFunction->code() == TypeCode::Function) {
                            sourceMember = const_cast<FunctionType *>(layout->valuesFunction);
                        }
                    }
                }
                if (sourceMember == nullptr) {
                    halves.why =
                        "`split` takes a lifted function whose result holds a function "
                        "member, and the source result the lift was read from does not "
                        "state member " +
                        std::to_string(index) +
                        ", so the un-lifted function the forward half answers is not known";
                    return halves;
                }
                forwardMembers.push_back(sourceMember);
                continue;
            }
            forwardMembers.push_back(member.forward);
            tangentMembers.push_back(member.tangent);
        }
        // The forward half answers one member per component; the backward half takes the cotangent
        // of what the forward half answers, which is one member per **value** component -- a
        // function component takes no cotangent, the same rule `transpose` applies to a closure
        // member.
        result = forwardMembers.size() == 1 ? forwardMembers.front()
                                            : TupleType::create(std::move(forwardMembers));
        if (tangentMembers.empty()) {
            tangent = TupleType::create(std::vector<Type *>{});
        } else {
            tangent = tangentMembers.size() == 1 ? tangentMembers.front()
                                                 : TupleType::create(std::move(tangentMembers));
        }
        if (result == nullptr || tangent == nullptr) {
            halves.why =
                "the component-wise answer of a lifted function has a member without a type";
            return halves;
        }
    } else {
        halves.why = "`split` takes a lifted function, whose result lifts member by member; this "
                     "one's result is a `" +
                     function->exitType()->toString() + "`, which `Lift` does not answer for";
        return halves;
    }

    // The residuals: the values the backward half reads, in program order. Which values those are
    // is a property of the *graph*, so the graph answers it (`residualsOf`), and the tuple it names
    // is `lin`'s
    // **closure** -- the values travel with the function value, not in a parameter of it (the
    // residuals are the backward half's capture ports). A caller with no graph (the operator
    // resolver, which sees types only) names none, and then the closure is empty: a signature has
    // no reading to name, and the count a reading states comes from the graph
    // (`residuals=`). An external cut's `lin` also closes over the directions of a moved closure's
    // captures, after the residuals: they are values the call already holds.
    TupleType *closure = nullptr;
    {
        std::vector<Type *> members;
        if (residuals != nullptr) {
            if (residuals->code() == TypeCode::Tuple) {
                const auto *tuple = tt::as_ptr<TupleType>(residuals);
                for (size_t i = 0; i < tuple->size(); ++i) {
                    members.push_back(tuple->typeAt(i));
                }
            } else {
                members.push_back(residuals);
            }
        }
        if (directionsInClosure) {
            members.insert(members.end(), captureDirections.begin(), captureDirections.end());
        }
        closure = TupleType::create(std::move(members));
    }

    param_vec_t forwardParams;
    param_vec_t tangentParams;
    // The two halves are the two halves of the list: the values are ports `0 .. n`, the tangents
    // are `n .. 2n` (`jvpSignature`). The forward half takes the values in the
    // parameters' order and the backward half the tangent that stands in the same place -- which is
    // what makes a `()` slot for a parameter with no user gradient mean something rather than
    // swallow its neighbour's tangent.
    const size_t half = count / 2;
    for (size_t i = 0; i < half; ++i) {
        // The value the forward half takes is the one the source holds: a lifted signature types
        // a function value place by its lifted self, while the half runs in the source world.
        Type *valueType = sourceValueTypeAt(function, i);
        if (valueType == nullptr) {
            valueType = function->normTypeAt(i);
        }
        forwardParams.emplace_back(valueType, false);
        // A parameter with no user gradient stands in the lifted list as `()`, and `()` is an
        // **answer** the backward half gives, not a parameter it takes: `Vjp<F>` is
        // `(values...) => (result, (ct) => (tangents...))`, so only a tangent that is something can
        // be passed in, while the answer has one slot per parameter. Getting this wrong one way
        // makes the half take an argument nobody passes; the other way makes it answer fewer than
        // it declares.
        Type *tangentOfParameter = function->normTypeAt(i + half);
        // The slot is the one `liftTangentOf` answer the lift writes (principle 12.1), not the
        // machinery's space of the lifted slot: `Tangent<int>` is `int`, so a discrete parameter's
        // place in the tangent half is that parameter's own type, and the half declares what the
        // declaration declares. A space that exists is not the same statement as a space with a
        // place to accumulate in; asking the second here wrote `()` in an `int`'s place.
        Type *const userTangent = liftTangentOf(valueType);
        // Only a tuple can be the `()` slot; a number's tangent is the number, which is a typed
        // slot (the `typedSlot` branch), not an empty one.
        const auto *userTuple =
            userTangent->code() == TypeCode::Tuple ? tt::as_ptr<TupleType>(userTangent) : nullptr;
        const bool typedSlot = !(userTuple != nullptr && userTuple->size() == 0);
        if (tangentOfParameter != nullptr &&
            camel::core::tangentSpaceOf(tangentOfParameter).hasSpace()) {
            tangentParams.emplace_back(tangentOfParameter, false);
        } else if (typedSlot) {
            tangentParams.emplace_back(userTangent, false);
        } else {
            // The parameter's tangent is `()`: an **answer** the half gives, not an argument it
            // takes (a string or a function has no user gradient; a discrete value is the
            // `typedSlot` branch above, its tangent being its own type). It keeps its place in the
            // half's type so that the transposed half answers one slot per parameter -- `Vjp<F>`'s
            // pullback is `(ct) => (..Tangent<ParamsOf<F>>)` -- while the half's *graph* declares
            // no port for it, because nobody can pass a value where there is nothing to pass (the
            // port loop below skips it by the same predicate). Losing the place here makes the
            // pullback answer one member fewer than it declares: `grad_array_with_int.fvm` read
            // `(float[],)` where the declaration said `(float[], ())`.
            tangentParams.emplace_back(TupleType::create(std::vector<Type *>{}), false);
        }
    }
    // An internal cut's backward half takes the directions of a moved closure's captures as extra
    // parameters after the tangents: the caller's backward half supplies them -- its
    // own tangent of the captured value -- and transposing the call hands the direction's cotangent
    // back to that value. They are not in `lin`'s closure, and the forward half never reads one.
    if (!directionsInClosure) {
        for (Type *direction : captureDirections) {
            tangentParams.emplace_back(direction, false);
        }
    }

    // The lift's `with` parameters, on the **forward** half only: the pullback of a function with
    // `with` ports takes no `with` list, it captures them in its closure. The forward half reads a
    // weight to compute the value, and a weight is a value the call supplies, so its signature
    // declares the list and `addWithPorts` gives it one port per member. The backward half does
    // not: what it reads after the cut is a residual by the one rule --
    // 后一半要读的东西都是残差，进 `lin` 的闭包 -- and a `with` value is one of them, so `lin` is a
    // function of the tangents alone and `transpose(lin)` is the declared `Pullback<F>` `(ct) =>
    // (..Tangent<ParamsOf<F>>)` with no list of its own. The list is still read off the lift's
    // type, so a caller writes the `with` values once, where `vjp`'s lambda takes them.
    param_vec_t withParams;
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        Type *withType = function->withTypeAt(i);
        if (withType == nullptr) {
            halves.why = "a `with` parameter of the function has no type";
            return halves;
        }
        if (function->withIsVarAt(i)) {
            if (Type *value = camel::core::type::valueTypeOf(withType)) {
                withType = value;
            }
        }
        withParams.emplace_back(withType, false);
    }

    // The forward half does what the source does to the outside world, so it publishes the
    // source's effects. The backward half does not: the effect skeleton is wholly in the forward
    // half (skeleton 4, design principles 12.1), and every value the reverse half reads that the
    // forward computed is a residual; a re-run of the forward the reverse does not make, and a
    // write only such a re-run would make is not the backward half's access. `lin` is `pure`, and
    // the transposed half (`transpose(lin)`, the pullback) declares what `lin` declares.
    //
    // The backward half takes the tangents and nothing else. Its residuals are its captures -- a
    // `with` value among them (`residualsOf`) -- so its type holds no residual position and no
    // `with` list: at a call site `lin` is an ordinary function type, so there is no arity a
    // signature could not know, and no guard has to be loosened to admit one.
    camel::core::sem::ResourceSignature pure;
    pure.mode = camel::core::sem::ResourceSignature::Mode::Concrete;
    halves.backward =
        FunctionType::create(param_vec_t(), tangentParams, tangent)->withResources(pure);
    // The forward half answers `(result, lin)`: the value and the linear function closed over the
    // residuals it was computed with. `lin`'s type is the backward half's, so the pair's second
    // member is spelled `(tangents...) => tangent` and the closure stays where it belongs -- off
    // the type.
    TupleType *forwardExit = TupleType::create(std::vector<Type *>{result, halves.backward});
    halves.forward         = FunctionType::create(withParams, forwardParams, forwardExit)
                                 ->withResources(function->resources());
    halves.closure         = closure;
    // What the call `split(f)` answers: the forward half, which hands out `(y, lin)`. There is no
    // second component to hand out: `lin` does not exist until the residuals do, so the forward
    // half is the one that makes it.
    halves.pair = halves.forward;
    return halves;
}

/// What an arm reads from outside itself, copied before the branch is open, in the region the
/// branch stands in: a value copied while an arm is open would belong to that arm and be reused by
/// the other.
inline bool copyArmInputs(
    Half &half, const rt::GCGraph *function, const ArmCut &arm,
    const std::vector<gc_node_ref_t> &roots, const std::vector<gc_node_ref_t> &stops,
    SplitGraph &refusal, bool tangentSide) {
    const std::vector<gc_node_ref_t> outside = armOutsideOf(
        function,
        half.program,
        half.roundTangentPorts,
        arm.region,
        roots,
        stops,
        tangentSide);
    for (gc_node_ref_t ref : outside) {
        if (!half.copyHalf(ref, refusal)) {
            return false;
        }
    }
    return true;
}

/// The forward half of a branch the backward half reads: the same branch over the same condition,
/// each arm yielding `(the arm's value, the enum variant of this arm)` -- the variant carries the
/// values the arm's tangent side reads that the arm itself computed. Answers the branch value and
/// the node holding the enum.
template <typename Draft>
bool buildForwardBranch(
    Draft &draft, Half &half, const BranchPlan &plan, SplitGraph &refusal, gc_node_ref_t &joinOut,
    gc_node_ref_t &enumOut) {
    // The branch stands where the draft is writing: a function's body, or a round of a loop.
    const uint32_t home = draft.insertRegion();
    if (!half.copyHalf(plan.condition, refusal)) {
        return false;
    }
    const gc_node_ref_t conditionCopy = half.copyOf[plan.condition];
    Type *pairType                    = nullptr;
    if (plan.tangentOnly) {
        pairType = plan.residualType;
    } else if (plan.shape == BranchShape::Pair) {
        pairType = TupleType::create(std::vector<Type *>{plan.valueType, plan.residualType});
    } else if (plan.shape == BranchShape::Mixed) {
        std::vector<Type *> members = plan.memberTypes;
        members.push_back(plan.residualType);
        pairType = TupleType::create(std::move(members));
    } else {
        pairType = plan.valueType;
    }
    // A node the arm yields is a node of the arm: a constant belongs to no region, so the arm
    // yields a copy of it.
    const auto ownedByArm = [&](gc_node_ref_t source, gc_node_ref_t copy) {
        const rt::GCNode *face = half.source->node(source);
        if (plan.plain || face == nullptr || face->kind != rt::GCNodeKind::Data) {
            return copy;
        }
        const gc_node_ref_t again =
            draft.addOperNode(face->dataType(), nullptr, camel::core::kCopyOperatorUri);
        draft.setNormInputs(again, std::span<const gc_node_ref_t>(&copy, 1));
        return again;
    };
    for (size_t i = 0; i < plan.arms.size(); ++i) {
        std::vector<gc_node_ref_t> roots;
        if (plan.shape == BranchShape::Mixed) {
            for (gc_node_ref_t member : plan.arms[i].memberValue) {
                if (member != rt::kInvalidNodeRef) {
                    roots.push_back(member);
                }
            }
        } else if (!plan.tangentOnly && !plan.arms[i].fault) {
            roots.push_back(plan.arms[i].value);
        }
        roots.insert(roots.end(), plan.fields[i].begin(), plan.fields[i].end());
        for (const std::shared_ptr<InnerLoopCut> &loop : plan.arms[i].loops) {
            const LoopCut &cut = *loop->cut;
            for (const LoopState &state : cut.states) {
                if (state.initialValue != rt::kInvalidNodeRef) {
                    roots.push_back(state.initialValue);
                }
            }
            if (cut.elementPort != rt::kInvalidNodeRef &&
                cut.valueIterable != rt::kInvalidNodeRef) {
                roots.push_back(cut.valueIterable);
            }
            for (const Residual &outside : cut.outside) {
                if (!outside.afterLoop) {
                    roots.push_back(outside.node);
                }
            }
        }
        if (!copyArmInputs(half, half.source, plan.arms[i], roots, {}, refusal, false)) {
            return false;
        }
    }
    // The branch is one pick of the graph's transaction: the condition picks the arm, each
    // arm builds its pair in the region it is handed and answers it, and the pick is the
    // branch's value in the region the branch stands in.
    const auto transaction = rt::GraphTransaction::borrow(draft);
    joinOut                = transaction->pick(
        rt::At{.region = home},
        conditionCopy,
        plan.arms.size(),
        [&](size_t i, const rt::At &armAt) -> gc_node_ref_t {
            const ArmCut &arm     = plan.arms[i];
            const uint32_t region = armAt.region;
            draft.setInsertRegion(region);
            if (arm.fault) {
                if (!half.copyHalf(arm.result, refusal)) {
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t fault = half.copyOf[arm.result];
                return fault;
            }
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> armTapeValues;
            for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
                LoopSubCut::ForwardOut loopOut;
                if (!LoopSubCut::buildForward(
                        draft,
                        half,
                        refusal,
                        half.source,
                        *loop->cut,
                        loop->tape,
                        loopOut,
                        [&]() {
                            if (refusal.stop.why.empty()) {
                                refusal.stop = loop->cut->stop;
                            }
                        })) {
                    return rt::kInvalidNodeRef;
                }
                draft.setInsertRegion(region);
                armTapeValues[loop->loop] = loopOut.tapeValue;
                seedForwardProjections(half, *loop->cut, loopOut);
            }
            bool ok = true;
            if (plan.shape == BranchShape::Mixed) {
                for (gc_node_ref_t member : arm.memberValue) {
                    if (member != rt::kInvalidNodeRef) {
                        ok = ok && half.copyHalf(member, refusal);
                    }
                }
            } else if (!plan.tangentOnly) {
                ok = half.copyHalf(arm.value, refusal);
            }
            if (plan.shape == BranchShape::Pure) {
                if (!ok) {
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t yielded = ownedByArm(arm.value, half.copyOf[arm.value]);
                return yielded;
            }
            std::vector<gc_node_ref_t> made;
            if (!plan.fieldless) {
                made.push_back(draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<int64_t>(static_cast<int64_t>(i)),
                    Type::Int64(),
                    0));
            }
            for (gc_node_ref_t field : plan.fields[i]) {
                if (const auto tape = armTapeValues.find(field); tape != armTapeValues.end()) {
                    made.push_back(tape->second);
                    continue;
                }
                ok = ok && half.copyHalf(field, refusal);
                // A branch nested in the arm is carried as the enum its own forward branch made.
                const auto nested = half.branchEnum.find(field);
                if (const auto linear = plan.linearFields.find(field);
                    linear != plan.linearFields.end() && ok) {
                    // The field is the linear half of the call: the second component of what the
                    // callee's forward half answered.
                    const gc_node_ref_t lin   = draft.addMemberReadNode(linear->second, 1);
                    const gc_node_ref_t whole = half.copyOf[field];
                    draft.setNormInputs(lin, std::span<const gc_node_ref_t>(&whole, 1));
                    made.push_back(lin);
                    continue;
                }
                made.push_back(
                    plan.branchFields.contains(field) && nested != half.branchEnum.end()
                        ? nested->second
                        : half.copyOf[field]);
            }
            if (!ok) {
                return rt::kInvalidNodeRef;
            }
            // An arm with nothing to keep hands on the condition itself: it is the arm that ran.
            gc_node_ref_t variant = conditionCopy;
            if (!plan.fieldless) {
                variant = draft.addOperNode(plan.residualType, nullptr, camel::core::uri::EnumMake);
                draft.setNormInputs(
                    variant,
                    std::span<const gc_node_ref_t>(made.data(), made.size()));
            }
            std::vector<gc_node_ref_t> yields;
            if (plan.shape == BranchShape::Mixed) {
                for (size_t j = 0; j < arm.memberValue.size(); ++j) {
                    const gc_node_ref_t member = arm.memberValue[j];
                    if (member == rt::kInvalidNodeRef) {
                        // A constant the literal leaves to its template: the template's value is
                        // the source graph's, so the arm's copy takes a count of its own.
                        const gc_node_ref_t constant = draft.materializeBorrowedStaticValue(
                            arm.memberSlot[j],
                            plan.memberTypes[j],
                            0);
                        const gc_node_ref_t again = draft.addOperNode(
                            plan.memberTypes[j],
                            nullptr,
                            camel::core::kCopyOperatorUri);
                        draft.setNormInputs(again, std::span<const gc_node_ref_t>(&constant, 1));
                        yields.push_back(again);
                        continue;
                    }
                    yields.push_back(ownedByArm(member, half.copyOf[member]));
                }
            } else if (!plan.tangentOnly) {
                yields.push_back(half.copyOf[arm.value]);
            }
            yields.push_back(variant);
            const gc_node_ref_t pair =
                plan.tangentOnly
                    ? variant
                    : fillTuple(
                          draft,
                          pairType,
                          std::span<const gc_node_ref_t>(yields.data(), yields.size()));
            return pair;
        },
        pairType);
    if (joinOut == rt::kInvalidNodeRef) {
        return false;
    }
    draft.setInsertRegion(home);
    if (plan.shape == BranchShape::Pure) {
        return true;
    }
    if (plan.tangentOnly) {
        enumOut = joinOut;
        return true;
    }
    enumOut = draft.addMemberReadNode(
        plan.residualType,
        plan.shape == BranchShape::Mixed ? plan.memberTypes.size() : 1);
    draft.setNormInputs(enumOut, std::span<const gc_node_ref_t>(&joinOut, 1));
    return true;
}

/// The backward half of the same branch: a branch whose condition is "the enum's tag is the first
/// arm's", each arm reading its values out of the enum and yielding the arm's tangent.
template <typename Draft>
bool buildBackwardBranch(
    Draft &draft, Half &half, const BranchPlan &plan, gc_node_ref_t enumPort, SplitGraph &refusal,
    gc_node_ref_t &joinOut) {
    const uint32_t home = draft.insertRegion();
    const auto constant = [&draft](int64_t value) {
        return draft.materializeStaticValue(
            camel::core::rtdata::toSlot<int64_t>(value),
            Type::Int64(),
            0);
    };
    gc_node_ref_t isFirst = enumPort;
    if (!plan.fieldless) {
        const gc_node_ref_t tag =
            draft.addOperNode(Type::Int64(), nullptr, camel::core::uri::EnumTag);
        draft.setNormInputs(tag, std::span<const gc_node_ref_t>(&enumPort, 1));
        isFirst = draft.addOperNode(Type::Bool(), nullptr, camel::core::uri::EqualsInt64);
        const std::array<gc_node_ref_t, 2> compared{tag, constant(0)};
        draft.setNormInputs(
            isFirst,
            std::span<const gc_node_ref_t>(compared.data(), compared.size()));
    }
    const auto tangentRootsOf = [&](const ArmCut &arm) {
        std::vector<gc_node_ref_t> roots;
        if (arm.fault) {
            return roots;
        }
        if (plan.shape == BranchShape::Pair) {
            roots.push_back(arm.tangent);
        } else {
            for (gc_node_ref_t member : arm.memberTangent) {
                if (member != rt::kInvalidNodeRef) {
                    roots.push_back(member);
                }
            }
        }
        return roots;
    };
    for (size_t i = 0; i < plan.arms.size(); ++i) {
        std::vector<gc_node_ref_t> roots = tangentRootsOf(plan.arms[i]);
        for (const std::shared_ptr<InnerLoopCut> &loop : plan.arms[i].loops) {
            const LoopCut &cut = *loop->cut;
            for (size_t j : cut.paired) {
                if (cut.states[j].initialTangent != rt::kInvalidNodeRef) {
                    roots.push_back(cut.states[j].initialTangent);
                }
            }
            if (cut.elementPaired && cut.tangentIterable != rt::kInvalidNodeRef) {
                roots.push_back(cut.tangentIterable);
            }
            for (const Residual &outside : cut.outside) {
                roots.push_back(outside.node);
            }
        }
        if (!copyArmInputs(half, half.source, plan.arms[i], roots, plan.fields[i], refusal, true)) {
            return false;
        }
    }
    // The branch is one pick of the graph's transaction: the condition picks the arm, each
    // arm builds its pair in the region it is handed and answers it, and the pick is the
    // branch's value in the region the branch stands in.
    const auto transaction = rt::GraphTransaction::borrow(draft);
    joinOut                = transaction->pick(
        rt::At{.region = home},
        isFirst,
        plan.arms.size(),
        [&](size_t i, const rt::At &armAt) -> gc_node_ref_t {
            const ArmCut &arm     = plan.arms[i];
            const uint32_t region = armAt.region;
            draft.setInsertRegion(region);
            if (arm.fault) {
                if (!half.copyHalf(arm.result, refusal)) {
                    return rt::kInvalidNodeRef;
                }
                const gc_node_ref_t fault = half.copyOf[arm.result];
                return fault;
            }
            std::unordered_map<gc_node_ref_t, const InnerLoopCut *> armLoops;
            for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
                armLoops[loop->loop] = loop.get();
            }
            std::unordered_map<gc_node_ref_t, gc_node_ref_t> loopTapeReads;
            for (size_t k = 0; k < plan.fields[i].size(); ++k) {
                const gc_node_ref_t field = plan.fields[i][k];
                const gc_node_ref_t read =
                    draft.addOperNode(plan.fieldTypes[i][k], nullptr, camel::core::uri::EnumField);
                const std::array<gc_node_ref_t, 3> at{
                    constant(static_cast<int64_t>(i)),
                    constant(static_cast<int64_t>(k)),
                    enumPort};
                draft.setNormInputs(read, std::span<const gc_node_ref_t>(at.data(), at.size()));
                if (armLoops.contains(field)) {
                    // The loop's tape is this field: its backward loop walks it, and the loop's
                    // cell is not a value of the backward arm.
                    loopTapeReads[field] = read;
                } else if (plan.branchFields.contains(field)) {
                    half.branchEnum[field] = read;
                } else {
                    if (plan.linearFields.contains(field)) {
                        half.linearFields.insert(field);
                    }
                    half.seed(field, read);
                }
            }
            for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
                const auto tape = loopTapeReads.find(loop->loop);
                if (tape == loopTapeReads.end()) {
                    return rt::kInvalidNodeRef;
                }
                LoopSubCut::BackwardOut loopOut;
                if (!LoopSubCut::buildBackward(
                        draft,
                        half,
                        refusal,
                        half.source,
                        *loop->cut,
                        loop->tape,
                        tape->second,
                        loopOut,
                        [&]() {
                            if (refusal.stop.why.empty()) {
                                refusal.stop = loop->cut->stop;
                            }
                        })) {
                    return rt::kInvalidNodeRef;
                }
                draft.setInsertRegion(region);
                seedBackwardProjections(draft, half, half.source, *loop->cut, loopOut.loop);
            }
            bool ok = true;
            for (gc_node_ref_t root : tangentRootsOf(arm)) {
                ok = ok && half.copyHalf(root, refusal);
            }
            if (!ok) {
                return rt::kInvalidNodeRef;
            }
            // An arm yields a node of its own region: a tangent that is a constant (an arm that
            // does not move) is a node of no region, so the arm yields a copy of it.
            const auto ownedByArm = [&](gc_node_ref_t source, Type *type) {
                gc_node_ref_t made = half.copyOf[source];
                if (half.source->node(source) != nullptr &&
                    half.source->node(source)->kind == rt::GCNodeKind::Data) {
                    const gc_node_ref_t copy =
                        draft.addOperNode(type, nullptr, camel::core::kCopyOperatorUri);
                    draft.setNormInputs(copy, std::span<const gc_node_ref_t>(&made, 1));
                    made = copy;
                }
                return made;
            };
            gc_node_ref_t yielded = rt::kInvalidNodeRef;
            if (plan.shape == BranchShape::Pair) {
                yielded = ownedByArm(arm.tangent, plan.tangentType);
            } else {
                std::vector<gc_node_ref_t> tangents;
                size_t at = 0;
                for (gc_node_ref_t member : arm.memberTangent) {
                    if (member != rt::kInvalidNodeRef) {
                        tangents.push_back(ownedByArm(member, plan.pairTangentTypes[at++]));
                    }
                }
                yielded =
                    tangents.size() == 1
                        ? tangents.front()
                        : fillTuple(
                              draft,
                              plan.tangentType,
                              std::span<const gc_node_ref_t>(tangents.data(), tangents.size()));
            }
            return yielded;
        },
        plan.tangentType);
    if (joinOut == rt::kInvalidNodeRef) {
        return false;
    }
    draft.setInsertRegion(home);
    return true;
}

/// What the forward half reads of a call of a callee that answers the pair: the ordinary arguments
/// that are values (the callee's own type names them) and the `with` arguments -- the tangents are
/// made after the cut, so the forward half never reads them (`Half::halfInputsOf`, the same list).
static std::vector<gc_node_ref_t>
pairCallValueInputsOf(const rt::GCGraph &function, const rt::Program *program, gc_node_ref_t ref) {
    const std::vector<gc_node_ref_t> all = dataInputsOf(function.view(), ref);
    FunctionType *liftedType             = callValueSignatureOf(function.view(), ref);
    if (liftedType == nullptr) {
        const rt::GCGraph *callee = calleeGraphOf(function, program, ref);
        liftedType                = callee != nullptr ? callee->funcType() : function.funcType();
    }
    const size_t withCount = callCarriesOf(function, ref).size();
    const size_t ordinary  = all.size() > withCount ? all.size() - withCount : 0;
    std::vector<gc_node_ref_t> values;
    if (isLiftedCalleeType(liftedType)) {
        const auto layout = liftedCallLayoutOf(liftedType, ordinary);
        if (!layout.has_value()) {
            return all;
        }
        for (size_t port = 0; port < layout->valueCount; ++port) {
            if (port < all.size()) {
                values.push_back(all[port]);
            }
        }
    } else {
        const std::vector<size_t> valuePorts = valuePortsOf(liftedType);
        if (valuePorts.empty()) {
            return all;
        }
        for (size_t port : valuePorts) {
            if (port < all.size()) {
                values.push_back(all[port]);
            }
        }
    }
    for (gc_node_ref_t input : callCarriesOf(function, ref)) {
        values.push_back(input);
    }
    return values;
}

std::vector<gc_node_ref_t> armOutsideOf(
    const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts, uint32_t region,
    const std::vector<gc_node_ref_t> &roots, const std::vector<gc_node_ref_t> &stops,
    bool tangentSide) {
    std::vector<gc_node_ref_t> outside;
    std::unordered_set<gc_node_ref_t> visited;
    std::vector<gc_node_ref_t> stack(roots.begin(), roots.end());
    while (!stack.empty()) {
        const gc_node_ref_t ref = stack.back();
        stack.pop_back();
        if (ref >= function->nodeCount() || !visited.insert(ref).second ||
            std::find(stops.begin(), stops.end(), ref) != stops.end()) {
            continue;
        }
        const rt::GCNode *node = function->node(ref);
        if (node == nullptr || node->kind == rt::GCNodeKind::Data) {
            continue;
        }
        // A loop outside the arm is not a value to copy: the cut plans it, seeds its value and
        // tangent projections, and carries the value projections the tangent side reads as
        // residuals. Walking into the cell would copy a body region and, on the backward side,
        // ask for a value the forward loop alone has.
        if (node->kind == rt::GCNodeKind::Loop) {
            continue;
        }
        if (function->nodeRegion(ref) != region) {
            if (std::find(outside.begin(), outside.end(), ref) == outside.end()) {
                outside.push_back(ref);
            }
            continue;
        }
        if (function->view().isBranchValue(ref)) {
            // A branch nested in the region reads, from outside its own arms, what its plan names.
            BranchPlan inner;
            std::string innerWhy;
            if (planBranch(function, program, ref, inner, innerWhy, tangentPorts)) {
                for (gc_node_ref_t input : branchInputsOf(
                         function,
                         program,
                         tangentPorts,
                         inner,
                         tangentSide && inner.shape != BranchShape::Pure)) {
                    stack.push_back(input);
                }
                continue;
            }
        }
        // A pair call the arm's tangent reads crosses as its linear half: the call itself is not
        // an outside value to copy (the backward half cannot take a pair), and what the read
        // applies `lin` to is the tangent arguments, so those are the operands to walk. On the
        // forward side the call is copied as its callee's forward half, which takes the value
        // arguments alone.
        std::vector<gc_node_ref_t> inputs;
        if (const gc_node_ref_t call = pairTangentReadOf(*function, program, ref);
            tangentSide && call != rt::kInvalidNodeRef) {
            inputs = tangentArgumentsOf(*function, program, call);
        } else {
            const bool forwardOfAPairCall =
                !tangentSide &&
                answersAPairAt(*function, program, ref, /*acceptLiftedCallExit=*/false);
            inputs = forwardOfAPairCall ? pairCallValueInputsOf(*function, program, ref)
                                        : dataInputsOf(function->view(), ref);
        }
        for (gc_node_ref_t input : inputs) {
            stack.push_back(input);
        }
    }
    return outside;
}

std::vector<gc_node_ref_t> branchInputsOf(
    const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts, const BranchPlan &plan,
    bool tangentSide) {
    std::vector<gc_node_ref_t> inputs;
    const auto add = [&inputs](gc_node_ref_t ref) {
        if (std::find(inputs.begin(), inputs.end(), ref) == inputs.end()) {
            inputs.push_back(ref);
        }
    };
    if (tangentSide) {
        for (gc_node_ref_t ref : plan.outside) {
            add(ref);
        }
        for (gc_node_ref_t ref : plan.portsRead) {
            add(ref);
        }
        return inputs;
    }
    add(plan.condition);
    for (size_t i = 0; i < plan.arms.size(); ++i) {
        const ArmCut &arm = plan.arms[i];
        std::vector<gc_node_ref_t> stack;
        if (plan.shape == BranchShape::Mixed) {
            for (gc_node_ref_t member : arm.memberValue) {
                if (member != rt::kInvalidNodeRef) {
                    stack.push_back(member);
                }
            }
        } else {
            stack.push_back(arm.value);
        }
        if (i < plan.fields.size()) {
            stack.insert(stack.end(), plan.fields[i].begin(), plan.fields[i].end());
        }
        for (gc_node_ref_t ref :
             armOutsideOf(function, program, tangentPorts, arm.region, stack, {}, false)) {
            add(ref);
        }
    }
    return inputs;
}

bool isPairMemberRead(const rt::GCGraph *function, gc_node_ref_t ref) {
    const std::optional<MemberRead> read    = memberReadOf(*function, ref);
    const std::span<const gc_node_ref_t> in = function->normInputsOf(ref);
    if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || in.size() != 1) {
        return false;
    }
    const rt::GCNode *join = function->node(in.front());
    if (join == nullptr || !function->view().isBranchValue(in.front()) ||
        join->dataType() == nullptr ||
        join->dataType()->code() != camel::core::type::TypeCode::Tuple ||
        liftedMemberOf(const_cast<Type *>(join->dataType())).value) {
        return false;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(join->dataType());
    return read->place < tuple->size() &&
           liftedMemberOf(const_cast<Type *>(tuple->typeAt(read->place))).value;
}

std::function<bool(gc_node_ref_t, SplitGraph &)> forwardBranchHook(
    rt::GraphDraft &draft, Half &forward, const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts) {
    forward.roundTangentPorts = tangentPorts;
    return [&draft, &forward, function, program, tangentPorts](
               gc_node_ref_t join,
               SplitGraph &refusal) -> bool {
        BranchPlan plan;
        std::string planWhy;
        if (!planBranch(function, program, join, plan, planWhy, tangentPorts)) {
            return refuseAt(refusal, function->view(), join, "a branch", planWhy);
        }
        gc_node_ref_t joinOut = rt::kInvalidNodeRef;
        gc_node_ref_t enumOut = rt::kInvalidNodeRef;
        if (!buildForwardBranch(draft, forward, plan, refusal, joinOut, enumOut)) {
            return false;
        }
        forward.copyOf[join] = joinOut;
        if (plan.shape != BranchShape::Pure) {
            forward.branchEnum[join] = enumOut;
        }
        if (plan.shape == BranchShape::Mixed) {
            std::vector<int> places;
            std::vector<Type *> values;
            int next = 0;
            for (size_t j = 0; j < plan.pairMember.size(); ++j) {
                places.push_back(plan.pairMember[j] != 0 ? next++ : -1);
                if (plan.pairMember[j] != 0) {
                    values.push_back(plan.memberTypes[j]);
                }
            }
            forward.branchPairs[join] = std::move(places);
            forward.branchKept[join]  = std::move(values);
        }
        return true;
    };
}

std::function<bool(gc_node_ref_t, SplitGraph &)> plainBranchHook(
    rt::GraphDraft &draft, Half &half, const rt::GCGraph *function, const rt::Program *program) {
    return [&draft, &half, function, program](gc_node_ref_t join, SplitGraph &refusal) -> bool {
        BranchPlan plan;
        std::string planWhy;
        if (!planBranch(function, program, join, plan, planWhy, nullptr, true)) {
            return refuseAt(refusal, function->view(), join, "a branch", planWhy);
        }
        gc_node_ref_t joinOut = rt::kInvalidNodeRef;
        gc_node_ref_t enumOut = rt::kInvalidNodeRef;
        if (!buildForwardBranch(draft, half, plan, refusal, joinOut, enumOut)) {
            return false;
        }
        half.copyOf[join] = joinOut;
        return true;
    };
}

std::function<bool(gc_node_ref_t, SplitGraph &)> backwardBranchHook(
    rt::GraphDraft &draft, Half &backward, const rt::GCGraph *function, const rt::Program *program,
    const std::unordered_set<gc_node_ref_t> *tangentPorts,
    std::function<gc_node_ref_t(gc_node_ref_t, SplitGraph &)> enumPortOf) {
    backward.roundTangentPorts = tangentPorts;
    return [&draft, &backward, function, program, tangentPorts, enumPortOf](
               gc_node_ref_t join,
               SplitGraph &refusal) -> bool {
        BranchPlan plan;
        std::string planWhy;
        if (!planBranch(function, program, join, plan, planWhy, tangentPorts)) {
            return refuseAt(refusal, function->view(), join, "a branch", planWhy);
        }
        const gc_node_ref_t enumPort = enumPortOf(join, refusal);
        if (enumPort == rt::kInvalidNodeRef) {
            return refusal.stop.why.empty() ? refuseAt(
                                                  refusal,
                                                  function->view(),
                                                  join,
                                                  "a branch",
                                                  "the cut carries no enum for this branch")
                                            : false;
        }
        gc_node_ref_t joinOut = rt::kInvalidNodeRef;
        if (!buildBackwardBranch(draft, backward, plan, enumPort, refusal, joinOut)) {
            return false;
        }
        backward.copyOf[join] = joinOut;
        if (plan.shape == BranchShape::Mixed) {
            std::vector<int> places;
            int next = 0;
            for (char pair : plan.pairMember) {
                places.push_back(pair != 0 ? next++ : -1);
            }
            backward.branchPairs[join] = std::move(places);
            backward.branchKept[join]  = plan.pairTangentTypes;
        }
        return true;
    };
}

/// The whole cut of a branch: both halves, each with its own branch, the condition crossing as a
/// residual so the backward half picks the arm the forward half took.
SplitGraph cutBranchGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *closureValue,
    const rt::Program *program, rt::GCGraph *function, std::ostream &os,
    const std::vector<ArmCut> &arms) {
    SplitGraph built;
    // What crosses the cut: the value of every value parameter, and the enum of the arm that ran.
    // The condition does not cross: the enum's tag is the arm the forward half took, so the
    // backward half picks the same arm by reading it (design 4.2) and carries nothing the tag
    // derives.
    std::vector<Residual> cuts;
    // The linear half of a call whose tangent a half reads across the cut, or null after refusing
    // by name. This is the one judgment the two places below ask: the calls the arms read a tangent
    // of (`armPlan.linearOutside`) and the calls the walk of the outer loops' tangent chain reads.
    // A call that answers the pair has a linear half by its callee's signature; a call with none is
    // not a value the backward half can rebuild from a residual, so the cut refuses it instead of
    // dropping the call and walking past the read.
    const auto linearHalfOf = [&](gc_node_ref_t call, std::string_view where) -> Type * {
        Type *linType = linearHalfCarriedByCut(*function, program, call);
        if (linType == nullptr) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Residual) << " (a call the " << where
               << " reads has no linear half)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
        }
        return linType;
    };
    const std::span<const gc_node_ref_t> sourcePorts = function->normPorts();
    // The value half, one residual per parameter in the parameters' order: the lift writes all the
    // values and then one tangent slot each (`jvpSignature`), so the values are the first half of
    // the ports and port k is the k-th parameter's own value.
    const size_t valueCount = sourcePorts.size() / 2;
    for (size_t i = 0; i < valueCount; ++i) {
        Residual one;
        one.node      = sourcePorts[i];
        one.parameter = i;
        one.type      = sourceValueTypeAt(function->funcType(), i);
        cuts.push_back(one);
    }
    // An arm that makes a call whose linear half its backward needs (a call of a pair-answering
    // callee, the function itself among them) carries that half as a field of its own variant of
    // the residual enum, as a branch in the middle of a body does (`planBranch`): the enum is one
    // more member of what crosses the cut.
    BranchPlan armPlan;
    {
        std::string planWhy;
        const gc_node_ref_t exitJoin = ungated(function, function->exitNodeRef());
        if (!planBranch(function, program, exitJoin, armPlan, planWhy) ||
            armPlan.shape != BranchShape::Pair) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Branch)
               << " (the branch is not one the cut can carry: "
               << (planWhy.empty() ? std::string("its arms do not yield the pair") : planWhy)
               << ")\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Branch));
            return built;
        }
    }
    // A `with` value or a capture the backward arm reads crosses the cut as a residual, the way
    // the straight-line cut carries it: the forward half holds its port and the backward half
    // reads it out of `lin`'s closure. The arms' outside values are what their tangent side
    // reaches; one that is such a port enters the same `cuts` list before the enum.
    const std::span<const gc_node_ref_t> withPorts = function->withPorts();
    const std::span<const gc_node_ref_t> captures  = function->closureNodes();
    const auto isCarriedPort                       = [&](gc_node_ref_t ref) {
        return std::find(withPorts.begin(), withPorts.end(), ref) != withPorts.end() ||
               std::find(captures.begin(), captures.end(), ref) != captures.end();
    };
    // A branch the arms read from outside themselves (computed before the exit branch) crosses as
    // the enum its own forward branch made, like a branch the tangent side reads in a straight
    // body.
    for (gc_node_ref_t outer : armPlan.outside) {
        if (armPlan.linearOutside.contains(outer)) {
            // The arms read the tangent of a call made before the branch. The call answers the
            // pair, so what crosses is its linear half -- the second component the forward half
            // reads off the call -- and the backward arms call it with their own tangents.
            Type *linType = linearHalfOf(outer, "arms");
            if (linType == nullptr) {
                return built;
            }
            Residual one;
            one.node       = outer;
            one.parameter  = Residual::kNotAParameter;
            one.linearHalf = true;
            one.type       = linType;
            cuts.push_back(one);
            continue;
        }
        if (!function->view().isBranchValue(outer)) {
            // A member of that branch's pair the arms read (the value `step` answered, which an
            // arm hands to a rule beside its tangent): the backward half's own branch answers the
            // tangent alone, so the value crosses like any value the tangent side reads.
            const std::optional<MemberRead> member  = memberReadOf(*function, outer);
            const std::span<const gc_node_ref_t> in = function->normInputsOf(outer);
            // The **value** component of a call the arms read a tangent of: the call itself
            // crosses as its linear half, and the backward arm still needs the value the call
            // computed to hand to the rule beside that tangent (`a - 0.5` hands `a` to the
            // subtraction rule). The pair's linear half cannot be read as the pair, so the value
            // crosses as a residual of its own.
            if (member.has_value() && member->kind == rt::MemberKind::TupleIndex &&
                member->place == 0 && in.size() == 1 &&
                !function->view().isBranchValue(in.front()) &&
                answersAPairAt(*function, program, in.front()) &&
                function->node(outer) != nullptr && function->node(outer)->dataType() != nullptr) {
                Residual one;
                one.node      = outer;
                one.parameter = Residual::kNotAParameter;
                one.type      = const_cast<Type *>(function->node(outer)->dataType());
                if (std::none_of(cuts.begin(), cuts.end(), [outer](const Residual &known) {
                        return known.node == outer;
                    })) {
                    cuts.push_back(one);
                }
                continue;
            }
            if (member.has_value() && member->kind == rt::MemberKind::TupleIndex &&
                in.size() == 1 && function->view().isBranchValue(in.front()) &&
                function->node(outer) != nullptr && function->node(outer)->dataType() != nullptr) {
                Residual one;
                one.node      = outer;
                one.parameter = Residual::kNotAParameter;
                one.type      = const_cast<Type *>(function->node(outer)->dataType());
                cuts.push_back(one);
            }
            if (isCarriedPort(outer) &&
                std::none_of(cuts.begin(), cuts.end(), [outer](const Residual &one) {
                    return one.node == outer;
                })) {
                Residual one;
                one.node      = outer;
                one.parameter = Residual::kNotAParameter;
                one.type      = function->node(outer) != nullptr
                                    ? const_cast<Type *>(function->node(outer)->dataType())
                                    : nullptr;
                cuts.push_back(one);
            }
            continue;
        }
        BranchPlan inner;
        std::string innerWhy;
        if (!planBranch(function, program, outer, inner, innerWhy)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Branch)
               << " (a branch the arms read is not one the cut can carry: " << innerWhy << ")\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Branch));
            return built;
        }
        if (inner.shape == BranchShape::Pure) {
            continue;
        }
        Residual one;
        one.node      = outer;
        one.parameter = Residual::kNotAParameter;
        one.branch    = true;
        one.type      = inner.residualType;
        cuts.push_back(one);
    }
    // The loops the straight body runs before the branch are part of this cut too: the condition
    // and the values the arms read from outside are the roots, and each loop's invariants and tape
    // join the residuals before the enum the backward half picks the arm by.
    OuterLoopPlan outerLoops;
    std::vector<size_t> loopTapeAt;
    std::vector<gc_node_ref_t> loopTapeValues;
    {
        std::vector<gc_node_ref_t> roots;
        if (armPlan.condition != rt::kInvalidNodeRef) {
            roots.push_back(armPlan.condition);
        }
        roots.insert(roots.end(), armPlan.outside.begin(), armPlan.outside.end());
        std::string loopWhy;
        if (!planOuterLoops(function, program, roots, os, outerLoops, loopWhy)) {
            built.stop.why = loopWhy;
            return built;
        }
    }
    if (!outerLoops.cuts.empty()) {
        // An arm's tangent side reads values computed from the loop's result (`len` of the
        // sequence, a pick's position): those are taken after the forward loop and cross as
        // residuals, so the backward arm reads the value the forward half saw. The loop's
        // tangent projections are seeded by its own backward half instead.
        for (LoopCut &cut : outerLoops.cuts) {
            for (const LoopProjection &one : cut.projections) {
                if (one.tangent ||
                    std::any_of(
                        cut.outside.begin(),
                        cut.outside.end(),
                        [&one](const Residual &known) { return known.node == one.node; })) {
                    continue;
                }
                const rt::GCNode *node = function->node(one.node);
                if (node == nullptr || node->dataType() == nullptr) {
                    built.stop.why = "a value read from a loop's result has no type";
                    return built;
                }
                Residual residual;
                residual.node      = one.node;
                residual.parameter = Residual::kNotAParameter;
                residual.type      = const_cast<Type *>(node->dataType());
                residual.afterLoop = true;
                cut.outside.push_back(residual);
                if (std::none_of(
                        outerLoops.residuals.begin(),
                        outerLoops.residuals.end(),
                        [&residual](const Residual &known) {
                            return known.node == residual.node;
                        })) {
                    outerLoops.residuals.push_back(residual);
                }
            }
        }
        mergeLoopResiduals(outerLoops, cuts, loopTapeAt);
    }
    // A value the backward half rebuilds from an outer loop's tangent chain -- outside the loop's
    // own body -- can be a branch the arms never name: the tangent of the next loop's iterable
    // (`xs = rounds->last_or<seed>` hands the backward round the tangent `xs` carries, not a value
    // an arm reads). The backward half's walk reaches that branch and asks for its enum, so the cut
    // carries it the way `residualsOf` carries a branch the tangent side of a straight body reads:
    // the enum the forward branch makes, with what its arms read from outside itself walked beside
    // it. Only the graph's own region is stepped -- inside a loop body the loop's tape carries the
    // enum, inside an arm the branch's; a value of a loop's own closure is the loop's residual.
    {
        std::vector<gc_node_ref_t> stack;
        for (const LoopCut &cut : outerLoops.cuts) {
            for (gc_node_ref_t outside : cut.tangentOutside) {
                stack.push_back(outside);
            }
            if (cut.tangentIterable != rt::kInvalidNodeRef) {
                stack.push_back(cut.tangentIterable);
            }
            for (size_t j : cut.paired) {
                stack.push_back(cut.states[j].initialTangent);
            }
        }
        std::unordered_set<gc_node_ref_t> visited;
        const auto carried = [&cuts](gc_node_ref_t node) {
            return std::any_of(cuts.begin(), cuts.end(), [node](const Residual &known) {
                return known.node == node;
            });
        };
        while (!stack.empty()) {
            const gc_node_ref_t ref = stack.back();
            stack.pop_back();
            if (ref >= function->nodeCount() || function->node(ref) == nullptr ||
                function->nodeRegion(ref) != 0 || !visited.insert(ref).second) {
                continue;
            }
            const rt::GCNodeKind kind = function->node(ref)->kind;
            if (kind == rt::GCNodeKind::Port || kind == rt::GCNodeKind::Data ||
                kind == rt::GCNodeKind::Loop) {
                continue;
            }
            if (const gc_node_ref_t call = pairTangentReadOf(*function, program, ref);
                call != rt::kInvalidNodeRef) {
                // The tangent of a call that answers the pair: what the second half reads there is
                // the call's linear half, so the cut carries it the way it carries one before the
                // arms (`armPlan.linearOutside`). A call with no linear half refuses here too, by
                // the same judgment: the read is not a residual the backward half could rebuild by
                // walking the call's inputs.
                Type *linType = linearHalfOf(call, "tangent side");
                if (linType == nullptr) {
                    return built;
                }
                if (!carried(call)) {
                    Residual one;
                    one.node       = call;
                    one.parameter  = Residual::kNotAParameter;
                    one.linearHalf = true;
                    one.type       = linType;
                    cuts.push_back(one);
                }
                continue;
            }
            if (function->view().isBranchValue(ref)) {
                BranchPlan plan;
                std::string planWhy;
                if (!planBranch(function, program, ref, plan, planWhy)) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Branch)
                       << " (a branch the backward half reads is not one the cut can carry: "
                       << planWhy << ")\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Branch));
                    return built;
                }
                if (plan.shape == BranchShape::Pure) {
                    for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                        stack.push_back(input);
                    }
                    continue;
                }
                if (!carried(ref)) {
                    Residual one;
                    one.node      = ref;
                    one.parameter = Residual::kNotAParameter;
                    one.branch    = true;
                    one.type      = plan.residualType;
                    cuts.push_back(one);
                }
                for (gc_node_ref_t outside : plan.outside) {
                    stack.push_back(outside);
                }
                continue;
            }
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                stack.push_back(input);
            }
        }
    }
    std::vector<Type *> cutTypes;
    cutTypes.reserve(cuts.size());
    for (const Residual &one : cuts) {
        if (one.type == nullptr) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Residual)
               << " (a value the cut carries has no type)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
            return built;
        }
        cutTypes.push_back(one.type);
    }
    cutTypes.push_back(armPlan.residualType);
    Type *cutTuple                 = TupleType::create(cutTypes);
    const SplitHalves branchHalves = splitHalvesWith(function->funcType(), cutTuple);
    if (branchHalves.forward == nullptr || branchHalves.backward == nullptr) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Signature) << " (" << branchHalves.why
           << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Signature));
        return built;
    }
    Type *valueType   = armPlan.valueType;
    Type *tangentType = armPlan.tangentType;
    if (valueType == nullptr || tangentType == nullptr) {
        for (const ArmCut &arm : arms) {
            if (arm.value == rt::kInvalidNodeRef || arm.tangent == rt::kInvalidNodeRef) {
                continue;
            }
            valueType = function->node(arm.value) != nullptr ? function->node(arm.value)->dataType()
                                                             : nullptr;
            tangentType = function->node(arm.tangent) != nullptr
                              ? function->node(arm.tangent)->dataType()
                              : nullptr;
            break;
        }
    }
    if (valueType == nullptr || tangentType == nullptr) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Arm)
           << " (an arm's half of the pair has no type)\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Arm));
        return built;
    }
    std::unordered_map<gc_node_ref_t, size_t> residualIndexOf;
    std::unordered_map<gc_node_ref_t, size_t> branchResidualAt;
    for (size_t i = 0; i < cuts.size(); ++i) {
        if (cuts[i].node == rt::kInvalidNodeRef) {
            // A loop's tape crosses by its closure port; it is no node of the source to map.
            continue;
        }
        if (cuts[i].branch) {
            branchResidualAt[cuts[i].node] = i;
            continue;
        }
        residualIndexOf[cuts[i].node] = i;
    }
    const std::string base = "split_of_" + std::string(function->name());
    rt::GraphDraftGroup group(context, program);
    // The two halves are named after the function they cut, so they answer about their names the
    // way it does: a derived name inherits the source graph's answer, and is a made-up name only
    // when the name it is derived from is one.
    const GraphId forwardId =
        group.reserve(base + "_forward", base + "_forward", function->nameComesFromSource());
    const GraphId backwardId =
        group.reserve(base + "_backward", base + "_backward", function->nameComesFromSource());
    // The function being cut is a callee of its own body: a call of it inside an arm is a call of
    // the forward half under construction, whose answer is this half's own exit type. The branch's
    // forward half copies the condition, each arm's value, and the fields the arm's tangent side
    // reads (a pair call among them): any pair-answering callee it copies needs its own cut before
    // either half here is built, as the straight body's value chain does. The branch's exit is its
    // value, so the straight value-chain walk cannot start there; the roots are the same nodes
    // `buildForwardBranch` copies.
    std::vector<gc_node_ref_t> branchRoots;
    const auto addBranchRoot = [&branchRoots](gc_node_ref_t ref) {
        if (ref != rt::kInvalidNodeRef) {
            branchRoots.push_back(ref);
        }
    };
    addBranchRoot(armPlan.condition);
    for (size_t i = 0; i < armPlan.arms.size(); ++i) {
        const ArmCut &arm = armPlan.arms[i];
        if (armPlan.shape == BranchShape::Mixed) {
            for (gc_node_ref_t member : arm.memberValue) {
                addBranchRoot(member);
            }
        } else if (!armPlan.tangentOnly && !arm.fault) {
            addBranchRoot(arm.value);
        }
        if (i < armPlan.fields.size()) {
            for (gc_node_ref_t field : armPlan.fields[i]) {
                addBranchRoot(field);
            }
        }
        for (const std::shared_ptr<InnerLoopCut> &loop : arm.loops) {
            const LoopCut &cut = *loop->cut;
            for (const LoopState &state : cut.states) {
                addBranchRoot(state.initialValue);
            }
            if (cut.elementPort != rt::kInvalidNodeRef &&
                cut.valueIterable != rt::kInvalidNodeRef) {
                addBranchRoot(cut.valueIterable);
            }
            for (const Residual &outside : cut.outside) {
                if (!outside.afterLoop) {
                    addBranchRoot(outside.node);
                }
            }
        }
    }
    for (gc_node_ref_t outside : armPlan.outside) {
        addBranchRoot(outside);
    }
    // The residuals the outer loops' tangent chains put in the cut: a call whose linear half
    // crosses is a call this forward half copies, and a branch that crosses as an enum has what its
    // arms read copied, so their roots join the walk the arms' roots already are.
    for (const Residual &one : cuts) {
        if (one.node != rt::kInvalidNodeRef && (one.linearHalf || one.branch)) {
            addBranchRoot(one.node);
        }
    }
    // The callee cuts this branch's forward half needs, rooted at those nodes; the programs they
    // stand on are adopted below so a call this forward half writes resolves at run time.
    std::unordered_map<GraphId, CutMember> armCalleeCuts;
    std::vector<rt::ProgramHold> nestedPrograms;
    if (auto refusal = collectCalleeCuts(
            context,
            closureValue,
            program,
            function,
            forwardId,
            branchHalves.forward->exitType(),
            branchHalves.forward,
            branchRoots,
            "branch",
            os,
            armCalleeCuts,
            nestedPrograms)) {
        return std::move(*refusal);
    }
    {
        // The forward half: the value parameters in, (the value the arm yields, the residuals) out.
        auto &draft = group.transaction(forwardId).edit();
        draft.setFuncType(branchHalves.forward);
        Half forward(draft, function, program, false, nullptr, nullptr, &armCalleeCuts);
        // The condition of the branch may itself be a branch (a `||` is one) that no half before it
        // has made a residual of: the forward half builds it as it builds any branch it meets.
        forward.branchHook = forwardBranchHook(draft, forward, function, program);
        if (!addWithPorts(forward, function->view())) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (a `with` parameter of the source has no type)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return built;
        }
        if (!addCapturePorts(forward, function)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (the closure of the source does not name its captured values)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return built;
        }
        const size_t valueCount = sourcePorts.size() / 2;
        for (size_t i = 0; i < valueCount; ++i) {
            Type *type               = sourceValueTypeAt(function->funcType(), i);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            forward.portOf[i] = port;
        }
        // The loops the straight body runs before the branch are built here: their values and
        // projections are what the condition and the arms read, and their tapes join the closure.
        if (!buildOuterLoopsForward(outerLoops, draft, forward, built, function, loopTapeValues)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        // Everything that crosses the cut is made *before* the branch is built, in the region the
        // branch
        // stands in. A residual the walk projects while an arm is open would be created inside that
        // arm's region and then reused by the other arm -- a node of two arms, which the branch-arm
        // invariant refuses (`it would run only when ...`). So the residuals are projected here, in
        // region 0.
        for (const Residual &one : cuts) {
            if (one.node == rt::kInvalidNodeRef) {
                continue;
            }
            if (!forward.copyHalf(one.node, built)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Forward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                                .atConstruct(built.stop.construct));
                return built;
            }
        }
        gc_node_ref_t join       = rt::kInvalidNodeRef;
        gc_node_ref_t planEnum   = rt::kInvalidNodeRef;
        const auto forwardBranch = [&]() -> bool {
            gc_node_ref_t joined = rt::kInvalidNodeRef;
            if (!buildForwardBranch(draft, forward, armPlan, built, joined, planEnum)) {
                return false;
            }
            join = draft.addMemberReadNode(valueType, 0);
            draft.setNormInputs(join, std::span<const gc_node_ref_t>(&joined, 1));
            return true;
        };
        if (!forwardBranch()) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        std::vector<gc_node_ref_t> residualMembers;
        residualMembers.reserve(cuts.size());
        for (const Residual &one : cuts) {
            if (one.node == rt::kInvalidNodeRef) {
                const auto tapeAt =
                    std::find(loopTapeAt.begin(), loopTapeAt.end(), residualMembers.size());
                const size_t tapeIndex = tapeAt == loopTapeAt.end()
                                             ? loopTapeAt.size()
                                             : static_cast<size_t>(tapeAt - loopTapeAt.begin());
                if (tapeIndex >= loopTapeValues.size()) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Residual)
                       << " (a loop tape the cut carries was not made by the forward half)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                    return built;
                }
                residualMembers.push_back(loopTapeValues[tapeIndex]);
                continue;
            }
            if (one.linearHalf) {
                const gc_node_ref_t call = one.node < function->nodeCount()
                                               ? forward.copyOf[one.node]
                                               : rt::kInvalidNodeRef;
                if (call == rt::kInvalidNodeRef) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Residual)
                       << " (the forward half does not make the call whose linear half "
                          "the cut carries)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                    return built;
                }
                const gc_node_ref_t lin = draft.addMemberReadNode(one.type, 1, 0);
                draft.setNormInputs(lin, std::span<const gc_node_ref_t>(&call, 1));
                residualMembers.push_back(lin);
                continue;
            }
            gc_node_ref_t value = forward.copyOf[one.node];
            if (one.branch) {
                const auto made = forward.branchEnum.find(one.node);
                value = made != forward.branchEnum.end() ? made->second : rt::kInvalidNodeRef;
            }
            if (value == rt::kInvalidNodeRef && one.parameter != Residual::kNotAParameter) {
                // A value parameter the arms did not happen to read still crosses: the half's port
                // for it is the value itself, which is what a residual is for this kind of member.
                const size_t index = one.parameter;
                if (index < forward.portOf.size()) {
                    value = forward.portOf[index];
                }
            }
            if (value == rt::kInvalidNodeRef) {
                // A carried `with` value or capture crosses by the forward half's port for it,
                // the same fallback the straight-line cut makes for its residual members.
                const auto with = forward.withPortOf.find(one.node);
                if (with != forward.withPortOf.end()) {
                    value = with->second;
                } else {
                    const auto captured = forward.capturePortOf.find(one.node);
                    if (captured != forward.capturePortOf.end()) {
                        value = captured->second;
                    }
                }
            }
            if (value == rt::kInvalidNodeRef) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Residual)
                   << " (the forward half does not compute a value the cut carries)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                return built;
            }
            residualMembers.push_back(value);
        }
        residualMembers.push_back(planEnum);
        // `lin` for a branch body: the same closure the straight-line tier builds, closed over the
        // values the cut carries -- the condition among them (design 4.2), which is what lets the
        // backward half pick the arm by the value the forward half picked it by.
        const gc_node_ref_t linValue = buildLinearClosure(
            draft,
            program,
            backwardId,
            branchHalves.closure,
            branchHalves.backward,
            std::span<const gc_node_ref_t>(residualMembers.data(), residualMembers.size()));
        const std::array<gc_node_ref_t, 2> exitHalves{join, linValue};
        const gc_node_ref_t out = fillTuple(
            draft,
            branchHalves.forward->exitType(),
            std::span<const gc_node_ref_t>(exitHalves.data(), exitHalves.size()));
        draft.setExitNode(out);
        draft.setOutputNode(out);
        draft.setReturnNode(out, rt::GCReturnKind::Self);
    }
    {
        // The backward half: the seeds in -- the residuals arrive by its closure ports -- and the
        // tangent the picked arm yields out.
        auto &draft = group.transaction(backwardId).edit();
        draft.setFuncType(branchHalves.backward);
        Half backward(draft, function, program, true, &cuts, &residualIndexOf);
        addResidualCaptures(draft, cuts, backward);
        // A branch nested in an arm is read through the enum its own field carries.
        backward.branchHook = backwardBranchHook(
            draft,
            backward,
            function,
            program,
            nullptr,
            [&](gc_node_ref_t join, SplitGraph &refusal) -> gc_node_ref_t {
                if (const auto nested = backward.branchEnum.find(join);
                    nested != backward.branchEnum.end()) {
                    return nested->second;
                }
                const auto at = branchResidualAt.find(join);
                if (at == branchResidualAt.end()) {
                    return rt::kInvalidNodeRef;
                }
                return backward.projectResidual(at->second, refusal);
            });
        {
            const gc_node_ref_t enumPort = draft.addPortNode(
                armPlan.residualType,
                draft.allocateRuntimeSlot(armPlan.residualType));
            draft.appendClosureNode(enumPort);
            backward.closurePorts.push_back(enumPort);
        }
        // The backward half's closure ports are complete now (the residuals, then the branch's
        // enum): the ports are the closure the half carries (`GraphDraft::closureType`), the same
        // list and order the value the operator makes for the half carries.
        // Which parameters take a port is **read, not decided here**: `portParametersOf`
        // (`transpose/signature.h`) is the one place the rule is written, and the half's type --
        // the same `tangentParams` `splitHalvesWith` wrote for every split half -- is the list it
        // is asked about. The loop walks the lifted table from its middle, so its index is a index;
        // `i - half` only names the parameter the rule is asked about, and it is always in range
        // because the lifted table states a value slot and a tangent slot per parameter.
        const std::vector<size_t> backwardPorts = portParametersOf(branchHalves.backward);
        const size_t half                       = sourcePorts.size() / 2;
        std::vector<char> takesBackwardPort(branchHalves.backward->normTypesCount(), 0);
        for (size_t parameter : backwardPorts) {
            if (parameter < takesBackwardPort.size()) {
                takesBackwardPort[parameter] = 1;
            }
        }
        for (size_t i = half; i < sourcePorts.size(); ++i) {
            if (takesBackwardPort[i - half] == 0) {
                // A () slot is an answer this half gives, never an argument it takes.
                continue;
            }
            Type *type               = function->funcType()->normTypeAt(i);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            backward.portOf[i] = port;
        }
        // The loops' backward halves run before the branch's own tangent, each reading its tape
        // from the closure and seeding the tangent projections the arms may read.
        if (!buildOuterLoopsBackward(outerLoops, loopTapeAt, draft, backward, built, function)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Backward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        // The residuals, projected in region 0 for the same reason as the forward half: an accessor
        // made inside an arm would belong to that arm and be reused by the other one.
        for (const Residual &one : cuts) {
            if (one.branch || one.linearHalf || one.node == rt::kInvalidNodeRef) {
                continue;
            }
            if (!backward.copyHalf(one.node, built)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Backward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                                .atConstruct(built.stop.construct));
                return built;
            }
        }
        gc_node_ref_t join        = rt::kInvalidNodeRef;
        const auto backwardBranch = [&]() -> bool {
            return buildBackwardBranch(
                draft,
                backward,
                armPlan,
                backward.closurePorts.back(),
                built,
                join);
        };
        if (!backwardBranch()) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Backward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        draft.setExitNode(join);
        draft.setOutputNode(join);
        draft.setReturnNode(join, rt::GCReturnKind::Self);
    }
    // The graphs of the direct callee cuts join this build's program, so the calls this forward
    // half wrote resolve at run time; whatever those programs took travels with them.
    for (const rt::ProgramHold &nested : nestedPrograms) {
        if (nested) {
            group.adopt(*nested);
        }
    }
    group.encode();
    const auto *forwardMade  = group.encoded(forwardId);
    const auto *backwardMade = group.encoded(backwardId);
    built.residuals          = cuts.size() + 1;
    os << "REINTERP split function=" << function->name() << " forward=" << rt::toValue(forwardId)
       << " backward=" << rt::toValue(backwardId) << " type="
       << (forwardMade != nullptr && forwardMade->funcType() != nullptr
               ? forwardMade->funcType()->toString()
               : std::string("-"))
       << " residuals=" << built.residuals << " arms=" << arms.size();
    if (camel::core::tag::declaresRecompute(*function)) {
        os << " recompute=1";
    }
    os << '\n';
    for (const LoopCut &cut : outerLoops.cuts) {
        size_t takenAfterTheLoop = 0;
        for (const Residual &one : cut.outside) {
            takenAfterTheLoop += one.afterLoop ? 1 : 0;
        }
        // The branch cut folds the loop cut into the branch's own halves; its trace still names
        // the loop's own residuals, tape, invariants and states, so the cut stays readable as the
        // loop cut it is. Values taken after the loop belong to the branch's residuals, not this
        // loop's count.
        os << "REINTERP split function=" << function->name() << " embedded=1 type="
           << (forwardMade != nullptr && forwardMade->funcType() != nullptr
                   ? forwardMade->funcType()->toString()
                   : std::string("-"))
           << " residuals=" << (cut.outside.size() - takenAfterTheLoop + 1)
           << " loop=1 tape=" << cut.tape.size()
           << " invariants=" << (cut.outside.size() - takenAfterTheLoop);
        if (takenAfterTheLoop != 0) {
            os << " after=" << takenAfterTheLoop;
        }
        if (camel::core::tag::declaresRecompute(*function)) {
            os << " recompute=1";
        }
        os << " kind=" << camel::core::loopKindName(cut.body.kind)
           << " states=" << cut.states.size() << " tangents=" << cut.paired.size() << '\n';
    }
    built.program        = rt::ProgramHold(*context, group.program());
    built.forward  = const_cast<rt::GCGraph *>(forwardMade);
    built.backward = const_cast<rt::GCGraph *>(backwardMade);
    built.nestedPrograms = std::move(nestedPrograms);
    return built;
}
/// Which shape a lifted graph's exit has. Asked once, so that the cut has one entry and four cells
/// instead of a chain of tests: the exit is the pair itself (a straight-line body), a branch value
/// a branch names (the condition picks an arm), a branch value no branch names (a loop), or
/// something that is not the pair at all. The three that can be cut are cells of the same entry
/// because the cut that will handle them is one traversal over regions and a shape that is
/// refused is a cell too, so that its refusal stays named instead of becoming a fall-through.
enum class ExitShape { Straight, Branch, Loop, NotAPair };

/// One half of a lifted exit, read back to the LOOP cell it comes from: the loop, and every node on
/// the chain that reads the cell's value directly. `ok` is false when the half reads no loop, reads
/// two, or reaches one other than through a `TupleIndex` of it.
///
/// What a chain reads of the cell is classified afterwards (`classifyLoopReads`), once the states
/// the loop carries are known: a one-state loop's value is the state's pair, so a node reads it
/// through component 0 or 1; a loop with several states has a tuple for its value, so a node reads
/// the member of a state first and, for a state that is a pair, one half of that member.

/// The loop a half of the exit comes from. The walk follows the ordinary data edges and stops at a
/// LOOP node; every node on the way is a node the half copies above the loop, so a value the chain
/// reads from somewhere else (a parameter, another loop) is left to the copy to answer or refuse.
LoopReach loopBehindExit(const rt::GCGraph *function, gc_node_ref_t root) {
    LoopReach reach;
    if (function == nullptr || root >= function->nodeCount() || function->node(root) == nullptr) {
        return reach;
    }
    std::vector<char> seen(static_cast<size_t>(function->nodeCount()), 0);
    std::vector<gc_node_ref_t> stack{root};
    while (!stack.empty()) {
        const gc_node_ref_t ref = stack.back();
        stack.pop_back();
        if (ref >= function->nodeCount() || function->node(ref) == nullptr) {
            continue;
        }
        if (seen[ref] != 0) {
            continue;
        }
        seen[ref]              = 1;
        const rt::GCNode *node = function->node(ref);
        if (node->kind == rt::GCNodeKind::Loop) {
            if (reach.loop != rt::kInvalidNodeRef && reach.loop != ref) {
                return LoopReach{}; // two loops: the chain is not a projection of one cell
            }
            reach.loop = ref;
            continue;
        }
        reach.visited.push_back(ref);
        // Any node reading the loop must be a member read of it: a node holding the cell's value
        // whole is one no half can be handed (`split` hands the components, not the cell).
        const std::vector<gc_node_ref_t> inputs = dataInputsOf(function->view(), ref);
        for (gc_node_ref_t input : inputs) {
            const rt::GCNode *source =
                input < function->nodeCount() ? function->node(input) : nullptr;
            if (source != nullptr && source->kind == rt::GCNodeKind::Loop) {
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
                    return LoopReach{};
                }
            }
        }
        for (gc_node_ref_t input : inputs) {
            if (input < function->nodeCount() && seen[input] == 0) {
                stack.push_back(input);
            }
        }
    }
    reach.ok = reach.loop != rt::kInvalidNodeRef;
    return reach;
}

/// What each node of a chain reads of the loop, as the half of a state: appended to `reads`. False
/// when a node reads something the cut cannot hand a half -- the pair of a state whole, a member
/// that does not exist -- or the chain reads nothing of the cell at all.
bool classifyLoopReads(
    const rt::GCGraph *function, const LoopReach &reach, const LoopCut &cut,
    std::vector<LoopProjection> &reads) {
    const size_t stateCount = cut.states.size();
    // The members of a state that is a pair, when the loop has several states: one node per
    // `TupleIndex j` of the loop. They are never seeded (every reader of one reads a half of it),
    // so a node that reads one any other way is the whole pair read, which is refused.
    std::unordered_map<gc_node_ref_t, size_t> memberOf;
    // A terminal record's first member is the terminal tuple itself: the state pairs for a loop
    // with several states, or the one state's pair. The second is the count of the rounds.
    std::unordered_set<gc_node_ref_t> terminalTupleReads;
    for (gc_node_ref_t ref : reach.visited) {
        for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
            if (input != reach.loop) {
                continue;
            }
            const std::optional<MemberRead> read = memberReadOf(*function, ref);
            if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex) {
                return false;
            }
            if (cut.terminalRecord) {
                if (read->place == 1) {
                    reads.push_back(LoopProjection{ref, 0, false, -1, true});
                    continue;
                }
                if (read->place != 0) {
                    return false;
                }
                if (stateCount == 1) {
                    if (cut.states[0].paired) {
                        memberOf.emplace(ref, 0);
                    } else {
                        reads.push_back(LoopProjection{ref, 0, false});
                    }
                } else {
                    terminalTupleReads.insert(ref);
                }
                continue;
            }
            if (cut.collected > 0) {
                // The loop's value is the states, the arrays of what it collected, and the arrays
                // of those values' tangents: a read of a state is a read of its member (and, for a
                // pair, of one half of it, below), a read of an array is one of the two kinds of
                // slot.
                const size_t at = read->place;
                if (at < stateCount) {
                    if (!cut.states[at].paired) {
                        reads.push_back(LoopProjection{ref, at, false});
                    } else {
                        memberOf.emplace(ref, at);
                    }
                } else if (at < stateCount + cut.collected) {
                    reads.push_back(
                        LoopProjection{ref, 0, false, static_cast<int>(at - stateCount)});
                } else if (at < stateCount + 2 * cut.collected) {
                    reads.push_back(
                        LoopProjection{
                            ref,
                            0,
                            true,
                            static_cast<int>(at - stateCount - cut.collected)});
                } else {
                    return false;
                }
            } else if (stateCount == 1) {
                if (!cut.states[0].paired || read->place > 1) {
                    return false;
                }
                reads.push_back(LoopProjection{ref, 0, read->place == 1});
            } else if (read->place >= stateCount) {
                return false;
            } else if (!cut.states[read->place].paired) {
                reads.push_back(LoopProjection{ref, read->place, false});
            } else {
                memberOf.emplace(ref, read->place);
            }
        }
    }
    if (cut.terminalRecord && !terminalTupleReads.empty()) {
        for (gc_node_ref_t ref : reach.visited) {
            for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
                if (!terminalTupleReads.contains(input)) {
                    continue;
                }
                const std::optional<MemberRead> read = memberReadOf(*function, ref);
                if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex ||
                    read->place >= stateCount) {
                    return false;
                }
                if (cut.states[read->place].paired) {
                    memberOf.emplace(ref, read->place);
                } else {
                    reads.push_back(LoopProjection{ref, read->place, false});
                }
            }
        }
    }
    for (gc_node_ref_t ref : reach.visited) {
        for (gc_node_ref_t input : dataInputsOf(function->view(), ref)) {
            const auto member = memberOf.find(input);
            if (member == memberOf.end()) {
                continue;
            }
            const std::optional<MemberRead> read = memberReadOf(*function, ref);
            if (!read.has_value() || read->kind != rt::MemberKind::TupleIndex || read->place > 1) {
                return false;
            }
            reads.push_back(LoopProjection{ref, member->second, read->place == 1});
        }
    }
    return !reads.empty();
}

ExitShape exitShapeOf(const rt::GCGraph *function, gc_node_ref_t exit, LoopCut &cut) {
    const rt::GCNode *node = function->node(exit);
    if (node == nullptr) {
        return ExitShape::NotAPair;
    }
    if (nodeOperatorOf(*function, exit) == NodeOperator::Fill) {
        const auto fill = fillPayloadOf(*function, exit);
        if (fill && fill->fillKind == rt::GCFillKind::Tuple && fill->size() == 2) {
            // The pair may be the loop cell itself pair of components, read through a chain above
            // the cell: `jvp` gives a loop the pair type, and a program that reads *into* the
            // loop's value
            // (`g(s) = (loop x = s ...)[0]`) answers the pair by projecting one component on each
            // side. The cut then enters the loop through its cell all the same -- the cell is one
            // node inside the chain the exit reads, not the exit -- and the two chains are what
            // each half computes after the loop. For example
            // (`vjp_loop.rounds_are_undone_in_reverse`): exit 37 = fill[36, 30, 31], 30 =
            // idx_arr(26, 29), 26 = tuple-index 0 of loop 25.
            const std::vector<gc_node_ref_t> halves     = fill->values;
            const LoopReach value                       = loopBehindExit(function, halves[0]);
            const LoopReach tangent                     = loopBehindExit(function, halves[1]);
            if (!value.ok) {
                return ExitShape::Straight;
            }
            const rt::GCNode *valueLoopNode = function->node(value.loop);
            const bool terminalLoop = valueLoopNode != nullptr && valueLoopNode->isTerminalRecord();
            if (!tangent.ok && !terminalLoop) {
                return ExitShape::Straight;
            }
            if (tangent.ok && value.loop != tangent.loop) {
                return ExitShape::Straight;
            }
            std::string why;
            if (!readLoopStates(function, value.loop, cut, why)) {
                return ExitShape::Straight;
            }
            std::vector<LoopProjection> valueReads;
            std::vector<LoopProjection> tangentReads;
            if (!classifyLoopReads(function, value, cut, valueReads) ||
                (tangent.ok && !classifyLoopReads(function, tangent, cut, tangentReads))) {
                return ExitShape::Straight;
            }
            // What each chain must answer: the value chain the cell's value and nothing of its
            // tangent, the tangent chain the cell's tangent. A value-side read *on the tangent
            // chain* is allowed and is not the tangent half answering the value: it is a value
            // computed from the loop's result (the length `jvp_idx_arr` states), which crosses the
            // cut as a residual taken after the loop. The converse is not: a value
            // that read the tangent would need a tangent the forward half does not have.
            const auto readsTangent = [](const std::vector<LoopProjection> &reads) {
                return std::any_of(reads.begin(), reads.end(), [](const LoopProjection &one) {
                    return one.tangent;
                });
            };
            const bool valueIsTheValue     = !readsTangent(valueReads);
            const bool tangentIsTheTangent = !tangent.ok || readsTangent(tangentReads);
            if (valueIsTheValue && tangentIsTheTangent) {
                cut.loop            = value.loop;
                cut.exitValueRoot   = halves[0];
                cut.exitTangentRoot = halves[1];
                // Every value read either chain makes: the forward half seeds them all with the
                // state's value, because a residual taken after the loop may read one of them. The
                // tangent reads are the tangent chain's alone: the backward half seeds those with
                // its own tangent state, and a value read seeded there would carry the wrong value.
                const auto remember = [&cut](const std::vector<LoopProjection> &reads) {
                    for (const LoopProjection &one : reads) {
                        const bool known = std::any_of(
                            cut.projections.begin(),
                            cut.projections.end(),
                            [&one](const LoopProjection &held) { return held.node == one.node; });
                        if (!known) {
                            cut.projections.push_back(one);
                        }
                    }
                };
                cut.projections.clear();
                cut.valueProjections.clear();
                remember(valueReads);
                remember(tangentReads);
                for (const LoopProjection &one : cut.projections) {
                    if (!one.tangent) {
                        cut.valueProjections.push_back(one.node);
                    }
                }
                std::sort(cut.valueProjections.begin(), cut.valueProjections.end());
                return ExitShape::Loop;
            }
            return ExitShape::Straight;
        }
    }
    if (node->kind == rt::GCNodeKind::Loop) {
        // A loop answers with its own value: `jvp` gives the LOOP node the pair type, so the exit
        // of `jvp(loop body)` is the loop itself and its two components *are* the pair. There is a
        // pair to cut in that graph all the same -- it is the node's value, not a tuple fill beside
        // it.
        if (function->funcType() != nullptr &&
            node->dataType() == function->funcType()->exitType()) {
            cut.loop = exit;
            return ExitShape::Loop;
        }
        return ExitShape::NotAPair;
    }
    if (!function->view().isBranchValue(exit) || function->funcType() == nullptr ||
        node->dataType() != function->funcType()->exitType()) {
        return ExitShape::NotAPair;
    }
    if (branchConditionOf(function, exit) != rt::kInvalidNodeRef) {
        return ExitShape::Branch;
    }
    cut.loop = exit;
    return ExitShape::Loop;
}

bool answersAPair(const rt::GCGraph *callee, std::string *why, bool acceptLiftedCallExit) {
    const auto fail = [why](std::string reason) {
        if (why != nullptr) {
            *why = std::move(reason);
        }
        return false;
    };
    if (callee == nullptr) {
        return fail("there is no callee graph to ask");
    }
    if (callee->funcType() == nullptr) {
        return fail("the callee has no function type, so its parameters cannot be counted");
    }
    // The signature side, first: it costs no walk, and a graph that is not a pair by its parameters
    // cannot be one by its exit either (the halves are what the pair answer is written in).
    const SplitHalves halves = splitHalvesWith(callee->funcType(), nullptr);
    if (halves.forward == nullptr || halves.backward == nullptr) {
        return fail(halves.why);
    }
    // The graph side: the exit is the pair itself -- a two-member tuple fill, a loop whose value is
    // the pair, or the branch value a branch answers with. `exitShapeOf` is the one reader of that
    // question, so this asks it rather than restating its conditions.
    LoopCut cut;
    const gc_node_ref_t exit = ungated(callee, callee->exitNodeRef());
    // A lifted callee whose exit is a call's result answers the pair by its signature, and the
    // member read and tangent read of a lifted answer take the pair from the call's result. Its
    // own cut, however, cannot be built -- the cut takes its two halves from an exit that is the
    // pair itself -- and its forward half does not answer the pair. `acceptLiftedCallExit` is true
    // for the readers that read a member of the answer, and false where the question is the
    // cut's: whether this call is a pair call of the cut (`pairCalleesOnValueChainFrom`, the copy
    // of the call, the slicing of its inputs).
    if (exitShapeOf(callee, exit, cut) == ExitShape::NotAPair &&
        !(acceptLiftedCallExit && callee->funcType()->isInstanceOfTypeFunction("Jvp"))) {
        return fail(
            "its exit is not the pair (value, tangent): it is neither a two-member tuple fill, "
            "nor a loop whose value is the pair, nor the Join a branch answers with");
    }
    return true;
}

/// The `with` parameters of the source, as ports of one half. A `with` parameter is a value the
/// caller supplies at the call; the lifted body reads it through a `with` port, and a half that did
/// not list such a port would refuse that read with "the port is not a parameter of the graph".
/// So each half that declares the list also declares these ports, in the declaration's order and of
/// the declared type -- the same list `jvpSignature` writes for the lifted graph, minus nothing: a
/// `with` value is not a component of a pair, so it is not halved.
///
/// Only the forward half declares it. The backward half reads a `with`
/// value it needs out of `lin`'s closure, where `residualsOf` put it as a residual, so it has no
/// port of its own to give it and no list to state; `lin` being an ordinary function of the
/// tangents is what keeps the pullback's type free of the `with` list.
bool addWithPorts(Half &half, const camel::graph::GraphView &view) {
    const FunctionType *type = view.funcType();
    if (type == nullptr) {
        return true;
    }
    const size_t withCount = type->withTypesCount();
    // A vector, not a span: the face answers a port list it builds, so the list has to be held here
    // for as long as it is read (the frozen graph's `withPorts` was a span of its own table).
    const std::vector<gc_node_ref_t> sourceWith = view.ports(camel::graph::PortGroup::Context);
    if (withCount == 0 && sourceWith.empty()) {
        return true;
    }
    for (size_t i = 0; i < withCount && i < sourceWith.size(); ++i) {
        Type *withType = type->withTypeAt(i);
        if (withType == nullptr) {
            return false;
        }
        if (type->withIsVarAt(i)) {
            if (Type *value = camel::core::type::valueTypeOf(withType)) {
                withType = value;
            }
        }
        const gc_node_ref_t port =
            half.draft.addPortNode(withType, half.draft.allocateRuntimeSlot(withType));
        half.draft.appendWithPort(port);
        half.withPortOf[sourceWith[i]] = port;
    }
    // The variables the body captured and its callers hand over as `with` arguments stand after the
    // declared ones, at the type the source's port has.
    for (size_t i = withCount; i < sourceWith.size(); ++i) {
        Type *captureType = const_cast<Type *>(view.typeOf(sourceWith[i]));
        if (captureType == nullptr) {
            return false;
        }
        const gc_node_ref_t port =
            half.draft.addPortNode(captureType, half.draft.allocateRuntimeSlot(captureType));
        half.draft.appendWithPort(port);
        half.withPortOf[sourceWith[i]] = port;
    }
    // A graph tells a port past the declared ones (a capture) from a declared one by its capture
    // names: the effect check reads a write through such a port as a capture's, which the type's
    // clause covers, and not as a declared `with` port's.
    if (sourceWith.size() > withCount) {
        half.draft.setCaptureNames(half.source->captureNames());
    }
    return true;
}

/// The values the source **captured** where it was written, as closure ports of one half. A capture
/// is a port of the source graph (`GCGraph::closureNodes`) that is neither a parameter nor a `with`
/// parameter: the lifted body reads it, and a half that declared no port for it would refuse that
/// read with "the port is not a parameter of the graph" -- which is what the tensor-`with` shape
/// did before this function handled captures (for example `vjp((ww) => dot<ww>(x))(w)`, where `x`
/// is a capture of the lambda and `w` is `dot`'s `with` parameter; the cut of `jvp_of_dot` was fine
/// and the cut of the lambda was refused).
///
/// The half declares them in the source's order and takes the source's closure type, which is the
/// layout the operator hands over: `splitKernel` creates the forward function value with `f`'s own
/// tuple and copies every slot into it, so the ports this declares read the caller's values and the
/// call site fills them the way it always filled a closure. That is the shape for a
/// closure port (forwarded into the member's own port, filled by the call site as usual), and it is
/// the same thing the `with` list does one road up -- the difference is only where the value
/// travels: a `with` value is an argument of the call, a capture is a member of the function value.
///
/// Only the forward half declares them, for the reason `addWithPorts` gives: what the backward half
/// reads is a residual, and a capture is one (`residualsOf`), so it arrives in `lin`'s closure.
/// Declaring every capture, and not only the ones some walk reached, is what keeps this side's
/// closure type the source's: a half that declared a subset would index a tuple it does not hold.
///
/// A closure layer's cut is the cut of the layer's own graph with the lifted code inlined into it
/// (`inlineLayerGraph`), so the closure a half declares is the layer's own: every port is a capture
/// of the graph the cut reads, and the captures the lifted code reads are the inlined graph's
/// closure ports -- the layer's, or the lifts of its function captures (`transforms:jvp`) the
/// inlined body makes for itself.
/// Whether the captures of the lifted signature `signature` move: the captures bit of the label
/// `liftSignature` wrote (`Jvp<F, m>`, `kCapturesMoveLabel`). The label is the one fact a reader of
/// a moved closure asks — whether its closure is `(values, directions)` and its lifted form is the
/// source's shape — and nothing is inferred from the shape of its exit or of its closure.
bool capturesMoveOf(const FunctionType *signature) {
    if (signature == nullptr || !signature->isInstanceOfTypeFunction("Jvp")) {
        return false;
    }
    const auto &label = signature->nominalValueArguments();
    return !label.empty() && label.front().isInt() &&
           (label.front().number & kCapturesMoveLabel) != 0;
}

/// The direction types of a lifted closure laid out as `(values, directions)`, in that order, or
/// empty when the closure is not a moved one. The captures bit of the label says the captures
/// move; the closure then halves into the values it closes over and the directions its backward
/// half takes (`liftedCaptureLayoutOf`).
std::vector<Type *> pairedCaptureDirectionsOf(const rt::GCGraph *function) {
    std::vector<Type *> directions;
    if (function == nullptr || !capturesMoveOf(function->funcType())) {
        return directions;
    }
    const std::span<const gc_node_ref_t> captures = function->closureNodes();
    if (captures.empty() || captures.size() % 2 != 0) {
        return directions;
    }
    const size_t half = captures.size() / 2;
    directions.reserve(half);
    for (size_t i = 0; i < half; ++i) {
        const rt::GCNode *const directionNode = function->node(captures[half + i]);
        Type *const directionType = directionNode != nullptr ? directionNode->dataType() : nullptr;
        if (directionType == nullptr) {
            directions.clear();
            return directions;
        }
        directions.push_back(directionType);
    }
    return directions;
}

LaterInput laterInputOf(const rt::GCGraph &function, gc_node_ref_t ref, size_t *at) {
    if (ref == rt::kInvalidNodeRef || function.node(ref) == nullptr) {
        return LaterInput::None;
    }
    const std::span<const gc_node_ref_t> captures = function.closureNodes();
    const std::vector<Type *> directions          = pairedCaptureDirectionsOf(&function);
    size_t captureAt                              = captures.size();
    for (size_t i = 0; i < captures.size(); ++i) {
        if (captures[i] == ref) {
            captureAt = i;
            break;
        }
    }
    // A moved closure's direction half: the second half of the paired `(values, directions)`
    // layout. A regrouped closure code (`closureCodeAsParams`) closes over directions alone, and
    // its captures are ordinary tangent ports; either way the node is a closure node and one the
    // forward half cannot take.
    if (captureAt < captures.size() && !directions.empty() && captureAt >= captures.size() / 2) {
        if (at != nullptr) {
            *at = captureAt - captures.size() / 2;
        }
        return LaterInput::CaptureDirection;
    }
    const std::span<const gc_node_ref_t> ports = function.normPorts();
    const size_t half                          = ports.size() / 2;
    for (size_t i = half; i < ports.size(); ++i) {
        if (ports[i] != ref) {
            continue;
        }
        if (captureAt < captures.size()) {
            if (at != nullptr) {
                *at = captureAt;
            }
            return LaterInput::CaptureDirection;
        }
        if (at != nullptr) {
            *at = i - half;
        }
        return LaterInput::ParameterTangent;
    }
    return LaterInput::None;
}

std::vector<size_t> forwardClosureIndexesOf(const rt::GCGraph &function) {
    std::vector<size_t> carried;
    const std::span<const gc_node_ref_t> captures = function.closureNodes();
    for (size_t at = 0; at < captures.size(); ++at) {
        if (laterInputOf(function, captures[at]) == LaterInput::None) {
            carried.push_back(at);
        }
    }
    return carried;
}

std::vector<bool> &splitCutExternalStack() {
    static thread_local std::vector<bool> stack;
    return stack;
}

CutDirections cutDirectionsOf(const rt::GCGraph &function, bool externalCut) {
    CutDirections directions;
    directions.inClosure                          = externalCut;
    const std::span<const gc_node_ref_t> captures = function.closureNodes();
    if (captures.empty()) {
        return directions;
    }
    if (externalCut) {
        // The external cut of a value whose closure a lift laid out as `(values, directions)`:
        // every direction closes `lin` after the residuals, and the forward half carries it as a
        // capture port beside the values. Any other closure carries no directions this cut knows.
        const std::vector<Type *> paired = pairedCaptureDirectionsOf(&function);
        if (paired.empty()) {
            return directions;
        }
        const size_t values = captures.size() / 2;
        for (size_t at = 0; at < paired.size(); ++at) {
            const gc_node_ref_t node = captures[values + at];
            directions.types.push_back(paired[at]);
            directions.nodes.push_back(node);
            directions.forwardNodes.push_back(node);
        }
        return directions;
    }
    // The internal cut: the direction of a moved closure's capture is a later input of the cut
    // that is being made: the backward half takes it as a parameter after the
    // tangents, and the caller's backward half supplies it. A direction that is already one of
    // this function's norm tangent ports is the tangent of that capture and needs no extra
    // parameter -- it is already there. `forwardNodes` stays empty: the forward half reads none.
    const std::span<const gc_node_ref_t> ports = function.normPorts();
    for (gc_node_ref_t capture : captures) {
        if (laterInputOf(function, capture) != LaterInput::CaptureDirection) {
            continue;
        }
        if (std::find(ports.begin(), ports.end(), capture) != ports.end()) {
            continue;
        }
        const rt::GCNode *node = function.node(capture);
        directions.types.push_back(
            node != nullptr ? const_cast<Type *>(node->dataType()) : nullptr);
        directions.nodes.push_back(capture);
    }
    return directions;
}

bool addCapturePorts(Half &half, const rt::GCGraph *function) {
    if (function == nullptr) {
        return true;
    }
    const std::span<const gc_node_ref_t> captures = function->closureNodes();
    if (captures.empty()) {
        return true;
    }
    // An **internal** cut's forward half closes over the captures' **values**: a closure laid out
    // by a move is `(values, directions)`, and the direction half is an input the source has only
    // after the cut (`laterInputOf`), so it takes no port here. A closure of any other layout stays
    // whole. An **external** cut closes over every capture: the directions are values the call
    // already holds, and the forward half hands them to `lin` as closure ports like the residuals
    // A capture's type is on the source's port node, and the half declares one port of
    // that type per capture it closes over, in the same order: the ports are the closure the half
    // carries (`GraphDraft::closureType`), and the operator that hands the half out reads the same
    // list (`splitKernel`, `forwardClosureIndexesOf`).
    const std::vector<size_t> carried =
        splitCutIsExternal() ? std::vector<size_t>{} : forwardClosureIndexesOf(*function);
    const std::span<const camel::core::SymId> sourceNames = function->captureNames();
    std::vector<camel::core::SymId> names;
    for (size_t at = 0; at < captures.size(); ++at) {
        if (!splitCutIsExternal() &&
            std::find(carried.begin(), carried.end(), at) == carried.end()) {
            continue;
        }
        gc_node_ref_t original = captures[at];
        const rt::GCNode *node = function->node(original);
        Type *captureType      = node != nullptr ? node->dataType() : nullptr;
        if (captureType == nullptr) {
            return false;
        }
        const gc_node_ref_t port =
            half.draft.addPortNode(captureType, half.draft.allocateRuntimeSlot(captureType));
        half.draft.appendClosureNode(port);
        half.capturePortOf[original] = port;
        if (at < sourceNames.size()) {
            names.push_back(sourceNames[at]);
        }
    }
    // A half's closure ports stand for the source's captures in the same order, and they keep the
    // names the source gave them: a later lift that refuses one of them names it by that name
    // (`guard_capture_closure`: `g`), not by its port number. An internal cut that left a capture
    // out keeps the table in step with the ports it did carry.
    if (!names.empty()) {
        half.draft.setCaptureNames(names);
    }
    return true;
}

/// The branch named by what a renumbering cannot move. A node ref is a creation-order number: a
/// build that creates its branch value and Pick in a different order numbers every node
/// differently while the graph reads the same, and a reading that names the branch by that number
/// goes red for no change in what was read. What is left to name it by is what it *is* -- the
/// graph's `Pick`, and the regions it owns, one per arm. (The origin column is the other
/// candidate, and it is 0 for the graphs a transform builds: every branch read `o0` when this was
/// tried, so it names nothing.)
std::string branchName(const rt::GCGraph &graph, gc_node_ref_t branch) {
    uint32_t arms = 0;
    for (uint32_t region = 1; region < graph.regionCount(); ++region) {
        const rt::GCRegion *one = graph.region(region);
        if (one != nullptr && one->kind == rt::GCRegionKind::Arm && one->owner == branch) {
            ++arms;
        }
    }
    return "pick/" + std::to_string(arms);
}

namespace {

/// What one cut keeps of the closures it reads: the code of each, regrouped
/// (`closureCodeAsParams`), and the programs those graphs were made in, held until the cut ends. A
/// cut is one transform call and a nested cut is made inside it, so the scope is the outermost
/// call's and the nested ones read it. The program the cut reads in is held as a root for the
/// cut: the scope's own `program()` is the one the outer call handed, rooted here so a graph of
/// it the cut reads stays alive while the cut runs.
struct ClosureScope {
    camel::core::context::context_ptr_t context;
    rt::ProgramHold program;
    std::unordered_map<GraphId, const rt::GCGraph *> codes;
    std::vector<rt::ProgramHold> holds;
};
thread_local ClosureScope *gClosureScope = nullptr;

struct ClosureScopeGuard {
    ClosureScope scope;
    bool owner = false;
    ClosureScopeGuard(
        const camel::core::context::context_ptr_t &context, const rt::Program *program) {
        if (gClosureScope == nullptr) {
            scope.context = context;
            if (context != nullptr && program != nullptr) {
                scope.program = rt::ProgramHold(*context, program);
            }
            gClosureScope = &scope;
            owner         = true;
        }
    }
    ~ClosureScopeGuard() {
        if (owner) {
            gClosureScope = nullptr;
        }
    }
};

const rt::GCGraph *buildClosureCodeAsParams(ClosureScope &scope, const rt::GCGraph &source) {
    FunctionType *own = source.funcType();
    if (own == nullptr || scope.context == nullptr) {
        return nullptr;
    }
    rt::GraphDraftGroup group(scope.context, scope.program);
    const std::string name = std::format("{}__closure_params", source.name());
    const rt::GraphId made = group.reserve(name, name, source.nameComesFromSource());
    {
        auto &transaction = group.transaction(made);
        auto &draft       = transaction.edit();
        const rt::DraftGraphCloneResult cloned =
            rt::cloneRuntimeGraphIntoDraft(transaction, &source);
        const size_t half = cloned.normPorts.size() / 2;
        if (cloned.normPorts.size() % 2 != 0 || cloned.closureNodes.size() % 2 != 0) {
            return nullptr;
        }
        const size_t captures = cloned.closureNodes.size() / 2;
        // The signature: argument values, captured values, argument tangents, directions.
        camel::core::type::param_vec_t params;
        const auto typeOfNode = [&draft](gc_node_ref_t node) -> camel::core::type::Type * {
            const rt::DraftNodeHeader *header = draft.header(node);
            return header != nullptr ? const_cast<camel::core::type::Type *>(header->dataType)
                                     : nullptr;
        };
        // The closure's second half is the direction of each capture from the one definition the
        // lift writes (`lift.h#liftTangentOf`): the capture's tangent space, its own type at zero
        // for a discrete value, `()` where the user's gradient has no place. The parameters this
        // graph declares are the lifted signature's (value places, then tangents); the captures
        // join the values before them and their directions join the tangents after them. A
        // direction whose type is not that law's answer is a closure layout this transform did
        // not write, and halving it into values and directions would read the wrong half.
        for (size_t j = 0; j < captures; ++j) {
            camel::core::type::Type *const valueType = typeOfNode(cloned.closureNodes[j]);
            camel::core::type::Type *const directionType =
                typeOfNode(cloned.closureNodes[captures + j]);
            camel::core::type::Type *const expected =
                valueType != nullptr ? liftTangentOf(valueType) : nullptr;
            if (valueType == nullptr || directionType == nullptr || expected == nullptr ||
                !directionType->equals(expected)) {
                throw std::logic_error(
                    std::format(
                        "closure code '{}': direction {} of capture {} is not the parameter law's "
                        "tangent of the captured value",
                        source.name(),
                        captures + j,
                        j));
            }
        }
        for (size_t i = 0; i < half; ++i) {
            params.emplace_back(own->normTypeAt(i), false);
        }
        for (size_t j = 0; j < captures; ++j) {
            if (typeOfNode(cloned.closureNodes[j]) == nullptr) {
                return nullptr;
            }
            params.emplace_back(typeOfNode(cloned.closureNodes[j]), false);
        }
        for (size_t i = half; i < 2 * half; ++i) {
            params.emplace_back(own->normTypeAt(i), false);
        }
        for (size_t j = 0; j < captures; ++j) {
            if (typeOfNode(cloned.closureNodes[captures + j]) == nullptr) {
                return nullptr;
            }
            params.emplace_back(typeOfNode(cloned.closureNodes[captures + j]), false);
        }
        camel::core::type::param_vec_t withs;
        for (size_t i = 0; i < own->withTypesCount(); ++i) {
            withs.emplace_back(own->withTypeAt(i), false);
        }
        // The regrouped signature is still a lifted one: its parameter list is the source
        // function's values (its own values and the captured values), then their tangents (and the
        // captures' directions). Building it as a plain function type would drop that fact, and a
        // later cut would read the lifted exit as an un-lifted one and see the value half depending
        // on a tangent. Rebuild the application the regrouped signature's own values and source
        // exit name, so a reader of the type still finds `Lift<R>`'s source behind it.
        FunctionType *const grouped =
            FunctionType::create(withs, params, own->exitType())->withResources(own->resources());
        FunctionType *signature = grouped;
        Type *sourceExit        = nullptr;
        bool namedLift          = false;
        if (const auto layout = liftedCallLayoutOf(own, own->normTypesCount());
            layout.has_value() && layout->valuesFunction != nullptr &&
            layout->valuesFunction->hasExitType()) {
            sourceExit = const_cast<Type *>(layout->valuesFunction->exitType());
            namedLift  = true;
        }
        if (sourceExit != nullptr) {
            const size_t valueCount = half + captures;
            if (valueCount * 2 == params.size()) {
                // The signature `liftSignature` rebuilds is the lift of a **source-world**
                // function, so every value it is handed must be the type the source held, not the
                // lifted self that already stands in the value place. `own`'s own places undo their
                // lift through the label (`sourceValueTypeAt`), and a function-typed capture is the
                // lifted self of a function the lift law names: hand back that source function, or
                // the rebuild would lift the capture a second time (`Lift<Lift<F>>`) while the port
                // it cloned from the lifted closure still carries `Lift<F>`.
                const auto sourceWorldTypeOf =
                    [](camel::core::type::Type *type) -> camel::core::type::Type * {
                    if (type == nullptr || type->code() != TypeCode::Function) {
                        return type;
                    }
                    auto *const function = tt::as_ptr<FunctionType>(type);
                    const auto layout    = liftedCallLayoutOf(function, function->normTypesCount());
                    if (!layout.has_value() || layout->tangentFunction ||
                        layout->valuesFunction == nullptr ||
                        layout->valuesFunction->code() != TypeCode::Function) {
                        return type;
                    }
                    camel::core::type::Type *const lifted =
                        liftedValueTypeOf(const_cast<FunctionType *>(layout->valuesFunction));
                    if (lifted == nullptr || lifted == layout->valuesFunction ||
                        !lifted->equals(type)) {
                        return type;
                    }
                    return const_cast<FunctionType *>(layout->valuesFunction);
                };
                camel::core::type::param_vec_t sourceParams;
                sourceParams.reserve(valueCount);
                for (size_t i = 0; i < half; ++i) {
                    camel::core::type::Type *const sourceType = sourceValueTypeAt(own, i);
                    sourceParams.emplace_back(
                        sourceType != nullptr ? sourceType : params[i].first,
                        false);
                }
                for (size_t j = 0; j < captures; ++j) {
                    sourceParams.emplace_back(sourceWorldTypeOf(params[half + j].first), false);
                }
                FunctionType *const sourceFunction =
                    FunctionType::create(withs, sourceParams, sourceExit)
                        ->withResources(own->resources());
                const bool capturesMove = capturesMoveOf(own);
                FunctionType *const rebuilt =
                    liftSignature(sourceFunction, capturesMove ? kMovingCaptures : 0U);
                const auto paramMatches = [&](const FunctionType *candidate) -> bool {
                    if (candidate == nullptr || candidate->normTypesCount() != params.size()) {
                        return false;
                    }
                    for (size_t i = 0; i < params.size(); ++i) {
                        camel::core::type::Type *const place = candidate->normTypeAt(i);
                        if (place == nullptr || params[i].first == nullptr ||
                            !place->equals(params[i].first)) {
                            return false;
                        }
                    }
                    return true;
                };
                if (paramMatches(rebuilt) && rebuilt->exitType() != nullptr &&
                    rebuilt->exitType()->equals(own->exitType())) {
                    signature = rebuilt;
                } else if (namedLift) {
                    throw std::logic_error(
                        std::format(
                            "closure code '{}': the regrouped signature is not the lift of its own "
                            "source values (rebuilt '{}', ports demand '{}')",
                            source.name(),
                            rebuilt != nullptr ? rebuilt->toString() : std::string("<none>"),
                            grouped->toString()));
                }
            }
        }
        draft.setFuncType(signature);
        for (size_t i = 0; i < half; ++i) {
            draft.appendNormPort(cloned.normPorts[i]);
        }
        for (size_t j = 0; j < captures; ++j) {
            draft.appendNormPort(cloned.closureNodes[j]);
        }
        for (size_t i = half; i < 2 * half; ++i) {
            draft.appendNormPort(cloned.normPorts[i]);
        }
        for (size_t j = 0; j < captures; ++j) {
            draft.appendNormPort(cloned.closureNodes[captures + j]);
        }
        for (const gc_node_ref_t port : cloned.withPorts) {
            draft.appendWithPort(port);
        }
        // The code closes over nothing: the captures entered as parameters, and the direction half
        // of each capture is its tangent parameter. This cut is **internal** --
        // a callee the caller is being cut against -- so its forward half carries the captures'
        // values alone and its backward half takes the directions as parameters after the tangents;
        // nothing of the closure crosses the cut as a direction bound into `lin`.
        if (cloned.entryNode != rt::kInvalidNodeRef) {
            draft.setEntryNode(cloned.entryNode);
        }
        if (cloned.exitNode != rt::kInvalidNodeRef) {
            draft.setExitNode(cloned.exitNode);
        }
        if (cloned.outputNode != rt::kInvalidNodeRef) {
            draft.setOutputNode(cloned.outputNode);
        }
        if (cloned.returnNode != rt::kInvalidNodeRef) {
            draft.setReturnNode(cloned.returnNode, cloned.returnKind);
        }
        draft.setFlags(source.flags());
    }
    group.encode();
    const rt::GCGraph *encoded = group.encoded(made);
    if (encoded != nullptr) {
        scope.holds.emplace_back(*scope.context, group.program());
    }
    return encoded;
}

} // namespace

const rt::GCGraph *closureCodeAsParams(const rt::Program *program, GraphId code) {
    ClosureScope *scope = gClosureScope;
    if (scope == nullptr || program == nullptr || scope->program != program) {
        return nullptr;
    }
    if (const auto known = scope->codes.find(code); known != scope->codes.end()) {
        return known->second;
    }
    const rt::GCGraph *source = program->graph(code);
    const rt::GCGraph *built =
        source != nullptr ? buildClosureCodeAsParams(*scope, *source) : nullptr;
    scope->codes.emplace(code, built);
    return built;
}

SplitGraph buildSplitGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *origin,
    const rt::Program *program, rt::GCGraph *function, std::ostream &os, bool externalCut) {
    if (program == nullptr || function == nullptr) {
        return SplitGraph{};
    }
    // The cut's layer is live for the whole build: the helpers of this cut (`addCapturePorts`, a
    // branch or a loop cut built inside it) read it, and a callee cut made from here pushes its
    // own (internal) layer, which this one is live again after.
    struct CutLayerGuard {
        explicit CutLayerGuard(bool external) { splitCutExternalStack().push_back(external); }
        ~CutLayerGuard() { splitCutExternalStack().pop_back(); }
    } cutLayer(externalCut);
    // A lifted layer is cut as the layer inlined down to the lifted graph it calls: the cut then
    // reads one graph -- the layer's own signature and closure, over the lifted code's body -- and
    // every half rule is the rule the cut applies to any other graph. Nothing in the cut reads the
    // layer's structure after this: the closure the halves declare is the inlined graph's closure,
    // the captures the body reads are its closure ports, and a capture the layer lifted once is
    // lifted inside the body by a `transforms:jvp` operator the cut copies like any other.
    if (const rt::GCGraph *const layer = layerToInline(program, origin, function);
        layer != nullptr) {
        const rt::GCGraph *const member = layerMemberOf(*layer, program);
        if (member == nullptr) {
            return SplitGraph{};
        }
        // The copy is named after the graph the cut cut before the layer was inlined: the lifted
        // graph the layer calls, or the layer's own graph when the cut was asked for a layer.
        const rt::GCGraph &named =
            (origin != nullptr && origin->graph() == function && layer == function) ? *member
                                                                                    : *function;
        rt::GraphDraftGroup inlinedGroup(context, program);
        const rt::GCGraph *const inlined =
            inlineLayerGraph(context, program, *layer, *member, named, inlinedGroup);
        if (inlined == nullptr) {
            SplitGraph refusal;
            refusal.stop.construct = "a lifted layer";
            refusal.stop.why =
                "the call of the lifted graph the layer makes cannot be inlined into "
                "the layer's graph, so the cut has nothing to cut";
            return refusal;
        }
        program  = inlinedGroup.program();
        function = const_cast<rt::GCGraph *>(inlined);
    }
    // The closure reads (`refuseRecursion`) ask a function value. The transpose a split stages for
    // itself holds a program and a graph and hands no value, so the value the graph would be is
    // made here: it carries the table the graph's names resolve in, and the closure walk from it
    // reaches the graphs the cut reads. The value lives as long as the build and gives back the
    // count it was made with before the builder answers.
    ::Function *closureValue = const_cast<::Function *>(origin);
    if (closureValue == nullptr) {
        auto *closure = TupleType::create(std::vector<Type *>{});
        closureValue  = ::Function::create(
            function,
            closure,
            mm::autoSpace(),
            program->enclosingTable(function));
    }
    struct ReleaseClosureValue {
        ::Function *value = nullptr;
        ~ReleaseClosureValue() {
            if (value != nullptr) {
                value->releaseCount();
            }
        }
    } releaseClosureValue{origin == nullptr ? closureValue : nullptr};
    mm::RootHandle closureValueRoot(
        mm::autoSpace(),
        closureValue,
        function->funcType(),
        "transforms.split.closure");
    ClosureScopeGuard closureScope(context, program);
    {
        SplitGraph recursion;
        if (refuseRecursion(*function, *closureValue, os, recursion, *context)) {
            return recursion;
        }
    }
    // What crosses the cut, read from the graph before either half exists: the residual tuple's
    // members are these values, in this order, and the two halves are typed with it. Nothing here
    // asks a signature how many residuals there are -- a signature is computed from types, and
    // types cannot tell `f(x) = x` (no residuals) from `f(x) = x*x` (one), which have the same
    // lifted type.
    std::string residualWhy;
    std::vector<Residual> graphResiduals =
        residualsOfWithContext(*function, program, context.get(), &residualWhy);
    // An input that only comes later is not a residual (`laterInputOf`): the tangent half of a
    // parameter and the direction half of a moved closure's captures belong to the backward half,
    // which has the tangents as its own parameters and reads a direction where its ports place it.
    // The forward half neither computes them nor carries them across the cut, so a residual list
    // that still named one would ask the forward half for a value it never had.
    //
    // The directions of a moved closure are placed by the cut's layer: an external
    // cut's `lin` closes over them after the residuals and the forward half carries them as capture
    // ports; an internal cut's backward half takes them as parameters after the tangents, from the
    // caller's backward half. Either way they are not residuals.
    const CutDirections directions = cutDirectionsOf(*function, externalCut);
    if (!directions.inClosure) {
        for (size_t at = 0; at < directions.types.size(); ++at) {
            if (directions.types[at] == nullptr) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Residual)
                   << " (the direction of capture " << at
                   << " has no type, so the backward half cannot take it)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                return SplitGraph{};
            }
        }
    }
    std::erase_if(graphResiduals, [&](const Residual &residual) {
        return laterInputOf(*function, residual.node) != LaterInput::None;
    });
    if (!residualWhy.empty()) {
        // The walk could not answer, and said why: a call after the cut whose callee's type does
        // not state the seam. The cut stops here by name rather than reading an empty list as "no
        // residuals" -- the two are different answers and only one of them has a graph behind it.
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Tangent) << " (" << residualWhy << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Tangent));
        return SplitGraph{};
    }
    std::vector<Type *> residualTypes;
    residualTypes.reserve(graphResiduals.size());
    for (const Residual &residual : graphResiduals) {
        if (residual.type == nullptr) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Residual) << " ("
               << "a value the backward half reads has no type" << ")\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
            return SplitGraph{};
        }
        residualTypes.push_back(residual.type);
    }
    // **The closure is the residuals, and nothing else.** A parameter's own value the backward half
    // reads is one of them -- `residualsOf` numbers it, and the member carries the parameter number
    // it is the value of. There is no tail of parameter types after the residuals: what a member
    // is the value of is its identity, and a reader that had to count places after the residuals
    // was counting a layout two sides had to agree on.
    Type *residualsType      = TupleType::create(residualTypes);
    SplitHalves halves       = splitHalvesWith(
        function->funcType(),
        residualsType,
        directions.types,
        directions.inClosure);
    if (halves.forward == nullptr || halves.backward == nullptr) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Signature) << " (" << halves.why << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Signature));
        return SplitGraph{};
    }
    // The exit of a lifted function is the pair (result, tangent): the first component is what the
    // forward half computes, the second is where the tangent comes from.
    const gc_node_ref_t exit = ungated(function, function->exitNodeRef());
    if (exit >= function->nodeCount() || function->node(exit) == nullptr) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Exit) << "\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Exit));
        return SplitGraph{};
    }
    const rt::GCNode *exitNode = function->node(exit);
    (void)exitNode;
    // What the exit's shape says about where the loop cell is: filled by the shape question, read
    // by the loop cell of the switch below (the pair's two chains above one loop) and, before that,
    // by the dispatch the loop takes with its own two halves.
    LoopCut loopCut;
    // The loop is the one cell that does not read a residual tuple out of the graph before the cut:
    // its residuals are the tape the forward half makes plus the invariants its rounds read, and
    // neither exists until the loop is read. So it dispatches here, before `residualsOf`, and takes
    // its own two halves with it -- the entry is the same question about the same exit's shape.
    if (exitShapeOf(function, exit, loopCut) == ExitShape::Loop) {
        return cutLoopGraph(context, program, function, os, loopCut);
    }
    // One entry, three cells. Instead of a chain of `if`s -- "is it a tuple fill? then straight
    // line; else is it a branch value? then branch; else loop; else not a pair" -- the *shape*
    // of the exit is one question, asked once, answered by one `switch` over the four answers.
    // The shapes it separates, and why they are cells of one entry rather than three roads:
    //
    // - The pair does not have to be a tuple fill. A branch answers with its value, and `jvp` gives
    //   that value the lifted type, so the exit of `jvp(branch body)` is a branch value whose
    //   slots hold the pair: one arm writes (value, tangent) into it and the other writes its
    //   own. There is a pair to cut in that graph all the same -- the rule for it is design 4.2:
    //   the condition
    //   itself is a residual, and the backward half picks the same arm by evaluating that
    //   condition. What `split` cannot do yet is step *inside* an arm: an arm is a region, not a
    //   data input, so `Half`'s walk (which follows `dataInputsOf`) does not reach it. Saying that
    //   is the point of this reading -- a `skip=exit` that does not say which exit leaves the
    //   reader with nothing.
    // - A loop is its own shape: the exit of `jvp(loop body)` is the LOOP node, whose two value
    //   components are the pair, and its residuals are the tape the cut makes -- so it is
    //   dispatched above, before `residualsOf` reads a residual tuple the graph does not have
    //   (cutLoopGraph).
    // - Every cell *starts* at the same place (the exit's shape) and will end at the same place (a
    //   cut that recurses by region); they are written as cells so that a recursion by region
    //   is a change of one cell's body, not the invention of a second entry.
    switch (exitShapeOf(function, exit, loopCut)) {
    case ExitShape::Straight:
        // The exit is the pair itself: the cut is the straight-line body, and the two `copyHalf`
        // walks after this switch are that cell's one entry.
        break;
    case ExitShape::Branch: {
        const gc_node_ref_t condition = branchConditionOf(function, exit);
        SplitGraph refusal;
        {
            // The first step of the cut a branch needs: enter each arm and say what is in it. The
            // walk a half does follows `dataInputsOf` and never reaches an arm, so this is the
            // entrance it does not have yet -- and the numbers are what the next step builds on (an
            // arm is entered through its form ports, and it is not empty).
            const gc_node_ref_t branch = branchNodeOf(function, exit);
            for (uint32_t region = 1; region < function->regionCount(); ++region) {
                const rt::GCRegion *one = function->region(region);
                if (one == nullptr || one->kind != rt::GCRegionKind::Arm || one->owner != branch) {
                    continue;
                }
                const RegionWalk walked = walkRegion(function, region);
                os << "WALK half=backward region=" << region << " arm=" << walked.arm
                   << " branch=" << branchName(*function, branch) << " members=" << walked.members
                   << " ports=" << walked.ports << " nested=" << walked.nestedPicks
                   << " outside=" << walked.outside << '\n';
            }
            // The second step: what each arm *yields*. An arm ends in the Fill that writes the
            // pair into the branch value's slot, so its two members are the value and the
            // tangent -- the tangent is what the backward half keeps, and it is read off the
            // Fill's with
            // inputs, never guessed from the arm's shape.
            //
            // No probe draft is made here: how many members an arm has and which values they
            // read from outside it are numbers the source graph answers directly, and `from=[...]`
            // names source nodes.
            Type *pairType = exitNode->dataType();
            // The condition that selects among the arms. A ref that is not a node of this
            // graph is in no region -- 0 stands for "the body, and so in none of the arms
            // this loop walks" -- and the region query is not asked about it, because it
            // would not answer the body for a node that is not there.
            const uint32_t conditionRegion =
                function->containsNodeRef(condition) ? function->nodeRegion(condition) : 0;
            for (uint32_t region = 1; region < function->regionCount(); ++region) {
                const rt::GCRegion *one = function->region(region);
                if (one == nullptr || one->kind != rt::GCRegionKind::Arm || one->owner != branch) {
                    continue;
                }
                gc_node_ref_t yield = rt::kInvalidNodeRef;
                for (gc_node_ref_t r = 0; r < function->nodeCount(); ++r) {
                    const rt::GCNode *n = function->node(r);
                    if (n == nullptr || function->nodeRegion(r) != region ||
                        nodeOperatorOf(*function, r) != NodeOperator::Fill ||
                        n->dataType() != pairType) {
                        continue;
                    }
                    yield = r;
                }
                const std::vector<gc_node_ref_t> members =
                    yield == rt::kInvalidNodeRef ? std::vector<gc_node_ref_t>()
                                                 : constructionValuesOf(function->view(), yield);
                const gc_node_ref_t tangent =
                    members.size() == 2 ? members[1] : rt::kInvalidNodeRef;
                // The values this arm's members read from *outside* it -- the question a cut
                // answers before it can carry anything across. Read from the source graph:
                // a member's region is the arm's, so a value read from another region is a
                // value that has to cross.
                std::vector<gc_node_ref_t> fromOutside;
                for (gc_node_ref_t r = 0; r < function->nodeCount(); ++r) {
                    if (function->nodeRegion(r) != region) {
                        continue;
                    }
                    for (gc_node_ref_t input : dataInputsOf(function->view(), r)) {
                        const rt::GCNode *read = function->node(input);
                        if (read == nullptr || read->kind == rt::GCNodeKind::Data) {
                            continue; // a constant is not a value the cut has to carry
                        }
                        if (function->nodeRegion(input) == region) {
                            continue;
                        }
                        if (std::find(fromOutside.begin(), fromOutside.end(), input) ==
                            fromOutside.end()) {
                            fromOutside.push_back(input);
                        }
                    }
                }
                os << "ARM half=backward arm=" << one->index << " region=" << region
                   << " yield=" << yield << " members=" << members.size()
                   << " value=" << (members.size() == 2 ? members[0] : rt::kInvalidNodeRef)
                   << " tangent=" << tangent << " inputs=" << fromOutside.size() << " from=[";
                for (gc_node_ref_t ref : fromOutside) {
                    // Named by what it is in the source graph, not by the probe's ref: a
                    // parameter is `p<index>` (the two the lifted graph takes are the value
                    // and the seed), anything else `n<ref>`.
                    const rt::GCNode *read                     = function->node(ref);
                    const std::span<const gc_node_ref_t> ports = function->normPorts();
                    const auto found = std::find(ports.begin(), ports.end(), ref);
                    if (read != nullptr && read->kind == rt::GCNodeKind::Port &&
                        found != ports.end()) {
                        os << 'p' << std::distance(ports.begin(), found) << ' ';
                    } else {
                        os << 'n' << ref << ' ';
                    }
                }
                os << "] condition=" << condition << " conditionRegion=" << conditionRegion << '\n';
            }
            // The condition picks the arm: the cut hands `cutBranchGraph` the arms it found.
            {
                std::vector<ArmCut> arms;
                for (uint32_t region = 1; region < function->regionCount(); ++region) {
                    const rt::GCRegion *one = function->region(region);
                    if (one == nullptr || one->kind != rt::GCRegionKind::Arm ||
                        one->owner != branch) {
                        continue;
                    }
                    const std::vector<gc_node_ref_t> results =
                        one->result < function->nodeCount()
                            ? constructionValuesOf(function->view(), one->result)
                            : std::vector<gc_node_ref_t>();
                    ArmCut arm;
                    arm.region = region;
                    arm.index  = one->index;
                    if (results.size() == 2) {
                        arm.value   = results[0];
                        arm.tangent = results[1];
                    }
                    arms.push_back(arm);
                }
                if (arms.size() >= 2) {
                    return cutBranchGraph(context, closureValue, program, function, os, arms);
                }
            }
            refuseAt(
                refusal,
                function->view(),
                exit,
                "the exit",
                "this graph's exit is the Join of a branch (the arm the condition picks writes the "
                "pair), so the cut has to happen inside the arms, with the condition carried as a "
                "residual -- the backward half then picks the arm the forward half took by reading "
                "the same condition. Each arm is entered and described (`WALK`), its yield is read "
                "off the Fill that writes the pair (`ARM`), and the backward half copies the arm's "
                "body into its own region and joins that arm's half of the pair -- but the arm is "
                "not *chosen* yet: the condition picks it, and reading that condition to pick is "
                "the next cut, not this one");
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Branch) << " exit=Join"
               << " condition=" << condition << " why=" << refusal.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Branch));
            return refusal;
        }
    } break;
    case ExitShape::Loop: {
        // **Defensive, and unreachable.** Two shapes answer `ExitShape::Loop`, and neither reaches
        // this cell: a LOOP node whose type is the lifted pair is cut above, before
        // `residualsOf` (its residuals are the tape the cut makes, so they do not exist yet when
        // the switch is entered); and a branch value that no branch names is a graph `jvp` does
        // not build, so no program in the language makes one (measured: no plan pins `skip=loop`,
        // because no case can print it). The refusal stays, and stays phrased as a refusal, because
        // a graph *could* be built with either shape by another transform, and a cut that met one
        // silently would be worse than one that names it. This is "cannot happen here", not "not
        // supported yet": the second is a promise to do it and the first is a statement about the
        // graphs this tree makes.
        SplitGraph refusal;
        refuseAt(
            refusal,
            function->view(),
            exit,
            "the exit",
            "this graph's exit is a Join that holds the pair and no branch names it, so the two "
            "halves' values meet at a loop -- a loop's residual is what one turn hands the next "
            "(design 4.2), and a half's walk does not enter a region yet");
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Loop) << " exit=Join"
           << " why=" << refusal.stop.why << '\n';
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Loop));
        return refusal;
    }
    case ExitShape::NotAPair: {
        // **Reachable from `.cml`**, not defensive. `split`'s own type refuses a plain function
        // before this function runs -- `Invalid call to 'split' with argument types <> ((x: float)
        // => float pure)` -- so a graph built by hand is one way in; a lifted graph is the other,
        // and it is the way a program takes. The shape: the exit node is the *application* whose
        // lifted copy is the pair (`kind=10`
        // -- `GCNodeKind::Func` -- with two `with` inputs and two ordinary ones, and the copy's
        // type `(float, float)`), so the pair is a callee's answer and not the two-member tuple
        // `Fill` this graph writes itself. That is what a differentiated lambda ending in a call
        // to a `with`-parameterised function lifts to
        // (`test/cases/compile/transforms/with_grad_composition_meets_the_split_wall.cml`). The
        // `exit=Tuple{chain,tangent}` field of the `REINTERP jvp` line is a fixed label, not a
        // reading, and does not say this: the node's kind does.
        //
        // So this is a wall to name, not a state to defend: the three routes through it -- write
        // the pair into a `Fill` in the lowering, teach this switch the call's-pair shape, or work
        // around it in the library -- and the first is taken: an exit's shape is the lowering's
        // product, while this switch is the semantic invariant, and a criterion naming more shapes
        // is harder to state than a product that writes the one shape.
        SplitGraph refusal;
        refuseAt(
            refusal,
            function->view(),
            exit,
            "the exit",
            "a lifted function answers with the pair (result, tangent); here the pair is a call's "
            "result -- the differentiated lambda ends in a call to a `with`-parameterised function "
            "-- and not the two-member tuple fill this cut takes its two halves from, so there is "
            "no pair to cut. This shape is not accepted: an exit's shape is the lowering's "
            "product, while this cut is the semantic invariant, and a criterion naming more "
            "shapes is harder to state than a product that writes the one shape");
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Exit) << " (" << refusal.stop.why << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Exit));
        return refusal;
    }
    }
    // The two sides of the answer, read from the lifted type: the pair (value, tangent), or a tuple
    // of member lifts whose value members give their two legs to the two halves and whose function
    // member belongs to the forward half alone (`exitHalvesOf`).
    const ExitHalves answerHalves =
        exitHalvesOf(*function, program, context.get(), exit, function->funcType()->exitType());
    if (!answerHalves.ok()) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Exit) << " (" << answerHalves.why << ")\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Exit));
        return SplitGraph{};
    }

    SplitGraph built;
    // The loops the straight body runs before its exit are part of this cut: the loop that feeds a
    // pair-answering call (fold's `last_or`), or one that feeds a value the cut carries. Each is
    // read as a loop of its own, and its tape and invariants join the residuals. A loop inside an
    // arm is not planned here; the branch's cut owns its arms.
    OuterLoopPlan outerLoops;
    std::vector<size_t> loopTapeAt;
    std::vector<gc_node_ref_t> loopTapeValues;
    {
        std::vector<gc_node_ref_t> roots;
        roots.insert(roots.end(), answerHalves.forward.begin(), answerHalves.forward.end());
        roots.insert(roots.end(), answerHalves.tangent.begin(), answerHalves.tangent.end());
        for (const Residual &one : graphResiduals) {
            if (one.node < function->nodeCount() && function->nodeRegion(one.node) == 0) {
                roots.push_back(one.node);
            }
        }
        std::string loopWhy;
        if (!planOuterLoops(function, program, roots, os, outerLoops, loopWhy)) {
            built.stop.why = loopWhy;
            return built;
        }
    }
    if (!outerLoops.cuts.empty()) {
        mergeLoopResiduals(outerLoops, graphResiduals, loopTapeAt);
        residualTypes.clear();
        for (const Residual &one : graphResiduals) {
            if (one.type == nullptr) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Residual)
                   << " (a value the cut carries has no type)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                return built;
            }
            residualTypes.push_back(one.type);
        }
        residualsType = TupleType::create(residualTypes);
        halves        = splitHalvesWith(
            function->funcType(),
            residualsType,
            directions.types,
            directions.inClosure);
        if (halves.forward == nullptr || halves.backward == nullptr) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Signature) << " (" << halves.why
               << ")\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Signature));
            return built;
        }
    }

    const std::span<const gc_node_ref_t> sourcePorts = function->normPorts();
    if (sourcePorts.size() != function->funcType()->normTypesCount()) {
        os << "REINTERP split function=" << function->name()
           << " skip=" << refusalCauseName(RefusalCause::Ports) << " (" << sourcePorts.size()
           << " ports for " << function->funcType()->normTypesCount() << " parameters)\n";
        noteRefusal(RefusalReading("split", function->name(), RefusalCause::Ports));
        return SplitGraph{};
    }

    const std::string base = "split_of_" + std::string(function->name());
    rt::GraphDraftGroup group(context, program);
    // Both members are reserved before either is built: they are the two graphs of one call, and
    // the first reserved one is the group's root (the forward half, which a caller runs first).
    const GraphId forwardId =
        group.reserve(base + "_forward", base + "_forward", function->nameComesFromSource());
    const GraphId backwardId =
        group.reserve(base + "_backward", base + "_backward", function->nameComesFromSource());
    // Both halves run the source's code, so both carry the source's body tags: a placement is a
    // fact of the body region (`#on(tiles::gpu(0))` written on the function, which the back end
    // reads from region 0), and a cut of a device function is device code in both halves -- the
    // rule the pullback follows
    // (`autodiff/pullback.cpp`, `Engine::build`: "A pullback carries its function's body tags, so a
    // backward of a device function is device code"). Without it `tiles::compile` reads the two
    // members as host graphs, and the derivative of device code is then built at run time against
    // blocks the pass has already lowered.
    const camel::core::attr::AttrSetId bodyTags =
        function->region(0) != nullptr ? function->region(0)->attrs : camel::core::attr::kNoAttrs;

    // The cuts this one's value half needs, with the straight body's exit's value members as the
    // roots; see `collectCalleeCuts`. The programs they stand on are adopted below so a call this
    // forward half writes resolves at run time.
    std::unordered_map<GraphId, CutMember> calleeCuts;
    std::vector<rt::ProgramHold> nestedPrograms;
    if (auto refusal = collectCalleeCuts(
            context,
            closureValue,
            program,
            function,
            forwardId,
            halves.forward->exitType(),
            halves.forward,
            answerHalves.forward,
            "body",
            os,
            calleeCuts,
            nestedPrograms)) {
        return std::move(*refusal);
    }
    // The code a function member of the answer is answered with may live in a program other than
    // the one this split builds in: the lift that made the member read the code from the program
    // the primal function value names. That program travels with the cuts' programs, so the
    // closure the forward half builds names a graph its own program holds.
    for (const ExitHalves::FunctionAnswer &fn : answerHalves.functions) {
        if (fn.primal == nullptr || program->graph(fn.primal->id()) != nullptr) {
            continue;
        }
        const rt::Program *holder =
            camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraph(*fn.primal);
        if (holder == nullptr) {
            // The program that holds the code is the one the primal function value named, reached
            // through the published programs by the identity the code is held under.
            camel::core::context::ContextRuntimeFacts(*context).forEachRuntimeProgram(
                [&](const rt::Program &candidate) {
                    if (holder == nullptr && candidate.graph(fn.primal->id()) != nullptr) {
                        holder = &candidate;
                    }
                });
        }
        if (holder != nullptr) {
            nestedPrograms.emplace_back(*context, holder);
        }
    }

    {
        // The forward half: the value of every parameter in, (result, residuals) out.
        auto &draft = group.transaction(forwardId).edit();
        draft.setFuncType(halves.forward);
        Half forward(draft, function, program, false, nullptr, nullptr, &calleeCuts);
        forward.branchHook = forwardBranchHook(draft, forward, function, program);
        if (function != nullptr && !addWithPorts(forward, function->view())) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (a `with` parameter of the source has no type)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return SplitGraph{};
        }
        if (!addCapturePorts(forward, function)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (the closure of the source does not name its captured values)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return SplitGraph{};
        }
        // The lifted list is two halves -- the values, then their tangents -- so the forward half
        // takes the value ports, one port per parameter value (`valuePortsOf`, read from the
        // types).
        for (size_t i : valuePortsOf(function->funcType())) {
            Type *type = sourceValueTypeAt(function->funcType(), i);
            if (type == nullptr) {
                continue;
            }
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            forward.portOf[i] = port;
        }
        // The loops the straight body runs before its exit come before what the answer reads of
        // them: the forward half runs the primal loop and holds the tape each loop's backward half
        // will read from its closure.
        if (!buildOuterLoopsForward(outerLoops, draft, forward, built, function, loopTapeValues)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        // The answer's forward members, in the order the lifted type writes them (`exitHalvesOf`):
        // the value leg of every value member and every function member as it stands. What the
        // forward half answers is those, made into the tuple the source's answer has without its
        // tangents -- one member is that member, and several are a tuple, which is the same shape
        // `splitHalvesWith` typed this half with.
        std::vector<gc_node_ref_t> answerMembers;
        answerMembers.reserve(answerHalves.forward.size());
        for (size_t at = 0; at < answerHalves.forward.size(); ++at) {
            const gc_node_ref_t root = answerHalves.forward[at];
            // A function member of the answer is answered un-lifted: the code the lift was made
            // from, closed over the capture values alone. A value member is copied as it stands.
            const ExitHalves::FunctionAnswer *fn = answerHalves.functionAt(at);
            const bool copied =
                fn != nullptr
                    ? forward.copyFunctionAnswer(root, fn->primalCode, fn->valueCaptures, built)
                    : forward.copyHalf(root, built);
            if (!copied) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Forward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                                .atConstruct(built.stop.construct));
                return built;
            }
            answerMembers.push_back(forward.copyOf[root]);
        }
        Type *const answeredExit = halves.forward->exitType();
        // A forward half that answers one value answers it directly, not as the first member of a
        // tuple (`float`, not `(float,)`), so the cast is asked of a tuple: the `!= nullptr` below
        // is the "answers no tuple" branch, and asking `as_ptr` first made it unreachable.
        const auto *forwardExitType =
            answeredExit != nullptr && answeredExit->code() == TypeCode::Tuple
                ? tt::as_ptr<TupleType>(answeredExit)
                : nullptr;
        Type *answerType          = forwardExitType != nullptr && forwardExitType->size() > 0
                                        ? const_cast<Type *>(forwardExitType->typeAt(0))
                                        : nullptr;
        gc_node_ref_t answerValue = rt::kInvalidNodeRef;
        if (answerMembers.size() == 1 && answerType != nullptr) {
            answerValue = answerMembers.front();
        } else if (answerType != nullptr) {
            answerValue = fillTuple(draft, answerType, answerMembers);
        }
        if (answerValue == rt::kInvalidNodeRef) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Forward)
               << " (the answer's forward members are not a value this half can hold)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
            return built;
        }
        // A call whose **linear half** crosses the cut is made by this half even when nothing on
        // the result side reads the value it answered: `lin` only exists where the call was made,
        // and it is the thing the second half calls. So the walk is extended to it, values and all.
        // The same holds for a value the backward half reads that nothing on the result side
        // reads -- the zero tangent of a `with` weight that does not move, made from the weight
        // where the arm hands it out: the forward half owns the values the cut carries, so it
        // computes the operator from what it has (its parameters and `with` ports).
        for (const Residual &residual : graphResiduals) {
            if (residual.node >= function->nodeCount() ||
                forward.copyOf[residual.node] != rt::kInvalidNodeRef) {
                continue;
            }
            // A value the backward half reads that no result of the forward half reads -- a zero
            // tangent an arm hands out beside a parameter, built from the value of one -- is
            // computed before the cut too: it reads values only, so the forward half makes it.
            const bool computedBeforeTheCut =
                residual.parameter == Residual::kNotAParameter &&
                function->node(residual.node)->kind == rt::GCNodeKind::Oper &&
                forward.withPortOf.find(residual.node) == forward.withPortOf.end() &&
                forward.capturePortOf.find(residual.node) == forward.capturePortOf.end();
            if (!(residual.linearHalf || residual.branch || computedBeforeTheCut)) {
                continue;
            }
            if (!forward.copyHalf(residual.node, built)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Forward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                                .atConstruct(built.stop.construct));
                return built;
            }
        }
        // The statements the source's exit gate waits on. They are not data for either side of the
        // cut, so neither walk above reaches them: the number would be right and the print the
        // body wrote would never run. The forward half is the side that runs the primal body, so
        // the statements come with it and its exit is a gate that waits on them, which is the
        // shape the source had (`camel/runtime/graph.h#gateWaitsOf`). Dropping them is a wrong
        // answer and not a refusal: a differentiated function that printed once would be silent. A
        // statement the plumbing cannot copy -- one with a control edge, or one whose place on a
        // chain cannot be reproduced -- is still refused by name inside the walk, never dropped.
        std::vector<gc_node_ref_t> exitWaits;
        for (gc_node_ref_t wait : gateWaitsOf(*function, function->exitNodeRef())) {
            if (wait >= function->nodeCount()) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Forward)
                   << " (the exit waits on a node that is not a node of the graph)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
                return built;
            }
            if (forward.copyOf[wait] == rt::kInvalidNodeRef && !forward.copyHalf(wait, built)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Forward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                                .atConstruct(built.stop.construct));
                return built;
            }
            exitWaits.push_back(forward.copyOf[wait]);
        }
        // The statements the exit gate waits for through its order, sync and control edges, the
        // shape a `sync` body writes (a print, a write to a variable): carried the same way, on
        // the gate of the forward half. Every gate the exit's value passes through is read, the
        // way `valueBehindGates` walks them.
        StatementPreds exitStatements;
        for (gc_node_ref_t gate = function->exitNodeRef();
             gate != rt::kInvalidNodeRef && gate < function->nodeCount() &&
             function->node(gate) != nullptr && function->node(gate)->kind == rt::GCNodeKind::Gate;
             gate = forwardedInputOf(*function, gate)) {
            const StatementPreds preds = statementPredsOf(*function, gate);
            exitStatements.order.insert(
                exitStatements.order.end(),
                preds.order.begin(),
                preds.order.end());
            exitStatements.sync.insert(
                exitStatements.sync.end(),
                preds.sync.begin(),
                preds.sync.end());
        }
        std::vector<gc_node_ref_t> exitOrder, exitSync;
        for (const auto &[from, into] :
             {std::pair{&exitStatements.order, &exitOrder},
              std::pair{&exitStatements.sync, &exitSync}}) {
            for (gc_node_ref_t statement : *from) {
                if (statement >= function->nodeCount()) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Forward)
                       << " (the exit waits on a node that is not a node of the graph)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward));
                    return built;
                }
                if (forward.copyOf[statement] == rt::kInvalidNodeRef &&
                    !forward.copyHalf(statement, built)) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Forward)
                       << " construct=" << built.stop.construct
                       << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                       << " why=" << built.stop.why << '\n';
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Forward)
                                    .atConstruct(built.stop.construct));
                    return built;
                }
                into->push_back(forward.copyOf[statement]);
            }
        }
        // The residuals: the values `residualsOf` named, in its order -- the forward half computes
        // them all (they are computed before the cut, that is what makes them residuals) and hands
        // them on inside the `lin` it builds. A parameter's value is one of them when the backward
        // half reads it; the identity graph reads nothing, so `lin` captures nothing.
        std::vector<gc_node_ref_t> residualMembers;
        residualMembers.reserve(graphResiduals.size());
        for (const Residual &residual : graphResiduals) {
            if (residual.node == rt::kInvalidNodeRef) {
                const auto tapeAt =
                    std::find(loopTapeAt.begin(), loopTapeAt.end(), residualMembers.size());
                const size_t tapeIndex = tapeAt == loopTapeAt.end()
                                             ? loopTapeAt.size()
                                             : static_cast<size_t>(tapeAt - loopTapeAt.begin());
                if (tapeIndex >= loopTapeValues.size()) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Residual)
                       << " (a loop tape the cut carries was not made by the forward half)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                    return built;
                }
                residualMembers.push_back(loopTapeValues[tapeIndex]);
                continue;
            }
            if (residual.linearHalf) {
                // The second component of what this half's call answered: the callee's own linear
                // half, closed over whatever its body reads. The call site never sees those values,
                // and this projection is the whole of what it takes to hand them on.
                const gc_node_ref_t call = residual.node < function->nodeCount()
                                               ? forward.copyOf[residual.node]
                                               : rt::kInvalidNodeRef;
                if (call == rt::kInvalidNodeRef) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Residual)
                       << " (the forward half does not make the call whose linear half "
                          "the cut carries)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                    return built;
                }
                const gc_node_ref_t lin = draft.addMemberReadNode(residual.type, 1, 0);
                draft.setNormInputs(lin, std::span<const gc_node_ref_t>(&call, 1));
                residualMembers.push_back(lin);
                continue;
            }
            if (residual.branch) {
                const auto made = forward.branchEnum.find(residual.node);
                if (made == forward.branchEnum.end()) {
                    os << "REINTERP split function=" << function->name()
                       << " skip=" << refusalCauseName(RefusalCause::Residual)
                       << " (the forward half does not build the branch whose enum the cut "
                          "carries)\n";
                    noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                    return built;
                }
                residualMembers.push_back(made->second);
                continue;
            }
            gc_node_ref_t value = residual.node < function->nodeCount()
                                      ? forward.copyOf[residual.node]
                                      : rt::kInvalidNodeRef;
            if (value == rt::kInvalidNodeRef && residual.parameter != Residual::kNotAParameter) {
                // A value parameter the forward half's walk did not copy still crosses: the half's
                // port for it is the value itself, which is what a residual is for this kind of
                // member. The branch member below makes the same fallback, and the two have to
                // agree -- `residualsOf` names the same residuals for both, and a parameter the
                // backward half reads is one of them.
                const size_t portIndex = residual.parameter;
                if (portIndex < forward.portOf.size()) {
                    value = forward.portOf[portIndex];
                }
            }
            if (value == rt::kInvalidNodeRef) {
                // A `with` port the backward half reads: the forward half holds the port that
                // receives that value at the call (`addWithPorts`), and that port is what crosses
                // in the closure -- nothing is computed for it, so no walk reaches it unless the
                // result side happens to read the same weight.
                const auto withPort = forward.withPortOf.find(residual.node);
                if (withPort != forward.withPortOf.end()) {
                    value = withPort->second;
                }
            }
            if (value == rt::kInvalidNodeRef) {
                // A capture the backward half reads and the result side does not: same road, one
                // port further on -- the forward half's closure port for it (`addCapturePorts`) is
                // the value that crosses, read out of the function value the operator handed over.
                const auto captured = forward.capturePortOf.find(residual.node);
                if (captured != forward.capturePortOf.end()) {
                    value = captured->second;
                }
            }
            if (value == rt::kInvalidNodeRef && residual.node < function->nodeCount() &&
                function->node(residual.node)->kind == rt::GCNodeKind::Data) {
                // A constant of the lifted graph that only the backward half reads (the position a
                // read was written with, say): nothing in the forward half computes it, and it
                // crosses as the value it is, written here where the closure is built. It is the
                // lifted graph's value; the closure's slot takes a count of its own.
                if (const auto constant = function->view().constantOf(residual.node)) {
                    value = draft.materializeBorrowedStaticValue(
                        *constant,
                        const_cast<camel::core::type::Type *>(
                            function->view().typeOf(residual.node)),
                        0);
                }
            }
            if (value == rt::kInvalidNodeRef) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Residual)
                   << " (the forward half does not compute a value the cut carries)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                return built;
            }
            residualMembers.push_back(value);
        }
        // An **external** cut's `lin` closes over the directions of a moved closure's captures
        // after the residuals: the forward half holds them as capture ports
        // (`addCapturePorts` closes the forward half over every capture), and the backward half
        // reads the same nodes at the same closure places. An internal cut's forward half carries
        // no direction (`forwardNodes` is empty): its backward half takes them as parameters from
        // the caller's backward half.
        for (gc_node_ref_t direction : directions.forwardNodes) {
            const auto captured = forward.capturePortOf.find(direction);
            if (captured == forward.capturePortOf.end()) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Residual)
                   << " (the forward half has no port for a direction of its closure)\n";
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Residual));
                return built;
            }
            residualMembers.push_back(captured->second);
        }
        // `lin`: the backward graph closed over those values, built here because here is where they
        // exist. Its closure layout is the one this build read from the backward graph, so the
        // collector scans it by exactly the type the graph states.
        const gc_node_ref_t linValue = buildLinearClosure(
            draft,
            program,
            backwardId,
            halves.closure,
            halves.backward,
            std::span<const gc_node_ref_t>(residualMembers.data(), residualMembers.size()));
        const std::array<gc_node_ref_t, 2> forwardExit{answerValue, linValue};
        const gc_node_ref_t out = fillTuple(
            draft,
            halves.forward->exitType(),
            std::span<const gc_node_ref_t>(forwardExit.data(), forwardExit.size()));
        // The exit: the pair, and -- when the body wrote statements the source's exit waited on --
        // a gate over it that waits on the same statements, in the same order. A body that printed
        // once prints once here too, because a call of this half calls the lift's forward side
        // once.
        gc_node_ref_t exit = out;
        if (!exitWaits.empty() || !exitOrder.empty() || !exitSync.empty()) {
            // A gate has one data input, the value it forwards; the statements it waits for are
            // its sync predecessors (graph.h, gateWaitsOf), never trailing ordinary inputs. Keep
            // the waits the source's exit carried and the statements read off its gates together
            // in the sync list, once each.
            std::vector<gc_node_ref_t> gateWaits = exitSync;
            for (gc_node_ref_t wait : exitWaits) {
                if (std::find(gateWaits.begin(), gateWaits.end(), wait) == gateWaits.end()) {
                    gateWaits.push_back(wait);
                }
            }
            std::vector<gc_node_ref_t> gateInputs{out};
            Type *gateType = halves.forward->exitType();
            const gc_node_ref_t gate =
                draft.addGateNode(gateType, draft.allocateRuntimeSlot(gateType));
            draft.setNormInputs(gate, gateInputs);
            if (!exitOrder.empty()) {
                draft.setOrderInputs(gate, exitOrder);
            }
            if (!gateWaits.empty()) {
                draft.setSyncInputs(gate, gateWaits);
            }
            exit = gate;
        }
        draft.setExitNode(exit);
        draft.setOutputNode(exit);
        draft.setReturnNode(exit, rt::GCReturnKind::Self);
    }
    {
        // The backward half: the tangent of every parameter in -- the residuals arrive by its
        // closure ports, a `with` value among them -- and the tangent out. No `with` list is
        // declared here, so there are no `with` ports to make either: a
        // read of one is a read of the closure port `addResidualCaptures` gave it.
        auto &draft = group.transaction(backwardId).edit();
        draft.setFuncType(halves.backward);
        std::unordered_map<gc_node_ref_t, size_t> residualIndexOf;
        std::unordered_map<gc_node_ref_t, size_t> branchResidualAt;
        for (size_t i = 0; i < graphResiduals.size(); ++i) {
            if (graphResiduals[i].node == rt::kInvalidNodeRef) {
                // A loop's tape crosses by its closure port; it is no node of the source to map.
                continue;
            }
            if (graphResiduals[i].branch) {
                // A branch is built by the hook and read through its enum, not taken whole.
                branchResidualAt[graphResiduals[i].node] = i;
                continue;
            }
            residualIndexOf[graphResiduals[i].node] = i;
        }
        Half backward(draft, function, program, true, &graphResiduals, &residualIndexOf);
        addResidualCaptures(draft, graphResiduals, backward);
        // The backward half's closure ports are complete now -- one per residual -- and the ports
        // are the closure the half carries (`GraphDraft::closureType`): the value the operator
        // makes for the half carries the same list.
        if (!branchResidualAt.empty()) {
            backward.branchHook = backwardBranchHook(
                draft,
                backward,
                function,
                program,
                nullptr,
                [&](gc_node_ref_t join, SplitGraph &refusal) -> gc_node_ref_t {
                    if (const auto nested = backward.branchEnum.find(join);
                        nested != backward.branchEnum.end()) {
                        return nested->second;
                    }
                    const auto at = branchResidualAt.find(join);
                    if (at == branchResidualAt.end()) {
                        return rt::kInvalidNodeRef;
                    }
                    return backward.projectResidual(at->second, refusal);
                });
        }
        // The tangent ports: every ordinary port that is not a value port (`valuePortsOf`) and
        // whose type is a tangent space. A `()` slot is an answer this half gives, never an
        // argument it takes.
        std::vector<char> isValuePort(sourcePorts.size(), 0);
        for (size_t i : valuePortsOf(function->funcType())) {
            if (i < isValuePort.size()) {
                isValuePort[i] = 1;
            }
        }
        // Which parameters take a port is **read, not decided here**: `portParametersOf`
        // (`transpose/signature.h`) is the one place that rule is written, and the half's own type
        // is the list it is asked about (`tangentParams`, one entry per parameter, `()` for a place
        // the half answers rather than takes).
        const std::vector<size_t> backwardPorts = portParametersOf(halves.backward);
        const size_t half                       = sourcePorts.size() / 2;
        std::vector<char> takesBackwardPort(halves.backward->normTypesCount(), 0);
        for (size_t parameter : backwardPorts) {
            if (parameter < takesBackwardPort.size()) {
                takesBackwardPort[parameter] = 1;
            }
        }
        for (size_t i = 0; i < sourcePorts.size(); ++i) {
            if (isValuePort[i] != 0) {
                continue;
            }
            // The lifted index `i` counts from the middle of the lifted port table; the rule itself
            // is `portParametersOf`, and `i - half` only names the parameter it is asking about.
            // The lifted table states a value slot and a tangent slot per parameter, so
            // `i in [half, 2*half)` and the parameter index is always in range.
            if (i < half || takesBackwardPort[i - half] == 0) {
                continue;
            }
            Type *type               = function->funcType()->normTypeAt(i);
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            draft.appendNormPort(port);
            backward.portOf[i] = port;
        }
        // The directions of a moved closure's captures, as the layer places them: an
        // external cut closes the backward half over them after the residuals; an internal cut's
        // backward half takes them as parameters after the tangents. Either way a read of the
        // capture in the backward code is that port (`capturePortOf`), and the forward half reaches
        // it only for the external cut.
        for (size_t at = 0; at < directions.types.size(); ++at) {
            Type *type               = directions.types[at];
            const gc_node_ref_t port = draft.addPortNode(type, draft.allocateRuntimeSlot(type));
            if (directions.inClosure) {
                draft.appendClosureNode(port);
            } else {
                draft.appendNormPort(port);
            }
            backward.capturePortOf[directions.nodes[at]] = port;
        }
        // The loops' backward halves run before the answer's tangent: each reads its tape from the
        // closure and seeds the tangent projections the tangent chain above it uses.
        if (!buildOuterLoopsBackward(outerLoops, loopTapeAt, draft, backward, built, function)) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Backward)
               << " construct=" << built.stop.construct
               << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
               << " why=" << built.stop.why << '\n';
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                            .atConstruct(built.stop.construct));
            return built;
        }
        // The answer's tangent members, in the order the lifted type writes them (`exitHalvesOf`):
        // one per value member of the answer, and none for a function member.
        std::vector<gc_node_ref_t> tangentMembers;
        tangentMembers.reserve(answerHalves.tangent.size());
        for (gc_node_ref_t root : answerHalves.tangent) {
            if (!backward.copyHalf(root, built)) {
                os << "REINTERP split function=" << function->name()
                   << " skip=" << refusalCauseName(RefusalCause::Backward)
                   << " construct=" << built.stop.construct
                   << " uri=" << (built.stop.uri.empty() ? "-" : built.stop.uri)
                   << " why=" << built.stop.why << '\n';
                noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward)
                                .atConstruct(built.stop.construct));
                return built;
            }
            tangentMembers.push_back(backward.copyOf[root]);
        }
        Type *tangentAnswerType = halves.backward->exitType();
        gc_node_ref_t out       = rt::kInvalidNodeRef;
        if (tangentMembers.size() == 1) {
            out = tangentMembers.front();
        } else if (tangentAnswerType != nullptr) {
            out = fillTuple(draft, tangentAnswerType, tangentMembers);
        }
        if (out == rt::kInvalidNodeRef) {
            os << "REINTERP split function=" << function->name()
               << " skip=" << refusalCauseName(RefusalCause::Backward)
               << " (the answer's tangent members are not a value this half can hold)\n";
            noteRefusal(RefusalReading("split", function->name(), RefusalCause::Backward));
            return built;
        }
        draft.setExitNode(out);
        draft.setOutputNode(out);
        draft.setReturnNode(out, rt::GCReturnKind::Self);
    }
    // The programs of the cuts this one calls: the graphs of those two halves join this build's
    // program, so the calls this half wrote resolve at run time. Adopted, not rebuilt -- the ids
    // the calls name are the graphs those builds made, and no value is recomputed. The list is the
    // direct callee cuts' own programs; whatever those programs took travels with them by adoption.
    for (const rt::ProgramHold &nested : nestedPrograms) {
        if (nested) {
            group.adopt(*nested);
        }
    }
    // Both halves carry the source's body tags (see the reservation above): a placement is a fact
    // of a region, and a draft's region 0 exists only once the member has a body, so the fact is
    // handed over here, where both halves are complete.
    if (bodyTags != camel::core::attr::kNoAttrs) {
        group.transaction(forwardId).edit().setRegionAttrs(0, bodyTags);
        group.transaction(backwardId).edit().setRegionAttrs(0, bodyTags);
    }
    group.encode();
    const auto *forwardMade  = group.encoded(forwardId);
    const auto *backwardMade = group.encoded(backwardId);
    built.residuals          = graphResiduals.size();
    os << "REINTERP split function=" << function->name() << " forward=" << rt::toValue(forwardId)
       << " backward=" << rt::toValue(backwardId) << " type="
       << (forwardMade != nullptr && forwardMade->funcType() != nullptr
               ? forwardMade->funcType()->toString()
               : std::string("-"))
       << " residuals=" << built.residuals;
    // Printed only when the graph being cut carries the `#recompute` fact, so every other cut keeps
    // the line it had: this one says what the cut did with the fact -- the values the backward half
    // computes again are not residuals.
    if (camel::core::tag::declaresRecompute(*function)) {
        os << " recompute=1";
    }
    os << '\n';
    for (const LoopCut &cut : outerLoops.cuts) {
        size_t takenAfterTheLoop = 0;
        for (const Residual &one : cut.outside) {
            takenAfterTheLoop += one.afterLoop ? 1 : 0;
        }
        // The straight cut folds the loop cut into its two halves; its trace still names the loop's
        // own residuals, tape, invariants and states, so the cut stays readable as the loop cut it
        // is. Values taken after the loop belong to the straight cut's residuals, not this loop's
        // count.
        os << "REINTERP split function=" << function->name() << " embedded=1 type="
           << (forwardMade != nullptr && forwardMade->funcType() != nullptr
                   ? forwardMade->funcType()->toString()
                   : std::string("-"))
           << " residuals=" << (cut.outside.size() - takenAfterTheLoop + 1)
           << " loop=1 tape=" << cut.tape.size()
           << " invariants=" << (cut.outside.size() - takenAfterTheLoop);
        if (takenAfterTheLoop != 0) {
            os << " after=" << takenAfterTheLoop;
        }
        if (camel::core::tag::declaresRecompute(*function)) {
            os << " recompute=1";
        }
        os << " kind=" << camel::core::loopKindName(cut.body.kind)
           << " states=" << cut.states.size() << " tangents=" << cut.paired.size() << '\n';
    }
    built.program  = rt::ProgramHold(*context, group.program());
    built.forward  = const_cast<rt::GCGraph *>(forwardMade);
    built.backward = const_cast<rt::GCGraph *>(backwardMade);
    // What this cut stands on, past the graphs `program` already holds: one program per direct
    // callee cut, each of which holds every graph it took. A caller one level out adopts every
    // program named here and, with it, the whole chain a call of this cut can reach.
    built.nestedPrograms = std::move(nestedPrograms);
    return built;
}

SplitGraph buildSplitGraph(
    const camel::core::context::context_ptr_t &context, const ::Function *function,
    std::ostream &os) {
    if (function == nullptr || function->graph() == nullptr) {
        return SplitGraph{};
    }
    camel::runtime::GraphDraftGroup closure(
        context,
        function,
        camel::core::context::ContextRuntimeFacts(*context).programOfRuntimeGraphForFacts(
            *function->graph(),
            function->envTable()));
    // A lifted layer is cut with the layer inlined down to the lifted graph it calls; the internal
    // build reads the layer by its structure (`layerToInline`) and does the splice. This is the
    // **external** cut: `split`/`split_transpose` of a bound lifted value, whose
    // forward half may carry the directions of a moved closure's captures and whose `lin` closes
    // over them.
    return buildSplitGraph(context, function, closure.program(), function->graph(), os, true);
}

} // namespace camel::transforms
